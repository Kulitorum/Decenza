import QtQuick
import Decenza
import "../PillFit.js" as PillFit

// Equipment quick-switch (add-equipment-packages): recently used packages as pills, paged.
PresetWidgetItem {
    id: root

    presetMode: "equipment"
    iconSource: "qrc:/icons/grind.svg"
    label: TranslationManager.translate("idle.button.equipment", "Equipment")
    hint: TranslationManager.translate("idle.accessible.equipment.hint", "Tap to switch equipment. Double-tap or long-press for the equipment inventory.")

    property var inventoryEquipment: []
    // Set while the close-time re-request is in flight — see onInventoryReady.
    property bool _orderLiftPending: false

    function equipmentLabel(pkg: var): string {
        if (!pkg) return ""
        if (pkg.name && String(pkg.name).length > 0) return String(pkg.name)
        return [pkg.grinderBrand || "", pkg.grinderModel || ""]
                .filter(s => s.length > 0).join(" ")
    }

    readonly property var _equipmentPills: inventoryEquipment.map(p => ({ name: equipmentLabel(p) }))
    readonly property var visibleEquipment: pager.slice(inventoryEquipment)
    pager.pills: _equipmentPills
    pager.availWidth: pillRow ? pillRow.effectiveMaxWidth - 2 * pillRow.ringOutset : Theme.scaled(600)

    Component.onCompleted: EquipmentService.requestInventory()

    Connections {
        target: EquipmentService
        function onInventoryReady(packages) {
            // Hold the open popup's order (#1673), as BeansItem does.
            const freeze = root.popup.visible && !root._orderLiftPending
            root._orderLiftPending = false
            root.inventoryEquipment = freeze ? PillFit.keepOrder(root.inventoryEquipment, packages, "id") : packages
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
        else if (root.isCompact)
            root.popup.visible ? root.popup.close() : root.popup.open()
        else if (root.idlePage)
            root.idlePage.activePresetFunction = (root.idlePage.activePresetFunction === "equipment") ? "" : "equipment"
    }

    onPopupClosed: {
        _orderLiftPending = true
        EquipmentService.requestInventory()
    }
    onPopupOpened: {
        var active = visibleEquipment.find(p => p.id === EquipmentService.activePackageId)
        announce(visibleEquipment.map(p => equipmentLabel(p)), active ? equipmentLabel(active) : "",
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
