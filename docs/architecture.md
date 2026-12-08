# Kiến trúc và phạm vi

- `shared/protocol`: framing JSON độc lập Qt, tái sử dụng cho server, helper và load tester.
- `server/main.cpp`: POSIX nonblocking socket, level-triggered epoll, TLS state machine,
  giới hạn kết nối/hàng đợi, idle timeout, eventfd nhận kết quả từ worker.
- `server/core/thread_pool`: pthread pool 4 worker, hàng đợi có giới hạn.
  Chỉ reactor sở hữu SSL và client socket; worker không truy cập SSL.
- `server/service.cpp`: xác thực, profile, danh mục, chia sẻ, thông báo, sync, backup.
  Mỗi yêu cầu có kết nối libpqxx/transaction riêng. SQL truyền tham số; không nối input.
  Advisory transaction lock theo user bảo vệ thao tác cùng tài khoản.
- `server/core/ipc`: backup fork + exec helper độc lập, truyền frame qua socketpair.
  readv nhận IPC, writev ghi archive vào memfd, sendfile trả archive về parent.
  TLS trên mạng vẫn dùng SSL_read/SSL_write để bảo toàn mã hóa.
- `database/migrations`: schema PostgreSQL, index, ràng buộc chủ sở hữu và foreign key.
- `client/app.*`: Qt QObject bridge cho QML, QSslSocket, SQLite, outbox dirty,
  revision và giải quyết xung đột. Token chỉ ở RAM.
- `client/qml`: đăng ký/đăng nhập/offline, CRUD, bộ lọc, yêu thích, thẻ, chia sẻ,
  danh sách thông báo, xác nhận xóa/restore, hồ sơ và tìm bạn.

## Giới hạn hiện tại

Đây là bản triển khai cho bài tập/lab, cần đánh giá thêm trước khi vận hành công khai:

- Chưa có rate limit đăng nhập theo IP, reset mật khẩu/email hay MFA.
- SQLite cục bộ không mã hóa; mở offline bằng username trên máy cá nhân,
  không phải cơ chế xác thực người dùng hệ điều hành.
- Sync tải toàn bộ danh mục trong giới hạn frame 4 MiB; chưa có cursor/pagination.
- Thông báo polling, không có push realtime; admin monitoring qua stdout/log, chưa có dashboard.
- Backup lưu JSONB trong cùng PostgreSQL, không thay thế bản sao toàn DB ở hạ tầng.
- Migration ban đầu tự chạy với volume PostgreSQL mới; nâng cấp schema cần migration bổ sung.
- Truy vấn dùng kết nối DB riêng từng request; chưa có connection pool hoặc tự retry khi DB gián đoạn.
- Hàng đợi và số kết nối được giới hạn; chưa có quota lưu trữ theo tài khoản.
- Restore có xác nhận và thay thế danh mục; tránh chỉnh sửa tiếp trong thời gian restore.

## Kiểm thử

GoogleTest kiểm tra phân mảnh/gộp frame, UTF-8 và frame lỗi. QtTest kiểm tra CRUD
offline và cách ly danh mục tài khoản. Python integration chạy TLS thật, PostgreSQL
thật và server/helper thật để kiểm tra quyền, revision, chia sẻ, backup/restore.
`ldm-load` dùng C++/OpenSSL tạo nhiều kết nối TLS để đo lưu lượng và lỗi.
CI build có ASan/UBSan; Valgrind chạy riêng theo README.
