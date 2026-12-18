import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// File chooser in the Folio manner: places sidebar, breadcrumb bar,
// Miller columns and a bottom answer bar, filling the main window.
Rectangle {
    id: root
    objectName: "pathPicker"

    anchors.fill: parent
    z: 520
    visible: false
    color: theme.background

    property string mode: "folder"
    property string titleText: ""
    property string confirmText: ""
    property string selectedPath: ""
    property bool selectedIsDir: false
    property bool creatingFolder: false
    property bool editingPath: false
    property string errorText: ""
    property string filterText: ""

    signal accepted(string path)
    signal cancelled()

    property string lastPath: ""
    property string lastClickPath: ""
    property double lastClickTime: 0
    property point lastClickPos: Qt.point(0, 0)
    property double clickSuppressedUntil: 0
    property bool historyNavigating: false
    property var historyPaths: []
    property int historyIndex: -1

    readonly property real layoutScale: Math.min(theme.textScale, 1.5)
    readonly property real barHeight: Math.round(60 * layoutScale)
    readonly property real answerHeight: Math.min(Math.round(58 * layoutScale), 66)
    readonly property real panelWidth: root.width
    readonly property real sidebarWidth: Math.min(Math.round(204 * layoutScale),
                                                 Math.round(root.width * 0.32))
    readonly property int columnCount: controller.picker.columns ? controller.picker.columns.length : 0
    readonly property bool hasPreview: root.selectedIsDir && root.selectedPath.length > 0
    readonly property real columnWidth: {
        const count = Math.max(1, Math.min(3, root.columnCount))
        const share = Math.floor((root.panelWidth - root.sidebarWidth - 1) / count)
        return Math.max(Math.round(190 * root.layoutScale),
                        Math.min(Math.round(380 * root.layoutScale), share))
    }
    readonly property bool compact: root.width < Math.round(560 * root.layoutScale)
    readonly property int rowHeight: Math.round(Math.max(theme.textSize * 1.6 + 10,
        Math.min(36 * theme.textScale, 52)))

    function open(pickerMode, pickerTitle, pickerConfirm, initialPath) {
        mode = pickerMode
        titleText = pickerTitle
        confirmText = pickerConfirm
        selectedPath = ""
        selectedIsDir = false
        creatingFolder = false
        editingPath = false
        errorText = ""
        filterText = ""
        fileFilterField.text = ""
        pathField.text = ""
        newFolderField.text = ""
        lastClickPath = ""
        lastClickTime = 0
        clickSuppressedUntil = 0
        historyNavigating = false
        controller.picker.setPreviewPath("")
        var start = initialPath && initialPath.length > 0 ? initialPath : homePath
        if (!controller.picker.setPath(start))
            controller.picker.setPath(homePath)
        lastPath = controller.picker.currentPath
        historyPaths = [lastPath]
        historyIndex = 0
        visible = true
        Qt.callLater(function() {
            if (!root.visible)
                return
            root.revealColumnsEnd()
            root.focusDefault()
        })
    }

    function close() {
        visible = false
        creatingFolder = false
        editingPath = false
        errorText = ""
        filterText = ""
        if (fileFilterField)
            fileFilterField.text = ""
        if (pathField)
            pathField.text = ""
        controller.picker.setPreviewPath("")
    }

    function focusDefault() {
        if (!root.visible)
            return
        if (root.creatingFolder) {
            newFolderField.forceActiveFocus()
            return
        }
        if (root.editingPath) {
            pathField.forceActiveFocus()
            return
        }
        if (columnsFlick)
            columnsFlick.forceActiveFocus()
    }

    function typedPath(path) {
        const p = path && path.length > 0 ? path : controller.picker.currentPath
        if (!p)
            return ""
        if (p === homePath)
            return "~/"
        if (p.indexOf(homePath + "/") === 0)
            return "~" + p.substring(homePath.length) + "/"
        if (p === "/")
            return "/"
        return p + (p.endsWith("/") ? "" : "/")
    }

    function editPath() {
        if (!root.visible || root.creatingFolder || root.editingPath)
            return
        root.errorText = ""
        pathField.text = root.typedPath()
        root.editingPath = true
        Qt.callLater(function() {
            if (!root.visible || !root.editingPath)
                return
            pathField.forceActiveFocus()
            pathField.selectAll()
        })
    }

    function stopEditingPath(restoreFocus) {
        if (!root.editingPath)
            return
        root.editingPath = false
        root.errorText = ""
        pathField.text = ""
        if (restoreFocus !== false)
            root.focusDefault()
    }

    function submitTypedPath() {
        if (!root.visible || !root.editingPath)
            return
        const text = String(pathField.text).trim()
        if (text.length === 0) {
            root.stopEditingPath()
            return
        }
        if (!controller.picker.goTyped(text)) {
            root.showPathError()
            return
        }
        const selected = controller.picker.takeTypedSelection()
        root.stopEditingPath(false)
        if (selected.length === 0 || !root.selectEntryByPath(selected))
            root.selectFirstEntry()
        root.revealColumnsEnd()
        root.focusDefault()
    }

    function doubleClickInterval() {
        if (typeof Qt.styleHints !== "undefined" && Qt.styleHints
                && Qt.styleHints.mouseDoubleClickInterval)
            return Qt.styleHints.mouseDoubleClickInterval
        return 400
    }

    function doubleClickDistance() {
        if (typeof Qt.styleHints !== "undefined" && Qt.styleHints
                && Qt.styleHints.mouseDoubleClickDistance)
            return Math.max(Qt.styleHints.mouseDoubleClickDistance, 1)
        return 6
    }

    function filteredEntries(entries, isCurrent) {
        var result = []
        if (!entries)
            return result
        var needle = root.filterText.trim().toLowerCase()
        for (var i = 0; i < entries.length; ++i) {
            var entry = entries[i]
            if (root.mode !== "file" && !entry.isDir)
                continue
            if (isCurrent && root.mode === "file" && needle.length > 0
                    && String(entry.name).toLowerCase().indexOf(needle) < 0)
                continue
            result.push(entry)
        }
        return result
    }

    function rawCurrentEntries() {
        var cols = controller.picker.columns
        if (!cols || cols.length === 0)
            return []
        var col = cols[cols.length - 1]
        return col.entries ? col.entries : []
    }

    function currentEntries() {
        return filteredEntries(root.rawCurrentEntries(), true)
    }

    function findEntryInCurrent(path) {
        var entries = root.rawCurrentEntries()
        for (var i = 0; i < entries.length; ++i) {
            if (entries[i].path === path)
                return entries[i]
        }
        return null
    }

    function selectedEntry() {
        if (root.selectedPath.length === 0)
            return null
        var entries = root.currentEntries()
        for (var i = 0; i < entries.length; ++i) {
            if (entries[i].path === root.selectedPath)
                return entries[i]
        }
        return null
    }

    function indexOfSelected(entries) {
        for (var i = 0; i < entries.length; ++i) {
            if (entries[i].path === root.selectedPath)
                return i
        }
        return -1
    }

    function emptyText(isCurrent) {
        if (isCurrent && root.mode === "file" && root.filterText.trim().length > 0)
            return translator.t("picker.no_matches")
        return translator.t("picker.empty")
    }

    function setSelectedEntry(entry) {
        root.selectedPath = entry ? String(entry.path) : ""
        root.selectedIsDir = entry ? entry.isDir === true : false
        root.errorText = ""
        controller.picker.setPreviewPath(root.selectedIsDir ? root.selectedPath : "")
    }

    function clearSelection() {
        root.selectedPath = ""
        root.selectedIsDir = false
        controller.picker.setPreviewPath("")
    }

    function clearFilter() {
        if (fileFilterField)
            fileFilterField.text = ""
        root.filterText = ""
    }

    function beginFilterTyping(text) {
        if (!fileFilterField)
            return
        fileFilterField.forceActiveFocus()
        fileFilterField.text = fileFilterField.text + text
        fileFilterField.cursorPosition = fileFilterField.text.length
    }

    function showPathError() {
        const key = controller.picker.errorKey && controller.picker.errorKey.length > 0
                ? controller.picker.errorKey
                : "error.folder_not_found"
        root.errorText = translator.t(key)
    }

    function selectEntryByPath(path) {
        if (!root.visible || !path || path.length === 0)
            return false
        const entries = root.currentEntries()
        for (var i = 0; i < entries.length; ++i) {
            if (entries[i].path === path) {
                root.moveSelectionToIndex(entries, i)
                return true
            }
        }
        return false
    }

    function selectFirstEntry() {
        if (!root.visible)
            return
        const entries = root.currentEntries()
        if (entries.length === 0) {
            root.clearSelection()
            return
        }
        root.moveSelectionToIndex(entries, 0)
    }

    function selectLeftBehind(previousPath) {
        if (!root.visible)
            return
        const entries = root.currentEntries()
        if (entries.length === 0) {
            root.clearSelection()
            return
        }
        if (previousPath) {
            for (var i = 0; i < entries.length; ++i) {
                if (entries[i].path === previousPath) {
                    root.moveSelectionToIndex(entries, i)
                    return
                }
            }
        }
        root.moveSelectionToIndex(entries, 0)
    }

    function navigateTo(path, selectFirst) {
        if (!path || path.length === 0)
            return
        root.lastClickPath = ""
        if (path === controller.picker.currentPath) {
            if (selectFirst === false)
                root.clearSelection()
            else
                root.selectFirstEntry()
            root.focusDefault()
            return
        }
        if (!controller.picker.setPath(path)) {
            root.showPathError()
            return
        }
        if (selectFirst === false)
            root.clearSelection()
        else
            root.selectFirstEntry()
    }

    function enterFolder(path) {
        if (!path || path.length === 0)
            return
        root.lastClickPath = ""
        if (path === controller.picker.currentPath) {
            root.clearSelection()
            root.focusDefault()
            return
        }
        if (!controller.picker.setPath(path)) {
            root.showPathError()
            return
        }
        root.selectFirstEntry()
    }

    function goUp() {
        const previous = controller.picker.currentPath
        if (!previous || previous === "/")
            return
        root.lastClickPath = ""
        controller.picker.goUp()
        root.selectLeftBehind(previous)
    }

    function navigateHistory(delta) {
        if (!root.visible)
            return
        const targetIndex = root.historyIndex + delta
        if (targetIndex < 0 || targetIndex >= root.historyPaths.length)
            return
        const target = root.historyPaths[targetIndex]
        const previous = controller.picker.currentPath
        if (target === previous) {
            root.historyIndex = targetIndex
            return
        }
        root.lastClickPath = ""
        root.historyNavigating = true
        const ok = controller.picker.setPath(target)
        root.historyNavigating = false
        if (!ok) {
            root.showPathError()
            return
        }
        root.historyIndex = targetIndex
        root.selectLeftBehind(previous)
    }

    function historyBack() {
        root.navigateHistory(-1)
    }

    function historyForward() {
        root.navigateHistory(1)
    }

    function enterSelectedFolder() {
        const entry = root.selectedEntry()
        if (entry && entry.isDir)
            root.enterFolder(entry.path)
        else if (root.selectedIsDir && root.selectedPath.length > 0)
            root.enterFolder(root.selectedPath)
    }

    function activateEntry(entry) {
        if (!entry)
            return
        if (entry.isDir) {
            root.enterFolder(entry.path)
        } else if (root.mode === "file") {
            const path = entry.path
            root.close()
            root.accepted(path)
        } else {
            root.setSelectedEntry(entry)
        }
    }

    function activateSelection() {
        const entry = root.selectedEntry()
        if (entry)
            root.activateEntry(entry)
    }

    function accept() {
        if (!root.visible)
            return
        if (root.mode === "file") {
            const entry = root.selectedEntry()
            if (!entry)
                return
            if (entry.isDir) {
                root.enterFolder(entry.path)
                return
            }
            const path = entry.path
            root.close()
            root.accepted(path)
            return
        }
        const entry = root.selectedEntry()
        const target = entry && entry.isDir
                ? entry.path
                : controller.picker.currentPath
        if (!target || target.length === 0)
            return
        root.close()
        root.accepted(target)
    }

    function cancel() {
        if (!root.visible)
            return
        root.close()
        root.cancelled()
    }

    function cancelCreating() {
        root.creatingFolder = false
        root.errorText = ""
        root.focusDefault()
    }

    function handleEscape() {
        if (root.creatingFolder) {
            root.cancelCreating()
        } else if (root.editingPath) {
            root.stopEditingPath()
        } else if (root.mode === "file" && root.filterText.length > 0) {
            root.clearFilter()
            root.focusDefault()
        } else {
            root.cancel()
        }
    }

    function revealColumnsEnd() {
        if (columnsFlick)
            columnsFlick.contentX = Math.max(0, columnsFlick.contentWidth - columnsFlick.width)
    }

    function currentColumnItem() {
        var count = controller.picker.columns.length
        if (count <= 0)
            return null
        return columnsRepeater.itemAt(count - 1)
    }

    function ensureSelectionVisible(index) {
        if (index < 0)
            return
        const item = root.currentColumnItem()
        if (item && item.ensureVisible)
            item.ensureVisible(index)
    }

    function moveSelectionToIndex(entries, index) {
        if (index < 0 || index >= entries.length)
            return
        root.setSelectedEntry(entries[index])
        root.ensureSelectionVisible(index)
    }

    function moveSelection(delta) {
        const entries = root.currentEntries()
        if (entries.length === 0) {
            if (root.selectedPath.length > 0)
                root.clearSelection()
            return
        }
        var index = root.indexOfSelected(entries)
        if (index < 0) {
            if (delta < 0)
                return
            index = 0
        } else {
            index = Math.max(0, Math.min(entries.length - 1, index + delta))
        }
        root.moveSelectionToIndex(entries, index)
    }

    function moveSelectionToEdge(first) {
        const entries = root.currentEntries()
        if (entries.length === 0) {
            if (root.selectedPath.length > 0)
                root.clearSelection()
            return
        }
        root.moveSelectionToIndex(entries, first ? 0 : entries.length - 1)
    }

    function moveSelectionByPage(direction) {
        const entries = root.currentEntries()
        if (entries.length === 0) {
            if (root.selectedPath.length > 0)
                root.clearSelection()
            return
        }
        const stride = Math.max(1, Math.floor(columnsFlick.height / Math.max(1, root.rowHeight)) - 1)
        const from = Math.max(0, root.indexOfSelected(entries))
        const index = Math.max(0, Math.min(entries.length - 1, from + direction * stride))
        root.moveSelectionToIndex(entries, index)
    }

    function resumeDoubleClick(scenePos) {
        if (root.lastClickPath.length === 0)
            return false
        if (Date.now() - root.lastClickTime > root.doubleClickInterval())
            return false
        if (scenePos && root.lastClickPos) {
            const dx = scenePos.x - root.lastClickPos.x
            const dy = scenePos.y - root.lastClickPos.y
            if (Math.hypot(dx, dy) > root.doubleClickDistance())
                return false
        }
        const path = root.lastClickPath
        root.lastClickPath = ""
        root.lastClickTime = 0
        root.clickSuppressedUntil = Date.now() + 250
        let entry = root.findEntryInCurrent(path)
        if (!entry && root.selectedPath === path) {
            entry = {
                path: path,
                isDir: root.selectedIsDir
            }
        }
        if (!entry)
            return false
        root.activateEntry(entry)
        return true
    }

    function clickColumnEntry(columnPath, entry, isCurrent, scenePos) {
        if (!entry || Date.now() < root.clickSuppressedUntil)
            return
        if (root.resumeDoubleClick(scenePos))
            return
        root.lastClickPath = entry.path
        root.lastClickTime = Date.now()
        root.lastClickPos = scenePos || Qt.point(0, 0)
        columnsFlick.forceActiveFocus()
        if (isCurrent) {
            root.setSelectedEntry(entry)
            return
        }
        if (!columnPath || columnPath.length === 0)
            return
        if (controller.picker.currentPath === columnPath) {
            root.setSelectedEntry(root.findEntryInCurrent(entry.path) || entry)
        } else if (controller.picker.setPath(columnPath)) {
            root.setSelectedEntry(root.findEntryInCurrent(entry.path) || entry)
        } else {
            root.showPathError()
        }
    }

    function doubleClickColumnEntry(entry, scenePos) {
        if (Date.now() < root.clickSuppressedUntil)
            return
        root.resumeDoubleClick(scenePos)
    }

    function handleColumnsKey(event) {
        const mods = event.modifiers
        const plain = (mods & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier | Qt.ShiftModifier)) === 0
        const command = mods & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)
        if (event.key === Qt.Key_Up && (mods & Qt.AltModifier)) {
            root.goUp()
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_Home && (mods & Qt.AltModifier)) {
            root.navigateTo(homePath)
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_Left && (mods & Qt.AltModifier)
                && !(mods & (Qt.ControlModifier | Qt.MetaModifier))) {
            root.historyBack()
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_Right && (mods & Qt.AltModifier)
                && !(mods & (Qt.ControlModifier | Qt.MetaModifier))) {
            root.historyForward()
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_Backspace) {
            if (plain) {
                root.goUp()
                event.accepted = true
            }
            return
        }
        if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
            if (command)
                return
            root.moveSelection(event.key === Qt.Key_Down ? 1 : -1)
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_Home || event.key === Qt.Key_End) {
            if (command)
                return
            root.moveSelectionToEdge(event.key === Qt.Key_Home)
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_PageDown || event.key === Qt.Key_PageUp) {
            if (command)
                return
            root.moveSelectionByPage(event.key === Qt.Key_PageDown ? 1 : -1)
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_Right) {
            if (!plain)
                return
            if (root.selectedIsDir && root.selectedPath.length > 0)
                root.enterSelectedFolder()
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_Left) {
            if (!plain)
                return
            root.goUp()
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            if (command)
                return
            root.activateSelection()
            event.accepted = true
            return
        }
        if (event.key === Qt.Key_F5) {
            root.lastClickPath = ""
            controller.picker.refresh()
            event.accepted = true
            return
        }
        if (root.mode === "file" && event.text.length > 0
                && (mods & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) === 0
                && event.key !== Qt.Key_Tab && event.key !== Qt.Key_Backtab) {
            if (event.text.charCodeAt(0) >= 32) {
                root.beginFilterTyping(event.text)
                event.accepted = true
            }
        }
    }

    function createFolder(name) {
        const trimmed = String(name).trim()
        if (trimmed.length === 0) {
            root.errorText = translator.t("error.vault.invalid_name")
            Qt.callLater(function() { root.focusDefault() })
            return ""
        }
        const error = controller.picker.createFolder(trimmed)
        if (String(error).length > 0) {
            root.errorText = translator.t(error)
            Qt.callLater(function() { root.focusDefault() })
            return ""
        }
        const base = controller.picker.currentPath
        const target = base === "/" ? "/" + trimmed : base + "/" + trimmed
        root.creatingFolder = false
        root.errorText = ""
        const entry = root.findEntryInCurrent(target) || {
            path: target,
            isDir: true
        }
        root.setSelectedEntry(entry)
        const entries = root.currentEntries()
        const index = root.indexOfSelected(entries)
        if (index >= 0)
            root.ensureSelectionVisible(index)
        root.focusDefault()
        return root.selectedPath
    }

    function suggestedFolderName() {
        const base = translator.t("picker.new_folder")
        const taken = {}
        const entries = root.rawCurrentEntries()
        for (var i = 0; i < entries.length; ++i)
            taken[entries[i].name] = true
        var name = base
        for (var n = 2; taken[name]; ++n)
            name = base + " " + n
        return name
    }

    function openNewFolderRow() {
        root.stopEditingPath(false)
        root.errorText = ""
        root.creatingFolder = true
        newFolderField.text = root.suggestedFolderName()
        Qt.callLater(function() {
            if (root.visible && root.creatingFolder) {
                newFolderField.forceActiveFocus()
                newFolderField.selectAll()
            }
        })
    }

    onVisibleChanged: {
        if (!visible) {
            root.creatingFolder = false
            root.editingPath = false
            root.errorText = ""
            controller.picker.setPreviewPath("")
        }
    }

    onFilterTextChanged: {
        if (!root.visible || root.mode !== "file")
            return
        if (root.filterText.trim().length > 0) {
            const entries = root.currentEntries()
            if (entries.length > 0) {
                if (root.indexOfSelected(entries) < 0) {
                    root.setSelectedEntry(entries[0])
                    root.ensureSelectionVisible(0)
                }
            } else if (root.selectedPath.length > 0) {
                root.clearSelection()
            }
        } else if (root.selectedPath.length > 0) {
            const entry = root.findEntryInCurrent(root.selectedPath)
            if (entry) {
                root.setSelectedEntry(entry)
                const entries = root.currentEntries()
                const index = root.indexOfSelected(entries)
                if (index >= 0)
                    root.ensureSelectionVisible(index)
            } else {
                root.clearSelection()
            }
        }
    }

    Connections {
        target: controller.picker
        function onPathChanged() {
            if (!root.visible)
                return
            const current = controller.picker.currentPath
            const changed = current !== root.lastPath
            root.lastPath = current
            root.errorText = ""
            if (changed) {
                if (!root.historyNavigating) {
                    const recent = root.historyPaths.slice(0, root.historyIndex + 1)
                    if (recent.length === 0 || recent[recent.length - 1] !== current) {
                        recent.push(current)
                        root.historyPaths = recent
                        root.historyIndex = recent.length - 1
                    }
                }
                root.creatingFolder = false
                root.selectedPath = ""
                root.selectedIsDir = false
                controller.picker.setPreviewPath("")
                if (root.mode === "file") {
                    if (fileFilterField.text.length > 0)
                        fileFilterField.text = ""
                    root.filterText = ""
                }
                Qt.callLater(function() {
                    if (!root.visible)
                        return
                    root.revealColumnsEnd()
                    if (root.selectedPath.length > 0) {
                        const entries = root.currentEntries()
                        const index = root.indexOfSelected(entries)
                        if (index >= 0)
                            root.ensureSelectionVisible(index)
                    }
                    root.focusDefault()
                })
            } else if (root.selectedPath.length > 0) {
                const entry = root.findEntryInCurrent(root.selectedPath)
                if (entry) {
                    root.selectedIsDir = entry.isDir === true
                    controller.picker.setPreviewPath(entry.isDir ? entry.path : "")
                } else {
                    root.selectedPath = ""
                    root.selectedIsDir = false
                    controller.picker.setPreviewPath("")
                }
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) {
            wheel.accepted = true
        }
        onClicked: root.focusDefault()
    }

    Shortcut {
        sequences: ["Ctrl+Return", "Ctrl+Enter"]
        enabled: root.visible && !root.creatingFolder && !root.editingPath
        onActivated: root.accept()
    }

    Shortcut {
        sequence: "Escape"
        enabled: root.visible
        onActivated: root.handleEscape()
    }

    Shortcut {
        sequences: ["Ctrl+L", "Alt+D"]
        enabled: root.visible && !root.creatingFolder && !root.editingPath
        onActivated: root.editPath()
    }

    Shortcut {
        sequence: "F5"
        enabled: root.visible && !root.editingPath
        onActivated: {
            root.lastClickPath = ""
            controller.picker.refresh()
            root.focusDefault()
        }
    }

    Rectangle {
        id: contentRoot
        anchors.fill: parent
        color: theme.background

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Path bar, like Folio's: breadcrumbs, path input on click of the
            // current folder, and back/forward at the right end.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: root.barHeight
                color: theme.background

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: theme.tint(theme.foreground, 0.12)
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Math.round(26 * root.layoutScale)
                    anchors.rightMargin: Math.round(14 * root.layoutScale)
                    spacing: 4

                    FindField {
                        id: pathField
                        objectName: "pathField"
                        visible: root.editingPath
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(Math.round(34 * root.layoutScale), 48)
                        Layout.alignment: Qt.AlignVCenter
                        placeholder: translator.t("picker.path_placeholder")
                        font.pixelSize: Math.round(14 * root.layoutScale)
                        Keys.onReturnPressed: root.submitTypedPath()
                        Keys.onEnterPressed: root.submitTypedPath()
                        onActiveFocusChanged: if (!activeFocus && root.editingPath) root.stopEditingPath(false)
                    }

                    Flickable {
                        id: crumbFlick
                        visible: !root.editingPath
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        contentWidth: Math.max(width, crumbsRow.width + 8)
                        contentHeight: height
                        function revealEnd() {
                            contentX = Math.max(0, contentWidth - width)
                        }
                        onContentWidthChanged: revealEnd()
                        onWidthChanged: revealEnd()

                        Row {
                            id: crumbsRow
                            x: 4
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 10

                            Repeater {
                                model: controller.picker.breadcrumbs

                                delegate: Row {
                                    id: crumbRow
                                    required property var modelData
                                    required property int index
                                    readonly property bool last: index === controller.picker.breadcrumbs.length - 1
                                    readonly property bool afterRoot: index === 1
                                            && controller.picker.breadcrumbs.length > 0
                                            && controller.picker.breadcrumbs[0].name === "/"
                                    spacing: 10

                                    Text {
                                        textFormat: Text.PlainText
                                        visible: index > 0 && !parent.afterRoot
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: "/"
                                        color: theme.secondaryForeground
                                        opacity: 0.35
                                        font.pixelSize: Math.round(14 * root.layoutScale)
                                    }

                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: modelData.name
                                        textFormat: Text.PlainText
                                        color: crumbRow.last || crumbMouse.containsMouse
                                               ? theme.brightForeground : theme.secondaryForeground
                                        font.pixelSize: Math.round(14 * root.layoutScale)
                                        font.weight: crumbRow.last ? Font.DemiBold : Font.Normal

                                        MouseArea {
                                            id: crumbMouse
                                            objectName: modelData.path === controller.picker.currentPath ? "currentCrumb" : ""
                                            anchors.fill: parent
                                            anchors.margins: -4
                                            hoverEnabled: true
                                            cursorShape: crumbRow.last ? Qt.IBeamCursor : Qt.PointingHandCursor
                                            onClicked: {
                                                if (crumbRow.last) {
                                                    root.editPath()
                                                } else {
                                                    root.navigateTo(modelData.path)
                                                    columnsFlick.forceActiveFocus()
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }

                    FindField {
                        id: fileFilterField
                        visible: root.mode === "file" && !root.editingPath
                        Layout.preferredWidth: Math.min(Math.round(230 * root.layoutScale),
                                                        Math.round(parent.width * 0.4))
                        Layout.preferredHeight: Math.min(Math.round(30 * root.layoutScale), 46)
                        Layout.alignment: Qt.AlignVCenter
                        placeholder: translator.t("picker.file_search")
                        onTextChanged: {
                            if (root.filterText !== text)
                                root.filterText = text
                        }
                        Keys.onPressed: function(event) {
                            const mods = event.modifiers
                            const command = mods & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)
                            if (event.key === Qt.Key_Up && (mods & Qt.AltModifier)) {
                                root.goUp()
                                event.accepted = true
                            } else if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
                                if (command)
                                    return
                                root.moveSelection(event.key === Qt.Key_Down ? 1 : -1)
                                event.accepted = true
                            } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                if (command)
                                    return
                                root.activateSelection()
                                event.accepted = true
                            }
                        }
                        onEmptyBackspacePressed: function(event) {
                            const mods = event.modifiers
                            const command = mods & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)
                            if (command)
                                return
                            root.goUp()
                            event.accepted = true
                        }
                    }

                    Row {
                        Layout.alignment: Qt.AlignVCenter
                        spacing: 12

                        FooterIconButton {
                            objectName: "pathBackButton"
                            iconName: "chevron-left"
                            iconColor: theme.secondaryForeground
                            opacity: enabled ? 0.9 : 0.3
                            enabled: root.historyIndex > 0
                            tooltip: translator.t("picker.back")
                            onClicked: {
                                root.stopEditingPath(false)
                                root.historyBack()
                                root.focusDefault()
                            }
                        }

                        FooterIconButton {
                            objectName: "pathForwardButton"
                            iconName: "chevron"
                            iconColor: theme.secondaryForeground
                            opacity: enabled ? 0.9 : 0.3
                            enabled: root.historyIndex >= 0
                                     && root.historyIndex < root.historyPaths.length - 1
                            tooltip: translator.t("picker.forward")
                            onClicked: {
                                root.stopEditingPath(false)
                                root.historyForward()
                                root.focusDefault()
                            }
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0

                // Places, like Folio's sidebar.
                Rectangle {
                    Layout.preferredWidth: root.sidebarWidth
                    Layout.fillHeight: true
                    color: theme.background

                    Rectangle {
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.right: parent.right
                        width: 1
                        color: theme.tint(theme.foreground, 0.12)
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.topMargin: 12
                        anchors.leftMargin: 8
                        anchors.rightMargin: 9
                        anchors.bottomMargin: 8
                        spacing: 2

                        Text {
                            Layout.fillWidth: true
                            Layout.leftMargin: 10
                            Layout.bottomMargin: 6
                            text: translator.t("picker.places")
                            textFormat: Text.PlainText
                            color: theme.secondaryForeground
                            opacity: 0.65
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            font.weight: Font.DemiBold
                        }

                        Repeater {
                            model: controller.picker.places

                            delegate: Rectangle {
                                id: placeItem
                                required property var modelData
                                readonly property bool active: controller.picker.currentPath === modelData.path

                                Layout.fillWidth: true
                                Layout.preferredHeight: Math.min(Math.round(34 * root.layoutScale), 44)
                                radius: Math.min(4, theme.radius)
                                color: placeItem.active ? theme.tint(theme.accent, 0.16)
                                     : placeMouse.containsMouse ? theme.tint(theme.foreground, 0.06)
                                     : "transparent"

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: 10
                                    anchors.rightMargin: 10
                                    spacing: 10

                                    LineIcon {
                                        Layout.preferredWidth: 16
                                        Layout.preferredHeight: 16
                                        name: modelData.iconName
                                        color: theme.accent
                                        opacity: placeItem.active ? 1 : 0.75
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        text: translator.t(modelData.labelKey)
                                        textFormat: Text.PlainText
                                        color: placeItem.active ? theme.brightForeground : theme.foreground
                                        font.pixelSize: theme.textSize
                                        elide: Text.ElideRight
                                    }
                                }

                                MouseArea {
                                    id: placeMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: {
                                        root.navigateTo(modelData.path)
                                        columnsFlick.forceActiveFocus()
                                    }
                                }
                            }
                        }

                        Item { Layout.fillHeight: true }
                    }
                }

                // Breadcrumb bar, Miller columns and inline actions.
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 0

                    Text {
                        visible: root.mode === "vault"
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        Layout.topMargin: 8
                        Layout.bottomMargin: 2
                        text: translator.t("picker.vault_hint")
                        textFormat: Text.PlainText
                        color: theme.secondaryForeground
                        opacity: 0.75
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        wrapMode: Text.Wrap
                    }

                    Text {
                        visible: root.errorText.length > 0 && !root.creatingFolder
                        Layout.fillWidth: true
                        Layout.leftMargin: 18
                        Layout.rightMargin: 18
                        Layout.topMargin: 8
                        text: root.errorText
                        textFormat: Text.PlainText
                        color: theme.red
                        font.pixelSize: theme.textSize
                        wrapMode: Text.Wrap
                    }

                    Flickable {
                        id: columnsFlick
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        focus: true
                        contentWidth: columnsRow.width
                        contentHeight: height
                        flickableDirection: Flickable.HorizontalFlick
                        boundsBehavior: Flickable.StopAtBounds

                        ScrollBar.horizontal: ThinScrollBar {
                            orientation: Qt.Horizontal
                            ratio: columnsFlick.visibleArea.widthRatio
                        }

                        onContentWidthChanged: if (root.visible) root.revealColumnsEnd()
                        onWidthChanged: if (root.visible) root.revealColumnsEnd()

                        Keys.onPressed: function(event) {
                            root.handleColumnsKey(event)
                        }

                        Row {
                            id: columnsRow
                            width: implicitWidth
                            height: columnsFlick.height
                            spacing: 0

                            Repeater {
                                id: columnsRepeater
                                model: controller.picker.columns

                                delegate: Item {
                                    id: columnRoot
                                    required property int index
                                    required property var modelData
                                    readonly property bool currentColumn: index === controller.picker.columns.length - 1
                                    readonly property string columnPath: modelData.path

                                    width: root.columnWidth
                                    height: columnsRow.height

                                    Rectangle {
                                        anchors.top: parent.top
                                        anchors.bottom: parent.bottom
                                        anchors.right: parent.right
                                        width: 1
                                        color: theme.tint(theme.foreground, 0.1)
                                    }

                                    MouseArea {
                                        anchors.fill: parent
                                        z: -1
                                        enabled: !columnRoot.currentColumn
                                        acceptedButtons: Qt.LeftButton
                                        onClicked: function(mouse) {
                                            const scenePos = mapToItem(null, mouse.x, mouse.y)
                                            if (root.resumeDoubleClick(scenePos))
                                                return
                                            root.navigateTo(columnRoot.columnPath, false)
                                        }
                                    }

                                    ListView {
                                        id: columnList
                                        anchors.fill: parent
                                        anchors.rightMargin: 1
                                        clip: true
                                        reuseItems: true
                                        acceptedButtons: Qt.NoButton
                                        boundsBehavior: Flickable.StopAtBounds
                                        model: root.filteredEntries(columnRoot.modelData.entries || [],
                                                                    columnRoot.currentColumn)

                                        ScrollBar.vertical: ThinScrollBar {
                                            ratio: columnList.visibleArea.heightRatio
                                        }

                                        delegate: Item {
                                            id: rowItem
                                            required property int index
                                            required property var modelData
                                            readonly property bool selected: columnRoot.currentColumn
                                                    ? root.selectedPath.length > 0
                                                      && root.selectedPath === rowItem.modelData.path
                                                    : columnRoot.modelData.selectedPath === rowItem.modelData.path

                                            width: columnList.width
                                            height: root.rowHeight

                                            Rectangle {
                                                anchors.fill: parent
                                                anchors.leftMargin: 4
                                                anchors.rightMargin: 4
                                                anchors.topMargin: 1
                                                anchors.bottomMargin: 1
                                                radius: Math.min(4, theme.radius)
                                                color: rowItem.selected ? theme.tint(theme.accent, 0.16)
                                                     : rowMouse.containsMouse ? theme.tint(theme.foreground, 0.055)
                                                     : "transparent"
                                            }

                                            RowLayout {
                                                anchors.fill: parent
                                                anchors.leftMargin: 12
                                                anchors.rightMargin: 10
                                                spacing: 9

                                                LineIcon {
                                                    Layout.preferredWidth: 16
                                                    Layout.preferredHeight: 16
                                                    name: rowItem.modelData.isDir ? "folder" : "file"
                                                    color: rowItem.modelData.isDir ? theme.accent : theme.secondaryForeground
                                                    opacity: rowItem.modelData.isDir
                                                             ? (rowItem.selected ? 1 : 0.85) : 0.7
                                                }

                                                Text {
                                                    Layout.fillWidth: true
                                                    Layout.minimumWidth: 60
                                                    text: rowItem.modelData.name
                                                    textFormat: Text.PlainText
                                                    color: rowItem.selected ? theme.brightForeground : theme.foreground
                                                    font.pixelSize: theme.textSize
                                                    elide: Text.ElideMiddle
                                                }

                                                LineIcon {
                                                    visible: rowItem.modelData.isDir
                                                    Layout.preferredWidth: 12
                                                    Layout.preferredHeight: 12
                                                    name: "chevron"
                                                    color: theme.secondaryForeground
                                                    opacity: 0.45
                                                }
                                            }

                                            MouseArea {
                                                id: rowMouse
                                                anchors.fill: parent
                                                hoverEnabled: true
                                                onClicked: function(mouse) {
                                                    root.clickColumnEntry(columnRoot.columnPath,
                                                                          rowItem.modelData,
                                                                          columnRoot.currentColumn,
                                                                          mapToItem(null, mouse.x, mouse.y))
                                                }
                                                onDoubleClicked: function(mouse) {
                                                    root.doubleClickColumnEntry(rowItem.modelData,
                                                                                mapToItem(null, mouse.x, mouse.y))
                                                }
                                            }
                                        }
                                    }

                                    Text {
                                        visible: columnList.count === 0
                                        anchors.centerIn: parent
                                        width: parent.width - 24
                                        text: root.emptyText(columnRoot.currentColumn)
                                        textFormat: Text.PlainText
                                        horizontalAlignment: Text.AlignHCenter
                                        wrapMode: Text.Wrap
                                        color: theme.secondaryForeground
                                        opacity: 0.65
                                        font.pixelSize: theme.textSize
                                    }

                                    function ensureVisible(idx) {
                                        if (idx >= 0 && idx < columnList.count)
                                            columnList.positionViewAtIndex(idx, ListView.Contain)
                                    }
                                }
                            }

                            // The selected folder's contents, as in Folio's
                            // right-hand column.
                            Item {
                                id: previewColumn
                                readonly property bool previewHasError:
                                    (controller.picker.previewErrorKey || "").length > 0
                                visible: root.hasPreview
                                width: root.hasPreview ? root.columnWidth : 0
                                height: columnsRow.height
                                clip: true

                                Rectangle {
                                    anchors.top: parent.top
                                    anchors.bottom: parent.bottom
                                    anchors.right: parent.right
                                    width: 1
                                    color: theme.tint(theme.foreground, 0.1)
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    z: -1
                                    enabled: root.hasPreview
                                    acceptedButtons: Qt.LeftButton
                                    onClicked: function(mouse) {
                                        const scenePos = mapToItem(null, mouse.x, mouse.y)
                                        if (root.resumeDoubleClick(scenePos))
                                            return
                                        const folder = controller.picker.previewPath.length > 0
                                                ? controller.picker.previewPath
                                                : root.selectedPath
                                        root.navigateTo(folder, false)
                                    }
                                }

                                ListView {
                                    id: previewList
                                    anchors.fill: parent
                                    anchors.rightMargin: 1
                                    clip: true
                                    reuseItems: true
                                    acceptedButtons: Qt.NoButton
                                    boundsBehavior: Flickable.StopAtBounds
                                    model: root.hasPreview
                                           ? root.filteredEntries(controller.picker.previewEntries || [], false)
                                           : []

                                    ScrollBar.vertical: ThinScrollBar {
                                        ratio: previewList.visibleArea.heightRatio
                                    }

                                    delegate: Item {
                                        id: previewRow
                                        required property int index
                                        required property var modelData

                                        width: previewList.width
                                        height: root.rowHeight

                                        Rectangle {
                                            anchors.fill: parent
                                            anchors.leftMargin: 4
                                            anchors.rightMargin: 4
                                            anchors.topMargin: 1
                                            anchors.bottomMargin: 1
                                            radius: Math.min(4, theme.radius)
                                            color: previewMouse.containsMouse
                                                   ? theme.tint(theme.foreground, 0.055)
                                                   : "transparent"
                                        }

                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: 12
                                            anchors.rightMargin: 10
                                            spacing: 9

                                            LineIcon {
                                                Layout.preferredWidth: 16
                                                Layout.preferredHeight: 16
                                                name: previewRow.modelData.isDir ? "folder" : "file"
                                                color: previewRow.modelData.isDir ? theme.accent : theme.secondaryForeground
                                                opacity: previewRow.modelData.isDir ? 0.85 : 0.7
                                            }

                                            Text {
                                                Layout.fillWidth: true
                                                Layout.minimumWidth: 60
                                                text: previewRow.modelData.name
                                                textFormat: Text.PlainText
                                                color: theme.foreground
                                                font.pixelSize: theme.textSize
                                                elide: Text.ElideMiddle
                                            }

                                            LineIcon {
                                                visible: previewRow.modelData.isDir
                                                Layout.preferredWidth: 12
                                                Layout.preferredHeight: 12
                                                name: "chevron"
                                                color: theme.secondaryForeground
                                                opacity: 0.45
                                            }
                                        }

                                        MouseArea {
                                            id: previewMouse
                                            anchors.fill: parent
                                            hoverEnabled: true
                                            onClicked: function(mouse) {
                                                const folder = controller.picker.previewPath.length > 0
                                                        ? controller.picker.previewPath
                                                        : root.selectedPath
                                                root.clickColumnEntry(folder,
                                                                      previewRow.modelData,
                                                                      false,
                                                                      mapToItem(null, mouse.x, mouse.y))
                                            }
                                            onDoubleClicked: function(mouse) {
                                                root.doubleClickColumnEntry(previewRow.modelData,
                                                                            mapToItem(null, mouse.x, mouse.y))
                                            }
                                        }
                                    }
                                }

                                Text {
                                    visible: previewList.count === 0
                                    anchors.centerIn: parent
                                    width: parent.width - 24
                                    text: previewColumn.previewHasError
                                          ? translator.t(controller.picker.previewErrorKey)
                                          : root.emptyText(false)
                                    textFormat: Text.PlainText
                                    horizontalAlignment: Text.AlignHCenter
                                    wrapMode: Text.Wrap
                                    color: previewColumn.previewHasError
                                           ? theme.red : theme.secondaryForeground
                                    opacity: previewColumn.previewHasError ? 1 : 0.65
                                    font.pixelSize: theme.textSize
                                }
                            }
                        }
                    }
                }
            }

            // Bottom answer bar, like Folio's chooser.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: root.answerHeight
                color: theme.background

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    height: 1
                    color: theme.tint(theme.foreground, 0.12)
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: root.compact ? 10 : 18
                    anchors.rightMargin: root.compact ? 10 : 16
                    spacing: root.compact ? 6 : 10

                    DialogButton {
                        text: translator.t("picker.new_folder")
                        enabled: !root.creatingFolder
                        leftPadding: root.compact ? 10 : 16
                        rightPadding: root.compact ? 10 : 16
                        onClicked: root.openNewFolderRow()
                    }

                    Text {
                        visible: !root.compact
                        Layout.fillWidth: true
                        text: root.mode === "file"
                              ? translator.t("picker.hint")
                              : (controller.picker.currentPath.length > 0 ? controller.picker.currentPath : "")
                        textFormat: Text.PlainText
                        color: theme.secondaryForeground
                        opacity: 0.42
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        elide: Text.ElideMiddle
                    }

                    DialogButton {
                        text: translator.t("dialog.cancel")
                        leftPadding: root.compact ? 10 : 16
                        rightPadding: root.compact ? 10 : 16
                        onClicked: root.cancel()
                    }

                    DialogButton {
                        primary: true
                        text: root.confirmText.length > 0 ? root.confirmText
                                                          : translator.t("dialog.open")
                        leftPadding: root.compact ? 10 : 16
                        rightPadding: root.compact ? 10 : 16
                        enabled: root.mode !== "file"
                                 || root.selectedPath.length > 0
                        onClicked: root.accept()
                    }
                }
            }
        }
    }

    Rectangle {
        id: newFolderOverlay
        objectName: "newFolderOverlay"
        anchors.fill: parent
        z: 900
        visible: root.creatingFolder
        color: theme.tint(Qt.black, 0.55)

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onWheel: function(wheel) {
                wheel.accepted = true
            }
            onClicked: root.focusDefault()
        }

        DialogBackground {
            width: Math.min(parent.width - 48, 460)
            height: newFolderColumn.implicitHeight + 44
            anchors.centerIn: parent

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.AllButtons
                onWheel: function(wheel) {
                    wheel.accepted = true
                }
                onClicked: root.focusDefault()
            }

            ColumnLayout {
                id: newFolderColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 22
                spacing: 12

                Text {
                    Layout.fillWidth: true
                    text: translator.t("picker.new_folder")
                    textFormat: Text.PlainText
                    color: theme.brightForeground
                    font.pixelSize: Math.round(theme.textSize * 1.333)
                    font.weight: Font.Bold
                    wrapMode: Text.WordWrap
                }

                FindField {
                    id: newFolderField
                    objectName: "newFolderField"
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(36, Math.round(theme.textSize * 2.7))
                    placeholder: translator.t("picker.new_folder_placeholder")
                    Keys.onReturnPressed: root.createFolder(newFolderField.text)
                    Keys.onEnterPressed: root.createFolder(newFolderField.text)
                }

                Text {
                    Layout.fillWidth: true
                    visible: root.errorText.length > 0
                    text: root.errorText
                    textFormat: Text.PlainText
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
                        onClicked: root.cancelCreating()
                    }

                    DialogButton {
                        primary: true
                        text: translator.t("picker.new_folder")
                        onClicked: root.createFolder(newFolderField.text)
                    }
                }
            }
        }
    }
}
