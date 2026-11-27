"""Tests for the relay's pure logic: protocol, session table, hook and installer."""

from __future__ import annotations

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import hook  # noqa: E402
import install_hooks  # noqa: E402
import protocol  # noqa: E402
from protocol import SessionTable  # noqa: E402


def event(kind: str, session: str = "s1", **extra) -> dict:
    return {"hook_event_name": kind, "session_id": session, "cwd": "/work/proj", **extra}


class CleanTest(unittest.TestCase):
    def test_keeps_vietnamese_and_strips_separators(self):
        self.assertEqual(protocol.clean("a\tb\nc", 20), "a b c")
        self.assertEqual(protocol.clean("  Xin chào  Việt Nam đẹp ", 60), "Xin chào Việt Nam đẹp")
        # Decomposed input (base letter + combining marks) is composed first.
        self.assertEqual(protocol.clean("Vie\u0302\u0323t", 20), "Việt")
        self.assertEqual(protocol.clean(None, 20), "")

    def test_undrawable_characters_degrade(self):
        # "ř" has no glyph but its base letter does; "á" has one and is kept.
        self.assertEqual(protocol.clean("Dvořák", 20), "Dvorák")
        # No stand-in at all.
        self.assertEqual(protocol.clean("日本 ok ✓", 20), "ok")
        self.assertEqual(protocol.clean("a\x07b\x7fc", 20), "a b c")
        for ch in protocol.clean("“quote” – dash … ellipsis", 60):
            self.assertTrue(protocol.displayable(ch))

    def test_truncates_by_bytes_between_characters(self):
        self.assertEqual(protocol.clean("abcdefghij", 6), "abcd..")
        self.assertEqual(protocol.clean("abcdef", 6), "abcdef")
        # "đ" is two bytes: five of them do not fit in seven bytes.
        cut = protocol.clean("đđđđđ", 7)
        self.assertEqual(cut, "đđ..")
        self.assertLessEqual(len(cut.encode()), 7)
        cut.encode().decode()  # still valid UTF-8

    def test_split_text(self):
        self.assertEqual(protocol.split_text("", 10, 2), [])
        self.assertEqual(protocol.split_text("short", 10, 2), ["short"])
        self.assertEqual(protocol.split_text("one two three four", 10, 2), ["one two", "three four"])
        self.assertEqual(protocol.split_text("one two three four five six", 10, 2), ["one two", "three four"])
        for part in protocol.split_text("Tiếng Việt có dấu " * 20, 40, 3):
            self.assertLessEqual(len(part.encode()), 40)
        self.assertEqual(len(protocol.split_text("Tiếng Việt có dấu " * 20, 40, 3)), 3)

    def test_plain(self):
        text = "## Done\n**Build:** `PASS`\n```text\nok\n```\n| a | b |\n|---|---|\n__init__"
        self.assertEqual(protocol.clean(protocol.plain(text), 80), "Done Build: PASS ok a b __init__")

    def test_lines_fit_the_device(self):
        long = "ữ" * 1000  # three bytes each: the worst case for byte limits
        for line in (
            protocol.session_line(5, protocol.WORKING, long, long),
            protocol.prompt_line("deadbeef", 5, long, long),
        ):
            self.assertLessEqual(len(line.encode()), protocol.LINE_MAX)
            self.assertEqual(line.count("\t"), 4)
            self.assertNotIn("\n", line)


