import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root

    property string titleText: ""
    property string messageText: ""
    property var actions: []

    anchors.fill: parent
    z: 200
    color: "#A0000000"

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) {
            wheel.accepted = true
        }
    }

    Rectangle {
        width: Math.min(root.width - 64, 640)
        height: panelColumn.implicitHeight + 48
        anchors.centerIn: parent
        radius: 10
        color: theme.surface
        border.width: 1
        border.color: theme.border

        ColumnLayout {
            id: panelColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 24
            spacing: 14

            Text {
                Layout.fillWidth: true
                text: root.titleText
                color: theme.brightForeground
                font.pixelSize: 20
                font.weight: Font.DemiBold
                wrapMode: Text.WordWrap
            }

            Text {
                Layout.fillWidth: true
                text: root.messageText
                color: theme.foreground
                font.pixelSize: 14
                wrapMode: Text.WordWrap
                lineHeight: 1.25
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 10

                Item {
                    Layout.fillWidth: true
                }

                Repeater {
                    model: root.actions

                    delegate: ActionButton {
                        text: modelData.label || ""
                        primary: !!modelData.primary
                        Layout.preferredWidth: modelData.width || 140
                        Layout.preferredHeight: 38
                        onClicked: {
                            if (modelData.action)
                                modelData.action()
                        }
                    }
                }
            }
        }
    }
}
