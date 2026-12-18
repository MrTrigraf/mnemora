import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Full-text search over the vault.
Rectangle {
    id: root

    property var entries: []
    property int currentIndex: -1
    property bool caseSensitive: false

    signal closed()

    anchors.fill: parent
    z: 360
    visible: false
    color: theme.tint(Qt.black, 0.55)

    function open() {
        visible = true
        caseSensitive = false
        entries = []
        currentIndex = -1
        field.text = ""
        controller.notes.startSearch("", false)
        Qt.callLater(function() {
            field.forceActiveFocus()
            field.selectAll()
        })
    }

    function close() {
        visible = false
        controller.notes.cancelSearch()
        closed()
    }

    function move(delta) {
        if (entries.length === 0)
            return
        currentIndex = (currentIndex + delta + entries.length) % entries.length
        list.positionViewAtIndex(currentIndex, ListView.Contain)
    }

    function openResult(rel, line) {
        if (!rel)
            return
        close()
        controller.openVaultFileAtLine(rel, Math.max(0, line - 1))
    }

    function acceptCurrent() {
        if (entries.length === 0 || currentIndex < 0)
            return
        openResult(entries[currentIndex].relPath, entries[currentIndex].line)
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) { wheel.accepted = true }
    }

    Connections {
        target: controller.notes
        function onSearchResultsChanged() {
            root.entries = controller.notes.searchResults
            root.currentIndex = root.entries.length > 0 ? 0 : -1
        }
    }

    DialogBackground {
        anchors.top: parent.top
        anchors.topMargin: Math.max(36, Math.round(parent.height * 0.1))
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width - 48, 760)
        height: Math.min(parent.height - anchors.topMargin - 32, 560)

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 14
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                FindField {
                    id: field
                    Layout.fillWidth: true
                Layout.preferredHeight: Math.round(theme.textSize * 2.7)
                    placeholder: translator.t("search.vault_placeholder")
                    hint: controller.notes.searchRunning
                          ? translator.t("search.scanning")
                          : (text.length > 0
                             ? translator.t("search.matches").replace("%1", String(root.entries.length))
                             : "")
                    onTextEdited: controller.notes.startSearch(text, root.caseSensitive)
                    Keys.onPressed: function(event) {
                        if (event.key === Qt.Key_Down) {
                            root.move(1)
                            event.accepted = true
                        } else if (event.key === Qt.Key_Up) {
                            root.move(-1)
                            event.accepted = true
                        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            root.acceptCurrent()
                            event.accepted = true
                        } else if (event.key === Qt.Key_Escape) {
                            root.close()
                            event.accepted = true
                        }
                    }
                }

                BarButton {
                    text: "Aa"
                    checkable: true
                    checked: root.caseSensitive
                    tooltip: translator.t("search.case_sensitive")
                    onClicked: {
                        root.caseSensitive = !root.caseSensitive
                        controller.notes.startSearch(field.text, root.caseSensitive)
                    }
                }

                BarButton {
                    text: "\u2715"
                    tooltip: translator.t("search.close")
                    onClicked: root.close()
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                color: theme.tint(theme.foreground, 0.08)
            }

            Text {
                textFormat: Text.PlainText
                visible: field.text.length > 0 && !controller.notes.searchRunning
                         && root.entries.length === 0
                Layout.fillWidth: true
                Layout.topMargin: 18
                text: translator.t("search.no_matches")
                color: theme.secondaryForeground
                opacity: 0.7
                font.pixelSize: theme.textSize
                horizontalAlignment: Text.AlignHCenter
            }

            Text {
                textFormat: Text.PlainText
                visible: field.text.length === 0 && root.entries.length === 0
                Layout.fillWidth: true
                Layout.fillHeight: true
                verticalAlignment: Text.AlignVCenter
                horizontalAlignment: Text.AlignHCenter
                text: translator.t("search.vault_empty")
                color: theme.secondaryForeground
                opacity: 0.45
                font.pixelSize: theme.textSize
            }

            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: root.entries.length > 0
                clip: true
                model: root.entries
                currentIndex: root.currentIndex
                highlightFollowsCurrentItem: false
                boundsBehavior: Flickable.StopAtBounds

                ScrollBar.vertical: ThinScrollBar {
                    ratio: list.visibleArea.heightRatio
                }

                delegate: Item {
                    id: rowRoot

                    required property int index
                    required property var modelData
                    readonly property bool showHeader: index === 0
                                                     || root.entries[index - 1].relPath !== modelData.relPath
                    readonly property real headerHeight: showHeader ? Math.round(theme.textSize * 2.4) : 0

                    width: list.width - 8
                    x: 4
                    height: headerHeight + Math.round(theme.textSize * 2.1)

                    Rectangle {
                        x: -4
                        width: parent.width
                        height: rowRoot.height
                        color: rowRoot.index === root.currentIndex ? theme.tint(theme.accent, 0.12)
                             : rowMouse.containsMouse ? theme.tint(theme.foreground, 0.04) : "transparent"
                    }

                    Rectangle {
                        visible: rowRoot.index === root.currentIndex
                        x: -4
                        width: 2
                        height: parent.height
                        color: theme.accent
                    }

                    RowLayout {
                        visible: rowRoot.showHeader
                        x: 6
                        y: 4
                        width: parent.width - 12
                        height: Math.round(theme.textSize * 1.8)
                        spacing: 8

                        Text {
                            textFormat: Text.PlainText
                            text: rowRoot.modelData.name
                            color: theme.brightForeground
                            font.pixelSize: theme.textSize
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                            Layout.maximumWidth: Math.round(parent.width * 0.55)
                        }

                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            visible: rowRoot.modelData.path !== "." && rowRoot.modelData.path.length > 0
                            text: rowRoot.modelData.path
                            color: theme.secondaryForeground
                            opacity: 0.55
                            font.pixelSize: theme.textSize
                            elide: Text.ElideMiddle
                        }
                    }

                    Item {
                        x: 10
                        y: rowRoot.headerHeight
                        width: parent.width - 20
                        height: Math.round(theme.textSize * 2.1)

                        Row {
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width
                            clip: true
                            spacing: 0

                            Text {
                                textFormat: Text.PlainText
                                text: String(rowRoot.modelData.line) + ": "
                                color: theme.secondaryForeground
                                opacity: 0.55
                                font.pixelSize: theme.textSize
                            }

                            Text {
                                text: rowRoot.modelData.before
                                textFormat: Text.PlainText
                                color: theme.secondaryForeground
                                font.pixelSize: theme.textSize
                            }

                            Text {
                                text: rowRoot.modelData.match
                                textFormat: Text.PlainText
                                color: theme.accent
                                font.pixelSize: theme.textSize
                                font.weight: Font.Bold
                            }

                            Text {
                                text: rowRoot.modelData.after
                                textFormat: Text.PlainText
                                color: theme.foreground
                                font.pixelSize: theme.textSize
                            }
                        }
                    }

                    MouseArea {
                        id: rowMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: root.openResult(rowRoot.modelData.relPath, rowRoot.modelData.line)
                    }
                }
            }

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: translator.t("search.vault_hint")
                color: theme.secondaryForeground
                opacity: 0.45
                font.pixelSize: Math.max(10, theme.textSize - 1)
                elide: Text.ElideRight
            }
        }
    }
}
