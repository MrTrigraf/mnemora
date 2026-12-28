import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Every shortcut, one keypress away (F1).
Rectangle {
    id: overlay

    signal dismissed()

    color: theme.tint(Qt.black, 0.58)
    focus: visible

    onVisibleChanged: if (visible) forceActiveFocus()

    Keys.onPressed: function(event) {
        const step = Math.round(theme.textSize * 2)
        const page = Math.max(step, list.height - step)
        const by = event.key === Qt.Key_Down ? step : event.key === Qt.Key_Up ? -step
                 : event.key === Qt.Key_PageDown ? page : event.key === Qt.Key_PageUp ? -page
                 : event.key === Qt.Key_End ? list.contentHeight : event.key === Qt.Key_Home ? -list.contentHeight : 0
        list.contentY = Math.max(0, Math.min(list.contentHeight - list.height, list.contentY + by))
        event.accepted = true
    }

    property var shortcuts: [
        ["Ctrl + S", translator.t("help.save")],
        ["Ctrl + W", translator.t("help.close_file")],
        ["Ctrl + O", translator.t("help.open_or_quick")],
        ["Ctrl + F", translator.t("help.find")],
        ["Ctrl + H", translator.t("help.replace")],
        ["Ctrl + E", translator.t("help.live_preview")],
        ["Ctrl + + / Ctrl + −", translator.t("help.zoom")],
        ["Ctrl + 0", translator.t("help.zoom_reset")],
        ["Ctrl + ,", translator.t("help.settings")],
        ["Ctrl + Shift + H", translator.t("help.home")],
        ["Ctrl + Shift + F", translator.t("help.vault_search")],
        ["Ctrl + Shift + E", translator.t("help.files_mode")],
        ["Ctrl + Shift + B", translator.t("help.backlinks")],
        ["Ctrl + Shift + T", translator.t("help.tags")],
        ["Ctrl + B", translator.t("help.files")],
        ["Esc", translator.t("help.escape")],
        ["Ctrl + N", translator.t("help.new_file")],
        ["Ctrl + Shift + N", translator.t("help.new_folder")],
        ["Ctrl + Shift + M", translator.t("help.insert_template")],
        ["Ctrl + Alt + T", translator.t("help.insert_table")],
        ["Ctrl + Shift + I", translator.t("help.insert_image")],
        ["F2", translator.t("help.rename")],
        ["Delete", translator.t("help.delete")],
        ["Ctrl + C / Ctrl + X / Ctrl + V", translator.t("help.clipboard")],
        ["Ctrl + Z / Ctrl + Shift + Z", translator.t("help.undo")],
        ["Enter / Shift + Enter", translator.t("help.next_match")],
        ["Page Up / Page Down", translator.t("help.page")],
        ["F5", translator.t("help.refresh")],
        ["F1", translator.t("help.shortcuts")]
    ]

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) { wheel.accepted = true }
    }

    DialogBackground {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 620)
        height: Math.min(parent.height - 48, title.implicitHeight + content.spacing + grid.implicitHeight + 86)

        ColumnLayout {
            id: content
            anchors.fill: parent
            anchors.margins: 22
            spacing: 12

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Text {
                    textFormat: Text.PlainText
                    id: title
                    Layout.fillWidth: true
                    text: translator.t("help.title")
                    color: theme.brightForeground
                    font.pixelSize: Math.round(theme.textSize * 1.333)
                    font.weight: Font.DemiBold
                }

                BarButton {
                    text: "\u2715"
                    tooltip: translator.t("dialog.cancel")
                    onClicked: overlay.dismissed()
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: theme.tint(theme.foreground, 0.08)
            }

            Flickable {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentHeight: grid.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ThinScrollBar { ratio: list.visibleArea.heightRatio }

                GridLayout {
                    id: grid
                    width: list.width
                    columns: 2
                    rowSpacing: 9
                    columnSpacing: 24

                    Repeater {
                        model: overlay.shortcuts
                        delegate: Text {
                            required property var modelData
                            required property int index
                            Layout.row: index
                            Layout.column: 0
                            Layout.minimumWidth: 190
                            text: modelData[0]
                            color: theme.accent
                            font.pixelSize: theme.textSize
                        }
                    }

                    Repeater {
                        model: overlay.shortcuts
                        delegate: Text {
                            required property var modelData
                            required property int index
                            Layout.row: index
                            Layout.column: 1
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: modelData[1]
                            color: theme.foreground
                            font.pixelSize: theme.textSize
                        }
                    }
                }
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: translator.t("help.footer")
                color: theme.secondaryForeground
                opacity: 0.45
                font.pixelSize: Math.max(10, theme.textSize - 1)
            }
        }
    }
}
