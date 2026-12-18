import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A modal question panel in the Plain style: background, quiet border,
// title, message and square buttons on the right.
Rectangle {
    id: root

    property string titleText: ""
    property string messageText: ""
    property var actions: []

    anchors.fill: parent
    z: 200
    color: theme.tint(Qt.black, 0.55)
    focus: visible

    onVisibleChanged: if (visible) forceActiveFocus()

    Keys.onEscapePressed: function(event) {
        if (root.actions.length > 0) {
            const cancel = root.actions[root.actions.length - 1]
            if (cancel && cancel.action)
                cancel.action()
        }
        event.accepted = true
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) {
            wheel.accepted = true
        }
    }

    DialogBackground {
        width: Math.min(root.width - 48, 440)
        height: panelColumn.implicitHeight + 44
        anchors.centerIn: parent

        ColumnLayout {
            id: panelColumn
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: 22
            spacing: 12

            Text {
                textFormat: Text.PlainText
                Layout.fillWidth: true
                text: root.titleText
                color: theme.brightForeground
                font.pixelSize: Math.round(theme.textSize * 1.333)
                font.weight: Font.Bold
                wrapMode: Text.WordWrap
            }

            Text {
                Layout.fillWidth: true
                text: root.messageText
                textFormat: Text.PlainText
                color: theme.foreground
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

                Repeater {
                    model: root.actions

                    delegate: DialogButton {
                        text: modelData.label || ""
                        primary: !!modelData.primary
                        visible: modelData.visible === undefined ? true : !!modelData.visible
                        enabled: modelData.enabled === undefined ? true : !!modelData.enabled
                        onClicked: {
                            if (modelData.action)
                                modelData.action()
                        }
                    }
                }
            }
        }
    }
}
