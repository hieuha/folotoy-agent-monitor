"""Wire protocol and session bookkeeping shared by the relay and its tests.

Pure Python with no BLE or I/O, mirroring main/agent_proto.h on the device:
one line of printable ASCII per message, fields separated by tabs.
"""

from __future__ import annotations

import os
import re
import unicodedata
from dataclasses import dataclass, field

SERVICE_UUID = "a4e10001-6b1f-4c5e-9d2a-7f3c5e8b9a01"
RX_UUID = "a4e10002-6b1f-4c5e-9d2a-7f3c5e8b9a01"  # relay -> device (write)
TX_UUID = "a4e10003-6b1f-4c5e-9d2a-7f3c5e8b9a01"  # device -> relay (notify)
DEVICE_NAME_PREFIX = "AgentMon-"

# Limits from main/agent_proto.h, minus the terminating NUL. All are UTF-8 bytes.
LINE_MAX = 240
SLOT_COUNT = 6
NAME_MAX = 19
DETAIL_MAX = 95
PROMPT_DETAIL_MAX = 183
ITEM_TEXT_MAX = 183   # one item of a detail page
DETAIL_ITEMS_MAX = 8
HISTORY_MAX = 4       # earlier tool calls kept per session

HEARTBEAT = "H"
RESET = "X"

WORKING = "W"
ATTENTION = "A"
IDLE = "I"
ENDED = "E"

DECISIONS = {"A": "allow", "N": "deny", "S": "skip"}

# Sessions that stop reporting (a killed terminal never sends SessionEnd) are
# dropped after this long.
STALE_AFTER_S = 12 * 3600

# Characters the device fonts can draw: printable ASCII, the accented Latin
# letters Vietnamese uses, and a little typographic punctuation. Must stay in
# step with the ranges in tools/gen-agent-monitor-fonts.sh.
DISPLAYABLE_RANGES = (
    (0x20, 0x7E),
    (0xC0, 0xFF),
    (0x102, 0x103),
    (0x110, 0x111),
    (0x128, 0x129),
    (0x168, 0x169),
    (0x1A0, 0x1A1),
    (0x1AF, 0x1B0),
    (0x1EA0, 0x1EF9),
    (0x2013, 0x2014),
    (0x2018, 0x2019),
    (0x201C, 0x201D),
    (0x2026, 0x2026),
)

# Notification types that mean the agent is blocked on the user.
_ATTENTION_NOTIFICATIONS = {
    "permission_prompt",
    "idle_prompt",
    "elicitation_dialog",
    "agent_needs_input",
}



def displayable(ch: str) -> bool:
    code = ord(ch)
    return any(low <= code <= high for low, high in DISPLAYABLE_RANGES)


def _reduce(ch: str) -> str:
    """Best displayable stand-in for a character the device cannot draw."""
    base = "".join(c for c in unicodedata.normalize("NFKD", ch) if not unicodedata.combining(c))
    return base if base and all(displayable(c) for c in base) else " "


def clean(text: object, limit: int) -> str:
    """Reduce text to what the device can draw and the protocol can carry.

    Vietnamese and other covered letters are kept. Anything else loses its
    accents if that makes it drawable and otherwise becomes a space, which
    also removes tab and newline, the protocol's separators. Runs of spaces
    collapse, and the result is cut to `limit` UTF-8 bytes between characters.
    """
    raw = unicodedata.normalize("NFC", str(text or ""))
    out = " ".join("".join(ch if displayable(ch) else _reduce(ch) for ch in raw).split())
    encoded = out.encode("utf-8")
    if len(encoded) > limit:
        out = encoded[: max(limit - 2, 0)].decode("utf-8", "ignore") + ".."
    return out


def split_text(text: str, limit: int, parts: int) -> list[str]:
    """Cut cleaned text into at most `parts` pieces of `limit` bytes each.

    Pieces break at a space where one is near. Text beyond the last piece is
    dropped.
    """
    rest = clean(text, limit * parts)
    pieces = []
    while rest and len(pieces) < parts:
        if len(rest.encode("utf-8")) <= limit:
            pieces.append(rest)
            break
        head = rest.encode("utf-8")[:limit].decode("utf-8", "ignore")
        space = head.rfind(" ")
        if space > len(head) // 2:
            head = head[:space]
        pieces.append(head)
        rest = rest[len(head) :].lstrip()
    return pieces


_MARKDOWN = re.compile(r"```[\w-]*|`|\*\*|^\s{0,3}#{1,6}\s+|^\s*\|?[-:| ]{3,}\|?\s*$", re.MULTILINE)


