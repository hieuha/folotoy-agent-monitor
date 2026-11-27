<p align="right">
  <a href="relay-guide.vi.md">Tiếng Việt</a> · <strong>English</strong>
</p>

# Relay Guide

The relay runs on the computer where Claude Code runs. It has been used on
macOS; the BLE library it uses ([bleak](https://github.com/hbldh/bleak)) also
supports Linux and Windows, but those have not been tried with this project.

## Install

```bash
python3 -m venv ~/.agent-monitor/venv
~/.agent-monitor/venv/bin/pip install -r tools/agent_monitor_relay/requirements.txt
```

The environment can live anywhere; `~/.agent-monitor/` is used here because the
relay already keeps its socket there. Only the relay needs it — the hook runs on
the system `python3` with no packages.

## Run

```bash
~/.agent-monitor/venv/bin/python tools/agent_monitor_relay/relay.py
```

| Option | Effect |
| --- | --- |
| `--timeout <seconds>` | How long a permission request waits on the device before the computer asks. Default 45. Keep it under 150, the hook's own limit |
| `--socket <path>` | Socket location. Default `~/.agent-monitor/relay.sock`, or `AGENT_MONITOR_SOCKET`. The hook reads the same variable |
| `--no-ble` | Print device traffic instead of using Bluetooth. Useful for checking hooks without a device |
| `-v` | Debug logging, including every BLE write |

Stop it with Ctrl-C or `SIGTERM`; it removes its socket on the way out. It does
not start by itself after a reboot. Only one relay can listen on a socket; a
second one exits with a message.

### First connection

1. Power the device on. Its status line shows `no link - AgentMon-XXXX`.
2. Start the relay. On macOS the terminal application needs Bluetooth access
   (System Settings → Privacy & Security → Bluetooth).
3. The device shows a six-digit passkey and macOS asks for it. Type it in.
4. The status line changes to `linked`.

Later connections need no passkey and take a couple of seconds.

## Hooks

```bash
python3 tools/agent_monitor_relay/install_hooks.py              # ~/.claude/settings.json
python3 tools/agent_monitor_relay/install_hooks.py --settings .claude/settings.local.json
python3 tools/agent_monitor_relay/install_hooks.py --uninstall
```

The installer adds one entry for each of `SessionStart`, `SessionEnd`,
`UserPromptSubmit`, `PreToolUse`, `PostToolUse`, `Notification`, `Stop`, and
`PermissionRequest`. It keeps every other setting and hook, writes
`<file>.agent-monitor.bak` first, and does nothing when the hooks are already
there. The entries hold the absolute path of `hook.py`, so run the installer
again if the repository moves.

Hooks take effect in sessions started after installation. In a running session,
`/hooks` shows whether the `agent_monitor_relay/hook.py` entries are loaded.

With the relay stopped, each hook finds no socket and exits in a few tens of
milliseconds without output.

## Troubleshooting

| Symptom | Check |
| --- | --- |
| Device stays on `no link` | Is the relay running? Does its log say `connecting to AgentMon-…`? Is Bluetooth on, and does the terminal have Bluetooth access? |
| Relay logs `device did not accept an encrypted write` | Pairing did not complete. If the device was unpaired or reflashed, the computer still holds the old bond: remove `AgentMon-XXXX` from the computer's Bluetooth devices, then reconnect |
| The passkey prompt never appears | Same as above: one side remembers a bond the other has lost. Use **Menu → Unpair** on the device and remove the device on the computer |
| `linked` but no sessions | Hooks only apply to sessions started after installation. Run `/hooks` in the session |
| `linked - relay silent` | The relay stopped or stalled; the device has heard nothing for 15 s |
| A session never disappears | Its terminal was killed without `SessionEnd`. It is dropped after 12 hours, or when the relay restarts |
| Sessions vanish after restarting the relay | Expected: the table is in memory. Each session returns on its next event |
| Some characters show as spaces | The device draws ASCII and Vietnamese letters only; other scripts, emoji, and symbols are dropped by the relay |
| The device shows no request for a tool | The tool was already allowed by a permission rule, so Claude Code never asked; or it is `AskUserQuestion` / `ExitPlanMode`, which are answered on the computer |

`relay.py -v` logs each hook event by name and each BLE write, which is usually
enough to see where a message stops.

## Known uncertainties

- Claude Code's documentation does not state what happens when a
  `PermissionRequest` hook exits successfully without output. This project
  assumes the normal permission prompt then appears. If your version behaves
  differently, "skip" and timeouts would not fall back to the terminal as
  described.
- The documentation also does not state whether the terminal prompt waits for
  the hook. If it does, a request you intend to answer at the keyboard waits
  until you press UP on the device or the timeout passes; lower `--timeout` if
  that is inconvenient.
- One unexplained disconnect followed by an automatic reconnect five seconds
  later was observed during testing. The cause has not been investigated.
