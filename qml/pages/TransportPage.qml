import QtQuick
import QtQuick.Layouts
import Decenza

ProcedurePage {
    id: transportPage

    objectName: "transportPage"
    pageTitle: TranslationManager.translate("transport.title", "Transport Mode")

    readonly property var host: MaintenanceService.snapshot
    readonly property bool stopped: host.transportStopped === true
    // The machine really was draining: a start it refused never reads as complete.
    readonly property bool drained: !running && (stopped || host.transportNeedsFinish === true || leaving)
    // Keeps the last step on screen while the page closes.
    property bool leaving: false

    Component.onCompleted: MaintenanceService.refresh()

    MaintenanceRequest {
        id: request
        onFinished: (operation, success) => {
            if (operation !== "finishTransport") return
            transportPage.leaving = success
            if (success) AppShell.dismissRequested()
        }
    }

    steps: [
        TranslationManager.translate("transport.step.prepare", "Prepare the machine"),
        TranslationManager.translate("transport.step.drain", "Drain the water"),
        TranslationManager.translate("transport.step.powerOff", "Power it off")
    ]
    step: running ? 1 : !drained ? 0 : stopped ? 1 : 2
    running: host.phaseIsTransport === true
    icon: !drained ? "🧳" : stopped ? "⚠️" : "✅"
    heading: {
        if (running) return TranslationManager.translate("transport.inprogress.title", "Removing water from your machine")
        if (!drained) return TranslationManager.translate("transport.intro.title", "Prepare your machine for transport")
        return stopped ? TranslationManager.translate("transport.stopped.title", "Draining stopped before completion")
                       : TranslationManager.translate("transport.complete.title", "Draining finished")
    }
    instructions: {
        if (running) return ""
        if (!drained) return TranslationManager.translate("transport.intro.desc", "Transport Mode drains all water from inside the machine so it can be safely powered off, stored, or shipped — for example before a vacation or if the machine may be exposed to freezing temperatures.")
        // A stop at the group head looks like a natural end, so the text does not claim the tank is empty.
        return stopped
            ? TranslationManager.translate("transport.stopped.desc", "Transport Mode was stopped before it finished. The machine may still contain water. Run Transport Mode again to finish draining before moving or storing it.")
            : TranslationManager.translate("transport.complete.desc", "If the machine ran until no more water came out, it is empty and ready to power off for storage or transport. If it was stopped early, it may still hold water — run Transport Mode again to finish draining.")
    }
    points: running || drained ? [] : [
        {text: TranslationManager.translate("transport.steps.1", "1. Remove the drip tray cover (keep the tray in place to catch water).")},
        {text: TranslationManager.translate("transport.steps.2", "2. Lower the steam wand over the drip tray.")},
        {text: TranslationManager.translate("transport.steps.3", "3. When you press Start, pull the water tank forward so the machine draws air instead of water.")},
        {text: TranslationManager.translate("transport.steps.4", "4. The machine pumps until it is empty, then stops on its own. Power it off once it reports it is dry.")}
    ]
    caution: running ? TranslationManager.translate("transport.inprogress.dontstop", "Do not power off until draining completes") : ""
    // Heating alone does not stop a drain.
    notice: running || drained || host.canStartTransport || host.transportWorkflowActive ? ""
        : TranslationManager.translate("transport.unavailable", "Connect and wake the machine, and finish any current operation before starting Transport Mode.")
    problem: request.error

    actions: [
        AccessibleButton {
            Layout.fillWidth: true
            // With a group head controller, the machine's own button stops it.
            visible: transportPage.running && transportPage.host.isHeadless === true
            destructive: true
            text: TranslationManager.translate("common.button.stop", "Stop")
            accessibleName: TranslationManager.translate("transport.accessible.emergencyStop", "Emergency stop draining")
            onClicked: request.submit("stopTransport", {})
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: !transportPage.running && !transportPage.drained && transportPage.host.transportWorkflowActive === true
            text: TranslationManager.translate("transport.button.cancelPreparation", "Cancel Preparation")
            accessibleName: text
            onClicked: request.submit("stopTransport", {})
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: !transportPage.running && !transportPage.drained
            primary: true
            enabled: transportPage.host.canStartTransport === true
            text: TranslationManager.translate("transport.button.start", "Start Transport Mode")
            accessibleName: text
            onClicked: request.submit("startTransport", {})
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: transportPage.drained
            primary: true
            text: TranslationManager.translate("common.button.done", "Done")
            accessibleName: text
            onClicked: {
                transportPage.leaving = true
                request.submit("finishTransport", {})
            }
        }
    ]
}
