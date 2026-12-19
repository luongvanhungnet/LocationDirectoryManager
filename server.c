#include "common.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <sqlite3.h>
#include <stdarg.h>
#include <sys/stat.h>

#define SALT_SIZE 16
#define HASH_SIZE 32
#define HASH_ROUNDS 600000

// Danh muc hoat dong, ban sao luu va hop thu duoc luu rieng.
static const char schema[] =
    "CREATE TABLE IF NOT EXISTS accounts("
    " name TEXT PRIMARY KEY, salt BLOB NOT NULL, hash BLOB NOT NULL);"
    "CREATE TABLE IF NOT EXISTS places("
    " id INTEGER PRIMARY KEY AUTOINCREMENT, owner TEXT NOT NULL,"
    " name TEXT NOT NULL, category TEXT NOT NULL, address TEXT NOT NULL,"
    " sender TEXT NOT NULL DEFAULT '');"
    "CREATE INDEX IF NOT EXISTS places_owner ON places(owner);"
    "CREATE TABLE IF NOT EXISTS backups(owner TEXT PRIMARY KEY);"
    "CREATE TABLE IF NOT EXISTS backup_places(id INTEGER PRIMARY KEY,"
    " owner TEXT NOT NULL, name TEXT NOT NULL, category TEXT NOT NULL,"
    " address TEXT NOT NULL, sender TEXT NOT NULL);"
    "CREATE INDEX IF NOT EXISTS backup_owner ON backup_places(owner);"
    "CREATE TABLE IF NOT EXISTS shares("
    " id INTEGER PRIMARY KEY AUTOINCREMENT, recipient TEXT NOT NULL,"
    " sender TEXT NOT NULL, name TEXT NOT NULL, category TEXT NOT NULL,"
    " address TEXT NOT NULL, saved INTEGER NOT NULL DEFAULT 0);"
    "CREATE INDEX IF NOT EXISTS shares_recipient ON shares(recipient, saved);"
    "CREATE TRIGGER IF NOT EXISTS save_share AFTER UPDATE OF saved ON shares"
    " WHEN OLD.saved = 0 AND NEW.saved = 1 BEGIN"
    " INSERT INTO places(owner,name,category,address,sender)"
    " VALUES(NEW.recipient,NEW.name,NEW.category,NEW.address,NEW.sender); END;";

static int reply(int fd, char type, const char *format, ...) {
    char frame[SIZE] = {0};
    frame[0] = type;
    va_list args;
    va_start(args, format);
    vsnprintf(frame + 1, sizeof(frame) - 1, format, args);
    va_end(args);
    return transferFrame(fd, frame, 1);
}

static sqlite3_stmt *prepare(sqlite3 *db, const char *sql,
                             const char *first, const char *second) {
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK)
        return NULL;

    if ((first && sqlite3_bind_text(stmt, 1, first, -1, SQLITE_TRANSIENT) != SQLITE_OK) ||
        (second && sqlite3_bind_text(stmt, 2, second, -1, SQLITE_TRANSIENT) != SQLITE_OK)) {
        sqlite3_finalize(stmt);
        return NULL;
    }
    return stmt;
}

static int databaseError(int fd, sqlite3 *db) {
    fprintf(stderr, "SQLite: %s\n", sqlite3_errmsg(db));
    return reply(fd, 'M', "Không thể xử lý dữ liệu trên server.");
}

static int run(sqlite3 *db, const char *sql, const char *owner,
               const char *value) {
    sqlite3_stmt *stmt = prepare(db, sql, owner, value);
    if (!stmt)
        return -1;
    int status = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return status == SQLITE_DONE ? sqlite3_changes(db) : -1;
}

static int validUsername(const char *s) {
    size_t length = strlen(s);
    if (!length || length > 32)
        return 0;
    return strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == length;
}

static int validId(const char *s) {
    return *s >= '1' && *s <= '9' && strlen(s) <= 19 &&
           strspn(s, "0123456789") == strlen(s);
}

