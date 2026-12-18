import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Git askpass prompt: username, password/passphrase or SSH host confirmation.
Rectangle {
    id: root

    anchors.fill: parent
    z: 600
    visible: controller.git.askpassVisible
    color: theme.tint(Qt.black, 0.62)

    onVisibleChanged: {
        if (visible) {
            field.text = ""
            Qt.callLater(function() {
                if (controller.git.askpassYesNo)
                    root.forceActiveFocus()
                else
                    field.forceActiveFocus()
            })
        }
    }

    function answer(value) {
        field.text = ""
        controller.git.answerAskpass(value)
    }

    function cancel() {
        field.text = ""
        controller.git.cancelAskpass()
    }

    Keys.onEscapePressed: function(event) {
        cancel()
        event.accepted = true
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) { wheel.accepted = true }
    }

    DialogBackground {
        width: Math.min(parent.width - 48, 520)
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
                text: translator.t("git.askpass.title")
                color: theme.brightForeground
                font.pixelSize: Math.round(theme.textSize * 1.333)
                font.weight: Font.Bold
            }

            Text {
                Layout.fillWidth: true
                text: controller.git.askpassPrompt
                textFormat: Text.PlainText
                color: theme.foreground
                font.pixelSize: theme.textSize
                wrapMode: Text.Wrap
            }

            FindField {
                id: field
                Layout.fillWidth: true
                Layout.preferredHeight: Math.round(theme.textSize * 2.7)
                visible: !controller.git.askpassYesNo
                placeholder: translator.t("git.askpass.placeholder")
                echoMode: controller.git.askpassPassword ? TextInput.Password : TextInput.Normal
                onAccepted: root.answer(field.text)
                Keys.onEscapePressed: function(event) {
                    root.cancel()
                    event.accepted = true
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignRight
                Layout.topMargin: 4
                spacing: 8

                Item { Layout.fillWidth: true }

                DialogButton {
                    text: translator.t("dialog.cancel")
                    onClicked: root.cancel()
                }

                DialogButton {
                    visible: controller.git.askpassYesNo
                    text: translator.t("dialog.no")
                    onClicked: root.answer("no")
                }

                DialogButton {
                    visible: controller.git.askpassYesNo
                    primary: true
                    text: translator.t("dialog.yes")
                    onClicked: root.answer("yes")
                }

                DialogButton {
                    visible: !controller.git.askpassYesNo
                    primary: true
                    text: translator.t("dialog.ok")
                    onClicked: root.answer(field.text)
                }
            }
        }
    }
}
