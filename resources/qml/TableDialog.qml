import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Create-table prompt: columns and data rows only. The header is implicit.
Rectangle {
    id: root

    property string errorText: ""

    signal accepted(int columns, int rows)
    signal cancelled()

    anchors.fill: parent
    z: 220
    color: theme.tint(Qt.black, 0.55)

    function reset() {
        columnsField.text = "2"
        rowsField.text = "1"
        root.errorText = ""
    }

    function submit() {
        const columnsText = columnsField.text.trim()
        const rowsText = rowsField.text.trim()
        const columns = /^\d+$/.test(columnsText) ? parseInt(columnsText, 10) : -1
        const rows = /^\d+$/.test(rowsText) ? parseInt(rowsText, 10) : -1
        if (columns < 1 || columns > 10 || rows < 0 || rows > 20) {
            root.errorText = translator.t("table.dialog.invalid")
            return
        }
        root.errorText = ""
        root.accepted(columns, rows)
    }

    Keys.onEscapePressed: function(event) {
        root.cancelled()
        event.accepted = true
    }

    onVisibleChanged: {
        if (visible) {
            reset()
            Qt.callLater(function() {
                columnsField.forceActiveFocus()
                columnsField.selectAll()
            })
        }
    }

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
                text: translator.t("table.dialog.title")
                color: theme.brightForeground
                font.pixelSize: Math.round(theme.textSize * 1.333)
                font.weight: Font.Bold
                wrapMode: Text.WordWrap
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: translator.t("table.dialog.message")
                color: theme.secondaryForeground
                font.pixelSize: theme.textSize
                wrapMode: Text.Wrap
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 5

                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: translator.t("table.dialog.columns")
                        color: theme.foreground
                        font.pixelSize: theme.textSize
                    }

                    FindField {
                        id: columnsField
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.round(theme.textSize * 2.7)
                        Keys.onTabPressed: function(event) {
                            rowsField.forceActiveFocus()
                            rowsField.selectAll()
                            event.accepted = true
                        }
                        Keys.onBacktabPressed: function(event) {
                            rowsField.forceActiveFocus()
                            rowsField.selectAll()
                            event.accepted = true
                        }
                        onAccepted: root.submit()
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 5

                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: translator.t("table.dialog.rows")
                        color: theme.foreground
                        font.pixelSize: theme.textSize
                    }

                    FindField {
                        id: rowsField
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.round(theme.textSize * 2.7)
                        Keys.onTabPressed: function(event) {
                            columnsField.forceActiveFocus()
                            columnsField.selectAll()
                            event.accepted = true
                        }
                        Keys.onBacktabPressed: function(event) {
                            columnsField.forceActiveFocus()
                            columnsField.selectAll()
                            event.accepted = true
                        }
                        onAccepted: root.submit()
                    }
                }
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                visible: root.errorText.length > 0
                text: root.errorText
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
                    text: translator.t("table.dialog.create")
                    onClicked: root.submit()
                }
            }
        }
    }
}
