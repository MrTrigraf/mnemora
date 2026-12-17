import QtQuick
import QtQuick.Controls

AbstractButton {
    id: root

    property bool primary: false
    property bool compact: false
    property bool quiet: false

    implicitHeight: compact ? 32 : 44
    implicitWidth: compact ? 80 : 320
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus

    contentItem: Text {
        text: root.text
        color: {
            if (!root.enabled)
                return theme.muted
            if (root.primary)
                return theme.accentForeground
            return theme.foreground
        }
        font.pixelSize: root.compact ? 13 : 15
        font.weight: Font.Medium
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }

    background: Rectangle {
        radius: 6
        color: {
            if (root.primary) {
                if (root.down)
                    return Qt.darker(theme.accent, 1.12)
                if (root.hovered)
                    return Qt.lighter(theme.accent, 1.08)
                return theme.accent
            }
            if (root.quiet) {
                if (root.checked)
                    return theme.selection
                if (root.down)
                    return theme.surfaceAlt
                if (root.hovered)
                    return theme.surface
                return "transparent"
            }
            if (root.down)
                return theme.surfaceAlt
            return theme.surface
        }
        border.width: root.activeFocus || (root.quiet && root.checked) ? 2 : 1
        border.color: root.activeFocus || (root.quiet && root.checked) ? theme.accent
                                       : (root.primary ? theme.accent : theme.border)
        opacity: root.enabled ? 1.0 : 0.55
    }
}