class DetailTest(unittest.TestCase):
    def test_parse_request(self):
        self.assertEqual(protocol.parse_detail_request("Q\t3"), (True, 3))
        self.assertEqual(protocol.parse_detail_request("Q\t-\n"), (False, None))
        for line in ("Q", "Q\t6", "Q\t12", "Q\tx", "D\tab\tA", "Q\t1\t2"):
            self.assertIsNone(protocol.parse_detail_request(line), line)

    def test_page_follows_the_session(self):
        table = SessionTable()
        table.apply(event("UserPromptSubmit", prompt="Sửa lỗi đăng nhập"), 1)
        session = table.get("s1")
        self.assertEqual(
            session.detail_lines(),
            ["B\t0", "T\t0\tP\tSửa lỗi đăng nhập", "T\t0\tN\tSửa lỗi đăng nhập", "T\t0\tD\t/work/proj", "F\t0"],
        )

        for command in ("ls", "ls", "make", "pytest"):
            table.apply(event("PreToolUse", tool_name="Bash", tool_input={"command": command}), 2)
        self.assertEqual(session.detail_lines()[2:5], ["T\t0\tN\tBash: pytest", "T\t0\tH\tBash: make", "T\t0\tH\tBash: ls"])

        # Once idle there is no "now"; the reply takes its place, without Markdown.
        table.apply(event("Stop", last_assistant_message="**All** tests `pass`."), 3)
        self.assertEqual(
            session.detail_lines(),
            [
                "B\t0",
                "T\t0\tP\tSửa lỗi đăng nhập",
                "T\t0\tR\tAll tests pass.",
                "T\t0\tH\tBash: pytest",
                "T\t0\tH\tBash: make",
                "T\t0\tH\tBash: ls",
                "T\t0\tD\t/work/proj",
                "F\t0",
            ],
        )
        self.assertIs(table.by_slot(0), session)
        self.assertIsNone(table.by_slot(1))
        self.assertIsNone(table.by_slot(None))

        # A new prompt starts a new turn: the old reply and calls are gone.
        table.apply(event("UserPromptSubmit", prompt="next"), 4)
        self.assertEqual(
            session.detail_lines(),
            ["B\t0", "T\t0\tP\tnext", "T\t0\tN\tnext", "T\t0\tD\t/work/proj", "F\t0"],
        )

        # A long reply continues over two items.
        table.apply(event("Stop", last_assistant_message="từ " * 200), 5)
        replies = [line for line in session.detail_lines() if line.startswith("T\t0\tR\t")]
        self.assertEqual(len(replies), 2)

    def test_page_fits_the_device(self):
        table = SessionTable()
        table.apply(event("UserPromptSubmit", prompt="ữ" * 1000), 1)
        session = table.get("s1")
        for i in range(20):
            table.apply(event("PreToolUse", tool_name="Bash", tool_input={"command": f"c{i} " + "x" * 500}), 2)
        session.reply = "ữ" * 1000
        lines = session.detail_lines()
        self.assertLessEqual(len(lines), protocol.DETAIL_ITEMS_MAX + 2)
        self.assertEqual(len(session.history), protocol.HISTORY_MAX)
        for line in lines:
            self.assertLessEqual(len(line.encode()), protocol.LINE_MAX)
            self.assertNotIn("\n", line)
            self.assertLessEqual(line.count("\t"), 3)


class DecisionTest(unittest.TestCase):
    def test_parse(self):
        self.assertEqual(protocol.parse_decision("D\tab12\tA"), ("ab12", "allow"))
        self.assertEqual(protocol.parse_decision("D\tab12\tN\n"), ("ab12", "deny"))
        self.assertEqual(protocol.parse_decision("D\tab12\tS"), ("ab12", "skip"))

    def test_rejects_garbage(self):
        for line in ("", "D", "D\tab12", "D\tab12\tZ", "X\tab12\tA", "D\ta-b\tA", "D\t\tA"):
            self.assertIsNone(protocol.parse_decision(line), line)


