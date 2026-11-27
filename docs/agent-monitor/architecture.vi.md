<p align="right">
  <strong>Tiếng Việt</strong> · <a href="architecture.md">English</a>
</p>

# Kiến trúc Agent Monitor

## Các thành phần

```text
┌──────────── máy tính ──────────────┐            ┌───────── thiết bị ─────────┐
│ Phiên Claude Code                  │            │ ESP32-C3, 240x320, 3 nút   │
│   └─ hook.py  (chạy mỗi sự kiện)   │            │                            │
│        │ dòng JSON, Unix socket    │            │  agent_ble   kết nối NimBLE│
│        ▼                           │            │      │ các dòng            │
│ relay.py                           │   BLE      │      ▼                     │
│   ├─ SessionTable (protocol.py)    │  mã hoá    │  main.c      task ứng dụng │
│   ├─ yêu cầu cấp quyền đang chờ    │◄──────────►│      │ sự kiện / hiệu ứng  │
│   └─ BleLink (bleak)               │            │      ▼                     │
└────────────────────────────────────┘            │  agent_model máy trạng thái│
                                                  │  agent_ui    màn hình LVGL │
                                                  │  agent_sound âm báo        │
                                                  └────────────────────────────┘
```

Relay giữ dữ liệu gốc về các phiên. Thiết bị chỉ là màn hình và ba nút bấm: nó
không lưu gì về phiên vào flash và dựng lại toàn bộ từ một snapshot mỗi khi kết
nối được thiết lập.

## Luồng dữ liệu

1. Claude Code chạy `hook.py` cho mỗi sự kiện hook. Hook chuyển một bản rút gọn
   của sự kiện tới Unix socket của relay rồi thoát ngay, trừ trường hợp yêu cầu
   cấp quyền.
2. Relay cập nhật `SessionTable` và đưa dòng phiên vừa đổi vào hàng chờ. Hàng
   chờ được gửi đi mỗi 0,25 giây; dòng mới hơn của cùng một phiên thay thế dòng
   cũ chưa gửi, nên một loạt lệnh gọi tool chỉ tốn một lần ghi.
3. Thiết bị phân tích từng dòng, cập nhật model và vẽ lại.
4. Với yêu cầu cấp quyền, relay gửi yêu cầu rồi chờ quyết định từ thiết bị,
   socket của hook đóng, hoặc hết thời gian chờ — cái nào đến trước thì dùng —
   sau đó trả lời hook.

## Firmware

| File | Nhiệm vụ | Phụ thuộc |
| --- | --- | --- |
| `main/agent_proto.*` | Phân tích và tạo dòng giao thức; ghép dòng từ luồng byte | Không có (C thuần) |
| `main/agent_model.*` | Phiên, hàng chờ yêu cầu, trạng thái kết nối, phím, menu, giảm sáng; trả về hiệu ứng | `agent_proto` |
| `main/agent_ble.*` | Peripheral NimBLE, ghép đôi, bonding, dịch vụ GATT | NimBLE, NVS |
| `main/agent_ui.*` | Màn hình LVGL vẽ từ model | LVGL |
| `main/agent_sound.*` | Âm báo trên task riêng | BSP audio |
| `main/main.c` | Khởi động, hàng đợi sự kiện, task ứng dụng | Tất cả ở trên, BSP |

`agent_proto` và `agent_model` không phụ thuộc ESP-IDF hay LVGL và được phủ bởi
host test (`tests/test_agent_proto.c`, `tests/test_agent_model.c`).

### Task và quyền sở hữu

| Task | Làm gì | Không được |
| --- | --- | --- |
| Task ứng dụng (`agent_app`) | Sở hữu model; áp dụng sự kiện; thực hiện hiệu ứng; vẽ khi giữ khoá LVGL | Chặn vì âm thanh |
| Task host NimBLE | Ghép dòng; đưa sự kiện kết nối và dòng vào hàng đợi | Chạm vào model hoặc LVGL |
| Task timer của nút bấm | Chuyển đổi và đưa sự kiện phím vào hàng đợi | Chặn hoặc chạm vào LVGL |
| Task âm thanh (`agent_sound`) | Phát các âm báo trong hàng chờ (ghi audio có chặn) | Chạm vào model |
| Task LVGL | Vẽ | — |

Mọi đầu vào đều đến model qua một hàng đợi duy nhất, nên model không cần khoá.
Mỗi hàm của model nhận thời gian hiện tại và trả về một `am_effects_t` mô tả
việc bên gọi phải làm: vẽ lại, đổi độ sáng, phát âm báo, gửi một dòng, lưu cài
đặt, hoặc huỷ ghép đôi. Nhờ vậy máy trạng thái test được mà không cần phần cứng.

