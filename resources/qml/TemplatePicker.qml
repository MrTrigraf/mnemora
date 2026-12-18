import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Pick a template from Templates/ in the current vault.
Rectangle {
    id: root

    property string titleText: ""
    property var entries: []
    property int currentIndex: -1

    signal accepted(string templateRel)
    signal closed()

    anchors.fill: parent
    z: 370
    visible: false
    color: theme.tint(Qt.black, 0.55)

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
    }

    function open(title) {
        titleText = title
        entries = controller.notes.templates()
        currentIndex = entries.length > 0 ? 0 : -1
        visible = true
        Qt.callLater(function() {
            list.forceActiveFocus()
            if (currentIndex >= 0)
                list.currentIndex = currentIndex
        })
    }

    function close() {
        visible = false
        closed()
    }

    function accept(templateRel) {
        const rel = templateRel !== undefined ? templateRel
                    : (entries.length > 0 && currentIndex >= 0 ? entries[currentIndex].relPath : "")
        if (!rel || rel.length === 0)
            return
        close()
        accepted(rel)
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
                text: root.titleText
                color: theme.brightForeground
                font.pixelSize: Math.round(theme.textSize * 1.333)
                font.weight: Font.Bold
                elide: Text.ElideRight
            }

            Text {
                textFormat: Text.PlainText
                visible: root.entries.length === 0
                Layout.fillWidth: true
                Layout.topMargin: 8
                Layout.bottomMargin: 8
                text: translator.t("templates.empty")
                color: theme.secondaryForeground
                opacity: 0.7
                font.pixelSize: theme.textSize
                horizontalAlignment: Text.AlignHCenter
            }

            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.preferredHeight: Math.min(contentHeight, Math.round(theme.textSize * 18))
                Layout.minimumHeight: 60
                visible: root.entries.length > 0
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
                        if (root.entries.length > 0) {
                            root.currentIndex = (root.currentIndex + 1 + root.entries.length) % root.entries.length
                            list.currentIndex = root.currentIndex
                            list.positionViewAtIndex(root.currentIndex, ListView.Contain)
                        }
                        event.accepted = true
                    } else if (event.key === Qt.Key_Up) {
                        if (root.entries.length > 0) {
                            root.currentIndex = (root.currentIndex - 1 + root.entries.length) % root.entries.length
                            list.currentIndex = root.currentIndex
                            list.positionViewAtIndex(root.currentIndex, ListView.Contain)
                        }
                        event.accepted = true
                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        root.accept()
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
                          : itemMouse.containsMouse ? theme.tint(theme.foreground, 0.04) : "transparent"

                    Row {
                        anchors.fill: parent
                        anchors.leftMargin: 6
                        anchors.rightMargin: 6
                        spacing: 7

                        LineIcon {
                            width: 15
                            height: 15
                            anchors.verticalCenter: parent.verticalCenter
                            name: "file"
                            color: theme.secondaryForeground
                            opacity: 0.8
                        }

                        Text {
                            textFormat: Text.PlainText
                            width: parent.width - 22
                            anchors.verticalCenter: parent.verticalCenter
                            text: modelData.name
                            color: theme.foreground
                            font.pixelSize: theme.textSize
                            elide: Text.ElideMiddle
                        }
                    }

                    MouseArea {
                        id: itemMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: root.accept(modelData.relPath)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignRight
                spacing: 8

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