static int passwordHash(const char *password, const unsigned char *salt,
                        unsigned char *hash) {
    return PKCS5_PBKDF2_HMAC(password, (int)strlen(password), salt, SALT_SIZE,
                             HASH_ROUNDS, EVP_sha256(), HASH_SIZE, hash);
}

static int registerUser(int fd, sqlite3 *db, const char *name, const char *password) {
    if (!validUsername(name) || strlen(password) < 8)
        return reply(fd, 'M', "Tên tài khoản cần 1–32 ký tự ASCII (chữ, số, _); mật khẩu tối thiểu 8 byte.");

    unsigned char salt[SALT_SIZE], hash[HASH_SIZE];
    if (RAND_bytes(salt, sizeof(salt)) != 1 || passwordHash(password, salt, hash) != 1)
        return reply(fd, 'M', "Không thể tạo thông tin đăng nhập.");

    sqlite3_stmt *stmt = prepare(db,
        "INSERT OR IGNORE INTO accounts(name,salt,hash) VALUES(?1,?2,?3)", name, NULL);
    if (!stmt)
        return databaseError(fd, db);
    int status = sqlite3_bind_blob(stmt, 2, salt, sizeof(salt), SQLITE_TRANSIENT);
    if (status == SQLITE_OK)
        status = sqlite3_bind_blob(stmt, 3, hash, sizeof(hash), SQLITE_TRANSIENT);
    if (status == SQLITE_OK)
        status = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    OPENSSL_cleanse(hash, sizeof(hash));
    if (status != SQLITE_DONE)
        return databaseError(fd, db);
    return reply(fd, 'M', sqlite3_changes(db) ? "Đăng ký thành công." : "Tên tài khoản đã tồn tại.");
}

static int loginUser(int fd, sqlite3 *db, char *owner,
                     const char *name, const char *password) {
    sqlite3_stmt *stmt = prepare(db,
        "SELECT salt,hash FROM accounts WHERE name=?1", name, NULL);
    if (!stmt)
        return databaseError(fd, db);
    int status = sqlite3_step(stmt);
    unsigned char hash[HASH_SIZE];
    int matched = status == SQLITE_ROW &&
        sqlite3_column_bytes(stmt, 0) == SALT_SIZE &&
        sqlite3_column_bytes(stmt, 1) == HASH_SIZE &&
        passwordHash(password, sqlite3_column_blob(stmt, 0), hash) == 1 &&
        CRYPTO_memcmp(hash, sqlite3_column_blob(stmt, 1), HASH_SIZE) == 0;
    OPENSSL_cleanse(hash, sizeof(hash));
    sqlite3_finalize(stmt);

    if (status != SQLITE_DONE && status != SQLITE_ROW)
        return databaseError(fd, db);
    if (!matched)
        return reply(fd, 'M', "Tên tài khoản hoặc mật khẩu không đúng.");

    stmt = prepare(db, "SELECT COUNT(*) FROM shares WHERE recipient=?1 AND saved=0", name, NULL);
    if (!stmt)
        return databaseError(fd, db);
    status = sqlite3_step(stmt);
    long long count = status == SQLITE_ROW ? sqlite3_column_int64(stmt, 0) : 0;
    sqlite3_finalize(stmt);
    if (status != SQLITE_ROW)
        return databaseError(fd, db);

    strcpy(owner, name);
    if (reply(fd, 'L', "Đăng nhập thành công. Xin chào %s!", owner) < 0)
        return -1;
    return count ? reply(fd, 'M', "Bạn có %lld địa điểm mới do bạn bè chia sẻ. Xem mục 7.", count) : 0;
}

