<p align="right">
  <strong>Tiếng Việt</strong> · <a href="README.md">English</a>
</p>

# Tài liệu Agent Monitor

Agent monitor biến FoloToy AI Passport thành máy nhắn trạng thái cho Claude
Code: liệt kê các phiên đang chạy trên máy tính, báo khi một phiên chạy xong
hoặc cần bạn, và cho phép trả lời yêu cầu cấp quyền chạy tool bằng nút bấm.
[README gốc](../../README.vi.md) là hướng dẫn sử dụng; các trang dưới đây giải
thích cách hệ thống hoạt động và cách vận hành.

| Tài liệu | Đọc khi bạn muốn |
| --- | --- |
| [Kiến trúc](architecture.vi.md) | Hiểu các thành phần, luồng dữ liệu và vị trí từng phần mã |
| [Giao thức](protocol.vi.md) | Sửa hoặc mở rộng thông điệp giữa hook, relay và thiết bị |
| [Hướng dẫn relay](relay-guide.vi.md) | Cài đặt, chạy, cấu hình hoặc xử lý sự cố relay và hook |
| [Bảo mật](security.vi.md) | Biết kết nối bảo vệ được gì, chưa bảo vệ được gì, và kế hoạch tiếp theo |

## Tình trạng kiểm chứng

Những gì đã thực sự quan sát được trên phần cứng, phân biệt với những gì chỉ
mới được test tự động:

| Hành vi | Tình trạng |
| --- | --- |
| Build và kiểm tra ảnh firmware gộp | Cổng kiểm tra tự động đạt |
| Giao thức, máy trạng thái, bảng phiên, hook, trình cài đặt | Host test đạt |
| Ghép đôi lần đầu bằng passkey trên macOS | Đã kiểm chứng trên thiết bị |
| Kết nối lại với máy tính đã ghép đôi mà không cần passkey | Đã kiểm chứng trên thiết bị |
| Phiên Claude Code thật xuất hiện trên màn hình | Đã kiểm chứng trên thiết bị |
| Từ chối một yêu cầu từ thiết bị (sự kiện hook giả lập) | Đã kiểm chứng trên thiết bị |
| Cho phép một yêu cầu, âm báo, giảm sáng màn hình | Chưa kiểm chứng trên thiết bị |
| Yêu cầu của phiên thật: cho phép, từ chối, "quyết định trên máy tính" | Chưa kiểm chứng |
| Nội dung câu hỏi của `AskUserQuestion` trên thiết bị | Chưa kiểm chứng trên thiết bị |
| Chữ chạy, chọn phiên và trang chi tiết phiên | Chưa kiểm chứng trên thiết bị |
| Dấu tiếng Việt trên thiết bị | Chưa kiểm chứng trên thiết bị |

Có một điểm phụ thuộc vào hành vi của Claude Code mà tài liệu của nó không nêu
rõ: hook không in gì thì hộp thoại cấp quyền thông thường vẫn hiện. Xem
[Hướng dẫn relay](relay-guide.vi.md#những-điểm-chưa-chắc-chắn).
