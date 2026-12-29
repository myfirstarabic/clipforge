// Where an export goes on Android, and how the phone gets to see it.
//
// The Qt file dialog on Android answers with a content:// URI rather than a path
// (QAndroidPlatformFileDialogHelper hands back QUrl(uri.toString())), and FFmpeg
// cannot open one. So on Android there is no save dialog for an export: the file
// is written inside the app, then copied into shared storage under
// Movies/ClipForge by com.clipforge.studio.MediaPublisher, and the user is told
// the location. On every other platform the dialog still decides, and these are
// no-ops.
#pragma once

#include <QString>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QDir>
#include <QJniObject>
#include <QStandardPaths>
#endif

namespace cf {

// The path the exporter should write to. Empty off Android, where the caller
// already has the path the user picked.
inline QString exportWorkingPath(const QString& fileName) {
#ifdef Q_OS_ANDROID
    const QString dir =
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/export";
    if (!QDir().mkpath(dir)) return QString();
    return dir + "/" + fileName;
#else
    Q_UNUSED(fileName);
    return QString();
#endif
}

// Copies a finished export into shared storage. Returns the location to tell the
// user about, or an empty string when the copy failed - which is not the same as
// the export failing, so the caller must say which one happened.
inline QString publishExport(const QString& localPath, const QString& displayName) {
#ifdef Q_OS_ANDROID
    const QJniObject context(QNativeInterface::QAndroidApplication::context());
    if (!context.isValid() || localPath.isEmpty()) return QString();
    const QJniObject result = QJniObject::callStaticObjectMethod(
        "com/clipforge/studio/MediaPublisher", "publish",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;",
        context.object(), QJniObject::fromString(localPath).object(),
        QJniObject::fromString(displayName).object());
    return result.isValid() ? result.toString() : QString();
#else
    Q_UNUSED(localPath);
    Q_UNUSED(displayName);
    return QString();
#endif
}

} // namespace cf
