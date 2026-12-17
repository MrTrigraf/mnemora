import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Every shortcut, one keypress away (F1).
// From Plain (MIT, David Heinemeier Hansson), with Mnemora's keys.
Rectangle {
    id: overlay

    signal dismissed()

    color: theme.tint(Qt.black, 0.55)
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
        ["Ctrl + O", translator.t("help.open_file")],
        ["Ctrl + F", translator.t("help.find")],
        ["Ctrl + H", translator.t("help.replace")],
        ["Ctrl + E", translator.t("help.live_preview")],
        ["Ctrl + O", translator.t("help.quick_open")],
        ["Ctrl + Shift + F", translator.t("help.vault_search")],
        ["Ctrl + Shift + B", translator.t("help.backlinks")],
        ["Ctrl + Shift + T", translator.t("help.tags")],
        ["Ctrl + B", translator.t("help.files")],
        ["Ctrl + N", translator.t("help.new_file")],
        ["Ctrl + Shift + N", translator.t("help.new_folder")],
        ["Ctrl + Shift + M", translator.t("help.insert_template")],
        ["F2", translator.t("help.rename")],
        ["Delete", translator.t("help.delete")],
        ["Ctrl + C / Ctrl + X / Ctrl + V", translator.t("help.clipboard")],
        ["Ctrl + Shift + .", translator.t("help.hidden")],
        ["Ctrl + Z / Ctrl + Shift + Z", translator.t("help.undo")],
        ["Enter / Shift + Enter", translator.t("help.next_match")],
        ["Page Up / Page Down", translator.t("help.page")],
        ["F5", translator.t("help.refresh")],
        ["F1", translator.t("help.shortcuts")]
    ]

    MouseArea { anchors.fill: parent; onClicked: overlay.dismissed() }

    DialogBackground {
        anchors.centerIn: parent
        width: Math.min(parent.width - 64, 560)
        height: Math.min(parent.height - 48, title.implicitHeight + content.spacing + grid.implicitHeight + 56)

        ColumnLayout {
            id: content
            anchors.fill: parent
            anchors.margins: 28
            spacing: 14

            Text {
                id: title
                text: translator.t("help.title")
                color: theme.brightForeground
                font.pixelSize: Math.round(theme.textSize * 1.333)
                font.weight: Font.DemiBold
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
                    rowSpacing: 10
                    columnSpacing: 28

                    Repeater {
                        model: overlay.shortcuts
                        delegate: Text {
                            required property var modelData
                            required property int index
                            Layout.row: index
                            Layout.column: 0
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
        }
    }
}
