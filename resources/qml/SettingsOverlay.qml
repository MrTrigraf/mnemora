import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Settings in the Folio manner: a centered card with an accent edge,
// hairline sections and immediate apply.
Rectangle {
    id: root

    signal closeRequested()
    signal helpRequested()

    anchors.fill: parent
    color: theme.tint(Qt.black, 0.58)
    focus: true

    onVisibleChanged: {
        if (visible)
            forceActiveFocus()
    }

    Keys.onEscapePressed: function(event) {
        root.closeRequested()
        event.accepted = true
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: function(wheel) { wheel.accepted = true }
    }

    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, Math.round(620 * theme.textScale))
        height: Math.min(parent.height - 48, Math.max(240, Math.ceil(content.implicitHeight) + 48))
        color: theme.background
        border.width: 1
        border.color: theme.tint(theme.accent, 0.5)
        radius: Math.min(6, theme.radius)

        Flickable {
            id: flick
            anchors.fill: parent
            anchors.margins: 24
            clip: true
            contentWidth: width
            contentHeight: content.implicitHeight
            boundsBehavior: Flickable.StopAtBounds

            ScrollBar.vertical: ThinScrollBar {
                ratio: flick.visibleArea.heightRatio
            }

            ColumnLayout {
                id: content
                width: flick.width
                spacing: 14

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: translator.t("settings.title")
                        color: theme.brightForeground
                        font.pixelSize: Math.round(theme.textSize * 1.4)
                        font.weight: Font.DemiBold
                    }

                    FooterIconButton {
                        iconName: "close"
                        iconColor: theme.secondaryForeground
                        opacity: 0.8
                        tooltip: translator.t("settings.close")
                        onClicked: root.closeRequested()
                    }
                }

                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: translator.t("settings.interface")
                    color: theme.secondaryForeground
                    opacity: 0.65
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    font.weight: Font.DemiBold
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 14

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3

                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: translator.t("settings.text_size")
                            color: theme.foreground
                            font.pixelSize: theme.textSize
                        }

                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: translator.t("settings.text_size_hint")
                            color: theme.secondaryForeground
                            opacity: 0.72
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            wrapMode: Text.WordWrap
                        }
                    }

                    Row {
                        Layout.alignment: Qt.AlignVCenter
                        spacing: 4

                        FooterIconButton {
                            enabled: settings.textScale > 0.7001
                            iconName: "minus"
                            iconColor: theme.secondaryForeground
                            opacity: enabled ? 0.85 : 0.3
                            tooltip: translator.t("settings.zoom_out")
                            onClicked: settings.zoomOut()
                        }

                        Text {
                            width: 54
                            height: 24
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            text: Math.round(settings.textScale * 100) + "%"
                            textFormat: Text.PlainText
                            color: theme.brightForeground
                            font.pixelSize: theme.textSize
                        }

                        FooterIconButton {
                            enabled: settings.textScale < 1.9999
                            iconName: "plus"
                            iconColor: theme.secondaryForeground
                            opacity: enabled ? 0.85 : 0.3
                            tooltip: translator.t("settings.zoom_in")
                            onClicked: settings.zoomIn()
                        }

                        BarButton {
                            text: translator.t("settings.reset")
                            tooltip: "Ctrl+0"
                            enabled: Math.abs(settings.textScale - 1.0) > 0.001
                            onClicked: settings.resetZoom()
                        }
                    }
                }

                SettingToggle {
                    Layout.fillWidth: true
                    title: translator.t("settings.line_numbers_markdown")
                    hint: translator.t("settings.line_numbers_markdown_hint")
                    checked: settings.showLineNumbersMarkdown
                    onToggled: function(value) { settings.setShowLineNumbersMarkdown(value) }
                }

                SettingToggle {
                    Layout.fillWidth: true
                    title: translator.t("settings.line_numbers_code")
                    hint: translator.t("settings.line_numbers_code_hint")
                    checked: settings.showLineNumbersCode
                    onToggled: function(value) { settings.setShowLineNumbersCode(value) }
                }

                SettingToggle {
                    Layout.fillWidth: true
                    title: translator.t("settings.markdown_preview")
                    hint: translator.t("settings.markdown_preview_hint")
                    checked: settings.markdownPreviewDefault
                    onToggled: function(value) { settings.setMarkdownPreviewDefault(value) }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: theme.tint(theme.foreground, 0.1)
                }

                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: translator.t("settings.theme")
                    color: theme.secondaryForeground
                    opacity: 0.65
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    font.weight: Font.DemiBold
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3

                        Text {
                            Layout.fillWidth: true
                            text: theme.name
                            textFormat: Text.PlainText
                            color: theme.brightForeground
                            font.pixelSize: theme.textSize
                            elide: Text.ElideRight
                        }

                        Text {
                            Layout.fillWidth: true
                            text: theme.usingFallback
                                  ? translator.t("settings.theme_builtin")
                                  : translator.t("settings.theme_external") + " · " + theme.source
                            textFormat: Text.PlainText
                            color: theme.secondaryForeground
                            opacity: 0.7
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            elide: Text.ElideMiddle
                        }

                        Text {
                            Layout.fillWidth: true
                            visible: theme.warning.length > 0
                            text: theme.warning
                            textFormat: Text.PlainText
                            color: theme.yellow
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            wrapMode: Text.Wrap
                        }
                    }

                    BarButton {
                        text: translator.t("settings.theme_reload")
                        onClicked: theme.reload()
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: theme.tint(theme.foreground, 0.1)
                }

                Text {
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    text: translator.t("settings.vault")
                    color: theme.secondaryForeground
                    opacity: 0.65
                    font.pixelSize: Math.max(10, theme.textSize - 1)
                    font.weight: Font.DemiBold
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3

                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: translator.t("settings.recent_folders")
                            color: theme.foreground
                            font.pixelSize: theme.textSize
                        }

                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: translator.t("settings.recent_folders_count")
                                  .replace("%1", String(settings.recentFolders.length))
                            color: theme.secondaryForeground
                            opacity: 0.72
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                        }
                    }

                    BarButton {
                        text: translator.t("settings.clear_recent")
                        tooltip: translator.t("settings.clear_recent")
                        enabled: settings.recentFolders.length > 0
                        onClicked: settings.clearRecentFolders()
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: theme.tint(theme.foreground, 0.1)
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 3

                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: "Mnemora"
                            color: theme.brightForeground
                            font.pixelSize: theme.textSize
                            font.weight: Font.DemiBold
                        }

                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            text: translator.t("settings.about_hint")
                            color: theme.secondaryForeground
                            opacity: 0.72
                            font.pixelSize: Math.max(10, theme.textSize - 1)
                            wrapMode: Text.WordWrap
                        }
                    }

                    Text {
                        textFormat: Text.PlainText
                        text: appVersion
                        color: theme.secondaryForeground
                        opacity: 0.65
                        font.pixelSize: theme.textSize
                    }

                    BarButton {
                        text: translator.t("settings.help")
                        onClicked: root.helpRequested()
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    spacing: 8

                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        text: translator.t("settings.footer_hint")
                        color: theme.secondaryForeground
                        opacity: 0.45
                        font.pixelSize: Math.max(10, theme.textSize - 1)
                        elide: Text.ElideRight
                    }

                    DialogButton {
                        primary: true
                        text: translator.t("settings.close")
                        onClicked: root.closeRequested()
                    }
                }
            }
        }
    }
}
