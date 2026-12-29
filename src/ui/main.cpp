#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include "controller.hpp"
int main(int argc, char** argv) {
    QGuiApplication a(argc, argv);
    a.setApplicationName("ClipForge");
    QQuickStyle::setStyle("Material");
    Controller c;
    QQmlApplicationEngine e;
    e.rootContext()->setContextProperty("app", &c);
    e.loadFromModule("ClipForge", "Main");
    return e.rootObjects().isEmpty() ? 1 : a.exec();
}
