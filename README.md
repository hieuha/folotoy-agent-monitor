**English** · [Tiếng Việt](README.vi.md)

# FoloToy Agent Monitor

A wearable status pager for coding agents, built on the
[FoloToy AI Passport](https://github.com/FoloToy/ai-passport) (ESP32-C3, 240 × 320
display, three buttons).

It shows what every Claude Code session on your computer is doing, alerts you
when one finishes or needs you, and lets you answer tool permission requests
with a physical button.

```text
Claude Code hooks ──► relay (on your computer) ══ encrypted BLE ══► device
        ▲                                                             │
        └──────────────── allow / deny ◄──────────────────────────────┘
```

The device is never in the way: with no device in range, no answer in time, or
"decide on computer" pressed, Claude Code asks in the terminal exactly as it
does without this project.

## What the device shows

| Screen | Content |
| --- | --- |
| **Agents** | Up to six sessions. Colour bar: amber = working, red = waiting for you, green = idle. Each row shows the project folder, the current activity, and the time in that state. An activity line too long for its row scrolls so all of it can be read. |
| **Session** | Opened from the list for one session: what it is doing now, your latest prompt, the agent's last reply, recent tool calls, and the folder. Scrolls when long. |
| **Permission** | Appears on its own when an agent asks to run a tool: project, tool name, and the command or file involved. Questions with options (`AskUserQuestion`) and plan reviews are not offered here: the session turns red and you answer on the computer. |
| **Pairing** | The six-digit passkey to type on the computer the first time. |
| **Menu** | Sound on/off, unpair. |

The header shows the link state (`no link`, `securing link`, `linked`,
`linked - relay silent`) and the battery level.

### Controls

| Where | Button | Action |
| --- | --- | --- |
| Permission | **hold OK** | Allow once |
| Permission | **DOWN** | Deny |
| Permission | **UP** | Decide on the computer instead |
| Agents | **UP / DOWN** | Move the highlight between sessions |
| Agents | **OK** | Open the highlighted session |
| Agents | **hold OK** | Open the menu |
| Session | **UP / DOWN** | Scroll; hold to keep scrolling |
| Session | **OK** | Go back |
| Menu | **UP / DOWN**, **OK** | Move, select |
| Menu → Unpair | **hold OK** | Forget the paired computer |

Allowing takes a deliberate long press, and keys are ignored for the first
0.7 s after a request appears, so a stray press cannot approve a command. The
backlight dims after 30 s (two minutes on a session's page, which is for
reading); the first press only wakes it. UP and DOWN act as soon as they are
pressed.

Text is shown with Vietnamese accents; characters outside ASCII and Vietnamese
(other scripts, emoji) are dropped.

Sounds: three short beeps for a permission request, one for an agent waiting on
you, a rising pair when an agent finishes.

## Set-up

### 1. Flash the firmware

Requires ESP-IDF 5.5.3 (see
[environment setup](docs/development/engineering/environment-setup.md)).

```bash
./tools/validate.sh            # host tests + firmware build
python -m esptool --chip esp32c3 -p <port> -b 460800 \
    write_flash 0x0 build/FoloToy-AI-Passport-full.bin
```

Flashing the merged image replaces the firmware on the device and may reset its
stored data.

### 2. Start the relay

```bash
python3 -m venv ~/.agent-monitor/venv
~/.agent-monitor/venv/bin/pip install -r tools/agent_monitor_relay/requirements.txt
~/.agent-monitor/venv/bin/python tools/agent_monitor_relay/relay.py
```

The first time it connects, macOS asks for a passkey: type the six digits shown
on the device. The terminal application running the relay needs Bluetooth
permission (System Settings → Privacy & Security → Bluetooth). Later
connections are automatic.

Options: `--timeout <seconds>` sets how long a permission request waits on the
device before the computer asks (default 45); `--no-ble` prints the device
traffic instead of using Bluetooth, for trying the hooks without a device. The
relay does not start by itself after a reboot. See the
[relay guide](docs/agent-monitor/relay-guide.md) for all options and
troubleshooting.

### 3. Install the hooks

```bash
python3 tools/agent_monitor_relay/install_hooks.py
```

This adds one hook per event to `~/.claude/settings.json`, keeps everything
already there, and writes a backup next to it. Use `--settings <file>` for a
project-level file and `--uninstall` to remove the hooks again. Sessions started
after this appear on the device.

