<p align="right">
  <a href="protocol.vi.md">Tiếng Việt</a> · <strong>English</strong>
</p>

# Agent Monitor Protocol

Two protocols are involved: hook to relay over a Unix socket, and relay to
device over BLE. The sources of truth are
[`main/agent_proto.h`](../../main/agent_proto.h) and
[`tools/agent_monitor_relay/protocol.py`](../../tools/agent_monitor_relay/protocol.py);
change both together and update their tests.

## Relay to device (BLE)

### Transport

| Item | Value |
| --- | --- |
| Advertised name | `AgentMon-XXXX` (last two bytes of the Bluetooth address) |
| Service | `a4e10001-6b1f-4c5e-9d2a-7f3c5e8b9a01` |
| RX characteristic | `a4e10002-…` — write with response, relay → device, requires an encrypted and authenticated link |
| TX characteristic | `a4e10003-…` — notify, device → relay |

A message is one line of UTF-8 text ended by `\n`, with fields separated
by `\t`, at most 240 bytes before the terminator. Every length limit below is
in bytes; a Vietnamese letter takes two or three. A BLE write may carry part of
a line or several lines; the device reassembles them. A line longer than 240
bytes is discarded up to its terminator.

### Messages to the device

| Line | Meaning |
| --- | --- |
| `H` | Heartbeat, every 5 s |
| `X` | Forget every session and request. Starts a snapshot |
| `S <slot> <state> <name> <detail>` | Create or update a session |
| `P <id> <slot> <tool> <detail>` | Permission request awaiting a decision |
| `C <id>` | The request no longer needs a decision |
| `B <slot>` | Start of a session's detail page |
| `T <slot> <kind> <text>` | One item of that page |
| `F <slot>` | End of the page. The device shows it only now, so a half-received page is never displayed |

| Field | Rule |
| --- | --- |
| `slot` | One digit, `0`–`5` |
| `state` | `W` working, `A` waiting for the user, `I` idle, `E` ended (removes the session) |
| `name` | Up to 19 bytes; also used for the tool name in `P` |
| `detail` | Up to 95 bytes in `S` (scrolls on the device when wider than its row), 183 in `P`. Being the last field, it may not contain a tab; the device turns one into `?` |
| `id` | 1–9 ASCII letters or digits. The relay uses 8 hex digits |
| `kind` | `N` current activity, `P` latest prompt, `R` the agent's last reply, `H` an earlier tool call, `D` working directory |
| `text` | Up to 183 bytes. A page holds at most 8 items; a long prompt or reply continues over two consecutive items of the same kind |

The device truncates over-long text between characters and replaces control
bytes and malformed UTF-8 with `?`. Any other malformed line is ignored. The
relay sends only characters the device fonts contain; see
[Architecture](architecture.md#text-for-a-small-screen).

### Messages from the device

| Line | Meaning |
| --- | --- |
| `D <id> A` | Allow |
| `D <id> N` | Deny |
| `D <id> S` | Skip: let the computer ask. Sent when the user presses UP, or at once when the device's queue of four requests is full |
| `Q <slot>` | The user opened this session's detail page; send it, and send it again whenever the session changes |
| `Q -` | The detail page was closed; stop sending it |

### Sequences

Link established:

```text
relay → device   H                 first encrypted write; triggers pairing if needed
relay → device   X
relay → device   S 0 W proj …      one per session
relay → device   P 3f9a12cc 0 …    one per request still pending
```

Permission request:

```text
relay → device   P 3f9a12cc 0 Bash rm -rf build
relay → device   S 0 A proj allow Bash?
device → relay   D 3f9a12cc A
relay → device   S 0 W proj Bash: allowed
```

The request is sent before the session update so the device raises one alert,
not two. If the wait times out or the hook goes away, the relay sends
`C 3f9a12cc` instead.

Detail page:

```text
device → relay   Q 0
relay → device   B 0
relay → device   T 0 N Bash: idf.py build
relay → device   T 0 P build the firmware and fix any warnings
relay → device   T 0 H Edit: main/main.c
relay → device   T 0 D /Users/me/Projects/app
relay → device   F 0
…                                  the page is resent when session 0 changes
device → relay   Q -
```

The relay keeps, per session, the latest prompt, the last reply (from the
`Stop` hook's `last_assistant_message`), and the four most recent tool calls. A
new prompt clears the reply and the tool calls of the previous turn. Nothing is
sent until a page is requested.

### Liveness

The device treats the relay as gone after 15 s without any line. It then drops
pending requests, greys the session list, and shows `linked - relay silent`.
The next line of any kind restores it.

## Hook to relay (Unix socket)

The socket is `~/.agent-monitor/relay.sock` unless `AGENT_MONITOR_SOCKET` or
`--socket` says otherwise. The directory is mode 0700 and the socket 0600.

The hook sends one line of JSON holding a subset of the hook input:
`hook_event_name`, `session_id`, `cwd`, `tool_name`, `tool_input`, `prompt`,
`message`, `notification_type`, `last_assistant_message`. Strings are cut to 1200 characters, objects to 16
keys, and lists to 8 items, since tool inputs can contain whole files.

Only a `PermissionRequest` gets a reply, also one line of JSON:

```json
{"decision": "allow"}
```

`decision` is `"allow"`, `"deny"`, or `null`. For `allow` and `deny` the hook
prints the output Claude Code expects from a `PermissionRequest` hook; for
`null` it prints nothing.

### How hook events map to session state

| Hook event | State | Detail shown |
| --- | --- | --- |
| `SessionStart` | idle | `ready` |
| `UserPromptSubmit` | working | The prompt |
| `PreToolUse`, `PostToolUse` | working | `<tool>: <summary>` |
| `PermissionRequest` | waiting | `allow <tool>?`, plus a request on the device |
| `Notification` (`permission_prompt`, `idle_prompt`, `elicitation_dialog`, `agent_needs_input`) | waiting | The notification message |
| `Stop` | idle | `done` |
| `SessionEnd` | removed | — |

Other notification types and other events are ignored.

The summary of a tool call is its `command`, `file_path`, `notebook_path`,
`url`, `query`, `pattern`, or `prompt`, whichever comes first. A tool with none
of these is shown as `key=value` pairs.

`AskUserQuestion` and `ExitPlanMode` are treated differently: they can only be
answered on the computer, so the session is marked as waiting, the detail is
the question text (or `plan ready for review`), and no allow/deny request is
sent to the device.
