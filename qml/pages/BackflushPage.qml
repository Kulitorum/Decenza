import QtQuick
import QtQuick.Layouts
import Decenza

ProcedurePage {
    id: page

    objectName: "backflushPage"
    pageTitle: TranslationManager.translate("backflush.title", "Backflush")

    readonly property int runsDone: MaintenanceService.snapshot.backflushRunsDone
    readonly property bool flushing: MachineState.phase === MachineState.Phase.Flushing
    // The flush after the second run ends the procedure. The user's own flush may be shorter, so
    // several add up.
    readonly property int lastFlushSeconds: 20
    property real flushedSeconds: 0
    property real _thisFlush: 0
    readonly property int flushLeft: Math.max(0, Math.round(lastFlushSeconds - flushedSeconds - _thisFlush))
    readonly property bool lastFlushDone: !flushing && flushLeft === 0
    onFlushingChanged: {
        flushedSeconds += _thisFlush
        _thisFlush = 0
    }
    Connections {
        target: MachineState
        function onShotTimeChanged() {
            if (page.flushing && run.finished) page._thisFlush = MachineState.shotTime
        }
    }

    // The profile numbers its cycles: "Pressure rise 2", "Pause 2".
    function cycleOf(name: string): int {
        const number = name.match(/\d+/)
        return number ? Number(number[0]) : 0
    }

    StandInRun {
        id: run
        profile: "cleaning_forward_flush_x5"
        procedure: page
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
    progress: flushing && run.finished ? 1 - flushLeft / lastFlushSeconds : run.progress
    readings: {
        if (!running) return []
        const live = [
            {label: TranslationManager.translate("procedure.pressure", "Pressure (bar)"),
             value: DE1Device.pressure.toFixed(1), color: Theme.pressureColor},
            {label: TranslationManager.translate("procedure.flow", "Flow (mL/s)"),
             value: DE1Device.flow.toFixed(1), color: Theme.flowColor}]
        live.unshift(flushing
            ? {label: TranslationManager.translate("procedure.time", "Time"),
               value: clock(MachineState.shotTime)}
            : {label: TranslationManager.translate("procedure.timeLeft", "Time left"),
               value: clock(run.secondsLeft)})
        return live
    }
    instructions: {
        if (running) return ""
        const texts = [
            TranslationManager.translate("backflush.step.clean.instructions",
                "Put 3 g (half a teaspoon) of espresso machine detergent in a blind basket and lock the portafilter in. The whole backflush takes about seven minutes: two cleaning runs of two and a half minutes, with rinsing after each."),
            TranslationManager.translate("backflush.step.rinse.text",
                "Take the portafilter out and flush until the water is clear. Rinse the basket, lock it in again without detergent, and run the cleaning again."),
            flushedSeconds > 0
                ? TranslationManager.translate("backflush.step.flush.more", "Flush for another %1 seconds.").arg(flushLeft)
                : TranslationManager.translate("backflush.step.flush.text",
                    "Take the portafilter out and flush for 20 seconds."),
            TranslationManager.translate("backflush.finished.text",
                "Your own profile is back on the machine.")]
        // With a group head controller only its buttons start the machine.
        if (MachineControlService.appCanStart || lastFlushDone) return texts[step]
        // After the last run its espresso button starts the user's own profile again.
        return texts[step] + " " + (run.finished
            ? TranslationManager.translate("backflush.groupHead.flush", "Use the flush button on the group head.")
            : TranslationManager.translate("backflush.groupHead",
                "Start the cleaning with the espresso button on the group head, and flush with its flush button."))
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
    notice: running || lastFlushDone ? "" : run.waiting
    property string setupError: ""
    problem: run.error || setupError

    PreferenceWrite {
        id: preferenceWrite
        domain: "hardware"
        onFailed: message => page.setupError = message
    }

    Rectangle {
        Layout.fillWidth: true
        visible: !page.running && !page.following && page.step === 0
        implicitHeight: setup.implicitHeight + 2 * Theme.scaled(12)
        radius: Theme.scaled(10)
        color: Theme.insetBackgroundColor

        ColumnLayout {
            id: setup
            anchors.fill: parent
            anchors.margins: Theme.scaled(12)
            spacing: Theme.spacingSmall

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingMedium

                Text {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("settings.maintenance.backflush.reminder", "Backflush reminder")
                    color: Theme.textColor
                    font: Theme.bodyFont
                    wrapMode: Text.WordWrap
                    Accessible.ignored: true
                }

                ValueInput {
                    Layout.preferredWidth: Theme.scaled(200)
                    from: 0
                    to: 200
                    stepSize: 5
                    enabled: preferenceWrite.connected
                    saving: preferenceWrite.busy
                    value: preferenceWrite.displayedValue("backflushReminderShots",
                                                          MaintenanceService.snapshot.backflushReminderShots)
                    displayText: effectiveValue === 0
                        ? TranslationManager.translate("settings.preferences.never", "Never")
                        : TranslationManager.translate("settings.maintenance.backflush.count", "%1 shots").arg(effectiveValue)
                    accessibleName: TranslationManager.translate("settings.maintenance.backflush.reminder", "Backflush reminder")
                    onValueCommitted: newValue => {
                        page.setupError = ""
                        preferenceWrite.submit("backflushReminderShots", newValue)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingMedium

                Text {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("settings.maintenance.backflush.since", "%1 shots since the last cleaning")
                        .arg(MaintenanceService.snapshot.shotsSinceCleaning)
                    color: Theme.textColor
                    font: Theme.bodyFont
                    wrapMode: Text.WordWrap
                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                }

                AccessibleButton {
                    Layout.preferredWidth: Theme.scaled(200)
                    subtle: true
                    enabled: preferenceWrite.ready && MaintenanceService.snapshot.shotsSinceCleaning > 0
                    text: TranslationManager.translate("backflush.resetCount", "Reset count")
                    accessibleName: TranslationManager.translate("settings.maintenance.backflush.resetAccessible", "Reset backflush count")
                    onClicked: {
                        page.setupError = ""
                        preferenceWrite.submit("shotsSinceCleaning", 0)
                    }
                }
            }
        }
    }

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
            visible: MachineControlService.appCanStart && !page.running && page.runsDone > 0
            primary: run.finished && !page.lastFlushDone
            enabled: run.canFlush
            text: TranslationManager.translate("backflush.flush", "Flush")
            accessibleName: text
            onClicked: run.flush()
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: MachineControlService.appCanStart && !page.running && !run.finished && !page.lastFlushDone
            primary: true
            enabled: run.canRun
            text: TranslationManager.translate("backflush.run", "Run cleaning")
            accessibleName: text
            onClicked: run.start()
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: (run.finished || page.lastFlushDone) && !page.running
            primary: page.lastFlushDone
            text: TranslationManager.translate("common.button.done", "Done")
            accessibleName: text
            onClicked: AppShell.dismissRequested()
        }
    ]
}
