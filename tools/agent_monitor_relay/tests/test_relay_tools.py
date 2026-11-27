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
    def test_strips_separators_and_accents(self):
        self.assertEqual(protocol.clean("a\tb\nc", 20), "a b c")
        self.assertEqual(protocol.clean("  Xin chào  Việt Nam đẹp ", 40), "Xin chao Viet Nam dep")
        self.assertEqual(protocol.clean("日本 ok", 20), "ok")
        self.assertEqual(protocol.clean(None, 20), "")

    def test_truncates(self):
        self.assertEqual(protocol.clean("abcdefghij", 6), "abcd..")
        self.assertEqual(protocol.clean("abcdef", 6), "abcdef")

    def test_lines_fit_the_device(self):
        long = "x" * 1000
        for line in (
            protocol.session_line(5, protocol.WORKING, long, long),
            protocol.prompt_line("deadbeef", 5, long, long),
        ):
            self.assertLessEqual(len(line), protocol.LINE_MAX)
            self.assertEqual(line.count("\t"), 4)
            self.assertNotIn("\n", line)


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
