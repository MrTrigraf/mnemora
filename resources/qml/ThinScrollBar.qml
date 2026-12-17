import QtQuick
import QtQuick.Controls

// A slim scrollbar in the theme's text color, shown whenever there's more.
// From Plain (MIT, David Heinemeier Hansson).
ScrollBar {
    id: bar

    property real ratio: 1

    policy: ratio < 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
    padding: 2
    minimumSize: 0.05

    contentItem: Rectangle {
        implicitWidth: 6
        implicitHeight: 6
        radius: 3
        color: theme.tint(theme.foreground, bar.pressed ? 0.4 : bar.hovered ? 0.3 : 0.18)
    }
    background: Item {}
}
