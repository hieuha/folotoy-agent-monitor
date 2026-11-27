<p align="right">
  <a href="architecture.vi.md">Tiếng Việt</a> · <strong>English</strong>
</p>

# Agent Monitor Architecture

## Parts

```text
┌───────────── computer ─────────────┐            ┌────────── device ──────────┐
│ Claude Code session                │            │ ESP32-C3, 240x320, 3 keys  │
│   └─ hook.py  (one run per event)  │            │                            │
│        │ JSON line, Unix socket    │            │  agent_ble   NimBLE link   │
│        ▼                           │            │      │ lines               │
│ relay.py                           │   BLE,     │      ▼                     │
│   ├─ SessionTable (protocol.py)    │ encrypted  │  main.c      app task      │
│   ├─ pending permission requests   │◄──────────►│      │ events / effects    │
│   └─ BleLink (bleak)               │            │      ▼                     │
└────────────────────────────────────┘            │  agent_model state machine │
                                                  │  agent_ui    LVGL screens  │
                                                  │  agent_sound alert tones   │
                                                  └────────────────────────────┘
```

The relay owns the truth about sessions. The device is a display and three
buttons: it stores nothing about sessions in flash and rebuilds its picture from
a snapshot every time the link comes up.

## Data flow

1. Claude Code runs `hook.py` for each hook event. The hook forwards a trimmed
   copy of the event to the relay's Unix socket and, except for a permission
   request, exits immediately.
2. The relay updates its `SessionTable` and queues the changed session line.
   Queued lines are flushed every 0.25 s; a newer line for the same session
   replaces an unsent older one, so a burst of tool calls costs one write.
3. The device parses each line, updates its model, and redraws.
4. For a permission request the relay sends the request, then waits for the
   device's decision, the hook's socket closing, or the timeout — whichever
   comes first — and answers the hook.

## Firmware

| File | Responsibility | Depends on |
| --- | --- | --- |
| `main/agent_proto.*` | Parse and format protocol lines; reassemble lines from a byte stream | Nothing (pure C) |
| `main/agent_model.*` | Sessions, request queue, link state, keys, menu, dimming; returns effects | `agent_proto` |
| `main/agent_ble.*` | NimBLE peripheral, pairing, bonding, GATT service | NimBLE, NVS |
| `main/agent_ui.*` | LVGL screens rendered from the model | LVGL |
| `main/agent_sound.*` | Alert tones on a worker task | BSP audio |
| `main/main.c` | Start-up, event queue, application task | All of the above, BSP |

`agent_proto` and `agent_model` have no ESP-IDF or LVGL dependency and are
covered by host tests (`tests/test_agent_proto.c`, `tests/test_agent_model.c`).

### Tasks and ownership

| Task | Does | Must not |
| --- | --- | --- |
| Application task (`agent_app`) | Owns the model; applies events; performs effects; renders under the LVGL lock | Block on audio |
| NimBLE host task | Reassembles lines; enqueues link and line events | Touch the model or LVGL |
| Button timer task | Translates and enqueues key events | Block or touch LVGL |
| Sound task (`agent_sound`) | Plays queued tones (audio writes block) | Touch the model |
| LVGL task | Draws | — |

Every input reaches the model through one queue, so the model needs no locking.
Each model function takes the current time and returns an `am_effects_t`
describing what the caller must do: redraw, change the backlight, play a tone,
send a line, save settings, or unpair. This keeps the state machine testable
without hardware.

The BLE host task waits up to 300 ms for queue space. Because the relay writes
with a response, a full queue delays that response and paces the relay instead
of dropping lines.

### Model rules worth knowing

- Protocol lines are ignored unless the link is encrypted and authenticated.
- A permission request takes over the screen, closing the menu.
- Requests form a queue of four. A fifth is answered `skip` at once so the
  computer asks instead.
- Losing the link, or 15 s without any line from the relay, clears pending
  requests: nothing could deliver a decision.
- Keys are ignored for 0.7 s after a request reaches the front of the queue.
- The press that wakes a dimmed screen never also acts.
- A session's detail page is fetched when it is opened and kept in RAM only. It
  closes by itself when the session ends, the link or the relay is lost, or the
  screen dims; a permission request covers it and it returns afterwards.

### Persistent data

Only two things are written to flash, both in NVS: the BLE bond (by NimBLE) and
the sound on/off setting (namespace `agentmon`, key `sound`).

## Relay

| File | Responsibility |
| --- | --- |
| `protocol.py` | Line formatting, text clean-up, tool summaries, `SessionTable`. No I/O; unit-tested |
| `relay.py` | Unix-socket server, BLE client, pending requests, heartbeat |
| `hook.py` | The hook itself. Standard library only so it starts fast |
| `install_hooks.py` | Adds or removes the hooks in a settings file |

### Session table

A Claude Code session maps to one of six slots, identified by its `session_id`
and named after the last component of its working directory. When all slots are
taken, a new session replaces the idle session that has been quiet longest; if
none is idle the newcomer is not shown. A session silent for 12 hours is
dropped, which covers terminals that were killed without a `SessionEnd`.

The table lives in memory. Restarting the relay empties it; each session
reappears on its next event.

### Text for a small screen

The device draws printable ASCII, the accented Latin letters Vietnamese uses,
and a little typographic punctuation (dashes, curly quotes, the ellipsis).
ASCII comes from LVGL's built-in Montserrat; the rest comes from subsets of the
same typeface under `assets/fonts/`, generated by
`tools/gen-agent-monitor-fonts.sh`. The subsets are the primary fonts because
their line height leaves room for stacked accents.

`protocol.clean()` keeps what the device can draw. Any other character loses
its accents if that makes it drawable and otherwise becomes a space; whitespace
collapses and the text is cut to its limit in UTF-8 bytes, between characters.
Tabs and newlines can therefore never appear inside a field. The set of
drawable characters is listed twice — in the font script and in
`DISPLAYABLE_RANGES` in `protocol.py` — and the two must be changed together.

A session's detail line is at most 95 bytes; when it is wider than its row it
scrolls round on the screen so all of it can be read. Markdown markers are
removed from the agent's reply before it is shown on the detail page.
