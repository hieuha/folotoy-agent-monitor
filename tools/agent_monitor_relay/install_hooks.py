#!/usr/bin/env python3
"""Add or remove the agent monitor hooks in a Claude Code settings file.

Existing settings and other hooks are preserved, and the file is backed up
before it is changed. Running it twice changes nothing the second time.
"""

from __future__ import annotations

import argparse
import json
import os
import shlex
import shutil
import sys

HOOK_SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "hook.py")
# Identifies our entries regardless of where the repository is checked out.
MARKER = "agent_monitor_relay/hook.py"

# Seconds. A permission request waits for a person; everything else only hands
# an event to the relay and returns.
EVENT_TIMEOUTS = {
    "SessionStart": 5,
    "SessionEnd": 5,
    "UserPromptSubmit": 5,
    "PreToolUse": 5,
    "PostToolUse": 5,
    "Notification": 5,
    "Stop": 5,
    "PermissionRequest": 180,
}


def is_ours(group: object) -> bool:
    if not isinstance(group, dict):
        return False
    return any(
        isinstance(h, dict) and MARKER in str(h.get("command", "")) for h in group.get("hooks", [])
    )


def update(settings: dict, install: bool) -> bool:
    """Apply the change in place. Returns True when anything was modified."""
    hooks = settings.setdefault("hooks", {})
    if not isinstance(hooks, dict):
        raise SystemExit('"hooks" in the settings file is not an object; not touching it')

    command = f"/usr/bin/env python3 {shlex.quote(HOOK_SCRIPT)}"
    changed = False
    for event, timeout in EVENT_TIMEOUTS.items():
        groups = hooks.get(event, [])
        if not isinstance(groups, list):
            raise SystemExit(f'"hooks.{event}" is not a list; not touching it')
        kept = [g for g in groups if not is_ours(g)]
        if install:
            wanted = {"hooks": [{"type": "command", "command": command, "timeout": timeout}]}
            if [g for g in groups if is_ours(g)] == [wanted]:
                continue
            kept.append(wanted)
        elif len(kept) == len(groups):
            continue
        changed = True
        if kept:
            hooks[event] = kept
        else:
            hooks.pop(event, None)
    if not hooks:
        settings.pop("hooks", None)
    return changed


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--settings",
        default="~/.claude/settings.json",
        help="settings file to edit (default: ~/.claude/settings.json)",
    )
    parser.add_argument("--uninstall", action="store_true", help="remove the hooks instead")
    args = parser.parse_args()

    path = os.path.expanduser(args.settings)
    settings: dict = {}
    if os.path.exists(path):
        with open(path, encoding="utf-8") as handle:
            settings = json.load(handle)
        if not isinstance(settings, dict):
            raise SystemExit(f"{path} does not contain a JSON object")

    if not update(settings, install=not args.uninstall):
        print(f"{path}: already up to date")
        return 0

    if os.path.exists(path):
        backup = path + ".agent-monitor.bak"
        shutil.copy2(path, backup)
        print(f"backup written to {backup}")
    else:
        os.makedirs(os.path.dirname(path), exist_ok=True)
    temporary = path + ".tmp"
    with open(temporary, "w", encoding="utf-8") as handle:
        json.dump(settings, handle, indent=2, ensure_ascii=False)
        handle.write("\n")
    os.replace(temporary, path)
    print(f"{path}: hooks {'removed' if args.uninstall else 'installed'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
