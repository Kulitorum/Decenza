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
        if (root.isCompact) {
            if (root.popup.visible) root.popup.close()
            else if (HomePresetActions.selectPreparationMode("flush")) root.popup.open()
        } else if (root.idlePage) {
            root.idlePage.togglePresetFunction("flush")
        }
    }

    onPopupOpened: {
        var selRel = RecipeContext.preferences.selectedFlushPreset - pager.pageStart
        announce(visiblePresets.map(p => p.name),
                 selRel >= 0 && selRel < visiblePresets.length ? visiblePresets[selRel].name : "",
                 TranslationManager.translate("idle.accessible.presets", "presets"))
    }

    popupContent: PresetPillRow {
        id: pillRow
        maxWidth: Theme.scaled(600)
        presets: root.visiblePresets
        selectedIndex: {
            var rel = RecipeContext.preferences.selectedFlushPreset - root.pager.pageStart
            return (rel >= 0 && rel < root.visiblePresets.length) ? rel : -1
        }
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
