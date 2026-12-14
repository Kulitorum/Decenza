import QtQuick
import Decenza

PresetWidgetItem {
    id: root

    presetMode: "flush"
    needsMachine: true
    iconSource: "qrc:/icons/flush.svg"
    label: TranslationManager.translate("idle.button.flush", "Flush")
    hint: TranslationManager.translate("idle.accessible.flush.hint", "Tap to toggle presets. Double-tap or long-press to configure flush.")

    // selectedFlushPreset is an ABSOLUTE index: taps map through pager.pageStart.
    readonly property var presets: RecipeContext.preferences.flushPresets || []
    readonly property var visiblePresets: pager.slice(presets)
    pager.pills: presets
    pager.availWidth: pillRow ? pillRow.effectiveMaxWidth - 2 * pillRow.ringOutset : Theme.scaled(600)

    onTapped: togglePresets()
    function togglePresets(): void {
        if (root.popup.visible) root.popup.close()
        else if (HomePresetActions.selectPreparationMode("flush")) root.popup.open()
    }

    onPopupOpened: {
        var selRel = pager.onPage(RecipeContext.preferences.selectedFlushPreset)
        HomePresetActions.announcePills(visiblePresets.map(p => p.name), selRel >= 0 ? visiblePresets[selRel].name : "",
                 TranslationManager.translate("idle.accessible.presets", "presets"))
    }

    popupContent: PresetPillRow {
        id: pillRow
        maxWidth: Theme.scaled(600)
        presets: root.visiblePresets
        selectedIndex: root.pager.onPage(RecipeContext.preferences.selectedFlushPreset)
        pageCount: root.pager.pageCount
        pageIndex: root.pager.pageIndex
        prevPageAccessibleName: TranslationManager.translate("idle.pagination.previousFlush", "Previous flushes")
        nextPageAccessibleName: TranslationManager.translate("idle.pagination.nextFlush", "Next flushes")
        onPageChangeRequested: delta => root.pager.turn(delta)
        onPresetSelected: index => {
            HomePresetActions.tapFlushPreset(root.pager.pageStart + index)
            root.popup.close()
        }
    }
}
