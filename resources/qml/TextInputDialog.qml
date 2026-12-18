import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Name prompt in the Plain style: title, place, field, error and buttons.
Rectangle {
    id: root

    property string titleText: ""
    property string messageText: ""
    property alias text: field.text
    property string placeholderText: ""
    property string errorText: ""
    property string confirmText: translator.t("dialog.ok")
    property bool selectBaseName: true

    signal accepted(string text)
    signal cancelled()

    anchors.fill: parent
    z: 220
    color: theme.tint(Qt.black, 0.55)

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) {
            wheel.accepted = true
        }
    }

    DialogBackground {
        width: Math.min(parent.width - 48, 440)
        height: column.implicitHeight + 44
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

            Text {
                Layout.fillWidth: true
                visible: root.messageText.length > 0
                text: root.messageText
                textFormat: Text.PlainText
                color: theme.secondaryForeground
                font.pixelSize: theme.textSize
                elide: Text.ElideMiddle
            }

            FindField {
                id: field
                Layout.fillWidth: true
                Layout.preferredHeight: Math.round(theme.textSize * 2.7)
                placeholder: root.placeholderText

                Keys.onReturnPressed: root.accepted(field.text)
                Keys.onEnterPressed: root.accepted(field.text)
                Keys.onEscapePressed: root.cancelled()
            }

            Text {
                Layout.fillWidth: true
                visible: root.errorText.length > 0
                text: root.errorText
                textFormat: Text.PlainText
                color: theme.red
                font.pixelSize: theme.textSize
                wrapMode: Text.Wrap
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
                    onClicked: root.accepted(field.text)
                }
            }
        }
    }

    onVisibleChanged: {
        if (visible) {
            Qt.callLater(function() {
                field.forceActiveFocus()
                if (root.selectBaseName) {
                    const dot = field.text.lastIndexOf(".")
                    field.select(0, dot > 0 ? dot : field.text.length)
                } else {
                    field.selectAll()
                }
            })
        }
    }
}
