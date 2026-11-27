<p align="right">
  <strong>Tiếng Việt</strong> · <a href="protocol.md">English</a>
</p>

# Giao thức Agent Monitor

Có hai giao thức: hook tới relay qua Unix socket, và relay tới thiết bị qua
BLE. Nguồn chuẩn là [`main/agent_proto.h`](../../main/agent_proto.h) và
[`tools/agent_monitor_relay/protocol.py`](../../tools/agent_monitor_relay/protocol.py);
khi sửa phải sửa cả hai và cập nhật test của chúng.

## Relay tới thiết bị (BLE)

### Tầng truyền

| Mục | Giá trị |
| --- | --- |
| Tên quảng bá | `AgentMon-XXXX` (hai byte cuối của địa chỉ Bluetooth) |
| Service | `a4e10001-6b1f-4c5e-9d2a-7f3c5e8b9a01` |
| Characteristic RX | `a4e10002-…` — ghi có phản hồi, relay → thiết bị, yêu cầu kết nối đã mã hoá và xác thực |
| Characteristic TX | `a4e10003-…` — notify, thiết bị → relay |

Mỗi thông điệp là một dòng ASCII in được, kết thúc bằng `\n`, các trường cách
nhau bằng `\t`, dài tối đa 240 byte không kể ký tự kết thúc. Một lần ghi BLE có
thể mang một phần của dòng hoặc nhiều dòng; thiết bị tự ghép lại. Dòng dài hơn
240 byte bị bỏ cho tới ký tự kết thúc của nó.

### Thông điệp gửi tới thiết bị

| Dòng | Ý nghĩa |
| --- | --- |
| `H` | Heartbeat, mỗi 5 giây |
| `X` | Quên mọi phiên và yêu cầu. Mở đầu một snapshot |
| `S <slot> <state> <name> <detail>` | Tạo hoặc cập nhật một phiên |
| `P <id> <slot> <tool> <detail>` | Yêu cầu cấp quyền đang chờ quyết định |
| `C <id>` | Yêu cầu không còn cần quyết định |

| Trường | Quy tắc |
| --- | --- |
| `slot` | Một chữ số, `0`–`5` |
| `state` | `W` đang chạy, `A` đang chờ người dùng, `I` rảnh, `E` đã kết thúc (xoá phiên) |
| `name` | Tối đa 19 ký tự; cũng dùng cho tên tool trong `P` |
| `detail` | Tối đa 95 ký tự trong `S` (tự chạy trên thiết bị khi rộng hơn hàng hiển thị), 183 trong `P`. Là trường cuối nên không được chứa tab; thiết bị đổi tab thành `?` |
| `id` | 1–9 chữ cái hoặc chữ số ASCII. Relay dùng 8 chữ số hex |

Thiết bị cắt bớt văn bản quá dài và thay các byte ngoài ASCII in được bằng `?`.
Mọi dòng sai định dạng khác đều bị bỏ qua.

### Thông điệp từ thiết bị

| Dòng | Ý nghĩa |
| --- | --- |
| `D <id> A` | Cho phép |
| `D <id> N` | Từ chối |
| `D <id> S` | Bỏ qua: để máy tính hỏi. Gửi khi người dùng bấm UP, hoặc gửi ngay khi hàng chờ bốn yêu cầu của thiết bị đã đầy |

### Trình tự

Khi kết nối được thiết lập:

```text
relay → thiết bị   H                 lần ghi mã hoá đầu tiên; kích hoạt ghép đôi nếu cần
relay → thiết bị   X
relay → thiết bị   S 0 W proj …      một dòng cho mỗi phiên
relay → thiết bị   P 3f9a12cc 0 …    một dòng cho mỗi yêu cầu còn đang chờ
```

Yêu cầu cấp quyền:

```text
relay → thiết bị   P 3f9a12cc 0 Bash rm -rf build
relay → thiết bị   S 0 A proj allow Bash?
thiết bị → relay   D 3f9a12cc A
relay → thiết bị   S 0 W proj Bash: allowed
```

Yêu cầu được gửi trước dòng cập nhật phiên để thiết bị chỉ phát một cảnh báo
thay vì hai. Nếu hết thời gian chờ hoặc hook biến mất, relay gửi `C 3f9a12cc`.

### Kiểm tra còn sống

Thiết bị coi relay là đã mất sau 15 giây không nhận được dòng nào. Khi đó nó bỏ
các yêu cầu đang chờ, làm xám danh sách phiên và hiện `linked - relay silent`.
Dòng tiếp theo bất kỳ sẽ khôi phục trạng thái.

## Hook tới relay (Unix socket)

Socket là `~/.agent-monitor/relay.sock`, trừ khi `AGENT_MONITOR_SOCKET` hoặc
`--socket` chỉ định khác. Thư mục có quyền 0700 và socket có quyền 0600.

Hook gửi một dòng JSON chứa một phần dữ liệu đầu vào của hook:
`hook_event_name`, `session_id`, `cwd`, `tool_name`, `tool_input`, `prompt`,
`message`, `notification_type`. Chuỗi bị cắt còn 600 ký tự, object còn 16 khoá
và danh sách còn 8 phần tử, vì đầu vào của tool có thể chứa cả file.

Chỉ `PermissionRequest` mới nhận phản hồi, cũng là một dòng JSON:

```json
{"decision": "allow"}
```

`decision` là `"allow"`, `"deny"` hoặc `null`. Với `allow` và `deny`, hook in ra
đúng định dạng Claude Code chờ từ hook `PermissionRequest`; với `null` nó không
in gì.

### Sự kiện hook ứng với trạng thái phiên thế nào

| Sự kiện hook | Trạng thái | Nội dung hiển thị |
| --- | --- | --- |
| `SessionStart` | rảnh | `ready` |
| `UserPromptSubmit` | đang chạy | Prompt |
| `PreToolUse`, `PostToolUse` | đang chạy | `<tool>: <tóm tắt>` |
| `PermissionRequest` | đang chờ | `allow <tool>?`, kèm một yêu cầu trên thiết bị |
| `Notification` (`permission_prompt`, `idle_prompt`, `elicitation_dialog`, `agent_needs_input`) | đang chờ | Nội dung thông báo |
| `Stop` | rảnh | `done` |
| `SessionEnd` | bị xoá | — |

Các loại thông báo và sự kiện khác bị bỏ qua.

Tóm tắt của một lệnh gọi tool là `command`, `file_path`, `notebook_path`,
`url`, `query`, `pattern` hoặc `prompt` của nó, lấy cái đầu tiên có mặt. Tool
không có trường nào trong số này được hiện dưới dạng các cặp `key=value`.

`AskUserQuestion` và `ExitPlanMode` được xử lý khác: chúng chỉ trả lời được
trên máy tính, nên phiên được đánh dấu đang chờ, nội dung hiển thị là câu hỏi
(hoặc `plan ready for review`), và không có yêu cầu cho phép/từ chối nào được
gửi tới thiết bị.
