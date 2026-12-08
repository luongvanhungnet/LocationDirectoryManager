# Giao thức TCP/TLS

TLS tối thiểu 1.3, xác thực chứng chỉ và hostname. Không hỗ trợ plaintext.
Mỗi frame gồm **4 byte unsigned big-endian** biểu diễn số byte JSON UTF-8,
sau đó là JSON (tối đa 4 MiB). Một kết nối có thể chứa nhiều frame; frame có thể
bị chia giữa nhiều lần đọc. Giới hạn 32 yêu cầu chờ trên mỗi kết nối.

Request:
```json
{"id":1,"op":"login","data":{"username":"alice","password":"example-password"},"token":""}
```
Response:
```json
{"id":1,"ok":true,"data":{"token":"...","user_id":1,"display_name":"Alice","pending_shares":0}}
```
Lỗi: `{"id":1,"ok":false,"error":"..."}`. Chi tiết lỗi nội bộ chỉ ghi ở server.
Request phải là object, `id` là số nguyên không âm và `op` là string.
Request được thực hiện tuần tự trong một connection, song song giữa các connection.

| op | data | Kết quả |
|---|---|---|
| register | username, password, display_name | object rỗng |
| login | username, password | token, user_id, display_name, pending_shares |
| logout | {} | thu hồi token |
| profile | display_name tùy chọn | username, display_name |
| users.search | query | tối đa 20 tài khoản theo tiền tố |
| sync | changes: mảng place (tối đa 500) | places (kể cả tombstone), conflicts (id) |
| share | place_id, username | gửi bản chụp địa điểm |
| notifications | {} | id, sender, place, created_at |
| share.respond | id, accept: bool | chấp nhận/từ chối đúng một lần |
| backup.create | {} | id bản sao |
| backup.list | {} | tối đa 100 bản gần nhất: id, created_at, count |
| backup.restore | id | thay thế danh mục trong transaction |

Ngoại trừ register/login, mọi request cần token phiên hợp lệ (hết hạn sau 7 ngày).
Token sinh bằng CSPRNG libsodium, giữ trong RAM client, không ghi SQLite.
Mật khẩu hash Argon2id với salt ngẫu nhiên qua `crypto_pwhash_str`.

Place:
```json
{"id":"uuid","name":"Cà phê","category":"Cà phê","address":"Hà Nội","notes":"Yên tĩnh","tags":"cuối tuần","favorite":true,"revision":0,"deleted":false}
```
Server tăng revision khi ghi, chỉ chấp nhận revision khớp hiện tại. Client mới dùng 0.
Xóa là tombstone; không tái sử dụng revision sau restore. `shared_by` do server gán
khi nhận chia sẻ và được giữ qua chỉnh sửa. Chia sẻ là snapshot, không phải liên kết sống.

Client gửi các bản dirty, nhận trạng thái server và không ghi đè thao tác phát sinh
trong lúc chờ phản hồi. Khi xung đột, lưu thay đổi cục bộ dưới UUID mới có hậu tố
`(bản xung đột)` và lấy bản server về id gốc. Bản sao được đồng bộ ở lượt tiếp theo.
Mất kết nối: chỉnh sửa SQLite tiếp tục được giữ để gửi sau khi đăng nhập/kết nối lại.
Thông báo được lấy khi đăng nhập và polling mỗi 15 giây; chưa có server push.
