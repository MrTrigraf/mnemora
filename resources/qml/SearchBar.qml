import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Floating find and replace bar.
Rectangle {
    id: root

    signal closeRequested()

    implicitHeight: column.implicitHeight + 20
    color: theme.darkBackground
    border.width: 1
    border.color: theme.tint(theme.foreground, 0.18)
    radius: Math.min(6, theme.radius + 4)

    function focusSearchField() {
        searchField.forceActiveFocus()
        searchField.selectAll()
    }

    readonly property bool compact: width < Math.round(360 * Math.min(theme.textScale, 1.4))
    readonly property bool busy: controller.search.replaceAllRunning
    readonly property bool hasQuery: controller.search.query.length > 0
    readonly property string matchHint: {
        if (controller.search.scanning)
            return translator.t("search.scanning")
        if (!hasQuery)
            return ""
        if (controller.search.matchCount === 0)
            return translator.t("search.no_matches")
        return translator.t("search.matches").replace("%1", String(controller.search.matchCount))
    }

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 10
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            FindField {
                id: searchField
                Layout.fillWidth: true
                Layout.preferredHeight: Math.round(theme.textSize * 2.7)
                enabled: !root.busy
                text: controller.search.query
                placeholder: translator.t("search.placeholder")
                hint: root.matchHint
                hintColor: !controller.search.scanning && root.hasQuery
                           && controller.search.matchCount === 0
                           ? theme.red : theme.secondaryForeground
                onTextEdited: controller.search.setQuery(text)
                Keys.onReturnPressed: function(event) {
                    if (event.modifiers & Qt.ShiftModifier)
                        controller.search.findPrevious()
                    else
                        controller.search.findNext()
                    event.accepted = true
                }
                Keys.onEnterPressed: function(event) {
                    if (event.modifiers & Qt.ShiftModifier)
                        controller.search.findPrevious()
                    else
                        controller.search.findNext()
                    event.accepted = true
                }
                Keys.onEscapePressed: root.closeRequested()
                Keys.onTabPressed: if (controller.search.replaceMode)
                                       (root.compact ? replaceFieldCompact : replaceField).forceActiveFocus()
                Keys.onBacktabPressed: if (controller.search.replaceMode)
                                           (root.compact ? replaceFieldCompact : replaceField).forceActiveFocus()
            }

            BarButton {
                text: "Aa"
                checkable: true
                visible: !root.compact
                checked: controller.search.caseSensitive
                enabled: !root.busy
                tooltip: translator.t("search.case_sensitive")
                onClicked: controller.search.setCaseSensitive(!controller.search.caseSensitive)
            }

            BarButton {
                text: translator.t("search.whole_word_short")
                checkable: true
                visible: !root.compact
                checked: controller.search.wholeWord
                enabled: !root.busy
                tooltip: translator.t("search.whole_word")
                onClicked: controller.search.setWholeWord(!controller.search.wholeWord)
            }

            BarButton {
                text: "\u2191"
                visible: !root.compact
                enabled: !root.busy
                tooltip: translator.t("search.previous")
                onClicked: controller.search.findPrevious()
            }

            BarButton {
                text: "\u2193"
                visible: !root.compact
                enabled: !root.busy
                tooltip: translator.t("search.next")
                onClicked: controller.search.findNext()
            }

            BarButton {
                text: "\u2715"
                enabled: !root.busy
                tooltip: translator.t("search.close")
                onClicked: root.closeRequested()
            }
        }

        RowLayout {
            visible: root.compact
            Layout.fillWidth: true
            spacing: 6

            BarButton {
                Layout.fillWidth: true
                text: "Aa"
                checkable: true
                checked: controller.search.caseSensitive
                enabled: !root.busy
                tooltip: translator.t("search.case_sensitive")
                onClicked: controller.search.setCaseSensitive(!controller.search.caseSensitive)
            }

            BarButton {
                Layout.fillWidth: true
                text: translator.t("search.whole_word_short")
                checkable: true
                checked: controller.search.wholeWord
                enabled: !root.busy
                tooltip: translator.t("search.whole_word")
                onClicked: controller.search.setWholeWord(!controller.search.wholeWord)
            }

            BarButton {
                Layout.fillWidth: true
                text: "\u2191"
                enabled: !root.busy
                tooltip: translator.t("search.previous")
                onClicked: controller.search.findPrevious()
            }

            BarButton {
                Layout.fillWidth: true
                text: "\u2193"
                enabled: !root.busy
                tooltip: translator.t("search.next")
                onClicked: controller.search.findNext()
            }
        }

        RowLayout {
            visible: controller.search.replaceMode && !root.compact
            Layout.fillWidth: true
            spacing: 6

            FindField {
                id: replaceField
                Layout.fillWidth: true
                Layout.preferredHeight: Math.round(theme.textSize * 2.7)
                enabled: !root.busy
                text: controller.search.replacement
                placeholder: translator.t("search.replace_placeholder")
                onTextEdited: controller.search.setReplacement(text)
                Keys.onReturnPressed: function(event) {
                    controller.search.replaceCurrent()
                    event.accepted = true
                }
                Keys.onEnterPressed: function(event) {
                    controller.search.replaceCurrent()
                    event.accepted = true
                }
                Keys.onEscapePressed: root.closeRequested()
                Keys.onTabPressed: searchField.forceActiveFocus()
                Keys.onBacktabPressed: searchField.forceActiveFocus()
            }

            DialogButton {
                text: translator.t("search.replace")
                enabled: !root.busy && root.hasQuery
                onClicked: controller.search.replaceCurrent()
            }

            DialogButton {
                text: translator.t("search.replace_all")
                enabled: !root.busy && root.hasQuery
                onClicked: controller.search.requestReplaceAll()
            }
        }

        ColumnLayout {
            visible: controller.search.replaceMode && root.compact
            Layout.fillWidth: true
            spacing: 6

            FindField {
                id: replaceFieldCompact
                Layout.fillWidth: true
                Layout.preferredHeight: Math.round(theme.textSize * 2.7)
                enabled: !root.busy
                text: controller.search.replacement
                placeholder: translator.t("search.replace_placeholder")
                onTextEdited: controller.search.setReplacement(text)
                Keys.onReturnPressed: function(event) {
                    controller.search.replaceCurrent()
                    event.accepted = true
                }
                Keys.onEnterPressed: function(event) {
                    controller.search.replaceCurrent()
                    event.accepted = true
                }
                Keys.onEscapePressed: root.closeRequested()
                Keys.onTabPressed: searchField.forceActiveFocus()
                Keys.onBacktabPressed: searchField.forceActiveFocus()
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 6

                DialogButton {
                    Layout.fillWidth: true
                    text: translator.t("search.replace")
                    enabled: !root.busy && root.hasQuery
                    onClicked: controller.search.replaceCurrent()
                }

                DialogButton {
                    Layout.fillWidth: true
                    text: translator.t("search.replace_all")
                    enabled: !root.busy && root.hasQuery
                    onClicked: controller.search.requestReplaceAll()
                }
            }
        }

        RowLayout {
            visible: root.busy
            Layout.fillWidth: true
            spacing: 8

            Text {
                textFormat: Text.PlainText
                text: translator.t("search.replacing")
                color: theme.foreground
                font.pixelSize: theme.textSize
            }

            ProgressBar {
                indeterminate: true
                Layout.fillWidth: true
                Layout.preferredHeight: 4
                Layout.alignment: Qt.AlignVCenter
            }

            BarButton {
                text: translator.t("search.cancel")
                onClicked: controller.search.cancelReplaceAllRun()
            }
        }
    }
}
