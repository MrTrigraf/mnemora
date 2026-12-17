import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root

    signal closeRequested()

    implicitHeight: column.implicitHeight + 16
    color: theme.surfaceAlt

    function focusSearchField() {
        searchField.forceActiveFocus()
        searchField.selectAll()
    }

    ColumnLayout {
        id: column
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.margins: 8
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            TextField {
                id: searchField
                Layout.fillWidth: true
                Layout.preferredHeight: 30
                enabled: !controller.search.replaceAllRunning
                text: controller.search.query
                placeholderText: translator.t("search.placeholder")
                color: theme.foreground
                placeholderTextColor: theme.muted
                selectionColor: theme.selection
                selectedTextColor: theme.selectionForeground
                font.pixelSize: 13
                selectByMouse: true
                leftPadding: 10
                rightPadding: 10
                verticalAlignment: TextInput.AlignVCenter
                onTextEdited: controller.search.setQuery(text)
                background: Rectangle {
                    radius: 6
                    color: theme.surface
                    border.width: 1
                    border.color: searchField.activeFocus ? theme.accent : theme.border
                }
                Keys.onPressed: function(event) {
                    if (event.key === Qt.Key_Escape) {
                        root.closeRequested()
                        event.accepted = true
                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        if (event.modifiers & Qt.ShiftModifier)
                            controller.search.findPrevious()
                        else
                            controller.search.findNext()
                        event.accepted = true
                    }
                }
            }

            ActionButton {
                compact: true
                quiet: true
                checkable: true
                text: "Aa"
                Accessible.name: translator.t("search.case_sensitive")
                checked: controller.search.caseSensitive
                enabled: !controller.search.replaceAllRunning
                Layout.preferredWidth: 38
                Layout.preferredHeight: 30
                onClicked: controller.search.setCaseSensitive(!controller.search.caseSensitive)
            }

            ActionButton {
                compact: true
                quiet: true
                checkable: true
                text: translator.t("search.whole_word")
                checked: controller.search.wholeWord
                enabled: !controller.search.replaceAllRunning
                Layout.preferredWidth: 70
                Layout.preferredHeight: 30
                onClicked: controller.search.setWholeWord(!controller.search.wholeWord)
            }

            Text {
                Layout.preferredWidth: 64
                horizontalAlignment: Text.AlignRight
                text: controller.search.scanning
                      ? translator.t("search.scanning")
                      : String(controller.search.matchCount)
                color: controller.search.scanning ? theme.muted : theme.foreground
                font.pixelSize: 12
                elide: Text.ElideRight
            }

            ActionButton {
                compact: true
                quiet: true
                text: "\u2191"
                Accessible.name: translator.t("search.previous")
                enabled: !controller.search.replaceAllRunning
                Layout.preferredWidth: 30
                Layout.preferredHeight: 30
                onClicked: controller.search.findPrevious()
            }

            ActionButton {
                compact: true
                quiet: true
                text: "\u2193"
                Accessible.name: translator.t("search.next")
                enabled: !controller.search.replaceAllRunning
                Layout.preferredWidth: 30
                Layout.preferredHeight: 30
                onClicked: controller.search.findNext()
            }

            ActionButton {
                compact: true
                quiet: true
                text: "\u00d7"
                Accessible.name: translator.t("search.close")
                enabled: !controller.search.replaceAllRunning
                Layout.preferredWidth: 30
                Layout.preferredHeight: 30
                onClicked: root.closeRequested()
            }
        }

        RowLayout {
            visible: controller.search.replaceMode
            Layout.fillWidth: true
            spacing: 6

            TextField {
                id: replaceField
                Layout.fillWidth: true
                Layout.preferredHeight: 30
                enabled: !controller.search.replaceAllRunning
                text: controller.search.replacement
                placeholderText: translator.t("search.replace_placeholder")
                color: theme.foreground
                placeholderTextColor: theme.muted
                selectionColor: theme.selection
                selectedTextColor: theme.selectionForeground
                font.pixelSize: 13
                selectByMouse: true
                leftPadding: 10
                rightPadding: 10
                verticalAlignment: TextInput.AlignVCenter
                onTextEdited: controller.search.setReplacement(text)
                background: Rectangle {
                    radius: 6
                    color: theme.surface
                    border.width: 1
                    border.color: replaceField.activeFocus ? theme.accent : theme.border
                }
                Keys.onPressed: function(event) {
                    if (event.key === Qt.Key_Escape) {
                        root.closeRequested()
                        event.accepted = true
                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        controller.search.replaceCurrent()
                        event.accepted = true
                    }
                }
            }

            ActionButton {
                compact: true
                text: translator.t("search.replace")
                enabled: !controller.search.replaceAllRunning
                         && controller.search.query.length > 0
                Layout.preferredWidth: 92
                Layout.preferredHeight: 30
                onClicked: controller.search.replaceCurrent()
            }

            ActionButton {
                compact: true
                text: translator.t("search.replace_all")
                enabled: !controller.search.replaceAllRunning
                         && controller.search.query.length > 0
                Layout.preferredWidth: 112
                Layout.preferredHeight: 30
                onClicked: controller.search.requestReplaceAll()
            }
        }

        RowLayout {
            visible: controller.search.replaceAllRunning
            Layout.fillWidth: true
            spacing: 8

            Text {
                text: translator.t("search.replacing")
                color: theme.foreground
                font.pixelSize: 12
            }

            ProgressBar {
                indeterminate: true
                Layout.fillWidth: true
                Layout.preferredHeight: 4
                Layout.alignment: Qt.AlignVCenter
            }

            ActionButton {
                compact: true
                text: translator.t("search.cancel")
                Layout.preferredWidth: 84
                Layout.preferredHeight: 28
                onClicked: controller.search.cancelReplaceAllRun()
            }
        }
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 1
        color: theme.border
    }
}
