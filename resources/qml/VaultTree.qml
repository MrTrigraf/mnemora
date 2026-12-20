import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The files of the vault, beside the text, laid out like Plain's Sidebar.
FocusScope {
    id: root

    property bool blocked: false
    property real preferredWidth: Math.round(theme.textSize * 19.33)
    property string dragRelPath: ""
    property string dragName: ""
    property bool dragFolder: false
    property real dragX: 0
    property real dragY: 0
    property real dragSceneX: 0
    property real dragSceneY: 0
    property bool dragging: false
    property string dropTargetRel: ""
    property string dragExpandPending: ""
    property bool typingJump: false
    property string typed: ""
    property string currentPath: ""
    property int mode: 0
    property int notesRevision: controller.notes.revision
    property var backlinksEntries: []
    property var tagsEntries: []
    property var tagMatchesEntries: []
    property string selectedTag: ""

    readonly property var vault: controller.vault
    readonly property int rowInset: 6
    readonly property bool treeFocused: mode === 0 && list.activeFocus
    readonly property string openRelPath: controller.imageViewerOpen && controller.vaultOpen
                                      ? controller.imageViewerSubtitle
                                      : (controller.document && controller.document.filePath.length > 0
                                         ? vault.relativePath(controller.document.filePath) : "")

    signal backRequested()
    signal nameDialogRequested(string mode, string targetRel, string initialText)
    signal moveDialogRequested(string targetRel)
    signal templateDialogRequested(string parentRel)
    signal iconDialogRequested(string relPath, bool isDir)
    signal imageDroppedOutside(string relPath, real sceneX, real sceneY)
    signal hideRequested()
    signal done()

    function isImagePath(relPath) {
        return /\.(png|jpe?g|webp|gif|bmp|svg|tiff?|tga|ico)$/i.test(String(relPath))
    }

    function takeFocus() {
        if (mode === 0) {
            if (list.currentIndex < 0 && list.count > 0)
                list.currentIndex = 0
            list.forceActiveFocus()
        } else if (mode === 1) {
            backlinksList.forceActiveFocus()
        } else {
            tagsList.forceActiveFocus()
        }
    }

    function setMode(newMode) {
        root.mode = newMode
        if (newMode === 1)
            root.refreshBacklinks()
        else if (newMode === 2)
            root.refreshTags()
    }

    function refreshBacklinks() {
        backlinksEntries = controller.notes.backlinksForPath(controller.document ? controller.document.filePath : "")
    }

    function refreshTags() {
        tagsEntries = controller.notes.tags()
        if (selectedTag.length > 0) {
            tagMatchesEntries = controller.notes.tagMatches(selectedTag)
            let found = false
            for (let i = 0; i < tagsEntries.length; ++i) {
                if (tagsEntries[i].canonical === selectedTag.toLowerCase())
                    found = true
            }
            if (!found)
                selectedTag = ""
        }
    }

    function chooseTag(tag) {
        selectedTag = tag
        tagMatchesEntries = controller.notes.tagMatches(tag)
        takeFocus()
    }

    function clearTag() {
        selectedTag = ""
        tagMatchesEntries = []
        takeFocus()
    }

    function renameSelected() {
        if (vault.selectedRelPath.length > 0)
            root.nameDialogRequested("rename", vault.selectedRelPath, vault.selectedName)
    }

    function deleteSelected() {
        if (vault.selectedRelPath.length > 0)
            vault.removeItem(vault.selectedRelPath)
    }

    function copySelected() {
        if (vault.selectedRelPath.length > 0)
            vault.copyItem(vault.selectedRelPath)
    }

    function cutSelected() {
        if (vault.selectedRelPath.length > 0)
            vault.cutItem(vault.selectedRelPath)
    }

    function pasteSelectedTarget() {
        vault.pasteInto(vault.targetDir())
    }

    function targetDirAtListPoint(ax, ay) {
        var cp = list.contentItem.mapFromItem(listArea, ax, ay)
        var item = list.contentItem.childAt(cp.x, cp.y)
        if (!item || item.itemRelPath === undefined)
            return ""
        if (item.itemIsDir)
            return item.itemRelPath
        return vault.parentRel(item.itemRelPath)
    }

    function targetDirAtAreaPoint(ax, ay) {
        return targetDirAtListPoint(ax, ay)
    }

    function cancelDrag() {
        root.dragging = false
        root.dragRelPath = ""
        root.dragName = ""
        root.dragFolder = false
        root.dropTargetRel = ""
        root.dragExpandPending = ""
        dragExpandTimer.stop()
    }

    function finishDrag(ax, ay) {
        var sourceRel = root.dragRelPath
        var inside = ax >= 0 && ay >= 0 && ax <= listArea.width && ay <= listArea.height
        var target = inside ? root.targetDirAtListPoint(ax, ay) : ""
        root.cancelDrag()
        if (sourceRel.length > 0 && inside) {
            var parent = vault.parentRel(sourceRel)
            if (target !== parent)
                vault.moveItem(sourceRel, target)
        }
    }

    function updateDragTarget(target) {
        if (target === root.dropTargetRel)
            return
        root.dropTargetRel = target
        root.dragExpandPending = target
        if (target.length > 0)
            dragExpandTimer.restart()
        else
            dragExpandTimer.stop()
    }

    function activateRow(row) {
        if (row < 0)
            return
        list.currentIndex = row
        const rel = vault.tree.relPathAt(row)
        if (rel.length === 0)
            return
        vault.selectItem(rel)
        root.currentPath = rel
        if (vault.isDir(rel)) {
            vault.toggleDir(rel)
            list.forceActiveFocus()
        } else if (controller.openVaultFile(rel) === 0) {
            root.done()
        }
    }

    function jumpTo(text) {
        const lower = text.toLowerCase()
        root.typed = root.typed === lower ? lower : root.typed + lower
        typingPause.restart()
        const start = root.typed.length === 1 ? list.currentIndex + 1 : Math.max(0, list.currentIndex)
        for (let i = 0; i < list.count; ++i) {
            const index = (start + i) % list.count
            if (vault.tree.nameAt(index).toLowerCase().startsWith(root.typed)) {
                list.currentIndex = index
                list.positionViewAtIndex(index, ListView.Contain)
                vault.selectItem(vault.tree.relPathAt(index))
                return
            }
        }
    }

    Component.onCompleted: {
        var saved = settings.sidebarWidth
        if (saved >= 140 && saved <= 800)
            preferredWidth = saved
        if (root.mode === 1)
            refreshBacklinks()
        else if (root.mode === 2)
            refreshTags()
    }

    onVisibleChanged: if (!visible) root.cancelDrag()

    Timer {
        id: dragExpandTimer
        interval: 500
        repeat: false
        onTriggered: {
            var target = root.dragExpandPending
            root.dragExpandPending = ""
            if (root.dragging && target.length > 0 && target === root.dropTargetRel
                    && !vault.isExpanded(target))
                vault.toggleDir(target)
        }
    }

    Timer {
        id: typingPause
        interval: 800
        onTriggered: root.typed = ""
    }

    Keys.onEscapePressed: function(event) {
        if (root.dragging) {
            root.cancelDrag()
            event.accepted = true
        }
    }

    Shortcut {
        sequence: "F2"
        enabled: root.treeFocused && !root.blocked && vault.selectedRelPath.length > 0
        onActivated: root.renameSelected()
    }

    Shortcut {
        sequence: "Delete"
        enabled: root.treeFocused && !root.blocked && vault.selectedRelPath.length > 0
        onActivated: root.deleteSelected()
    }

    Shortcut {
        sequence: "Ctrl+C"
        enabled: root.treeFocused && !root.blocked && vault.selectedRelPath.length > 0
        onActivated: root.copySelected()
    }

    Shortcut {
        sequence: "Ctrl+X"
        enabled: root.treeFocused && !root.blocked && vault.selectedRelPath.length > 0
        onActivated: root.cutSelected()
    }

    Shortcut {
        sequence: "Ctrl+V"
        enabled: root.treeFocused && !root.blocked && (vault.hasClipboard || vault.clipboardHasImage)
        onActivated: root.pasteSelectedTarget()
    }

    Shortcut {
        sequence: "Ctrl+H"
        enabled: vault.open && root.treeFocused && !root.blocked
        onActivated: vault.toggleHidden()
    }

    Shortcut {
        sequence: "F5"
        enabled: vault.open && !root.blocked
        onActivated: vault.refresh()
    }

    Connections {
        target: vault
        function onSelectionChanged() {
            const row = vault.selectedRelPath.length > 0 ? vault.tree.rowOfRelPath(vault.selectedRelPath) : -1
            if (row >= 0) {
                list.currentIndex = row
                root.currentPath = vault.selectedRelPath
            } else if (vault.selectedRelPath.length === 0) {
                list.currentIndex = -1
                root.currentPath = ""
            }
        }
    }

    Connections {
        target: controller.notes
        function onChanged() {
            root.notesRevision = controller.notes.revision
            if (root.mode === 1)
                root.refreshBacklinks()
            else if (root.mode === 2)
                root.refreshTags()
        }
    }

    Connections {
        target: controller
        function onDocumentChanged() {
            if (root.mode === 1)
                root.refreshBacklinks()
        }
    }

    Rectangle {
        anchors.fill: parent
        color: theme.darkBackground
        z: -1
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            id: listArea
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            MouseArea {
                visible: root.mode === 0
                anchors.fill: parent
                acceptedButtons: Qt.RightButton
                onPressed: function(mouse) {
                    root.forceActiveFocus()
                    contextMenu.isRoot = true
                    contextMenu.targetRel = ""
                    contextMenu.targetIsDir = true
                    contextMenu.openAt(listArea, mouse.x, mouse.y)
                }
            }

            ListView {
                id: list
                objectName: "vaultFileList"
                visible: root.mode === 0
                anchors.fill: parent
                topMargin: 13
                bottomMargin: 8
                clip: true
                model: vault.tree
                currentIndex: -1
                keyNavigationEnabled: true
                boundsBehavior: Flickable.StopAtBounds
                highlightFollowsCurrentItem: false
                highlightMoveDuration: 0
                highlightResizeDuration: 0
                focus: true

                ScrollBar.vertical: ThinScrollBar { id: listBar; ratio: list.visibleArea.heightRatio }

                Keys.onPressed: function(event) {
                    const row = list.currentIndex
                    if (event.key === Qt.Key_Right) {
                        const rel = vault.tree.relPathAt(row)
                        if (rel.length > 0 && vault.isDir(rel) && !vault.isExpanded(rel))
                            vault.toggleDir(rel)
                        else if (rel.length > 0 && vault.isExpanded(rel) && row + 1 < list.count)
                            list.currentIndex = row + 1
                    } else if (event.key === Qt.Key_Left) {
                        const rel = vault.tree.relPathAt(row)
                        if (rel.length > 0 && vault.isExpanded(rel))
                            vault.toggleDir(rel)
                        else if (rel.length > 0) {
                            const parent = vault.parentRel(rel)
                            const pRow = vault.tree.rowOfRelPath(parent)
                            if (pRow >= 0)
                                list.currentIndex = pRow
                        }
                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        if (row >= 0)
                            root.activateRow(row)
                    } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                        if (list.count > 0) {
                            const next = event.key === Qt.Key_Up
                                    ? Math.max(0, row - 1)
                                    : Math.min(list.count - 1, row + 1)
                            list.currentIndex = next
                            list.positionViewAtIndex(next, ListView.Contain)
                        }
                    } else if (event.key === Qt.Key_Home) {
                        if (list.count > 0)
                            list.currentIndex = 0
                    } else if (event.key === Qt.Key_End) {
                        if (list.count > 0)
                            list.currentIndex = list.count - 1
                    } else if (/^[^\x00-\x20\x7f]+$/.test(event.text)
                               && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier))) {
                        root.jumpTo(event.text)
                    } else if (event.key === Qt.Key_Escape) {
                        root.done()
                    } else {
                        return
                    }
                    if (list.currentIndex >= 0 && row !== list.currentIndex)
                        vault.selectItem(vault.tree.relPathAt(list.currentIndex))
                    event.accepted = true
                }

                delegate: Item {
                    id: rowDelegate

                    required property int index
                    required property string name
                    required property string relPath
                    required property bool isDir
                    required property int depth
                    required property bool expanded
                    required property bool selected
                    required property bool cut

                    property string itemRelPath: relPath
                    property bool itemIsDir: isDir
                    property bool dropHover: root.dragging && isDir && root.dropTargetRel === relPath

                    readonly property bool open: !isDir && relPath === root.openRelPath
                    readonly property bool isCurrent: index === list.currentIndex && list.activeFocus
                    readonly property color ink: open ? theme.brightForeground : theme.foreground

                    width: list.width - (listBar.visible ? listBar.width - listBar.leftPadding : 0)
                    height: Math.round(theme.textSize * 2)

                    Rectangle {
                        id: rowColor
                        anchors.fill: parent
                        anchors.leftMargin: root.rowInset
                        anchors.rightMargin: root.rowInset
                        radius: Math.min(3, theme.radius)
                        border.width: isCurrent ? 1 : 0
                        border.color: theme.accent
                        color: dropHover ? theme.tint(theme.accent, 0.3)
                             : open ? theme.tint(theme.accent, 0.22)
                             : isCurrent ? theme.tint(theme.foreground, 0.08)
                             : hover.containsMouse ? theme.tint(theme.foreground, 0.04)
                             : "transparent"
                    }

                    Rectangle {
                        visible: rowDelegate.open
                        anchors.left: rowColor.left
                        width: 2
                        height: parent.height
                        color: theme.accent
                    }

                    Row {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.leftMargin: root.rowInset + 6 + rowDelegate.depth * 16
                        anchors.rightMargin: root.rowInset + 6
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 0

                        Item {
                            width: 16
                            height: 16

                            LineIcon {
                                visible: rowDelegate.isDir
                                anchors.centerIn: parent
                                width: 14
                                height: 14
                                name: "chevron"
                                color: theme.secondaryForeground
                                rotation: rowDelegate.expanded ? 90 : 0
                            }
                        }

                        Item { width: 2; height: 1 }

                        LineIcon {
                            width: 15
                            height: 15
                            anchors.verticalCenter: parent.verticalCenter
                            name: {
                                root.notesRevision
                                return controller.notes.iconNameForPath(rowDelegate.relPath, rowDelegate.isDir)
                            }
                            color: rowDelegate.open ? theme.accent : theme.secondaryForeground
                            opacity: rowDelegate.open ? 1 : rowDelegate.name.startsWith(".") ? 0.5 : 0.8
                        }

                        Item { width: 7; height: 1 }

                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - 40
                            text: rowDelegate.name
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            color: rowDelegate.ink
                            font.pixelSize: theme.textSize
                            opacity: rowDelegate.open ? 1 : rowDelegate.name.startsWith(".") ? 0.55 : 0.85
                        }
                    }

                    MouseArea {
                        id: hover
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        hoverEnabled: true
                        preventStealing: true

                        property bool pressedLeft: false
                        property bool moved: false
                        property real pressX: 0
                        property real pressY: 0

                        onPressed: function(mouse) {
                            list.forceActiveFocus()
                            list.currentIndex = rowDelegate.index
                            vault.selectItem(rowDelegate.relPath)
                            root.currentPath = rowDelegate.relPath
                            if (mouse.button === Qt.RightButton) {
                                const at = rowDelegate.mapToItem(listArea, mouse.x, mouse.y)
                                contextMenu.isRoot = false
                                contextMenu.targetRel = rowDelegate.relPath
                                contextMenu.targetIsDir = rowDelegate.isDir
                                contextMenu.openAt(listArea, at.x, at.y)
                                return
                            }
                            pressedLeft = true
                            moved = false
                            pressX = mouse.x
                            pressY = mouse.y
                        }

                        onPositionChanged: function(mouse) {
                            if (!pressedLeft)
                                return
                            if (!moved && (Math.abs(mouse.x - pressX) > 6 || Math.abs(mouse.y - pressY) > 6)) {
                                moved = true
                                root.dragging = true
                                root.dragRelPath = rowDelegate.relPath
                                root.dragName = rowDelegate.name
                                root.dragFolder = rowDelegate.isDir
                            }
                            if (moved) {
                                var p = mapToItem(listArea, mouse.x, mouse.y)
                                var scene = mapToItem(null, mouse.x, mouse.y)
                                root.dragX = p.x
                                root.dragY = p.y
                                root.dragSceneX = scene.x
                                root.dragSceneY = scene.y
                                root.updateDragTarget(root.targetDirAtListPoint(p.x, p.y))
                            }
                        }

                        onReleased: function(mouse) {
                            if (!pressedLeft)
                                return
                            pressedLeft = false
                            if (moved) {
                                var p = mapToItem(listArea, mouse.x, mouse.y)
                                var inside = p.x >= 0 && p.y >= 0
                                        && p.x <= listArea.width && p.y <= listArea.height
                                if (!inside && root.isImagePath(rowDelegate.relPath)) {
                                    var scene = mapToItem(null, mouse.x, mouse.y)
                                    root.imageDroppedOutside(rowDelegate.relPath, scene.x, scene.y)
                                }
                                root.finishDrag(p.x, p.y)
                            } else if (mouse.button === Qt.LeftButton) {
                                root.activateRow(rowDelegate.index)
                            }
                        }

                        onCanceled: {
                            pressedLeft = false
                            root.cancelDrag()
                        }
                    }
                }
            }

            Text {
                textFormat: Text.PlainText
                visible: root.mode === 0 && list.count === 0
                anchors.centerIn: parent
                text: translator.t("vault.empty")
                color: theme.secondaryForeground
                opacity: 0.7
                font.pixelSize: theme.textSize
            }

            Item {
                id: backlinksPanel
                visible: root.mode === 1
                anchors.fill: parent

                Text {
                    textFormat: Text.PlainText
                    id: backlinksTitle
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 20
                    anchors.topMargin: 12
                    text: translator.t("sidebar.backlinks")
                    color: theme.secondaryForeground
                    font.pixelSize: theme.textSize
                    elide: Text.ElideRight
                }

                ListView {
                    id: backlinksList
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: backlinksTitle.bottom
                    anchors.bottom: parent.bottom
                    anchors.topMargin: 8
                    anchors.bottomMargin: 8
                    clip: true
                    model: root.backlinksEntries
                    boundsBehavior: Flickable.StopAtBounds
                    focus: true

                    ScrollBar.vertical: ThinScrollBar {
                        ratio: backlinksList.visibleArea.heightRatio
                    }

                    Keys.onEscapePressed: root.mode = 0

                    delegate: Rectangle {
                        width: backlinksList.width - (root.rowInset * 2)
                        x: root.rowInset
                        height: Math.round(theme.textSize * 3.4)
                        radius: Math.min(3, theme.radius)
                        color: entryMouse.containsMouse ? theme.tint(theme.foreground, 0.04) : "transparent"

                        MouseArea {
                            id: entryMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: controller.openVaultFileAtLine(modelData.relPath, modelData.line - 1)
                        }

                        Column {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 1

                            Text {
                                textFormat: Text.PlainText
                                width: parent.width
                                text: modelData.name + " : " + modelData.line
                                color: theme.foreground
                                font.pixelSize: theme.textSize
                                elide: Text.ElideRight
                            }

                            Text {
                                textFormat: Text.PlainText
                                width: parent.width
                                text: modelData.path + "  " + modelData.snippet
                                color: theme.secondaryForeground
                                opacity: 0.7
                                font.pixelSize: theme.textSize
                                elide: Text.ElideRight
                            }
                        }
                    }
                }

                Text {
                    textFormat: Text.PlainText
                    visible: root.backlinksEntries.length === 0
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 32, 240)
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: controller.document && controller.document.filePath.length > 0
                          ? translator.t("sidebar.backlinks_empty")
                          : translator.t("sidebar.open_note")
                    color: theme.secondaryForeground
                    opacity: 0.7
                    font.pixelSize: theme.textSize
                }
            }

            Item {
                id: tagsPanel
                visible: root.mode === 2
                anchors.fill: parent

                Rectangle {
                    id: tagsHeader
                    visible: root.selectedTag.length > 0
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.topMargin: 6
                    height: Math.round(theme.textSize * 2)

                    MouseArea {
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: root.clearTag()
                    }

                    Row {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        anchors.leftMargin: 20
                        spacing: 6

                        LineIcon {
                            width: 13
                            height: 13
                            name: "chevron"
                            color: theme.secondaryForeground
                            rotation: 180
                        }

                        Text {
                            textFormat: Text.PlainText
                            text: root.selectedTag
                            color: theme.foreground
                            font.pixelSize: theme.textSize
                        }
                    }
                }

                Text {
                    textFormat: Text.PlainText
                    id: tagsTitle
                    visible: root.selectedTag.length === 0
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.leftMargin: 20
                    anchors.topMargin: 12
                    text: translator.t("sidebar.tags")
                    color: theme.secondaryForeground
                    font.pixelSize: theme.textSize
                }

                ListView {
                    id: tagsList
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: root.selectedTag.length > 0 ? tagsHeader.bottom : tagsTitle.bottom
                    anchors.bottom: parent.bottom
                    anchors.topMargin: 8
                    anchors.bottomMargin: 8
                    clip: true
                    model: root.selectedTag.length > 0 ? root.tagMatchesEntries : root.tagsEntries
                    boundsBehavior: Flickable.StopAtBounds
                    focus: true

                    ScrollBar.vertical: ThinScrollBar {
                        ratio: tagsList.visibleArea.heightRatio
                    }

                    Keys.onEscapePressed: {
                        if (root.selectedTag.length > 0)
                            root.clearTag()
                        else
                            root.mode = 0
                    }

                    delegate: Rectangle {
                        width: tagsList.width - (root.rowInset * 2)
                        x: root.rowInset
                        height: root.selectedTag.length > 0
                                ? Math.round(theme.textSize * 3.4)
                                : Math.round(theme.textSize * 2)
                        radius: Math.min(3, theme.radius)
                        color: tagMouse.containsMouse ? theme.tint(theme.foreground, 0.04) : "transparent"

                        MouseArea {
                            id: tagMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: {
                                if (root.selectedTag.length > 0)
                                    controller.openVaultFileAtLine(modelData.relPath, modelData.line - 1)
                                else
                                    root.chooseTag(modelData.tag)
                            }
                        }

                        Row {
                            visible: root.selectedTag.length === 0
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6

                            Text {
                                textFormat: Text.PlainText
                                width: parent.width - countLabel.width
                                text: "#" + modelData.tag
                                color: theme.foreground
                                font.pixelSize: theme.textSize
                                elide: Text.ElideRight
                            }

                            Text {
                                textFormat: Text.PlainText
                                id: countLabel
                                text: String(modelData.count)
                                color: theme.secondaryForeground
                                opacity: 0.55
                                font.pixelSize: theme.textSize
                            }
                        }

                        Column {
                            visible: root.selectedTag.length > 0
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.leftMargin: 6
                            anchors.rightMargin: 6
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 1

                            Text {
                                textFormat: Text.PlainText
                                width: parent.width
                                text: modelData.name + " : " + modelData.line
                                color: theme.foreground
                                font.pixelSize: theme.textSize
                                elide: Text.ElideRight
                            }

                            Text {
                                textFormat: Text.PlainText
                                width: parent.width
                                text: modelData.path + "  " + modelData.snippet
                                color: theme.secondaryForeground
                                opacity: 0.7
                                font.pixelSize: theme.textSize
                                elide: Text.ElideRight
                            }
                        }
                    }
                }

                Text {
                    textFormat: Text.PlainText
                    visible: root.selectedTag.length === 0
                             ? root.tagsEntries.length === 0 : root.tagMatchesEntries.length === 0
                    anchors.centerIn: parent
                    width: Math.min(parent.width - 32, 240)
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: root.selectedTag.length === 0
                          ? translator.t("sidebar.tags_empty")
                          : translator.t("sidebar.tag_matches_empty")
                    color: theme.secondaryForeground
                    opacity: 0.7
                    font.pixelSize: theme.textSize
                }
            }

            DropArea {
                id: externalDrop
                visible: root.mode === 0
                anchors.fill: parent

                onDropped: function(drop) {
                    if (!drop.hasUrls) {
                        drop.accepted = false
                        return
                    }
                    var target = root.targetDirAtAreaPoint(drop.x, drop.y)
                    vault.importUrls(drop.urls, target)
                    drop.accept(Qt.CopyAction)
                }
            }

            MouseArea {
                visible: root.dragging && root.mode === 0
                anchors.fill: parent
                z: 40
                acceptedButtons: Qt.LeftButton

                onPositionChanged: function(mouse) {
                    var scene = mapToItem(null, mouse.x, mouse.y)
                    root.dragX = mouse.x
                    root.dragY = mouse.y
                    root.dragSceneX = scene.x
                    root.dragSceneY = scene.y
                    root.updateDragTarget(root.targetDirAtListPoint(mouse.x, mouse.y))
                }

                onReleased: function(mouse) {
                    root.finishDrag(mouse.x, mouse.y)
                }

                onCanceled: root.cancelDrag()
            }
        }

        Item {
            Layout.fillWidth: true
            implicitHeight: 32

            Row {
                anchors.left: parent.left
                anchors.leftMargin: 14
                anchors.verticalCenter: parent.verticalCenter
                spacing: 10

                FooterIconButton {
                    iconName: "file"
                    iconColor: root.mode === 0 ? theme.accent : theme.secondaryForeground
                    opacity: root.mode === 0 ? 0.9 : 0.55
                    tooltip: translator.t("sidebar.files")
                    onClicked: root.setMode(0)
                }

                FooterIconButton {
                    iconName: "link"
                    iconColor: root.mode === 1 ? theme.accent : theme.secondaryForeground
                    opacity: root.mode === 1 ? 0.9 : 0.55
                    tooltip: translator.t("sidebar.backlinks_tooltip")
                    onClicked: root.setMode(1)
                }

                FooterIconButton {
                    iconName: "tag"
                    iconColor: root.mode === 2 ? theme.accent : theme.secondaryForeground
                    opacity: root.mode === 2 ? 0.9 : 0.55
                    tooltip: translator.t("sidebar.tags_tooltip")
                    onClicked: root.setMode(2)
                }
            }

        }
    }

    Rectangle {
        anchors.right: parent.right
        width: 1
        height: parent.height
        visible: root.visible
        color: theme.tint(theme.foreground, 0.08)
    }

    MouseArea {
        anchors.right: parent.right
        anchors.rightMargin: -3
        width: 7
        height: parent.height
        visible: root.visible
        cursorShape: Qt.SplitHCursor

        property real startX: 0
        property real startWidth: 0

        onPressed: function(mouse) {
            startX = mapToItem(null, mouse.x, 0).x
            startWidth = root.preferredWidth
        }

        onPositionChanged: function(mouse) {
            if (!pressed)
                return
            const moved = mapToItem(null, mouse.x, 0).x - startX
            root.preferredWidth = Math.max(140, Math.min(startWidth + moved, window.width - 280))
        }

        onReleased: settings.saveSidebarWidth(Math.round(root.preferredWidth))
    }

    component RowMenuItem: MenuItem {
        id: menuItem
        property string shortcut

        implicitHeight: Math.round(theme.textSize * 2.2)
        leftPadding: 12
        rightPadding: 12
        topPadding: 0
        bottomPadding: 0
        verticalPadding: 0

        contentItem: RowLayout {
            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: menuItem.text
                color: menuItem.highlighted ? theme.brightForeground : theme.foreground
                font.pixelSize: theme.textSize
                elide: Text.ElideRight
            }
            Text {
                textFormat: Text.PlainText
                text: menuItem.shortcut
                color: theme.secondaryForeground
                font.pixelSize: theme.textSize
            }
        }

        background: Rectangle {
            color: menuItem.highlighted ? theme.tint(theme.accent, 0.22) : "transparent"
        }
    }

    Menu {
        id: contextMenu

        property string targetRel: ""
        property bool targetIsDir: true
        property bool isRoot: false

        width: 240
        topPadding: 4
        bottomPadding: 4
        enter: Transition {}
        exit: Transition {}

        background: DialogBackground {}

        function openAt(item, x, y) {
            contextMenu.popup(item, x, y)
        }

        onClosed: root.takeFocus()

        RowMenuItem {
            text: translator.t("vault.open")
            visible: !contextMenu.targetIsDir && !contextMenu.isRoot
            onTriggered: Qt.callLater(controller.openVaultFile, contextMenu.targetRel)
        }
        RowMenuItem {
            text: translator.t("vault.new_file")
            shortcut: "Ctrl+N"
            onTriggered: {
                var dir = contextMenu.isRoot ? ""
                        : (contextMenu.targetIsDir ? contextMenu.targetRel
                                                   : vault.parentRel(contextMenu.targetRel))
                root.nameDialogRequested("createFile", dir, "")
            }
        }
        RowMenuItem {
            text: translator.t("vault.new_folder")
            shortcut: "Ctrl+Shift+N"
            onTriggered: {
                var dir = contextMenu.isRoot ? ""
                        : (contextMenu.targetIsDir ? contextMenu.targetRel
                                                   : vault.parentRel(contextMenu.targetRel))
                root.nameDialogRequested("createFolder", dir, "")
            }
        }
        RowMenuItem {
            text: translator.t("vault.new_from_template")
            onTriggered: {
                var dir = contextMenu.isRoot ? ""
                        : (contextMenu.targetIsDir ? contextMenu.targetRel
                                                   : vault.parentRel(contextMenu.targetRel))
                root.templateDialogRequested(dir)
            }
        }
        RowMenuItem {
            text: translator.t("vault.choose_icon")
            visible: !contextMenu.isRoot
            onTriggered: root.iconDialogRequested(contextMenu.targetRel, contextMenu.targetIsDir)
        }
        RowMenuItem {
            text: translator.t("vault.rename")
            shortcut: "F2"
            visible: !contextMenu.isRoot
            onTriggered: root.nameDialogRequested("rename", contextMenu.targetRel, vault.selectedName)
        }
        RowMenuItem {
            text: translator.t("vault.duplicate")
            visible: !contextMenu.isRoot
            onTriggered: vault.duplicateItem(contextMenu.targetRel)
        }
        RowMenuItem {
            text: translator.t("vault.move_to")
            visible: !contextMenu.isRoot
            onTriggered: root.moveDialogRequested(contextMenu.targetRel)
        }
        RowMenuItem {
            text: translator.t("vault.copy")
            shortcut: "Ctrl+C"
            visible: !contextMenu.isRoot
            onTriggered: vault.copyItem(contextMenu.targetRel)
        }
        RowMenuItem {
            text: translator.t("vault.cut")
            shortcut: "Ctrl+X"
            visible: !contextMenu.isRoot
            onTriggered: vault.cutItem(contextMenu.targetRel)
        }
        RowMenuItem {
            text: translator.t("vault.paste")
            shortcut: "Ctrl+V"
            enabled: vault.hasClipboard
            onTriggered: {
                var dir = contextMenu.isRoot ? ""
                        : (contextMenu.targetIsDir ? contextMenu.targetRel
                                                   : vault.parentRel(contextMenu.targetRel))
                vault.pasteInto(dir)
            }
        }
        RowMenuItem {
            text: translator.t("vault.delete")
            shortcut: translator.t("vault.delete")
            visible: !contextMenu.isRoot
            onTriggered: vault.removeItem(contextMenu.targetRel)
        }
        RowMenuItem {
            text: translator.t("vault.refresh")
            shortcut: "F5"
            onTriggered: vault.refresh()
        }
    }
}
