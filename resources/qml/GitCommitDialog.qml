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

    readonly property real dialogMargin: height < 400 ? 12 : 24
    readonly property real dialogSpacing: height < 400 ? 6 : 12

    signal accepted(string message)
    signal cancelled()

    anchors.fill: parent
    z: 230
    color: theme.tint(Qt.black, 0.58)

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
        width: Math.min(parent.width - 48, 540)
        height: Math.min(parent.height - 48,
                         upperColumn.implicitHeight + buttonRow.implicitHeight
                         + root.dialogSpacing + root.dialogMargin * 2)
        anchors.centerIn: parent

        ColumnLayout {
            id: column
            anchors.fill: parent
            anchors.margins: root.dialogMargin
            spacing: root.dialogSpacing

            Flickable {
                id: scroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: width
                contentHeight: upperColumn.implicitHeight
                boundsBehavior: Flickable.StopAtBounds

                ScrollBar.vertical: ThinScrollBar {
                    ratio: scroll.visibleArea.heightRatio
                }

                ColumnLayout {
                    id: upperColumn
                    width: scroll.width
                    spacing: root.dialogSpacing

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: translator.t("git.commit.title")
                            color: theme.brightForeground
                            font.pixelSize: Math.round(theme.textSize * 1.4)
                            font.weight: Font.Bold
                            elide: Text.ElideRight
                        }

                        FooterIconButton {
                            iconName: "close"
                            iconColor: theme.secondaryForeground
                            opacity: 0.8
                            tooltip: translator.t("dialog.cancel")
                            onClicked: root.cancel()
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: summaryRow.implicitHeight + 16
                        color: theme.darkBackground
                        border.width: 1
                        border.color: theme.tint(theme.foreground, 0.1)
                        radius: Math.min(4, theme.radius)

                        RowLayout {
                            id: summaryRow
                            anchors.fill: parent
                            anchors.margins: 8
                            anchors.leftMargin: 10
                            spacing: 8

                            LineIcon {
                                Layout.preferredWidth: 15
                                Layout.preferredHeight: 15
                                name: root.conflictedCount > 0 ? "warning" : "git-commit"
                                color: root.conflictedCount > 0 ? theme.conflict : theme.secondaryForeground
                            }

                            Text {
                                Layout.fillWidth: true
                                text: root.summaryText()
                                textFormat: Text.PlainText
                                color: root.conflictedCount > 0 ? theme.red : theme.foreground
                                font.pixelSize: theme.textSize
                                wrapMode: Text.Wrap
                            }
                        }
                    }

                    Text {
                        textFormat: Text.PlainText
                        text: translator.t("git.commit.message_label")
                        color: theme.secondaryForeground
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(64, Math.min(132, Math.round(root.height * 0.26)))
                        color: theme.darkBackground
                        border.width: 1
                        border.color: messageArea.activeFocus ? theme.accent : theme.tint(theme.foreground, 0.16)
                        radius: Math.min(4, theme.radius)

                        Text {
                            visible: messageArea.text.length === 0
                            x: messageArea.leftPadding
                            y: messageArea.topPadding
                            width: parent.width - messageArea.leftPadding - messageArea.rightPadding
                            text: translator.t("git.commit.placeholder")
                            textFormat: Text.PlainText
                            color: theme.secondaryForeground
                            opacity: 0.65
                            font: messageArea.font
                            wrapMode: Text.Wrap
                        }

                        TextArea {
                            id: messageArea
                            anchors.fill: parent
                            padding: 0
                            leftPadding: 10
                            rightPadding: 10
                            topPadding: 8
                            bottomPadding: 8
                            background: null
                            color: theme.foreground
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
                }
            }

            RowLayout {
                id: buttonRow
                Layout.fillWidth: true
                spacing: 8

                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: translator.t("git.commit.hint")
                    color: theme.secondaryForeground
                    opacity: 0.45
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    elide: Text.ElideRight
                }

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
