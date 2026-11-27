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

Mỗi thông điệp là một dòng văn bản UTF-8, kết thúc bằng `\n`, các trường cách
nhau bằng `\t`, dài tối đa 240 byte không kể ký tự kết thúc. Mọi giới hạn độ
dài dưới đây tính bằng byte; một chữ tiếng Việt có dấu chiếm hai hoặc ba byte. Một lần ghi BLE có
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
| `B <slot>` | Bắt đầu trang chi tiết của một phiên |
| `T <slot> <kind> <text>` | Một mục của trang đó |
| `F <slot>` | Kết thúc trang. Tới lúc này thiết bị mới hiển thị, nên trang nhận dở không bao giờ hiện ra |

| Trường | Quy tắc |
| --- | --- |
| `slot` | Một chữ số, `0`–`5` |
| `state` | `W` đang chạy, `A` đang chờ người dùng, `I` rảnh, `E` đã kết thúc (xoá phiên) |
| `name` | Tối đa 19 byte; cũng dùng cho tên tool trong `P` |
| `detail` | Tối đa 95 byte trong `S` (tự chạy trên thiết bị khi rộng hơn hàng hiển thị), 183 trong `P`. Là trường cuối nên không được chứa tab; thiết bị đổi tab thành `?` |
| `id` | 1–9 chữ cái hoặc chữ số ASCII. Relay dùng 8 chữ số hex |
| `kind` | `N` hoạt động hiện tại, `P` prompt gần nhất, `R` câu trả lời cuối của agent, `H` một lệnh gọi tool trước đó, `D` thư mục làm việc |
| `text` | Tối đa 183 byte. Một trang chứa tối đa 8 mục; prompt hoặc câu trả lời dài được nối tiếp qua hai mục liền nhau cùng loại |

Thiết bị cắt bớt văn bản quá dài tại ranh giới ký tự và thay các byte điều
khiển cùng chuỗi UTF-8 sai bằng `?`. Mọi dòng sai định dạng khác đều bị bỏ qua.
Relay chỉ gửi những ký tự có trong font của thiết bị; xem
[Kiến trúc](architecture.vi.md#văn-bản-cho-màn-hình-nhỏ).

### Thông điệp từ thiết bị

| Dòng | Ý nghĩa |
| --- | --- |
| `D <id> A` | Cho phép |
| `D <id> N` | Từ chối |
| `D <id> S` | Bỏ qua: để máy tính hỏi. Gửi khi người dùng bấm UP, hoặc gửi ngay khi hàng chờ bốn yêu cầu của thiết bị đã đầy |
| `Q <slot>` | Người dùng mở trang chi tiết của phiên này; hãy gửi trang, và gửi lại mỗi khi phiên thay đổi |
| `Q -` | Trang chi tiết đã đóng; ngừng gửi |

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

Trang chi tiết:

```text
thiết bị → relay   Q 0
relay → thiết bị   B 0
relay → thiết bị   T 0 N Bash: idf.py build
relay → thiết bị   T 0 P build the firmware and fix any warnings
relay → thiết bị   T 0 H Edit: main/main.c
relay → thiết bị   T 0 D /Users/me/Projects/app
relay → thiết bị   F 0
…                                    trang được gửi lại khi phiên 0 thay đổi
thiết bị → relay   Q -
```

Với mỗi phiên, relay giữ prompt gần nhất, câu trả lời cuối (từ trường
`last_assistant_message` của hook `Stop`) và bốn lệnh gọi tool gần nhất. Prompt
mới sẽ xoá câu trả lời và các lệnh gọi tool của lượt trước. Không có gì được
gửi cho tới khi một trang được yêu cầu.

### Kiểm tra còn sống

Thiết bị coi relay là đã mất sau 15 giây không nhận được dòng nào. Khi đó nó bỏ
các yêu cầu đang chờ, làm xám danh sách phiên và hiện `linked - relay silent`.
Dòng tiếp theo bất kỳ sẽ khôi phục trạng thái.

## Hook tới relay (Unix socket)

Socket là `~/.agent-monitor/relay.sock`, trừ khi `AGENT_MONITOR_SOCKET` hoặc
`--socket` chỉ định khác. Thư mục có quyền 0700 và socket có quyền 0600.

Hook gửi một dòng JSON chứa một phần dữ liệu đầu vào của hook:
`hook_event_name`, `session_id`, `cwd`, `tool_name`, `tool_input`, `prompt`,
`message`, `notification_type`, `last_assistant_message`. Chuỗi bị cắt còn 1200 ký tự, object còn 16 khoá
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