def plain(text: str) -> str:
    """Strip the Markdown markers that only add noise on a small screen."""
    return _MARKDOWN.sub("", text).replace("|", " ")


def session_line(slot: int, state: str, name: str, detail: str) -> str:
    return f"S\t{slot}\t{state}\t{clean(name, NAME_MAX)}\t{clean(detail, DETAIL_MAX)}"


def prompt_line(prompt_id: str, slot: int, tool: str, detail: str) -> str:
    return f"P\t{prompt_id}\t{slot}\t{clean(tool, NAME_MAX)}\t{clean(detail, PROMPT_DETAIL_MAX)}"


def cancel_line(prompt_id: str) -> str:
    return f"C\t{prompt_id}"


def parse_detail_request(line: str) -> tuple[bool, int | None] | None:
    """Parse "Q <slot>" or "Q -" from the device.

    Returns (True, slot) to open a page, (False, None) when it was closed, and
    None for anything else.
    """
    parts = line.strip().split("\t")
    if len(parts) != 2 or parts[0] != "Q":
        return None
    if parts[1] == "-":
        return (False, None)
    if len(parts[1]) == 1 and parts[1].isdigit() and int(parts[1]) < SLOT_COUNT:
        return (True, int(parts[1]))
    return None


def parse_decision(line: str) -> tuple[str, str] | None:
    """Parse "D <id> <A|N|S>" from the device into (id, allow|deny|skip)."""
    parts = line.strip().split("\t")
    if len(parts) != 3 or parts[0] != "D" or not parts[1].isalnum():
        return None
    decision = DECISIONS.get(parts[2])
    return (parts[1], decision) if decision else None


# Tools that ask the user something only the computer can answer: choosing
# among options or reviewing a plan. Allow/deny on the device makes no sense for
# them, so they are shown as "waiting for you" and left to the computer.
COMPUTER_ONLY_TOOLS = {"AskUserQuestion", "ExitPlanMode"}


def _question_summary(tool_input: dict) -> str:
    questions = tool_input.get("questions")
    if not isinstance(questions, list) or not questions:
        return "question for you"
    first = questions[0].get("question") if isinstance(questions[0], dict) else None
    text = first if isinstance(first, str) and first else "question for you"
    return f"{text} (+{len(questions) - 1} more)" if len(questions) > 1 else text


def summarize_tool(tool_name: str, tool_input: object) -> str:
    """One line describing what a tool call would do, for a small screen."""
    if not isinstance(tool_input, dict):
        tool_input = {}
    if tool_name == "AskUserQuestion":
        return _question_summary(tool_input)
    if tool_name == "ExitPlanMode":
        return "plan ready for review"
    for key in ("command", "file_path", "notebook_path", "url", "query", "pattern", "prompt"):
        value = tool_input.get(key)
        if isinstance(value, str) and value:
            return value
    # Unknown tool: plain "key=value" pairs of its simple arguments read better
    # on the device than raw JSON; nested values are only counted.
    parts = []
    for key, value in tool_input.items():
        if isinstance(value, (str, int, float, bool)):
            parts.append(f"{key}={value}")
        elif isinstance(value, (list, dict)):
            parts.append(f"{key}=[{len(value)}]")
    return ", ".join(parts)


@dataclass
class Session:
    session_id: str
    slot: int
    name: str
    state: str = IDLE
    detail: str = ""
    last_event: float = 0.0
    # Shown only on the device's detail page.
    cwd: str = ""
    prompt: str = ""
    reply: str = ""
    history: list[str] = field(default_factory=list)  # earlier tool calls, newest first

    def line(self) -> str:
        return session_line(self.slot, self.state, self.name, self.detail)

    def remember(self, activity: str) -> None:
        """Record a tool call for the detail page's "recent" list."""
        if activity and (not self.history or self.history[0] != activity):
            self.history.insert(0, activity)
            del self.history[HISTORY_MAX:]

    def detail_lines(self) -> list[str]:
        """The detail page as protocol lines: begin, items, end."""
        items: list[tuple[str, str]] = []
        # Long prompts and replies continue over consecutive items of one kind.
        items += [("P", part) for part in split_text(self.prompt, ITEM_TEXT_MAX, 2)]
        if self.state != IDLE:
            items.append(("N", clean(self.detail, ITEM_TEXT_MAX)))
        items += [("R", part) for part in split_text(plain(self.reply), ITEM_TEXT_MAX, 2)]
        # The newest call is usually what "now" already shows.
        items += [("H", clean(h, ITEM_TEXT_MAX)) for h in self.history if h != self.detail]
        if self.cwd:
            items.append(("D", clean(self.cwd, ITEM_TEXT_MAX)))
        lines = [f"T\t{self.slot}\t{kind}\t{text}" for kind, text in items if text]
        return [f"B\t{self.slot}"] + lines[:DETAIL_ITEMS_MAX] + [f"F\t{self.slot}"]


