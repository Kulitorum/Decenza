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
        if (root.popup.visible) {
            root.popup.close()
        } else if (HomePresetActions.selectPreparationMode("steam")) {
            root.popup.open()
            if (root.idlePage)
                HomePresetActions.offerMilkSample("idlePopup")
        }
    }

    // Leaving the idle page ends the popup's milk offer, so the popup closes with it.
    onVisibleChanged: if (!visible) popup.close()

    onPopupClosed: HomePresetActions.withdrawMilkSample("idlePopup")
    onPopupOpened: HomePresetActions.announceSteamPitchers()

    popupContent: SteamPitcherPicker {
        maxWidth: Theme.scaled(600)
        milkSurface: root.idlePage ? "idlePopup" : ""
        onOperationStarted: root.popup.close()
    }
}
