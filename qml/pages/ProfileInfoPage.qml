import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import Decenza

T.Page {
    id: profileInfoPage
    // Declarative so it re-evaluates on a language change.
    readonly property string pageTitle: TranslationManager.translate("profileinfo.title", "Profile Info")

    objectName: "profileInfoPage"
    // suppressShotChart: this page draws its own graph, and the last-shot chart
    // background would put a second set of curves behind it.
    background: ThemedPageBackground { suppressShotChart: true }

    property string profileFilename: ""
    property string profileName: ""

    StackView.onActivated: info.load()

    ProfileInfoView {
        id: info
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: bottomBar.top
        anchors.topMargin: Theme.pageTopMargin
        anchors.leftMargin: Theme.standardMargin
        anchors.rightMargin: Theme.standardMargin
        profileFilename: profileInfoPage.profileFilename
        profileName: profileInfoPage.profileName
    }

    BottomBar {
        id: bottomBar
        title: TranslationManager.translate("profileinfo.title", "Profile Info")
        onBackClicked: AppShell.backRequested()
    }
}