static int listPlaces(int fd, sqlite3 *db, const char *owner, int inbox) {
    const char *sql = inbox ?
        "SELECT id,name,category,address,sender FROM shares WHERE recipient=?1 AND saved=0 ORDER BY id" :
        "SELECT id,name,category,address,sender FROM places WHERE owner=?1 ORDER BY id";
    sqlite3_stmt *stmt = prepare(db, sql, owner, NULL);
    if (!stmt)
        return databaseError(fd, db);

    int status, empty = 1;
    while ((status = sqlite3_step(stmt)) == SQLITE_ROW) {
        empty = 0;
        const char *sender = (const char *)sqlite3_column_text(stmt, 4);
        if (reply(fd, 'M', "%lld | %s | %s | %s%s%s",
                  (long long)sqlite3_column_int64(stmt, 0),
                  sqlite3_column_text(stmt, 1), sqlite3_column_text(stmt, 2),
                  sqlite3_column_text(stmt, 3),
                  *sender ? " | Chia sẻ bởi @" : "", sender) < 0) {
            sqlite3_finalize(stmt);
            return -1;
        }
    }
    sqlite3_finalize(stmt);
    if (status != SQLITE_DONE)
        return databaseError(fd, db);
    return empty ? reply(fd, 'M', inbox ? "Không có chia sẻ đang chờ." : "Danh mục trống.") : 0;
}

static int addPlace(int fd, sqlite3 *db, const char *owner, char **fields) {
    sqlite3_stmt *stmt = prepare(db,
        "INSERT INTO places(owner,name,category,address) VALUES(?1,?2,?3,?4)", owner, NULL);
    if (!stmt)
        return databaseError(fd, db);

    int status = SQLITE_OK;
    for (int i = 0; i < 3 && status == SQLITE_OK; i++)
        status = sqlite3_bind_text(stmt, i + 2, fields[i], -1, SQLITE_TRANSIENT);
    if (status == SQLITE_OK)
        status = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    if (status != SQLITE_DONE)
        return databaseError(fd, db);
    return reply(fd, 'M', "Đã thêm địa điểm.");
}

static int snapshot(int fd, sqlite3 *db, const char *owner, int restore) {
    if (sqlite3_exec(db, "BEGIN IMMEDIATE", NULL, NULL, NULL) != SQLITE_OK)
        return databaseError(fd, db);

    int status;
    if (restore) {
        sqlite3_stmt *stmt = prepare(db, "SELECT 1 FROM backups WHERE owner=?1", owner, NULL);
        status = stmt ? sqlite3_step(stmt) : SQLITE_ERROR;
        sqlite3_finalize(stmt);
        if (status == SQLITE_DONE) {
            sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
            return reply(fd, 'M', "Bạn chưa có bản sao lưu.");
        }
        status = status == SQLITE_ROW &&
            run(db, "DELETE FROM places WHERE owner=?1", owner, NULL) >= 0 &&
            run(db, "INSERT INTO places(id,owner,name,category,address,sender)"
                    " SELECT id,owner,name,category,address,sender FROM backup_places WHERE owner=?1",
                owner, NULL) >= 0;
    } else {
        status = run(db, "INSERT OR IGNORE INTO backups(owner) VALUES(?1)", owner, NULL) >= 0 &&
            run(db, "DELETE FROM backup_places WHERE owner=?1", owner, NULL) >= 0 &&
            run(db, "INSERT INTO backup_places(id,owner,name,category,address,sender)"
                    " SELECT id,owner,name,category,address,sender FROM places WHERE owner=?1 ORDER BY id",
                owner, NULL) >= 0;
    }
    if (!status || sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
        return databaseError(fd, db);
    }
    return reply(fd, 'M', restore ? "Đã phục hồi danh mục." : "Đã sao lưu danh mục.");
}

