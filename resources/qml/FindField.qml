import QtQuick

// A compact text field at the text size, for the find bar and dialogs.
// From Plain (MIT, David Heinemeier Hansson).
TextInput {
    id: field

    property string placeholder
    property string hint
    property color hintColor: theme.secondaryForeground

    readonly property real endPadding: hint.length > 0 ? hintLabel.implicitWidth + 18 : 10
    leftPadding: LayoutMirroring.enabled ? endPadding : 10
    rightPadding: LayoutMirroring.enabled ? 10 : endPadding
    topPadding: 0
    bottomPadding: 0
    verticalAlignment: TextInput.AlignVCenter
    clip: true
    selectByMouse: true
    font.pixelSize: theme.textSize
    color: theme.foreground
    selectionColor: theme.tint(theme.accent, 0.35)
    selectedTextColor: theme.brightForeground
    opacity: enabled ? 1 : 0.5

    Rectangle {
        z: -1
        anchors.fill: parent
        color: theme.background
        radius: theme.radius
        border.width: 1
        border.color: field.activeFocus ? theme.accent : theme.tint(theme.foreground, 0.2)
    }

    Text {
        anchors.fill: parent
        leftPadding: field.leftPadding
        verticalAlignment: Text.AlignVCenter
        text: field.placeholder
        font: field.font
        color: theme.secondaryForeground
        visible: field.text.length === 0 && field.preeditText.length === 0
    }

    Text {
        id: hintLabel
        anchors.right: parent.right
        anchors.rightMargin: 10
        anchors.verticalCenter: parent.verticalCenter
        text: field.hint
        font: field.font
        color: field.hintColor
    }
}
