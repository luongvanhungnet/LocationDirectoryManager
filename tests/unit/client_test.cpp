#include "app.hpp"
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>
#include <QtTest>
class OfflineTest : public QObject {
    Q_OBJECT
  private slots:
    void onlineFlow() {
        if (qEnvironmentVariableIsEmpty("LDM_TEST_PORT"))
            QSKIP("Run through tests/integration/test_flow.py for TLS integration");
        QStandardPaths::setTestModeEnabled(true);
        App app;
        auto user = "qt_" + QUuid::createUuid().toString(QUuid::Id128).left(16);
        app.connectServer("localhost", qEnvironmentVariableIntValue("LDM_TEST_PORT"),
                          qEnvironmentVariable("LDM_TEST_CERT"));
        QTRY_VERIFY_WITH_TIMEOUT(app.online(), 10000);
        app.registerUser(user, "qt_test_password_123", "Qt User");
        QTRY_VERIFY_WITH_TIMEOUT(app.status().contains("Đăng ký thành công"), 10000);
        app.login(user, "qt_test_password_123");
        QTRY_VERIFY_WITH_TIMEOUT(app.authenticated(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(app.status(), QString("Đã đồng bộ"), 10000);
        app.savePlace("", "Qt place", "Cà phê", "Hà Nội", "Offline", "test", true);
        QTRY_COMPARE_WITH_TIMEOUT(app.places()[0].toMap()["revision"].toInt(), 1, 10000);
        auto id = app.places()[0].toMap()["id"].toString();
        app.openOffline(user);
        app.savePlace(id, "Edited offline", "Cà phê", "Hà Nội", "", "test", true);
        app.login(user, "qt_test_password_123");
        QTRY_COMPARE_WITH_TIMEOUT(app.places()[0].toMap()["revision"].toInt(), 2, 10000);
        QCOMPARE(app.places()[0].toMap()["name"].toString(), QString("Edited offline"));
        app.createBackup();
        QTRY_COMPARE_WITH_TIMEOUT(app.backups().size(), 1, 10000);
        app.logout();
    }
    void accountIsolationAndCrud() {
        QStandardPaths::setTestModeEnabled(true);
        App app;
        auto user = "test_" + QString::number(QDateTime::currentMSecsSinceEpoch());
        app.openOffline(user);
        QVERIFY(app.authenticated());
        app.savePlace("", "Cà phê", "Cà phê", "Hà Nội", "Ghi chú", "gia đình", true);
        QCOMPARE(app.places().size(), 1);
        auto p = app.places()[0].toMap();
        QCOMPARE(p["name"].toString(), QString("Cà phê"));
        auto id = p["id"].toString();
        app.savePlace(id, "Tên mới", "Ăn uống", "", "", "", false);
        QCOMPARE(app.places().size(), 1);
        QCOMPARE(app.places()[0].toMap()["name"].toString(), QString("Tên mới"));
        app.logout();
        QVERIFY(app.places().empty());
        app.openOffline(user + "_other");
        QVERIFY(app.places().empty());
        app.logout();
        app.openOffline(user);
        QCOMPARE(app.places().size(), 1);
        app.deletePlace(id);
        QVERIFY(app.places().empty());
        QSqlQuery cleanup;
        cleanup.prepare("DELETE FROM places WHERE account=?");
        cleanup.addBindValue(user);
        QVERIFY(cleanup.exec());
    }
};
QTEST_GUILESS_MAIN(OfflineTest)
#include "client_test.moc"
