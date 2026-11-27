#!/usr/bin/env bash
# Regenerate the Vietnamese glyph subsets used by the agent monitor UI.
#
# LVGL's built-in Montserrat covers ASCII only. These fonts add the accented
# Latin letters Vietnamese needs, plus a little typographic punctuation, at the
# three sizes the UI uses. They are generated from the same typeface and weight
# as the built-in fonts. The UI uses them as its primary fonts, because their
# line height leaves room for stacked accents, and falls back to the built-in
# fonts for ASCII.
#
# The character ranges below must stay in step with DISPLAYABLE_RANGES in
# tools/agent_monitor_relay/protocol.py: the relay only forwards characters
# the device can draw.
set -euo pipefail

# Work from the repository root with relative paths: the converter records its
# command line in each generated file, and that must not contain a local path.
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
font="assets/fonts/Montserrat-Medium.ttf"
converter="lv_font_conv@1.5.3"

# Latin-1 letters; A/a breve; D/d stroke; I/i tilde; U/u tilde; O/o and U/u
# horn; the Vietnamese block of Latin Extended Additional; dashes, curly
# quotes, and the ellipsis.
ranges="0xC0-0xFF,0x102-0x103,0x110-0x111,0x128-0x129,0x168-0x169"
ranges+=",0x1A0-0x1A1,0x1AF-0x1B0,0x1EA0-0x1EF9"
ranges+=",0x2013-0x2014,0x2018-0x2019,0x201C-0x201D,0x2026"

for size in 12 14 20; do
    npx -y "${converter}" \
        --font "${font}" --range "${ranges}" \
        --size "${size}" --bpp 4 --format lvgl --no-compress --no-kerning \
        --lv-font-name "agent_font_vi_${size}" --lv-include lvgl.h \
        --output "assets/fonts/agent_font_vi_${size}.c"
    echo "generated assets/fonts/agent_font_vi_${size}.c"
done
