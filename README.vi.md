[English](README.md) · **Tiếng Việt**

# FoloToy Agent Monitor

Máy nhắn trạng thái đeo được dành cho coding agent, xây dựng trên
[FoloToy AI Passport](https://github.com/FoloToy/ai-passport) (ESP32-C3, màn
hình 240 × 320, ba nút bấm).

Thiết bị cho biết từng phiên Claude Code trên máy tính của bạn đang làm gì, báo
khi một phiên chạy xong hoặc cần bạn, và cho phép trả lời yêu cầu cấp quyền
chạy tool bằng nút bấm vật lý.

```text
Hook của Claude Code ──► relay (trên máy tính) ══ BLE mã hoá ══► thiết bị
        ▲                                                           │
        └──────────────── cho phép / từ chối ◄──────────────────────┘
```

Thiết bị không bao giờ cản đường: khi không có thiết bị trong tầm sóng, không
có câu trả lời kịp thời, hoặc bạn bấm "quyết định trên máy tính", Claude Code
hỏi trên terminal y như khi không có dự án này.

## Thiết bị hiển thị gì

| Màn hình | Nội dung |
| --- | --- |
| **Agents** | Tối đa sáu phiên. Thanh màu: hổ phách = đang chạy, đỏ = đang chờ bạn, xanh lá = rảnh. Mỗi hàng hiện thư mục project, hoạt động hiện tại và thời gian ở trạng thái đó. Dòng hoạt động dài hơn hàng sẽ tự chạy để đọc được hết. |
| **Session** | Mở từ danh sách cho một phiên: phiên đang làm gì, prompt gần nhất của bạn, câu trả lời cuối của agent, các lệnh gọi tool gần đây và thư mục. Cuộn được khi dài. |
| **Permission** | Tự hiện khi agent xin chạy một tool: project, tên tool, và lệnh hoặc file liên quan. Câu hỏi có lựa chọn (`AskUserQuestion`) và duyệt kế hoạch không được đưa lên đây: phiên chuyển sang đỏ và bạn trả lời trên máy tính. |
| **Pairing** | Passkey sáu chữ số cần gõ trên máy tính ở lần đầu. |
| **Menu** | Bật/tắt âm thanh, huỷ ghép đôi. |

Phần đầu màn hình hiện trạng thái kết nối (`no link`, `securing link`,
`linked`, `linked - relay silent`) và mức pin.

### Điều khiển

| Ở đâu | Nút | Tác dụng |
| --- | --- | --- |
| Permission | **giữ OK** | Cho phép một lần |
| Permission | **DOWN** | Từ chối |
| Permission | **UP** | Để quyết định trên máy tính |
| Agents | **UP / DOWN** | Di chuyển vạch chọn giữa các phiên |
| Agents | **OK** | Mở phiên đang chọn |
| Agents | **giữ OK** | Mở menu |
| Session | **UP / DOWN** | Cuộn; giữ để cuộn liên tục |
| Session | **OK** | Quay lại |
| Menu | **UP / DOWN**, **OK** | Di chuyển, chọn |
| Menu → Unpair | **giữ OK** | Quên máy tính đã ghép đôi |

Cho phép đòi hỏi một lần giữ nút có chủ đích, và phím bị bỏ qua trong 0,7 giây
đầu sau khi yêu cầu xuất hiện, nên một lần bấm nhầm không thể duyệt một lệnh.
Màn hình giảm sáng sau 30 giây (hai phút ở trang của một phiên, vì trang đó để
đọc); lần bấm đầu tiên chỉ đánh thức. UP và DOWN có tác dụng ngay khi nhấn.

Chữ được hiển thị có dấu tiếng Việt; ký tự ngoài ASCII và tiếng Việt (chữ viết
khác, emoji) bị loại bỏ.

Âm báo: ba tiếng bíp ngắn cho yêu cầu cấp quyền, một tiếng khi agent đang chờ
bạn, hai tiếng cao dần khi agent chạy xong.

## Cài đặt

### 1. Flash firmware

