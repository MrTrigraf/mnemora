import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FocusScope {
    id: root

    property bool blocked: false
    property string dragRelPath: ""
    property string dragName: ""
    property real dragX: 0
    property real dragY: 0
    property bool dragging: false
    property string dropTargetRel: ""
    property string dragExpandPending: ""

    readonly property var vault: controller.vault

    signal backRequested()
    signal nameDialogRequested(string mode, string targetRel, string initialText)
    signal moveDialogRequested(string targetRel)

    function takeFocus() {
        root.forceActiveFocus()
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
        var cp = treeList.contentItem.mapFromItem(listArea, ax, ay)
        var item = treeList.contentItem.childAt(cp.x, cp.y)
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

    Keys.onEscapePressed: function(event) {
        if (root.dragging) {
            root.cancelDrag()
            event.accepted = true
        }
    }

    Shortcut {
        sequence: "F2"
        enabled: root.activeFocus && !root.blocked && vault.selectedRelPath.length > 0
        onActivated: root.renameSelected()
    }

    Shortcut {
        sequence: "Delete"
        enabled: root.activeFocus && !root.blocked && vault.selectedRelPath.length > 0
        onActivated: root.deleteSelected()
    }

    Shortcut {
        sequence: "Ctrl+C"
        enabled: root.activeFocus && !root.blocked && vault.selectedRelPath.length > 0
        onActivated: root.copySelected()
    }

    Shortcut {
        sequence: "Ctrl+X"
        enabled: root.activeFocus && !root.blocked && vault.selectedRelPath.length > 0
        onActivated: root.cutSelected()
    }

    Shortcut {
        sequence: "Ctrl+V"
        enabled: root.activeFocus && !root.blocked && vault.hasClipboard
        onActivated: root.pasteSelectedTarget()
    }

    Shortcut {
        sequence: "Ctrl+Shift+."
        enabled: !root.blocked
        onActivated: vault.toggleHidden()
    }

    Shortcut {
        sequence: "F5"
        enabled: !root.blocked
        onActivated: vault.refresh()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 78
            color: theme.surface

            ColumnLayout {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                anchors.topMargin: 6
                anchors.bottomMargin: 4
                spacing: 2

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 6

                    ActionButton {
                        compact: true
                        quiet: true
                        text: "\u2190"
                        Accessible.name: translator.t("editor.back")
                        Layout.preferredWidth: 30
                        Layout.preferredHeight: 30
                        onClicked: root.backRequested()
                    }

                    Text {
                        Layout.fillWidth: true
                        text: vault.rootName
                        color: theme.brightForeground
                        font.pixelSize: 14
                        font.weight: Font.Medium
                        elide: Text.ElideMiddle
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4

                    ActionButton {
                        compact: true
                        quiet: true
                        text: translator.t("vault.new_file_short")
                        Accessible.name: translator.t("vault.new_file")
                        Layout.preferredHeight: 28
                        Layout.preferredWidth: 56
                        onClicked: root.nameDialogRequested("createFile", vault.targetDir(), "")
                    }

                    ActionButton {
                        compact: true
                        quiet: true
                        text: translator.t("vault.new_folder_short")
                        Accessible.name: translator.t("vault.new_folder")
                        Layout.preferredHeight: 28
                        Layout.preferredWidth: 62
                        onClicked: root.nameDialogRequested("createFolder", vault.targetDir(), "")
                    }

                    ActionButton {
                        compact: true
                        quiet: true
                        text: "\u21bb"
                        Accessible.name: translator.t("vault.refresh")
                        Layout.preferredHeight: 28
                        Layout.preferredWidth: 26
                        onClicked: vault.refresh()
                    }

                    ActionButton {
                        compact: true
                        quiet: true
                        checked: vault.showHidden
                        text: "\u2022H"
                        Accessible.name: translator.t("vault.toggle_hidden")
                        Layout.preferredHeight: 28
                        Layout.preferredWidth: 32
                        onClicked: vault.toggleHidden()
                    }

                    Item {
                        Layout.fillWidth: true
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: theme.border
        }

        Item {
            id: listArea
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.RightButton
                onPressed: function(mouse) {
                    root.forceActiveFocus()
                    contextMenu.isRoot = true
                    contextMenu.targetRel = ""
                    contextMenu.targetIsDir = true
                    contextMenu.popup()
                }
            }

            ListView {
                id: treeList
                anchors.fill: parent
                anchors.topMargin: 4
                anchors.bottomMargin: 4
                clip: true
                model: vault.tree
                boundsBehavior: Flickable.StopAtBounds
                focus: false

                ScrollBar.vertical: ScrollBar {
                    policy: ScrollBar.AsNeeded
                }

                delegate: Rectangle {
                    id: rowDelegate

                    property string itemRelPath: model.relPath
                    property bool itemIsDir: model.isDir
                    property bool itemExpanded: model.expanded
                    property bool dropHover: itemIsDir && root.dragging && root.dropTargetRel === model.relPath

                    width: treeList.width
                    height: 28
                    radius: 4
                    color: model.selected ? theme.selection
                                          : (rowMouse.containsMouse || dropHover ? theme.surfaceAlt : "transparent")
                    border.width: dropHover ? 1 : 0
                    border.color: theme.accent
                    opacity: model.cut ? 0.5 : 1.0

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 6 + model.depth * 14
                        anchors.rightMargin: 8
                        spacing: 5

                        Text {
                            text: rowDelegate.itemIsDir ? (rowDelegate.itemExpanded ? "\u25be" : "\u25b8") : " "
                            color: theme.muted
                            font.pixelSize: 12
                            Layout.preferredWidth: 12
                            horizontalAlignment: Text.AlignHCenter
                        }

                        Text {
                            Layout.fillWidth: true
                            text: model.name
                            color: rowDelegate.itemIsDir ? theme.brightForeground : theme.foreground
                            font.pixelSize: 13
                            elide: Text.ElideMiddle
                        }
                    }

                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        hoverEnabled: true
                        preventStealing: true

                        property bool pressedLeft: false
                        property bool moved: false
                        property real pressX: 0
                        property real pressY: 0

                        onPressed: function(mouse) {
                            root.forceActiveFocus()
                            if (mouse.button === Qt.RightButton) {
                                vault.selectItem(model.relPath)
                                contextMenu.isRoot = false
                                contextMenu.targetRel = model.relPath
                                contextMenu.targetIsDir = model.isDir
                                contextMenu.popup()
                                return
                            }
                            vault.selectItem(model.relPath)
                            pressedLeft = true
                            moved = false
                            pressX = mouse.x
                            pressY = mouse.y
                        }

                        onPositionChanged: function(mouse) {
                            if (!pressedLeft)
                                return
                            if (!moved && (Math.abs(mouse.x - pressX) > 8 || Math.abs(mouse.y - pressY) > 8)) {
                                moved = true
                                root.dragging = true
                                root.dragRelPath = model.relPath
                                root.dragName = model.name
                            }
                            if (moved) {
                                var p = mapToItem(listArea, mouse.x, mouse.y)
                                root.dragX = p.x
                                root.dragY = p.y
                                root.updateDragTarget(root.targetDirAtListPoint(p.x, p.y))
                            }
                        }

                        onReleased: function(mouse) {
                            if (!pressedLeft)
                                return
                            pressedLeft = false
                            if (moved) {
                                var p = mapToItem(listArea, mouse.x, mouse.y)
                                root.finishDrag(p.x, p.y)
                            } else if (mouse.button === Qt.LeftButton) {
                                if (model.isDir)
                                    vault.toggleDir(model.relPath)
                                else
                                    controller.openVaultFile(model.relPath)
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
                visible: treeList.count === 0
                anchors.centerIn: parent
                text: translator.t("vault.empty")
                color: theme.muted
                font.pixelSize: 13
            }

            DropArea {
                id: externalDrop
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
                visible: root.dragging
                anchors.fill: parent
                z: 40
                acceptedButtons: Qt.LeftButton

                onPositionChanged: function(mouse) {
                    root.dragX = mouse.x
                    root.dragY = mouse.y
                    root.updateDragTarget(root.targetDirAtListPoint(mouse.x, mouse.y))
                }

                onReleased: function(mouse) {
                    root.finishDrag(mouse.x, mouse.y)
                }

                onCanceled: root.cancelDrag()
            }

            Rectangle {
                visible: root.dragging
                x: Math.max(0, Math.min(listArea.width - width, root.dragX + 12))
                y: Math.max(0, Math.min(listArea.height - height, root.dragY + 12))
                width: dragLabel.implicitWidth + 16
                height: 24
                radius: 4
                color: theme.surfaceAlt
                border.width: 1
                border.color: theme.accent
                z: 50
                opacity: 0.85

                Text {
                    id: dragLabel
                    anchors.centerIn: parent
                    text: root.dragName
                    color: theme.foreground
                    font.pixelSize: 12
                }
            }
        }
    }

    Menu {
        id: contextMenu

        property string targetRel: ""
        property bool targetIsDir: true
        property bool isRoot: false

        topPadding: 6
        bottomPadding: 6
        leftPadding: 4
        rightPadding: 4

        background: Rectangle {
            color: theme.surface
            border.width: 1
            border.color: theme.border
            radius: 6
        }

        delegate: MenuItem {
            id: menuItem
            implicitHeight: 30
            implicitWidth: 220

            contentItem: Text {
                text: menuItem.text
                color: menuItem.enabled ? theme.foreground : theme.muted
                font.pixelSize: 13
                verticalAlignment: Text.AlignVCenter
                elide: Text.ElideRight
            }

            background: Rectangle {
                radius: 4
                color: menuItem.highlighted ? theme.surfaceAlt : "transparent"
            }
        }

        MenuItem {
            text: translator.t("vault.open")
            visible: !contextMenu.targetIsDir && !contextMenu.isRoot
            onTriggered: controller.openVaultFile(contextMenu.targetRel)
        }
        MenuItem {
            text: translator.t("vault.new_file")
            onTriggered: {
                var dir = contextMenu.isRoot ? ""
                        : (contextMenu.targetIsDir ? contextMenu.targetRel
                                                   : vault.parentRel(contextMenu.targetRel))
                root.nameDialogRequested("createFile", dir, "")
            }
        }
        MenuItem {
            text: translator.t("vault.new_folder")
            onTriggered: {
                var dir = contextMenu.isRoot ? ""
                        : (contextMenu.targetIsDir ? contextMenu.targetRel
                                                   : vault.parentRel(contextMenu.targetRel))
                root.nameDialogRequested("createFolder", dir, "")
            }
        }
        MenuItem {
            text: translator.t("vault.rename")
            visible: !contextMenu.isRoot
            onTriggered: {
                var rel = contextMenu.targetRel
                root.nameDialogRequested("rename", rel, vault.selectedName)
            }
        }
        MenuItem {
            text: translator.t("vault.duplicate")
            visible: !contextMenu.isRoot
            onTriggered: vault.duplicateItem(contextMenu.targetRel)
        }
        MenuItem {
            text: translator.t("vault.move_to")
            visible: !contextMenu.isRoot
            onTriggered: root.moveDialogRequested(contextMenu.targetRel)
        }
        MenuItem {
            text: translator.t("vault.copy")
            visible: !contextMenu.isRoot
            onTriggered: vault.copyItem(contextMenu.targetRel)
        }
        MenuItem {
            text: translator.t("vault.cut")
            visible: !contextMenu.isRoot
            onTriggered: vault.cutItem(contextMenu.targetRel)
        }
        MenuItem {
            text: translator.t("vault.paste")
            enabled: vault.hasClipboard
            onTriggered: {
                var dir = contextMenu.isRoot ? ""
                        : (contextMenu.targetIsDir ? contextMenu.targetRel
                                                   : vault.parentRel(contextMenu.targetRel))
                vault.pasteInto(dir)
            }
        }
        MenuItem {
            text: translator.t("vault.delete")
            visible: !contextMenu.isRoot
            onTriggered: vault.removeItem(contextMenu.targetRel)
        }
        MenuItem {
            text: translator.t("vault.refresh")
            onTriggered: vault.refresh()
        }
    }
}
