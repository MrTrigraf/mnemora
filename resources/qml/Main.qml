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
    title: window.windowTitleText()

    property string activeDialog: ""
    property int pendingSaveFlags: 0
    property bool pendingBack: false
    property bool pendingClose: false
    property bool pendingCloseFile: false
    property bool forceClose: false
    property bool initialized: false

    property string nameDialogMode: ""
    property string nameDialogTarget: ""
    property string nameDialogError: ""

    property string moveDialogRel: ""
    property string moveDialogInitial: ""
    property var moveDialogFolders: []

    function folderName(path) {
        var trimmed = String(path).replace(/\/+$/, "")
        if (trimmed.length === 0)
            return "/"
        var parts = trimmed.split("/")
        return parts[parts.length - 1]
    }

    function windowTitleText() {
        if (controller.vaultOpen) {
            var base = controller.vault.rootName
            if (controller.editorOpen && controller.document)
                return controller.document.fileName + " \u2014 " + base + " \u2014 Mnemora"
            return base + " \u2014 Mnemora"
        }
        if (controller.editorOpen && controller.document)
            return controller.document.fileName + " \u2014 Mnemora"
        return translator.t("app.title")
    }

    function editorBlocked() {
        return activeDialog.length > 0 || controller.encodingChoiceVisible
                || controller.search.replaceAllRunning || controller.search.replaceAllConfirmVisible
    }

    function activeEditorPane() {
        return controller.vaultOpen ? vaultView.editorPane : singleEditorPane
    }

    function refocusEditor() {
        if (controller.editorOpen && activeDialog.length === 0 && !controller.encodingChoiceVisible
                && !controller.search.active && !controller.search.replaceAllRunning
                && !controller.search.replaceAllConfirmVisible) {
            var pane = activeEditorPane()
            if (pane)
                pane.focusEditor()
        }
    }

    function restoreFocus() {
        if (controller.vaultOpen && !controller.editorOpen)
            vaultView.focusTree()
        else
            refocusEditor()
    }

    function openSearch(replaceMode) {
        if (!controller.editorOpen || controller.search.replaceAllRunning
                || controller.search.replaceAllConfirmVisible)
            return
        if (window.activeDialog.length > 0 || controller.encodingChoiceVisible)
            return
        var pane = window.activeEditorPane()
        if (pane) {
            var selected = pane.selectedText()
            if (selected.length > 0 && selected.indexOf("\n") < 0 && selected.indexOf("\r") < 0)
                controller.search.setQuery(selected)
        }
        if (replaceMode)
            controller.search.openReplace()
        else
            controller.search.openFind()
        Qt.callLater(function() {
            var p = window.activeEditorPane()
            if (p)
                p.focusSearchField()
        })
    }

    function closeSearch() {
        controller.search.close()
        window.refocusEditor()
    }

    function cancelDialog() {
        activeDialog = ""
        pendingBack = false
        pendingClose = false
        pendingCloseFile = false
        controller.cancelPendingVaultOpen()
        controller.clearError()
        window.restoreFocus()
    }

    function saveGeometry() {
        settings.saveWindowGeometry(window.x, window.y, window.width, window.height)
    }

    function afterLeavingEditor() {
        if (controller.pendingVaultOpen) {
            controller.openPendingVaultFile()
            return true
        }
        if (pendingCloseFile) {
            pendingCloseFile = false
            controller.closeVaultFile()
            return true
        }
        if (pendingClose) {
            pendingClose = false
            pendingBack = false
            window.saveGeometry()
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
                window.refocusEditor()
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
            pendingCloseFile = false
            controller.cancelPendingVaultOpen()
        }
    }

    function requestBack() {
        if (controller.search.replaceAllRunning || controller.search.replaceAllConfirmVisible)
            return
        if (controller.editorModified) {
            pendingBack = true
            pendingClose = false
            pendingCloseFile = false
            activeDialog = "discard"
        } else {
            controller.goHome()
        }
    }

    function requestCloseFile() {
        if (!controller.vaultOpen || !controller.editorOpen)
            return
        if (controller.search.replaceAllRunning || controller.search.replaceAllConfirmVisible)
            return
        if (controller.editorModified) {
            pendingCloseFile = true
            pendingBack = false
            pendingClose = false
            activeDialog = "discard"
        } else {
            controller.closeVaultFile()
        }
    }

    function nameDialogTitle() {
        if (nameDialogMode === "createFile")
            return translator.t("vault.dialog.new_file")
        if (nameDialogMode === "createFolder")
            return translator.t("vault.dialog.new_folder")
        if (nameDialogMode === "conflictRename")
            return translator.t("vault.dialog.conflict_rename_title")
        return translator.t("vault.dialog.rename")
    }

    function nameDialogMessage() {
        if (nameDialogMode === "createFile" || nameDialogMode === "createFolder") {
            var where = nameDialogTarget.length > 0 ? nameDialogTarget : controller.vault.rootName
            return translator.t("vault.dialog.where").replace("%1", where)
        }
        if (nameDialogMode === "conflictRename")
            return translator.t("vault.dialog.conflict_rename").replace("%1", controller.vault.conflictName)
        return translator.t("vault.dialog.rename_message").replace("%1", nameDialogTarget)
    }

    function openNameDialog(mode, targetRel, initialText) {
        nameDialogMode = mode
        nameDialogTarget = targetRel
        nameDialogError = ""
        nameDialog.text = initialText
        activeDialog = "vaultName"
    }

    function submitNameDialog(text) {
        var mode = nameDialogMode
        var code = 2
        if (mode === "createFile")
            code = controller.vault.createFile(nameDialogTarget, text)
        else if (mode === "createFolder")
            code = controller.vault.createFolder(nameDialogTarget, text)
        else if (mode === "rename")
            code = controller.vault.renameItem(nameDialogTarget, text)
        else if (mode === "conflictRename")
            code = controller.vault.resolveConflict(2, text)

        if (code === 0 || code === 1) {
            nameDialogError = ""
            if (controller.vault.conflictActive)
                activeDialog = "vaultConflict"
            else {
                activeDialog = ""
                window.restoreFocus()
            }
        } else {
            nameDialogError = translator.t(controller.errorKey)
                    + (controller.errorDetail.length > 0 ? " " + controller.errorDetail : "")
        }
    }

    function cancelNameDialog() {
        var mode = nameDialogMode
        nameDialogError = ""
        activeDialog = ""
        if (mode === "conflictRename")
            controller.vault.resolveConflict(0, "")
        window.restoreFocus()
    }

    function openMoveDialog(targetRel) {
        moveDialogRel = targetRel
        moveDialogInitial = controller.vault.parentRel(targetRel)
        moveDialogFolders = controller.vault.folderChoices(targetRel)
        activeDialog = "vaultMove"
    }

    function submitMoveDialog(destRel) {
        activeDialog = ""
        controller.vault.moveItem(moveDialogRel, destRel)
        if (controller.vault.conflictActive)
            activeDialog = "vaultConflict"
        else
            window.restoreFocus()
    }

    function cancelMoveDialog() {
        activeDialog = ""
        window.restoreFocus()
    }

    Component.onCompleted: {
        if (settings.windowWidth >= minimumWidth && settings.windowHeight >= minimumHeight) {
            width = settings.windowWidth
            height = settings.windowHeight
            if (settings.windowX !== 0 || settings.windowY !== 0) {
                x = settings.windowX
                y = settings.windowY
            }
        }
        window.initialized = true
    }

    Timer {
        id: geometryTimer
        interval: 400
        repeat: false
        onTriggered: window.saveGeometry()
    }

    onXChanged: if (window.initialized) geometryTimer.restart()
    onYChanged: if (window.initialized) geometryTimer.restart()
    onWidthChanged: if (window.initialized) geometryTimer.restart()
    onHeightChanged: if (window.initialized) geometryTimer.restart()

    onClosing: function(close) {
        if (forceClose || !controller.editorOpen || !controller.editorModified) {
            window.saveGeometry()
            close.accepted = true
            return
        }
        close.accepted = false
        pendingClose = true
        pendingBack = false
        pendingCloseFile = false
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
        sequence: "Ctrl+W"
        enabled: controller.vaultOpen && controller.editorOpen && window.activeDialog.length === 0
                 && !controller.encodingChoiceVisible
                 && !controller.search.replaceAllRunning
                 && !controller.search.replaceAllConfirmVisible
        onActivated: window.requestCloseFile()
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

    FolderDialog {
        id: newVaultDialog
        title: translator.t("dialog.new_vault")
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
                spacing: 10

                ActionButton {
                    primary: true
                    text: translator.t("welcome.open_folder")
                    Layout.preferredWidth: 152
                    Layout.preferredHeight: 44
                    onClicked: openFolderDialog.open()
                }

                ActionButton {
                    text: translator.t("welcome.new_vault")
                    Layout.preferredWidth: 146
                    Layout.preferredHeight: 44
                    onClicked: newVaultDialog.open()
                }

                ActionButton {
                    text: translator.t("welcome.open_file")
                    Layout.preferredWidth: 132
                    Layout.preferredHeight: 44
                    onClicked: openFileDialog.open()
                }

                ActionButton {
                    text: translator.t("welcome.clone")
                    Layout.preferredWidth: 186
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
        visible: controller.selectedKind === "clone"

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
                    text: translator.t("placeholder.clone_title")
                    color: theme.brightForeground
                    font.pixelSize: 30
                    font.weight: Font.DemiBold
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                }

                Text {
                    Layout.fillWidth: true
                    text: translator.t("placeholder.stage_clone")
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
        id: singleEditorScreen
        anchors.fill: parent
        visible: controller.editorOpen && !controller.vaultOpen

        EditorPane {
            id: singleEditorPane
            anchors.fill: parent
            showBack: true
            showCloseFile: false
            blocked: window.editorBlocked()
            onBackRequested: window.requestBack()
            onCloseFileRequested: window.requestCloseFile()
            onSaveRequested: function(flags) { window.trySave(flags) }
        }
    }

    VaultView {
        id: vaultView
        anchors.fill: parent
        visible: controller.vaultOpen
        blocked: window.editorBlocked()
        onBackRequested: window.requestBack()
        onCloseFileRequested: window.requestCloseFile()
        onSaveRequested: function(flags) { window.trySave(flags) }
        onNameDialogRequested: function(mode, targetRel, initialText) {
            window.openNameDialog(mode, targetRel, initialText)
        }
        onMoveDialogRequested: function(targetRel) {
            window.openMoveDialog(targetRel)
        }
    }

    DialogPanel {
        id: discardDialog
        visible: window.activeDialog === "discard"
        titleText: translator.t("dialog.discard.title")
        messageText: translator.t("dialog.discard.message")
                     .replace("%1", controller.document ? controller.document.fileName : "")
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
                        window.saveGeometry()
                        window.forceClose = true
                        Qt.quit()
                    } else if (window.pendingCloseFile) {
                        window.pendingCloseFile = false
                        controller.closeVaultFile()
                        window.restoreFocus()
                    } else if (controller.pendingVaultOpen) {
                        window.pendingBack = false
                        controller.discardPendingVaultFile()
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
                        window.pendingCloseFile = false
                        controller.cancelPendingVaultOpen()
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
                    Qt.callLater(function() {
                        var pane = window.activeEditorPane()
                        if (pane)
                            pane.focusSearchField()
                    })
                }
            }
        ]
    }

    DialogPanel {
        id: vaultConflictDialog
        visible: window.activeDialog === "vaultConflict"
        titleText: translator.t("dialog.vault_conflict.title")
        messageText: translator.t("dialog.vault_conflict.message")
                     .replace("%1", controller.vault.conflictName)
        actions: [
            {
                label: translator.t("dialog.vault_conflict.replace"),
                primary: true,
                width: 130,
                action: function() {
                    controller.vault.resolveConflict(1)
                }
            },
            {
                label: translator.t("dialog.vault_conflict.rename"),
                width: 140,
                action: function() {
                    window.openNameDialog("conflictRename", "",
                                          controller.vault.conflictSuggestedName)
                }
            },
            {
                label: translator.t("dialog.cancel"),
                width: 110,
                action: function() {
                    controller.vault.resolveConflict(0)
                }
            }
        ]
    }

    DialogPanel {
        id: vaultDeleteDialog
        visible: window.activeDialog === "vaultDelete"
        titleText: translator.t("dialog.vault_delete.title")
        messageText: translator.t("dialog.vault_delete.message")
                     .replace("%1", controller.vault.pendingDeleteName)
        actions: [
            {
                label: translator.t("dialog.vault_delete.confirm"),
                primary: true,
                width: 170,
                action: function() {
                    controller.vault.confirmPermanentDelete()
                }
            },
            {
                label: translator.t("dialog.cancel"),
                width: 110,
                action: function() {
                    controller.vault.cancelDelete()
                }
            }
        ]
    }

    TextInputDialog {
        id: nameDialog
        visible: window.activeDialog === "vaultName"
        titleText: window.nameDialogTitle()
        messageText: window.nameDialogMessage()
        placeholderText: translator.t("vault.dialog.name_placeholder")
        errorText: window.nameDialogError
        confirmText: window.nameDialogMode === "rename" || window.nameDialogMode === "conflictRename"
                     ? translator.t("vault.dialog.rename_confirm")
                     : translator.t("vault.dialog.create")
        onAccepted: function(text) { window.submitNameDialog(text) }
        onCancelled: window.cancelNameDialog()
    }

    FolderPicker {
        id: moveDialog
        visible: window.activeDialog === "vaultMove"
        titleText: translator.t("dialog.move.title")
        confirmText: translator.t("dialog.move.confirm")
        folders: window.moveDialogFolders
        initialRelPath: window.moveDialogInitial
        onAccepted: function(relPath) { window.submitMoveDialog(relPath) }
        onCancelled: window.cancelMoveDialog()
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
            if (controller.editorOpen) {
                Qt.callLater(function() { window.refocusEditor() })
            } else {
                if (controller.search.active)
                    controller.search.close()
                if (controller.vaultOpen && window.activeDialog.length === 0)
                    Qt.callLater(function() { window.restoreFocus() })
            }
        }
        function onSelectionChanged() {
            if (controller.vaultOpen && !controller.editorOpen
                    && window.activeDialog.length === 0 && !controller.encodingChoiceVisible)
                Qt.callLater(function() { window.restoreFocus() })
        }
        function onPendingVaultOpenChanged() {
            if (controller.pendingVaultOpen && window.activeDialog.length === 0) {
                window.pendingBack = false
                window.pendingClose = false
                window.pendingCloseFile = false
                window.activeDialog = "discard"
            }
        }
    }

    Connections {
        target: controller.vault
        function onConflictActiveChanged() {
            if (controller.vault.conflictActive) {
                if (window.activeDialog.length === 0)
                    window.activeDialog = "vaultConflict"
            } else if (window.activeDialog === "vaultConflict") {
                window.activeDialog = ""
                window.restoreFocus()
            }
        }
        function onPendingDeleteChanged() {
            if (controller.vault.pendingDeleteActive) {
                if (window.activeDialog.length === 0)
                    window.activeDialog = "vaultDelete"
            } else if (window.activeDialog === "vaultDelete") {
                window.activeDialog = ""
                window.restoreFocus()
            }
        }
    }
}
