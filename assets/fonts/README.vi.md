<p align="right">
  <strong>Tiếng Việt</strong> · <a href="README.md">English</a>
</p>

# Font

Các font dùng trong firmware agent monitor.

| File | Nội dung |
| --- | --- |
| `Montserrat-Medium.ttf` | Kiểu chữ nguồn. Montserrat Medium, cùng họ và độ đậm với các font Montserrat có sẵn của LVGL |
| `Montserrat-OFL.txt` | Giấy phép của nó, SIL Open Font License 1.1, cho phép phân phối lại kèm thông báo này |
| `agent_font_vi_12.c`, `agent_font_vi_14.c`, `agent_font_vi_20.c` | Font bitmap LVGL được tạo ra ở cỡ 12, 14 và 20 px, 4 bit mỗi điểm ảnh |

Nguồn: <https://github.com/JulietaUla/Montserrat>, file
`fonts/ttf/Montserrat-Medium.ttf`, SHA-256
`dae47428bb041f9716604e0e07b5b0c8585b3bdd8183362f75c69fe7bb3cfaf4`.

## Độ phủ

Mỗi font được tạo ra chứa 173 glyph: các chữ Latin có dấu mà tiếng Việt dùng
(U+00C0–00FF, U+0102–0103, U+0110–0111, U+0128–0129, U+0168–0169,
U+01A0–01A1, U+01AF–01B0, U+1EA0–1EF9) và các dấu câu U+2013–2014,
U+2018–2019, U+201C–201D, U+2026. ASCII in được không nằm trong đó; nó lấy từ
font Montserrat có sẵn của LVGL, được giao diện dùng làm font dự phòng.

## Tạo lại

```bash
./tools/gen-agent-monitor-fonts.sh
```

Script cần Node.js và chạy `lv_font_conv` 1.5.3 qua `npx`. Không sửa tay các
file `.c` được tạo ra. Khi đổi các dải ký tự, hãy đổi `DISPLAYABLE_RANGES` trong
`tools/agent_monitor_relay/protocol.py` cho khớp, vì relay chỉ chuyển tiếp
những ký tự thiết bị vẽ được.

Các font được biên dịch vào firmware từ `main/CMakeLists.txt` và gắn vào giao
diện trong `main/agent_ui.c`.
