import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Window
import Mnemora 1.0

ApplicationWindow {
    id: window

    visible: true
    width: 1120
    height: 720
    minimumWidth: 760
    minimumHeight: 520
    color: theme.background
    title: translator.t("app.title")

    property string activeDialog: ""
    property int pendingSaveFlags: 0
    property bool pendingBack: false
    property bool pendingClose: false
    property bool forceClose: false

    function folderName(path) {
        var trimmed = String(path).replace(/\/+$/, "")
        if (trimmed.length === 0)
            return "/"
        var parts = trimmed.split("/")
        return parts[parts.length - 1]
    }

    function placeholderTitle() {
        if (controller.selectedKind === "file")
            return translator.t("placeholder.file_title")
        if (controller.selectedKind === "folder")
            return translator.t("placeholder.folder_title")
        return translator.t("placeholder.clone_title")
    }

    function placeholderStage() {
        if (controller.selectedKind === "file")
            return translator.t("placeholder.stage_editor")
        if (controller.selectedKind === "folder")
            return translator.t("placeholder.stage_vault")
        return translator.t("placeholder.stage_clone")
    }

    function refocusEditor() {
        if (controller.editorOpen && activeDialog.length === 0 && !controller.encodingChoiceVisible
                && !controller.search.active && !controller.search.replaceAllRunning
                && !controller.search.replaceAllConfirmVisible)
            editor.forceActiveFocus()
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

    function openSearch(replaceMode) {
        if (!controller.editorOpen || controller.search.replaceAllRunning
                || controller.search.replaceAllConfirmVisible)
            return
        if (window.activeDialog.length > 0 || controller.encodingChoiceVisible)
            return
        var selected = editor.selectedText()
        if (selected.length > 0 && selected.indexOf("\n") < 0 && selected.indexOf("\r") < 0)
            controller.search.setQuery(selected)
        if (replaceMode)
            controller.search.openReplace()
        else
            controller.search.openFind()
        Qt.callLater(function() { searchBar.focusSearchField() })
    }

    function closeSearch() {
        controller.search.close()
        window.refocusEditor()
    }

    function cancelDialog() {
        activeDialog = ""
        pendingBack = false
        pendingClose = false
        controller.clearError()
        refocusEditor()
    }

    function afterLeavingEditor() {
        if (pendingClose) {
            pendingClose = false
            pendingBack = false
            forceClose = true
            Qt.quit()
            return true
        }
        if (pendingBack) {
            pendingBack = false
            controller.goHome()
            return true
        }
        return false
    }

    function trySave(flags) {
        if (controller.search.replaceAllRunning || controller.search.replaceAllConfirmVisible)
            return
        var result = controller.saveDocument(flags)
        if (result === 0) {
            if (!afterLeavingEditor())
                refocusEditor()
        } else if (result === 1) {
            pendingSaveFlags = flags
            activeDialog = "conflict"
        } else if (result === 2) {
            pendingSaveFlags = flags
            activeDialog = "inplace"
        } else if (result === 3) {
            pendingSaveFlags = flags
            activeDialog = "mixed"
        } else {
            pendingBack = false
            pendingClose = false
        }
    }

    function requestBack() {
        if (controller.search.replaceAllRunning || controller.search.replaceAllConfirmVisible)
            return
        if (controller.editorModified) {
            pendingBack = true
            pendingClose = false
            activeDialog = "discard"
        } else {
            controller.goHome()
        }
    }

    onClosing: function(close) {
        if (forceClose || !controller.editorOpen || !controller.editorModified) {
            close.accepted = true
            return
        }
        close.accepted = false
        pendingClose = true
        pendingBack = false
        activeDialog = "discard"
    }

    Shortcut {
        sequence: "Ctrl+S"
        onActivated: {
            if (controller.editorOpen && window.activeDialog.length === 0 && !controller.encodingChoiceVisible
                    && !controller.search.replaceAllRunning
                    && !controller.search.replaceAllConfirmVisible)
                window.trySave(0)
        }
    }

    Shortcut {
        sequence: "Ctrl+F"
        enabled: controller.editorOpen && window.activeDialog.length === 0
                 && !controller.encodingChoiceVisible
                 && !controller.search.replaceAllRunning
                 && !controller.search.replaceAllConfirmVisible
        onActivated: window.openSearch(false)
    }

    Shortcut {
        sequence: "Ctrl+H"
        enabled: controller.editorOpen && window.activeDialog.length === 0
                 && !controller.encodingChoiceVisible
                 && !controller.search.replaceAllRunning
                 && !controller.search.replaceAllConfirmVisible
        onActivated: window.openSearch(true)
    }

    Shortcut {
        sequence: "Escape"
        enabled: controller.editorOpen && controller.search.active
                 && window.activeDialog.length === 0 && !controller.encodingChoiceVisible
                 && !controller.search.replaceAllConfirmVisible
        onActivated: window.closeSearch()
    }

    FileDialog {
        id: openFileDialog
        title: translator.t("dialog.open_file")
        fileMode: FileDialog.OpenFile
        onAccepted: controller.selectFile(selectedFile.toString())
    }

    FolderDialog {
        id: openFolderDialog
        title: translator.t("dialog.open_folder")
        onAccepted: controller.selectFolder(selectedFolder.toString())
    }

    Flickable {
        id: welcomeFlick
        anchors.fill: parent
        visible: !controller.hasSelection
        contentWidth: width
        contentHeight: Math.max(height, welcomeColumn.implicitHeight + 96)
        clip: true
        boundsBehavior: Flickable.StopAtBounds

        ScrollBar.vertical: ScrollBar {
            policy: ScrollBar.AsNeeded
        }

        ColumnLayout {
            id: welcomeColumn
            width: Math.min(welcomeFlick.width - 64, 680)
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(48, (welcomeFlick.height - implicitHeight) / 2)
            spacing: 0

            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 12

                Rectangle {
                    width: 36
                    height: 36
                    radius: 8
                    color: theme.accent

                    Text {
                        anchors.centerIn: parent
                        text: "M"
                        color: theme.accentForeground
                        font.pixelSize: 19
                        font.weight: Font.Bold
                    }
                }

                Text {
                    text: "Mnemora"
                    color: theme.brightForeground
                    font.pixelSize: 22
                    font.weight: Font.DemiBold
                }
            }

            Text {
                Layout.fillWidth: true
                Layout.topMargin: 26
                text: translator.t("welcome.tagline")
                color: theme.foreground
                font.pixelSize: 30
                font.weight: Font.DemiBold
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
            }

            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 28
                spacing: 12

                ActionButton {
                    primary: true
                    text: translator.t("welcome.open_folder")
                    Layout.preferredWidth: 196
                    Layout.preferredHeight: 44
                    onClicked: openFolderDialog.open()
                }

                ActionButton {
                    text: translator.t("welcome.open_file")
                    Layout.preferredWidth: 170
                    Layout.preferredHeight: 44
                    onClicked: openFileDialog.open()
                }

                ActionButton {
                    text: translator.t("welcome.clone")
                    Layout.preferredWidth: 196
                    Layout.preferredHeight: 44
                    onClicked: controller.selectClone()
                }
            }

            Text {
                Layout.fillWidth: true
                Layout.topMargin: 16
                visible: controller.errorKey.length > 0
                text: controller.errorKey.length > 0
                      ? translator.t(controller.errorKey) + (controller.errorDetail.length > 0 ? " " + controller.errorDetail : "")
                      : ""
                color: theme.red
                font.pixelSize: 13
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: 30
                Layout.preferredHeight: 1
                color: theme.border
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 20
                spacing: 8

                Text {
                    text: translator.t("welcome.recent")
                    color: theme.brightForeground
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                    Layout.fillWidth: true
                }

                Text {
                    text: controller.recentFolders.length
                    color: theme.muted
                    font.pixelSize: 13
                }
            }

            Text {
                Layout.fillWidth: true
                Layout.topMargin: 12
                visible: controller.recentFolders.length === 0
                text: translator.t("welcome.recent_empty")
                color: theme.muted
                font.pixelSize: 14
                wrapMode: Text.WordWrap
            }

            Column {
                id: recentList
                Layout.fillWidth: true
                Layout.topMargin: 12
                spacing: 8
                visible: controller.recentFolders.length > 0

                Repeater {
                    model: controller.recentFolders

                    delegate: Rectangle {
                        id: recentRow
                        width: recentList.width
                        height: 54
                        radius: 6
                        color: recentMouse.containsMouse ? theme.surfaceAlt : theme.surface
                        border.width: 1
                        border.color: theme.border

                        MouseArea {
                            id: recentMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: controller.openRecentFolder(modelData)
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 8
                            spacing: 10

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 2

                                Text {
                                    Layout.fillWidth: true
                                    text: window.folderName(modelData)
                                    color: theme.foreground
                                    font.pixelSize: 14
                                    font.weight: Font.Medium
                                    elide: Text.ElideRight
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: modelData
                                    color: theme.muted
                                    font.pixelSize: 12
                                    elide: Text.ElideMiddle
                                }
                            }

                            ActionButton {
                                compact: true
                                quiet: true
                                text: "\u00d7"
                                Accessible.name: translator.t("welcome.remove_recent")
                                Layout.preferredWidth: 30
                                Layout.preferredHeight: 30
                                onClicked: controller.removeRecentFolder(modelData)
                            }
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 28
                spacing: 12

                Text {
                    Layout.fillWidth: true
                    text: theme.warning.length > 0 ? theme.warning : translator.t("welcome.footer")
                    color: theme.warning.length > 0 ? theme.yellow : theme.muted
                    font.pixelSize: 12
                    wrapMode: Text.WordWrap
                }

                Text {
                    text: appVersion
                    color: theme.muted
                    font.pixelSize: 12
                }
            }
        }
    }

    Item {
        anchors.fill: parent
        visible: controller.hasSelection && !controller.editorOpen

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 28
            spacing: 16

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                ActionButton {
                    compact: true
                    quiet: true
                    text: "\u2190 " + translator.t("placeholder.back")
                    Layout.preferredWidth: 118
                    Layout.preferredHeight: 32
                    onClicked: controller.goHome()
                }

                Item {
                    Layout.fillWidth: true
                }

                Text {
                    text: appVersion
                    color: theme.muted
                    font.pixelSize: 12
                }
            }

            Item {
                Layout.fillHeight: true
            }

            ColumnLayout {
                Layout.alignment: Qt.AlignHCenter
                Layout.maximumWidth: 680
                Layout.fillWidth: true
                spacing: 12

                Text {
                    Layout.fillWidth: true
                    text: window.placeholderTitle()
                    color: theme.brightForeground
                    font.pixelSize: 30
                    font.weight: Font.DemiBold
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }

                Text {
                    Layout.fillWidth: true
                    visible: controller.selectedPath.length > 0
                    text: controller.selectedPath
                    color: theme.foreground
                    font.pixelSize: 15
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WrapAnywhere
                }

                Text {
                    Layout.fillWidth: true
                    text: window.placeholderStage()
                    color: theme.muted
                    font.pixelSize: 14
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }

                Text {
                    Layout.fillWidth: true
                    visible: theme.warning.length > 0
                    text: theme.warning
                    color: theme.yellow
                    font.pixelSize: 12
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }
            }

            Item {
                Layout.fillHeight: true
            }
        }
    }

    Item {
        id: editorScreen
        anchors.fill: parent
        visible: controller.editorOpen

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
                        compact: true
                        quiet: true
                        text: "\u2190"
                        Accessible.name: translator.t("editor.back")
                        Layout.preferredWidth: 32
                        Layout.preferredHeight: 32
                        onClicked: window.requestBack()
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
                        enabled: controller.canUndo && !controller.search.replaceAllRunning
                                 && !controller.search.replaceAllConfirmVisible
                        Layout.preferredWidth: 92
                        Layout.preferredHeight: 32
                        onClicked: controller.undoDocument()
                    }

                    ActionButton {
                        compact: true
                        quiet: true
                        text: translator.t("editor.redo")
                        enabled: controller.canRedo && !controller.search.replaceAllRunning
                                 && !controller.search.replaceAllConfirmVisible
                        Layout.preferredWidth: 92
                        Layout.preferredHeight: 32
                        onClicked: controller.redoDocument()
                    }

                    ActionButton {
                        compact: true
                        primary: controller.editorModified
                        text: translator.t("editor.save")
                        enabled: !controller.search.replaceAllRunning
                                 && !controller.search.replaceAllConfirmVisible
                        Layout.preferredWidth: 104
                        Layout.preferredHeight: 32
                        onClicked: window.trySave(0)
                    }
                }
            }

            SearchBar {
                id: searchBar
                visible: controller.search.active
                enabled: !controller.search.replaceAllConfirmVisible
                Layout.fillWidth: true
                Layout.preferredHeight: visible ? implicitHeight : 0
                onCloseRequested: window.closeSearch()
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
                        Layout.preferredWidth: 116
                        Layout.preferredHeight: 30
                        onClicked: {
                            window.pendingBack = false
                            window.pendingClose = false
                            controller.reloadDocument()
                            window.refocusEditor()
                        }
                    }

                    ActionButton {
                        compact: true
                        text: translator.t("editor.overwrite")
                        Layout.preferredWidth: 116
                        Layout.preferredHeight: 30
                        onClicked: window.trySave(2)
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
                enabled: window.activeDialog.length === 0 && !controller.encodingChoiceVisible
                         && !controller.search.replaceAllRunning
                         && !controller.search.replaceAllConfirmVisible
                focus: enabled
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
                onSaveRequested: window.trySave(0)
                Component.onCompleted: forceActiveFocus()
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
                              .replace("%1", window.formatFileSize(controller.fileSizeBytes))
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

    DialogPanel {
        id: discardDialog
        visible: window.activeDialog === "discard"
        titleText: translator.t("dialog.discard.title")
        messageText: translator.t("dialog.discard.message")
        actions: [
            {
                label: translator.t("dialog.discard.save"),
                primary: true,
                width: 150,
                action: function() {
                    window.activeDialog = ""
                    window.trySave(0)
                }
            },
            {
                label: translator.t("dialog.discard.discard"),
                width: 150,
                action: function() {
                    window.activeDialog = ""
                    if (window.pendingClose) {
                        window.pendingClose = false
                        window.pendingBack = false
                        window.forceClose = true
                        Qt.quit()
                    } else {
                        window.pendingBack = false
                        controller.goHome()
                    }
                }
            },
            {
                label: translator.t("dialog.cancel"),
                width: 110,
                action: function() {
                    window.cancelDialog()
                }
            }
        ]
    }

    DialogPanel {
        id: conflictDialog
        visible: window.activeDialog === "conflict"
        titleText: translator.t("dialog.conflict.title")
        messageText: translator.t("dialog.conflict.message")
        actions: [
            {
                label: translator.t("editor.reload"),
                primary: true,
                width: 170,
                action: function() {
                    window.activeDialog = ""
                    if (controller.reloadDocument()) {
                        if (!window.afterLeavingEditor())
                            window.refocusEditor()
                    } else {
                        window.pendingBack = false
                        window.pendingClose = false
                    }
                }
            },
            {
                label: translator.t("editor.overwrite"),
                width: 160,
                action: function() {
                    window.activeDialog = ""
                    window.trySave(window.pendingSaveFlags | 2)
                }
            },
            {
                label: translator.t("dialog.cancel"),
                width: 110,
                action: function() {
                    window.cancelDialog()
                }
            }
        ]
    }

    DialogPanel {
        id: inplaceDialog
        visible: window.activeDialog === "inplace"
        titleText: translator.t("dialog.inplace.title")
        messageText: translator.t("dialog.inplace.message")
        actions: [
            {
                label: translator.t("dialog.inplace.confirm"),
                primary: true,
                width: 190,
                action: function() {
                    window.activeDialog = ""
                    window.trySave(window.pendingSaveFlags | 1)
                }
            },
            {
                label: translator.t("dialog.cancel"),
                width: 110,
                action: function() {
                    window.cancelDialog()
                }
            }
        ]
    }

    DialogPanel {
        id: mixedDialog
        visible: window.activeDialog === "mixed"
        titleText: translator.t("dialog.mixed.title")
        messageText: translator.t("dialog.mixed.message").replace("%1", controller.lineEndingLabel)
        actions: [
            {
                label: translator.t("dialog.mixed.confirm"),
                primary: true,
                width: 190,
                action: function() {
                    window.activeDialog = ""
                    window.trySave(window.pendingSaveFlags | 4)
                }
            },
            {
                label: translator.t("dialog.cancel"),
                width: 110,
                action: function() {
                    window.cancelDialog()
                }
            }
        ]
    }

    DialogPanel {
        id: replaceAllDialog
        visible: controller.search.replaceAllConfirmVisible
        titleText: translator.t("dialog.replace_all.title")
        messageText: translator.t("dialog.replace_all.message")
                       .replace("%1", String(controller.search.replaceAllCount))
        actions: [
            {
                label: translator.t("search.replace_all"),
                primary: true,
                width: 170,
                action: function() {
                    controller.search.confirmReplaceAll()
                }
            },
            {
                label: translator.t("dialog.cancel"),
                width: 110,
                action: function() {
                    controller.search.cancelReplaceAll()
                    Qt.callLater(function() { searchBar.focusSearchField() })
                }
            }
        ]
    }

    Rectangle {
        visible: controller.encodingChoiceVisible
        anchors.fill: parent
        z: 300
        color: "#A0000000"

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
        }

        Rectangle {
            width: Math.min(parent.width - 64, 520)
            height: encodingColumn.implicitHeight + 48
            anchors.centerIn: parent
            radius: 10
            color: theme.surface
            border.width: 1
            border.color: theme.border

            ColumnLayout {
                id: encodingColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 24
                spacing: 10

                Text {
                    Layout.fillWidth: true
                    text: translator.t("encoding.title")
                    color: theme.brightForeground
                    font.pixelSize: 20
                    font.weight: Font.DemiBold
                    wrapMode: Text.WordWrap
                }

                Text {
                    Layout.fillWidth: true
                    text: translator.t("encoding.description")
                    color: theme.foreground
                    font.pixelSize: 13
                    wrapMode: Text.WordWrap
                    lineHeight: 1.25
                }

                Repeater {
                    model: controller.encodingChoices

                    delegate: ActionButton {
                        primary: modelData.recommended
                        text: modelData.label + (modelData.recommended ? " \u00b7 " + translator.t("encoding.recommended") : "")
                        Layout.fillWidth: true
                        Layout.preferredHeight: 36
                        onClicked: controller.confirmEncoding(modelData.id)
                    }
                }

                ActionButton {
                    quiet: true
                    text: translator.t("encoding.cancel")
                    Layout.fillWidth: true
                    Layout.preferredHeight: 36
                    Layout.topMargin: 4
                    onClicked: controller.cancelEncodingChoice()
                }
            }
        }
    }

    Connections {
        target: controller
        function onEditorChanged() {
            if (controller.editorOpen)
                Qt.callLater(function() { window.refocusEditor() })
            else if (controller.search.active)
                controller.search.close()
        }
    }
}
