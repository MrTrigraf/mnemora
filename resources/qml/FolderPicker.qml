import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root

    property string titleText: ""
    property string confirmText: translator.t("dialog.move.confirm")
    property var folders: []
    property string initialRelPath: ""
    property string selectedRelPath: ""

    signal accepted(string relPath)
    signal cancelled()

    anchors.fill: parent
    z: 210
    color: "#A0000000"
    focus: visible

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) {
            wheel.accepted = true
        }
    }

    Rectangle {
        width: Math.min(parent.width - 64, 560)
        height: Math.min(parent.height - 96, column.implicitHeight + 48)
        anchors.centerIn: parent
        radius: 10
        color: theme.surface
        border.width: 1
        border.color: theme.border

        ColumnLayout {
            id: column
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 24
            spacing: 12

            Text {
                Layout.fillWidth: true
                text: root.titleText
                color: theme.brightForeground
                font.pixelSize: 20
                font.weight: Font.DemiBold
                wrapMode: Text.WordWrap
            }

            ListView {
                id: folderList
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, 340)
                clip: true
                model: root.folders
                boundsBehavior: Flickable.StopAtBounds

                ScrollBar.vertical: ScrollBar {
                    policy: ScrollBar.AsNeeded
                }

                delegate: Rectangle {
                    width: folderList.width
                    height: 30
                    radius: 4
                    color: root.selectedRelPath === modelData.relPath ? theme.selection
                          : (folderMouse.containsMouse ? theme.surfaceAlt : "transparent")

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 8 + modelData.depth * 16
                        anchors.rightMargin: 8
                        spacing: 6

                        Text {
                            text: modelData.depth === 0 ? "\u2302" : "\u25b8"
                            color: theme.muted
                            font.pixelSize: 12
                            Layout.preferredWidth: 14
                        }

                        Text {
                            Layout.fillWidth: true
                            text: modelData.name
                            color: theme.foreground
                            font.pixelSize: 13
                            elide: Text.ElideMiddle
                        }
                    }

                    MouseArea {
                        id: folderMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: root.selectedRelPath = modelData.relPath
                        onDoubleClicked: root.accepted(modelData.relPath)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 4
                spacing: 10

                Item {
                    Layout.fillWidth: true
                }

                ActionButton {
                    text: translator.t("dialog.cancel")
                    Layout.preferredWidth: 110
                    Layout.preferredHeight: 38
                    onClicked: root.cancelled()
                }

                ActionButton {
                    primary: true
                    text: root.confirmText
                    Layout.preferredWidth: 170
                    Layout.preferredHeight: 38
                    onClicked: root.accepted(root.selectedRelPath)
                }
            }
        }
    }

    onVisibleChanged: {
        if (visible) {
            selectedRelPath = initialRelPath
            forceActiveFocus()
        }
    }

    Keys.onEscapePressed: root.cancelled()
}
