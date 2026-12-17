import QtQuick
import QtQuick.Controls

// A small text button for the find bar, at the text size.
// From Plain (MIT, David Heinemeier Hansson).
Item {
    id: button

    property string text
    property string tooltip
    property bool checkable: false
    property bool checked: false

    signal clicked()

    implicitWidth: Math.max(implicitHeight, label.implicitWidth + 16)
    implicitHeight: label.implicitHeight + 10
    opacity: enabled ? 1 : 0.4

    Tip {
        visible: area.containsMouse && button.tooltip.length > 0
        text: button.tooltip
    }

    Rectangle {
        anchors.fill: parent
        radius: theme.radius
        color: button.checked ? theme.tint(theme.accent, 0.25)
             : area.pressed ? theme.tint(theme.foreground, 0.14)
             : area.containsMouse ? theme.tint(theme.foreground, 0.08) : "transparent"
    }

    Text {
        id: label
        anchors.centerIn: parent
        text: button.text
        font.pixelSize: theme.textSize
        color: button.checked ? theme.brightForeground : theme.foreground
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            if (button.checkable)
                button.checked = !button.checked
            button.clicked()
        }
    }
}
