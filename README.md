# Quản lý danh mục địa điểm

Ứng dụng dòng lệnh tiếng Việt viết bằng C. Client và server giao tiếp qua TCP/IPv4. Server lưu tài khoản, danh mục, bản sao lưu và hộp thư chia sẻ trong tệp places.db tại thư mục chạy server.

## Biên dịch và chạy trên Ubuntu

    sudo apt install build-essential libsqlite3-dev libssl-dev
    make
    ./server 5500

Mở terminal khác trong cùng thư mục.

    ./client 127.0.0.1 5500

Có thể mở thêm client để thử với hai tài khoản cùng lúc. Với client trên máy khác, dùng địa chỉ IPv4 của máy server. Kết nối TCP hiện truyền dữ liệu trực tiếp và phù hợp để chạy cục bộ hoặc trên mạng thực hành tin cậy.

## Sử dụng

1. Đăng ký rồi đăng nhập. Tên tài khoản có 1–32 ký tự ASCII gồm chữ cái, chữ số hoặc dấu gạch dưới. Mật khẩu tối thiểu 8 byte.
2. Thêm địa điểm bằng tên, danh mục và địa chỉ. Mỗi trường nhập tối đa 255 byte UTF-8. Danh mục là văn bản tự nhập, ví dụ Ăn uống, Cà phê, Rạp phim hoặc Thời trang.
3. Chọn **Sao lưu danh mục** để lưu ảnh chụp danh mục cá nhân trên server. Lần sao lưu sau ghi đè bản cũ. **Phục hồi danh mục** thay thế danh mục hiện tại bằng bản gần nhất sau khi xác nhận; hộp thư chia sẻ vẫn hoạt động độc lập.
4. Để chia sẻ, lấy mã từ **Xem danh mục** rồi nhập mã và tên tài khoản bạn bè, ví dụ @lan.
5. Khi bạn bè đăng nhập, server thông báo số chia sẻ đang chờ. Người nhận mở mục 7 để xem, rồi nhập mã chia sẻ ở mục 8 để lưu. Mục đã lưu hiển thị **Chia sẻ bởi @tên** trong danh mục cá nhân.

Mật khẩu được lưu dưới dạng PBKDF2-HMAC-SHA256 với salt riêng cho từng tài khoản. Tệp places.db được tạo tự động. Lệnh make clean chỉ xóa chương trình đã biên dịch.
