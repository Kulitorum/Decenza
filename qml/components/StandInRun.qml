pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import Decenza

// Runs of a built-in profile that stands in on the machine while `procedure` is open, so the user's own
// setup never changes. Started here or at the group head; the host puts the user's profile back.
QtObject {
    id: run

    required property string profile
    required property ProcedurePage procedure
    // The page is on top.
    readonly property bool active: procedure.StackView.status === StackView.Active && profile.length > 0
    // No further run is wanted.
    property bool finished: false

    readonly property var _host: MaintenanceService.snapshot
    readonly property bool onMachine: _host.standIn === profile
    readonly property bool running: _host.standInRunning === true
    readonly property bool canRun: active && onMachine && waiting.length === 0 && _host.canStartFromApp === true
    readonly property bool canFlush: active && _host.canStartFromApp === true
    readonly property var steps: _host.standInSteps ?? []
    readonly property alias error: request.error

    // Undefined between runs and while the machine preheats.
    readonly property int stepIndex: running ? MachineControlService.currentFrameIndex : -1
    readonly property var step: steps[stepIndex]
    readonly property real totalSeconds: secondsFrom(0)
    // Counted within the step the machine is at, since a step can end early.
    readonly property real secondsLeft: step
        ? secondsFrom(stepIndex + 1) + Math.max(0, step.seconds - Math.max(0, MachineState.shotTime - _stepStart))
        : totalSeconds
    property real _stepStart: 0
    // The planned start is for a screen that joins a run partway.
    onStepIndexChanged: _stepStart = Math.min(MachineState.shotTime, totalSeconds - secondsFrom(stepIndex))
    function secondsFrom(index: int): real {
        return steps.slice(Math.max(0, index)).reduce((sum, step) => sum + step.seconds, 0)
    }
    readonly property real progress: running && totalSeconds > 0 ? 1 - secondsLeft / totalSeconds : -1

    // At the machine's own controls the user has to know when the profile is there.
    readonly property string waiting: {
        if (finished || running) return ""
        if (!_host.connected && !_host.simulationMode)
            return TranslationManager.translate("machineProcedure.disconnected", "The machine is not connected.")
        if (MachineState.phase === MachineState.Phase.Sleep)
            return TranslationManager.translate("machineProcedure.asleep", "The machine is asleep. Wake it first.")
        if (_begun && !onMachine)
            return TranslationManager.translate("standIn.taken",
                "Another screen has put a different profile on the machine. Open this page again to go on.")
        if (_host.standInReady !== true)
            return TranslationManager.translate("standIn.sending", "Sending the profile to the machine. Do not start yet.")
        if (!MachineState.isReady)
            return TranslationManager.translate("machineProcedure.heating", "The machine is heating. Wait until it is ready.")
        return ""
    }

    property bool _begun: false
    onOnMachineChanged: if (onMachine) _begun = true
    // The host ends it when the machine sleeps, disconnects or steams, so being back on the page
    // with the machine idle starts it again.
    readonly property bool _idleHere: MaintenanceService.ready && active
        && (_host.phaseIsIdle || _host.phaseIsHeating || _host.phaseIsReady)
    on_IdleHereChanged: {
        if (_idleHere && !finished && !onMachine && !procedure.following)
            request.submit("beginStandIn", {profile: profile})
    }

    function start(): void { request.submit("runStandIn", {}) }
    function flush(): void { request.submit("flush", {}) }
    function stop(): void {
        if (MachineState.phase === MachineState.Phase.Flushing)
            MachineControlService.stopFlush(MachineState.controlContextId)
        else
            MachineControlService.stopEspresso(MachineState.controlContextId)
    }
    onRunningChanged: if (!running && active && procedure.following) AppShell.dismissRequested()
    // Leaving the page also stops a run in progress.
    readonly property Connections _leaving: Connections {
        target: run.procedure.StackView
        function onRemoved() {
            if (!run.procedure.following) MaintenanceService.execute("finishStandIn", {profile: run.profile})
        }
    }

    readonly property MaintenanceRequest _request: MaintenanceRequest { id: request }
}
