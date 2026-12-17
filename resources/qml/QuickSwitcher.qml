import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Quick open: type a name or path, Enter opens. Plain-style modal list.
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

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
    }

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

    DialogBackground {
        anchors.top: parent.top
        anchors.topMargin: 72
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width - 64, 560)
        height: Math.min(parent.height - 140, column.implicitHeight + 36)

        ColumnLayout {
            id: column
            anchors.fill: parent
            anchors.margins: 18
            spacing: 10

            FindField {
                id: field
                Layout.fillWidth: true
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

            Text {
                visible: root.entries.length === 0
                Layout.fillWidth: true
                Layout.topMargin: 6
                Layout.bottomMargin: 6
                text: translator.t("quick.empty")
                color: theme.secondaryForeground
                opacity: 0.7
                font.pixelSize: theme.textSize
                horizontalAlignment: Text.AlignHCenter
            }

            ListView {
                id: list
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, Math.round(theme.textSize * 16))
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
                    width: list.width - 12
                    x: 6
                    height: Math.round(theme.textSize * 2)
                    radius: Math.min(3, theme.radius)
                    color: index === root.currentIndex ? theme.tint(theme.accent, 0.22)
                          : entryMouse.containsMouse ? theme.tint(theme.foreground, 0.04) : "transparent"

                    Row {
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 6
                        spacing: 7

                        LineIcon {
                            width: 15
                            height: 15
                            anchors.verticalCenter: parent.verticalCenter
                            name: modelData.iconName
                            color: theme.secondaryForeground
                            opacity: 0.8
                        }

                        Text {
                            width: Math.min(implicitWidth, parent.width - 22 - pathText.implicitWidth - 12)
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.name
                            color: theme.foreground
                            font.pixelSize: theme.textSize
                            elide: Text.ElideRight
                        }

                        Text {
                            id: pathText
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.max(0, parent.width - 22 - parent.spacing * 2
                                            - Math.min(parent.width - 22, 160))
                            text: modelData.path === "." ? "" : modelData.path
                            color: theme.secondaryForeground
                            opacity: 0.55
                            font.pixelSize: theme.textSize
                            elide: Text.ElideMiddle
                        }
                    }

                    MouseArea {
                        id: entryMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: root.accept(modelData.relPath)
                    }
                }
            }
        }
    }
}