static int changePlace(int fd, sqlite3 *db, const char *owner, const char *command,
                       const char *id, const char *recipient) {
    if (!validId(id))
        return reply(fd, 'M', "Mã không hợp lệ.");
    int changes;
    const char *success, *missing;
    if (!strcmp(command, "DELETE")) {
        changes = run(db, "DELETE FROM places WHERE owner=?1 AND id=?2", owner, id);
        success = "Đã xóa địa điểm.";
        missing = "Không tìm thấy địa điểm trong danh mục.";
    } else if (!strcmp(command, "SAVE")) {
        changes = run(db, "UPDATE shares SET saved=1 WHERE recipient=?1 AND id=?2 AND saved=0", owner, id);
        success = "Đã lưu địa điểm được chia sẻ vào danh mục.";
        missing = "Không tìm thấy chia sẻ đang chờ với mã này.";
    } else {
        if (*recipient == '@')
            recipient++;
        if (!validUsername(recipient) || !strcmp(owner, recipient))
            return reply(fd, 'M', "Hãy chọn tên tài khoản của một người bạn.");
        sqlite3_stmt *stmt = prepare(db,
            "INSERT INTO shares(recipient,sender,name,category,address)"
            " SELECT ?3,owner,name,category,address FROM places"
            " WHERE owner=?1 AND id=?2 AND EXISTS(SELECT 1 FROM accounts WHERE name=?3)",
            owner, id);
        if (!stmt)
            return databaseError(fd, db);
        int status = sqlite3_bind_text(stmt, 3, recipient, -1, SQLITE_TRANSIENT);
        if (status == SQLITE_OK)
            status = sqlite3_step(stmt);
        sqlite3_finalize(stmt);
        changes = status == SQLITE_DONE ? sqlite3_changes(db) : -1;
        success = "Đã chia sẻ địa điểm.";
        missing = "Không tìm thấy địa điểm trong danh mục hoặc tài khoản bạn bè.";
    }
    return changes < 0 ? databaseError(fd, db) : reply(fd, 'M', changes ? success : missing);
}

static int handleRequest(int fd, sqlite3 *db, char *owner, char *frame) {
    char *fields[4];
    int count = 0;
    char *cursor = frame;
    while (cursor && count < 4) {
        fields[count++] = strsep(&cursor, "\t");
        size_t length = strlen(fields[count - 1]);
        if (!length || length >= FIELD_SIZE)
            return reply(fd, 'M', "Trường dữ liệu trống hoặc quá dài.");
        for (size_t i = 0; i < length; i++)
            if (iscntrl((unsigned char)fields[count - 1][i]))
                return reply(fd, 'M', "Dữ liệu chứa ký tự điều khiển.");
    }
    if (cursor)
        return reply(fd, 'M', "Yêu cầu có quá nhiều trường.");

    const char *command = fields[0];
    if (!*owner) {
        if (count == 3 && !strcmp(command, "REGISTER"))
            return registerUser(fd, db, fields[1], fields[2]);
        if (count == 3 && !strcmp(command, "LOGIN"))
            return loginUser(fd, db, owner, fields[1], fields[2]);
        return reply(fd, 'M', "Hãy đăng ký hoặc đăng nhập.");
    }

    if (count == 1) {
        if (!strcmp(command, "LOGOUT")) {
            *owner = '\0';
            return reply(fd, 'O', "Đã đăng xuất.");
        }
        if (!strcmp(command, "LIST") || !strcmp(command, "INBOX"))
            return listPlaces(fd, db, owner, !strcmp(command, "INBOX"));
        if (!strcmp(command, "BACKUP") || !strcmp(command, "RESTORE"))
            return snapshot(fd, db, owner, !strcmp(command, "RESTORE"));
    }
    if (count == 4 && !strcmp(command, "ADD"))
        return addPlace(fd, db, owner, fields + 1);
    if (count == 2 && (!strcmp(command, "DELETE") || !strcmp(command, "SAVE")))
        return changePlace(fd, db, owner, command, fields[1], NULL);
    if (count == 3 && !strcmp(command, "SHARE"))
        return changePlace(fd, db, owner, command, fields[1], fields[2]);
    return reply(fd, 'M', "Yêu cầu không hợp lệ.");
}

static sqlite3 *openDatabase(void) {
    sqlite3 *db = NULL;
    if (sqlite3_open("places.db", &db) != SQLITE_OK) {
        fprintf(stderr, "Không mở được places.db: %s\n", db ? sqlite3_errmsg(db) : "SQLite");
        sqlite3_close(db);
        return NULL;
    }
    sqlite3_busy_timeout(db, 5000);
    return db;
}

typedef struct {
    int fd;
    char owner[33];
} ClientSession;

