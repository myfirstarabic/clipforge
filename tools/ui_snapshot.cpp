// Renders the interface offscreen and writes PNGs.
//
// The timeline strip, the export panel and the buttons have never been seen on a
// screen, and CI has no screen. This loads the same QML the application loads, fills
// a project with real clips so the strip has something in it, renders with the
// software scene graph and writes the result as an image - so the interface can be
// looked at in a job log instead of assumed to be fine because it compiles.
//
// Usage: ui_snapshot <output-dir> <video> [video...]
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSharedPointer>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>
#include <QUrl>
#include <QDebug>

#include "controller.hpp"

namespace {

// Lets the scene settle: layout, bindings and one render pass.
void pump(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

bool save(QQuickWindow* window, const QString& path) {
    if (!window) return false;
    QImage image = window->grabWindow();
    if (image.isNull() && window->contentItem()) {
        // Fallback for a window that has never been exposed.
        QQuickItem* root = window->contentItem();
        QSharedPointer<QQuickItemGrabResult> result = root->grabToImage();
        QEventLoop loop;
        if (result) {
            QObject::connect(result.data(), &QQuickItemGrabResult::ready, &loop, &QEventLoop::quit);
            QTimer::singleShot(5000, &loop, &QEventLoop::quit);
            loop.exec();
            image = result->image();
        }
    }
    if (image.isNull()) {
        qCritical().noquote() << "snapshot:" << path << "FAILED - no image";
        return false;
    }
    const bool written = image.save(path);
    qInfo().noquote() << "snapshot:" << path << image.width() << "x" << image.height()
                      << (written ? "written" : "NOT WRITTEN");
    return written;
}

QString writeSubtitles(const QString& dir) {
    const QString path = dir + "/snapshot.srt";
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return QString();
    QTextStream out(&file);
    out.setEncoding(QStringConverter::Utf8);
    out << "1\n00:00:00,300 --> 00:00:02,000\nمرحبا بكم في ClipForge\n\n"
        << "2\n00:00:02,400 --> 00:00:04,500\nالترجمة العربية محروقة في الفيديو\n\n";
    return path;
}

} // namespace

int main(int argc, char** argv) {
    // The whole point is running without a screen; the software scene graph is what
    // can render into an image there.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND")) qputenv("QT_QUICK_BACKEND", "software");
    QStandardPaths::setTestModeEnabled(true);

    QGuiApplication app(argc, argv);
    app.setApplicationName("ClipForge");
    QQuickStyle::setStyle("Material");

    const QStringList args = QCoreApplication::arguments();
    if (args.size() < 3) {
        qCritical("usage: ui_snapshot <output-dir> <video> [video...]");
        return 2;
    }
    const QString outDir = args.at(1);
    QDir().mkpath(outDir);

    // A project with something in it: two clips on the first video track, one on a
    // second track so layering is visible, an empty audio track, and subtitles.
    // The track has to exist before a clip: appendClip on a project with no tracks
    // has nowhere to put it, which is why the first attempt rendered an empty strip.
    Controller controller;
    controller.addTrack("video");
    controller.addVideo(QUrl::fromLocalFile(args.at(2)), 3000);
    if (args.size() > 3) controller.addVideo(QUrl::fromLocalFile(args.at(3)), 3000);
    controller.addTrack("video");
    if (args.size() > 3) {
        controller.addVideo(QUrl::fromLocalFile(args.at(3)), 2000);
        const QVariantList clips = controller.clips();
        if (!clips.isEmpty()) {
            const QVariantMap last = clips.last().toMap();
            controller.moveClip(last.value("id").toInt(), 1000);
        }
    }
    controller.addTrack("audio");
    // Select a track that actually has a clip: a fresh project already has an empty V1,
    // and picking "the first video track" showed that one, so the strip looked empty
    // while three clips sat on the tracks below it.
    const QVariantList builtClips = controller.clips();
    if (!builtClips.isEmpty())
        controller.setCurrentTrack(builtClips.first().toMap().value("track").toInt());
    const QString srt = writeSubtitles(outDir);
    if (!srt.isEmpty()) controller.importSubtitles(QUrl::fromLocalFile(srt));

    // What the engine holds, in the log: an empty strip in the image is then either
    // an engine with nothing in it or a strip that is not drawing what it has.
    qInfo().noquote() << "engine: duration" << controller.duration() << "ms,"
                      << controller.tracks().size() << "tracks,"
                      << controller.clips().size() << "clips,"
                      << controller.subtitles().size() << "cues";
    for (const QVariant& t : controller.tracks()) {
        const QVariantMap map = t.toMap();
        qInfo().noquote() << "  track" << map.value("id").toInt() << map.value("kind").toString()
                          << map.value("name").toString();
    }
    for (const QVariant& c : controller.clips()) {
        const QVariantMap map = c.toMap();
        qInfo().noquote() << "  clip" << map.value("id").toInt() << "on track"
                          << map.value("track").toInt() << map.value("name").toString()
                          << map.value("dur").toLongLong() << "ms";
    }

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("app", &controller);
    // Loaded from the source tree rather than through the module name: the module's
    // resources are compiled into the application binary, and this tool is not that
    // binary. Same files, so the layout being looked at is the one that ships.
    const QUrl main = QUrl::fromLocalFile(
        QStringLiteral(CLIPFORGE_QML_DIR "/Main.qml"));
    if (QFile::exists(main.toLocalFile())) {
        engine.load(main);
    } else {
        qWarning().noquote() << "no QML at" << main.toLocalFile() << "- falling back to the module";
        engine.loadFromModule("ClipForge", "Main");
    }
    if (engine.rootObjects().isEmpty()) {
        qCritical("the QML module did not load");
        return 1;
    }
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (!window) {
        qCritical("the root object is not a window");
        return 1;
    }
    pump(1500);

    // Phone frame as the application opens it, the whole page in one image, and a
    // desktop width so the layout at a large size is on record too.
    const QList<QPair<QSize, QString>> shots{
        {QSize(430, 880), "ui-phone.png"},
        {QSize(430, 1900), "ui-phone-full.png"},
        {QSize(1000, 1300), "ui-desktop.png"},
    };
    bool ok = true;
    for (const auto& shot : shots) {
        // Through the QML properties, not resize(): the window can be resized without
        // ApplicationWindow.width/height following, and then every binding that depends
        // on them lays the page out for the size before last.
        window->setProperty("width", shot.first.width());
        window->setProperty("height", shot.first.height());
        // Long enough for the resize to reach the window and the QML bindings that
        // depend on its height to re-run: at 700 ms the desktop image was laid out for
        // the previous size and the preview was a third of the screen too tall.
        pump(1500);
        ok = save(window, outDir + "/" + shot.second) && ok;
    }
    return ok ? 0 : 1;
}
