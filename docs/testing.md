# Kết quả kiểm tra local

Ngày 17/11/2026, môi trường WSL Ubuntu 26.04, GCC 15.2, Qt 6.10.2,
PostgreSQL 18, OpenSSL 3.5.5, libpqxx 7.10.0.
Docker Ubuntu 24.04 + PostgreSQL 17 đã build thành công, chạy kiểm thử giao thức
trong image và khởi động Compose: database healthy, server nghe TLS ở cổng 7443.

| Kiểm tra | Kết quả |
|---|---|
| CMake/Ninja Debug: server, IPC worker, Qt client, load tester | Build thành công |
| Docker Compose Ubuntu 24.04 + PostgreSQL 17 | Build và khởi động thành công |
| GoogleTest framing (fragment/coalesce, UTF-8, oversize, malformed JSON) | 3/3 đạt |
| QtTest SQLite offline CRUD, cách ly tài khoản | Đạt |
| QtTest QSslSocket với server thật: đăng ký, đăng nhập, sync, sửa offline, backup | Đạt |
| Tích hợp TLS/PostgreSQL: quyền truy cập, chia sẻ, nhận/từ chối, thông báo khi login, revision, backup/restore, logout | Đạt |
| 100 kết nối TLS đồng thời, 300 yêu cầu profile (ngoài login/logout) | 300 thành công, 0 client lỗi |
| ASan/UBSan server + helper + bài tích hợp và tải | Đạt, không có báo cáo lỗi bộ nhớ |
| Valgrind server qua bài tích hợp và backend Qt | 0 lỗi, 0 byte definitely/indirectly/possibly lost |
| Qt/QML khởi động với QT_QPA_PLATFORM=offscreen | Khởi động được, duy trì event loop tới timeout |

Số đo tải local Debug khoảng 42–61 request profile/giây ở các lần chạy,
không phải benchmark production. Mỗi request hiện mở một kết nối DB và cùng tài khoản
được serialize; kết quả phụ thuộc mạnh vào máy, build và database.

Log sinh tại `build/integration.log`, `build/asan-integration.log`,
`build/valgrind-integration.log` và `build/valgrind.log` (không đưa vào source control).
CI đã cấu hình build/test ASan trên Ubuntu 24.04 và PostgreSQL 17;
chưa xác nhận CI từ xa hoặc build client Windows native trong phiên này.