When the relay is not running, each hook exits in a few tens of milliseconds
and changes nothing.

## Security notes

- The BLE link uses LE Secure Connections with a passkey displayed on the
  device, and bonding. The device refuses protocol traffic on any link that is
  not both encrypted and authenticated, and never sends on one.
- Session names, prompts, and command lines are sent to the device. They stay
  on the encrypted link and are held in RAM only; nothing is written to flash
  except the bond and the sound setting.
- The relay's socket lives in `~/.agent-monitor/` (mode 0700), so other users
  of the computer cannot inject events or read decisions.
- **Known limitation:** the relay cannot verify from macOS that the link to the
  device is encrypted; it relies on the device enforcing it. A nearby attacker
  who impersonates the device's Bluetooth address while the real device is
  absent could feed the relay forged "allow" answers. Stop the relay when the device
  is not with you, and keep high-risk sessions on the terminal prompt.
  Application-level authentication of decisions is the planned fix.

The full threat model is in [Security](docs/agent-monitor/security.md).

## Wire protocol

One line of UTF-8 text per message, fields separated by tabs, at most 240
bytes. Defined in [`main/agent_proto.h`](main/agent_proto.h) and mirrored in
[`tools/agent_monitor_relay/protocol.py`](tools/agent_monitor_relay/protocol.py).

| Direction | Line | Meaning |
| --- | --- | --- |
| relay → device | `H` | Heartbeat, every 5 s. After 15 s of silence the device drops pending requests and greys the list. |
| relay → device | `X` | Forget all sessions and requests (sent before a snapshot). |
| relay → device | `S <slot> <W\|A\|I\|E> <name> <detail>` | Session working / needs attention / idle / ended. |
| relay → device | `P <id> <slot> <tool> <detail>` | Permission request. |
| relay → device | `C <id>` | Request no longer needs an answer. |
| device → relay | `D <id> <A\|N\|S>` | Allow / deny / decide on the computer. |
| device → relay | `Q <slot>` / `Q -` | Send this session's detail page / the page was closed. |
| relay → device | `B <slot>`, `T <slot> <kind> <text>`, `F <slot>` | A detail page: begin, items, end. |

GATT service `a4e10001-6b1f-4c5e-9d2a-7f3c5e8b9a01`, write characteristic
`…0002…` (relay → device), notify characteristic `…0003…` (device → relay).
The device advertises as `AgentMon-XXXX`. Field limits, sequences, and the
hook-to-relay socket format are in [Protocol](docs/agent-monitor/protocol.md).

## Code map

```text
main/agent_proto.*   wire protocol parsing and formatting (pure C, host-tested)
main/agent_model.*   sessions, request queue, keys, dimming (pure C, host-tested)
main/agent_ble.*     NimBLE peripheral, pairing, bonding
main/agent_ui.*      LVGL screens
main/agent_sound.*   alert tones
assets/fonts/        Vietnamese glyph subsets of Montserrat (OFL) and their source font
main/main.c          start-up and the application task
components/bsp/      board drivers, unchanged from the upstream baseline
tools/agent_monitor_relay/
    relay.py          hook socket server + BLE client
    hook.py           the Claude Code hook (standard library only)
    install_hooks.py  adds/removes the hooks in a settings file
    protocol.py       protocol and session table (unit-tested)
```

The baseline hardware-test demo sources (`main/demo_*.c`, `main/ui_pixel*`)
remain in the tree for reference but are not part of this firmware.

## Tests

```bash
./tools/validate.sh --static     # repository checks, C host tests, relay tests
./tools/validate.sh --firmware   # ESP-IDF build and merged-image verification
```

## Documentation

| Document | Content |
| --- | --- |
| [Overview and verification status](docs/agent-monitor/README.md) | What has been verified on hardware and what has not |
| [Architecture](docs/agent-monitor/architecture.md) | Parts, data flow, tasks, model rules |
| [Protocol](docs/agent-monitor/protocol.md) | BLE lines, socket format, hook event mapping |
| [Relay guide](docs/agent-monitor/relay-guide.md) | Install, run, hooks, troubleshooting |
| [Security](docs/agent-monitor/security.md) | Threat model and known limitations |

These pages are in English and Vietnamese. The board, BSP, and build
documentation under `docs/` comes from the upstream
[FoloToy AI Passport](https://github.com/FoloToy/ai-passport) project;
development guidance for this repository is in [`AGENTS.md`](AGENTS.md).
