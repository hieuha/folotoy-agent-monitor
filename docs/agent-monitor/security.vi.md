<p align="right">
  <strong>Tiếng Việt</strong> · <a href="security.md">English</a>
</p>

# Bảo mật Agent Monitor

Thiết bị có thể phê duyệt lệnh mà agent chạy trên máy tính của bạn, nên đường
đi của một quyết định cần được mô tả rõ ràng.

## Những gì cần bảo vệ

| Tài sản | Lộ ra ở đâu |
| --- | --- |
| Quyết định (cho phép / từ chối) | Thiết bị → relay qua BLE; relay → hook qua Unix socket |
| Nội dung phiên: tên project, prompt, dòng lệnh | Hook → relay → thiết bị |
| Bond BLE | Flash của thiết bị (NVS) và kho khoá của máy tính |

## Thiết kế làm được gì

**Kết nối BLE.** Ghép đôi dùng LE Secure Connections có chống MITM: thiết bị
hiện một passkey và người dùng phải gõ nó trên máy tính. Legacy pairing bị tắt.
Bond được lưu lại nên các lần kết nối sau được mã hoá mà không cần hỏi.

**Thiết bị là bên ép buộc.** Characteristic ghi yêu cầu kết nối đã mã hoá và
xác thực ngay ở tầng GATT, và firmware kiểm tra lại trước khi nhận dữ liệu. Máy
trạng thái bỏ qua mọi dòng giao thức nếu kết nối không ở trạng thái đó, và
thiết bị không bao giờ gửi notification trên kết nối khác. Một thiết bị chưa
ghép đôi trong tầm sóng có thể kết nối, nhưng không đọc được nội dung phiên và
cũng không chèn được phiên hay yêu cầu.

**Phê duyệt có chủ đích.** Cho phép đòi hỏi giữ nút OK. Phím bị bỏ qua trong
0,7 giây sau khi yêu cầu xuất hiện, và lần bấm đánh thức màn hình đang mờ không
bao giờ kiêm thao tác. Từ chối và "quyết định trên máy tính" chỉ cần bấm một
lần vì bấm nhầm cũng vô hại.

**Lỗi thì trả về máy tính.** Không có thiết bị, mất kết nối, relay im lặng,
hàng chờ yêu cầu đầy, hết thời gian chờ, hay relay đã dừng đều để quyết định
lại cho hộp thoại thông thường trên máy tính. Không có gì được tự động duyệt.

**Socket cục bộ.** Socket của relay nằm trong thư mục có quyền 0700 và bản thân
nó có quyền 0600, nên người dùng khác trên máy không chèn được sự kiện hook hay
đọc được quyết định.

**Lưu trữ tối thiểu.** Thiết bị chỉ giữ nội dung phiên trong RAM. Relay chỉ giữ
trong bộ nhớ; ở mức log mặc định nó ghi tên tool và quyết định, không ghi dòng
lệnh.

## Thiết kế chưa làm được gì

**Relay không xác nhận được kết nối có mã hoá hay không.** macOS không cho ứng
dụng biết một kết nối BLE có được mã hoá không; relay dựa vào việc thiết bị từ
chối dữ liệu không mã hoá. Kẻ tấn công trong tầm sóng quảng bá giả làm thiết bị
— cùng tên hoặc giả mạo địa chỉ — khi thiết bị thật vắng mặt có thể nhận các
lần ghi của relay và trả về quyết định `allow` giả. Kẻ đó cũng nhận được nội
dung phiên mà relay gửi.

Cho tới khi vấn đề này được vá:

- Dừng relay khi bạn không mang thiết bị bên mình.
- Giữ các phiên có thể gây thiệt hại nghiêm trọng ở hộp thoại trên terminal,
  hoặc không cài hook `PermissionRequest` cho chúng.

Hướng vá đã định là xác thực ở tầng ứng dụng: một khoá chia sẻ trong lúc ghép
đôi, và mỗi quyết định mang một MAC có khoá tính trên mã yêu cầu cùng một nonce
do relay cấp.

**Thiết bị không có secure element.** Ai cầm được thiết bị đều có thể đọc flash
của nó, gồm cả bond. Hãy huỷ ghép đôi thiết bị bị mất trên máy tính.

**Tiến trình chạy dưới tài khoản của bạn được tin cậy.** Bất cứ thứ gì chạy
dưới tài khoản của bạn đều có thể kết nối tới socket của relay, đọc
`~/.claude/settings.json`, hoặc thao tác trực tiếp trên terminal. Relay không
phòng chống điều đó.

**Không có lịch sử phê duyệt.** Quyết định chỉ được relay ghi log, và chỉ tồn
tại chừng nào đầu ra của nó còn được giữ.

## Báo cáo lỗ hổng

Hãy báo riêng cho chủ repository thay vì mở issue công khai.
