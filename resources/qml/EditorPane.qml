import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Mnemora 1.0

// The editor column: banners, find bar and the text itself. No extra chrome:
// the path, mode and actions live in the footer, as in Plain.
Item {
    id: root

    property bool blocked: false
    property alias editor: editor
    property alias searchBar: searchBar

    signal saveRequested(int flags)

    function focusEditor() {
        if (visible && controller.editorOpen && !root.blocked)
            Qt.callLater(function() { editor.forceActiveFocus() })
    }

    function focusSearchField() {
        searchBar.focusSearchField()
    }

    function selectedText() {
        return editor.selectedText()
    }

    Layout.fillWidth: true
    Layout.fillHeight: true

    onVisibleChanged: {
        if (visible)
            focusEditor()
    }

    Connections {
        target: controller
        function onDocumentChanged() {
            if (root.visible && controller.editorOpen && !root.blocked)
                root.focusEditor()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            visible: controller.document ? controller.document.largeFileMode : false
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? largeRow.implicitHeight + 16 : 0
            color: theme.tint(theme.red, 0.14)

            RowLayout {
                id: largeRow
                anchors.fill: parent
                anchors.margins: 8
                anchors.leftMargin: 14
                spacing: 8

                Text {
                    Layout.fillWidth: true
                    text: translator.t("editor.big_file_banner")
                    textFormat: Text.PlainText
                    color: theme.foreground
                    font.pixelSize: theme.textSize
                    wrapMode: Text.Wrap
                }
            }
        }

        Rectangle {
            visible: controller.externalState > 0
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? externalRow.implicitHeight + 16 : 0
            color: theme.tint(theme.accent, 0.14)

            RowLayout {
                id: externalRow
                anchors.fill: parent
                anchors.margins: 8
                anchors.leftMargin: 14
                spacing: 8

                Text {
                    Layout.fillWidth: true
                    text: controller.externalState === 2
                          ? translator.t("editor.external_deleted")
                          : translator.t("editor.external_changed")
                    color: theme.foreground
                    font.pixelSize: theme.textSize
                    wrapMode: Text.Wrap
                }

                DialogButton {
                    text: translator.t("editor.reload")
                    enabled: !root.blocked
                    onClicked: {
                        if (controller.reloadDocument())
                            root.focusEditor()
                    }
                }

                DialogButton {
                    text: translator.t("editor.overwrite")
                    enabled: !root.blocked
                    onClicked: root.saveRequested(2)
                }
            }
        }

        Rectangle {
            visible: controller.mixedLineEndings
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? mixedRow.implicitHeight + 16 : 0
            color: theme.tint(theme.accent, 0.14)

            RowLayout {
                id: mixedRow
                anchors.fill: parent
                anchors.margins: 8
                anchors.leftMargin: 14
                spacing: 8

                Text {
                    Layout.fillWidth: true
                    text: translator.t("editor.mixed_eol").replace("%1", controller.lineEndingLabel)
                    color: theme.foreground
                    font.pixelSize: theme.textSize
                    wrapMode: Text.Wrap
                }
            }
        }

        Rectangle {
            visible: controller.errorKey.length > 0
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? errorRow.implicitHeight + 16 : 0
            color: theme.tint(theme.red, 0.14)

            RowLayout {
                id: errorRow
                anchors.fill: parent
                anchors.margins: 8
                anchors.leftMargin: 14
                spacing: 8

                Text {
                    Layout.fillWidth: true
                    text: controller.errorKey.length > 0
                          ? translator.t(controller.errorKey) + (controller.errorDetail.length > 0 ? " " + controller.errorDetail : "")
                          : ""
                    textFormat: Text.PlainText
                    color: theme.foreground
                    font.pixelSize: theme.textSize
                    wrapMode: Text.Wrap
                }

                BarButton {
                    text: "\u2715"
                    tooltip: translator.t("editor.dismiss")
                    onClicked: controller.clearError()
                }
            }
        }

        SearchBar {
            id: searchBar
            visible: controller.search.active
            enabled: !controller.search.replaceAllConfirmVisible && !root.blocked
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? implicitHeight : 0
            onCloseRequested: {
                controller.search.close()
                root.focusEditor()
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            Editor {
                id: editor
                anchors.fill: parent
                visible: controller.editorOpen
                enabled: !root.blocked
                focus: enabled && visible
                document: controller.document
                languageId: controller.languageId
                syntaxColors: theme.syntaxColors
                paletteColors: theme.paletteColors
                search: controller.search
                backgroundColor: theme.background
                foregroundColor: theme.foreground
                selectionColor: theme.tint(theme.accent, 0.35)
                caretColor: theme.accent
                currentLineColor: theme.tint(theme.foreground, 0.05)
                matchColor: theme.tint(theme.accent, 0.18)
                currentMatchColor: theme.tint(theme.accent, 0.45)
                fontPixelSize: theme.textSize
                lineNumberColor: theme.secondaryForeground
                previewEnabled: controller.markdownPreview
                onSaveRequested: root.saveRequested(0)
            }

            Text {
                visible: controller.vaultOpen && !controller.editorOpen
                anchors.centerIn: parent
                text: translator.t("vault.no_file")
                color: theme.secondaryForeground
                opacity: 0.7
                font.pixelSize: theme.textSize
            }
        }
    }
}
