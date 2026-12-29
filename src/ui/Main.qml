import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Dialogs
import QtMultimedia

// ClipForge Studio 0.2 - QML shell.
// Everything here talks to the engine through the Controller; no editing logic
// lives in QML.
ApplicationWindow {
    id: win
    visible: true
    width: 430
    height: 880
    title: "ClipForge Studio 0.2"
    Material.theme: Material.Dark

    property var clip: null
    property url pending
    property int trackId: app.currentTrack
    property var trackClips: app.clips.filter(function (c) { return c.track === win.trackId })

    // timeline time of the frame currently on screen
    readonly property real at: clip ? clip.start + Math.max(0, player.position - clip.inPoint) : app.playhead

    function select(c) {
        win.clip = c
        player.source = app.mediaUrl(c.source)
        player.position = c.inPoint
        player.pause()
    }

    MediaPlayer {
        id: player
        videoOutput: screen
        audioOutput: AudioOutput {}
        onPositionChanged: if (win.clip && position >= win.clip.inPoint + win.clip.dur) pause()
    }

    // Probe the duration of a picked file, then hand it to the engine.
    MediaPlayer {
        id: probe
        onDurationChanged: if (duration > 0 && win.pending.toString() !== "") {
            app.addVideo(win.pending, duration)
            win.pending = ""
            source = ""
        }
    }

    Connections {
        target: app
        function onChanged() {
            win.clip = null
            player.stop()
            win.trackId = app.currentTrack
        }
    }

    FileDialog {
        id: video
        nameFilters: ["Video (*.mp4 *.mkv *.mov *.webm)"]
        onAccepted: { win.pending = selectedFile; probe.source = selectedFile }
    }
    FileDialog { id: srtIn; nameFilters: ["Subtitles (*.srt *.ass *.ssa)"]; onAccepted: app.importSubtitles(selectedFile) }
    FileDialog { id: srtOut; fileMode: FileDialog.SaveFile; defaultSuffix: "srt"; onAccepted: app.exportSubtitles(selectedFile) }
    FileDialog { id: projectIn; nameFilters: ["ClipForge project (*.cfs)"]; onAccepted: app.openProject(selectedFile) }
    FileDialog { id: projectOut; fileMode: FileDialog.SaveFile; defaultSuffix: "cfs"; onAccepted: app.saveProject(selectedFile) }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 6

        VideoOutput {
            id: screen
            Layout.fillWidth: true
            Layout.preferredHeight: 240
            Label {
                anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter }
                width: parent.width
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: 20
                style: Text.Outline
                styleColor: "black"
                text: win.clip ? app.subtitleAt(win.at) : ""
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Label { text: "الوقت " + (win.at / 1000).toFixed(2) + "s" }
            Item { Layout.fillWidth: true }
            Label { text: app.message; color: Material.accent }
        }

        Slider {
            Layout.fillWidth: true
            from: 0
            to: Math.max(1, app.duration)
            value: app.playhead
            onMoved: app.setPlayhead(value)
        }

        // --- timeline strip ----------------------------------------------
        // The clips where they actually sit: rows per track, blocks with names,
        // drag to move, edges to trim, and the export range drawn on it.
        TimelineView {
            Layout.fillWidth: true
            Layout.preferredHeight: 250
            app: app
        }

        // --- export ------------------------------------------------------
        // The whole timeline, with the settings below, exported with the project's
        // subtitles burned in. The work runs on its own thread, so the interface
        // keeps updating and Cancel really stops it.
        GroupBox {
            Layout.fillWidth: true
            title: "إعدادات التصدير"
            visible: app.exportAvailable
            ColumnLayout {
                Layout.fillWidth: true

                RowLayout {
                    Layout.fillWidth: true
                    Label { text: "المقاس" }
                    ComboBox {
                        id: sizeBox
                        Layout.fillWidth: true
                        model: ["مقاس المصدر", "1080p", "720p", "480p", "360p"]
                        currentIndex: 0
                        onActivated: {
                            const sizes = [[0,0],[1920,1080],[1280,720],[854,480],[640,360]];
                            app.exportWidth = sizes[currentIndex][0];
                            app.exportHeight = sizes[currentIndex][1];
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Label { text: "معدّل الإطارات" }
                    ComboBox {
                        id: fpsBox
                        Layout.fillWidth: true
                        model: ["25", "30", "60"]
                        currentIndex: 0
                        onActivated: app.exportFps = parseInt(model[currentIndex])
                    }
                    Label { text: "الجودة (kbps)" }
                    SpinBox {
                        from: 500
                        to: 20000
                        stepSize: 500
                        value: app.exportBitrate
                        onValueModified: app.exportBitrate = value
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    CheckBox {
                        text: "المخطط الزمني كله"
                        checked: app.exportWholeTimeline
                        onToggled: app.exportWholeTimeline = checked
                    }
                    Label { text: "من (ms)" }
                    SpinBox {
                        from: 0
                        to: Math.max(0, app.duration)
                        stepSize: 100
                        value: app.exportStartMs
                        enabled: !app.exportWholeTimeline
                        onValueModified: app.exportStartMs = value
                    }
                    Label { text: "إلى (ms)" }
                    SpinBox {
                        from: 0
                        to: Math.max(0, app.duration)
                        stepSize: 100
                        value: app.exportEndMs > 0 ? app.exportEndMs : app.duration
                        enabled: !app.exportWholeTimeline
                        onValueModified: app.exportEndMs = value
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            visible: app.exportAvailable
            Button {
                text: "تصدير المخطط الزمني"
                enabled: !app.exporting && app.duration > 0
                onClicked: {
                    // Android has no usable save dialog for this: it answers with a
                    // content:// URI the exporter cannot open. There the file is written
                    // and then copied to Movies/ClipForge, and the message says where.
                    if (Qt.platform.os === "android")
                        app.exportTimeline("")
                    else
                        exportDialog.open()
                }
            }
            Button {
                text: "إلغاء"
                visible: app.exporting
                onClicked: app.cancelExport()
            }
            ProgressBar {
                Layout.fillWidth: true
                visible: app.exporting
                from: 0
                to: 1
                value: app.exportFraction
            }
            Label {
                text: app.exportMessage
                opacity: 0.8
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                visible: app.exportMessage !== ""
            }
        }

        FileDialog {
            id: exportDialog
            title: "تصدير MP4"
            fileMode: FileDialog.SaveFile
            defaultSuffix: "mp4"
            nameFilters: ["فيديو MP4 (*.mp4)"]
            onAccepted: app.exportTimeline(selectedFile)
        }

        // --- tracks ------------------------------------------------------
        RowLayout {
            Layout.fillWidth: true
            ComboBox {
                Layout.fillWidth: true
                model: app.tracks
                textRole: "name"
                valueRole: "id"
                onActivated: { win.trackId = currentValue; app.currentTrack = currentValue }
                Component.onCompleted: currentIndex = 0
            }
            Button { text: "+V"; onClicked: app.addTrack("video") }
            Button { text: "+A"; onClicked: app.addTrack("audio") }
            Button { text: "+S"; onClicked: app.addTrack("subtitle") }
            Button {
                text: "قفل"
                onClicked: if (win.trackId > 0) app.toggleTrackLock(win.trackId)
            }
        }

        // --- clips on the selected track ---------------------------------
        ListView {
            Layout.fillWidth: true
            Layout.preferredHeight: 78
            orientation: ListView.Horizontal
            spacing: 3
            clip: true
            model: win.trackClips
            delegate: Button {
                required property var modelData
                width: Math.max(72, modelData.dur / 60)
                height: 70
                highlighted: win.clip !== null && win.clip.id === modelData.id
                text: (modelData.name.length > 0 ? modelData.name : ("#" + modelData.id))
                      + "\n" + (modelData.dur / 1000).toFixed(1) + "s"
                onClicked: win.select(modelData)
            }
            Label {
                anchors.centerIn: parent
                visible: win.trackClips.length === 0
                text: "لا مقاطع في هذا المسار"
                opacity: 0.6
            }
        }

        // --- clip actions ------------------------------------------------
        Flow {
            Layout.fillWidth: true
            spacing: 4
            Button { text: "فيديو +"; onClicked: video.open() }
            Button {
                text: player.playing ? "إيقاف" : "تشغيل"
                enabled: win.clip !== null
                onClicked: player.playing ? player.pause() : player.play()
            }
            Button {
                text: "تقسيم"
                enabled: win.clip !== null
                onClicked: app.splitClip(win.clip.id, app.snapTime(win.at))
            }
            Button { text: "تقسيم عند المؤشر"; onClicked: app.splitAtPlayhead() }
            Button {
                text: "حذف"
                enabled: win.clip !== null
                onClicked: app.removeClip(win.clip.id)
            }
            Button {
                text: "حذف وإغلاق"
                enabled: win.clip !== null
                onClicked: app.rippleDelete(win.clip.id)
            }
            Button {
                text: "قص البداية"
                enabled: win.clip !== null
                onClicked: app.trimStart(win.clip.id, app.snapTime(win.at))
            }
            Button {
                text: "قص النهاية"
                enabled: win.clip !== null
                onClicked: app.trimEnd(win.clip.id, app.snapTime(win.at))
            }
            Button {
                text: "نقل للمؤشر"
                enabled: win.clip !== null
                onClicked: app.moveClip(win.clip.id, app.snapTime(app.playhead))
            }
            Button { text: "تراجع"; enabled: app.canUndo; onClicked: app.undo() }
            Button { text: "إعادة"; enabled: app.canRedo; onClicked: app.redo() }
        }

        // --- subtitles ---------------------------------------------------
        RowLayout {
            Layout.fillWidth: true
            Label { text: "الترجمة (" + app.subtitles.length + ")"; font.bold: true }
            Item { Layout.fillWidth: true }
            Label { text: app.canUndo ? app.undoLabel : ""; opacity: 0.6 }
        }

        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: app.subtitles
            delegate: ItemDelegate {
                required property var modelData
                required property int index
                width: ListView.view.width
                onClicked: app.setPlayhead(modelData.start)
                contentItem: Column {
                    spacing: 2
                    Label {
                        text: (modelData.start / 1000).toFixed(2) + " → " + (modelData.end / 1000).toFixed(2)
                        font.pixelSize: 11
                        opacity: 0.7
                    }
                    Label {
                        text: modelData.text
                        wrapMode: Text.Wrap
                        width: ListView.view.width - 24
                        horizontalAlignment: modelData.rtl ? Text.AlignRight : Text.AlignLeft
                        layoutDirection: modelData.rtl ? Qt.RightToLeft : Qt.LeftToRight
                    }
                }
            }
        }

        Flow {
            Layout.fillWidth: true
            spacing: 4
            Button { text: "استيراد ترجمة"; onClicked: srtIn.open() }
            Button {
                text: "تصدير ترجمة"
                // Android has no usable save dialog here; the file goes to
                // Documents/ClipForge and the message says where.
                onClicked: {
                    if (Qt.platform.os === "android") app.exportSubtitles("")
                    else srtOut.open()
                }
            }
            Button { text: "-0.5s"; onClicked: app.shiftSubtitles(-500) }
            Button { text: "+0.5s"; onClicked: app.shiftSubtitles(500) }
            Button { text: "تقسيم الترجمة"; onClicked: app.splitSubtitlesAtPlayhead() }
            Button { text: "دمج المتلاصقة"; onClicked: app.mergeSubtitles(120) }
            Button { text: "تقييد للنهاية"; onClicked: app.clampSubtitles(0, app.duration) }
            Button { text: "ترقيم"; onClicked: app.renumberSubtitles() }
        }

        Flow {
            Layout.fillWidth: true
            spacing: 4
            Button {
                text: "حفظ المشروع"
                onClicked: {
                    if (Qt.platform.os === "android") app.saveProject("")
                    else projectOut.open()
                }
            }
            Button { text: "فتح مشروع"; onClicked: projectIn.open() }
            Button {
                text: "ربط الملفات الناقصة"
                enabled: app.missingMedia.length > 0
                onClicked: app.relinkMissing()
            }
            Label {
                text: app.missingMedia.length > 0 ? (app.missingMedia.length + " ملف ناقص") : ""
                color: "orange"
            }
        }
    }
}
