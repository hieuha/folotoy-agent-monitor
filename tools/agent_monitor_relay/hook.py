#!/usr/bin/env python3
"""Claude Code hook: forward one hook event to the agent monitor relay.

Standard library only, so it starts quickly on every tool call. It never fails
the session: if the relay is not running, or anything goes wrong, it exits 0
with no output and Claude Code carries on exactly as if no hook were installed.

For PermissionRequest it waits for the device's answer. Allow and deny are
printed in the form Claude Code expects; anything else (skipped on the device,
no device, timeout) prints nothing, which leaves the decision to the normal
prompt on the computer.
"""

from __future__ import annotations

import json
import os
import socket
import sys

SOCKET_PATH = os.path.expanduser(os.environ.get("AGENT_MONITOR_SOCKET", "~/.agent-monitor/relay.sock"))
CONNECT_TIMEOUT_S = 0.5
# The relay enforces the real decision timeout; this is only a backstop so a
# stuck relay cannot hold the session for the hook's whole configured timeout.
REPLY_TIMEOUT_S = 150.0
# Tool inputs can carry whole files; the device shows a line or two.
MAX_STRING = 1200

FORWARDED_KEYS = (
    "hook_event_name",
    "session_id",
    "cwd",
    "tool_name",
    "tool_input",
    "prompt",
    "message",
    "notification_type",
    "last_assistant_message",
)


def trim(value: object) -> object:
    if isinstance(value, str):
        return value[:MAX_STRING]
    if isinstance(value, dict):
        return {str(k)[:64]: trim(v) for k, v in list(value.items())[:16]}
    if isinstance(value, list):
        return [trim(v) for v in value[:8]]
    return value


def decision_output(decision: object) -> dict | None:
    if decision == "allow":
        body = {"behavior": "allow"}
    elif decision == "deny":
        body = {"behavior": "deny", "message": "Denied on the agent monitor device."}
    else:
        return None
    return {"hookSpecificOutput": {"hookEventName": "PermissionRequest", "decision": body}}


def main() -> int:
    try:
        event = json.load(sys.stdin)
    except (ValueError, OSError):
        return 0
    if not isinstance(event, dict):
        return 0

    payload = {key: trim(event[key]) for key in FORWARDED_KEYS if key in event}
    wants_reply = payload.get("hook_event_name") == "PermissionRequest"

    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
            sock.settimeout(CONNECT_TIMEOUT_S)
            sock.connect(SOCKET_PATH)
            sock.sendall(json.dumps(payload).encode() + b"\n")
            if not wants_reply:
                return 0
            sock.settimeout(REPLY_TIMEOUT_S)
            reply = b""
            while not reply.endswith(b"\n"):
                chunk = sock.recv(4096)
                if not chunk:
                    break
                reply += chunk
        output = decision_output(json.loads(reply).get("decision")) if reply else None
    except (OSError, ValueError, AttributeError):
        return 0

    if output:
        print(json.dumps(output))
    return 0


if __name__ == "__main__":
    sys.exit(main())
