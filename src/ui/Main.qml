import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Dialogs
import QtMultimedia

// ClipForge Studio - QML shell.
//
// Everything here talks to the engine through the Controller; no editing logic lives
// in QML. The shape is: a fixed bar at the top for the project, a fixed bar at the
// bottom for the export, and in between the preview, the timeline strip and one of
// three tabs. Nothing on this page scrolls as a whole - only the list inside the tab
// that needs it - so on a 430x880 phone every control is reachable without dragging
// the page.
ApplicationWindow {
    id: win
    visible: true
    width: 430
    height: 880
    title: "ClipForge Studio"
    Material.theme: Material.Dark

    // A tablet or a desktop window gets the strip on top and the tools beside it.
    readonly property bool wide: width >= 720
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
    FileDialog {
        id: exportDialog
        title: "تصدير MP4"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "mp4"
        nameFilters: ["فيديو MP4 (*.mp4)"]
        onAccepted: app.exportTimeline(selectedFile)
    }

    // ---- top bar: the project ---------------------------------------------
    header: ToolBar {
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 8
            Label {
                text: "ClipForge"
                font.bold: true
                font.pixelSize: 18
            }
            Label {
                text: app.duration > 0 ? (app.duration / 1000).toFixed(1) + " ثانية" : "مشروع فاضي"
                opacity: 0.6
                Layout.leftMargin: 8
            }
            Item { Layout.fillWidth: true }
            Button { text: "فتح"; flat: true; onClicked: projectIn.open() }
            Button {
                text: "حفظ"
                flat: true
                onClicked: {
                    if (Qt.platform.os === "android") app.saveProject("")
                    else projectOut.open()
                }
            }
        }
    }

    // ---- bottom bar: the export -------------------------------------------
    footer: ToolBar {
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 8
            visible: app.exportAvailable
            Button {
                text: "تصدير"
                highlighted: true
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
                text: "إعدادات"
                flat: true
                onClicked: settingsDialog.open()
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
                elide: Text.ElideRight
                Layout.fillWidth: true
                Layout.maximumWidth: 260
                visible: app.exportMessage !== "" && !app.exporting
            }
        }
    }

    // Export settings, out of the way until asked for.
    Dialog {
        id: settingsDialog
        title: "إعدادات التصدير"
        modal: true
        width: Math.min(win.width - 32, 420)
        x: (win.width - width) / 2
        y: 80
        standardButtons: Dialog.Close
        ColumnLayout {
            width: parent.width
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
                Label { text: "الإطارات/ث" }
                ComboBox {
                    id: fpsBox
                    Layout.fillWidth: true
                    model: ["25", "30", "60"]
                    currentIndex: 0
                    onActivated: app.exportFps = parseInt(model[currentIndex])
                }
                Label { text: "kbps" }
                SpinBox {
                    from: 500
                    to: 20000
                    stepSize: 500
                    value: app.exportBitrate
                    onValueModified: app.exportBitrate = value
                }
            }
            CheckBox {
                text: "المخطط الزمني كله"
                checked: app.exportWholeTimeline
                onToggled: app.exportWholeTimeline = checked
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "من (ms)" }
                SpinBox {
                    Layout.fillWidth: true
                    from: 0
                    to: Math.max(0, app.duration)
                    stepSize: 100
                    value: app.exportStartMs
                    enabled: !app.exportWholeTimeline
                    onValueModified: app.exportStartMs = value
                }
                Label { text: "إلى (ms)" }
                SpinBox {
                    Layout.fillWidth: true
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

    // ---- the body ----------------------------------------------------------
    // A GridLayout, because the phone wants one column and a wide window wants two,
    // and that is a change of direction rather than of content.
    GridLayout {
        anchors.fill: parent
        anchors.margins: 8
        columns: win.wide ? 2 : 1
        rowSpacing: 8
        columnSpacing: 8

        // Left column: what you are cutting, and the strip you cut it on.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: win.wide ? win.height : win.height * 0.57
            spacing: 6

            VideoOutput {
                id: screen
                Layout.fillWidth: true
                // A share of the height on both, rather than filling: filling pushed the
                // slider and the strip to the bottom of the column on a wide window.
                Layout.preferredHeight: win.wide ? win.height * 0.42
                                                 : Math.max(96, win.height * 0.17)
                Layout.minimumHeight: 110
                Layout.maximumHeight: win.wide ? win.height * 0.42
                                                   : Math.max(96, win.height * 0.17)
                Label {
                    anchors.centerIn: parent
                    visible: win.clip === null
                    text: "اختر مقطعًا من القائمة لتعاينه"
                    opacity: 0.45
                }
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
                Label { text: (win.at / 1000).toFixed(2) + "s" }
                Slider {
                    Layout.fillWidth: true
                    from: 0
                    to: Math.max(1, app.duration)
                    value: app.playhead
                    onMoved: app.setPlayhead(value)
                }
                Label { text: (app.duration / 1000).toFixed(2) + "s"; opacity: 0.6 }
            }

            // The strip: fixed share of the screen, full width, always visible.
            // controller: app - the property is called controller inside the strip,
            // because a property named app would shadow the application object and
            // 'app: app' would assign the property to itself. That is exactly what
            // happened: the strip had no model and drew nothing at all.
            TimelineView {
                Layout.fillWidth: true
                // On a wide window the strip is what grows with the leftover space:
                // a box layout spreads unused space over every item when none of them
                // can grow, and that is what stretched the preview instead.
                Layout.fillHeight: win.wide
                Layout.preferredHeight: Math.max(150, Math.min(280, win.height * 0.28))
                controller: app
            }

            // Cut tools sit directly under the strip they act on: one row, scrolled
            // sideways, so they never push the rest of the window off the screen.
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: 46
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                Row {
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
            }
        }

        // Right column (or the rest of the phone): tracks, clips, subtitles.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: win.wide ? win.height : win.height * 0.43
            spacing: 6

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

            TabBar {
                id: tabs
                Layout.fillWidth: true
                TabButton { text: "المقاطع" }
                TabButton { text: "الترجمة" }
                TabButton { text: "المشروع" }
            }

            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: tabs.currentIndex

                // --- the clips on the selected track -------------------------
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    ListView {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        spacing: 3
                        model: win.trackClips
                        delegate: ItemDelegate {
                            required property var modelData
                            width: ListView.view.width
                            highlighted: win.clip !== null && win.clip.id === modelData.id
                            text: (modelData.name.length > 0 ? modelData.name : ("#" + modelData.id))
                                  + "   " + (modelData.dur / 1000).toFixed(1) + "s"
                                  + "   @" + (modelData.start / 1000).toFixed(1) + "s"
                            onClicked: win.select(modelData)
                        }
                        Label {
                            anchors.centerIn: parent
                            visible: win.trackClips.length === 0
                            text: "لا مقاطع في هذا المسار"
                            opacity: 0.6
                        }
                    }
                }

                // --- subtitles ----------------------------------------------
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Flow {
                        Layout.fillWidth: true
                        spacing: 4
                        Button { text: "استيراد"; onClicked: srtIn.open() }
                        Button {
                            text: "تصدير"
                            onClicked: {
                                if (Qt.platform.os === "android") app.exportSubtitles("")
                                else srtOut.open()
                            }
                        }
                        Button { text: "-0.5s"; onClicked: app.shiftSubtitles(-500) }
                        Button { text: "+0.5s"; onClicked: app.shiftSubtitles(500) }
                        Button { text: "تقسيم"; onClicked: app.splitSubtitlesAtPlayhead() }
                        Button { text: "دمج"; onClicked: app.mergeSubtitles(120) }
                        Button { text: "تقييد"; onClicked: app.clampSubtitles(0, app.duration) }
                        Button { text: "ترقيم"; onClicked: app.renumberSubtitles() }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Label { text: "الترجمة (" + app.subtitles.length + ")"; font.bold: true }
                        Item { Layout.fillWidth: true }
                        Label { text: app.canUndo ? app.undoLabel : ""; opacity: 0.6; elide: Text.ElideRight }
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
                                }
                            }
                        }
                    }
                }

                // --- the project --------------------------------------------
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 6
                    Flow {
                        Layout.fillWidth: true
                        spacing: 4
                        Button { text: "فتح مشروع"; onClicked: projectIn.open() }
                        Button {
                            text: "حفظ نسخة"
                            onClicked: {
                                if (Qt.platform.os === "android") app.saveProject("")
                                else projectOut.open()
                            }
                        }
                        Button {
                            text: "ربط الملفات الناقصة"
                            enabled: app.missingMedia.length > 0
                            onClicked: app.relinkMissing()
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        opacity: 0.7
                        text: app.missingMedia.length > 0
                              ? (app.missingMedia.length + " ملف ناقص: " + app.missingMedia.join("، "))
                              : "كل الملفات موجودة."
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        opacity: 0.7
                        text: "المسارات: " + app.tracks.length + "   المقاطع: " + app.clips.length
                    }
                    Item { Layout.fillHeight: true }
                }
            }
        }
    }
}
