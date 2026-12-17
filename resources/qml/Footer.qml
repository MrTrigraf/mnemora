import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The quiet strip under the text, laid out like Plain's: the file's path
// on the left and the actions on the right. No background of its own.
Item {
    id: footer

    property string pathText: ""
    property string modeText: ""
    property bool showHomeButton: false
    property bool showSidebarButton: false
    property bool showSaveButton: true
    property bool modified: false
    property bool showGitButtons: false
    property bool gitAvailable: false
    property bool gitBusy: false
    property bool gitDirty: false
    property bool gitConflict: false

    signal homeRequested()
    signal sidebarRequested()
    signal saveRequested()
    signal openRequested()
    signal helpRequested()
    signal gitDiffRequested()
    signal gitCommitRequested()
    signal gitPullRequested()
    signal gitPushRequested()
    signal gitRefreshRequested()

    implicitHeight: 32

    readonly property color muted: theme.secondaryForeground

    RowLayout {
        anchors.left: parent.left
        anchors.right: actions.left
        anchors.leftMargin: 14
        anchors.rightMargin: 16
        anchors.verticalCenter: parent.verticalCenter
        spacing: 8

        FooterIconButton {
            visible: footer.showHomeButton
            iconName: "home"
            iconColor: footer.muted
            opacity: 0.55
            tooltip: translator.t("footer.home")
            onClicked: footer.homeRequested()
        }

        FooterIconButton {
            visible: footer.showSidebarButton
            iconName: "sidebar"
            iconColor: footer.muted
            opacity: 0.55
            tooltip: translator.t("footer.files")
            onClicked: footer.sidebarRequested()
        }

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 16

            Row {
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                spacing: 8

                Text {
                    id: path
                    width: Math.min(implicitWidth, Math.max(0, parent.parent.width - (mode.visible ? mode.implicitWidth + 8 : 0)))
                    height: 16
                    verticalAlignment: Text.AlignVCenter
                    elide: Text.ElideMiddle
                    textFormat: Text.PlainText
                    text: footer.pathText.length > 0 ? footer.pathText : translator.t("footer.untitled")
                    color: footer.muted
                    opacity: 0.55
                    font.pixelSize: theme.textSize
                }

                Text {
                    id: mode
                    height: 16
                    verticalAlignment: Text.AlignVCenter
                    visible: text.length > 0
                    text: footer.modeText
                    color: footer.muted
                    opacity: 0.55
                    font.pixelSize: theme.textSize
                }
            }
        }
    }

    Row {
        id: actions
        anchors.right: parent.right
        anchors.rightMargin: 14
        anchors.verticalCenter: parent.verticalCenter
        spacing: 12

        FooterIconButton {
            visible: footer.showGitButtons
            enabled: footer.gitAvailable && !footer.gitBusy
            iconName: "git-diff"
            iconColor: footer.gitDirty ? theme.foreground : footer.muted
            opacity: footer.gitAvailable && !footer.gitBusy ? (footer.gitDirty ? 0.9 : 0.55) : 0.3
            badge: footer.gitAvailable && footer.gitDirty
            badgeColor: footer.gitConflict ? theme.conflict : theme.accent
            tooltip: footer.gitAvailable ? translator.t("footer.git_diff") : translator.t("git.no_repo")
            onClicked: footer.gitDiffRequested()
        }

        FooterIconButton {
            visible: footer.showGitButtons
            enabled: footer.gitAvailable && !footer.gitBusy
            iconName: "git-commit"
            iconColor: footer.muted
            opacity: footer.gitAvailable && !footer.gitBusy ? 0.55 : 0.3
            tooltip: footer.gitAvailable ? translator.t("footer.git_commit") : translator.t("git.no_repo")
            onClicked: footer.gitCommitRequested()
        }

        FooterIconButton {
            visible: footer.showGitButtons
            enabled: footer.gitAvailable && !footer.gitBusy
            iconName: "git-pull"
            iconColor: footer.muted
            opacity: footer.gitAvailable && !footer.gitBusy ? 0.55 : 0.3
            tooltip: footer.gitAvailable ? translator.t("footer.git_pull") : translator.t("git.no_repo")
            onClicked: footer.gitPullRequested()
        }

        FooterIconButton {
            visible: footer.showGitButtons
            enabled: footer.gitAvailable && !footer.gitBusy
            iconName: "git-push"
            iconColor: footer.muted
            opacity: footer.gitAvailable && !footer.gitBusy ? 0.55 : 0.3
            tooltip: footer.gitAvailable ? translator.t("footer.git_push") : translator.t("git.no_repo")
            onClicked: footer.gitPushRequested()
        }

        FooterIconButton {
            visible: footer.showGitButtons
            enabled: footer.gitAvailable && !footer.gitBusy
            iconName: "git-refresh"
            iconColor: footer.muted
            opacity: footer.gitAvailable && !footer.gitBusy ? 0.55 : 0.3
            tooltip: footer.gitAvailable ? translator.t("footer.git_refresh") : translator.t("git.no_repo")
            onClicked: footer.gitRefreshRequested()
        }

        FooterIconButton {
            visible: footer.showSaveButton
            iconName: "save"
            iconColor: footer.modified ? theme.foreground : footer.muted
            opacity: footer.modified ? 0.9 : 0.55
            tooltip: translator.t("footer.save")
            onClicked: footer.saveRequested()
        }

        FooterIconButton {
            iconName: "open"
            iconColor: footer.muted
            opacity: 0.55
            tooltip: translator.t("footer.open")
            onClicked: footer.openRequested()
        }

        FooterIconButton {
            iconName: "help"
            iconColor: footer.muted
            opacity: 0.55
            tooltip: translator.t("footer.help")
            onClicked: footer.helpRequested()
        }
    }
}
