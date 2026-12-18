import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Pick one of the built-in line icons for a note or folder.
Rectangle {
    id: root

    property string targetRel: ""
    property bool targetIsDir: false
    property string currentIcon: ""
    property var entries: []
    property int currentIndex: 0

    signal accepted(string iconName)
    signal closed()

    anchors.fill: parent
    z: 375
    visible: false
    color: theme.tint(Qt.black, 0.55)

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
    }

    function open(relPath, isDir, iconName) {
        targetRel = relPath
        targetIsDir = isDir
        currentIcon = iconName
        entries = controller.notes.availableIcons()
        currentIndex = Math.max(0, entries.indexOf(iconName))
        visible = true
        Qt.callLater(function() {
            list.forceActiveFocus()
            list.currentIndex = currentIndex
        })
    }

    function close() {
        visible = false
        closed()
    }

    function choose(iconName) {
        close()
        accepted(iconName)
    }

    DialogBackground {
        anchors.centerIn: parent
        width: Math.min(parent.width - 64, 460)
        height: Math.min(parent.height - 96, column.implicitHeight + 40)

        ColumnLayout {
            id: column
            anchors.fill: parent
            anchors.margins: 20
            spacing: 10

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: translator.t("icons.title")
                color: theme.brightForeground
                font.pixelSize: Math.round(theme.textSize * 1.333)
                font.weight: Font.Bold
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: translator.t("icons.message").replace("%1", root.targetRel)
                color: theme.secondaryForeground
                font.pixelSize: theme.textSize
                elide: Text.ElideMiddle
            }

            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredHeight: Math.min(contentHeight, Math.round(theme.textSize * 18))
                Layout.minimumHeight: 60
                clip: true
                model: root.entries
                currentIndex: root.currentIndex
                highlightFollowsCurrentItem: false
                boundsBehavior: Flickable.StopAtBounds
                focus: true

                ScrollBar.vertical: ThinScrollBar {
                    ratio: list.visibleArea.heightRatio
                }

                Keys.onPressed: function(event) {
                    if (event.key === Qt.Key_Down) {
                        root.currentIndex = (root.currentIndex + 1 + root.entries.length) % root.entries.length
                        list.currentIndex = root.currentIndex
                        list.positionViewAtIndex(root.currentIndex, ListView.Contain)
                        event.accepted = true
                    } else if (event.key === Qt.Key_Up) {
                        root.currentIndex = (root.currentIndex - 1 + root.entries.length) % root.entries.length
                        list.currentIndex = root.currentIndex
                        list.positionViewAtIndex(root.currentIndex, ListView.Contain)
                        event.accepted = true
                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        root.choose(root.entries[root.currentIndex])
                        event.accepted = true
                    } else if (event.key === Qt.Key_Escape) {
                        root.close()
                        event.accepted = true
                    }
                }

                delegate: Rectangle {
                    width: list.width - 12
                    x: 6
                    height: Math.round(theme.textSize * 2)
                    radius: Math.min(3, theme.radius)
                    color: index === root.currentIndex ? theme.tint(theme.accent, 0.22)
                          : iconMouse.containsMouse ? theme.tint(theme.foreground, 0.04) : "transparent"

                    Row {
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 6
                        spacing: 8

                        LineIcon {
                            width: 15
                            height: 15
                            anchors.verticalCenter: parent.verticalCenter
                            name: modelData
                            color: index === root.currentIndex ? theme.accent : theme.secondaryForeground
                        }

                        Text {
                            textFormat: Text.PlainText
                            width: parent.width - 26
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData
                            color: theme.foreground
                            font.pixelSize: theme.textSize
                            elide: Text.ElideRight
                        }

                        Text {
                            textFormat: Text.PlainText
                            visible: modelData === root.currentIcon
                            anchors.verticalCenter: parent.verticalCenter
                            text: "\u2713"
                            color: theme.accent
                            font.pixelSize: theme.textSize
                        }
                    }

                    MouseArea {
                        id: iconMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: root.choose(modelData)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                DialogButton {
                    text: translator.t("icons.reset")
                    onClicked: root.choose("")
                }

                Item {
                    Layout.fillWidth: true
                }

                DialogButton {
                    text: translator.t("dialog.cancel")
                    onClicked: root.close()
                }
            }
        }
    }
}
