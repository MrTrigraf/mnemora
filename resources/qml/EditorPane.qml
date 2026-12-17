import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Mnemora 1.0

Item {
    id: root

    property bool showBack: false
    property bool showCloseFile: false
    property bool blocked: false
    property alias editor: editor
    property alias searchBar: searchBar

    signal backRequested()
    signal closeFileRequested()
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

    function formatFileSize(bytes) {
        var value = Number(bytes)
        if (!isFinite(value) || value < 0)
            value = 0
        if (value < 1024)
            return String(value) + " B"
        if (value < 1024 * 1024)
            return (value / 1024).toFixed(1) + " KiB"
        return (value / (1024 * 1024)).toFixed(1) + " MiB"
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
            Layout.fillWidth: true
            Layout.preferredHeight: 48
            color: theme.surface

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 8

                ActionButton {
                    visible: root.showBack
                    compact: true
                    quiet: true
                    text: "\u2190"
                    Accessible.name: translator.t("editor.back")
                    Layout.preferredWidth: 32
                    Layout.preferredHeight: 32
                    onClicked: root.backRequested()
                }

                Text {
                    Layout.fillWidth: true
                    text: controller.document ? controller.document.fileName : ""
                    color: theme.brightForeground
                    font.pixelSize: 14
                    font.weight: Font.Medium
                    elide: Text.ElideMiddle
                }

                Text {
                    visible: controller.editorModified
                    text: "*"
                    color: theme.accent
                    font.pixelSize: 16
                    font.weight: Font.Bold
                }

                ActionButton {
                    compact: true
                    quiet: true
                    text: translator.t("editor.undo")
                    enabled: controller.canUndo && !root.blocked
                    Layout.preferredWidth: 92
                    Layout.preferredHeight: 32
                    onClicked: controller.undoDocument()
                }

                ActionButton {
                    compact: true
                    quiet: true
                    text: translator.t("editor.redo")
                    enabled: controller.canRedo && !root.blocked
                    Layout.preferredWidth: 92
                    Layout.preferredHeight: 32
                    onClicked: controller.redoDocument()
                }

                ActionButton {
                    compact: true
                    primary: controller.editorModified
                    text: translator.t("editor.save")
                    enabled: !root.blocked
                    Layout.preferredWidth: 104
                    Layout.preferredHeight: 32
                    onClicked: root.saveRequested(0)
                }

                ActionButton {
                    visible: root.showCloseFile
                    compact: true
                    quiet: true
                    text: "\u00d7"
                    Accessible.name: translator.t("vault.close_file")
                    Layout.preferredWidth: 32
                    Layout.preferredHeight: 32
                    onClicked: root.closeFileRequested()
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

        Rectangle {
            visible: controller.document ? controller.document.largeFileMode : false
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? 36 : 0
            color: theme.surfaceAlt

            Text {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                verticalAlignment: Text.AlignVCenter
                text: translator.t("editor.big_file_banner")
                color: theme.yellow
                font.pixelSize: 12
                elide: Text.ElideRight
            }
        }

        Rectangle {
            visible: controller.externalState > 0
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? 42 : 0
            color: theme.surfaceAlt

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 12
                spacing: 8

                Text {
                    Layout.fillWidth: true
                    text: controller.externalState === 2
                          ? translator.t("editor.external_deleted")
                          : translator.t("editor.external_changed")
                    color: theme.yellow
                    font.pixelSize: 13
                    elide: Text.ElideRight
                }

                ActionButton {
                    compact: true
                    text: translator.t("editor.reload")
                    enabled: !root.blocked
                    Layout.preferredWidth: 116
                    Layout.preferredHeight: 30
                    onClicked: {
                        if (controller.reloadDocument())
                            root.focusEditor()
                    }
                }

                ActionButton {
                    compact: true
                    text: translator.t("editor.overwrite")
                    enabled: !root.blocked
                    Layout.preferredWidth: 116
                    Layout.preferredHeight: 30
                    onClicked: root.saveRequested(2)
                }
            }
        }

        Rectangle {
            visible: controller.mixedLineEndings
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? 34 : 0
            color: theme.surfaceAlt

            Text {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                verticalAlignment: Text.AlignVCenter
                text: translator.t("editor.mixed_eol").replace("%1", controller.lineEndingLabel)
                color: theme.yellow
                font.pixelSize: 12
                elide: Text.ElideRight
            }
        }

        Rectangle {
            visible: controller.errorKey.length > 0
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? 38 : 0
            color: theme.surfaceAlt

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 8
                spacing: 8

                Text {
                    Layout.fillWidth: true
                    text: controller.errorKey.length > 0
                          ? translator.t(controller.errorKey) + (controller.errorDetail.length > 0 ? " " + controller.errorDetail : "")
                          : ""
                    color: theme.red
                    font.pixelSize: 12
                    elide: Text.ElideRight
                }

                ActionButton {
                    compact: true
                    quiet: true
                    text: "\u00d7"
                    Layout.preferredWidth: 30
                    Layout.preferredHeight: 28
                    onClicked: controller.clearError()
                }
            }
        }

        Editor {
            id: editor
            Layout.fillWidth: true
            Layout.fillHeight: true
            enabled: !root.blocked
            focus: enabled && root.visible
            document: controller.document
            languageId: controller.languageId
            syntaxColors: theme.syntaxColors
            search: controller.search
            backgroundColor: theme.background
            foregroundColor: theme.foreground
            selectionColor: theme.selection
            caretColor: theme.accent
            currentLineColor: theme.surface
            matchColor: Qt.rgba(theme.yellow.r, theme.yellow.g, theme.yellow.b, 0.30)
            currentMatchColor: Qt.rgba(theme.yellow.r, theme.yellow.g, theme.yellow.b, 0.75)
            onSaveRequested: root.saveRequested(0)
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 28
            color: theme.surface

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                spacing: 10

                Text {
                    text: translator.t("editor.cursor")
                          .replace("%1", String(editor.cursorLine))
                          .replace("%2", String(editor.cursorColumn))
                    color: theme.muted
                    font.pixelSize: 11
                }

                Text {
                    visible: editor.selectionCharacters > 0
                    text: translator.t("editor.selected").replace("%1", String(editor.selectionCharacters))
                    color: theme.muted
                    font.pixelSize: 11
                }

                Text {
                    text: translator.t("editor.lines")
                          .replace("%1", String(controller.document ? controller.document.lineCount : 0))
                    color: theme.muted
                    font.pixelSize: 11
                }

                Text {
                    text: translator.t("editor.size")
                          .replace("%1", root.formatFileSize(controller.fileSizeBytes))
                    color: theme.muted
                    font.pixelSize: 11
                }

                Item {
                    Layout.fillWidth: true
                }

                Text {
                    text: controller.languageId
                    color: theme.foreground
                    font.pixelSize: 11
                }

                Text {
                    text: controller.highlightingEnabled
                          ? translator.t("editor.highlighting_on")
                          : (controller.document && controller.document.largeFileMode
                             ? translator.t("editor.highlighting_disabled")
                             : translator.t("editor.highlighting_off"))
                    color: controller.highlightingEnabled ? theme.muted
                                                          : (controller.document && controller.document.largeFileMode
                                                             ? theme.yellow : theme.muted)
                    font.pixelSize: 11
                }

                Text {
                    visible: controller.document ? controller.document.largeFileMode : false
                    text: translator.t("editor.large_mode")
                    color: theme.yellow
                    font.pixelSize: 11
                }

                Text {
                    text: controller.mixedLineEndings
                          ? controller.lineEndingLabel + " / mixed"
                          : controller.lineEndingLabel
                    color: controller.mixedLineEndings ? theme.yellow : theme.muted
                    font.pixelSize: 11
                }

                Text {
                    text: controller.encodingLabel + (controller.document && controller.document.hasBom ? " BOM" : "")
                    color: theme.muted
                    font.pixelSize: 11
                }
            }
        }
    }
}
