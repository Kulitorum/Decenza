pragma Singleton
import QtQml
import Decenza

// What the connected machine says about its piston purge, for every place that tells the user that
// one is required.
QtObject {
    id: purgeStatus

    // Empty while the connected machine does not support one.
    readonly property var machine: MachineFeaturesService.snapshot.pistonPurge ?? ({})
    readonly property bool required: machine.required === true
    readonly property string requiredText: _reason + " "
        + TranslationManager.translate("pistonPurge.required.effect",
            "Drinks and cleaning are unavailable until it is done.")

    // The machine announces each stage, but not how the purge ended. Asked here and not on the
    // page, so a user who left it is not told that a purge is still needed.
    readonly property Timer _poll: Timer {
        interval: 1000
        repeat: true
        running: purgeStatus.machine.awaiting === true
        onTriggered: MachineFeaturesService.poll("pistonPurge")
    }

    readonly property string _reason: {
        switch (machine.cause) {
        case "transport": return TranslationManager.translate("pistonPurge.required.transport",
            "The machine needs a piston purge after transport.")
        case "service": return TranslationManager.translate("pistonPurge.required.service",
            "The machine needs a piston purge after service.")
        case "readFailure": return TranslationManager.translate("pistonPurge.required.readFailure",
            "The machine could not read whether it needs a piston purge, so it asks for one.")
        default: return TranslationManager.translate("pistonPurge.required.other",
            "The machine needs a piston purge.")
        }
    }
}
