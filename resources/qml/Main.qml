import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Window
import Mnemora 1.0

ApplicationWindow {
    id: window

    visible: true
    width: 980
    height: 720
    minimumWidth: 480
    minimumHeight: 320
    color: theme.background
    title: window.windowTitleText()
    font.pixelSize: theme.textSize

    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.accent: theme.accent
    Material.foreground: theme.foreground
    Material.background: theme.background
    Material.roundedScale: theme.radius

    property string activeDialog: ""
    property int pendingSaveFlags: 0
    property bool pendingBack: false
    property bool pendingClose: false
    property bool pendingCloseFile: false
    property bool forceClose: false
    property bool initialized: false
    property bool sidebarVisible: true
    property bool helpVisible: false
    property bool settingsVisible: false
    property bool zoomToastVisible: false

    property string nameDialogMode: ""
    property string nameDialogTarget: ""
    property string nameDialogError: ""

    property string moveDialogRel: ""
    property string moveDialogInitial: ""
    property var moveDialogFolders: []

    property string templateMode: ""
    property string templateTargetDir: ""
    property string pendingTemplateRel: ""
    property string pendingGitAction: ""
    property string pushUpstreamBranch: ""
    property string pickerPurpose: ""
    property string imageSavedRel: ""
    property string imageSavedName: ""
    property bool imageSavedInserted: false
    property var pendingImageFolders: []
    property string imageDialogError: ""

    function overlayOpen() {
        return quickSwitcher.visible || vaultSearch.visible
                || templatePicker.visible || iconPicker.visible || gitDiff.visible
                || picker.visible || settingsVisible
    }

    Connections {
        target: settings
        function onTextScaleChanged() {
            window.zoomToastVisible = true
            zoomToastTimer.restart()
        }
    }

    Timer {
        id: zoomToastTimer
        interval: 900
        repeat: false
        onTriggered: window.zoomToastVisible = false
    }

    function openSettings() {
        if (window.activeDialog.length === 0 && !controller.git.askpassVisible
                && !controller.encodingChoiceVisible)
            window.settingsVisible = true
    }

    function closeSettings() {
        if (!window.settingsVisible)
            return
        window.settingsVisible = false
        if (!window.helpVisible)
            window.restoreFocus()
    }

    function openTableCreateDialog() {
        if (!controller.editorOpen || controller.imageViewerOpen)
            return
        if (window.activeDialog.length > 0 || controller.git.askpassVisible
                || controller.encodingChoiceVisible || window.helpVisible
                || window.overlayOpen())
            return
        if (controller.languageId !== "markdown" || !controller.document
                || controller.document.largeFileMode)
            return
        window.activeDialog = "tableCreate"
    }

    function submitTableCreate(columns, rows) {
        window.activeDialog = ""
        if (editorPane.editor.createTable(columns, rows))
            window.refocusEditor()
        else
            window.restoreFocus()
    }

    function currentNoteTitle() {
        if (!controller.document)
            return ""
        return String(controller.document.fileName).replace(/\.md$/i, "")
    }

    function showSidebarMode(mode) {
        if (!controller.vaultOpen)
            return
        sidebarVisible = true
        vaultTree.setMode(mode)
        vaultTree.takeFocus()
    }

    function openTemplatePicker(mode, targetRel) {
        templateMode = mode
        templateTargetDir = targetRel
        templatePicker.open(mode === "newFile"
                            ? translator.t("vault.dialog.new_file_from_template")
                            : translator.t("templates.insert_title"))
    }

    function templateChosen(rel) {
        const mode = templateMode
        templateMode = ""
        if (mode === "newFile") {
            pendingTemplateRel = rel
            window.openNameDialog("createFileFromTemplate", templateTargetDir, "")
        } else if (mode === "insert") {
            const result = controller.notes.renderTemplateResult(rel, window.currentNoteTitle())
            if (result.ok) {
                editorPane.insertTextAtCursor(result.text)
                window.refocusEditor()
            } else {
                controller.reportError("error.template_failed", result.error)
            }
        }
    }

    function folderName(path) {
        var trimmed = String(path).replace(/\/+$/, "")
        if (trimmed.length === 0)
            return "/"
        var parts = trimmed.split("/")
        return parts[parts.length - 1]
    }

    function displayPath(path) {
        if (path.startsWith(homePath + "/"))
            return "~" + path.substring(homePath.length)
        return path === homePath ? "~" : path
    }

    function footerPath() {
        if (controller.imageViewerOpen) {
            if (controller.vaultOpen)
                return controller.imageViewerSubtitle
            return window.displayPath(controller.imageViewerSubtitle)
        }
        if (controller.document && controller.document.filePath.length > 0) {
            if (controller.vaultOpen) {
                const rel = controller.vault.relativePath(controller.document.filePath)
                if (rel.length > 0)
                    return rel
            }
            return window.displayPath(controller.document.filePath)
        }
        if (controller.vaultOpen)
            return controller.vault.rootName
        return ""
    }

    function openFilePicker() {
        picker.open("file", translator.t("dialog.open_file"), translator.t("dialog.open"), homePath)
    }

    function openFolderPicker() {
        picker.open("folder", translator.t("dialog.open_folder"), translator.t("dialog.open"), homePath)
    }

    function openNewVaultPicker() {
        picker.open("vault", translator.t("dialog.new_vault"), translator.t("dialog.open"), homePath)
    }

    function currentNoteFolder() {
        if (!controller.document || controller.document.filePath.length === 0)
            return homePath
        if (controller.vaultOpen) {
            const rel = controller.vault.relativePath(controller.document.filePath)
            const dir = controller.vault.parentRel(rel)
            return dir.length > 0 ? controller.vault.absolutePath(dir) : controller.vault.rootPath
        }
        const path = String(controller.document.filePath)
        const slash = path.lastIndexOf("/")
        return slash > 0 ? path.substring(0, slash) : homePath
    }

    function openImageLinkPicker() {
        if (!controller.editorOpen)
            return
        pickerPurpose = "imageLink"
        picker.open("file", translator.t("dialog.insert_image_link"),
                    translator.t("dialog.ok"), currentNoteFolder())
    }

    function openImageFindPicker() {
        if (!controller.vaultOpen)
            return
        pickerPurpose = "imageFix"
        picker.open("file", translator.t("dialog.find_image"),
                    translator.t("dialog.ok"), currentNoteFolder())
    }

    function openImageFixDialog() {
        if (!controller.vaultOpen || !editorPane.editor.contextImageCanFix())
            return
        imageDialogError = ""
        imageFixDialog.text = editorPane.editor.contextImageTarget()
        activeDialog = "imageFixTarget"
    }

    function submitImageFix(text) {
        const value = String(text).trim()
        if (value.length === 0) {
            imageDialogError = translator.t("image.error.invalid")
            return
        }
        editorPane.editor.replaceContextImageTarget(value)
        activeDialog = ""
        restoreFocus()
    }

    function pickerAccepted(path) {
        if (pickerPurpose === "imageLink") {
            pickerPurpose = ""
            controller.insertImageLinkFromPath(path)
            restoreFocus()
            return
        }
        if (pickerPurpose === "imageFix") {
            pickerPurpose = ""
            const target = controller.imageLinkTargetForPath(path, editorPane.editor.contextImageIsWiki())
            if (target.length > 0)
                editorPane.editor.replaceContextImageTarget(target)
            restoreFocus()
            return
        }
        if (picker.mode === "file")
            controller.selectFile(path)
        else
            controller.selectFolder(path)
    }

    function imageDroppedOnEditor(relPath, sceneX, sceneY) {
        if (!controller.editorOpen || !controller.vaultOpen)
            return
        const p = editorPane.editor.mapFromItem(null, sceneX, sceneY)
        if (p.x < 0 || p.y < 0 || p.x > editorPane.editor.width || p.y > editorPane.editor.height)
            return
        const link = controller.imageLinkForRel(relPath)
        if (link.length > 0)
            editorPane.editor.insertTextAtPosition(p.x, p.y, link)
    }

    function footerMode() {
        if (controller.imageViewerOpen)
            return ""
        if (controller.editorOpen && controller.languageId === "markdown")
            return controller.markdownPreview ? translator.t("mode.live_preview") : translator.t("mode.source")
        return ""
    }

    function windowTitleText() {
        if (controller.imageViewerOpen) {
            if (controller.vaultOpen)
                return controller.imageViewerTitle + " \u2014 " + controller.vault.rootName + " \u2014 Mnemora"
            return controller.imageViewerTitle + " \u2014 Mnemora"
        }
        var mark = controller.editorModified ? "\u25cf " : ""
        if (controller.vaultOpen) {
            if (controller.editorOpen && controller.document)
                return mark + controller.document.fileName + " \u2014 " + controller.vault.rootName + " \u2014 Mnemora"
            return mark + controller.vault.rootName + " \u2014 Mnemora"
        }
        if (controller.editorOpen && controller.document)
            return mark + controller.document.fileName + " \u2014 Mnemora"
        return translator.t("app.title")
    }

    function editorBlocked() {
        return activeDialog.length > 0 || helpVisible || overlayOpen()
                || controller.encodingChoiceVisible || controller.git.askpassVisible
                || controller.search.replaceAllRunning || controller.search.replaceAllConfirmVisible
    }

    function refocusEditor() {
        if (!controller.imageViewerOpen && controller.editorOpen
                && activeDialog.length === 0 && !controller.encodingChoiceVisible
                && !helpVisible && !controller.search.active && !controller.search.replaceAllRunning
                && !controller.search.replaceAllConfirmVisible && !overlayOpen()
                && !controller.git.askpassVisible)
            editorPane.focusEditor()
    }

    function restoreFocus() {
        if (controller.imageViewerOpen) {
            if (controller.vaultOpen)
                vaultTree.takeFocus()
        } else if (controller.vaultOpen && !controller.editorOpen) {
            vaultTree.takeFocus()
        } else if (controller.editorOpen) {
            editorPane.focusEditor()
        }
    }

    function openSearch(replaceMode) {
        if (!controller.editorOpen || controller.search.replaceAllRunning
                || controller.search.replaceAllConfirmVisible)
            return
        if (window.activeDialog.length > 0 || controller.encodingChoiceVisible || helpVisible)
            return
        var selected = editorPane.selectedText()
        if (selected.length > 0 && selected.indexOf("\n") < 0 && selected.indexOf("\r") < 0)
            controller.search.setQuery(selected)
        if (replaceMode)
            controller.search.openReplace()
        else
            controller.search.openFind()
        Qt.callLater(function() { editorPane.focusSearchField() })
    }

    function closeSearch() {
        controller.search.close()
        window.refocusEditor()
    }

    function toggleSearch(replaceMode) {
        if (controller.search.active && controller.search.replaceMode === replaceMode) {
            window.closeSearch()
            return
        }
        window.openSearch(replaceMode)
    }

    function toggleHelp() {
        helpVisible = !helpVisible
        if (!helpVisible)
            window.restoreFocus()
    }

    function toggleSidebar() {
        if (!controller.vaultOpen)
            return
        sidebarVisible = !sidebarVisible
        if (sidebarVisible)
            vaultTree.takeFocus()
        else
            window.refocusEditor()
    }

    function showSidebar() {
        if (!controller.vaultOpen)
            return
        sidebarVisible = true
        vaultTree.takeFocus()
    }

    function hideSidebar() {
        sidebarVisible = false
        window.refocusEditor()
    }

    function cancelDialog() {
        activeDialog = ""
        pendingBack = false
        pendingClose = false
        pendingCloseFile = false
        pendingGitAction = ""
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
            if (window.pendingGitAction.length > 0) {
                const action = window.pendingGitAction
                window.pendingGitAction = ""
                window.pendingBack = false
                window.pendingClose = false
                window.pendingCloseFile = false
                window.executeGitAction(action)
            } else if (!afterLeavingEditor()) {
                window.refocusEditor()
            }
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
            pendingGitAction = ""
            controller.cancelPendingVaultOpen()
        }
    }

    function executeGitAction(action) {
        if (action === "diff") {
            gitDiff.open()
        } else if (action === "commit") {
            controller.git.refresh()
            window.activeDialog = "gitCommit"
        } else if (action === "pull") {
            controller.git.pull()
        } else if (action === "push") {
            controller.git.push()
        } else if (action === "refresh") {
            controller.git.refresh()
        }
    }

    function requestGitAction(action) {
        if (!controller.git.repository || controller.git.busy)
            return
        if (action !== "refresh" && controller.editorOpen && controller.editorModified) {
            window.pendingGitAction = action
            window.activeDialog = "gitSave"
            return
        }
        window.executeGitAction(action)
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
        if (!controller.editorOpen)
            return
        if (controller.search.replaceAllRunning || controller.search.replaceAllConfirmVisible)
            return
        if (controller.editorModified) {
            if (controller.vaultOpen) {
                pendingCloseFile = true
                pendingBack = false
                pendingClose = false
            } else {
                pendingBack = true
                pendingClose = false
                pendingCloseFile = false
            }
            activeDialog = "discard"
        } else if (controller.vaultOpen) {
            controller.closeVaultFile()
        } else {
            controller.goHome()
        }
    }

    function nameDialogTitle() {
        if (nameDialogMode === "createFile")
            return translator.t("vault.dialog.new_file")
        if (nameDialogMode === "createFolder")
            return translator.t("vault.dialog.new_folder")
        if (nameDialogMode === "createFileFromTemplate")
            return translator.t("vault.dialog.new_file_from_template")
        if (nameDialogMode === "conflictRename")
            return translator.t("vault.dialog.conflict_rename_title")
        return translator.t("vault.dialog.rename")
    }

    function nameDialogMessage() {
        if (nameDialogMode === "createFile" || nameDialogMode === "createFolder"
                || nameDialogMode === "createFileFromTemplate") {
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
        else if (mode === "createFileFromTemplate")
            code = controller.createFileFromTemplate(nameDialogTarget, text, pendingTemplateRel)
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
                if (mode === "createFileFromTemplate") {
                    pendingTemplateRel = ""
                    const rel = controller.vault.selectedRelPath
                    if (rel.length > 0)
                        controller.openVaultFile(rel)
                    else
                        window.restoreFocus()
                } else {
                    window.restoreFocus()
                }
            }
        } else {
            nameDialogError = translator.t(controller.errorKey)
                    + (controller.errorDetail.length > 0 ? " " + controller.errorDetail : "")
        }
    }

    function cancelNameDialog() {
        var mode = nameDialogMode
        nameDialogError = ""
        pendingTemplateRel = ""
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
    onActiveChanged: if (active && controller.vaultOpen && controller.git.repository) controller.git.refresh()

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
        context: Qt.ApplicationShortcut
        enabled: !controller.imageViewerOpen && controller.editorOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible && !window.overlayOpen()
                 && !controller.encodingChoiceVisible
                 && !controller.search.replaceAllRunning && !controller.search.replaceAllConfirmVisible
        onActivated: window.trySave(0)
    }

    Shortcut {
        sequence: "Ctrl+F"
        context: Qt.ApplicationShortcut
        enabled: !controller.imageViewerOpen && controller.editorOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible && !window.overlayOpen()
                 && !controller.encodingChoiceVisible
                 && !controller.search.replaceAllRunning && !controller.search.replaceAllConfirmVisible
        onActivated: window.toggleSearch(false)
    }

    Shortcut {
        sequence: "Ctrl+H"
        context: Qt.ApplicationShortcut
        enabled: !controller.imageViewerOpen && controller.editorOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible && !window.overlayOpen()
                 && !controller.encodingChoiceVisible
                 && !controller.search.replaceAllRunning && !controller.search.replaceAllConfirmVisible
                 && !(controller.vaultOpen && vaultTree.treeFocused)
        onActivated: window.toggleSearch(true)
    }

    Shortcut {
        sequence: "Ctrl+W"
        context: Qt.ApplicationShortcut
        enabled: (controller.imageViewerOpen || controller.editorOpen) && window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible && !window.overlayOpen()
                 && !controller.encodingChoiceVisible
                 && !controller.search.replaceAllRunning && !controller.search.replaceAllConfirmVisible
        onActivated: {
            if (controller.imageViewerOpen) {
                controller.closeImageViewer()
                window.restoreFocus()
            } else {
                window.requestCloseFile()
            }
        }
    }

    Shortcut {
        sequence: "Ctrl+B"
        context: Qt.ApplicationShortcut
        enabled: controller.vaultOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible && !window.overlayOpen()
                 && !controller.encodingChoiceVisible
        onActivated: window.toggleSidebar()
    }

    Shortcut {
        sequence: "Ctrl+N"
        context: Qt.ApplicationShortcut
        enabled: controller.vaultOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible && !window.overlayOpen()
                 && !controller.encodingChoiceVisible && !controller.search.replaceAllRunning
                 && !controller.search.replaceAllConfirmVisible
        onActivated: window.openNameDialog("createFile", controller.vault.targetDir(), "")
    }

    Shortcut {
        sequence: "Ctrl+Shift+N"
        context: Qt.ApplicationShortcut
        enabled: controller.vaultOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible && !window.overlayOpen()
                 && !controller.encodingChoiceVisible && !controller.search.replaceAllRunning
                 && !controller.search.replaceAllConfirmVisible
        onActivated: window.openNameDialog("createFolder", controller.vault.targetDir(), "")
    }

    Shortcut {
        sequence: "Ctrl+E"
        context: Qt.ApplicationShortcut
        enabled: !controller.imageViewerOpen && controller.markdownPreviewAvailable && window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible && !window.overlayOpen()
                 && !controller.encodingChoiceVisible && !controller.search.replaceAllRunning
                 && !controller.search.replaceAllConfirmVisible
        onActivated: controller.toggleMarkdownPreview()
    }

    Shortcut {
        sequence: "Ctrl+O"
        context: Qt.ApplicationShortcut
        enabled: window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible && !window.overlayOpen()
                 && !controller.encodingChoiceVisible && !controller.search.replaceAllRunning
                 && !controller.search.replaceAllConfirmVisible
        onActivated: {
            if (controller.vaultOpen)
                quickSwitcher.open()
            else
                window.openFilePicker()
        }
    }

    Shortcut {
        sequence: "Ctrl+Shift+F"
        context: Qt.ApplicationShortcut
        enabled: controller.vaultOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible
                 && !window.overlayOpen() && !controller.encodingChoiceVisible
                 && !controller.search.replaceAllRunning && !controller.search.replaceAllConfirmVisible
        onActivated: vaultSearch.open()
    }

    Shortcut {
        sequence: "Ctrl+Shift+B"
        context: Qt.ApplicationShortcut
        enabled: controller.vaultOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible
                 && !window.overlayOpen() && !controller.encodingChoiceVisible
        onActivated: window.showSidebarMode(1)
    }

    Shortcut {
        sequence: "Ctrl+Shift+T"
        context: Qt.ApplicationShortcut
        enabled: controller.vaultOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible
                 && !window.overlayOpen() && !controller.encodingChoiceVisible
        onActivated: window.showSidebarMode(2)
    }

    Shortcut {
        sequence: "Ctrl+Shift+E"
        context: Qt.ApplicationShortcut
        enabled: controller.vaultOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible && !window.helpVisible
                 && !window.overlayOpen() && !controller.encodingChoiceVisible
        onActivated: window.showSidebarMode(0)
    }

    Shortcut {
        sequence: "Ctrl+Shift+M"
        context: Qt.ApplicationShortcut
        enabled: !controller.imageViewerOpen && controller.vaultOpen && controller.editorOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible
                 && !window.helpVisible && !window.overlayOpen() && !controller.encodingChoiceVisible
                 && !controller.search.replaceAllRunning && !controller.search.replaceAllConfirmVisible
        onActivated: window.openTemplatePicker("insert", "")
    }

    Shortcut {
        sequence: "Ctrl+Alt+T"
        context: Qt.ApplicationShortcut
        enabled: !controller.imageViewerOpen && controller.editorOpen
                 && controller.languageId === "markdown"
                 && controller.document && !controller.document.largeFileMode
                 && window.activeDialog.length === 0 && !controller.git.askpassVisible
                 && !window.helpVisible && !window.overlayOpen()
                 && !controller.encodingChoiceVisible
                 && !controller.search.replaceAllRunning && !controller.search.replaceAllConfirmVisible
        onActivated: window.openTableCreateDialog()
    }

    Shortcut {
        sequence: "Ctrl+Shift+I"
        context: Qt.ApplicationShortcut
        enabled: !controller.imageViewerOpen && controller.editorOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible
                 && !window.helpVisible && !window.overlayOpen() && !controller.encodingChoiceVisible
                 && !controller.search.replaceAllRunning && !controller.search.replaceAllConfirmVisible
        onActivated: window.openImageLinkPicker()
    }

    Shortcut {
        sequence: "F1"
        context: Qt.ApplicationShortcut
        enabled: window.activeDialog.length === 0 && !controller.git.askpassVisible && !controller.encodingChoiceVisible
        onActivated: window.toggleHelp()
    }

    Shortcut {
        sequence: "Ctrl+,"
        context: Qt.ApplicationShortcut
        enabled: !window.settingsVisible && window.activeDialog.length === 0
                 && !controller.git.askpassVisible && !controller.encodingChoiceVisible
                 && !window.helpVisible && !quickSwitcher.visible && !vaultSearch.visible
                 && !templatePicker.visible && !iconPicker.visible && !gitDiff.visible
                 && !picker.visible
        onActivated: window.openSettings()
    }

    Shortcut {
        sequence: "Ctrl+Shift+H"
        context: Qt.ApplicationShortcut
        enabled: controller.hasSelection && window.activeDialog.length === 0
                 && !controller.git.askpassVisible && !controller.encodingChoiceVisible
                 && !window.helpVisible && !window.overlayOpen()
                 && !controller.search.replaceAllRunning
                 && !controller.search.replaceAllConfirmVisible
        onActivated: window.requestBack()
    }

    Shortcut {
        sequence: "Escape"
        context: Qt.ApplicationShortcut
        enabled: window.helpVisible || window.settingsVisible
                 || (controller.editorOpen && controller.search.active && window.activeDialog.length === 0 && !controller.git.askpassVisible
                     && !controller.encodingChoiceVisible && !controller.search.replaceAllConfirmVisible)
                 || (controller.imageViewerOpen && window.activeDialog.length === 0
                     && !controller.git.askpassVisible && !controller.encodingChoiceVisible
                     && !window.overlayOpen() && !window.helpVisible && !window.settingsVisible
                     && !controller.search.active && !controller.search.replaceAllRunning
                     && !controller.search.replaceAllConfirmVisible)
                 || (controller.vaultOpen && controller.editorOpen && window.activeDialog.length === 0
                     && !controller.git.askpassVisible && !controller.encodingChoiceVisible
                     && !window.overlayOpen() && !controller.search.replaceAllRunning
                     && !controller.search.replaceAllConfirmVisible
                     && !(vaultTree.treeFocused))
        onActivated: {
            if (window.settingsVisible) {
                window.closeSettings()
            } else if (window.helpVisible) {
                window.toggleHelp()
            } else if (controller.editorOpen && controller.search.active && !controller.search.replaceAllConfirmVisible) {
                window.closeSearch()
            } else if (controller.imageViewerOpen) {
                controller.closeImageViewer()
                window.restoreFocus()
            } else if (controller.vaultOpen && controller.editorOpen) {
                if (!window.sidebarVisible)
                    window.sidebarVisible = true
                vaultTree.takeFocus()
            }
        }
    }

    PathPicker {
        id: picker
        objectName: "pathPicker"
        onAccepted: function(path) { window.pickerAccepted(path) }
        onCancelled: {
            window.pickerPurpose = ""
            if (window.activeDialog.length === 0 && !controller.git.askpassVisible)
                window.restoreFocus()
        }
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
            width: Math.min(welcomeFlick.width - 48, 680)
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.max(32, (welcomeFlick.height - implicitHeight) / 2)
            spacing: 0

            Rectangle {
                Layout.alignment: Qt.AlignHCenter
                width: 54
                height: 54
                radius: Math.min(12, theme.radius + 8)
                color: theme.tint(theme.accent, 0.12)
                border.width: 1
                border.color: theme.tint(theme.accent, 0.35)

                LineIcon {
                    anchors.centerIn: parent
                    width: 26
                    height: 26
                    name: "book"
                    color: theme.accent
                }
            }

            Text {
                textFormat: Text.PlainText
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 14
                text: "Mnemora"
                color: theme.brightForeground
                font.pixelSize: Math.round(theme.textSize * 1.8)
                font.weight: Font.DemiBold
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.topMargin: 8
                text: translator.t("welcome.tagline")
                color: theme.secondaryForeground
                font.pixelSize: theme.textSize
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
            }

            GridLayout {
                Layout.fillWidth: true
                Layout.topMargin: 24
                columns: welcomeColumn.width < 560 ? 2 : 3
                rowSpacing: 8
                columnSpacing: 8

                DialogButton {
                    Layout.fillWidth: true
                    primary: true
                    text: translator.t("welcome.open_folder")
                    onClicked: window.openFolderPicker()
                }

                DialogButton {
                    Layout.fillWidth: true
                    text: translator.t("welcome.new_vault")
                    onClicked: window.openNewVaultPicker()
                }

                DialogButton {
                    Layout.fillWidth: true
                    text: translator.t("welcome.open_file")
                    onClicked: window.openFilePicker()
                }
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.topMargin: 10
                text: translator.t("welcome.vault_hint")
                color: theme.secondaryForeground
                opacity: 0.7
                font.pixelSize: theme.textSize
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                Layout.topMargin: 14
                visible: controller.errorKey.length > 0
                text: controller.errorKey.length > 0
                      ? translator.t(controller.errorKey) + (controller.errorDetail.length > 0 ? " " + controller.errorDetail : "")
                      : ""
                color: theme.red
                font.pixelSize: theme.textSize
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.topMargin: 24
                Layout.preferredHeight: recentLayout.implicitHeight + 28
                color: theme.darkBackground
                border.width: 1
                border.color: theme.tint(theme.foreground, 0.1)
                radius: theme.radius

                ColumnLayout {
                    id: recentLayout
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: 14
                    spacing: 8

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8

                        Text {
                            textFormat: Text.PlainText
                            text: translator.t("welcome.recent")
                            color: theme.brightForeground
                            font.pixelSize: theme.textSize
                            font.weight: Font.DemiBold
                            Layout.fillWidth: true
                        }
                    }

                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        visible: controller.recentFolders.length === 0
                        text: translator.t("welcome.recent_empty")
                        color: theme.secondaryForeground
                        opacity: 0.7
                        font.pixelSize: theme.textSize
                        wrapMode: Text.Wrap
                    }

                    Column {
                        id: recentList
                        Layout.fillWidth: true
                        visible: controller.recentFolders.length > 0
                        spacing: 2

                        Repeater {
                            model: controller.recentFolders

                            delegate: Rectangle {
                                id: recentRow
                                width: recentList.width
                                height: Math.round(theme.textSize * 2.5)
                                radius: Math.min(4, theme.radius)
                                color: recentMouse.containsMouse ? theme.tint(theme.foreground, 0.05) : "transparent"

                                MouseArea {
                                    id: recentMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    onClicked: controller.openRecentFolder(modelData)
                                }

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 8
                                    anchors.rightMargin: 4
                                    spacing: 9

                                    LineIcon {
                                        Layout.preferredWidth: 15
                                        Layout.preferredHeight: 15
                                        name: "folder"
                                        color: recentMouse.containsMouse ? theme.accent : theme.secondaryForeground
                                        opacity: 0.85
                                    }

                                    Text {
                                        textFormat: Text.PlainText
                                        text: window.folderName(modelData)
                                        color: theme.brightForeground
                                        font.pixelSize: theme.textSize
                                        elide: Text.ElideRight
                                        Layout.maximumWidth: Math.min(180, recentRow.width * 0.35)
                                    }

                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: window.displayPath(modelData)
                                        color: theme.secondaryForeground
                                        opacity: 0.55
                                        font.pixelSize: theme.textSize
                                        elide: Text.ElideMiddle
                                    }

                                    BarButton {
                                        text: "\u2715"
                                        tooltip: translator.t("welcome.remove_recent")
                                        opacity: recentMouse.containsMouse ? 1 : 0.35
                                        onClicked: controller.removeRecentFolder(modelData)
                                    }
                                }
                            }
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 18
                spacing: 12

                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: theme.warning.length > 0 ? theme.warning : translator.t("welcome.footer")
                    color: theme.warning.length > 0 ? theme.yellow : theme.secondaryForeground
                    opacity: theme.warning.length > 0 ? 1 : 0.55
                    font.pixelSize: theme.textSize
                    wrapMode: Text.Wrap
                }

                Text {
                    textFormat: Text.PlainText
                    text: appVersion
                    color: theme.secondaryForeground
                    opacity: 0.55
                    font.pixelSize: theme.textSize
                }

                FooterIconButton {
                    iconName: "settings"
                    iconColor: theme.secondaryForeground
                    opacity: 0.65
                    tooltip: translator.t("footer.settings")
                    onClicked: window.openSettings()
                }
            }
        }
    }

    Item {
        anchors.fill: parent
        visible: controller.selectedKind === "clone"

        ColumnLayout {
            anchors.centerIn: parent
            width: Math.min(parent.width - 48, 440)
            spacing: 12

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: translator.t("placeholder.clone_title")
                color: theme.brightForeground
                font.pixelSize: Math.round(theme.textSize * 1.333)
                font.weight: Font.Bold
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: translator.t("placeholder.stage_clone")
                color: theme.foreground
                font.pixelSize: theme.textSize
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }

            DialogButton {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 4
                text: translator.t("placeholder.back")
                onClicked: controller.goHome()
            }
        }
    }

    Item {
        anchors.fill: parent
        visible: controller.hasSelection && controller.selectedKind !== "clone"

        RowLayout {
            anchors.fill: parent
            spacing: 0

            VaultTree {
                id: vaultTree
                visible: controller.vaultOpen && window.sidebarVisible
                Layout.fillHeight: true
                Layout.preferredWidth: vaultTree.preferredWidth
                blocked: window.editorBlocked()
                onNameDialogRequested: function(mode, targetRel, initialText) {
                    window.openNameDialog(mode, targetRel, initialText)
                }
                onMoveDialogRequested: function(targetRel) {
                    window.openMoveDialog(targetRel)
                }
                onTemplateDialogRequested: function(parentRel) {
                    window.openTemplatePicker("newFile", parentRel)
                }
                onIconDialogRequested: function(relPath, isDir) {
                    iconPicker.open(relPath, isDir,
                                    controller.notes.iconNameForPath(relPath, isDir))
                }
                onImageDroppedOutside: function(relPath, sceneX, sceneY) {
                    window.imageDroppedOnEditor(relPath, sceneX, sceneY)
                }
                onHideRequested: window.hideSidebar()
                onDone: window.refocusEditor()
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                EditorPane {
                    id: editorPane
                    objectName: "editorPane"
                    visible: !controller.imageViewerOpen
                    blocked: window.editorBlocked()
                    onSaveRequested: function(flags) { window.trySave(flags) }
                    onGitDiffRequested: window.requestGitAction("diff")
                    onBrokenImageFindRequested: window.openImageFindPicker()
                    onBrokenImageFixRequested: window.openImageFixDialog()
                    onCreateTableRequested: window.openTableCreateDialog()
                }

                Item {
                    id: imageViewerPane
                    objectName: "imageViewerPane"
                    visible: controller.imageViewerOpen
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true

                    ImageViewer {
                        id: imageViewerItem
                        anchors.fill: parent
                        imageCacheObject: controller.images
                        cacheKey: controller.imageViewerCacheKey
                        cacheRevision: controller.imageViewerRevision
                    }

                    Text {
                        textFormat: Text.PlainText
                        anchors.centerIn: parent
                        visible: controller.imageViewerLoading
                                 && controller.imageViewerErrorKey.length === 0
                        text: translator.t("image.viewer.loading")
                        color: theme.secondaryForeground
                        font.pixelSize: theme.textSize
                    }

                    Text {
                        textFormat: Text.PlainText
                        anchors.centerIn: parent
                        visible: controller.imageViewerErrorKey.length > 0
                        width: Math.min(parent.width - 48, 520)
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        text: translator.t(controller.imageViewerErrorKey)
                              + (controller.imageViewerErrorDetail.length > 0
                                 ? "\n" + controller.imageViewerErrorDetail : "")
                        color: theme.red
                        font.pixelSize: theme.textSize
                    }

                    Text {
                        textFormat: Text.PlainText
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 10
                        width: Math.max(0, parent.width - 24)
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                        visible: !controller.imageViewerLoading
                                 && controller.imageViewerErrorKey.length === 0
                        text: translator.t("image.viewer.hint")
                        color: theme.secondaryForeground
                        opacity: 0.55
                        font.pixelSize: Math.max(9, theme.textSize - 1)
                    }
                }

                Footer {
                    id: footer
                    Layout.fillWidth: true
                    pathText: window.footerPath()
                    modeText: window.footerMode()
                    showHomeButton: true
                    showSidebarButton: controller.vaultOpen
                    sidebarVisible: window.sidebarVisible
                    showSaveButton: controller.editorOpen && !controller.imageViewerOpen
                    showGitButtons: controller.vaultOpen
                    gitAvailable: controller.git.repository
                    gitBusy: controller.git.busy
                    gitDirty: controller.git.dirty
                    gitConflict: controller.git.conflictedCount > 0 || controller.git.mergeInProgress
                    modified: !controller.imageViewerOpen && controller.editorModified
                    onHomeRequested: window.requestBack()
                    onSidebarRequested: window.toggleSidebar()
                    onSaveRequested: if (controller.editorOpen) window.trySave(0)
                    onOpenRequested: window.openFilePicker()
                    onSettingsRequested: window.openSettings()
                    onHelpRequested: window.toggleHelp()
                    onGitDiffRequested: window.requestGitAction("diff")
                    onGitCommitRequested: window.requestGitAction("commit")
                    onGitPullRequested: window.requestGitAction("pull")
                    onGitPushRequested: window.requestGitAction("push")
                    onGitRefreshRequested: window.requestGitAction("refresh")
                }
            }
        }
    }

    Rectangle {
        id: vaultDragProxy
        visible: vaultTree.dragging && vaultTree.mode === 0 && controller.vaultOpen
        x: Math.max(0, Math.min(window.width - width, vaultTree.dragSceneX + 12))
        y: Math.max(0, Math.min(window.height - height, vaultTree.dragSceneY + 12))
        width: dragProxyRow.implicitWidth + 20
        height: Math.round(theme.textSize * 2)
        radius: Math.min(3, theme.radius)
        color: theme.tint(theme.accent, 0.32)
        border.width: 1
        border.color: theme.tint(theme.accent, 0.55)
        z: 300

        Row {
            id: dragProxyRow
            anchors.centerIn: parent
            spacing: 7

            LineIcon {
                anchors.verticalCenter: parent.verticalCenter
                width: 15
                height: 15
                name: vaultTree.dragFolder ? "folder" : "file"
                color: theme.accent
            }

            Text {
                textFormat: Text.PlainText
                anchors.verticalCenter: parent.verticalCenter
                text: vaultTree.dragName
                color: theme.brightForeground
                font.pixelSize: theme.textSize
            }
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
                action: function() {
                    window.activeDialog = ""
                    window.trySave(0)
                }
            },
            {
                label: translator.t("dialog.discard.discard"),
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
                action: function() { window.cancelDialog() }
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
                action: function() {
                    window.activeDialog = ""
                    window.pendingGitAction = ""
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
                action: function() {
                    window.activeDialog = ""
                    window.trySave(window.pendingSaveFlags | 2)
                }
            },
            {
                label: translator.t("dialog.cancel"),
                action: function() { window.cancelDialog() }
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
                action: function() {
                    window.activeDialog = ""
                    window.trySave(window.pendingSaveFlags | 1)
                }
            },
            {
                label: translator.t("dialog.cancel"),
                action: function() { window.cancelDialog() }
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
                action: function() {
                    window.activeDialog = ""
                    window.trySave(window.pendingSaveFlags | 4)
                }
            },
            {
                label: translator.t("dialog.cancel"),
                action: function() { window.cancelDialog() }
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
                action: function() { controller.search.confirmReplaceAll() }
            },
            {
                label: translator.t("dialog.cancel"),
                action: function() {
                    controller.search.cancelReplaceAll()
                    Qt.callLater(function() { editorPane.focusSearchField() })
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
                action: function() { controller.vault.resolveConflict(1) }
            },
            {
                label: translator.t("dialog.vault_conflict.rename"),
                action: function() {
                    window.openNameDialog("conflictRename", "",
                                          controller.vault.conflictSuggestedName)
                }
            },
            {
                label: translator.t("dialog.cancel"),
                action: function() { controller.vault.resolveConflict(0) }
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
                action: function() { controller.vault.confirmPermanentDelete() }
            },
            {
                label: translator.t("dialog.cancel"),
                action: function() { controller.vault.cancelDelete() }
            }
        ]
    }

    DialogPanel {
        id: gitSaveDialog
        visible: window.activeDialog === "gitSave"
        titleText: translator.t("git.save_before.title")
        messageText: translator.t("git.save_before.message")
                     .replace("%1", controller.document ? controller.document.fileName : "")
        actions: [
            {
                label: translator.t("git.save_before.save"),
                primary: true,
                action: function() {
                    window.activeDialog = ""
                    window.trySave(0)
                }
            },
            {
                label: translator.t("dialog.cancel"),
                action: function() { window.cancelDialog() }
            }
        ]
    }

    DialogPanel {
        id: gitPushUpstreamDialog
        visible: window.activeDialog === "gitPushUpstream"
        titleText: translator.t("git.push_upstream.title")
        messageText: translator.t("git.push_upstream.message")
                     .replace("%1", window.pushUpstreamBranch)
        actions: [
            {
                label: translator.t("git.push_upstream.confirm"),
                primary: true,
                action: function() {
                    const branch = window.pushUpstreamBranch
                    window.pushUpstreamBranch = ""
                    window.activeDialog = ""
                    controller.git.pushUpstream(branch)
                    if (gitDiff.visible)
                        gitDiff.forceActiveFocus()
                    else
                        window.restoreFocus()
                }
            },
            {
                label: translator.t("dialog.cancel"),
                action: function() {
                    window.pushUpstreamBranch = ""
                    window.activeDialog = ""
                    if (gitDiff.visible)
                        gitDiff.forceActiveFocus()
                    else
                        window.restoreFocus()
                }
            }
        ]
    }

    TableDialog {
        id: tableDialog
        visible: window.activeDialog === "tableCreate"
        onAccepted: function(columns, rows) { window.submitTableCreate(columns, rows) }
        onCancelled: {
            window.activeDialog = ""
            window.restoreFocus()
        }
    }

    TextInputDialog {
        id: nameDialog
        visible: window.activeDialog === "vaultName"
        titleText: window.nameDialogTitle()
        messageText: window.nameDialogMessage()
        placeholderText: translator.t("vault.dialog.name_placeholder")
        errorText: window.nameDialogError
        selectBaseName: window.nameDialogMode === "rename"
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

    TextInputDialog {
        id: imageFixDialog
        visible: window.activeDialog === "imageFixTarget"
        titleText: translator.t("image.fix_title")
        messageText: translator.t("image.fix_message")
        placeholderText: "images/schema.png"
        errorText: window.imageDialogError
        selectBaseName: false
        confirmText: translator.t("dialog.ok")
        onAccepted: function(text) { window.submitImageFix(text) }
        onCancelled: {
            window.activeDialog = ""
            window.restoreFocus()
        }
    }

    FolderPicker {
        id: imageSaveFolderDialog
        visible: window.activeDialog === "imageSaveFolder"
        titleText: translator.t("image.pending_save_title")
        confirmText: translator.t("image.pending_save_confirm")
        folders: window.pendingImageFolders
        initialRelPath: ""
        onAccepted: function(relPath) {
            window.activeDialog = ""
            controller.savePendingImageToFolder(relPath)
            window.restoreFocus()
        }
        onCancelled: {
            controller.cancelPendingImageSave()
            window.activeDialog = ""
            window.restoreFocus()
        }
    }

    Timer {
        id: imageSavedTimer
        interval: 8000
        repeat: false
        onTriggered: {
            window.imageSavedRel = ""
            window.imageSavedInserted = false
        }
    }

    Rectangle {
        id: imageSavedToast
        visible: window.imageSavedRel.length > 0
        z: 600
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 16
        width: Math.min(parent.width - 32, 460)
        height: toastColumn.implicitHeight + 24
        color: theme.darkBackground
        border.width: 1
        border.color: theme.tint(theme.accent, 0.45)
        radius: Math.min(6, theme.radius)

        ColumnLayout {
            id: toastColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 12
            spacing: 8

            Text {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                text: translator.t("image.saved").replace("%1", window.imageSavedRel)
                color: theme.brightForeground
                font.pixelSize: theme.textSize
                elide: Text.ElideMiddle
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                DialogButton {
                    text: translator.t("image.insert_link")
                    visible: !window.imageSavedInserted
                    enabled: controller.editorOpen && controller.languageId === "markdown"
                    onClicked: {
                        controller.insertImageLinkForRel(window.imageSavedRel)
                        window.imageSavedRel = ""
                        window.imageSavedInserted = false
                        window.refocusEditor()
                    }
                }

                DialogButton {
                    text: translator.t("image.copy_link")
                    onClicked: controller.copyImageLinkForRel(window.imageSavedRel)
                }

                Item { Layout.fillWidth: true }

                BarButton {
                    text: "\u2715"
                    onClicked: {
                        window.imageSavedRel = ""
                        window.imageSavedInserted = false
                    }
                }
            }
        }
    }

    HelpOverlay {
        id: helpOverlay
        anchors.fill: parent
        visible: window.helpVisible
        z: 400
        onDismissed: {
            window.helpVisible = false
            window.restoreFocus()
        }
    }

    QuickSwitcher {
        id: quickSwitcher
        objectName: "quickSwitcher"
        anchors.fill: parent
        onAccepted: function(relPath) { controller.openVaultFile(relPath) }
        onClosed: if (window.activeDialog.length === 0 && !controller.git.askpassVisible) window.restoreFocus()
    }

    VaultSearch {
        id: vaultSearch
        objectName: "vaultSearch"
        anchors.fill: parent
        onClosed: if (window.activeDialog.length === 0 && !controller.git.askpassVisible) window.restoreFocus()
    }

    TemplatePicker {
        id: templatePicker
        objectName: "templatePicker"
        anchors.fill: parent
        onAccepted: function(templateRel) { window.templateChosen(templateRel) }
        onClosed: if (window.activeDialog.length === 0 && !controller.git.askpassVisible) window.restoreFocus()
    }

    IconPicker {
        id: iconPicker
        objectName: "iconPicker"
        anchors.fill: parent
        onAccepted: function(iconName) {
            controller.setNoteIcon(iconPicker.targetRel, iconName, iconPicker.targetIsDir)
            if (window.activeDialog.length === 0 && !controller.git.askpassVisible)
                window.restoreFocus()
        }
        onClosed: if (window.activeDialog.length === 0 && !controller.git.askpassVisible) window.restoreFocus()
    }

    GitCommitDialog {
        id: gitCommitDialog
        objectName: "gitCommitDialog"
        visible: window.activeDialog === "gitCommit"
        stagedCount: controller.git.stagedCount
        changeCount: controller.git.changeCount
        conflictedCount: controller.git.conflictedCount
        busy: controller.git.busy
        onAccepted: function(message) {
            window.activeDialog = ""
            controller.git.commit(message)
            if (gitDiff.visible)
                gitDiff.forceActiveFocus()
            else
                window.restoreFocus()
        }
        onCancelled: {
            window.activeDialog = ""
            if (gitDiff.visible)
                gitDiff.forceActiveFocus()
            else
                window.restoreFocus()
        }
    }

    GitDiffOverlay {
        id: gitDiff
        objectName: "gitDiffOverlay"
        onCommitRequested: window.requestGitAction("commit")
        onClosed: if (window.activeDialog.length === 0 && !controller.git.askpassVisible) window.restoreFocus()
    }

    GitAskpassDialog {
        id: gitAskpassDialog
        objectName: "gitAskpassDialog"
    }

    SettingsOverlay {
        id: settingsOverlay
        objectName: "settingsOverlay"
        anchors.fill: parent
        z: 460
        visible: window.settingsVisible
        onCloseRequested: window.closeSettings()
        onHelpRequested: {
            window.settingsVisible = false
            window.helpVisible = true
        }
    }

    Rectangle {
        id: zoomToast
        objectName: "zoomToast"
        visible: window.zoomToastVisible
        z: 600
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: Math.round(24 * theme.textScale)
        width: zoomToastText.implicitWidth + 32
        height: Math.max(34, Math.round(theme.textSize * 2.35))
        color: theme.darkBackground
        border.width: 1
        border.color: theme.tint(theme.accent, 0.5)
        radius: Math.min(8, Math.max(4, theme.radius))

        Text {
            id: zoomToastText
            anchors.centerIn: parent
            text: Math.round(settings.textScale * 100) + "%"
            textFormat: Text.PlainText
            color: theme.brightForeground
            font.pixelSize: Math.round(theme.textSize * 1.1)
            font.weight: Font.DemiBold
        }
    }

    Rectangle {
        visible: controller.encodingChoiceVisible
        anchors.fill: parent
        z: 300
        color: theme.tint(Qt.black, 0.55)

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
        }

        DialogBackground {
            width: Math.min(parent.width - 48, 440)
            height: encodingColumn.implicitHeight + 44
            anchors.centerIn: parent

            ColumnLayout {
                id: encodingColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 22
                spacing: 10

                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: translator.t("encoding.title")
                    color: theme.brightForeground
                    font.pixelSize: Math.round(theme.textSize * 1.333)
                    font.weight: Font.Bold
                    wrapMode: Text.Wrap
                }

                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: translator.t("encoding.description")
                    color: theme.foreground
                    font.pixelSize: theme.textSize
                    wrapMode: Text.Wrap
                }

                Repeater {
                    model: controller.encodingChoices

                    delegate: DialogButton {
                        primary: modelData.recommended
                        Layout.fillWidth: true
                        text: modelData.label + (modelData.recommended ? " \u00b7 " + translator.t("encoding.recommended") : "")
                        onClicked: controller.confirmEncoding(modelData.id)
                    }
                }

                DialogButton {
                    Layout.fillWidth: true
                    text: translator.t("encoding.cancel")
                    onClicked: controller.cancelEncodingChoice()
                }
            }
        }
    }

    Connections {
        target: controller.git
        function onPushUpstreamRequested(branch) {
            if (window.activeDialog.length === 0 && !controller.git.askpassVisible) {
                window.pushUpstreamBranch = branch
                window.activeDialog = "gitPushUpstream"
            }
        }
        function onMergeConflictDetected() {
            if (window.activeDialog.length === 0 && !controller.git.askpassVisible && !gitDiff.visible)
                gitDiff.open()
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
                if (controller.vaultOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible)
                    Qt.callLater(function() { window.restoreFocus() })
            }
        }
        function onPendingVaultOpenChanged() {
            if (controller.pendingVaultOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible) {
                window.pendingBack = false
                window.pendingClose = false
                window.pendingCloseFile = false
                window.activeDialog = "discard"
            }
        }
        function onSelectionChanged() {
            if (controller.vaultOpen) {
                window.sidebarVisible = true
                vaultTree.setMode(0)
                if (!controller.editorOpen && window.activeDialog.length === 0 && !controller.git.askpassVisible && !controller.encodingChoiceVisible)
                    Qt.callLater(function() { window.restoreFocus() })
            }
        }
    }

    Connections {
        target: controller
        function onInsertTextRequested(text) {
            if (window.imageSavedRel.length > 0 && !window.imageSavedInserted) {
                const savedLink = controller.imageLinkForRel(window.imageSavedRel)
                if (savedLink.length > 0 && text === savedLink)
                    window.imageSavedInserted = true
            }
            editorPane.insertTextAtCursor(text)
            window.refocusEditor()
        }
        function onPendingImageSaveRequested() {
            window.pendingImageFolders = controller.vault.folderChoices("")
            window.activeDialog = "imageSaveFolder"
        }
    }

    Connections {
        target: controller.vault
        function onImageSaved(relPath, fileName) {
            window.imageSavedRel = relPath
            window.imageSavedName = fileName
            window.imageSavedInserted = false
            imageSavedTimer.restart()
        }
        function onConflictActiveChanged() {
            if (controller.vault.conflictActive) {
                if (window.activeDialog.length === 0 && !controller.git.askpassVisible)
                    window.activeDialog = "vaultConflict"
            } else if (window.activeDialog === "vaultConflict") {
                window.activeDialog = ""
                window.restoreFocus()
            }
        }
        function onPendingDeleteChanged() {
            if (controller.vault.pendingDeleteActive) {
                if (window.activeDialog.length === 0 && !controller.git.askpassVisible)
                    window.activeDialog = "vaultDelete"
            } else if (window.activeDialog === "vaultDelete") {
                window.activeDialog = ""
                window.restoreFocus()
            }
        }
    }
}
