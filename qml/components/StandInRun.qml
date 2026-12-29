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
            return procedure.blockedText("disconnected")
        if (MachineState.phase === MachineState.Phase.Sleep)
            return procedure.blockedText("asleep")
        if (_begun && _settled && !onMachine && request.operation === "")
            return TranslationManager.translate("standIn.ended",
                "The machine went to sleep, disconnected or was given another profile. Open this page again to go on.")
        if (_host.standInReady !== true)
            return TranslationManager.translate("standIn.sending", "Sending the profile to the machine. Do not start yet.")
        if (!MachineState.isReady)
            return procedure.blockedText("heating")
        return ""
    }

    property bool _begun: false
    onOnMachineChanged: if (onMachine) _begun = true
    // A page left open in a browser must not put the profile back on a machine that wakes for coffee.
    property bool _ended: false
    readonly property bool _gone: MaintenanceService.ready
        && (_host.phase === MachineState.Phase.Sleep || _host.phase === MachineState.Phase.Disconnected)
    on_GoneChanged: if (_gone && _begun) _ended = true
    // Steaming ends it too, and being back on the page with the machine idle starts it again.
    readonly property bool _idleHere: MaintenanceService.ready && active
        && (_host.phaseIsIdle || _host.phaseIsHeating || _host.phaseIsReady)
    on_IdleHereChanged: {
        if (_idleHere && !_ended && !finished && !onMachine && !procedure.following)
            request.submit("beginStandIn", {profile: profile})
        _settled = _idleHere
    }
    // Follows _idleHere once the request is on its way, so `waiting` never says it ended in between.
    property bool _settled: false

    function start(): void { request.submit("runStandIn", {}) }
    function flush(): void { request.submit("flush", {}) }
    function stop(): void { request.submit("stopStandIn", {}) }
    onRunningChanged: {
        if (running) request.error = ""
        else if (active && procedure.following) AppShell.dismissRequested()
    }
    // Leaving the page also stops a run in progress.
    readonly property Connections _leaving: Connections {
        target: run.procedure.StackView
        function onRemoved() {
            if (!run.procedure.following && !run._ended)
                MaintenanceService.execute("finishStandIn", {profile: run.profile})
        }
    }

    readonly property MaintenanceRequest _request: MaintenanceRequest { id: request }
}
