import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Git changes: file list with stage controls and a unified diff viewer.
Rectangle {
    id: root

    property string selectedKey: ""
    property string selectedLabel: ""
    property bool confirmingAbort: false
    property var diffLines: []

    signal closed()

    anchors.fill: parent
    z: 350
    visible: false
    focus: visible
    color: theme.tint(Qt.black, 0.55)

    function open() {
        visible = true
        selectedKey = ""
        selectedLabel = ""
        confirmingAbort = false
        diffLines = []
        controller.git.refresh()
        Qt.callLater(function() {
            root.syncSelection()
            changeList.forceActiveFocus()
        })
    }

    function close() {
        visible = false
        closed()
    }

    function refreshDiffLines() {
        const text = controller.git.diffText
        diffLines = text.length > 0 ? text.split("\n") : []
    }

    function selectEntry(entry) {
        if (!entry)
            return
        selectedKey = entry.key
        selectedLabel = entry.displayPath
        controller.git.loadDiff(entry.path, entry.state, entry.fromPath || "")
    }

    function syncSelection() {
        const list = controller.git.changes
        if (!list || list.length === 0) {
            selectedKey = ""
            selectedLabel = ""
            return
        }
        let found = -1
        for (let i = 0; i < list.length; ++i) {
            if (list[i].key === selectedKey) {
                found = i
                break
            }
        }
        if (found < 0) {
            changeList.currentIndex = 0
            selectEntry(list[0])
        } else {
            changeList.currentIndex = found
            selectedLabel = list[found].displayPath
        }
    }

    function activate(index) {
        const list = controller.git.changes
        if (!list || index < 0 || index >= list.length)
            return
        changeList.currentIndex = index
        selectEntry(list[index])
        changeList.forceActiveFocus()
    }

    function openEntry(entry) {
        if (!entry || !entry.openable)
            return
        const rel = entry.vaultPath
        close()
        controller.openVaultFile(rel)
    }

    function abortMerge() {
        confirmingAbort = false
        controller.git.abortMerge()
    }

    function lineColor(line) {
        if (line.startsWith("+++") || line.startsWith("---"))
            return theme.secondaryForeground
        if (line.startsWith("@@"))
            return theme.blue
        if (line.startsWith("+"))
            return theme.added
        if (line.startsWith("-"))
            return theme.deleted
        if (line.startsWith("diff ") || line.startsWith("index ")
                || line.startsWith("new file") || line.startsWith("deleted file")
                || line.startsWith("similarity") || line.startsWith("rename ")
                || line.startsWith("old mode") || line.startsWith("new mode"))
            return theme.secondaryForeground
        return theme.foreground
    }

    function canStageAll() {
        return !controller.git.busy
                && controller.git.conflictedCount === 0
                && controller.git.unstagedCount > 0
    }

    function canUnstageAll() {
        return !controller.git.busy && controller.git.stagedCount > 0
    }

    onVisibleChanged: {
        if (visible) {
            confirmingAbort = false
            syncSelection()
            refreshDiffLines()
            Qt.callLater(function() { root.forceActiveFocus() })
        } else {
            diffLines = []
        }
    }

    Keys.onEscapePressed: function(event) {
        close()
        event.accepted = true
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) { wheel.accepted = true }
    }

    Connections {
        target: controller.git
        function onStatusChanged() {
            if (root.visible)
                root.syncSelection()
        }
        function onDiffChanged() {
            if (root.visible)
                root.refreshDiffLines()
        }
        function onRepositoryChanged() {
            if (root.visible && !controller.git.repository)
                root.close()
        }
    }

    DialogBackground {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, 940)
        height: Math.min(parent.height - 48, 640)

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 18
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Text {
                    text: translator.t("git.diff_title")
                    color: theme.brightForeground
                    font.pixelSize: Math.round(theme.textSize * 1.333)
                    font.weight: Font.Bold
                }

                Text {
                    Layout.fillWidth: true
                    text: controller.git.branch
                    color: theme.secondaryForeground
                    font.pixelSize: theme.textSize
                    elide: Text.ElideRight
                }

                BarButton {
                    text: translator.t("git.stage_all")
                    tooltip: translator.t("git.stage_all")
                    enabled: root.canStageAll()
                    opacity: enabled ? 1 : 0.4
                    onClicked: controller.git.stageAll()
                }

                BarButton {
                    text: translator.t("git.unstage_all")
                    tooltip: translator.t("git.unstage_all")
                    enabled: root.canUnstageAll()
                    opacity: enabled ? 1 : 0.4
                    onClicked: controller.git.unstageAll()
                }

                BarButton {
                    text: "\u2715"
                    tooltip: translator.t("git.close")
                    onClicked: root.close()
                }
            }

            Rectangle {
                visible: controller.git.mergeInProgress || controller.git.conflictedCount > 0
                Layout.fillWidth: true
                Layout.preferredHeight: visible ? conflictRow.implicitHeight + 16 : 0
                color: theme.tint(theme.conflict, 0.16)

                RowLayout {
                    id: conflictRow
                    anchors.fill: parent
                    anchors.margins: 8
                    anchors.leftMargin: 10
                    spacing: 8

                    Text {
                        Layout.fillWidth: true
                        text: controller.git.mergeInProgress
                              ? translator.t("git.merge_banner")
                              : translator.t("git.conflict_banner")
                        color: theme.foreground
                        font.pixelSize: theme.textSize
                        wrapMode: Text.Wrap
                    }

                    BarButton {
                        visible: controller.git.mergeInProgress && !root.confirmingAbort
                        text: translator.t("git.abort_merge")
                        onClicked: root.confirmingAbort = true
                    }

                    Text {
                        visible: root.confirmingAbort
                        text: translator.t("git.abort_merge_confirm")
                        color: theme.foreground
                        font.pixelSize: theme.textSize
                        wrapMode: Text.Wrap
                    }

                    BarButton {
                        visible: root.confirmingAbort
                        text: translator.t("git.abort_merge")
                        onClicked: root.abortMerge()
                    }

                    BarButton {
                        visible: root.confirmingAbort
                        text: translator.t("dialog.cancel")
                        onClicked: root.confirmingAbort = false
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 12

                Item {
                    Layout.preferredWidth: Math.min(340, Math.max(170, root.width * 0.33))
                    Layout.fillHeight: true

                    ListView {
                        id: changeList
                        anchors.fill: parent
                        visible: controller.git.changes.length > 0
                        clip: true
                        focus: true
                        model: controller.git.changes
                        boundsBehavior: Flickable.StopAtBounds
                        highlightFollowsCurrentItem: false

                        ScrollBar.vertical: ThinScrollBar {
                            ratio: changeList.visibleArea.heightRatio
                        }

                        Keys.onPressed: function(event) {
                            if (event.key === Qt.Key_Down) {
                                root.activate(Math.min(changeList.count - 1, changeList.currentIndex + 1))
                                event.accepted = true
                            } else if (event.key === Qt.Key_Up) {
                                root.activate(Math.max(0, changeList.currentIndex - 1))
                                event.accepted = true
                            } else if (event.key === Qt.Key_Escape) {
                                root.close()
                                event.accepted = true
                            }
                        }

                        delegate: Item {
                            id: changeRow

                            required property int index
                            required property var modelData

                            readonly property bool showHeader: index === 0
                                                            || controller.git.changes[index - 1].state !== modelData.state
                            readonly property real headerHeight: showHeader ? Math.round(theme.textSize * 1.7) : 0
                            readonly property real rowHeight: Math.round(theme.textSize * 2)
                            readonly property bool selected: root.selectedKey === modelData.key

                            width: changeList.width
                            height: headerHeight + rowHeight + 4

                            Rectangle {
                                x: 4
                                y: changeRow.headerHeight
                                width: parent.width - 8
                                height: changeRow.rowHeight
                                radius: Math.min(3, theme.radius)
                                color: changeRow.selected ? theme.tint(theme.accent, 0.2)
                                     : changeMouse.containsMouse ? theme.tint(theme.foreground, 0.04)
                                     : "transparent"
                            }

                            Text {
                                visible: changeRow.showHeader
                                x: 6
                                y: 2
                                text: translator.t("git.group." + changeRow.modelData.state)
                                color: theme.secondaryForeground
                                font.pixelSize: Math.max(10, theme.textSize - 1)
                                font.weight: Font.DemiBold
                            }

                            MouseArea {
                                id: changeMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                onClicked: root.activate(changeRow.index)
                                onDoubleClicked: {
                                    if (changeRow.modelData.openable)
                                        root.openEntry(changeRow.modelData)
                                }
                            }

                            RowLayout {
                                x: 8
                                y: changeRow.headerHeight + 4
                                width: parent.width - 16
                                height: changeRow.rowHeight
                                spacing: 5

                                Text {
                                    Layout.preferredWidth: 14
                                    text: changeRow.modelData.code
                                    color: changeRow.modelData.state === "conflict" ? theme.conflict
                                         : changeRow.modelData.state === "staged" ? theme.added
                                         : changeRow.modelData.state === "untracked" ? theme.untracked
                                         : theme.modified
                                    font.pixelSize: theme.textSize
                                    font.weight: Font.DemiBold
                                    horizontalAlignment: Text.AlignHCenter
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: changeRow.modelData.displayPath
                                    textFormat: Text.PlainText
                                    color: changeRow.selected ? theme.brightForeground : theme.foreground
                                    font.pixelSize: theme.textSize
                                    elide: Text.ElideMiddle
                                }

                                BarButton {
                                    visible: changeRow.modelData.state !== "staged"
                                    text: "+"
                                    tooltip: translator.t("git.stage")
                                    enabled: !controller.git.busy
                                    onClicked: controller.git.stage(changeRow.modelData.path)
                                }

                                BarButton {
                                    visible: changeRow.modelData.state === "staged"
                                    text: "\u2212"
                                    tooltip: translator.t("git.unstage")
                                    enabled: !controller.git.busy
                                    onClicked: controller.git.unstage(changeRow.modelData.path,
                                                                       changeRow.modelData.fromPath || "")
                                }

                                FooterIconButton {
                                    visible: changeRow.modelData.openable
                                    iconName: "open"
                                    iconColor: theme.secondaryForeground
                                    opacity: 0.75
                                    tooltip: translator.t("git.open")
                                    onClicked: root.openEntry(changeRow.modelData)
                                }
                            }
                        }
                    }

                    Text {
                        visible: controller.git.changes.length === 0
                        anchors.centerIn: parent
                        width: parent.width - 16
                        text: controller.git.busy ? translator.t("git.loading") : translator.t("git.no_changes")
                        color: theme.secondaryForeground
                        opacity: 0.7
                        font.pixelSize: theme.textSize
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }
                }

                Rectangle {
                    Layout.preferredWidth: 1
                    Layout.fillHeight: true
                    color: theme.tint(theme.foreground, 0.1)
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 6

                    Text {
                        Layout.fillWidth: true
                        visible: root.selectedLabel.length > 0
                        text: root.selectedLabel
                        color: theme.secondaryForeground
                        font.pixelSize: theme.textSize
                        elide: Text.ElideMiddle
                    }

                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        ListView {
                            id: diffList
                            anchors.fill: parent
                            visible: !controller.git.diffLoading && !controller.git.diffBinary
                                     && !controller.git.diffTooLarge && controller.git.diffError.length === 0
                                     && root.diffLines.length > 0
                            clip: true
                            model: root.diffLines
                            boundsBehavior: Flickable.StopAtBounds
                            flickableDirection: Flickable.HorizontalAndVerticalFlick

                            ScrollBar.vertical: ThinScrollBar {
                                ratio: diffList.visibleArea.heightRatio
                            }
                            ScrollBar.horizontal: ThinScrollBar {
                                orientation: Qt.Horizontal
                                ratio: diffList.visibleArea.widthRatio
                            }

                            delegate: Item {
                                required property var modelData

                                width: Math.max(diffList.width - 10, lineText.implicitWidth + 16)
                                height: lineText.implicitHeight + 2

                                Text {
                                    id: lineText
                                    x: 8
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: {
                                        const value = String(modelData)
                                        return value.length > 0 ? value : " "
                                    }
                                    textFormat: Text.PlainText
                                    color: root.lineColor(String(modelData))
                                    font.pixelSize: theme.textSize
                                }
                            }
                        }

                        Text {
                            anchors.centerIn: parent
                            width: parent.width - 16
                            visible: controller.git.diffLoading || controller.git.diffBinary
                                     || controller.git.diffTooLarge || controller.git.diffError.length > 0
                                     || (!controller.git.diffLoading && controller.git.changes.length > 0
                                         && root.diffLines.length === 0)
                            text: controller.git.diffLoading ? translator.t("git.diff_loading")
                                  : controller.git.diffBinary ? translator.t("git.diff_binary")
                                  : controller.git.diffTooLarge ? translator.t("git.diff_too_large")
                                  : controller.git.diffError.length > 0
                                    ? translator.t("git.diff_error") + " " + controller.git.diffError
                                    : translator.t("git.no_diff")
                            color: controller.git.diffError.length > 0 ? theme.red : theme.secondaryForeground
                            opacity: 0.75
                            font.pixelSize: theme.textSize
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.Wrap
                        }
                    }
                }
            }
        }
    }
}