class SummarizeTest(unittest.TestCase):
    def test_prefers_the_telling_field(self):
        self.assertEqual(protocol.summarize_tool("Bash", {"command": "ls", "description": "x"}), "ls")
        self.assertEqual(protocol.summarize_tool("Edit", {"file_path": "/a/b.c"}), "/a/b.c")
        self.assertEqual(protocol.summarize_tool("X", None), "")
        self.assertEqual(protocol.summarize_tool("X", {}), "")

    def test_unknown_tools_read_as_pairs_not_json(self):
        summary = protocol.summarize_tool("X", {"n": 1, "name": "a", "items": [1, 2], "none": None})
        self.assertEqual(summary, "n=1, name=a, items=[2]")

    def test_questions_show_their_text(self):
        one = {"questions": [{"question": "Which library?", "options": [{"label": "A"}]}]}
        self.assertEqual(protocol.summarize_tool("AskUserQuestion", one), "Which library?")
        two = {"questions": [{"question": "First?"}, {"question": "Second?"}]}
        self.assertEqual(protocol.summarize_tool("AskUserQuestion", two), "First? (+1 more)")
        for broken in ({}, {"questions": []}, {"questions": ["x"]}, None):
            self.assertEqual(protocol.summarize_tool("AskUserQuestion", broken), "question for you")
        self.assertEqual(protocol.summarize_tool("ExitPlanMode", {"plan": "..."}), "plan ready for review")


class SessionTableTest(unittest.TestCase):
    def test_lifecycle(self):
        table = SessionTable()
        self.assertEqual(table.apply(event("SessionStart"), 1), "S\t0\tI\tproj\tready")
        self.assertEqual(
            table.apply(event("UserPromptSubmit", prompt="fix the bug"), 2),
            "S\t0\tW\tproj\tfix the bug",
        )
        self.assertEqual(
            table.apply(event("PreToolUse", tool_name="Bash", tool_input={"command": "make"}), 3),
            "S\t0\tW\tproj\tBash: make",
        )
        self.assertEqual(
            table.apply(event("PermissionRequest", tool_name="Bash"), 4),
            "S\t0\tA\tproj\tallow Bash?",
        )
        self.assertEqual(table.resume("s1", "Bash: allowed", 5), "S\t0\tW\tproj\tBash: allowed")
        self.assertIsNone(table.resume("s1", "x", 6))  # only from "attention"
        self.assertEqual(table.apply(event("Stop"), 7), "S\t0\tI\tproj\tdone")
        self.assertEqual(table.apply(event("SessionEnd"), 8), "S\t0\tE\t\t")
        self.assertIsNone(table.apply(event("SessionEnd"), 9))
        self.assertEqual(table.snapshot(), ["X"])

    def test_questions_wait_for_the_user_on_the_computer(self):
        table = SessionTable()
        ask = {"tool_name": "AskUserQuestion", "tool_input": {"questions": [{"question": "Ship it?"}]}}
        for kind in ("PreToolUse", "PermissionRequest"):
            self.assertEqual(table.apply(event(kind, **ask), 1), "S\t0\tA\tproj\tShip it?")
        # Once answered the session is working again.
        self.assertEqual(
            table.apply(event("PostToolUse", **ask), 2), "S\t0\tW\tproj\tAskUserQuestion: Ship it?"
        )
        self.assertIn("AskUserQuestion", protocol.COMPUTER_ONLY_TOOLS)

    def test_notifications(self):
        table = SessionTable()
        table.apply(event("SessionStart"), 1)
        self.assertIsNone(table.apply(event("Notification", notification_type="auth_success"), 2))
        self.assertEqual(
            table.apply(event("Notification", notification_type="idle_prompt", message="waiting"), 3),
            "S\t0\tA\tproj\twaiting",
        )

    def test_ignores_malformed_events(self):
        table = SessionTable()
        self.assertIsNone(table.apply({}, 1))
        self.assertIsNone(table.apply({"hook_event_name": "Stop"}, 1))
        self.assertIsNone(table.apply({"session_id": "s", "hook_event_name": None}, 1))
        self.assertIsNone(table.apply(event("SubagentStop"), 1))

    def test_a_session_seen_mid_flight_is_admitted(self):
        table = SessionTable()
        line = table.apply(event("PreToolUse", tool_name="Read", tool_input={}), 1)
        self.assertEqual(line, "S\t0\tW\tproj\tRead")

    def test_slots_fill_and_evict_only_idle(self):
        table = SessionTable()
        for i in range(protocol.SLOT_COUNT):
            table.apply(event("UserPromptSubmit", session=f"s{i}", prompt="p"), i)
        # Full of working sessions: a newcomer is not shown.
        self.assertIsNone(table.apply(event("SessionStart", session="new"), 10))

        table.apply(event("Stop", session="s2"), 11)
        table.apply(event("Stop", session="s4"), 12)
        line = table.apply(event("SessionStart", session="new"), 13)
        self.assertEqual(line, "S\t2\tI\tproj\tready")  # s2 was idle longest
        self.assertIsNone(table.get("s2"))
        self.assertEqual(len(table.snapshot()), 1 + protocol.SLOT_COUNT)

    def test_prune(self):
        table = SessionTable()
        table.apply(event("SessionStart", session="old"), 0)
        table.apply(event("SessionStart", session="new"), protocol.STALE_AFTER_S)
        self.assertEqual(table.prune(protocol.STALE_AFTER_S + 1), ["S\t0\tE\t\t"])
        self.assertIsNotNone(table.get("new"))
        self.assertEqual(table.prune(protocol.STALE_AFTER_S + 2), [])


