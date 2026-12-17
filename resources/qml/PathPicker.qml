import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// File chooser in the Folio manner: places sidebar, breadcrumb bar,
// Miller columns and a bottom answer bar inside a centered panel.
Rectangle {
    id: root

    property string mode: "folder"
    property string titleText: ""
    property string confirmText: ""
    property string selectedPath: ""
    property bool selectedIsDir: false
    property bool creatingFolder: false
    property string errorText: ""
    property string filterText: ""

    signal accepted(string path)
    signal cancelled()

    anchors.fill: parent
    z: 520
    visible: false
    color: "transparent"

    readonly property real barHeight: Math.round(54 * theme.textScale)
    readonly property real answerHeight: Math.round(58 * theme.textScale)
    readonly property real sidebarWidth: Math.round(204 * theme.textScale)
    readonly property real panelWidth: Math.min(parent.width - 48, Math.round(880 * theme.textScale))
    readonly property int columnCount: controller.picker.columns ? controller.picker.columns.length : 0
    readonly property real columnWidth: {
        const base = Math.round(236 * theme.textScale)
        const count = Math.max(1, Math.min(3, root.columnCount))
        const share = Math.round((root.panelWidth - root.sidebarWidth) / count)
        return Math.max(base, Math.min(Math.round(380 * theme.textScale), share))
    }

    function open(pickerMode, pickerTitle, pickerConfirm, initialPath) {
        mode = pickerMode
        titleText = pickerTitle
        confirmText = pickerConfirm
        selectedPath = ""
        selectedIsDir = false
        creatingFolder = false
        errorText = ""
        filterText = ""
        var start = initialPath && initialPath.length > 0 ? initialPath : homePath
        if (!controller.picker.setPath(start))
            controller.picker.setPath(homePath)
        visible = true
        Qt.callLater(function() {
            root.revealColumnsEnd()
            columnsFlick.forceActiveFocus()
            if (root.mode === "file")
                fileFilterField.forceActiveFocus()
        })
    }

    function close() {
        visible = false
        creatingFolder = false
        errorText = ""
        filterText = ""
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

    function currentEntries() {
        var cols = controller.picker.columns
        if (!cols || cols.length === 0)
            return []
        var col = cols[cols.length - 1]
        return filteredEntries(col.entries, true)
    }

    function emptyText() {
        if (root.mode === "file" && root.filterText.trim().length > 0)
            return translator.t("picker.no_matches")
        return translator.t("picker.empty")
    }

    function formatSize(bytes) {
        var size = Number(bytes)
        if (size >= 1024 * 1024 * 1024)
            return (size / (1024 * 1024 * 1024)).toFixed(1) + " ГБ"
        if (size >= 1024 * 1024)
            return (size / (1024 * 1024)).toFixed(1) + " МБ"
        if (size >= 1024)
            return (size / 1024).toFixed(0) + " КБ"
        return size + " Б"
    }

    function selectEntry(entry) {
        selectedPath = entry.path
        selectedIsDir = entry.isDir
        errorText = ""
    }

    function activateEntry(entry) {
        if (entry.isDir) {
            controller.picker.setPath(entry.path)
            selectedPath = ""
            selectedIsDir = false
            if (root.mode === "file") {
                if (fileFilterField.text.length > 0)
                    fileFilterField.text = ""
                root.filterText = ""
            }
            Qt.callLater(function() {
                root.revealColumnsEnd()
                columnsFlick.forceActiveFocus()
            })
        } else if (root.mode === "file") {
            selectEntry(entry)
            accept()
        }
    }

    function accept() {
        if (mode === "file") {
            if (selectedPath.length === 0 || selectedIsDir)
                return
            close()
            accepted(selectedPath)
        } else {
            var target = selectedPath.length > 0 ? selectedPath : controller.picker.currentPath
            if (target.length === 0)
                return
            close()
            accepted(target)
        }
    }

    function cancel() {
        close()
        cancelled()
    }

    function revealColumnsEnd() {
        columnsFlick.contentX = Math.max(0, columnsFlick.contentWidth - columnsFlick.width)
    }

    function currentColumnItem() {
        var count = controller.picker.columns.length
        if (count <= 0)
            return null
        return columnsRepeater.itemAt(count - 1)
    }

    function ensureSelectionVisible(index) {
        var item = currentColumnItem()
        if (item && item.ensureVisible)
            item.ensureVisible(index)
    }

    function moveSelection(delta) {
        var entries = currentEntries()
        if (entries.length === 0)
            return
        var index = -1
        for (var i = 0; i < entries.length; ++i) {
            if (entries[i].path === root.selectedPath) {
                index = i
                break
            }
        }
        if (index < 0)
            index = delta > 0 ? 0 : entries.length - 1
        else
            index = Math.max(0, Math.min(entries.length - 1, index + delta))
        root.selectEntry(entries[index])
        root.ensureSelectionVisible(index)
    }

    function activateSelection() {
        var entries = currentEntries()
        for (var i = 0; i < entries.length; ++i) {
            if (entries[i].path === root.selectedPath) {
                root.activateEntry(entries[i])
                return
            }
        }
        root.accept()
    }

    function createFolder(name) {
        var trimmed = String(name).trim()
        if (trimmed.length === 0) {
            errorText = translator.t("error.vault.invalid_name")
            return ""
        }
        var error = controller.picker.createFolder(trimmed)
        if (error.length > 0) {
            errorText = translator.t(error)
            return ""
        }
        var base = controller.picker.currentPath.endsWith("/")
                ? controller.picker.currentPath : controller.picker.currentPath + "/"
        selectedPath = base + trimmed
        selectedIsDir = true
        creatingFolder = false
        errorText = ""
        var entries = root.currentEntries()
        for (var i = 0; i < entries.length; ++i) {
            if (entries[i].path === selectedPath) {
                root.ensureSelectionVisible(i)
                break
            }
        }
        columnsFlick.forceActiveFocus()
        return selectedPath
    }

    function openNewFolderRow() {
        creatingFolder = true
        errorText = ""
        newFolderField.text = ""
        Qt.callLater(function() { newFolderField.forceActiveFocus() })
    }

    onVisibleChanged: {
        if (visible) {
            selectedPath = ""
            selectedIsDir = false
            errorText = ""
            filterText = ""
        }
    }

    onFilterTextChanged: {
        if (!visible || mode !== "file")
            return
        if (filterText.length === 0) {
            selectedPath = ""
            selectedIsDir = false
            return
        }
        var entries = currentEntries()
        if (entries.length > 0) {
            root.selectEntry(entries[0])
            root.ensureSelectionVisible(0)
        } else {
            selectedPath = ""
            selectedIsDir = false
        }
    }

    Keys.onEscapePressed: function(event) {
        if (creatingFolder) {
            creatingFolder = false
            errorText = ""
            columnsFlick.forceActiveFocus()
        } else {
            cancel()
        }
        event.accepted = true
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) { wheel.accepted = true }
    }

    Connections {
        target: controller.picker
        function onPathChanged() {
            if (!root.visible)
                return
            root.selectedPath = ""
            root.selectedIsDir = false
            root.errorText = ""
            root.creatingFolder = false
            if (root.mode === "file") {
                if (fileFilterField.text.length > 0)
                    fileFilterField.text = ""
                root.filterText = ""
            }
            Qt.callLater(function() {
                root.revealColumnsEnd()
                if (columnsFlick)
                    columnsFlick.forceActiveFocus()
            })
        }
    }

    Rectangle {
        id: panel
        anchors.centerIn: parent
        width: root.panelWidth
        height: Math.min(parent.height - 48, Math.round(600 * theme.textScale))
        color: theme.background
        border.width: 1
        border.color: theme.tint(theme.foreground, 0.18)
        radius: Math.min(6, theme.radius)
        clip: true

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            // Window-like title bar.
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
                    anchors.leftMargin: 22
                    anchors.rightMargin: 16
                    spacing: 12

                    Text {
                        text: root.titleText
                        textFormat: Text.PlainText
                        color: theme.brightForeground
                        font.pixelSize: Math.round(theme.textSize * 1.35)
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }

                    Text {
                        visible: root.mode === "vault"
                        Layout.fillWidth: true
                        text: translator.t("picker.vault_hint")
                        textFormat: Text.PlainText
                        color: theme.secondaryForeground
                        opacity: 0.72
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        elide: Text.ElideRight
                    }

                    Item {
                        visible: root.mode !== "vault"
                        Layout.fillWidth: true
                    }

                    FooterIconButton {
                        iconName: "close"
                        iconColor: theme.secondaryForeground
                        opacity: 0.8
                        tooltip: translator.t("dialog.cancel")
                        onClicked: root.cancel()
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
                        anchors.topMargin: 10
                        anchors.leftMargin: 8
                        anchors.rightMargin: 9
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
                                Layout.preferredHeight: Math.round(34 * theme.textScale)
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
                                    onClicked: controller.picker.setPath(modelData.path)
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

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.round(44 * theme.textScale)
                        color: theme.background

                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 1
                            color: theme.tint(theme.foreground, 0.1)
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 14
                            anchors.rightMargin: 16
                            spacing: 4

                            FooterIconButton {
                                iconName: "arrow-up"
                                iconColor: theme.secondaryForeground
                                opacity: controller.picker.currentPath !== "/" ? 0.8 : 0.3
                                enabled: controller.picker.currentPath !== "/"
                                tooltip: translator.t("picker.up")
                                onClicked: controller.picker.goUp()
                            }

                            Flickable {
                                id: crumbFlick
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                clip: true
                                boundsBehavior: Flickable.StopAtBounds
                                contentWidth: Math.max(width, crumbRow.width + 8)
                                contentHeight: height
                                function revealEnd() {
                                    contentX = Math.max(0, contentWidth - width)
                                }
                                onContentWidthChanged: revealEnd()
                                onWidthChanged: revealEnd()

                                Row {
                                    id: crumbRow
                                    x: 4
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 10

                                    Repeater {
                                        model: controller.picker.breadcrumbs

                                        delegate: Row {
                                            required property var modelData
                                            required property int index
                                            readonly property bool last: index === controller.picker.breadcrumbs.length - 1
                                            readonly property bool afterRoot: index === 1
                                                    && controller.picker.breadcrumbs.length > 0
                                                    && controller.picker.breadcrumbs[0].name === "/"
                                            spacing: 10

                                            Text {
                                                visible: index > 0 && !parent.afterRoot
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: "/"
                                                color: theme.secondaryForeground
                                                opacity: 0.4
                                                font.pixelSize: theme.textSize
                                            }

                                            Text {
                                                anchors.verticalCenter: parent.verticalCenter
                                                text: modelData.name
                                                textFormat: Text.PlainText
                                                color: parent.last || crumbMouse.containsMouse
                                                       ? theme.brightForeground : theme.secondaryForeground
                                                font.pixelSize: theme.textSize
                                                font.weight: parent.last ? Font.DemiBold : Font.Normal

                                                MouseArea {
                                                    id: crumbMouse
                                                    anchors.fill: parent
                                                    anchors.margins: -4
                                                    hoverEnabled: true
                                                    cursorShape: Qt.PointingHandCursor
                                                    onClicked: controller.picker.setPath(modelData.path)
                                                }
                                            }
                                        }
                                    }
                                }
                            }

                            FindField {
                                id: fileFilterField
                                visible: root.mode === "file"
                                Layout.preferredWidth: Math.min(Math.round(230 * theme.textScale), parent.width * 0.36)
                                Layout.preferredHeight: Math.round(30 * theme.textScale)
                                placeholder: translator.t("picker.file_search")
                                onTextChanged: root.filterText = text
                                Keys.onPressed: function(event) {
                                    if (event.key === Qt.Key_Down) {
                                        root.moveSelection(1)
                                        event.accepted = true
                                    } else if (event.key === Qt.Key_Up) {
                                        root.moveSelection(-1)
                                        event.accepted = true
                                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                        root.activateSelection()
                                        event.accepted = true
                                    } else if (event.key === Qt.Key_Escape) {
                                        if (fileFilterField.text.length > 0) {
                                            fileFilterField.text = ""
                                            root.filterText = ""
                                        } else {
                                            root.cancel()
                                        }
                                        event.accepted = true
                                    }
                                }
                            }
                        }
                    }

                    RowLayout {
                        visible: root.creatingFolder
                        Layout.fillWidth: true
                        Layout.leftMargin: 16
                        Layout.rightMargin: 16
                        Layout.topMargin: 10
                        spacing: 8

                        FindField {
                            id: newFolderField
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.round(theme.textSize * 2.6)
                            placeholder: translator.t("picker.new_folder_placeholder")
                            onAccepted: root.createFolder(newFolderField.text)
                            Keys.onEscapePressed: function(event) {
                                root.creatingFolder = false
                                root.errorText = ""
                                columnsFlick.forceActiveFocus()
                                event.accepted = true
                            }
                        }

                        DialogButton {
                            text: translator.t("vault.dialog.create")
                            primary: true
                            onClicked: root.createFolder(newFolderField.text)
                        }

                        DialogButton {
                            text: translator.t("dialog.cancel")
                            onClicked: {
                                root.creatingFolder = false
                                root.errorText = ""
                                columnsFlick.forceActiveFocus()
                            }
                        }
                    }

                    Text {
                        visible: root.errorText.length > 0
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
                            if (event.key === Qt.Key_Down) {
                                root.moveSelection(1)
                                event.accepted = true
                            } else if (event.key === Qt.Key_Up) {
                                root.moveSelection(-1)
                                event.accepted = true
                            } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                                root.activateSelection()
                                event.accepted = true
                            } else if (event.key === Qt.Key_Escape) {
                                root.cancel()
                                event.accepted = true
                            }
                        }

                        Row {
                            id: columnsRow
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

                                    width: root.columnWidth
                                    height: columnsRow.height

                                    Rectangle {
                                        anchors.top: parent.top
                                        anchors.bottom: parent.bottom
                                        anchors.right: parent.right
                                        width: 1
                                        color: theme.tint(theme.foreground, 0.1)
                                    }

                                    ListView {
                                        id: columnList
                                        anchors.fill: parent
                                        anchors.rightMargin: 1
                                        clip: true
                                        reuseItems: true
                                        boundsBehavior: Flickable.StopAtBounds
                                        model: root.filteredEntries(columnRoot.modelData.entries, columnRoot.currentColumn)

                                        ScrollBar.vertical: ThinScrollBar {
                                            ratio: columnList.visibleArea.heightRatio
                                        }

                                        delegate: Item {
                                            id: rowItem
                                            required property int index
                                            required property var modelData
                                            readonly property bool selected: columnRoot.currentColumn
                                                    ? root.selectedPath === modelData.path
                                                    : columnRoot.modelData.selectedPath === modelData.path

                                            width: columnList.width
                                            height: Math.round(36 * theme.textScale)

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
                                                    name: modelData.isDir ? "folder" : "file"
                                                    color: modelData.isDir ? theme.accent : theme.secondaryForeground
                                                    opacity: modelData.isDir ? (rowItem.selected ? 1 : 0.85) : 0.7
                                                }

                                                Text {
                                                    Layout.fillWidth: true
                                                    Layout.minimumWidth: 60
                                                    text: modelData.name
                                                    textFormat: Text.PlainText
                                                    color: rowItem.selected ? theme.brightForeground : theme.foreground
                                                    font.pixelSize: theme.textSize
                                                    elide: Text.ElideMiddle
                                                }

                                                LineIcon {
                                                    visible: modelData.isDir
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
                                                onClicked: {
                                                    columnsFlick.forceActiveFocus()
                                                    if (rowItem.modelData.isDir)
                                                        root.activateEntry(rowItem.modelData)
                                                    else
                                                        root.selectEntry(rowItem.modelData)
                                                }
                                                onDoubleClicked: {
                                                    if (!rowItem.modelData.isDir)
                                                        root.activateEntry(rowItem.modelData)
                                                }
                                            }
                                        }
                                    }

                                    Text {
                                        visible: columnList.count === 0
                                        anchors.centerIn: parent
                                        width: parent.width - 24
                                        text: root.emptyText()
                                        textFormat: Text.PlainText
                                        horizontalAlignment: Text.AlignHCenter
                                        wrapMode: Text.Wrap
                                        color: theme.secondaryForeground
                                        opacity: 0.65
                                        font.pixelSize: theme.textSize
                                    }

                                    function ensureVisible(idx) {
                                        columnList.positionViewAtIndex(idx, ListView.Contain)
                                    }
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
                    anchors.leftMargin: 18
                    anchors.rightMargin: 16
                    spacing: 10

                    DialogButton {
                        text: translator.t("picker.new_folder")
                        enabled: !root.creatingFolder
                        onClicked: root.openNewFolderRow()
                    }

                    Text {
                        Layout.fillWidth: true
                        text: root.mode === "file"
                              ? translator.t("quick.hint")
                              : (controller.picker.currentPath.length > 0 ? controller.picker.currentPath : "")
                        textFormat: Text.PlainText
                        color: theme.secondaryForeground
                        opacity: 0.42
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        elide: Text.ElideMiddle
                    }

                    DialogButton {
                        text: translator.t("dialog.cancel")
                        onClicked: root.cancel()
                    }

                    DialogButton {
                        primary: true
                        text: root.confirmText
                        enabled: root.mode !== "file"
                                 || (root.selectedPath.length > 0 && !root.selectedIsDir)
                        onClicked: root.accept()
                    }
                }
            }
        }
    }
}
