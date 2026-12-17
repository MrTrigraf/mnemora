import QtQuick

// Every dialog's panel: the theme's background, a quiet border, theme corners.
Rectangle {
    color: theme.background
    border.width: 1
    border.color: theme.tint(theme.foreground, 0.16)
    radius: theme.radius
}
