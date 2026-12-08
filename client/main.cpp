#include "app.hpp"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    app.setOrganizationName("LocationDirectory");
    app.setApplicationName("LocationDirectoryManager");
    App backend;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/qt/qml/LocationDirectory/qml/Main.qml"));
    if (engine.rootObjects().isEmpty())
        engine.load(QUrl("qrc:/LocationDirectory/qml/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    return app.exec();
}
