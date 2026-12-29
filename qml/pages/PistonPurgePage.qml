import QtQuick
import Decenza

MachineProcedurePage {
    id: purgePage

    objectName: "pistonPurgePage"
    feature: "pistonPurge"
    pageTitle: TranslationManager.translate("pistonPurge.title", "Piston Purge")

    readonly property string machineStep: machine.step ?? "idle"
    readonly property string outcome: machine.outcome ?? ""
    readonly property bool parking: outcome === "parking"
    readonly property bool done: outcome === "done" && !PistonPurgeStatus.required

    running: machineStep !== "idle"
    polls: false  // PistonPurgeStatus does, on every page
    steps: [
        TranslationManager.translate("pistonPurge.step.prepare", "Fill the tank, empty the drip tray"),
        TranslationManager.translate("pistonPurge.step.purge", "Run the purge")
    ]
    step: running || parking ? 1 : done ? steps.length : 0
    icon: done ? "✅" : "🔧"
    heading: {
        if (running) return TranslationManager.translate("pistonPurge.running.title", "The purge is running")
        if (done) return TranslationManager.translate("pistonPurge.done.title", "The machine is ready")
        if (parking) return TranslationManager.translate("pistonPurge.parking.title", "The purge is almost done")
        if (PistonPurgeStatus.required)
            return TranslationManager.translate("pistonPurge.required.title", "A piston purge is needed")
        if (machine.required === false)
            return TranslationManager.translate("pistonPurge.idle.title", "No piston purge is needed")
        return pageTitle
    }
    instructions: {
        if (running) return TranslationManager.translate("pistonPurge.running.text",
            "Leave the machine on. It may repeat a step.")
        if (done) return TranslationManager.translate("pistonPurge.done.text", "The purge is done.")
        if (parking) return TranslationManager.translate("pistonPurge.parking.text",
            "The machine still has to park its pistons. Leave it on.")
        const prepare = TranslationManager.translate("pistonPurge.prepare",
            "Fill the water tank and empty the drip tray. Then press Start.")
        if (PistonPurgeStatus.required) return PistonPurgeStatus.requiredText + " " + prepare
        return TranslationManager.translate("pistonPurge.idle.text",
            "You can run one as maintenance. It frees the pistons of the machine's pumps.") + " " + prepare
    }
    status: {
        if (machineStep === "starting") return TranslationManager.translate("pistonPurge.starting", "Starting")
        if (machineStep === "checking") return TranslationManager.translate("pistonPurge.checking", "Asking the machine for the result")
        switch (machine.stage) {
        case "PurgeCheck": return TranslationManager.translate("pistonPurge.stage.check", "Checking the machine")
        case "PurgeOpen": return TranslationManager.translate("pistonPurge.stage.open", "Opening the water path")
        case "PurgeFill": return TranslationManager.translate("pistonPurge.stage.fill", "Filling the pumps")
        case "PurgeFast": return TranslationManager.translate("pistonPurge.stage.fast", "Pumping fast")
        case "PurgeBottom": return TranslationManager.translate("pistonPurge.stage.bottom", "Moving the pistons to the bottom")
        case "PurgeRetractM1": return TranslationManager.translate("pistonPurge.stage.retract", "Pulling back piston %1").arg(1)
        case "PurgeWalkM1": return TranslationManager.translate("pistonPurge.stage.walk", "Moving piston %1 step by step").arg(1)
        case "PurgeSeatM1": return TranslationManager.translate("pistonPurge.stage.seat", "Seating piston %1").arg(1)
        case "PurgeRetractM2": return TranslationManager.translate("pistonPurge.stage.retract", "Pulling back piston %1").arg(2)
        case "PurgeWalkM2": return TranslationManager.translate("pistonPurge.stage.walk", "Moving piston %1 step by step").arg(2)
        case "PurgeSeatM2": return TranslationManager.translate("pistonPurge.stage.seat", "Seating piston %1").arg(2)
        case "PurgeRetractSlow": return TranslationManager.translate("pistonPurge.stage.retractSlow", "Pulling back the pistons slowly")
        case "PurgeFlush": return TranslationManager.translate("pistonPurge.stage.flush", "Flushing with water")
        case "PurgeDone": return TranslationManager.translate("pistonPurge.stage.done", "Finishing")
        default: return TranslationManager.translate("pistonPurge.stage.unknown",
            "The machine is at a step this app does not know (%1).").arg(machine.stageNumber ?? "")
        }
    }
    machineProblem: {
        switch (outcome) {
        case "":
        case "parking":
        case "done": return ""
        case "notStarted": return TranslationManager.translate("pistonPurge.problem.notStarted",
            "The machine did not start the purge. Check that it is awake and idle, then start again.")
        case "noReport": return TranslationManager.translate("pistonPurge.problem.noReport",
            "The machine did not say how the purge ended. Check the connection. If a purge is still needed, start again.")
        case "timeLimit": return TranslationManager.translate("pistonPurge.problem.timeLimit",
            "The purge took too long, so the machine ended it. Start again.")
        case "stopped": return TranslationManager.translate("pistonPurge.problem.stopped",
            "The purge was stopped.")
        case "interrupted": return TranslationManager.translate("pistonPurge.problem.interrupted",
            "The purge was interrupted. Start again.")
        case "setupNeeded": return TranslationManager.translate("pistonPurge.problem.setupNeeded",
            "The machine has to be set up before it can do this. Contact Decent support.")
        case "notReady": return TranslationManager.translate("pistonPurge.problem.notReady",
            "The machine was not ready. Wait until it is idle, then start again.")
        case "oldFirmware": return TranslationManager.translate("pistonPurge.problem.oldFirmware",
            "The machine's firmware is too old for this. Update it with Decent's own app first.")
        case "stepFailed": return TranslationManager.translate("pistonPurge.problem.stepFailed",
            "One of the steps failed. Start again. If it keeps failing, contact Decent support.")
        case "overpressure": return TranslationManager.translate("pistonPurge.problem.overpressure",
            "The pressure became too high, so the machine ended the purge. Contact Decent support if it happens again.")
        case "outletBlocked": return TranslationManager.translate("pistonPurge.problem.outletBlocked",
            "The water could not flow out. Remove anything that blocks it, then start again.")
        case "sensorFault": return TranslationManager.translate("pistonPurge.problem.sensorFault",
            "One of the machine's sensors does not work as it should. Contact Decent support.")
        case "lowWater": return TranslationManager.translate("pistonPurge.problem.lowWater",
            "There is too little water in the tank. Fill the tank, then start again.")
        case "pumpFault": return TranslationManager.translate("pistonPurge.problem.pumpFault",
            "One of the machine's pumps does not work as it should. Contact Decent support.")
        default: return TranslationManager.translate("pistonPurge.problem.unknown",
            "The purge ended for a reason this app does not know (%1). Start again, or contact Decent support.").arg(machine.resultNumber ?? "")
        }
    }
    startText: done ? TranslationManager.translate("descaling.button.runAgain", "Run Again")
                    : TranslationManager.translate("common.button.start", "Start")
    stopText: machineStep === "starting" || machineStep === "running"
        ? TranslationManager.translate("pistonPurge.stop", "Stop") : ""
    stopAccessibleName: TranslationManager.translate("pistonPurge.stop.accessible", "Stop the piston purge")

    onStartRequested: submit("start", {})
    onStopRequested: submit("stop", {})
}
