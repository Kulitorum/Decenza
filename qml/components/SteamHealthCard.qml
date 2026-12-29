pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Decenza

// The settings search index reads the title and keywords where the card is placed.
SettingsCard {
    id: card

    readonly property var health: CalibrationService.snapshot
    property string resetRequestId: ""

    signal failed(string message)

    spacing: Theme.spacingSmall
    Component.onCompleted: CalibrationService.refresh()

    Connections {
        target: CalibrationService
        function onOperationCompleted(requestId, operation, success, result, reason, revision) {
            if (requestId === "" || requestId !== card.resetRequestId) return
            card.resetRequestId = ""
            if (!success)
                card.failed(TranslationManager.translate("settings.calibration.resetBaselineFailed",
                    "The baseline could not be reset. Try again."))
        }
    }

    Text {
        Layout.fillWidth: true
        text: TranslationManager.translate("settings.calibration.steamHealthDesc",
            "Rising pressure or temperature over time can indicate milk residue or scale buildup. Try cleaning your steam wand with a milk cleaner first; descale if the issue persists. The bars show drift from your clean-machine baseline toward the warning level.")
        color: Theme.textSecondaryColor
        font.family: Theme.bodyFont.family
        font.pixelSize: Theme.scaled(12)
        wrapMode: Text.WordWrap
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }

    // Shown until a baseline exists: Empty / EstablishingInitial / EstablishingAfterReset.
    Text {
        visible: !card.health.steamHasData
        Layout.fillWidth: true
        text: {
            const count = card.health.steamSessionCount
            const total = card.health.steamMinSessionsForTrend
            if (card.health.steamBaselineState === 2) {
                return TranslationManager.translate("settings.calibration.steamHealthEstablishingAfterReset",
                    "Establishing new, improved baseline — we detected a significant pressure drop (likely a descale or steam-wand clean). Collecting %1 of %2 sessions to calibrate against your freshly-clean machine.")
                    .arg(count).arg(total)
            }
            if (card.health.steamBaselineState === 1) {
                return TranslationManager.translate("settings.calibration.steamHealthEstablishingInitial",
                    "Establishing baseline — %1 of %2 sessions collected. Steam your next drink as normal; trends will appear once we have enough data.")
                    .arg(count).arg(total)
            }
            return TranslationManager.translate("settings.calibration.steamHealthEmpty",
                "No steam sessions recorded yet. At least %1 sessions are needed before trend detection begins.")
                .arg(total)
        }
        color: Theme.textSecondaryColor
        font.family: Theme.bodyFont.family
        font.pixelSize: Theme.scaled(12)
        font.italic: true
        wrapMode: Text.WordWrap
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }

    SteamDriftRow {
        visible: card.health.steamHasData
        warnProgress: card.health.steamWarnProgress
        label: TranslationManager.translate("settings.calibration.steamPressure", "Pressure")
            + ": " + card.health.steamCurrentPressure.toFixed(1) + " bar"
        range: card.health.steamBaselinePressure.toFixed(1) + " — "
            + card.health.steamPressureThreshold.toFixed(1) + " bar"
        progress: card.health.steamPressureProgress
    }

    SteamDriftRow {
        visible: card.health.steamHasData
        warnProgress: card.health.steamWarnProgress
        label: TranslationManager.translate("settings.calibration.steamTemperature", "Temperature")
            + ": " + Theme.formatTemperature(card.health.steamCurrentTemperature, 0)
        range: Theme.cToDisplay(card.health.steamBaselineTemperature).toFixed(0) + " — "
            + Theme.formatTemperature(card.health.steamTemperatureThreshold, 0)
        progress: card.health.steamTemperatureProgress
    }

    RowLayout {
        Layout.fillWidth: true
        Layout.topMargin: Theme.spacingSmall

        Text {
            Layout.fillWidth: true
            text: TranslationManager.translate("settings.calibration.steamSessions", "Sessions tracked")
                + ": " + card.health.steamSessionCount
            color: Theme.textSecondaryColor
            font.family: Theme.bodyFont.family
            font.pixelSize: Theme.scaled(12)
            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }

        AccessibleButton {
            visible: card.health.steamSessionCount > 0
            enabled: !CalibrationService.busy
            text: TranslationManager.translate("settings.calibration.resetBaseline", "Reset Baseline")
            accessibleName: text
            onClicked: card.resetRequestId = CalibrationService.execute("clearSteamHealthHistory", {})
        }
    }
}
