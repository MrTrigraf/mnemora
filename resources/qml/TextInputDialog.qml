import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root

    property string titleText: ""
    property string messageText: ""
    property alias text: field.text
    property string placeholderText: ""
    property string errorText: ""
    property string confirmText: translator.t("dialog.ok")
    property bool selectAllOnOpen: true

    signal accepted(string text)
    signal cancelled()

    anchors.fill: parent
    z: 220
    color: "#A0000000"

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) {
            wheel.accepted = true
        }
    }

    Rectangle {
        width: Math.min(parent.width - 64, 560)
        height: column.implicitHeight + 48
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

            Text {
                Layout.fillWidth: true
                visible: root.messageText.length > 0
                text: root.messageText
                color: theme.foreground
                font.pixelSize: 13
                wrapMode: Text.WordWrap
                lineHeight: 1.25
            }

            TextField {
                id: field
                Layout.fillWidth: true
                Layout.preferredHeight: 38
                color: theme.foreground
                placeholderText: root.placeholderText
                placeholderTextColor: theme.muted
                selectionColor: theme.selection
                selectedTextColor: theme.selectionForeground
                font.pixelSize: 14
                selectByMouse: true

                background: Rectangle {
                    color: theme.background
                    radius: 6
                    border.width: 1
                    border.color: field.activeFocus ? theme.accent : theme.border
                }

                onAccepted: root.accepted(field.text)
                Keys.onEscapePressed: root.cancelled()
            }

            Text {
                Layout.fillWidth: true
                visible: root.errorText.length > 0
                text: root.errorText
                color: theme.red
                font.pixelSize: 12
                wrapMode: Text.WordWrap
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
                    Layout.preferredWidth: 160
                    Layout.preferredHeight: 38
                    onClicked: root.accepted(field.text)
                }
            }
        }
    }

    onVisibleChanged: {
        if (visible) {
            Qt.callLater(function() {
                field.forceActiveFocus()
                if (root.selectAllOnOpen)
                    field.selectAll()
            })
        }
    }
}
