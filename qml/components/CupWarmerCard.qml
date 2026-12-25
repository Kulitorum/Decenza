pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Decenza

// The settings search index reads the title and keywords where the card is placed.
SettingsCard {
    id: card

    // Warming ahead needs an Auto-Wake day.
    required property bool wakeScheduled
    readonly property var warmer: write.snapshot

    signal failed(string message)

    spacing: Theme.scaled(10)

    MachineFeatureWrite {
        id: write
        feature: "cupWarmer"
        onFailed: message => card.failed(message)
    }

    // The plate's temperature changes by itself and the machine does not announce it.
    Timer {
        interval: 2000
        repeat: true
        triggeredOnStart: true
        running: card.visible
        onTriggered: MachineFeaturesService.poll("cupWarmer")
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.scaled(15)

        Text {
            Layout.fillWidth: true
            text: TranslationManager.translate("cupWarmer.on", "Warm the cups")
            color: Theme.textColor
            font.family: Theme.bodyFont.family
            font.pixelSize: Theme.scaled(14)
            wrapMode: Text.WordWrap
            Accessible.ignored: true
        }

        StyledSwitch {
            checked: write.displayedValue("switch", "on", card.warmer.on ?? false)
            enabled: write.ready && card.warmer.on !== undefined
            accessibleName: TranslationManager.translate("cupWarmer.on", "Warm the cups")
            onClicked: write.submit("switch", { on: checked })
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.scaled(15)

        Text {
            Layout.fillWidth: true
            text: TranslationManager.translate("cupWarmer.temperature", "Temperature")
            color: Theme.textColor
            font.family: Theme.bodyFont.family
            font.pixelSize: Theme.scaled(14)
            wrapMode: Text.WordWrap
            Accessible.ignored: true
        }

        ValueInput {
            Layout.preferredWidth: Theme.scaled(160)
            // Held in Celsius; shown and entered in the user's unit.
            value: Theme.cToDisplay(write.displayedValue("target", "celsius", card.warmer.targetC ?? 0))
            from: Theme.cToDisplay(card.warmer.minC ?? 0)
            to: Theme.cToDisplay(card.warmer.maxC ?? 0)
            // The machine holds whole Celsius: a step of 1 F could round back to where it was.
            stepSize: Theme.cDeltaToDisplay(1)
            decimals: 0
            suffix: Theme.tempUnitSuffix()
            valueColor: Theme.temperatureColor
            enabled: write.connected
            saving: write.busy
            accessibleName: TranslationManager.translate("cupWarmer.temperature.accessible", "Cup warmer temperature")
            onValueCommitted: newValue => write.submit("target", { celsius: Theme.displayToC(newValue) })
        }
    }

    Text {
        id: plateText
        Layout.fillWidth: true
        text: TranslationManager.translate("cupWarmer.plate", "Plate now: %1")
                  .arg(card.warmer.plateC === undefined
                       ? TranslationManager.translate("common.unknown", "Unknown")
                       : Theme.formatTemperature(card.warmer.plateC, 0))
        color: Theme.textColor
        font.family: Theme.bodyFont.family
        font.pixelSize: Theme.scaled(14)
        wrapMode: Text.WordWrap
        activeFocusOnTab: true
        Accessible.role: Accessible.StaticText
        Accessible.name: text
        Accessible.focusable: true
        onActiveFocusChanged: LiveAnnouncer.readoutFocusChanged(plateText)
    }

    Text {
        Layout.fillWidth: true
        visible: text.length > 0
        text: {
            switch (card.warmer.fault) {
            case "sensor":
                return TranslationManager.translate("cupWarmer.fault.sensor",
                    "The plate's temperature sensor has failed, so the cup warmer cannot heat.")
            case "overheating":
                return TranslationManager.translate("cupWarmer.fault.overheating",
                    "The machine reports that the cup warmer overheated.")
            case "unknown":
                return TranslationManager.translate("cupWarmer.fault.unknown",
                    "The machine reports a cup warmer fault this app does not know.")
            default:
                return ""
            }
        }
        color: Theme.errorColor
        font.family: Theme.bodyFont.family
        font.pixelSize: Theme.scaled(14)
        wrapMode: Text.WordWrap
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }

    Text {
        Layout.fillWidth: true
        text: TranslationManager.translate("cupWarmer.waits",
            "It heats only while the machine is awake and idle. The machine switches it off when it loses power.")
        color: Theme.textSecondaryColor
        font.family: Theme.bodyFont.family
        font.pixelSize: Theme.scaled(12)
        wrapMode: Text.WordWrap
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.scaled(15)

        Text {
            Layout.fillWidth: true
            text: TranslationManager.translate("cupWarmer.warmAhead", "Warm cups before Auto-Wake")
            color: Theme.textColor
            font.family: Theme.bodyFont.family
            font.pixelSize: Theme.scaled(14)
            wrapMode: Text.WordWrap
            Accessible.ignored: true
        }

        StyledSwitch {
            checked: write.displayedValue("warmAhead", "on", card.warmer.warmAhead ?? false)
            enabled: write.ready && card.warmer.warmAhead !== undefined
            accessibleName: TranslationManager.translate("cupWarmer.warmAhead", "Warm cups before Auto-Wake")
            onClicked: write.submit("warmAhead", { on: checked, minutes: card.warmer.leadMinutes })
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.scaled(15)

        Text {
            Layout.fillWidth: true
            text: TranslationManager.translate("cupWarmer.lead", "Start this long before")
            color: Theme.textColor
            font.family: Theme.bodyFont.family
            font.pixelSize: Theme.scaled(14)
            wrapMode: Text.WordWrap
            Accessible.ignored: true
        }

        ValueInput {
            Layout.preferredWidth: Theme.scaled(160)
            value: write.displayedValue("warmAhead", "minutes", card.warmer.leadMinutes ?? 0)
            from: 0
            to: card.warmer.maxLeadMinutes ?? 0
            stepSize: 5
            fineStepSize: 1
            suffix: " " + TranslationManager.translate("common.unit.min", "min")
            enabled: write.connected
            saving: write.busy
            accessibleName: TranslationManager.translate("cupWarmer.lead.accessible", "Minutes to warm cups before Auto-Wake")
            onValueCommitted: newValue => write.submit("warmAhead",
                { on: card.warmer.warmAhead ?? false, minutes: Math.round(newValue) })
        }
    }

    Text {
        Layout.fillWidth: true
        visible: text.length > 0
        text: card.warmer.warmingAhead === true
              ? TranslationManager.translate("cupWarmer.warmingNow", "Warming cups for the next Auto-Wake.")
              : card.warmer.warmAhead === true && !card.wakeScheduled
              ? TranslationManager.translate("cupWarmer.needsWake",
                    "This needs an Auto-Wake day. Set one in Settings, Screensaver.")
              : ""
        color: card.warmer.warmingAhead === true ? Theme.textSecondaryColor : Theme.warningColor
        font.family: Theme.bodyFont.family
        font.pixelSize: Theme.scaled(12)
        wrapMode: Text.WordWrap
        Accessible.role: Accessible.StaticText
        Accessible.name: text
    }
}