Cần ESP-IDF 5.5.3 (xem
[environment setup](docs/development/engineering/environment-setup.md)).

```bash
./tools/validate.sh            # host test + build firmware
python -m esptool --chip esp32c3 -p <port> -b 460800 \
    write_flash 0x0 build/FoloToy-AI-Passport-full.bin
```

Flash ảnh gộp sẽ thay firmware trên thiết bị và có thể xoá dữ liệu đã lưu.

### 2. Chạy relay

```bash
python3 -m venv ~/.agent-monitor/venv
~/.agent-monitor/venv/bin/pip install -r tools/agent_monitor_relay/requirements.txt
~/.agent-monitor/venv/bin/python tools/agent_monitor_relay/relay.py
```

Lần đầu kết nối, macOS hỏi passkey: gõ sáu chữ số hiện trên thiết bị. Ứng dụng
terminal chạy relay cần quyền Bluetooth (System Settings → Privacy & Security →
Bluetooth). Các lần kết nối sau là tự động.

Tuỳ chọn: `--timeout <giây>` đặt thời gian một yêu cầu cấp quyền chờ trên thiết
bị trước khi máy tính hỏi (mặc định 45); `--no-ble` in dữ liệu gửi cho thiết bị
thay vì dùng Bluetooth, để thử hook khi không có thiết bị. Relay không tự chạy
lại sau khi khởi động lại máy. Xem
[hướng dẫn relay](docs/agent-monitor/relay-guide.vi.md) để biết mọi tuỳ chọn và
cách xử lý sự cố.

### 3. Cài hook

```bash
python3 tools/agent_monitor_relay/install_hooks.py
```

Lệnh này thêm một hook cho mỗi sự kiện vào `~/.claude/settings.json`, giữ nguyên
mọi thứ đã có và ghi một bản sao lưu bên cạnh. Dùng `--settings <file>` cho file
ở mức project và `--uninstall` để gỡ hook. Các phiên mở sau đó sẽ hiện trên
thiết bị.

Khi relay không chạy, mỗi hook thoát sau vài chục mili giây và không thay đổi
gì.

## Ghi chú bảo mật

- Kết nối BLE dùng LE Secure Connections với passkey hiện trên thiết bị, kèm
  bonding. Thiết bị từ chối dữ liệu giao thức trên mọi kết nối chưa được mã hoá
  và xác thực, và không bao giờ gửi trên kết nối như vậy.
- Tên phiên, prompt và dòng lệnh được gửi tới thiết bị. Chúng nằm trên kết nối
  mã hoá và chỉ được giữ trong RAM; không có gì được ghi vào flash ngoài bond và
  cài đặt âm thanh.
- Socket của relay nằm trong `~/.agent-monitor/` (quyền 0700), nên người dùng
  khác trên máy không chèn được sự kiện hay đọc được quyết định.
- **Hạn chế đã biết:** từ macOS, relay không kiểm tra được kết nối tới thiết bị
  có mã hoá hay không; nó dựa vào việc thiết bị ép buộc điều đó. Kẻ tấn công ở
  gần giả mạo địa chỉ Bluetooth của thiết bị khi thiết bị thật vắng mặt có thể
  gửi cho relay câu trả lời "cho phép" giả. Hãy dừng relay khi bạn không mang
  thiết bị bên mình, và giữ các phiên rủi ro cao ở hộp thoại trên terminal.
  Hướng vá đã định là xác thực quyết định ở tầng ứng dụng.

Mô hình đe doạ đầy đủ nằm ở [Bảo mật](docs/agent-monitor/security.vi.md).

## Giao thức truyền

Mỗi thông điệp là một dòng văn bản UTF-8, các trường cách nhau bằng tab, tối đa
240 byte. Định nghĩa trong [`main/agent_proto.h`](main/agent_proto.h) và được
phản chiếu trong
[`tools/agent_monitor_relay/protocol.py`](tools/agent_monitor_relay/protocol.py).

