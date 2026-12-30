#pragma once
// ClipForge Studio - Qt/QML shell (engine 0.2)
//
// This file is the only place where Qt meets the engine. It does no editing
// logic of its own: every operation below is one call into cf::Project, so the
// behaviour is the same as the tested engine. It is compiled only on a machine
// with a Qt 6.5+ kit; the engine and its tests build without Qt.
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QStandardPaths>
#include <QString>
#include <QUrl>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <algorithm>
#include <atomic>
#include <thread>

#include "android_foreground.hpp"
#include "android_media.hpp"
#include <vector>

#ifdef CLIPFORGE_WITH_EXPORT
#include "../render/export.hpp"
#include "../render/timeline_export.hpp"
#include "../timeline/export_plan.hpp"
#endif

#include "../project/cfs.hpp"

class Controller : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList clips READ clips NOTIFY changed)
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY changed)
    Q_PROPERTY(QVariantList subtitles READ subtitles NOTIFY changed)
    Q_PROPERTY(qint64 playhead READ playhead NOTIFY changed)
    Q_PROPERTY(qint64 duration READ duration NOTIFY changed)
    Q_PROPERTY(int currentTrack READ currentTrack WRITE setCurrentTrack NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY changed)
    Q_PROPERTY(QString undoLabel READ undoLabel NOTIFY changed)
    Q_PROPERTY(QString redoLabel READ redoLabel NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    Q_PROPERTY(QString projectPath READ projectPath NOTIFY changed)
    Q_PROPERTY(QVariantList missingMedia READ missingMedia NOTIFY changed)
    Q_PROPERTY(bool exportAvailable READ exportAvailable CONSTANT)
    Q_PROPERTY(bool exporting READ exporting NOTIFY exportProgress)
    Q_PROPERTY(double exportFraction READ exportFraction NOTIFY exportProgress)
    Q_PROPERTY(QString exportMessage READ exportMessage NOTIFY exportFinished)
    // Export settings. 0 for width, height or fps means "ask the source", which is
    // the same default the engine's plan uses.
    Q_PROPERTY(int exportWidth READ exportWidth WRITE setExportWidth NOTIFY exportSettingsChanged)
    Q_PROPERTY(int exportHeight READ exportHeight WRITE setExportHeight NOTIFY exportSettingsChanged)
    Q_PROPERTY(int exportFps READ exportFps WRITE setExportFps NOTIFY exportSettingsChanged)
    Q_PROPERTY(int exportBitrate READ exportBitrate WRITE setExportBitrate NOTIFY exportSettingsChanged)
    Q_PROPERTY(bool exportWholeTimeline READ exportWholeTimeline WRITE setExportWholeTimeline NOTIFY exportSettingsChanged)
    Q_PROPERTY(int exportStartMs READ exportStartMs WRITE setExportStartMs NOTIFY exportSettingsChanged)
    Q_PROPERTY(int exportEndMs READ exportEndMs WRITE setExportEndMs NOTIFY exportSettingsChanged)

public:
    explicit Controller(QObject* parent = nullptr) : QObject(parent) {
        root_ = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir().mkpath(root_);
        QDir().mkpath(root_ + "/media");
        project_.path = (root_ + "/project.cfs").toStdString();
        loadOrRecover();
    }

    ~Controller() {
        cancelExport_ = true;
        if (exportThread_.joinable()) exportThread_.join();
        // Whatever happened to the export, the notification and the wake lock are
        // not allowed to outlive it.
        cf::endExportForeground();
    }

    // ---- model snapshots for QML -----------------------------------------
    QVariantList clips() const {
        QVariantList out;
        for (const auto& c : project_.timeline.clips()) {
            QVariantMap m;
            m["id"] = c.id;
            m["track"] = c.track;
            m["start"] = qint64(c.start);
            m["inPoint"] = qint64(c.in);
            m["dur"] = qint64(c.dur);
            m["source"] = QString::fromStdString(c.source);
            m["name"] = QString::fromStdString(c.name);
            out << m;
        }
        return out;
    }
    QVariantList tracks() const {
        QVariantList out;
        for (const auto& t : project_.timeline.tracks()) {
            QVariantMap m;
            m["id"] = t.id;
            m["kind"] = QString::fromLatin1(cf::trackKindName(t.kind));
            m["name"] = QString::fromStdString(t.name);
            m["locked"] = t.locked;
            m["muted"] = t.muted;
            m["visible"] = t.visible;
            out << m;
        }
        return out;
    }
    QVariantList subtitles() const {
        QVariantList out;
        for (const auto& c : project_.subtitles.cues()) {
            QVariantMap m;
            m["index"] = c.index;
            m["start"] = qint64(c.start);
            m["end"] = qint64(c.end);
            m["text"] = QString::fromStdString(c.text);
            m["style"] = QString::fromStdString(c.style);
            m["rtl"] = cf::hasRtl(c.text);
            out << m;
        }
        return out;
    }
    QVariantList missingMedia() const {
        QVariantList out;
        for (const auto& m : project_.missingMedia()) {
            QVariantMap v;
            v["source"] = QString::fromStdString(m.source);
            v["resolved"] = QString::fromStdString(m.resolved);
            v["clips"] = m.clipCount;
            out << v;
        }
        return out;
    }
    qint64 playhead() const { return qint64(project_.timeline.playhead()); }
    qint64 duration() const { return qint64(project_.timeline.duration()); }
    int currentTrack() const { return currentTrack_; }
    void setCurrentTrack(int id) {
        if (id == currentTrack_) return;
        currentTrack_ = id;
        emit changed();
    }
    bool canUndo() const { return project_.history().canUndo(); }
    bool canRedo() const { return project_.history().canRedo(); }
    QString undoLabel() const { return QString::fromStdString(project_.history().undoLabel()); }
    QString redoLabel() const { return QString::fromStdString(project_.history().redoLabel()); }
    QString message() const { return message_; }
    QString projectPath() const { return QString::fromStdString(project_.path); }

    // ---- export -----------------------------------------------------------
    // The export runs on its own thread: the interface keeps repainting while
    // FFmpeg works, progress comes back per frame, and cancelling stops it and
    // removes the partial file.
    bool exportAvailable() const {
#ifdef CLIPFORGE_WITH_EXPORT
        return true;
#else
        return false;
#endif
    }
    bool exporting() const { return exporting_.load(); }
    double exportFraction() const { return exportFraction_.load(); }
    QString exportMessage() const { return exportMessage_; }

    // ---- export settings --------------------------------------------------
    int exportWidth() const { return exportWidth_; }
    void setExportWidth(int v) { if (v == exportWidth_) return; exportWidth_ = std::max(0, v); emit exportSettingsChanged(); }
    int exportHeight() const { return exportHeight_; }
    void setExportHeight(int v) { if (v == exportHeight_) return; exportHeight_ = std::max(0, v); emit exportSettingsChanged(); }
    int exportFps() const { return exportFps_; }
    void setExportFps(int v) { if (v == exportFps_) return; exportFps_ = std::max(0, v); emit exportSettingsChanged(); }
    int exportBitrate() const { return exportBitrate_; }
    void setExportBitrate(int v) { if (v == exportBitrate_) return; exportBitrate_ = std::max(100, v); emit exportSettingsChanged(); }
    bool exportWholeTimeline() const { return exportWholeTimeline_; }
    void setExportWholeTimeline(bool v) { if (v == exportWholeTimeline_) return; exportWholeTimeline_ = v; emit exportSettingsChanged(); }
    int exportStartMs() const { return exportStartMs_; }
    void setExportStartMs(int v) { if (v == exportStartMs_) return; exportStartMs_ = std::max(0, v); emit exportSettingsChanged(); }
    int exportEndMs() const { return exportEndMs_; }
    void setExportEndMs(int v) { if (v == exportEndMs_) return; exportEndMs_ = std::max(0, v); emit exportSettingsChanged(); }

    // The whole timeline, with the settings above. The engine's plan decides what
    // that means - the range, the layers, which tracks are audible - and this
    // function only hands the plan to the exporter.
    Q_INVOKABLE void exportTimeline(const QUrl& url) {
#ifdef CLIPFORGE_WITH_EXPORT
        if (exporting_.load()) {
            setExportMessage("التصدير شغّال بالفعل");
            return;
        }
        // Android: its file dialog answers with a content:// URI, which FFmpeg cannot
        // open, so the export is written inside the app and copied into the phone's
        // Movies/ClipForge when it is finished. Everywhere else the file goes exactly
        // where the user pointed the dialog.
        QString path;
        QString displayName;
#ifdef Q_OS_ANDROID
        Q_UNUSED(url);
        displayName = QString("ClipForge-%1.mp4")
                          .arg(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss"));
        path = cf::appScratchPath(displayName);
        if (path.isEmpty()) {
            setExportMessage("تعذّر تجهيز مجلد التصدير");
            return;
        }
#else
        path = url.isLocalFile() ? url.toLocalFile() : url.toString();
        if (path.isEmpty()) {
            setExportMessage("اختر مكان الحفظ");
            return;
        }
        displayName = QFileInfo(path).fileName();
#endif

        cf::ExportOptions options;
        options.width = exportWidth_;
        options.height = exportHeight_;
        options.fps = exportFps_;
        options.videoBitrateKbps = exportBitrate_;
        options.useRange = !exportWholeTimeline_;
        options.startMs = exportStartMs_;
        options.endMs = exportEndMs_;

        const cf::ExportPlan plan = cf::planTimelineExport(project_.timeline, options);
        if (!plan.ok()) {
            setExportMessage(QString::fromStdString(plan.error));
            return;
        }

        cf::TimelineExportSettings settings;
        settings.output = path.toStdString();
        settings.width = plan.width;
        settings.height = plan.height;
        settings.fps = plan.fps;
        settings.videoBitrateKbps = plan.videoBitrateKbps;
        settings.audioBitrateKbps = plan.audioBitrateKbps;
        settings.totalMs = plan.durationMs;
        for (const cf::PlannedClip& piece : plan.clips) {
            if (piece.video) {
                cf::TimelineSegment seg;
                seg.source = project_.resolve(piece.source);
                seg.timelineStartMs = piece.timelineStartMs;
                seg.durationMs = piece.durationMs;
                seg.sourceInMs = piece.sourceInMs;
                seg.layer = piece.layer;
                settings.segments.push_back(seg);
            } else {
                cf::TimelineAudioClip voice;
                voice.source = project_.resolve(piece.source);
                voice.timelineStartMs = piece.timelineStartMs;
                voice.durationMs = piece.durationMs;
                voice.sourceInMs = piece.sourceInMs;
                voice.gain = piece.gain;
                voice.trackGain = piece.trackGain;
                voice.fadeInMs = piece.fadeInMs;
                voice.fadeOutMs = piece.fadeOutMs;
                voice.offsetMs = piece.offsetMs;
                voice.clipDurationMs = piece.clipDurationMs;
                settings.audio.push_back(voice);
            }
        }

        if (!project_.subtitles.cues().empty()) {
            // Cues live on the project timeline; the export may start later, so
            // they move with the range.
            cf::SubtitleList subs;
            subs.replaceAll(project_.subtitles.cues());
            if (plan.startMs != 0) subs.shift(-plan.startMs);
            const bool rtl = std::any_of(subs.cues().begin(), subs.cues().end(),
                                         [](const cf::Cue& cue) { return cf::hasRtl(cue.text); });
            settings.assText = subs.textAsWithFont(cf::SubtitleList::Format::Ass,
                                                   rtl ? "Noto Sans Arabic" : "DejaVu Sans");
            settings.fontDir = bundledFontDir().toStdString();
        }

        exporting_ = true;
        cancelExport_ = false;
        exportFraction_ = 0.0;
        lastNotifiedPercent = -1;
        setExportMessage("جارٍ التصدير…");
        emit exportProgress();
        // On Android this is what stops the export dying when the user switches
        // apps or turns the screen off; elsewhere it does nothing.
        cf::beginExportForeground();
#ifdef Q_OS_ANDROID
        // Below Android 10 the finished file is copied into the public Movies folder,
        // which needs a permission granted at run time. Asked here, on the interface
        // thread, while the user is looking at the screen; the export thread only does
        // the copy and reports it if the answer was no.
        cf::requestStoragePermission();
#endif
        exportThread_ = std::thread([this, settings, path, displayName]() {
            const cf::TimelineExportResult result = cf::exportTimeline(
                settings,
                [this](double f) {
                    exportFraction_ = f;
                    emit exportProgress();
                    // The notification follows the export in steps of 5%: one
                    // intent per frame would be more traffic than the encode.
                    const int percent = static_cast<int>(f * 100.0);
                    if (percent - lastNotifiedPercent >= 5) {
                        lastNotifiedPercent = percent;
                        QMetaObject::invokeMethod(
                            this, [percent]() { cf::updateExportForeground(percent); },
                            Qt::QueuedConnection);
                    }
                },
                [this]() { return cancelExport_.load(); });
            exporting_ = false;
            if (result.status == cf::TimelineExportStatus::Ok) {
                QString message =
                    QString("تم التصدير: %1 إطار، %2×%3 عند %4، فيديو %5 وصوت %6")
                        .arg(qulonglong(result.framesWritten))
                        .arg(result.width)
                        .arg(result.height)
                        .arg(result.fps)
                        .arg(QString::fromStdString(result.videoEncoder))
                        .arg(result.audioEncoder.empty()
                                 ? QString("بدون")
                                 : QString::fromStdString(result.audioEncoder));
#ifdef Q_OS_ANDROID
                // Nothing inside the app's own folder is visible to a file manager, so
                // the finished file is copied out before the user is told it worked. A
                // failed copy is reported as itself, not as a failed export.
                const QString where = cf::publishExport(path, displayName);
                if (!where.isEmpty()) {
                    message += QString("\nالملف في: %1").arg(where);
                } else if (!cf::canPublishFiles()) {
                    // Refused, not broken: saying which one it is turns a dead end into
                    // something the user can fix in two taps.
                    message += QString("\nلم يُمنح إذن التخزين، فالملف فضل جوه التطبيق. "
                                       "اقبل الإذن من إعدادات التطبيق وأعد التصدير.");
                } else {
                    message += QString("\nتعذّر نسخ الملف إلى مجلد الأفلام (Movies/ClipForge)");
                }
#endif
                setExportMessage(message);
            } else if (result.status == cf::TimelineExportStatus::Cancelled)
                setExportMessage("تم إلغاء التصدير، ولا يوجد ملف");
            else
                setExportMessage(QString::fromStdString(result.error));
            emit exportFinished();
            QMetaObject::invokeMethod(this, []() { cf::endExportForeground(); },
                                      Qt::QueuedConnection);
        });
#else
        Q_UNUSED(url);
        setExportMessage("التصدير غير مبني في هذه النسخة (FFmpeg غير متاح)");
#endif
    }

    Q_INVOKABLE void cancelExport() { cancelExport_ = true; }

#ifdef CLIPFORGE_WITH_EXPORT
    // libass needs a directory of real font files on a platform without
    // fontconfig (Android). The fonts ship inside the binary as Qt resources, so
    // they are copied out once into the cache and that directory is handed over.
    QString bundledFontDir() {
        static QString cached;
        if (!cached.isEmpty()) return cached;
        const QString dir =
            QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/fonts";
        QDir().mkpath(dir);
        const QStringList names{QStringLiteral("DejaVuSans.ttf"),
                                QStringLiteral("NotoSansArabic-Regular.ttf")};
        for (const QString& name : names) {
            const QString dest = dir + "/" + name;
            if (QFile::exists(dest)) continue;
            const QString source = QStringLiteral(":/qt/qml/ClipForge/assets/fonts/") + name;
            if (!QFile::copy(source, dest)) message_ = QString("تعذّر تجهيز الخط: %1").arg(name);
        }
        cached = dir;
        return cached;
    }
#endif

    // ---- media ------------------------------------------------------------
    // Copies a picked file into the app's media folder and returns the path
    // relative to the project, so the project stays self-contained.
    Q_INVOKABLE QString importMedia(const QUrl& url) {
        const QString src = url.isLocalFile() ? url.toLocalFile() : url.toString();
        QFileInfo info(src);
        if (!info.exists()) {
            fail("الملف غير موجود");
            return QString();
        }
        const QString dest = root_ + "/media/" + info.fileName();
        if (info.absoluteFilePath() != dest && !QFile::exists(dest) && !QFile::copy(src, dest)) {
            fail("تعذّر نسخ الملف");
            return QString();
        }
        return "media/" + info.fileName();
    }

    // A playable URL for a media path stored in the project.
    Q_INVOKABLE QUrl mediaUrl(const QString& source) const {
        return QUrl::fromLocalFile(QString::fromStdString(project_.resolve(source.toStdString())));
    }

    Q_INVOKABLE void addVideo(const QUrl& url, qint64 durationMs) {
        const QString rel = importMedia(url);
        if (rel.isEmpty()) return;
        int track = currentTrack_;
        if (track <= 0 && !project_.timeline.tracks().empty())
            track = project_.timeline.tracks().front().id;
        const int id = project_.timeline.appendClip(
            track, rel.toStdString(), qint64(durationMs), QFileInfo(rel).baseName().toStdString());
        if (id == 0) return fail("تعذّرت الإضافة");
        done("تمت إضافة المقطع");
    }

    Q_INVOKABLE void addTrack(const QString& kind) {
        cf::TrackKind k = cf::TrackKind::Video;
        cf::trackKindFromName(kind.toStdString(), k);
        const int id = project_.timeline.addTrack(k);
        if (id) currentTrack_ = id;
        done("تمت إضافة مسار");
    }

    Q_INVOKABLE void removeTrack(int id) {
        done(project_.timeline.removeTrack(id) ? "تم حذف المسار" : "تعذّر حذف المسار");
    }

    Q_INVOKABLE void toggleTrackLock(int id) {
        const cf::Track* t = project_.timeline.track(id);
        if (!t) return;
        const bool wasLocked = t->locked;
        project_.timeline.setTrackLocked(id, !wasLocked);
        done(wasLocked ? "تم فتح المسار" : "تم قفل المسار");
    }

    // ---- clip edits -------------------------------------------------------
    Q_INVOKABLE void splitClip(int id, qint64 at) {
        done(project_.timeline.splitClip(id, qint64(at)) ? "تم التقسيم" : "حرّك المؤشر داخل المقطع");
    }
    Q_INVOKABLE void splitAtPlayhead() {
        const int n = project_.timeline.splitAtPlayhead();
        done(n > 0 ? QString("تم تقسيم %1 مقطع").arg(n) : "لا شيء عند المؤشر");
    }
    Q_INVOKABLE void removeClip(int id) {
        done(project_.timeline.removeClip(id) ? "تم الحذف" : "تعذّر الحذف");
    }
    Q_INVOKABLE void rippleDelete(int id) {
        done(project_.timeline.rippleDelete(id) ? "تم الحذف وإغلاق الفجوة" : "تعذّر الحذف");
    }
    Q_INVOKABLE void moveClip(int id, qint64 newStart) {
        done(project_.timeline.moveClip(id, qint64(newStart)) ? "تم النقل" : "المكان مشغول");
    }
    Q_INVOKABLE void trimStart(int id, qint64 newStart) {
        done(project_.timeline.trimStart(id, qint64(newStart)) ? "تم القص" : "قص غير صالح");
    }
    Q_INVOKABLE void trimEnd(int id, qint64 newEnd) {
        done(project_.timeline.trimEnd(id, qint64(newEnd)) ? "تم القص" : "قص غير صالح");
    }
    // Rounds a time to the nearest clip edge, the playhead or a mark.
    Q_INVOKABLE qint64 snapTime(qint64 t) const {
        cf::SnapOptions o;
        return qint64(project_.timeline.snap(qint64(t), o));
    }
    Q_INVOKABLE void setPlayhead(qint64 t) {
        if (project_.timeline.setPlayhead(qint64(t))) touch();
    }

    // ---- subtitles --------------------------------------------------------
    Q_INVOKABLE void importSubtitles(const QUrl& url) {
        const QString src = url.isLocalFile() ? url.toLocalFile() : url.toString();
        QFile f(src);
        if (!f.open(QIODevice::ReadOnly)) return fail("تعذّر قراءة الملف");
        const QByteArray data = f.readAll();
        std::string err;
        if (!project_.subtitles.loadText(std::string(data.constData(), size_t(data.size())), &err))
            return fail(QString::fromStdString(err));
        const QString rel = importMedia(url);
        project_.subtitleSource = rel.toStdString();
        done(QString("تم استيراد %1 ترجمة").arg(qulonglong(project_.subtitles.size())));
    }
    Q_INVOKABLE void exportSubtitles(const QUrl& url) {
        // Android's save dialog answers with a content:// URI, so there is no dialog
        // there: the file is written inside the app and copied to Documents/ClipForge,
        // and the message says where it went. Elsewhere the dialog decides.
        QString path;
        QString displayName;
#ifdef Q_OS_ANDROID
        Q_UNUSED(url);
        displayName = QString("ClipForge-%1.srt")
                          .arg(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss"));
        path = cf::appScratchPath(displayName);
        if (path.isEmpty()) return fail("تعذّر تجهيز مجلد التصدير");
#else
        path = url.isLocalFile() ? url.toLocalFile() : url.toString();
        displayName = QFileInfo(path).fileName();
#endif
        const bool ass = path.endsWith(".ass", Qt::CaseInsensitive) ||
                         path.endsWith(".ssa", Qt::CaseInsensitive);
        const std::string text = project_.subtitles.textAs(
            ass ? cf::SubtitleList::Format::Ass : cf::SubtitleList::Format::Srt);
        std::string err;
        if (!cf::writeFileAtomic(path.toStdString(), text, &err))
            return fail(QString::fromStdString(err));
#ifdef Q_OS_ANDROID
        const QString where = cf::publishDocument(path, displayName, "application/x-subrip");
        return done(copyReport(where, "تم التصدير"));
#else
        done("تم التصدير");
#endif
    }
    Q_INVOKABLE void shiftSubtitles(qint64 ms) {
        done(project_.subtitles.shift(qint64(ms)) ? "تمت إزاحة الترجمة" : "لم تتغير الترجمة");
    }
    Q_INVOKABLE void stretchSubtitles(qint64 ms) {
        done(project_.subtitles.stretch(qint64(ms)) ? "تم تمديد الترجمة" : "لم تتغير الترجمة");
    }
    Q_INVOKABLE void splitSubtitlesAtPlayhead() {
        const int n = project_.subtitles.splitAt(project_.timeline.playhead());
        done(n > 0 ? QString("تم تقسيم %1 ترجمة").arg(n) : "لا ترجمة عند المؤشر");
    }
    Q_INVOKABLE void mergeSubtitles(qint64 maxGapMs) {
        const int n = project_.subtitles.mergeAdjacent(qint64(maxGapMs));
        done(n > 0 ? QString("تم دمج %1").arg(n) : "لا شيء لدمجه");
    }
    Q_INVOKABLE void clampSubtitles(qint64 from, qint64 to) {
        const int n = project_.subtitles.clampRange(qint64(from), qint64(to));
        done(n > 0 ? QString("تم تقييد %1 ترجمة").arg(n) : "لا شيء خارج النطاق");
    }
    Q_INVOKABLE void renumberSubtitles() {
        done(project_.subtitles.renumber() ? "تمت إعادة الترقيم" : "الترقيم سليم");
    }
    Q_INVOKABLE void deleteSubtitle(int index) {
        done(project_.subtitles.removeCue(std::size_t(index)) ? "تم حذف الترجمة" : "تعذّر الحذف");
    }
    Q_INVOKABLE QString subtitleAt(qint64 ms) const {
        return QString::fromStdString(project_.subtitles.textAtTime(qint64(ms)));
    }

#ifdef Q_OS_ANDROID
    // One wording for "it worked and here it is" versus the two ways it can be less
    // than that, so the three Android save paths cannot drift apart.
    QString copyReport(const QString& where, const QString& what) {
        if (!where.isEmpty()) return QString("%1\nالملف في: %2").arg(what, where);
        if (!cf::canPublishFiles())
            return QString("%1، لكن لم يُمنح إذن التخزين فالملف فضل جوه التطبيق. "
                           "اقبل الإذن من إعدادات التطبيق وحاول تاني.").arg(what);
        return QString("%1، لكن تعذّر نسخه إلى Documents/ClipForge").arg(what);
    }
#endif

    // ---- project ----------------------------------------------------------
    Q_INVOKABLE void saveProject(const QUrl& url) {
        // Same reason as the export: on Android the dialog gives a content:// URI, so
        // the copy is written inside the app and then published to Documents/ClipForge.
        QString path;
        QString displayName;
#ifdef Q_OS_ANDROID
        Q_UNUSED(url);
        displayName = QString("ClipForge-%1.cfs")
                          .arg(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss"));
        path = cf::appScratchPath(displayName);
        if (path.isEmpty()) return fail("تعذّر تجهيز مجلد الحفظ");
#else
        path = url.isLocalFile() ? url.toLocalFile() : url.toString();
        displayName = QFileInfo(path).fileName();
#endif
        std::string err;
        if (!project_.save(path.toStdString(), &err))
            return fail(QString::fromStdString(err));
#ifdef Q_OS_ANDROID
        const QString where = cf::publishDocument(path, displayName, "application/octet-stream");
        return done(copyReport(where, "تم الحفظ"));
#else
        done("تم الحفظ");
#endif
    }
    Q_INVOKABLE void openProject(const QUrl& url) {
#ifdef Q_OS_ANDROID
        // The picked file arrives as a content:// URI; the engine reads paths, so it
        // is copied into the app first.
        const QString path = cf::copyPickedFile(url, "opened.cfs");
        if (path.isEmpty()) return fail("تعذّر قراءة الملف المختار");
#else
        const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
#endif
        std::string err;
        if (!project_.load(path.toStdString(), &err))
            return fail(QString::fromStdString(err));
        currentTrack_ = project_.timeline.tracks().empty() ? 0 : project_.timeline.tracks().front().id;
        done("تم فتح المشروع");
    }
    Q_INVOKABLE void relinkMissing() {
        const QString mediaDir = root_ + "/media";
        std::vector<std::string> pool;
        QDirIterator it(mediaDir, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) pool.push_back(it.next().toStdString());
        const int n = project_.relinkByBasename(pool);
        done(n > 0 ? QString("تم ربط %1 ملف").arg(n) : "لم أجد بديلاً واضحاً");
    }
    Q_INVOKABLE void undo() {
        done(project_.undo() ? "تراجع" : "لا شيء للتراجع");
    }
    Q_INVOKABLE void redo() {
        done(project_.redo() ? "إعادة" : "لا شيء للإعادة");
    }

signals:
    void changed();
    void exportProgress();
    void exportFinished();
    void exportSettingsChanged();

private:
    void setExportMessage(const QString& m) {
        exportMessage_ = m;
        emit exportFinished();
    }

    void loadOrRecover() {
        std::string source;
        std::string err;
        if (cf::Project::recover(project_.path, project_, &source, &err)) {
            const QString from = QString::fromStdString(source);
            message_ = from.endsWith(".autosave") ? "تمت استعادة آخر نسخة تلقائية"
                                                  : "تمت استعادة آخر مشروع";
        } else {
            message_ = err.empty() ? QString("مشروع جديد") : QString::fromStdString(err);
        }
        currentTrack_ = project_.timeline.tracks().empty() ? 0 : project_.timeline.tracks().front().id;
    }
    void touch() { emit changed(); }
    void done(const QString& m) {
        message_ = m;
        if (!project_.path.empty()) project_.writeAutosave();
        emit changed();
    }
    void fail(const QString& m) {
        message_ = m;
        emit changed();
    }

    cf::Project project_;
    QString root_;
    QString message_;
    int currentTrack_ = 0;

    std::atomic<bool> exporting_{false};
    std::atomic<bool> cancelExport_{false};
    std::atomic<double> exportFraction_{0.0};
    QString exportMessage_;
    int exportWidth_ = 0;
    int exportHeight_ = 0;
    int exportFps_ = 0;
    int exportBitrate_ = 4000;
    bool exportWholeTimeline_ = true;
    int exportStartMs_ = 0;
    int exportEndMs_ = 0;
    // Only touched by the export thread, reset before it starts.
    int lastNotifiedPercent = -1;
    std::thread exportThread_;
};
