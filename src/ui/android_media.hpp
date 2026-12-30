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
#include <QUrl>
#endif

namespace cf {

// The path the exporter should write to. Empty off Android, where the caller
// already has the path the user picked.
inline QString appScratchPath(const QString& fileName) {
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

// Asks for the storage permission the pre-Android-10 copy path needs. Must be
// called on the interface thread: Android refuses a permission request from any
// other one.
inline void requestStoragePermission() {
#ifdef Q_OS_ANDROID
    const QJniObject context(QNativeInterface::QAndroidApplication::context());
    if (!context.isValid()) return;
    QJniObject::callStaticMethod<void>("com/clipforge/studio/MediaPublisher",
                                       "requestStoragePermission",
                                       "(Landroid/content/Context;)V", context.object());
#endif
}

// True when the file can be copied where the phone can see it. On Android 6 to 9
// that is the storage permission; from Android 10 it is always true. Off Android
// there is nothing to copy, so it is true as well.
inline bool canPublishFiles() {
#ifdef Q_OS_ANDROID
    const QJniObject context(QNativeInterface::QAndroidApplication::context());
    if (!context.isValid()) return false;
    return QJniObject::callStaticMethod<jboolean>("com/clipforge/studio/MediaPublisher",
                                                  "hasStoragePermission",
                                                  "(Landroid/content/Context;)Z",
                                                  context.object());
#else
    return true;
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

// Copies a finished text file (subtitles, a project copy) into shared storage.
// Returns the location to tell the user about, or empty when the copy failed.
inline QString publishDocument(const QString& localPath, const QString& displayName,
                               const QString& mimeType) {
#ifdef Q_OS_ANDROID
    const QJniObject context(QNativeInterface::QAndroidApplication::context());
    if (!context.isValid() || localPath.isEmpty()) return QString();
    const QJniObject result = QJniObject::callStaticObjectMethod(
        "com/clipforge/studio/MediaPublisher", "publishDocument",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)"
        "Ljava/lang/String;",
        context.object(), QJniObject::fromString(localPath).object(),
        QJniObject::fromString(displayName).object(),
        QJniObject::fromString(mimeType).object());
    return result.isValid() ? result.toString() : QString();
#else
    Q_UNUSED(localPath);
    Q_UNUSED(displayName);
    Q_UNUSED(mimeType);
    return QString();
#endif
}

// Copies a file the user picked in the system dialog into the app's own folder,
// because what comes back from that dialog is a content:// URI and the engine
// reads paths. Returns the local path, or empty on failure.
inline QString copyPickedFile(const QUrl& url, const QString& fileName) {
#ifdef Q_OS_ANDROID
    const QString destination = appScratchPath(fileName);
    if (destination.isEmpty()) return QString();
    const QJniObject context(QNativeInterface::QAndroidApplication::context());
    if (!context.isValid()) return QString();
    const QJniObject result = QJniObject::callStaticObjectMethod(
        "com/clipforge/studio/MediaPublisher", "copyPickedFile",
        "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;",
        context.object(), QJniObject::fromString(url.toString()).object(),
        QJniObject::fromString(destination).object());
    return result.isValid() ? result.toString() : QString();
#else
    Q_UNUSED(url);
    Q_UNUSED(fileName);
    return QString();
#endif
}

} // namespace cf
