import QtQuick
import Decenza

PresetWidgetItem {
    id: root

    presetMode: "hotwater"
    needsMachine: true
    iconSource: "qrc:/icons/water.svg"
    label: TranslationManager.translate("idle.button.hotwater", "Hot Water")
    hint: TranslationManager.translate("idle.accessible.hotwater.hint", "Tap to toggle presets. Double-tap or long-press to configure hot water.")

    // selectedWaterVessel is an ABSOLUTE index: taps map through pager.pageStart.
    readonly property var presets: RecipeContext.preferences.waterVesselPresets
    readonly property var visiblePresets: pager.slice(presets)
    pager.pills: presets
    pager.availWidth: pillRow ? pillRow.effectiveMaxWidth - 2 * pillRow.ringOutset : Theme.scaled(600)

    onTapped: togglePresets()
    function togglePresets(): void {
        if (root.isCompact) {
            if (root.popup.visible) root.popup.close()
            else if (HomePresetActions.selectPreparationMode("hotwater")) root.popup.open()
        } else if (root.idlePage) {
            root.idlePage.togglePresetFunction("hotwater")
        }
    }

    onPopupOpened: {
        var selRel = RecipeContext.preferences.selectedWaterVessel - pager.pageStart
        announce(visiblePresets.map(p => p.name),
                 selRel >= 0 && selRel < visiblePresets.length ? visiblePresets[selRel].name : "",
                 TranslationManager.translate("idle.accessible.presets", "presets"))
    }

    popupContent: PresetPillRow {
        id: pillRow
        maxWidth: Theme.scaled(600)
        presets: root.visiblePresets
        selectedIndex: {
            var rel = RecipeContext.preferences.selectedWaterVessel - root.pager.pageStart
            return (rel >= 0 && rel < root.visiblePresets.length) ? rel : -1
        }
        pageCount: root.pager.pageCount
        pageIndex: root.pager.pageIndex
        prevPageAccessibleName: TranslationManager.translate("idle.pagination.previousHotWater", "Previous vessels")
        nextPageAccessibleName: TranslationManager.translate("idle.pagination.nextHotWater", "Next vessels")
        onPageChangeRequested: delta => root.pager.turn(delta)
        onPresetSelected: index => {
            HomePresetActions.tapWaterVessel(root.pager.pageStart + index)
            root.popup.close()
        }
    }
}