| Chiều | Dòng | Ý nghĩa |
| --- | --- | --- |
| relay → thiết bị | `H` | Heartbeat, mỗi 5 giây. Sau 15 giây im lặng, thiết bị bỏ các yêu cầu đang chờ và làm xám danh sách. |
| relay → thiết bị | `X` | Quên mọi phiên và yêu cầu (gửi trước một snapshot). |
| relay → thiết bị | `S <slot> <W\|A\|I\|E> <name> <detail>` | Phiên đang chạy / cần chú ý / rảnh / đã kết thúc. |
| relay → thiết bị | `P <id> <slot> <tool> <detail>` | Yêu cầu cấp quyền. |
| relay → thiết bị | `C <id>` | Yêu cầu không còn cần trả lời. |
| thiết bị → relay | `D <id> <A\|N\|S>` | Cho phép / từ chối / quyết định trên máy tính. |
| thiết bị → relay | `Q <slot>` / `Q -` | Gửi trang chi tiết của phiên này / trang đã đóng. |
| relay → thiết bị | `B <slot>`, `T <slot> <kind> <text>`, `F <slot>` | Một trang chi tiết: bắt đầu, các mục, kết thúc. |

Service GATT `a4e10001-6b1f-4c5e-9d2a-7f3c5e8b9a01`, characteristic ghi
`…0002…` (relay → thiết bị), characteristic notify `…0003…` (thiết bị → relay).
Thiết bị quảng bá với tên `AgentMon-XXXX`. Giới hạn của từng trường, trình tự
và định dạng socket giữa hook và relay nằm ở
[Giao thức](docs/agent-monitor/protocol.vi.md).

## Sơ đồ mã nguồn

```text
main/agent_proto.*   phân tích và tạo dòng giao thức (C thuần, có host test)
main/agent_model.*   phiên, hàng chờ yêu cầu, phím, giảm sáng (C thuần, có host test)
main/agent_ble.*     peripheral NimBLE, ghép đôi, bonding
main/agent_ui.*      màn hình LVGL
main/agent_sound.*   âm báo
assets/fonts/        bộ glyph tiếng Việt của Montserrat (OFL) và font nguồn
main/main.c          khởi động và task ứng dụng
components/bsp/      driver của bo mạch, giữ nguyên từ bản gốc upstream
tools/agent_monitor_relay/
    relay.py          server socket cho hook + client BLE
    hook.py           hook của Claude Code (chỉ dùng thư viện chuẩn)
    install_hooks.py  thêm/gỡ hook trong file settings
    protocol.py       giao thức và bảng phiên (có unit test)
```

Mã nguồn demo kiểm tra phần cứng của bản gốc (`main/demo_*.c`,
`main/ui_pixel*`) vẫn nằm trong repository để tham khảo nhưng không thuộc
firmware này.

## Kiểm thử

```bash
./tools/validate.sh --static     # kiểm tra repository, host test C, test của relay
./tools/validate.sh --firmware   # build bằng ESP-IDF và kiểm tra ảnh gộp
```

## Tài liệu

| Tài liệu | Nội dung |
| --- | --- |
| [Tổng quan và tình trạng kiểm chứng](docs/agent-monitor/README.vi.md) | Những gì đã và chưa được kiểm chứng trên phần cứng |
| [Kiến trúc](docs/agent-monitor/architecture.vi.md) | Thành phần, luồng dữ liệu, task, quy tắc của model |
| [Giao thức](docs/agent-monitor/protocol.vi.md) | Dòng BLE, định dạng socket, ánh xạ sự kiện hook |
| [Hướng dẫn relay](docs/agent-monitor/relay-guide.vi.md) | Cài đặt, chạy, hook, xử lý sự cố |
| [Bảo mật](docs/agent-monitor/security.vi.md) | Mô hình đe doạ và các hạn chế đã biết |

Các trang này có bản tiếng Anh và tiếng Việt. Tài liệu về bo mạch, BSP và build
dưới `docs/` đến từ dự án gốc
[FoloToy AI Passport](https://github.com/FoloToy/ai-passport); hướng dẫn phát
triển cho repository này nằm ở [`AGENTS.md`](AGENTS.md).
