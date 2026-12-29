// Keeping an export alive when the app is in the background (Android only).
//
// The export is a thread inside the Qt application. Android freezes or kills an
// application that has no visible activity, so that thread survives the user
// leaving the app only while a foreground service runs in the same process. The
// service itself is com.clipforge.studio.ExportService; this header is the whole
// of the C++ side of the conversation with it.
//
// Everywhere else these are no-ops, so the controller does not have to care which
// platform it is on.
#pragma once

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif

namespace cf {

#ifdef Q_OS_ANDROID
namespace foreground {
// The service takes a Context, and the Qt activity is one.
inline QJniObject context() {
    return QJniObject(QNativeInterface::QAndroidApplication::context());
}
inline void call(const char* method, int percent) {
    const QJniObject ctx = context();
    if (!ctx.isValid()) return;
    QJniObject::callStaticMethod<void>("com/clipforge/studio/ExportService", method,
                                       "(Landroid/content/Context;I)V", ctx.object(),
                                       static_cast<jint>(percent));
}
} // namespace foreground
#endif

// Call on the thread that starts the export, before the work begins.
inline void beginExportForeground() {
#ifdef Q_OS_ANDROID
    foreground::call("start", 0);
#endif
}

// Call as the export advances, with 0..100. The caller throttles: a notification
// per frame would be one intent per frame.
inline void updateExportForeground(int percent) {
#ifdef Q_OS_ANDROID
    foreground::call("update", percent);
#else
    Q_UNUSED(percent);
#endif
}

// Call once when the export ends, whatever the outcome, or the notification and
// the wake lock stay behind.
inline void endExportForeground() {
#ifdef Q_OS_ANDROID
    foreground::call("stop", 0);
#endif
}

} // namespace cf