static void removeClient(struct pollfd *fds, ClientSession *clients, nfds_t *nfds, nfds_t index) {
    close(fds[index].fd);
    OPENSSL_cleanse(clients[index].owner, sizeof(clients[index].owner));
    if (index < *nfds - 1) {
        fds[index] = fds[*nfds - 1];
        clients[index] = clients[*nfds - 1];
    }
    (*nfds)--;
}

int main(int argc, char *argv[]) {
    int port = argc == 2 ? parsePort(argv[1]) : 0;
    if (!port) {
        fprintf(stderr, "Cách dùng: ./server Port_Number\n");
        return 1;
    }

    umask(0077);
    signal(SIGPIPE, SIG_IGN);
    sqlite3 *db = openDatabase();
    if (!db)
        return 1;
    int status = sqlite3_exec(db, schema, NULL, NULL, NULL);
    if (status != SQLITE_OK) {
        fprintf(stderr, "SQLite: %s\n", sqlite3_errmsg(db));
        sqlite3_close(db);
        return 1;
    }

    int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0) {
        perror("socket");
        sqlite3_close(db);
        return 1;
    }

    int reuse = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    struct sockaddr_in address = {0};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(port);
    if (bind(server, (struct sockaddr *)&address, sizeof(address)) < 0 ||
        listen(server, 10) < 0 ||
        setNonBlocking(server) < 0) {
        perror("bind/listen");
        close(server);
        sqlite3_close(db);
        return 1;
    }

    nfds_t capacity = 64;
    nfds_t nfds = 1;
    struct pollfd *fds = calloc(capacity, sizeof(*fds));
    ClientSession *clients = calloc(capacity, sizeof(*clients));
    if (!fds || !clients) {
        free(fds);
        free(clients);
        close(server);
        sqlite3_close(db);
        return 1;
    }

    fds[0].fd = server;
    fds[0].events = POLLIN;

    printf("Server đang chạy trên cổng %d.\n", port);
    fflush(stdout);
    while (1) {
        int ready = poll(fds, nfds, -1);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            perror("poll");
            break;
        }

        if (fds[0].revents & POLLIN) {
            while (1) {
                int fd = accept(server, NULL, NULL);
                if (fd < 0) {
                    if (errno == EAGAIN || errno == EWOULDBLOCK)
                        break;
                    if (errno == EINTR)
                        continue;
                    perror("accept");
                    break;
                }
                if (setNonBlocking(fd) < 0) {
                    close(fd);
                    continue;
                }
                if (nfds == capacity) {
                    nfds_t newCap = capacity * 2;
                    struct pollfd *newFds = realloc(fds, newCap * sizeof(*fds));
                    ClientSession *newClients = realloc(clients, newCap * sizeof(*clients));
                    if (!newFds || !newClients) {
                        if (newFds)
                            fds = newFds;
                        if (newClients)
                            clients = newClients;
                        close(fd);
                        continue;
                    }
                    fds = newFds;
                    clients = newClients;
                    capacity = newCap;
                }
                fds[nfds].fd = fd;
                fds[nfds].events = POLLIN;
                fds[nfds].revents = 0;
                clients[nfds].fd = fd;
                clients[nfds].owner[0] = '\0';
                nfds++;
            }
        }

        for (nfds_t i = 1; i < nfds; ) {
            if (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                removeClient(fds, clients, &nfds, i);
                continue;
            }
            if (fds[i].revents & POLLIN) {
                char frame[SIZE];
                if (transferFrame(fds[i].fd, frame, 0) < 0) {
                    removeClient(fds, clients, &nfds, i);
                    continue;
                }
                int result = handleRequest(fds[i].fd, db, clients[i].owner, frame);
                OPENSSL_cleanse(frame, sizeof(frame));
                if (result < 0 || reply(fds[i].fd, 'E', "") < 0) {
                    removeClient(fds, clients, &nfds, i);
                    continue;
                }
            }
            i++;
        }
    }

    for (nfds_t i = 1; i < nfds; i++) {
        close(fds[i].fd);
        OPENSSL_cleanse(clients[i].owner, sizeof(clients[i].owner));
    }
    free(fds);
    free(clients);
    close(server);
    sqlite3_close(db);
    return 1;
}
