import QtQuick
import QtQuick.Controls

// A small line icon in the footer that does something when clicked.
// From Plain (MIT, David Heinemeier Hansson).
Item {
    id: control

    property string iconName
    property color iconColor: "#666666"
    property string tooltip
    property bool badge: false
    property color badgeColor: "#FFD60A"

    signal clicked()

    width: 16
    height: 16

    Tip {
        visible: hitArea.containsMouse && control.tooltip.length > 0
        text: control.tooltip
    }

    Rectangle {
        anchors.centerIn: parent
        width: 24
        height: 24
        radius: Math.min(4, theme.radius)
        color: hitArea.pressed && control.enabled
               ? theme.tint(theme.accent, 0.28)
               : hitArea.containsMouse && control.enabled ? theme.tint(theme.accent, 0.16)
               : "transparent"
        border.width: hitArea.containsMouse && control.enabled ? 1 : 0
        border.color: theme.tint(theme.accent, 0.32)

        Behavior on color { ColorAnimation { duration: 90 } }
    }

    LineIcon {
        anchors.fill: parent
        name: control.iconName
        color: hitArea.containsMouse && control.enabled ? theme.brightForeground : control.iconColor
        opacity: hitArea.containsMouse && control.enabled ? 1 : 0.9
    }

    Rectangle {
        visible: control.badge
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.topMargin: -1
        anchors.rightMargin: -1
        width: 5
        height: 5
        radius: 2.5
        color: control.badgeColor
        z: 2
    }

    MouseArea {
        id: hitArea
        anchors.centerIn: parent
        width: 28
        height: 28
        enabled: control.enabled
        hoverEnabled: true
        cursorShape: control.enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
        onClicked: control.clicked()
    }
}
