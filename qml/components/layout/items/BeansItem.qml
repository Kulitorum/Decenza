import QtQuick
import Decenza
import "../PillFit.js" as PillFit
import "../../BagName.js" as BagName

PresetWidgetItem {
    id: root

    presetMode: "beans"
    iconSource: "qrc:/icons/coffeebeans.svg"
    label: TranslationManager.translate("idle.button.beaninfo", "Beans")
    hint: TranslationManager.translate("idle.accessible.beaninfo.hint", "Tap to toggle bag pills. Double-tap or long-press for the bag inventory.")

    // Inventory bags as pills (bean-bag-inventory): selection is activeBagId, and there is
    // no dirty state because bag edits write through. The full MRU inventory is paged.
    property var inventoryBags: []
    // An empty list before the async read answers is not "no bags": it decides NAVIGATION,
    // and a tap during the read must open the pills rather than the inventory page.
    property bool inventoryLoaded: false
    // Set while the close-time re-request is in flight — see onInventoryReady.
    property bool _orderLiftPending: false

    readonly property var _bagPills: inventoryBags.map(b => HomePresetActions.bagPill(b))
    readonly property var visibleBags: pager.slice(inventoryBags)
    pager.pills: _bagPills
    pager.availWidth: pillRow ? pillRow.effectiveMaxWidth - 2 * pillRow.ringOutset : Theme.scaled(600)

    Component.onCompleted: BagService.requestInventory()

    Connections {
        target: BagService
        function onInventoryReady(bags) {
            // While the popup is open, hold the order the user is looking at: selecting a
            // bag bumps last_used and a re-sort would move the pills mid-tap (#1673). The
            // close-time lift wins even if the popup is already open again, because a fast
            // close and reopen can beat the async inventory reply.
            const freeze = root.popup.visible && !root._orderLiftPending
            root._orderLiftPending = false
            root.inventoryBags = freeze ? PillFit.keepOrder(root.inventoryBags, bags, "id") : bags
            root.inventoryLoaded = true
            root.pager.clamp()
        }
        // A failed read latches loaded too: with no bags to show, a tap reaches the bean page.
        function onInventoryFailed() {
            root.inventoryLoaded = true
        }
        function onBagsChanged() {
            BagService.requestInventory()
        }
    }

    onTapped: togglePresets()
    function togglePresets(): void {
        // Only a LOADED empty inventory means "nothing to pick".
        if (root.inventoryLoaded && root.inventoryBags.length === 0)
            AppShell.beanInfoRequested()
        else if (root.isCompact)
            root.popup.visible ? root.popup.close() : root.popup.open()
        else if (root.idlePage)
            root.idlePage.activePresetFunction = (root.idlePage.activePresetFunction === "beans") ? "" : "beans"
    }

    onPopupClosed: {
        // Lift the order freeze; this request comes back in true MRU order.
        _orderLiftPending = true
        BagService.requestInventory()
    }
    onPopupOpened: {
        var active = visibleBags.find(b => b.id === BagService.activeBagId)
        announce(visibleBags.map(b => BagName.shortName(b)),
                 active ? BagName.shortName(active) : "",
                 TranslationManager.translate("idle.accessible.bags", "bags"))
    }

    popupContent: PresetPillRow {
        id: pillRow
        maxWidth: Theme.scaled(600)
        presets: root.pager.slice(root._bagPills)
        selectedIndex: root.visibleBags.findIndex(b => b.id === BagService.activeBagId)
        pageCount: root.pager.pageCount
        pageIndex: root.pager.pageIndex
        prevPageAccessibleName: TranslationManager.translate("idle.pagination.previousBeans", "Previous beans")
        nextPageAccessibleName: TranslationManager.translate("idle.pagination.nextBeans", "Next beans")
        onPageChangeRequested: delta => root.pager.turn(delta)
        onPresetSelected: index => {
            var bag = root.visibleBags[index]
            if (!bag) return
            BagService.requestActivateBag(bag.id)
            root.popup.close()
        }
    }
}
