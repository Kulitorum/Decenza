import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// A ProcedurePage for a feature of the connected machine that only the user starts. The machine's
// own reports decide what is shown, so a page opened halfway shows where the machine is.
ProcedurePage {
    id: page

    // Its key in MachineFeaturesService.
    required property string feature
    // Whether to ask the machine again every second.
    property bool polls: running
    property string machineProblem: ""
    // Empty: no such button.
    property string startText: ""
    property string stopText: ""
    property string stopAccessibleName: stopText

    readonly property var machine: write.snapshot
    readonly property bool _finished: step === steps.length && !running
    readonly property bool _canStart: startText.length > 0 && !running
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

    signal startRequested()
    signal stopRequested()

    problem: running ? "" : machineProblem || _notSent
    notice: _canStart ? _blocked : ""
    StackView.onActivating: MachineFeaturesService.poll(page.feature)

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

    actions: [
        AccessibleButton {
            Layout.fillWidth: true
            destructive: page.running
            visible: page.stopText.length > 0
            enabled: write.connected
            text: page.stopText
            accessibleName: page.stopAccessibleName
            onClicked: page.stopRequested()
        },
        AccessibleButton {
            Layout.fillWidth: true
            primary: !page._finished
            visible: page._canStart
            enabled: write.ready && page._blocked.length === 0
            text: page.startText
            accessibleName: page.startText
            onClicked: page.startRequested()
        },
        AccessibleButton {
            Layout.fillWidth: true
            primary: true
            visible: page._finished
            text: TranslationManager.translate("common.button.done", "Done")
            accessibleName: text
            onClicked: AppShell.dismissRequested()
        }
    ]
}
