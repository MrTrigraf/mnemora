import QtQuick

// A compact text field at the text size, for the find bar and dialogs.
// From Plain (MIT, David Heinemeier Hansson).
FocusScope {
    id: root

    property alias text: input.text
    property alias cursorPosition: input.cursorPosition
    property alias echoMode: input.echoMode
    property alias font: input.font
    property string placeholder
    property string hint
    property color hintColor: theme.secondaryForeground

    readonly property real endPadding: hint.length > 0 ? hintLabel.implicitWidth + 18 : 10

    signal accepted()
    signal textEdited()
    signal emptyBackspacePressed(var event)

    opacity: enabled ? 1 : 0.5

    function forceActiveFocus(reason) {
        input.forceActiveFocus(reason)
    }

    function selectAll() {
        input.selectAll()
    }

    function select(start, end) {
        input.select(start, end)
    }

    Rectangle {
        anchors.fill: parent
        color: theme.background
        radius: theme.radius
        border.width: 1
        border.color: input.activeFocus ? theme.accent : theme.tint(theme.foreground, 0.2)
    }

    TextInput {
        id: input
        anchors.fill: parent

        leftPadding: LayoutMirroring.enabled ? root.endPadding : 10
        rightPadding: LayoutMirroring.enabled ? 10 : root.endPadding
        topPadding: 0
        bottomPadding: 0
        verticalAlignment: TextInput.AlignVCenter
        clip: true
        selectByMouse: true
        font.pixelSize: theme.textSize
        color: theme.foreground
        selectionColor: theme.tint(theme.accent, 0.35)
        selectedTextColor: theme.brightForeground

        onTextEdited: root.textEdited()
        onAccepted: root.accepted()
        Keys.onPressed: function(event) {
            if (event.key === Qt.Key_Backspace && input.text.length === 0)
                root.emptyBackspacePressed(event)
        }
    }

    Text {
        textFormat: Text.PlainText
        anchors.fill: parent
        leftPadding: input.leftPadding
        verticalAlignment: Text.AlignVCenter
        text: root.placeholder
        font: input.font
        color: theme.secondaryForeground
        visible: root.text.length === 0 && input.preeditText.length === 0
    }

    Text {
        textFormat: Text.PlainText
        id: hintLabel
        anchors.right: parent.right
        anchors.rightMargin: 10
        anchors.verticalCenter: parent.verticalCenter
        text: root.hint
        font: input.font
        color: root.hintColor
    }
}
