import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Choose a destination folder inside the vault, in the Plain style.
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
    color: theme.tint(Qt.black, 0.55)
    focus: visible

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) {
            wheel.accepted = true
        }
    }

    DialogBackground {
        width: Math.min(parent.width - 48, 440)
        height: Math.min(parent.height - 48, column.implicitHeight + 44)
        anchors.centerIn: parent

        ColumnLayout {
            id: column
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 22
            spacing: 12

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: root.titleText
                color: theme.brightForeground
                font.pixelSize: Math.round(theme.textSize * 1.333)
                font.weight: Font.Bold
                wrapMode: Text.WordWrap
            }

            ListView {
                id: folderList
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, Math.round(theme.textSize * 14))
                clip: true
                model: root.folders
                boundsBehavior: Flickable.StopAtBounds
                focus: true
                KeyNavigation.priority: KeyNavigation.BeforeItem

                ScrollBar.vertical: ThinScrollBar { ratio: folderList.visibleArea.heightRatio }

                Keys.onEscapePressed: root.cancelled()
                Keys.onReturnPressed: root.accepted(root.selectedRelPath)
                Keys.onEnterPressed: root.accepted(root.selectedRelPath)

                delegate: Rectangle {
                    width: folderList.width - (6 * 2)
                    x: 6
                    height: Math.round(theme.textSize * 2)
                    radius: Math.min(3, theme.radius)
                    color: root.selectedRelPath === modelData.relPath ? theme.tint(theme.accent, 0.22)
                          : (folderMouse.containsMouse ? theme.tint(theme.foreground, 0.04) : "transparent")

                    Row {
                        anchors.fill: parent
                        anchors.leftMargin: 6 + modelData.depth * 16
                        anchors.rightMargin: 6
                        spacing: 7

                        Item {
                            width: 15
                            height: 15
                            anchors.verticalCenter: parent.verticalCenter

                            LineIcon {
                                anchors.fill: parent
                                name: modelData.depth === 0 ? "home" : "folder"
                                color: theme.secondaryForeground
                                opacity: 0.8
                            }
                        }

                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - 22
                            text: modelData.name
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            color: theme.foreground
                            font.pixelSize: theme.textSize
                        }
                    }

                    MouseArea {
                        id: folderMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: {
                            root.selectedRelPath = modelData.relPath
                            folderList.forceActiveFocus()
                        }
                        onDoubleClicked: root.accepted(modelData.relPath)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignRight
                Layout.topMargin: 4
                spacing: 8

                Item {
                    Layout.fillWidth: true
                }

                DialogButton {
                    text: translator.t("dialog.cancel")
                    onClicked: root.cancelled()
                }

                DialogButton {
                    primary: true
                    text: root.confirmText
                    onClicked: root.accepted(root.selectedRelPath)
                }
            }
        }
    }

    onVisibleChanged: {
        if (visible) {
            selectedRelPath = initialRelPath
            folderList.forceActiveFocus()
        }
    }

    Keys.onEscapePressed: root.cancelled()
}