@dataclass
class SessionTable:
    """Maps Claude Code sessions onto the device's fixed slots."""

    sessions: dict[str, Session] = field(default_factory=dict)

    def _free_slot(self) -> int | None:
        used = {s.slot for s in self.sessions.values()}
        for slot in range(SLOT_COUNT):
            if slot not in used:
                return slot
        return None

    def _admit(self, session_id: str, cwd: str, now: float) -> Session | None:
        slot = self._free_slot()
        if slot is None:
            # Make room by dropping the idle session that has been quiet longest;
            # never displace one that is working or waiting for the user.
            idle = [s for s in self.sessions.values() if s.state == IDLE]
            if not idle:
                return None
            evicted = min(idle, key=lambda s: s.last_event)
            del self.sessions[evicted.session_id]
            slot = evicted.slot
        name = os.path.basename(os.path.normpath(cwd)) if cwd else ""
        session = Session(session_id, slot, name or "session", last_event=now, cwd=cwd)
        self.sessions[session_id] = session
        return session

    def get(self, session_id: str) -> Session | None:
        return self.sessions.get(session_id)

    def by_slot(self, slot: int | None) -> Session | None:
        return next((s for s in self.sessions.values() if s.slot == slot), None)

    def apply(self, event: dict, now: float) -> str | None:
        """Apply one hook event. Returns the protocol line to send, if any."""
        session_id = event.get("session_id")
        kind = event.get("hook_event_name")
        if not isinstance(session_id, str) or not session_id or not isinstance(kind, str):
            return None

        if kind == "SessionEnd":
            session = self.sessions.pop(session_id, None)
            return session_line(session.slot, ENDED, "", "") if session else None

        session = self.sessions.get(session_id)
        if session is None:
            session = self._admit(session_id, str(event.get("cwd") or ""), now)
            if session is None:
                return None
        session.last_event = now

        tool = str(event.get("tool_name") or "")
        if kind == "SessionStart":
            session.state, session.detail = IDLE, "ready"
        elif kind == "UserPromptSubmit":
            session.state, session.detail = WORKING, str(event.get("prompt") or "")
            # A new turn: the previous reply and tool calls belong to the old one.
            session.prompt, session.reply, session.history = session.detail, "", []
        elif tool in COMPUTER_ONLY_TOOLS and kind in ("PreToolUse", "PermissionRequest"):
            session.state = ATTENTION
            session.detail = summarize_tool(tool, event.get("tool_input"))
        elif kind in ("PreToolUse", "PostToolUse"):
            summary = summarize_tool(tool, event.get("tool_input"))
            session.state = WORKING
            session.detail = f"{tool}: {summary}" if summary else tool
            session.remember(session.detail)
        elif kind == "PermissionRequest":
            session.state, session.detail = ATTENTION, f"allow {tool}?"
        elif kind == "Notification":
            if event.get("notification_type") not in _ATTENTION_NOTIFICATIONS:
                return None
            session.state, session.detail = ATTENTION, str(event.get("message") or "needs you")
        elif kind == "Stop":
            session.state, session.detail = IDLE, "done"
            session.reply = str(event.get("last_assistant_message") or "")
        else:
            return None
        return session.line()

    def resume(self, session_id: str, detail: str, now: float) -> str | None:
        """Mark a session as working again after its permission request resolved."""
        session = self.sessions.get(session_id)
        if session is None or session.state != ATTENTION:
            return None
        session.state, session.detail, session.last_event = WORKING, detail, now
        return session.line()

    def prune(self, now: float) -> list[str]:
        """Drop sessions that have been silent too long; returns lines to send."""
        lines = []
        for session in list(self.sessions.values()):
            if now - session.last_event > STALE_AFTER_S:
                del self.sessions[session.session_id]
                lines.append(session_line(session.slot, ENDED, "", ""))
        return lines

    def snapshot(self) -> list[str]:
        """Everything a freshly connected device needs to show the current state."""
        ordered = sorted(self.sessions.values(), key=lambda s: s.slot)
        return [RESET] + [s.line() for s in ordered]
