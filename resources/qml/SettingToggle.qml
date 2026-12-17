import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A settings row with a square accent checkbox and its explanation.
FocusScope {
    id: root

    property string title
    property string hint
    property bool checked: false

    signal toggled(bool checked)

    implicitHeight: row.implicitHeight + 12
    activeFocusOnTab: true
    Keys.onSpacePressed: root.toggle()
    Keys.onReturnPressed: root.toggle()
    Keys.onEnterPressed: root.toggle()

    function toggle() {
        root.toggled(!root.checked)
    }

    Rectangle {
        anchors.fill: parent
        anchors.leftMargin: -8
        anchors.rightMargin: -8
        radius: Math.min(4, theme.radius)
        color: mouse.containsMouse ? theme.tint(theme.foreground, 0.05) : "transparent"
    }

    RowLayout {
        id: row
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: 2
        anchors.rightMargin: 2
        spacing: 14

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 3

            Text {
                Layout.fillWidth: true
                text: root.title
                textFormat: Text.PlainText
                color: theme.foreground
                font.pixelSize: theme.textSize
            }

            Text {
                Layout.fillWidth: true
                visible: root.hint.length > 0
                text: root.hint
                textFormat: Text.PlainText
                color: theme.secondaryForeground
                opacity: 0.72
                font.pixelSize: Math.max(10, theme.textSize - 1)
                wrapMode: Text.WordWrap
            }
        }

        Rectangle {
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: Math.round(20 * theme.textScale)
            implicitHeight: Math.round(20 * theme.textScale)
            radius: Math.min(4, theme.radius)
            color: root.checked ? theme.accent : "transparent"
            border.width: root.checked ? 0 : 1
            border.color: root.activeFocus ? theme.accent : theme.tint(theme.foreground, 0.36)

            LineIcon {
                anchors.centerIn: parent
                width: 14
                height: 14
                visible: root.checked
                name: "check"
                color: theme.accentForeground
            }
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            root.forceActiveFocus()
            root.toggle()
        }
    }
}
