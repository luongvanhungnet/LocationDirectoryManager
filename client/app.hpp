#pragma once
#include "shared/protocol/frame.hpp"
#include <QObject>
#include <QSqlDatabase>
#include <QSslSocket>
#include <QTimer>
#include <QVariantList>
#include <functional>
#include <map>
class App : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool online READ online NOTIFY changed)
    Q_PROPERTY(bool authenticated READ authenticated NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QVariantList places READ places NOTIFY changed)
    Q_PROPERTY(QVariantList notifications READ notifications NOTIFY changed)
    Q_PROPERTY(QVariantList backups READ backups NOTIFY changed)
    Q_PROPERTY(QVariantList users READ users NOTIFY changed)
    QSslSocket socket;
    QSqlDatabase db;
    ldm::Decoder decoder;
    QTimer timer;
    QString message = "Chưa kết nối", token, account;
    bool loggedIn = false, syncing = false;
    quint64 sequence = 0;
    QVariantList notices, archives, people;
    using Callback = std::function<void(const ldm::Json &)>;
    std::map<quint64, Callback> callbacks;
    void request(const std::string &op, ldm::Json data, Callback callback = {});
    void writePlace(const ldm::Json &place, bool dirty);
    void fail(const QString &error);

  public:
    explicit App(QObject *parent = nullptr);
    ~App() override;
    bool online() const {
        return socket.isEncrypted();
    }
    bool authenticated() const {
        return loggedIn;
    }
    QString status() const {
        return message;
    }
    QVariantList places() const;
    Q_INVOKABLE QString foldSearchText(const QString &text) const;
    QVariantList notifications() const {
        return notices;
    }
    QVariantList backups() const {
        return archives;
    }
    QVariantList users() const {
        return people;
    }
    Q_INVOKABLE void connectServer(QString host, int port, QString caPath);
    Q_INVOKABLE void registerUser(QString username, QString password, QString name);
    Q_INVOKABLE void login(QString username, QString password);
    Q_INVOKABLE void openOffline(QString username);
    Q_INVOKABLE void logout();
    Q_INVOKABLE void savePlace(QString id, QString name, QString category, QString address,
                               QString notes, QString tags, bool favorite);
    Q_INVOKABLE void deletePlace(QString id);
    Q_INVOKABLE void sync();
    Q_INVOKABLE void share(QString id, QString username);
    Q_INVOKABLE void respond(qint64 id, bool accept);
    Q_INVOKABLE void refreshNotifications();
    Q_INVOKABLE void createBackup();
    Q_INVOKABLE void listBackups();
    Q_INVOKABLE void restore(qint64 id);
    Q_INVOKABLE void searchUsers(QString query);
    Q_INVOKABLE void updateProfile(QString name);
  signals:
    void changed();
};
