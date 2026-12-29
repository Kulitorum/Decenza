import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

ProcedurePage {
    id: page

    objectName: "backflushPage"
    pageTitle: TranslationManager.translate("backflush.title", "Backflush")

    readonly property int runsDone: MaintenanceService.snapshot.backflushRunsDone
    readonly property bool flushing: MachineState.phase === MachineState.Phase.Flushing
    // The flush after the second run, which ends the procedure.
    property bool lastFlushDone: false
    onFlushingChanged: if (!flushing && run.finished) lastFlushDone = true

    // The profile numbers its cycles: "Pressure rise 2", "Pause 2".
    function cycleOf(name: string): int {
        const number = name.match(/\d+/)
        return number ? Number(number[0]) : 0
    }

    ownOperations: run.onMachine || run.running ? ["flushPage", "espressoPage"] : ["flushPage"]
    StackView.onRemoved: run.end()

    StandInRun {
        id: run
        profile: "cleaning_forward_flush_x5"
        active: page.StackView.status === StackView.Active
        finished: page.runsDone >= 2
    }

    steps: [
        TranslationManager.translate("backflush.step.clean", "Clean with detergent"),
        TranslationManager.translate("backflush.step.rinse", "Rinse and repeat"),
        TranslationManager.translate("backflush.step.flush", "Last flush")
    ]
    step: lastFlushDone ? steps.length : runsDone
    running: run.running || flushing
    icon: ["🧼", "💧", "🚿", "✅"][step] ?? ""

    heading: {
        if (flushing) return TranslationManager.translate("backflush.flushing", "Flushing")
        if (run.running)
            return run.step?.name ?? TranslationManager.translate("backflush.starting", "Starting the cleaning")
        return steps[step] ?? TranslationManager.translate("backflush.finished", "The group head is clean")
    }
    status: {
        if (!run.step) return ""
        return TranslationManager.translate("backflush.cycle", "Cycle %1 of %2")
            .arg(cycleOf(run.step.name)).arg(Math.max(...run.steps.map(step => cycleOf(step.name))))
    }
    progress: run.progress
    readings: {
        if (!running) return []
        const live = [
            {label: TranslationManager.translate("procedure.pressure", "Pressure (bar)"),
             value: DE1Device.pressure.toFixed(1), color: Theme.pressureColor},
            {label: TranslationManager.translate("procedure.flow", "Flow (mL/s)"),
             value: DE1Device.flow.toFixed(1), color: Theme.flowColor}]
        live.unshift(flushing
            ? {label: TranslationManager.translate("procedure.time", "Time"),
               value: MachineState.shotTime.toFixed(0) + " s"}
            : {label: TranslationManager.translate("procedure.timeLeft", "Time left"),
               value: clock(run.secondsLeft)})
        return live
    }
    instructions: {
        if (running) return ""
        const texts = [
            TranslationManager.translate("backflush.step.clean.text",
                "Put 3 g (half a teaspoon) of espresso machine detergent in a blind basket and lock the portafilter in. The cleaning takes about two and a half minutes."),
            TranslationManager.translate("backflush.step.rinse.text",
                "Take the portafilter out and flush until the water is clear. Rinse the basket, lock it in again without detergent, and run the cleaning again."),
            TranslationManager.translate("backflush.step.flush.text",
                "Take the portafilter out and flush for 20 seconds."),
            TranslationManager.translate("backflush.finished.text",
                "Your own profile is back on the machine.")]
        // With a group head controller only its buttons start the machine.
        return MachineControlService.appCanStart || lastFlushDone ? texts[step]
            : texts[step] + " " + TranslationManager.translate("backflush.groupHead",
                "Start the cleaning with the espresso button on the group head, and flush with its flush button.")
    }
    caution: {
        if (run.running)
            return TranslationManager.translate("backflush.leaveLocked",
                "Leave the portafilter locked in until the machine stops.")
        if (!running && runsDone > 0 && !lastFlushDone)
            return TranslationManager.translate("backflush.hot",
                "The portafilter comes out hot and may hold water with detergent.")
        return ""
    }
    notice: run.waiting
    problem: run.error

    actions: [
        AccessibleButton {
            Layout.fillWidth: true
            visible: page.running
            destructive: true
            text: TranslationManager.translate("common.button.stop", "Stop")
            accessibleName: text
            onClicked: run.stop()
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: MachineControlService.appCanStart && !page.running && !run.finished
            primary: true
            enabled: run.canRun
            text: TranslationManager.translate("backflush.run", "Run cleaning")
            accessibleName: text
            onClicked: run.start()
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: MachineControlService.appCanStart && !page.running && page.runsDone > 0
            primary: run.finished && !page.lastFlushDone
            enabled: run.canFlush
            text: TranslationManager.translate("backflush.flush", "Flush")
            accessibleName: text
            onClicked: run.flush()
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: run.finished && !page.running
            primary: page.lastFlushDone
            text: TranslationManager.translate("common.button.done", "Done")
            accessibleName: text
            onClicked: AppShell.dismissRequested()
        }
    ]
}
