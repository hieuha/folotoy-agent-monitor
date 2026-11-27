<p align="right">
  <strong>Tiếng Việt</strong> · <a href="relay-guide.md">English</a>
</p>

# Hướng dẫn Relay

Relay chạy trên máy tính đang chạy Claude Code. Nó đã được dùng trên macOS; thư
viện BLE mà nó dùng ([bleak](https://github.com/hbldh/bleak)) cũng hỗ trợ Linux
và Windows, nhưng hai nền tảng đó chưa được thử với dự án này.

## Cài đặt

```bash
python3 -m venv ~/.agent-monitor/venv
~/.agent-monitor/venv/bin/pip install -r tools/agent_monitor_relay/requirements.txt
```

Môi trường này đặt ở đâu cũng được; ở đây dùng `~/.agent-monitor/` vì relay vốn
đã đặt socket tại đó. Chỉ relay cần nó — hook chạy bằng `python3` của hệ thống
và không cần gói nào.

## Chạy

```bash
~/.agent-monitor/venv/bin/python tools/agent_monitor_relay/relay.py
```

| Tuỳ chọn | Tác dụng |
| --- | --- |
| `--timeout <giây>` | Thời gian một yêu cầu cấp quyền chờ trên thiết bị trước khi máy tính hỏi. Mặc định 45. Giữ dưới 150, là giới hạn của chính hook |
| `--socket <đường dẫn>` | Vị trí socket. Mặc định `~/.agent-monitor/relay.sock`, hoặc theo `AGENT_MONITOR_SOCKET`. Hook đọc cùng biến này |
| `--no-ble` | In dữ liệu gửi cho thiết bị thay vì dùng Bluetooth. Hữu ích để kiểm tra hook khi không có thiết bị |
| `-v` | Log mức debug, gồm cả từng lần ghi BLE |

Dừng bằng Ctrl-C hoặc `SIGTERM`; relay xoá socket khi thoát. Nó không tự chạy
lại sau khi khởi động lại máy. Mỗi socket chỉ một relay lắng nghe được; relay
thứ hai sẽ thoát kèm thông báo.

### Lần kết nối đầu tiên

1. Bật thiết bị. Dòng trạng thái hiện `no link - AgentMon-XXXX`.
2. Chạy relay. Trên macOS, ứng dụng terminal cần quyền Bluetooth (System
   Settings → Privacy & Security → Bluetooth).
3. Thiết bị hiện passkey sáu chữ số và macOS hỏi mã đó. Gõ vào.
4. Dòng trạng thái đổi thành `linked`.

Các lần kết nối sau không cần passkey và mất khoảng vài giây.

## Hook

```bash
python3 tools/agent_monitor_relay/install_hooks.py              # ~/.claude/settings.json
python3 tools/agent_monitor_relay/install_hooks.py --settings .claude/settings.local.json
python3 tools/agent_monitor_relay/install_hooks.py --uninstall
```

Trình cài đặt thêm một mục cho mỗi sự kiện `SessionStart`, `SessionEnd`,
`UserPromptSubmit`, `PreToolUse`, `PostToolUse`, `Notification`, `Stop` và
`PermissionRequest`. Nó giữ nguyên mọi cài đặt và hook khác, ghi
`<file>.agent-monitor.bak` trước khi sửa, và không làm gì nếu hook đã có sẵn.
Các mục này chứa đường dẫn tuyệt đối tới `hook.py`, nên hãy chạy lại trình cài
đặt nếu bạn di chuyển repository.

Hook có hiệu lực với các phiên mở sau khi cài. Trong một phiên đang chạy,
`/hooks` cho biết các mục `agent_monitor_relay/hook.py` đã được nạp hay chưa.

Khi relay không chạy, mỗi hook không tìm thấy socket và thoát sau vài chục mili
giây mà không in gì.

## Xử lý sự cố

| Hiện tượng | Kiểm tra |
| --- | --- |
| Thiết bị cứ hiện `no link` | Relay có đang chạy không? Log có dòng `connecting to AgentMon-…` không? Bluetooth đã bật và terminal đã có quyền Bluetooth chưa? |
| Relay ghi `device did not accept an encrypted write` | Ghép đôi chưa hoàn tất. Nếu thiết bị đã huỷ ghép đôi hoặc được flash lại, máy tính vẫn giữ bond cũ: xoá `AgentMon-XXXX` khỏi danh sách thiết bị Bluetooth của máy tính rồi kết nối lại |
| Hộp thoại hỏi passkey không hiện | Giống trên: một bên còn nhớ bond mà bên kia đã mất. Dùng **Menu → Unpair** trên thiết bị và xoá thiết bị trên máy tính |
| `linked` nhưng không có phiên | Hook chỉ áp dụng cho phiên mở sau khi cài. Chạy `/hooks` trong phiên đó |
| `linked - relay silent` | Relay đã dừng hoặc bị treo; thiết bị không nhận được gì trong 15 giây |
| Một phiên không bao giờ biến mất | Terminal của nó bị tắt mà không có `SessionEnd`. Phiên bị loại sau 12 giờ hoặc khi relay khởi động lại |
| Các phiên biến mất sau khi khởi động lại relay | Đúng như thiết kế: bảng nằm trong bộ nhớ. Mỗi phiên hiện lại khi có sự kiện tiếp theo |
| Một số ký tự hiện thành khoảng trắng | Thiết bị chỉ vẽ được ASCII và chữ tiếng Việt; chữ viết khác, emoji và ký hiệu bị relay loại bỏ |
| Thiết bị không hiện yêu cầu cho một tool | Tool đã được một quy tắc cấp quyền cho phép sẵn nên Claude Code không hỏi; hoặc đó là `AskUserQuestion` / `ExitPlanMode`, vốn được trả lời trên máy tính |

`relay.py -v` ghi tên từng sự kiện hook và từng lần ghi BLE, thường đủ để thấy
thông điệp dừng ở đâu.

## Những điểm chưa chắc chắn

- Tài liệu của Claude Code không nêu điều gì xảy ra khi hook `PermissionRequest`
  thoát thành công mà không in gì. Dự án này giả định khi đó hộp thoại cấp
  quyền thông thường sẽ hiện. Nếu phiên bản của bạn hành xử khác, "bỏ qua" và
  hết thời gian chờ sẽ không rơi về terminal như mô tả.
- Tài liệu cũng không nêu hộp thoại trên terminal có chờ hook hay không. Nếu
  có, một yêu cầu bạn định trả lời bằng bàn phím sẽ phải chờ tới khi bạn bấm UP
  trên thiết bị hoặc hết thời gian chờ; hãy giảm `--timeout` nếu thấy bất tiện.
- Trong lúc thử nghiệm đã thấy một lần ngắt kết nối không rõ lý do, sau đó tự
  kết nối lại sau năm giây. Nguyên nhân chưa được điều tra.