class HookTest(unittest.TestCase):
    def test_decision_output(self):
        allow = hook.decision_output("allow")
        self.assertEqual(allow["hookSpecificOutput"]["hookEventName"], "PermissionRequest")
        self.assertEqual(allow["hookSpecificOutput"]["decision"], {"behavior": "allow"})
        self.assertEqual(hook.decision_output("deny")["hookSpecificOutput"]["decision"]["behavior"], "deny")
        # Anything else leaves the decision to the computer.
        for other in (None, "skip", "", 1):
            self.assertIsNone(hook.decision_output(other))

    def test_trim(self):
        trimmed = hook.trim({"content": "x" * 5000, "nested": {"list": ["y" * 5000] * 20}})
        self.assertEqual(len(trimmed["content"]), hook.MAX_STRING)
        self.assertEqual(len(trimmed["nested"]["list"]), 8)
        self.assertEqual(len(trimmed["nested"]["list"][0]), hook.MAX_STRING)


class InstallHooksTest(unittest.TestCase):
    def test_install_is_idempotent_and_preserves_other_hooks(self):
        other = {"matcher": "Bash", "hooks": [{"type": "command", "command": "echo hi"}]}
        settings = {"model": "x", "hooks": {"PreToolUse": [other]}}

        self.assertTrue(install_hooks.update(settings, install=True))
        self.assertEqual(settings["model"], "x")
        self.assertEqual(settings["hooks"]["PreToolUse"][0], other)
        self.assertEqual(len(settings["hooks"]["PreToolUse"]), 2)
        self.assertEqual(set(settings["hooks"]), set(install_hooks.EVENT_TIMEOUTS))
        ours = settings["hooks"]["PermissionRequest"][0]["hooks"][0]
        self.assertIn(install_hooks.MARKER, ours["command"])
        self.assertEqual(ours["timeout"], 180)

        self.assertFalse(install_hooks.update(settings, install=True))

    def test_uninstall_restores_the_original(self):
        other = {"matcher": "Bash", "hooks": [{"type": "command", "command": "echo hi"}]}
        settings = {"hooks": {"PreToolUse": [other]}}
        install_hooks.update(settings, install=True)

        self.assertTrue(install_hooks.update(settings, install=False))
        self.assertEqual(settings, {"hooks": {"PreToolUse": [other]}})
        self.assertFalse(install_hooks.update(settings, install=False))

        empty: dict = {}
        install_hooks.update(empty, install=True)
        install_hooks.update(empty, install=False)
        self.assertEqual(empty, {})

    def test_refuses_unexpected_shapes(self):
        with self.assertRaises(SystemExit):
            install_hooks.update({"hooks": []}, install=True)
        with self.assertRaises(SystemExit):
            install_hooks.update({"hooks": {"Stop": {}}}, install=True)


if __name__ == "__main__":
    unittest.main()
