import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtQuick.Layouts
import Decenza

// The frame of a procedure on the connected machine that only the user starts: what to do next,
// what the machine is doing, what went wrong, Start and Stop. The machine's own reports decide
// what is shown, so a page opened halfway shows where the machine is.
T.Page {
    id: page

    // Its key in MachineFeaturesService.
    required property string feature
    required property string pageTitle
    // The step the user is at, and what to do in it.
    required property string heading
    required property string instructions
    required property bool running
    // Whether to ask the machine again every second.
    property bool polls: running
    // While running.
    required property string status
    property string problem: ""
    // Empty: no such button.
    property string startText: ""
    property string stopText: ""
    property string stopAccessibleName: stopText
    // Between the instructions and the buttons.
    default property alias content: extra.data

    readonly property var machine: write.snapshot
    readonly property string _blocked: {
        if (machine.blocked === undefined)
            return TranslationManager.translate("machineProcedure.disconnected", "The machine is not connected.")
        switch (machine.blocked) {
        case "": return ""
        case "asleep": return TranslationManager.translate("machineProcedure.asleep", "The machine is asleep. Wake it first.")
        case "heating": return TranslationManager.translate("machineProcedure.heating", "The machine is heating. Wait until it is ready.")
        default: return TranslationManager.translate("machineProcedure.busy", "The machine is busy. Wait until it is done.")
        }
    }
    // A request the machine never got to, so it has no problem to report for it.
    property string _notSent: ""

    function submit(operation: string, args: var): void {
        _notSent = ""
        write.submit(operation, args)
    }
    function stop(operation: string): void {
        _notSent = ""
        write.submitNow(operation, {})
    }

    signal startRequested()
    signal stopRequested()

    background: ThemedPageBackground {}
    focus: true
    StackView.onActivated: {
        MachineFeaturesService.poll(page.feature)
        page.forceActiveFocus()
    }

    onHeadingChanged: AccessibilityManager.announce(heading)
    onProblemChanged: if (problem.length > 0) AccessibilityManager.announce(problem, true)

    MachineFeatureWrite {
        id: write
        feature: page.feature
        onFailed: message => page._notSent = message
    }

    Timer {
        interval: 1000
        repeat: true
        running: page.visible && page.polls
        onTriggered: MachineFeaturesService.poll(page.feature)
    }

    ScrollView {
        anchors.fill: parent
        anchors.margins: Theme.standardMargin
        anchors.topMargin: Theme.pageTopMargin
        anchors.bottomMargin: Theme.scaled(80)
        rightPadding: effectiveScrollBarWidth
        contentWidth: availableWidth
        clip: true

        ColumnLayout {
            width: parent.width

            Rectangle {
                Layout.fillWidth: true
                Layout.maximumWidth: Theme.scaled(600)
                Layout.alignment: Qt.AlignHCenter
                implicitHeight: card.implicitHeight + 2 * Theme.scaled(16)
                color: Theme.cardBackgroundColor
                radius: Theme.cardRadius

                ColumnLayout {
                    id: card
                    anchors.fill: parent
                    anchors.margins: Theme.scaled(16)
                    spacing: Theme.scaled(12)

                    Text {
                        Layout.fillWidth: true
                        text: page.heading
                        color: Theme.textColor
                        font: Theme.subtitleFont
                        wrapMode: Text.WordWrap
                        Accessible.role: Accessible.Heading
                        Accessible.name: text
                    }

                    Text {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: page.instructions
                        color: Theme.textSecondaryColor
                        font: Theme.bodyFont
                        wrapMode: Text.WordWrap
                        Accessible.role: Accessible.StaticText
                        Accessible.name: text
                    }

                    ColumnLayout {
                        id: extra
                        Layout.fillWidth: true
                        spacing: Theme.scaled(8)
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: page.running
                        spacing: Theme.scaled(12)

                        BusyIndicator {
                            Layout.preferredWidth: Theme.scaled(32)
                            Layout.preferredHeight: Theme.scaled(32)
                            running: page.running
                            Accessible.ignored: true
                        }

                        Text {
                            id: statusText
                            Layout.fillWidth: true
                            text: page.status
                            color: Theme.textColor
                            font: Theme.bodyFont
                            wrapMode: Text.WordWrap
                            Accessible.role: Accessible.StaticText
                            Accessible.name: text
                            Accessible.focusable: true
                            onActiveFocusChanged: LiveAnnouncer.readoutFocusChanged(statusText)
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        visible: text.length > 0 && !page.running
                        text: page.problem || page._notSent
                        color: Theme.errorColor
                        font: Theme.bodyFont
                        wrapMode: Text.WordWrap
                        Accessible.role: Accessible.StaticText
                        Accessible.name: text
                    }

                    Text {
                        Layout.fillWidth: true
                        visible: startButton.visible && text.length > 0
                        text: page._blocked
                        color: Theme.warningColor
                        font: Theme.bodyFont
                        wrapMode: Text.WordWrap
                        Accessible.role: Accessible.StaticText
                        Accessible.name: text
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(12)

                        AccessibleButton {
                            id: startButton
                            Layout.fillWidth: true
                            primary: true
                            visible: page.startText.length > 0 && !page.running
                            enabled: write.ready && page._blocked.length === 0
                            text: page.startText
                            accessibleName: page.startText
                            onClicked: page.startRequested()
                        }

                        AccessibleButton {
                            Layout.fillWidth: true
                            visible: page.stopText.length > 0
                            enabled: write.connected
                            text: page.stopText
                            accessibleName: page.stopAccessibleName
                            onClicked: page.stopRequested()
                        }
                    }
                }
            }
        }
    }

    BottomBar {
        title: page.pageTitle
        onBackClicked: AppShell.dismissRequested()
    }
}
