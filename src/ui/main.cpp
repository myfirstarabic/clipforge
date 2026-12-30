#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QStringList>
#include <QDebug>
#include "controller.hpp"

#ifdef Q_OS_ANDROID
#include <android/log.h>
#endif

namespace {

// Everything Qt says while the interface loads. If the window never appears, this
// is the only account of why, and on a phone there is no terminal to read it in.
QStringList startupMessages;

void collect(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    Q_UNUSED(context);
    if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)
        startupMessages << message;
    fprintf(stderr, "%s\n", qPrintable(message));
#ifdef Q_OS_ANDROID
    // stderr goes nowhere on a phone. Without this, the one account of why the
    // window is missing exists only as a line on the failure screen, and a
    // screenshot is the only way to read it.
    __android_log_print(ANDROID_LOG_WARN, "ClipForge", "%s", qPrintable(message));
#endif
}

// The screen the application shows when it cannot show itself: the same window, with
// the reason in it, in Arabic. An app that closes without a word is indistinguishable
// from a broken download, and nothing can be done about it from the outside.
QString failureQml(const QString& details) {
    QString escaped = details;
    escaped.replace(QLatin1String("\\"), QLatin1String("/"));
    escaped.replace(QLatin1String("\""), QLatin1String("'"));
    escaped.replace(QLatin1String("\n"), QLatin1String("\\n"));
    return QStringLiteral(R"(
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
ApplicationWindow {
    id: window
    visible: true
    width: 420
    height: 720
    title: "ClipForge Studio"
    Material.theme: Material.Dark
    Flickable {
        anchors.fill: parent
        anchors.margins: 16
        contentHeight: column.height
        Column {
            id: column
            width: parent.width
            spacing: 12
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                color: "#ffb4ab"
                font.pixelSize: 20
                text: "تعذّر تشغيل الواجهة"
            }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                color: "white"
                font.pixelSize: 15
                text: "التطبيق اشتغل لكن ملفات الواجهة ما اتحمّلتش. التفاصيل تحت، وصوّر الشاشة دي وابعتها."
            }
            Text {
                width: parent.width
                wrapMode: Text.WrapAnywhere
                color: "#dddddd"
                font.family: "monospace"
                font.pixelSize: 12
                text: "DETAILS"
            }
        }
    }
}
)").replace(QLatin1String("DETAILS"), escaped);
}

} // namespace

int main(int argc, char** argv) {
    qInstallMessageHandler(collect);

    QGuiApplication a(argc, argv);
    a.setApplicationName("ClipForge");
    QQuickStyle::setStyle("Material");
    Controller c;
    QQmlApplicationEngine e;
    e.rootContext()->setContextProperty("app", &c);
    e.loadFromModule("ClipForge", "Main");

    if (e.rootObjects().isEmpty()) {
        // Stay alive with the reason on screen instead of exiting into nothing.
        QStringList details = startupMessages;
        if (details.isEmpty()) details << QStringLiteral("no message from the QML engine");
        QQmlApplicationEngine fallback;
        fallback.loadData(failureQml(details.join(QLatin1Char('\n'))).toUtf8(),
                          QUrl(QStringLiteral("qrc:/clipforge/failure.qml")));
        if (fallback.rootObjects().isEmpty()) return 1;
        return a.exec();
    }
    return a.exec();
}
