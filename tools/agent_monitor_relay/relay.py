#!/usr/bin/env python3
"""Agent monitor relay: Claude Code hooks on one side, the device on the other.

Hooks (hook.py) connect to a Unix socket and hand over one event each. The relay
keeps the table of sessions, pushes changes to the device over BLE, and for a
permission request waits for the device's answer and returns it to the hook.

The device is never required: with no device, no answer in time, or "skip"
pressed, the hook is told nothing and Claude Code asks on the computer as usual.
"""

from __future__ import annotations

import argparse
import asyncio
import contextlib
import json
import logging
import os
import secrets
import signal
import socket
import sys
import time
from dataclasses import dataclass

import protocol

log = logging.getLogger("relay")

DEFAULT_SOCKET = "~/.agent-monitor/relay.sock"
HEARTBEAT_S = 5.0
FLUSH_S = 0.25
RESCAN_DELAY_S = 3.0
SCAN_TIMEOUT_S = 10.0
# First contact triggers pairing; give the user time to type the passkey.
PAIRING_WINDOW_S = 90.0


class StdoutLink:
    """Stand-in for the device: prints what would be sent. For trying out hooks."""

    ready = True

    def __init__(self, on_ready, on_line):
        self._on_ready = on_ready

    async def run(self) -> None:
        await self._on_ready()
        await asyncio.Event().wait()

    async def send(self, line: str) -> bool:
        print(line.replace("\t", " | "), flush=True)
        return True

    async def send_lines(self, lines: list[str]) -> bool:
        for line in lines:
            await self.send(line)
        return True


class BleLink:
    """Keeps one encrypted connection to the device and reconnects for ever."""

    def __init__(self, on_ready, on_line):
        self.ready = False
        self._on_ready = on_ready
        self._on_line = on_line
        self._client = None
        self._rx = b""
        self._write_lock = asyncio.Lock()

    async def run(self) -> None:
        while True:
            try:
                await self._connect_once()
            except Exception as exc:  # BLE stacks fail in many ways; just retry.
                log.warning("BLE: %s", exc)
            self.ready = False
            self._client = None
            await asyncio.sleep(RESCAN_DELAY_S)

    async def _connect_once(self) -> None:
        from bleak import BleakClient, BleakScanner

        def is_device(device, advertisement) -> bool:
            name = advertisement.local_name or device.name or ""
            uuids = [u.lower() for u in advertisement.service_uuids]
            return protocol.SERVICE_UUID in uuids or name.startswith(protocol.DEVICE_NAME_PREFIX)

        device = await BleakScanner.find_device_by_filter(is_device, timeout=SCAN_TIMEOUT_S)
        if device is None:
            return

        loop = asyncio.get_running_loop()
        gone = asyncio.Event()
        log.info("connecting to %s", device.name or device.address)
        async with BleakClient(
            device, disconnected_callback=lambda _: loop.call_soon_threadsafe(gone.set)
        ) as client:
            self._client = client
            self._rx = b""
            await client.start_notify(protocol.TX_UUID, self._on_notify)

            # The write characteristic needs an authenticated link, so the first
            # write makes the system pair (the device shows the passkey). Keep
            # trying until that has happened.
            deadline = time.monotonic() + PAIRING_WINDOW_S
            while not await self._write(protocol.HEARTBEAT):
                if gone.is_set() or time.monotonic() > deadline:
                    log.warning("device did not accept an encrypted write; retrying")
                    return
                await asyncio.sleep(2.0)

            log.info("device link is up")
            self.ready = True
            await self._on_ready()
            await gone.wait()
        log.info("device disconnected")

    def _on_notify(self, _sender, data: bytearray) -> None:
        self._rx += bytes(data)
        while b"\n" in self._rx:
            raw, self._rx = self._rx.split(b"\n", 1)
            self._on_line(raw.decode("ascii", "replace"))
        if len(self._rx) > protocol.LINE_MAX:
            self._rx = b""

    async def _write(self, line: str) -> bool:
        """Write text ending in a line; it may hold several lines."""
        client = self._client
        if client is None:
            return False
        data = (line + "\n").encode("utf-8")
        async with self._write_lock:
            try:
                chunk = max(20, client.mtu_size - 3)
                for start in range(0, len(data), chunk):
                    # With a response, so the device paces us and failures surface.
                    await client.write_gatt_char(
                        protocol.RX_UUID, data[start : start + chunk], response=True
                    )
                return True
            except Exception as exc:
                log.debug("write failed: %s", exc)
                return False

    async def send(self, line: str) -> bool:
        return self.ready and await self._write(line)

    async def send_lines(self, lines: list[str]) -> bool:
        """Send several lines packed into as few BLE writes as they fit in.

        Each write costs a round trip, so a page sent line by line arrives
        visibly later than the same page packed into two or three writes.
        """
        return self.ready and bool(lines) and await self._write("\n".join(lines))


