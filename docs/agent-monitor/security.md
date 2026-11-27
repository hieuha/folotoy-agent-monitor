<p align="right">
  <a href="security.vi.md">Tiếng Việt</a> · <strong>English</strong>
</p>

# Agent Monitor Security

The device can approve commands that an agent runs on your computer, so the
path a decision travels deserves a clear description.

## What is protected

| Asset | Where it is exposed |
| --- | --- |
| Decisions (allow / deny) | Device → relay over BLE; relay → hook over a Unix socket |
| Session content: project names, prompts, command lines | Hook → relay → device |
| The BLE bond | Device flash (NVS) and the computer's key store |

## What the design does

**BLE link.** Pairing uses LE Secure Connections with MITM protection: the
device displays a passkey that must be typed on the computer. Legacy pairing is
disabled. The bond is stored so later connections are encrypted without a
prompt.

**Enforcement on the device.** The write characteristic requires an encrypted,
authenticated link at the GATT level, and the firmware checks again before
accepting data. The state machine ignores every protocol line unless the link
is in that state, and the device never sends a notification on any other link.
An unpaired device in range can connect, but it can neither read session
content nor inject sessions or requests.

**Deliberate approval.** Allowing needs a long press of OK. Keys are ignored
for 0.7 s after a request appears, and the press that wakes a dimmed screen
never acts. Deny and "decide on computer" are single clicks because a mistaken
one is harmless.

**Fail to the computer.** No device, a lost link, a silent relay, a full
request queue, a timeout, or a stopped relay all leave the decision with the
normal prompt on the computer. Nothing is auto-approved.

**Local socket.** The relay's socket sits in a directory with mode 0700 and has
mode 0600, so other users of the computer cannot inject hook events or read
decisions.

**Little at rest.** The device keeps session content in RAM only. The relay
keeps it in memory only; at the default log level it logs tool names and
decisions, not command lines.

## What it does not do

**The relay cannot confirm the link is encrypted.** macOS does not tell an
application whether a BLE connection is encrypted; the relay relies on the
device refusing unencrypted traffic. An attacker within radio range who
advertises as the device — same name or spoofed address — while the real device
is absent could accept the relay's writes and return forged `allow` decisions.
The attacker would also receive the session content the relay sends.

Until this is fixed:

- Stop the relay when the device is not with you.
- Keep sessions that could do serious damage on the terminal prompt, or do not
  install the `PermissionRequest` hook for them.

The planned fix is application-level authentication: a key shared during
pairing, with every decision carrying a keyed MAC over the request id and a
relay-supplied nonce.

**The device has no secure element.** Someone with physical access to the
device can read its flash, including the bond. Unpair a lost device from the
computer.

**Processes running as you are trusted.** Anything running under your account
can connect to the relay's socket, read `~/.claude/settings.json`, or act on
the terminal directly. The relay does not defend against that.

**No approval history.** Decisions are logged by the relay only for as long as
its output is kept.

## Reporting

Report a vulnerability privately to the repository owner rather than in a
public issue.
