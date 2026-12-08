#include "app.hpp"
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QStandardPaths>
#include <QUuid>
using ldm::Json;
QString App::foldSearchText(const QString &text) const {
    const auto decomposed = text.toCaseFolded().normalized(QString::NormalizationForm_D);
    QString folded;
    folded.reserve(decomposed.size());
    for (const QChar character : decomposed) {
        if (!character.isMark())
            folded += character == QChar(u'\u0111') ? QChar(u'd') : character;
    }
    return folded;
}

App::~App() {
    // QSslSocket is destroyed after the callback map (reverse member order).
    // Disconnect its signals before it can emit disconnected during teardown.
    QObject::disconnect(&socket, nullptr, this, nullptr);
    socket.abort();
}
static QVariant variant(const Json &j) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(j.dump())).toVariant();
}
App::App(QObject *parent) : QObject(parent) {
    auto path = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir().mkpath(path);
    db = QSqlDatabase::addDatabase("QSQLITE");
    db.setDatabaseName(path + "/places.sqlite");
    if (!db.open()) {
        fail(db.lastError().text());
        return;
    }
    QSqlQuery q(db);
    q.exec("PRAGMA journal_mode=WAL");
    if (!q.exec("CREATE TABLE IF NOT EXISTS places(account TEXT,id TEXT,data TEXT NOT NULL,dirty "
                "INTEGER NOT NULL,PRIMARY KEY(account,id))"))
        fail(q.lastError().text());
    connect(&socket, &QSslSocket::encrypted, this, [this] {
        message = "Đã kết nối TLS 1.3";
        emit changed();
    });
    connect(&socket, &QSslSocket::readyRead, this, [this] {
        auto bytes = socket.readAll();
        try {
            for (auto &r : decoder.feed(bytes.data(), bytes.size())) {
                auto id = r.at("id").get<quint64>();
                auto it = callbacks.find(id);
                if (it == callbacks.end())
                    continue;
                auto cb = std::move(it->second);
                callbacks.erase(it);
                if (!r.value("ok", false)) {
                    syncing = false;
                    fail(QString::fromStdString(r.value("error", std::string("Lỗi máy chủ"))));
                } else if (cb)
                    cb(r["data"]);
            }
        } catch (const std::exception &e) {
            fail(e.what());
            socket.abort();
        }
    });
    connect(&socket, &QSslSocket::disconnected, this, [this] {
        callbacks.clear();
        syncing = false;
        message = "Mất kết nối — có thể chỉnh sửa offline";
        emit changed();
    });
    connect(&socket, &QSslSocket::errorOccurred, this,
            [this](QAbstractSocket::SocketError) { fail(socket.errorString()); });
    timer.setInterval(15000);
    connect(&timer, &QTimer::timeout, this, [this] {
        if (online() && !token.isEmpty()) {
            sync();
            refreshNotifications();
        }
    });
    timer.start();
}
void App::fail(const QString &error) {
    message = error;
    emit changed();
}
void App::request(const std::string &op, Json data, Callback callback) {
    if (!online()) {
        fail("Cần kết nối máy chủ cho thao tác này");
        return;
    }
    auto id = ++sequence;
    Json r = {{"id", id}, {"op", op}, {"data", data}, {"token", token.toStdString()}};
    try {
        auto packet = ldm::frame(r);
        callbacks[id] = std::move(callback);
        socket.write(packet.data(), packet.size());
        QTimer::singleShot(15000, this, [this, id] {
            if (callbacks.erase(id)) {
                syncing = false;
                fail("Máy chủ không phản hồi. Hãy kết nối lại.");
                socket.abort();
            }
        });
    } catch (const std::exception &e) {
        fail(e.what());
    }
}
void App::connectServer(QString host, int port, QString caPath) {
    socket.abort();
    decoder = ldm::Decoder();
    callbacks.clear();
    auto config = QSslConfiguration::defaultConfiguration();
    config.setProtocol(QSsl::TlsV1_3OrLater);
    config.setPeerVerifyMode(QSslSocket::VerifyPeer);
    if (!caPath.isEmpty()) {
        QFile file(caPath);
        if (!file.open(QIODevice::ReadOnly)) {
            fail("Không mở được chứng chỉ CA");
            return;
        }
        auto certs = QSslCertificate::fromData(file.readAll());
        if (certs.isEmpty()) {
            fail("Chứng chỉ CA không hợp lệ");
            return;
        }
        config.setCaCertificates(certs);
    }
    socket.setSslConfiguration(config);
    socket.connectToHostEncrypted(host, static_cast<quint16>(port));
}
void App::registerUser(QString u, QString p, QString n) {
    request("register",
            {{"username", u.toStdString()},
             {"password", p.toStdString()},
             {"display_name", n.toStdString()}},
            [this](const Json &) {
                message = "Đăng ký thành công. Hãy đăng nhập.";
                emit changed();
            });
}
void App::login(QString u, QString p) {
    request("login", {{"username", u.toStdString()}, {"password", p.toStdString()}},
            [this, u](const Json &r) {
                token = QString::fromStdString(r.at("token"));
                account = u;
                loggedIn = true;
                message = QString("Đăng nhập thành công · %1 chia sẻ mới")
                              .arg(r.at("pending_shares").get<int>());
                emit changed();
                sync();
                refreshNotifications();
                listBackups();
            });
}
void App::openOffline(QString u) {
    if (u.trimmed().isEmpty()) {
        fail("Nhập tên tài khoản đã lưu trên máy");
        return;
    }
    token.clear();
    account = u;
    loggedIn = true;
    message = "Chế độ offline: dữ liệu cục bộ của " + u;
    emit changed();
}
void App::logout() {
    callbacks.clear();
    syncing = false;
    if (online() && !token.isEmpty())
        request("logout", Json::object());
    token.clear();
    account.clear();
    loggedIn = false;
    notices.clear();
    archives.clear();
    people.clear();
    emit changed();
}
QVariantList App::places() const {
    QVariantList result;
    if (account.isEmpty())
        return result;
    QSqlQuery q(db);
    q.prepare("SELECT data FROM places WHERE account=? ORDER BY id");
    q.addBindValue(account);
    q.exec();
    while (q.next()) {
        auto j = Json::parse(q.value(0).toString().toStdString());
        if (!j.value("deleted", false))
            result.push_back(variant(j));
    }
    return result;
}
void App::writePlace(const Json &j, bool dirty) {
    QSqlQuery q(db);
    q.prepare("INSERT INTO places(account,id,data,dirty) VALUES(?,?,?,?) ON CONFLICT(account,id) "
              "DO UPDATE SET data=excluded.data,dirty=excluded.dirty");
    q.addBindValue(account);
    q.addBindValue(QString::fromStdString(j.at("id")));
    q.addBindValue(QString::fromStdString(j.dump()));
    q.addBindValue(dirty ? 1 : 0);
    if (!q.exec())
        fail(q.lastError().text());
}
void App::savePlace(QString id, QString name, QString category, QString address, QString notes,
                    QString tags, bool favorite) {
    if (!loggedIn || name.trimmed().isEmpty() || category.trimmed().isEmpty()) {
        fail("Tên và danh mục không được để trống");
        return;
    }
    Json j = Json::object();
    if (!id.isEmpty()) {
        QSqlQuery q(db);
        q.prepare("SELECT data FROM places WHERE account=? AND id=?");
        q.addBindValue(account);
        q.addBindValue(id);
        q.exec();
        if (q.next())
            j = Json::parse(q.value(0).toString().toStdString());
    }
    if (id.isEmpty())
        id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    j["id"] = id.toStdString();
    j["name"] = name.toStdString();
    j["category"] = category.toStdString();
    j["address"] = address.toStdString();
    j["notes"] = notes.toStdString();
    j["tags"] = tags.toStdString();
    j["favorite"] = favorite;
    j["deleted"] = false;
    if (!j.contains("revision"))
        j["revision"] = 0;
    writePlace(j, true);
    message = "Đã lưu trên máy";
    emit changed();
    sync();
}
void App::deletePlace(QString id) {
    QSqlQuery q(db);
    q.prepare("SELECT data FROM places WHERE account=? AND id=?");
    q.addBindValue(account);
    q.addBindValue(id);
    q.exec();
    if (q.next()) {
        auto j = Json::parse(q.value(0).toString().toStdString());
        j["deleted"] = true;
        writePlace(j, true);
        emit changed();
        sync();
    }
}
void App::sync() {
    if (!online() || token.isEmpty() || syncing)
        return;
    Json changes = Json::array();
    QSqlQuery q(db);
    q.prepare("SELECT data FROM places WHERE account=? AND dirty=1 LIMIT 500");
    q.addBindValue(account);
    q.exec();
    while (q.next())
        changes.push_back(Json::parse(q.value(0).toString().toStdString()));
    syncing = true;
    auto owner = account;
    request("sync", {{"changes", changes}}, [this, changes, owner](const Json &r) {
        syncing = false;
        if (account != owner)
            return;
        db.transaction();
        // Never overwrite a local edit made while the sync request was in flight.
        int conflicts = 0;
        for (auto server : r.at("places")) {
            QSqlQuery local(db);
            local.prepare("SELECT data,dirty FROM places WHERE account=? AND id=?");
            local.addBindValue(account);
            local.addBindValue(QString::fromStdString(server.at("id")));
            local.exec();
            bool keep = false;
            if (local.next() && local.value(1).toInt()) {
                auto current = Json::parse(local.value(0).toString().toStdString());
                auto sent = std::find_if(changes.begin(), changes.end(),
                                         [&](const Json &x) { return x["id"] == server["id"]; });
                bool conflict = std::find(r["conflicts"].begin(), r["conflicts"].end(),
                                          server["id"]) != r["conflicts"].end();
                if (sent == changes.end())
                    keep = true;
                else if (conflict) {
                    auto copy = current;
                    copy["id"] = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
                    copy["revision"] = 0;
                    copy["name"] = copy.value("name", std::string()) + " (bản xung đột)";
                    copy.erase("shared_by");
                    writePlace(copy, true);
                    conflicts++;
                } else if (current != *sent) {
                    current["revision"] = server["revision"];
                    writePlace(current, true);
                    keep = true;
                }
            }
            if (!keep)
                writePlace(server, false);
        }
        if (!db.commit())
            fail(db.lastError().text());
        else {
            message = conflicts ? "Đã giữ cả hai bản khi xung đột" : "Đã đồng bộ";
            emit changed();
        }
    });
}
void App::share(QString id, QString user) {
    request("share", {{"place_id", id.toStdString()}, {"username", user.toStdString()}},
            [this](const Json &) {
                message = "Đã chia sẻ địa điểm";
                emit changed();
            });
}
void App::respond(qint64 id, bool accept) {
    request("share.respond", {{"id", id}, {"accept", accept}}, [this](const Json &) {
        refreshNotifications();
        sync();
    });
}
void App::refreshNotifications() {
    if (token.isEmpty())
        return;
    request("notifications", Json::object(), [this](const Json &r) {
        notices = variant(r).toList();
        emit changed();
    });
}
void App::createBackup() {
    if (syncing) {
        fail("Chờ đồng bộ hoàn tất rồi sao lưu");
        return;
    }
    QSqlQuery q(db);
    q.prepare("SELECT count(*) FROM places WHERE account=? AND dirty=1");
    q.addBindValue(account);
    q.exec();
    q.next();
    if (q.value(0).toInt()) {
        sync();
        fail("Đang đồng bộ. Hãy sao lưu sau khi hoàn tất.");
        return;
    }
    request("backup.create", Json::object(), [this](const Json &) {
        message = "Đã sao lưu trên máy chủ";
        listBackups();
    });
}
void App::listBackups() {
    request("backup.list", Json::object(), [this](const Json &r) {
        archives = variant(r).toList();
        emit changed();
    });
}
void App::restore(qint64 id) {
    if (syncing) {
        fail("Chờ đồng bộ hoàn tất trước khi khôi phục");
        return;
    }
    request("backup.restore", {{"id", id}}, [this](const Json &) {
        QSqlQuery q(db);
        q.prepare("DELETE FROM places WHERE account=?");
        q.addBindValue(account);
        q.exec();
        sync();
    });
}
void App::searchUsers(QString q) {
    request("users.search", {{"query", q.toStdString()}}, [this](const Json &r) {
        people = variant(r).toList();
        emit changed();
    });
}
void App::updateProfile(QString n) {
    request("profile", {{"display_name", n.toStdString()}}, [this](const Json &) {
        message = "Đã cập nhật hồ sơ";
        emit changed();
    });
}
