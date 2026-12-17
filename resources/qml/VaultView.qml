import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Mnemora 1.0

Item {
    id: root

    property bool blocked: false
    property real sidebarWidth: 280
    property alias editorPane: editorPane
    property alias tree: vaultTree

    signal backRequested()
    signal closeFileRequested()
    signal saveRequested(int flags)
    signal nameDialogRequested(string mode, string targetRel, string initialText)
    signal moveDialogRequested(string targetRel)

    function focusTree() {
        vaultTree.takeFocus()
    }

    Component.onCompleted: {
        var saved = settings.sidebarWidth
        if (saved >= 240 && saved <= 800)
            sidebarWidth = saved
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.preferredWidth: root.sidebarWidth
            Layout.fillHeight: true
            color: theme.surface

            VaultTree {
                id: vaultTree
                anchors.fill: parent
                blocked: root.blocked
                onBackRequested: root.backRequested()
                onNameDialogRequested: function(mode, targetRel, initialText) {
                    root.nameDialogRequested(mode, targetRel, initialText)
                }
                onMoveDialogRequested: function(targetRel) {
                    root.moveDialogRequested(targetRel)
                }
            }
        }

        Rectangle {
            id: resizeHandle
            Layout.preferredWidth: 4
            Layout.fillHeight: true
            color: handleMouse.containsMouse || handleMouse.pressed ? theme.accent : theme.border

            MouseArea {
                id: handleMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.SplitHCursor

                onPositionChanged: function(mouse) {
                    if (!pressed)
                        return
                    var p = resizeHandle.mapToItem(root, mouse.x, 0)
                    root.sidebarWidth = Math.max(240, Math.min(root.width - 300, p.x))
                }

                onReleased: settings.saveSidebarWidth(Math.round(root.sidebarWidth))
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ColumnLayout {
                anchors.fill: parent
                spacing: 0

                Rectangle {
                    visible: !controller.editorOpen && controller.errorKey.length > 0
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
                            text: translator.t(controller.errorKey)
                                  + (controller.errorDetail.length > 0 ? " " + controller.errorDetail : "")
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

                Item {
                    Layout.fillWidth: true
                    Layout.fillHeight: true

                    EditorPane {
                        id: editorPane
                        anchors.fill: parent
                        visible: controller.editorOpen
                        showBack: false
                        showCloseFile: true
                        blocked: root.blocked
                        onBackRequested: root.backRequested()
                        onCloseFileRequested: root.closeFileRequested()
                        onSaveRequested: function(flags) { root.saveRequested(flags) }
                    }

                    Text {
                        visible: !controller.editorOpen
                        anchors.centerIn: parent
                        text: translator.t("vault.no_file")
                        color: theme.muted
                        font.pixelSize: 15
                    }
                }
            }
        }
    }
}
