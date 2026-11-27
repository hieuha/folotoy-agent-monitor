<p align="right">
  <a href="README.vi.md">Tiếng Việt</a> · <strong>English</strong>
</p>

# Agent Monitor Documentation

The agent monitor turns a FoloToy AI Passport into a status pager for Claude
Code: it lists the sessions running on your computer, alerts you when one
finishes or needs you, and lets you answer tool permission requests with a
button. The [root README](../../README.md) is the user guide; these pages cover
how it works and how to operate it.

| Document | Read it when you want to |
| --- | --- |
| [Architecture](architecture.md) | Understand the parts, the data flow, and where each piece of code lives |
| [Protocol](protocol.md) | Change or extend the messages between hooks, relay, and device |
| [Relay guide](relay-guide.md) | Install, run, configure, or troubleshoot the relay and the hooks |
| [Security](security.md) | Know what the link protects, what it does not, and what is planned |

## Verification status

What has actually been observed on hardware, as opposed to covered by tests:

| Behaviour | Status |
| --- | --- |
| Build and merged-image verification | Automated gate passes |
| Protocol, state machine, session table, hook, installer | Host tests pass |
| First pairing with a passkey on macOS | Verified on device |
| Reconnecting to a bonded computer without a passkey | Verified on device |
| Sessions of a real Claude Code session appearing | Verified on device |
| Denying a request from the device (simulated hook event) | Verified on device |
| Allowing a request, alert tones, backlight dimming | Not yet verified on device |
| A real session's request: allow, deny, and "decide on computer" | Not yet verified |
| Question text for `AskUserQuestion` on the device | Not yet verified on device |
| Scrolling detail lines, session selection, and the session detail page | Not yet verified on device |
| Vietnamese accents on the device | Not yet verified on device |

One item depends on Claude Code behaviour that its documentation does not
state: that a hook which prints nothing leaves the normal permission prompt in
place. See [Relay guide](relay-guide.md#known-uncertainties).
