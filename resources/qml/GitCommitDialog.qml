import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Commit message dialog in the Plain style.
Rectangle {
    id: root

    property int stagedCount: 0
    property int changeCount: 0
    property int conflictedCount: 0
    property bool busy: false

    signal accepted(string message)
    signal cancelled()

    anchors.fill: parent
    z: 230
    color: theme.tint(Qt.black, 0.55)

    onVisibleChanged: {
        if (visible) {
            messageArea.text = ""
            Qt.callLater(function() { messageArea.forceActiveFocus() })
        }
    }

    function summaryText() {
        if (conflictedCount > 0)
            return translator.t("git.commit.conflict_summary")
        if (stagedCount > 0)
            return translator.t("git.commit.staged_summary").replace("%1", String(stagedCount))
        if (changeCount > 0)
            return translator.t("git.commit.all_summary").replace("%1", String(changeCount))
        return translator.t("git.commit.nothing")
    }

    function canCommit() {
        return !busy && conflictedCount === 0 && (stagedCount > 0 || changeCount > 0)
    }

    function accept() {
        if (!canCommit() || messageArea.text.trim().length === 0)
            return
        accepted(messageArea.text)
    }

    function cancel() {
        cancelled()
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
        width: Math.min(parent.width - 48, 480)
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
                Layout.fillWidth: true
                text: translator.t("git.commit.title")
                color: theme.brightForeground
                font.pixelSize: Math.round(theme.textSize * 1.333)
                font.weight: Font.Bold
                wrapMode: Text.WordWrap
            }

            Text {
                Layout.fillWidth: true
                text: root.summaryText()
                textFormat: Text.PlainText
                color: root.conflictedCount > 0 ? theme.red : theme.secondaryForeground
                font.pixelSize: theme.textSize
                wrapMode: Text.Wrap
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 112
                color: theme.background
                border.width: 1
                border.color: messageArea.activeFocus ? theme.accent : theme.tint(theme.foreground, 0.2)
                radius: theme.radius

                TextArea {
                    id: messageArea
                    anchors.fill: parent
                    anchors.margins: 2
                    background: null
                    color: theme.foreground
                    placeholderText: translator.t("git.commit.placeholder")
                    placeholderTextColor: theme.secondaryForeground
                    font.pixelSize: theme.textSize
                    selectionColor: theme.tint(theme.accent, 0.35)
                    selectedTextColor: theme.brightForeground
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    enabled: !root.busy
                    Keys.onPressed: function(event) {
                        if ((event.modifiers & Qt.ControlModifier)
                                && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) {
                            root.accept()
                            event.accepted = true
                        } else if (event.key === Qt.Key_Escape) {
                            root.cancel()
                            event.accepted = true
                        }
                    }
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
                    primary: true
                    text: translator.t("git.commit.confirm")
                    enabled: root.canCommit() && messageArea.text.trim().length > 0
                    onClicked: root.accept()
                }
            }
        }
    }
}
