pragma Singleton
import QtQuick
import Decenza

// The single QML source for steam-pitcher presentation. The built-in "Heater off"
// entry carries NO stored name: recipes matched pitchers on `name`, so a translated
// one would break matching in every other locale. Views take its label from here.
QtObject {

    // For callers with no preset map to hand.
    readonly property string heaterOffName:
        TranslationManager.translate("steam.pitcher.heaterOff", "Heater off")

    // The steam row's action entry, a firmware steam-wand purge (add-steam-purge).
    // Not a pitcher, so never stored, selected or edited.
    readonly property var purgePill: ({
        steamPurge: true,
        name: MachineState.phase === MachineState.Phase.SteamPurge
              ? TranslationManager.translate("steam.label.purging", "Purging…")
              : TranslationManager.translate("steam.label.purge", "Purge")
    })
    function isPurgePill(preset) { return !!preset && preset.steamPurge === true }
    function steamRow(presets) { return (presets || []).concat([purgePill]) }

    function pitcherName(preset) {
        if (!preset)
            return ""
        return preset.disabled === true ? heaterOffName : (preset.name || "")
    }

    // Shared by the idle row and the SteamItem popup.
    function pitcherPillLabel(preset, name) {
        if (isPurgePill(preset))
            return name
        if (preset && preset.disabled === true)
            return pitcherName(preset)
        if (!name || name.toLowerCase().indexOf("pitcher") >= 0)
            return name
        return name + " " + TranslationManager.translate("idle.label.pitcherSuffix", "Pitcher")
    }

    // Net milk on the scale as a pill suffix. Empty without a stored pitcher weight or
    // on a flow scale, which reports no absolute weight to subtract from.
    function pitcherPillSuffix(preset) {
        if (!SteamService.state.scaleConnected || SteamService.state.scaleIsFlowScale)
            return ""
        if (!preset || preset.disabled === true || isPurgePill(preset))
            return ""
        var pitcherWeight = preset.pitcherWeightG ?? 0
        if (pitcherWeight <= 0)
            return ""
        return " (" + Math.round(Math.max(0, milkScaleLoad() - pitcherWeight)) + "g)"
    }

    // Why an active MilkCapture is not capturing the settled load, or "".
    function captureHint(capture) {
        if (!capture || !capture.active)
            return ""
        if (capture.lighterThanPitcher) {
            const preset = SteamService.getSteamPitcherPreset(SteamService.state.selectedSteamPitcher)
            return TranslationManager.translate("steam.capture.notPitcher", "Not %1?").arg(pitcherName(preset))
        }
        if (capture.belowMinimum)
            return TranslationManager.translate("steam.capture.addMilk", "Add milk")
        return ""
    }

    // The load above the empty reading the milk capture learned (the scale's own zero is
    // not the empty scale after a shot), else the raw reading.
    function milkScaleLoad() {
        const captureLoad = PreparationService.state.milkScaleLoadG
        return isNaN(captureLoad) ? SteamService.state.scaleWeight : captureLoad
    }

    // `index` is a DISPLAY position. The built-in is stored as -1 but displayed one past
    // the last preset, so compare against the display index, whose rule lives in C++
    // (SettingsBrew::selectedSteamPitcherDisplayIndex) for MCP `list`/`select` to share.
    function pitcherIsSelected(index) {
        return index === SteamService.state.selectedSteamPitcherDisplayIndex
    }

    // Terser than the pitcher label: it sits where a number would, in narrow widgets.
    readonly property string offReadout: TranslationManager.translate("steam.heaterOff", "Off")

    // "Off" follows the resolved target, not the measured temperature: a boiler switched
    // off still reads hot on its way down. CustomItem formats its own %TOKEN% numbers
    // but uses `offReadout`.
    function temperatureText(heaterOff, tempC) {
        return heaterOff ? offReadout : Theme.formatTemperature(tempC, 0)
    }

    function temperaturePairText(heaterOff, currentC, targetC) {
        return heaterOff ? offReadout
                         : Theme.formatTemperature(currentC, 0) + " / " + Theme.formatTemperature(targetC, 0)
    }
}
