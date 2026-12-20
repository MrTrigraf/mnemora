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
    property var completionEntries: []
    property int completionIndex: 0
    property bool completionVisible: false
    property string completionHeadingPart: ""
    property bool completionHeadingMode: false
    property string completionNotePart: ""
    property real completionX: 4
    property real completionY: 4

    signal saveRequested(int flags)
    signal gitDiffRequested()
    signal brokenImageFindRequested()
    signal brokenImageFixRequested()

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

    function insertTextAtCursor(text) {
        editor.insertTextAtCursor(text)
        root.focusEditor()
    }

    function handleCompletion(notePart, headingPart, headingMode, cursorRect) {
        const entries = controller.notes.wikiSuggestions(
            notePart, headingPart, headingMode,
            controller.document ? controller.document.filePath : "")
        if (entries.length === 0) {
            root.completionVisible = false
            editor.cancelCompletion()
            return
        }
        root.completionEntries = entries
        root.completionIndex = 0
        root.completionNotePart = notePart
        root.completionHeadingPart = headingPart
        root.completionHeadingMode = headingMode
        const popupWidth = Math.min(380, Math.max(220, editorArea.width - 24))
        const rowHeight = Math.round(theme.textSize * 2)
        const popupHeight = Math.min(entries.length * rowHeight + 8, Math.round(theme.textSize * 14))
        root.completionX = Math.max(4, Math.min(cursorRect.x, editorArea.width - popupWidth - 4))
        let y = cursorRect.y + cursorRect.height + 2
        if (y + popupHeight > editorArea.height - 4)
            y = Math.max(4, cursorRect.y - popupHeight - 2)
        root.completionY = y
        root.completionVisible = true
    }

    function moveCompletion(delta) {
        if (completionEntries.length === 0)
            return
        root.completionIndex = (root.completionIndex + delta + completionEntries.length) % completionEntries.length
        completionList.positionViewAtIndex(root.completionIndex, ListView.Contain)
    }

    function applyCompletionIndex(index) {
        if (index < 0 || index >= completionEntries.length)
            return
        const text = completionEntries[index].insertText
        root.completionVisible = false
        editor.applyWikiCompletion(text)
        root.focusEditor()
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
        function onRevealLineRequested(line) {
            editor.goToLine(line)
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
                    text: controller.largeFileHighlighting
                          ? translator.t("editor.big_file_banner_highlight")
                          : controller.markdownPreviewAvailable
                            ? translator.t("editor.big_file_banner_preview")
                            : translator.t("editor.big_file_banner")
                    textFormat: Text.PlainText
                    color: theme.foreground
                    font.pixelSize: theme.textSize
                    wrapMode: Text.Wrap
                }

                DialogButton {
                    visible: controller.languageId !== "plain"
                    text: controller.largeFileHighlighting
                          ? translator.t("editor.disable_highlighting")
                          : translator.t("editor.enable_highlighting")
                    enabled: !root.blocked
                    onClicked: {
                        controller.toggleLargeFileHighlighting()
                        root.focusEditor()
                    }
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
                    textFormat: Text.PlainText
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
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: translator.t("editor.mixed_eol").replace("%1", controller.lineEndingLabel)
                    color: theme.foreground
                    font.pixelSize: theme.textSize
                    wrapMode: Text.Wrap
                }
            }
        }

        Rectangle {
            visible: controller.vaultOpen && controller.git.repository
                     && (controller.git.mergeInProgress || controller.git.conflictedCount > 0)
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? gitConflictRow.implicitHeight + 16 : 0
            color: theme.tint(theme.conflict, 0.16)

            RowLayout {
                id: gitConflictRow
                anchors.fill: parent
                anchors.margins: 8
                anchors.leftMargin: 14
                spacing: 8

                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: controller.git.mergeInProgress
                          ? translator.t("git.merge_banner")
                          : translator.t("git.conflict_banner")
                    color: theme.foreground
                    font.pixelSize: theme.textSize
                    wrapMode: Text.Wrap
                }

                DialogButton {
                    text: translator.t("git.open_changes")
                    enabled: !root.blocked
                    onClicked: root.gitDiffRequested()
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

        Item {
            id: editorArea
            Layout.fillWidth: true
            Layout.fillHeight: true

            SearchBar {
                id: searchBar
                visible: controller.search.active
                enabled: !controller.search.replaceAllConfirmVisible && !root.blocked
                anchors.top: parent.top
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.topMargin: 10
                width: Math.min(parent.width - 24, Math.round(560 * theme.textScale))
                z: 110
                onCloseRequested: {
                    controller.search.close()
                    root.focusEditor()
                }
            }

            Editor {
                id: editor
                anchors.fill: parent
                visible: controller.editorOpen
                enabled: !root.blocked
                focus: enabled && visible
                document: controller.document
                imageCacheObject: controller.images
                imageLabels: ({
                    "image.error.not_found": translator.t("image.error.not_found"),
                    "image.error.ambiguous": translator.t("image.error.ambiguous"),
                    "image.error.invalid": translator.t("image.error.invalid"),
                    "image.error.unsupported": translator.t("image.error.unsupported"),
                    "image.error.security": translator.t("image.error.security"),
                    "image.error.too_large_file": translator.t("image.error.too_large_file"),
                    "image.error.too_large_pixels": translator.t("image.error.too_large_pixels"),
                    "image.error.invalid_size": translator.t("image.error.invalid_size"),
                    "image.error.memory": translator.t("image.error.memory"),
                    "image.error.unsafe_svg": translator.t("image.error.unsafe_svg"),
                    "image.error.cancelled": translator.t("image.error.cancelled"),
                    "image.action.find": translator.t("image.action.find"),
                    "image.action.fix": translator.t("image.action.fix")
                })
                languageId: controller.languageId
                lineNumbersVisible: controller.languageId === "markdown"
                                    ? settings.showLineNumbersMarkdown
                                    : settings.showLineNumbersCode
                largeFileHighlightingEnabled: controller.largeFileHighlighting
                frontmatterLabel: translator.t("markdown.properties")
                syntaxColors: theme.syntaxColors
                paletteColors: theme.paletteColors
                notes: controller.notes
                search: controller.search
                backgroundColor: theme.background
                foregroundColor: theme.foreground
                selectionColor: theme.tint(theme.accent, 0.35)
                caretColor: theme.accent
                currentLineColor: theme.tint(theme.foreground, 0.07)
                matchColor: theme.tint(theme.accent, 0.18)
                currentMatchColor: theme.tint(theme.accent, 0.45)
                fontPixelSize: theme.textSize
                lineNumberColor: theme.secondaryForeground
                previewEnabled: controller.markdownPreview
                onSaveRequested: root.saveRequested(0)
                onNoteLinkActivated: function(target) { controller.openNoteLink(target) }
                onCompletionRequested: function(notePart, headingPart, headingMode, cursorRect) {
                    root.handleCompletion(notePart, headingPart, headingMode, cursorRect)
                }
                onCompletionDismissed: root.completionVisible = false
                onCompletionNavigate: function(delta) { root.moveCompletion(delta) }
                onCompletionAccept: function() { root.applyCompletionIndex(root.completionIndex) }
                onClipboardImagePasteRequested: controller.handleClipboardImage()
                onImageFilesPasted: function(paths) { controller.handleImageFilePaths(paths) }
                onImageFilesDropped: function(paths) { controller.handleImageFilePaths(paths) }
                onImageBytesDropped: function(base64, fileName, extension) {
                    controller.handleImageBase64(base64, fileName, extension)
                }
                onBrokenImageFindRequested: root.brokenImageFindRequested()
                onBrokenImageFixRequested: root.brokenImageFixRequested()
            }

            Rectangle {
                id: editorCaret
                visible: controller.editorOpen && editor.visible && editor.caretVisible
                x: editor.caretRect.x
                y: editor.caretRect.y
                width: Math.max(1, editor.caretRect.width)
                height: editor.caretRect.height
                color: theme.accent
                radius: 1
                antialiasing: true
                z: 20
            }

            Text {
                textFormat: Text.PlainText
                visible: controller.vaultOpen && !controller.editorOpen
                anchors.centerIn: parent
                text: translator.t("vault.no_file")
                color: theme.secondaryForeground
                opacity: 0.7
                font.pixelSize: theme.textSize
            }

            Rectangle {
                id: completionPopup
                visible: root.completionVisible
                x: root.completionX
                y: root.completionY
                z: 120
                width: Math.min(380, Math.max(220, editorArea.width - 24))
                height: Math.min(root.completionEntries.length * Math.round(theme.textSize * 2) + 8,
                                 Math.round(theme.textSize * 14))
                color: theme.background
                border.width: 1
                border.color: theme.tint(theme.foreground, 0.16)
                radius: theme.radius

                ListView {
                    id: completionList
                    anchors.fill: parent
                    anchors.margins: 4
                    clip: true
                    model: root.completionEntries
                    currentIndex: root.completionIndex
                    highlightFollowsCurrentItem: false
                    boundsBehavior: Flickable.StopAtBounds

                    ScrollBar.vertical: ThinScrollBar {
                        ratio: completionList.visibleArea.heightRatio
                    }

                    delegate: Rectangle {
                        width: completionList.width
                        height: Math.round(theme.textSize * 2)
                        radius: Math.min(3, theme.radius)
                        color: index === root.completionIndex ? theme.tint(theme.accent, 0.22)
                              : completionMouse.containsMouse ? theme.tint(theme.foreground, 0.04) : "transparent"

                        Row {
                            anchors.fill: parent
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6
                            spacing: 7

                            LineIcon {
                                width: 15
                                height: 15
                                anchors.verticalCenter: parent.verticalCenter
                                name: modelData.iconName ? modelData.iconName : "file"
                                color: theme.secondaryForeground
                                opacity: 0.8
                            }

                            Text {
                                textFormat: Text.PlainText
                                width: parent.width - 22
                                anchors.verticalCenter: parent.verticalCenter
                                text: modelData.label
                                color: theme.foreground
                                font.pixelSize: theme.textSize
                                elide: Text.ElideMiddle
                            }
                        }

                        MouseArea {
                            id: completionMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: root.applyCompletionIndex(index)
                        }
                    }
                }
            }
        }
    }
}
