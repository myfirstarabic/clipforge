import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The timeline strip: one row per track, clips as blocks with their names, a
// playhead, drag to move, edges to trim, zoom, and the export in/out marks.
//
// It draws what the engine holds and sends edits back through the controller; it
// keeps no copy of the model, so a refused edit simply redraws the old position.
Item {
    id: view

    property var app
    property real pxPerMs: 0.06

    readonly property int labelWidth: 78
    readonly property int rowHeight: 44
    readonly property real contentWidth: Math.max(1, (app ? app.duration : 0) * pxPerMs)
    readonly property real outMs: app && app.exportEndMs > 0 ? app.exportEndMs : (app ? app.duration : 0)

    implicitHeight: 260

    function clipsOn(trackId) {
        var out = []
        var all = app ? app.clips : []
        for (var i = 0; i < all.length; ++i)
            if (all[i].track === trackId)
                out.push(all[i])
        return out
    }

    Rectangle {
        anchors.fill: parent
        color: "#171717"
        border.color: "#2e2e2e"
        border.width: 1
        radius: 4
    }

    Label {
        anchors.centerIn: parent
        visible: !app || !app.tracks || app.tracks.length === 0
        text: "لا مسارات بعد"
        opacity: 0.5
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 4
        spacing: 2

        RowLayout {
            Layout.fillWidth: true
            Label { text: "تكبير"; opacity: 0.75 }
            Slider {
                Layout.fillWidth: true
                from: 0.01
                to: 0.4
                value: view.pxPerMs
                onMoved: view.pxPerMs = value
            }
            Label {
                text: Math.round(view.pxPerMs * 1000) + " بكسل/ثانية"
                opacity: 0.6
                font.pixelSize: 11
            }
        }

        Flickable {
            id: flick
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 80
            contentWidth: view.labelWidth + view.contentWidth + 24
            contentHeight: rows.height
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.horizontal: ScrollBar { policy: ScrollBar.AsNeeded }

            Item {
                id: canvas
                width: flick.contentWidth
                height: Math.max(rows.height, 1)

                // Click on empty space to move the playhead. It sits at the bottom
                // of the stack so a clip block gets the press first.
                MouseArea {
                    anchors.fill: parent
                    onClicked: function (mouse) {
                        var t = mouse.x - view.labelWidth
                        if (t >= 0) app.setPlayhead(app.snapTime(Math.round(t / view.pxPerMs)))
                    }
                }

                // The shaded export range, under the clips.
                Rectangle {
                    visible: app && !app.exportWholeTimeline
                    x: view.labelWidth + (app ? app.exportStartMs : 0) * view.pxPerMs
                    width: Math.max(0, (view.outMs - (app ? app.exportStartMs : 0)) * view.pxPerMs)
                    height: canvas.height
                    color: "#26ffcc66"
                }

                Column {
                    id: labels
                    width: view.labelWidth
                    height: (app ? app.tracks.length : 0) * view.rowHeight
                    Repeater {
                        model: app ? app.tracks : []
                        delegate: Item {
                            width: view.labelWidth
                            height: view.rowHeight
                            Label {
                                anchors.fill: parent
                                anchors.leftMargin: 6
                                verticalAlignment: Text.AlignVCenter
                                text: modelData.name
                                elide: Text.ElideRight
                                opacity: modelData.visible ? 0.9 : 0.35
                                font.pixelSize: 12
                            }
                        }
                    }
                }

                Column {
                    id: rows
                    x: view.labelWidth
                    width: view.contentWidth
                    height: (app ? app.tracks.length : 0) * view.rowHeight
                    Repeater {
                        model: app ? app.tracks : []
                        delegate: Item {
                            id: rowItem
                            width: rows.width
                            height: view.rowHeight
                            Rectangle {
                                anchors.fill: parent
                                color: index % 2 === 0 ? "#1c1c1c" : "#242424"
                            }

                            Repeater {
                                model: view.clipsOn(modelData.id)
                                delegate: Rectangle {
                                    id: block
                                    property var clipData: modelData
                                    x: clipData.start * view.pxPerMs
                                    y: 5
                                    width: Math.max(14, clipData.dur * view.pxPerMs)
                                    height: rowItem.height - 10
                                    radius: 3
                                    color: "#2f5f96"
                                    border.color: "#79a9dd"
                                    border.width: 1

                                    Text {
                                        anchors.fill: parent
                                        anchors.margins: 4
                                        anchors.leftMargin: 10
                                        text: clipData.name && clipData.name.length ? clipData.name : clipData.source
                                        color: "white"
                                        font.pixelSize: 11
                                        elide: Text.ElideRight
                                        verticalAlignment: Text.AlignVCenter
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        anchors.leftMargin: 9
                                        anchors.rightMargin: 9
                                        drag.target: block
                                        drag.axis: Drag.XAxis
                                        drag.minimumX: 0
                                        onReleased: {
                                            var wanted = Math.round(block.x / view.pxPerMs)
                                            block.x = clipData.start * view.pxPerMs
                                            app.moveClip(clipData.id, app.snapTime(wanted))
                                        }
                                    }

                                    // Left edge: trim the head, which moves the
                                    // source in point with it.
                                    Rectangle {
                                        width: 9
                                        height: parent.height
                                        color: "#a8c8ee"
                                        opacity: 0.5
                                        MouseArea {
                                            anchors.fill: parent
                                            property real pressX: 0
                                            property real pressWidth: 0
                                            onPressed: {
                                                pressX = block.x
                                                pressWidth = block.width
                                            }
                                            onPositionChanged: {
                                                if (!pressed) return
                                                var dx = Math.min(mouse.x, pressWidth - 14)
                                                block.x = Math.max(0, pressX + dx)
                                                block.width = Math.max(14, pressWidth - dx)
                                            }
                                            onReleased: {
                                                var newStart = Math.round(block.x / view.pxPerMs)
                                                block.x = clipData.start * view.pxPerMs
                                                block.width = Math.max(14, clipData.dur * view.pxPerMs)
                                                app.trimStart(clipData.id, app.snapTime(newStart))
                                            }
                                        }
                                    }

                                    // Right edge: trim the tail.
                                    Rectangle {
                                        width: 9
                                        height: parent.height
                                        x: parent.width - width
                                        color: "#a8c8ee"
                                        opacity: 0.5
                                        MouseArea {
                                            anchors.fill: parent
                                            property real pressWidth: 0
                                            onPressed: pressWidth = block.width
                                            onPositionChanged: {
                                                if (!pressed) return
                                                block.width = Math.max(14, pressWidth + mouse.x)
                                            }
                                            onReleased: {
                                                var newEnd = Math.round((block.x + block.width) / view.pxPerMs)
                                                block.width = Math.max(14, clipData.dur * view.pxPerMs)
                                                app.trimEnd(clipData.id, app.snapTime(newEnd))
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // Marks and the playhead, on top so they stay visible over clips.
                Rectangle {
                    visible: app && !app.exportWholeTimeline
                    x: view.labelWidth + (app ? app.exportStartMs : 0) * view.pxPerMs - 1
                    width: 2
                    height: canvas.height
                    color: "#ffcc66"
                }
                Rectangle {
                    visible: app && !app.exportWholeTimeline
                    x: view.labelWidth + view.outMs * view.pxPerMs - 1
                    width: 2
                    height: canvas.height
                    color: "#ffcc66"
                }
                Rectangle {
                    x: view.labelWidth + (app ? app.playhead : 0) * view.pxPerMs - 1
                    width: 2
                    height: canvas.height
                    color: "#ff5555"
                }
                Rectangle {
                    x: view.labelWidth + (app ? app.playhead : 0) * view.pxPerMs - 6
                    width: 12
                    height: 8
                    color: "#ff5555"
                    MouseArea {
                        anchors.fill: parent
                        drag.target: parent
                        drag.axis: Drag.XAxis
                        drag.minimumX: view.labelWidth - 6
                        onReleased: {
                            var t = (parent.x + 6 - view.labelWidth) / view.pxPerMs
                            parent.x = view.labelWidth + app.playhead * view.pxPerMs - 6
                            app.setPlayhead(app.snapTime(Math.round(t)))
                        }
                    }
                }
            }
        }
    }
}