@dataclass
class PendingPrompt:
    line: str
    session_id: str
    future: asyncio.Future


class Relay:
    def __init__(self, link_factory, decision_timeout: float):
        self.table = protocol.SessionTable()
        self.pending: dict[str, PendingPrompt] = {}
        self.dirty: dict[int, str] = {}  # slot -> newest unsent session line
        self.detail_slot: int | None = None  # session whose detail page the device shows
        self.detail_dirty = False
        self.decision_timeout = decision_timeout
        self.link = link_factory(self._on_link_ready, self._on_device_line)

    def _mark(self, line: str | None) -> None:
        """Queue a session line; a newer one for the same slot replaces it."""
        if line:
            slot = int(line.split("\t")[1])
            self.dirty[slot] = line
            # An open detail page follows its session.
            if slot == self.detail_slot:
                self.detail_dirty = True

    async def _on_link_ready(self) -> None:
        self.dirty.clear()
        # A device that just connected is showing the list, not a page.
        self.detail_slot, self.detail_dirty = None, False
        for line in self.table.snapshot() + [p.line for p in self.pending.values()]:
            if not await self.link.send(line):
                return

    def _on_device_line(self, line: str) -> None:
        request = protocol.parse_detail_request(line)
        if request:
            self.detail_slot = request[1]
            self.detail_dirty = request[0]
            # Answer at once rather than on the next flush: the user is
            # looking at "Loading...".
            if self.detail_dirty:
                asyncio.ensure_future(self._send_detail())
            return
        parsed = protocol.parse_decision(line)
        if not parsed:
            log.debug("ignored device line %r", line)
            return
        prompt = self.pending.get(parsed[0])
        if prompt and not prompt.future.done():
            prompt.future.set_result(parsed[1])

    async def _send_detail(self) -> None:
        if not self.detail_dirty or not self.link.ready:
            return
        self.detail_dirty = False
        session = self.table.by_slot(self.detail_slot)
        if session:
            await self.link.send_lines(session.detail_lines())

    async def flush_loop(self) -> None:
        while True:
            await asyncio.sleep(FLUSH_S)
            while self.dirty and self.link.ready:
                slot = next(iter(self.dirty))
                if not await self.link.send(self.dirty.pop(slot)):
                    break
            await self._send_detail()

    async def heartbeat_loop(self) -> None:
        while True:
            await asyncio.sleep(HEARTBEAT_S)
            for line in self.table.prune(time.time()):
                self._mark(line)
            await self.link.send(protocol.HEARTBEAT)

    async def _ask_device(self, event: dict, reader: asyncio.StreamReader) -> str | None:
        """Put a permission request on the device and wait for its answer."""
        session = self.table.get(event.get("session_id", ""))
        if session is None or not self.link.ready:
            return None
        if event.get("tool_name") in protocol.COMPUTER_ONLY_TOOLS:
            return None

        prompt_id = secrets.token_hex(4)
        tool = str(event.get("tool_name") or "tool")
        line = protocol.prompt_line(
            prompt_id, session.slot, tool, protocol.summarize_tool(tool, event.get("tool_input"))
        )
        prompt = PendingPrompt(line, session.session_id, asyncio.get_running_loop().create_future())
        self.pending[prompt_id] = prompt
        # If the hook goes away (answered on the computer, session interrupted),
        # its socket closes and the request must leave the device.
        hook_closed = asyncio.ensure_future(reader.read(1))
        try:
            if not await self.link.send(line):
                return None
            await asyncio.wait(
                {prompt.future, hook_closed},
                timeout=self.decision_timeout,
                return_when=asyncio.FIRST_COMPLETED,
            )
            if prompt.future.done():
                return prompt.future.result()
            await self.link.send(protocol.cancel_line(prompt_id))
            return None
        finally:
            hook_closed.cancel()
            del self.pending[prompt_id]

    async def handle_hook(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        try:
            raw = await asyncio.wait_for(reader.readline(), timeout=5.0)
            event = json.loads(raw)
            if not isinstance(event, dict):
                return
            kind = event.get("hook_event_name")
            log.debug("hook %s", kind)

            session_line = self.table.apply(event, time.time())
            if kind != "PermissionRequest":
                self._mark(session_line)
                return

            # The request goes first so the device raises one alert, not two.
            asking = asyncio.ensure_future(self._ask_device(event, reader))
            await asyncio.sleep(0)
            self._mark(session_line)
            decision = await asking
            log.info("permission %s -> %s", event.get("tool_name"), decision or "computer")
            if decision in ("allow", "deny"):
                outcome = f"{event.get('tool_name') or 'tool'}: {'allowed' if decision == 'allow' else 'denied'}"
                self._mark(self.table.resume(event.get("session_id", ""), outcome, time.time()))
            else:
                decision = None
            writer.write(json.dumps({"decision": decision}).encode() + b"\n")
            await writer.drain()
        except (asyncio.TimeoutError, ValueError, OSError) as exc:
            log.debug("hook connection dropped: %s", exc)
        finally:
            writer.close()
            with contextlib.suppress(OSError):
                await writer.wait_closed()


def prepare_socket(path: str) -> None:
    """Create a private directory for the socket and clear a stale one."""
    directory = os.path.dirname(path)
    os.makedirs(directory, mode=0o700, exist_ok=True)
    os.chmod(directory, 0o700)  # hook events must not be injectable by other users
    if not os.path.exists(path):
        return
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as probe:
        try:
            probe.connect(path)
        except OSError:
            os.unlink(path)  # left behind by a relay that is no longer running
        else:
            raise SystemExit(f"another relay is already listening on {path}")


async def run(args: argparse.Namespace) -> None:
    path = os.path.expanduser(args.socket)
    prepare_socket(path)

    relay = Relay(StdoutLink if args.no_ble else BleLink, args.timeout)
    server = await asyncio.start_unix_server(relay.handle_hook, path=path)
    os.chmod(path, 0o600)
    log.info("listening on %s", path)
    # Stop cleanly on Ctrl-C or a service manager's SIGTERM so the socket is
    # removed and hooks go back to finding no relay at once.
    loop = asyncio.get_running_loop()
    stop = asyncio.Event()
    for signum in (signal.SIGINT, signal.SIGTERM):
        loop.add_signal_handler(signum, stop.set)

    work = asyncio.gather(relay.link.run(), relay.flush_loop(), relay.heartbeat_loop())
    stopping = asyncio.ensure_future(stop.wait())
    try:
        async with server:
            await asyncio.wait({work, stopping}, return_when=asyncio.FIRST_COMPLETED)
    finally:
        stopping.cancel()
        work.cancel()
        with contextlib.suppress(asyncio.CancelledError, Exception):
            await work
        with contextlib.suppress(OSError):
            os.unlink(path)
    log.info("stopped")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--socket", default=os.environ.get("AGENT_MONITOR_SOCKET", DEFAULT_SOCKET))
    parser.add_argument(
        "--timeout",
        type=float,
        default=45.0,
        help="seconds to wait for a decision on the device before the computer asks (default 45)",
    )
    parser.add_argument("--no-ble", action="store_true", help="print device traffic instead of using BLE")
    parser.add_argument("-v", "--verbose", action="store_true")
    args = parser.parse_args()

    logging.basicConfig(
        level=logging.DEBUG if args.verbose else logging.INFO,
        format="%(asctime)s %(levelname)s %(message)s",
        datefmt="%H:%M:%S",
    )
    asyncio.run(run(args))
    return 0


if __name__ == "__main__":
    sys.exit(main())
