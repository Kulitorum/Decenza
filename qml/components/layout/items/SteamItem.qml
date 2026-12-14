import QtQuick
import Decenza

PresetWidgetItem {
    id: root

    presetMode: "steam"
    needsMachine: true
    iconSource: "qrc:/icons/steam.svg"
    label: TranslationManager.translate("idle.button.steam", "Steam")
    hint: TranslationManager.translate("idle.accessible.steam.hint", "Tap to toggle presets. Double-tap or long-press to configure steam.")

    onTapped: togglePresets()
    function togglePresets(): void {
        if (root.isCompact) {
            if (root.popup.visible) {
                root.popup.close()
            } else if (HomePresetActions.selectPreparationMode("steam")) {
                root.popup.open()
                if (root.idlePage)
                    HomePresetActions.offerMilkSample("idlePopup")
            }
        } else if (root.idlePage) {
            root.idlePage.togglePresetFunction("steam")
        }
    }

    // Leaving the idle page ends the popup's milk offer, so the popup closes with it.
    onVisibleChanged: if (!visible) popup.close()

    onPopupClosed: HomePresetActions.withdrawMilkSample("idlePopup")
    onPopupOpened: {
        var presets = SteamService.state.steamPitcherPresets
        // Resolve the selection through the helper, not by position: the built-in
        // "Heater off" pitcher is stored as a sentinel, which a `>= 0` index test misses.
        announce(presets.map(p => SteamLabels.pitcherName(p)),
                 SteamLabels.pitcherName(SteamService.getSteamPitcherPreset(SteamService.state.selectedSteamPitcher)),
                 TranslationManager.translate("idle.accessible.presets", "presets"))
    }

    popupContent: SteamPitcherPicker {
        maxWidth: Theme.scaled(600)
        milkSurface: root.idlePage ? "idlePopup" : ""
        onOperationStarted: root.popup.close()
    }
}
