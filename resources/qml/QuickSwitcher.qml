import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Quick open: type a name or path, Enter opens.
Rectangle {
    id: root

    property var entries: []
    property int currentIndex: -1

    signal accepted(string relPath)
    signal closed()

    anchors.fill: parent
    z: 350
    visible: false
    color: theme.tint(Qt.black, 0.55)

    function refresh(text) {
        entries = controller.notes.quickSwitchFiles(text)
        currentIndex = entries.length > 0 ? 0 : -1
    }

    function open() {
        visible = true
        field.text = ""
        refresh("")
        Qt.callLater(function() {
            field.forceActiveFocus()
            field.selectAll()
        })
    }

    function close() {
        visible = false
        closed()
    }

    function move(delta) {
        if (entries.length === 0)
            return
        currentIndex = (currentIndex + delta + entries.length) % entries.length
        list.positionViewAtIndex(currentIndex, ListView.Contain)
    }

    function accept(rel) {
        const path = rel !== undefined ? rel : (entries.length > 0 && currentIndex >= 0
                                               ? entries[currentIndex].relPath : "")
        if (path.length === 0)
            return
        close()
        accepted(path)
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) { wheel.accepted = true }
    }

    DialogBackground {
        anchors.top: parent.top
        anchors.topMargin: Math.max(40, Math.round(parent.height * 0.12))
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width - 48, 640)
        height: Math.min(parent.height - anchors.topMargin - 32, column.implicitHeight + 28)

        ColumnLayout {
            id: column
            anchors.fill: parent
            anchors.margins: 14
            spacing: 10

            FindField {
                id: field
                Layout.fillWidth: true
                Layout.preferredHeight: Math.round(theme.textSize * 2.7)
                placeholder: translator.t("quick.placeholder")
                onTextEdited: root.refresh(text)
                Keys.onPressed: function(event) {
                    if (event.key === Qt.Key_Down) {
                        root.move(1)
                        event.accepted = true
                    } else if (event.key === Qt.Key_Up) {
                        root.move(-1)
                        event.accepted = true
                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        root.accept()
                        event.accepted = true
                    } else if (event.key === Qt.Key_Escape) {
                        root.close()
                        event.accepted = true
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: theme.tint(theme.foreground, 0.08)
            }

            Text {
                textFormat: Text.PlainText
                visible: root.entries.length === 0
                Layout.fillWidth: true
                Layout.topMargin: 12
                Layout.bottomMargin: 12
                text: translator.t("quick.empty")
                color: theme.secondaryForeground
                opacity: 0.7
                font.pixelSize: theme.textSize
                horizontalAlignment: Text.AlignHCenter
            }

            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredHeight: Math.min(contentHeight, Math.round(theme.textSize * 17))
                Layout.minimumHeight: 60
                visible: root.entries.length > 0
                clip: true
                model: root.entries
                currentIndex: root.currentIndex
                highlightFollowsCurrentItem: false
                boundsBehavior: Flickable.StopAtBounds

                ScrollBar.vertical: ThinScrollBar {
                    ratio: list.visibleArea.heightRatio
                }

                delegate: Rectangle {
                    id: row

                    required property int index
                    required property var modelData
                    readonly property bool selected: index === root.currentIndex

                    width: list.width - 8
                    x: 4
                    height: Math.round(theme.textSize * 2.5)
                    radius: Math.min(4, theme.radius)
                    color: selected ? theme.tint(theme.accent, 0.16)
                         : entryMouse.containsMouse ? theme.tint(theme.foreground, 0.05) : "transparent"

                    Rectangle {
                        visible: row.selected
                        width: 2
                        height: parent.height
                        color: theme.accent
                    }

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        spacing: 9

                        LineIcon {
                            Layout.preferredWidth: 15
                            Layout.preferredHeight: 15
                            name: modelData.iconName ? modelData.iconName : "file"
                            color: row.selected ? theme.accent : theme.secondaryForeground
                            opacity: 0.85
                        }

                        Text {
                            Layout.fillWidth: true
                            text: modelData.name
                            textFormat: Text.PlainText
                            color: row.selected ? theme.brightForeground : theme.foreground
                            font.pixelSize: theme.textSize
                            elide: Text.ElideRight
                        }

                        Text {
                            Layout.preferredWidth: Math.min(220, Math.round(list.width * 0.38))
                            Layout.maximumWidth: Math.round(list.width * 0.45)
                            visible: modelData.path !== undefined && modelData.path !== "."
                            text: modelData.path === "." ? "" : modelData.path
                            textFormat: Text.PlainText
                            color: theme.secondaryForeground
                            opacity: 0.55
                            font.pixelSize: theme.textSize
                            horizontalAlignment: Text.AlignRight
                            elide: Text.ElideMiddle
                        }
                    }

                    MouseArea {
                        id: entryMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: root.accept(row.modelData.relPath)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: translator.t("quick.hint")
                    color: theme.secondaryForeground
                    opacity: 0.5
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    elide: Text.ElideRight
                }

                Text {
                    textFormat: Text.PlainText
                    visible: root.entries.length > 0 && root.currentIndex >= 0
                    text: (root.currentIndex + 1) + " / " + root.entries.length
                    color: theme.secondaryForeground
                    opacity: 0.55
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                }
            }
        }
    }
}