Task host BLE chờ tối đa 300 ms để có chỗ trong hàng đợi. Vì relay ghi có phản
hồi, hàng đợi đầy sẽ làm chậm phản hồi đó và điều tiết tốc độ của relay thay vì
làm rơi dòng.

### Các quy tắc đáng biết của model

- Dòng giao thức bị bỏ qua nếu kết nối chưa được mã hoá và xác thực.
- Yêu cầu cấp quyền chiếm màn hình và đóng menu.
- Yêu cầu xếp thành hàng chờ bốn chỗ. Yêu cầu thứ năm được trả lời `skip` ngay
  để máy tính hỏi thay.
- Mất kết nối, hoặc 15 giây không nhận được dòng nào từ relay, sẽ xoá các yêu
  cầu đang chờ: khi đó không còn cách nào gửi quyết định đi.
- Phím bị bỏ qua trong 0,7 giây sau khi một yêu cầu lên đầu hàng chờ.
- Lần bấm đánh thức màn hình đang mờ không bao giờ kiêm luôn thao tác.
- Trang chi tiết của phiên được lấy về khi mở và chỉ giữ trong RAM. Nó tự đóng
  khi phiên kết thúc, khi mất kết nối hoặc mất relay, hay khi màn hình giảm
  sáng; yêu cầu cấp quyền che nó đi và nó hiện lại sau đó.

### Dữ liệu lưu lâu dài

Chỉ có hai thứ được ghi vào flash, đều trong NVS: bond BLE (do NimBLE ghi) và
cài đặt bật/tắt âm thanh (namespace `agentmon`, khoá `sound`).

## Relay

| File | Nhiệm vụ |
| --- | --- |
| `protocol.py` | Tạo dòng, làm sạch văn bản, tóm tắt tool, `SessionTable`. Không có I/O; có unit test |
| `relay.py` | Server Unix socket, client BLE, yêu cầu đang chờ, heartbeat |
| `hook.py` | Chính là hook. Chỉ dùng thư viện chuẩn để khởi động nhanh |
| `install_hooks.py` | Thêm hoặc gỡ hook trong file settings |

### Bảng phiên

Mỗi phiên Claude Code ứng với một trong sáu slot, nhận diện bằng `session_id`
và đặt tên theo thành phần cuối của thư mục làm việc. Khi hết slot, phiên mới
thay thế phiên đang rảnh và im lặng lâu nhất; nếu không có phiên nào rảnh thì
phiên mới không được hiển thị. Phiên im lặng 12 giờ sẽ bị loại, để xử lý trường
hợp terminal bị tắt mà không có `SessionEnd`.

Bảng nằm trong bộ nhớ. Khởi động lại relay sẽ xoá bảng; mỗi phiên hiện lại khi
có sự kiện tiếp theo.

### Văn bản cho màn hình nhỏ

Thiết bị vẽ được ASCII in được, các chữ Latin có dấu mà tiếng Việt dùng, và
một ít dấu câu (gạch ngang, ngoặc kép cong, dấu ba chấm). ASCII lấy từ font
Montserrat có sẵn của LVGL; phần còn lại lấy từ các bộ glyph con của cùng kiểu
chữ nằm trong `assets/fonts/`, tạo bằng `tools/gen-agent-monitor-fonts.sh`. Các
bộ con này là font chính vì chiều cao dòng của chúng đủ chỗ cho dấu chồng.

`protocol.clean()` giữ lại những gì thiết bị vẽ được. Ký tự khác sẽ bị bỏ dấu
nếu nhờ đó vẽ được, còn không thì thành dấu cách; khoảng trắng được gộp và văn
bản bị cắt theo giới hạn tính bằng byte UTF-8, tại ranh giới giữa các ký tự. Vì
vậy tab và xuống dòng không bao giờ xuất hiện bên trong một trường. Tập ký tự
vẽ được được khai báo ở hai nơi — trong script tạo font và trong
`DISPLAYABLE_RANGES` của `protocol.py` — và phải sửa cùng nhau.

Dòng chi tiết của phiên dài tối đa 95 byte; khi rộng hơn hàng hiển thị, nó tự
chạy vòng trên màn hình để đọc được hết. Các ký hiệu Markdown được gỡ khỏi câu
trả lời của agent trước khi hiện ở trang chi tiết.
