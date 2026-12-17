import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Full-text search over the vault, Plain-style modal list.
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

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
    }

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

    Connections {
        target: controller.notes
        function onSearchResultsChanged() {
            root.entries = controller.notes.searchResults
            root.currentIndex = root.entries.length > 0 ? 0 : -1
        }
    }

    DialogBackground {
        anchors.top: parent.top
        anchors.topMargin: 56
        anchors.horizontalCenter: parent.horizontalCenter
        width: Math.min(parent.width - 64, 680)
        height: Math.min(parent.height - 112, column.implicitHeight + 36)

        ColumnLayout {
            id: column
            anchors.fill: parent
            anchors.margins: 18
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                FindField {
                    id: field
                    Layout.fillWidth: true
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

            Text {
                visible: field.text.length > 0 && !controller.notes.searchRunning
                         && root.entries.length === 0
                Layout.fillWidth: true
                Layout.topMargin: 4
                Layout.bottomMargin: 4
                text: translator.t("search.no_matches")
                color: theme.secondaryForeground
                opacity: 0.7
                font.pixelSize: theme.textSize
                horizontalAlignment: Text.AlignHCenter
            }

            ListView {
                id: list
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, Math.round(theme.textSize * 24))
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

                    width: list.width
                    height: column.height + 4

                    Rectangle {
                        anchors.fill: parent
                        anchors.leftMargin: 4
                        anchors.rightMargin: 4
                        radius: Math.min(3, theme.radius)
                        color: rowRoot.index === root.currentIndex ? theme.tint(theme.accent, 0.18)
                              : rowMouse.containsMouse ? theme.tint(theme.foreground, 0.04) : "transparent"
                    }

                    Column {
                        id: column
                        x: 10
                        width: parent.width - 20
                        spacing: 1

                        Text {
                            visible: rowRoot.showHeader
                            width: parent.width
                            text: rowRoot.modelData.name
                                  + (rowRoot.modelData.path === "." ? "" : "  \u2014  " + rowRoot.modelData.path)
                            color: theme.brightForeground
                            font.pixelSize: theme.textSize
                            elide: Text.ElideMiddle
                        }

                        Item {
                            width: parent.width
                            height: Math.round(theme.textSize * 1.5)

                            Row {
                                anchors.fill: parent
                                anchors.leftMargin: 12
                                clip: true
                                spacing: 0

                                Text {
                                    text: String(rowRoot.modelData.line) + ": "
                                    color: theme.secondaryForeground
                                    opacity: 0.55
                                    font.pixelSize: theme.textSize
                                }

                                Text {
                                    text: rowRoot.modelData.before
                                    color: theme.secondaryForeground
                                    font.pixelSize: theme.textSize
                                }

                                Text {
                                    text: rowRoot.modelData.match
                                    color: theme.accent
                                    font.pixelSize: theme.textSize
                                    font.weight: Font.Bold
                                }

                                Text {
                                    text: rowRoot.modelData.after
                                    color: theme.foreground
                                    font.pixelSize: theme.textSize
                                }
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
        }
    }
}
