import QtQuick
import Decenza
import "../../EquipmentSummaryFormat.js" as EquipmentSummaryFormat

// Equipment quick-switch (add-equipment-packages): recently used packages as pills, paged.
PresetWidgetItem {
    id: root

    presetMode: "equipment"
    iconSource: "qrc:/icons/grind.svg"
    label: TranslationManager.translate("idle.button.equipment", "Equipment")
    hint: TranslationManager.translate("idle.accessible.equipment.hint", "Tap to switch equipment. Double-tap or long-press for the equipment inventory.")

    PresetInventory { id: equipmentInventory }
    readonly property alias inventoryEquipment: equipmentInventory.items
    readonly property var _equipmentPills: inventoryEquipment.map(p => HomePresetActions.equipmentPill(p))
    readonly property var visibleEquipment: pager.slice(inventoryEquipment)
    pager.pills: _equipmentPills
    pager.availWidth: pillRow ? pillRow.effectiveMaxWidth - 2 * pillRow.ringOutset : Theme.scaled(600)

    Component.onCompleted: EquipmentService.requestInventory()

    Connections {
        target: EquipmentService
        function onInventoryReady(packages) {
            equipmentInventory.adopt(packages, root.popup.visible)
            root.pager.clamp()
        }
        function onPackagesChanged() {
            EquipmentService.requestInventory()
        }
    }

    onTapped: togglePresets()
    function togglePresets(): void {
        if (root.inventoryEquipment.length === 0)
            AppShell.equipmentRequested()
        else
            root.popup.visible ? root.popup.close() : root.popup.open()
    }

    onPopupClosed: {
        equipmentInventory.release()
        EquipmentService.requestInventory()
    }
    onPopupOpened: {
        var active = visibleEquipment.find(p => p.id === EquipmentService.activePackageId)
        HomePresetActions.announcePills(visibleEquipment.map(p => EquipmentSummaryFormat.packageTitle(p)),
                 active ? EquipmentSummaryFormat.packageTitle(active) : "",
                 TranslationManager.translate("idle.accessible.equipmentPackages", "equipment packages"))
    }

    popupContent: PresetPillRow {
        id: pillRow
        maxWidth: Theme.scaled(600)
        presets: root.pager.slice(root._equipmentPills)
        selectedIndex: root.visibleEquipment.findIndex(p => p.id === EquipmentService.activePackageId)
        pageCount: root.pager.pageCount
        pageIndex: root.pager.pageIndex
        prevPageAccessibleName: TranslationManager.translate("idle.pagination.previousEquipment", "Previous equipment")
        nextPageAccessibleName: TranslationManager.translate("idle.pagination.nextEquipment", "Next equipment")
        onPageChangeRequested: delta => root.pager.turn(delta)
        onPresetSelected: index => {
            var pkg = root.visibleEquipment[index]
            if (!pkg) return
            EquipmentService.activatePackage(pkg.id, true, EquipmentService.newRequestId())
            root.popup.close()
        }
    }
}
