<p align="right">
  <a href="README.vi.md">Tiếng Việt</a> · <strong>English</strong>
</p>

# Fonts

Fonts used by the agent monitor firmware.

| File | What it is |
| --- | --- |
| `Montserrat-Medium.ttf` | Source typeface. Montserrat Medium, the same family and weight as LVGL's built-in Montserrat fonts |
| `Montserrat-OFL.txt` | Its licence, the SIL Open Font License 1.1, which permits redistribution with this notice |
| `agent_font_vi_12.c`, `agent_font_vi_14.c`, `agent_font_vi_20.c` | Generated LVGL bitmap fonts at 12, 14, and 20 px, 4 bits per pixel |

Source: <https://github.com/JulietaUla/Montserrat>, file
`fonts/ttf/Montserrat-Medium.ttf`, SHA-256
`dae47428bb041f9716604e0e07b5b0c8585b3bdd8183362f75c69fe7bb3cfaf4`.

## Coverage

Each generated font holds 173 glyphs: the accented Latin letters Vietnamese
uses (U+00C0–00FF, U+0102–0103, U+0110–0111, U+0128–0129, U+0168–0169,
U+01A0–01A1, U+01AF–01B0, U+1EA0–1EF9) and the punctuation U+2013–2014,
U+2018–2019, U+201C–201D, and U+2026. Printable ASCII is not included; it comes
from LVGL's built-in Montserrat, which the UI uses as the fallback.

## Regenerating

```bash
./tools/gen-agent-monitor-fonts.sh
```

The script needs Node.js and runs `lv_font_conv` 1.5.3 through `npx`. Do not
edit the generated `.c` files by hand. When the ranges change, change
`DISPLAYABLE_RANGES` in `tools/agent_monitor_relay/protocol.py` to match, since
the relay forwards only characters the device can draw.

The fonts are compiled into the firmware from `main/CMakeLists.txt` and bound to
the UI in `main/agent_ui.c`.
