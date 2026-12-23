import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

Item {
    id: layoutTab
    enabled: !layoutWrite.busy

    property string selectedItemId: ""
    property string selectedFromZone: ""

    property string selectedZoneName: ""
    property string pendingLayoutOperation: ""
    property string pendingLayoutItemId: ""

    // Reading layoutConfiguration makes callers re-evaluate when the layout changes.
    function getZoneItems(zoneName) {
        var _dep = LayoutService.layoutConfiguration
        return LayoutService.getZoneItems(zoneName)
    }

    function getZoneYOffset(zoneName) {
        var _dep = LayoutService.layoutConfiguration
        return LayoutService.getZoneYOffset(zoneName)
    }

    function getZoneScale(zoneName) {
        var _dep = LayoutService.layoutConfiguration
        return LayoutService.getZoneScale(zoneName)
    }

    function onItemTapped(itemId, zoneName) {
        if (selectedItemId === itemId) {
            selectedItemId = ""
            selectedFromZone = ""
        } else {
            selectedItemId = itemId
            selectedFromZone = zoneName
        }
        selectedZoneName = ""
    }

    function onZoneTapped(targetZone) {
        selectedItemId = ""
        selectedFromZone = ""
        selectedZoneName = (selectedZoneName === targetZone) ? "" : targetZone
    }

    property string pendingRemoveId: ""
    property string pendingRemoveZone: ""

    // A configured widget (options or non-default settings) asks for confirmation first.
    function onItemRemoved(itemId, zoneName) {
        if (LayoutService.itemIsConfigured(itemId)) {
            pendingRemoveId = itemId
            pendingRemoveZone = zoneName
            removeConfirm.open()
            return
        }
        doRemoveItem(itemId, zoneName)
    }

    function doRemoveItem(itemId, zoneName) {
        pendingLayoutOperation = "removeItem"
        pendingLayoutItemId = itemId
        layoutWrite.submit("removeItem", { itemId: itemId, zone: zoneName }, -1)
    }

    function onMoveLeft(itemId, zoneName) {
        var items = LayoutService.getZoneItems(zoneName)
        for (let i = 0; i < items.length; i++) {
            if (items[i].id === itemId && i > 0) {
                layoutWrite.submit("reorderItem", { zoneName: zoneName, fromIndex: i, toIndex: i - 1 }, -1)
                break
            }
        }
    }

    function onMoveRight(itemId, zoneName) {
        var items = LayoutService.getZoneItems(zoneName)
        for (let i = 0; i < items.length; i++) {
            if (items[i].id === itemId && i < items.length - 1) {
                layoutWrite.submit("reorderItem", { zoneName: zoneName, fromIndex: i, toIndex: i + 1 }, -1)
                break
            }
        }
    }

    function onMovedToZone(itemId, fromZone, toZone, index) {
        if (selectedItemId === itemId)
            selectedFromZone = toZone
        layoutWrite.submit("moveItem", { itemId: itemId, fromZone: fromZone, toZone: toZone, toIndex: index }, -1)
    }

    function closeOptionEditors() {
        customEditorPopup.close()
        screensaverEditorPopup.close()
        readoutOptionsPopup.close()
        sleepEditorPopup.close()
    }

    function openCustomEditor(itemId, zoneName) {
        var props = LayoutService.getItemProperties(itemId)
        var type = props.type || ""
        if (!LayoutService.typeHasOptions(type))
            return
        closeOptionEditors()
        if (type.startsWith("screensaver") || type === "lastShot" || type === "shotPlan") {
            screensaverEditorPopup.openForItem(itemId, zoneName, props)
        } else if (type === "sleep") {
            sleepEditorPopup.openForItem(itemId, props)
        } else if (type === "custom") {
            customEditorPopup.openForItem(itemId, zoneName, props)
        } else {
            // Every other configurable type is a readout; the editor shows the sections its
            // capability schema declares.
            readoutOptionsPopup.openForItem(itemId, props)
        }
    }

    function openZoneOptions(zoneName, zoneLabel) {
        zoneOptionsPopup.openForZone(zoneName, zoneLabel)
    }

    // Keeps Settings reachable from the home screen. Shared with the web layout editor
    // (SettingsNetwork::ensureSettingsAccessible).
    function ensureSettingsAccessible() {
        layoutWrite.submit("ensureSettingsAccessible", ({}), -1)
    }

    Item {
        id: chipDragLayer
        anchors.fill: parent
        z: 100
    }

    LayoutWrite {
        id: layoutWrite
        onFailed: message => {
            layoutToast.show(message)
            layoutTab.pendingLayoutOperation = ""
            layoutTab.pendingLayoutItemId = ""
        }
        onFinished: function(requestId, operation, success, reason) {
            if (layoutTab.pendingLayoutOperation === operation) {
                if (!success) {
                    layoutTab.pendingLayoutOperation = ""
                    layoutTab.pendingLayoutItemId = ""
                    return
                }
                if (operation === "removeItem") {
                    if (layoutTab.selectedItemId === layoutTab.pendingLayoutItemId) {
                        layoutTab.selectedItemId = ""
                        layoutTab.selectedFromZone = ""
                    }
                    removeConfirm.close()
                } else if (operation === "resetLayoutToDefault") {
                    layoutTab.selectedItemId = ""
                    layoutTab.selectedFromZone = ""
                    layoutTab.selectedZoneName = ""
                    resetConfirm.close()
                }
                layoutTab.pendingLayoutOperation = ""
                layoutTab.pendingLayoutItemId = ""
            }
        }
    }
    StatusToast { id: layoutToast; error: true }

    onVisibleChanged: {
        if (!visible)
            ensureSettingsAccessible()
    }

    CustomEditorPopup {
        id: customEditorPopup
        pageContext: "idle"
    }

    ScreensaverEditorPopup {
        id: screensaverEditorPopup
    }

    ZoneOptionsPopup {
        id: zoneOptionsPopup
    }

    ReadoutOptionsPopup {
        id: readoutOptionsPopup
    }

    SleepEditorPopup {
        id: sleepEditorPopup
    }

    DecenzaDialog {
        id: resetConfirm
        anchors.centerIn: Overlay.overlay
        modal: true
        closePolicy: Dialog.CloseOnPressOutside | Dialog.CloseOnEscape
        padding: Theme.scaled(16)

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.borderColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: Theme.spacingMedium

            Text {
                text: TranslationManager.translate("settings.layout.resetConfirm", "Reset the layout to default? Your customizations will be lost.")
                color: Theme.textColor
                font: Theme.subtitleFont
                Layout.maximumWidth: Theme.scaled(360)
                wrapMode: Text.Wrap
            }

            RowLayout {
                spacing: Theme.spacingSmall
                Item { Layout.fillWidth: true }

                AccessibleButton {
                    text: TranslationManager.translate("common.button.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("common.button.cancel", "Cancel")
                    onClicked: resetConfirm.close()
                }

                AccessibleButton {
                    text: TranslationManager.translate("settings.layout.reset", "Reset to Default")
                    accessibleName: TranslationManager.translate("settings.layout.reset", "Reset to Default")
                    onClicked: {
                        layoutTab.pendingLayoutOperation = "resetLayoutToDefault"
                        layoutWrite.submit("resetLayoutToDefault", ({}), -1)
                    }
                }
            }
        }
    }

    DecenzaDialog {
        id: removeConfirm
        anchors.centerIn: Overlay.overlay
        modal: true
        closePolicy: Dialog.CloseOnPressOutside | Dialog.CloseOnEscape
        padding: Theme.scaled(16)

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.borderColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: Theme.spacingMedium

            Text {
                text: TranslationManager.translate("settings.layout.removeConfirm", "Remove this widget and its settings?")
                color: Theme.textColor
                font: Theme.subtitleFont
                Layout.maximumWidth: Theme.scaled(360)
                wrapMode: Text.Wrap
            }

            RowLayout {
                spacing: Theme.spacingSmall
                Item { Layout.fillWidth: true }

                AccessibleButton {
                    text: TranslationManager.translate("common.button.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("common.button.cancel", "Cancel")
                    onClicked: removeConfirm.close()
                }

                AccessibleButton {
                    text: TranslationManager.translate("common.button.remove", "Remove")
                    accessibleName: TranslationManager.translate("layoutEditor.removeWidget", "Remove widget")
                    onClicked: {
                        layoutTab.doRemoveItem(layoutTab.pendingRemoveId, layoutTab.pendingRemoveZone)
                        layoutTab.pendingRemoveId = ""
                        layoutTab.pendingRemoveZone = ""
                        removeConfirm.close()
                    }
                }
            }
        }
    }

    // The whole tab is the editor: one card, drawn without a card background.
    SettingsCard {
        searchId: "layoutEditor"
        title: TranslationManager.translate("settings.layout.title", "Home Screen Layout")
        description: TranslationManager.translate("settings.search.layoutDesc", "Customize idle screen widgets and zones")
        keywords: ["layout", "widget", "zone", "customize", "idle", "home", "editor"]
        showHeader: false
        fillContent: true
        contentMargins: 0
        color: "transparent"
        anchors.fill: parent

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: Theme.spacingMedium

            // Left column: zone editors
            ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                rightPadding: effectiveScrollBarWidth
                contentWidth: availableWidth

                ColumnLayout {
                    width: parent.width
                    spacing: Theme.spacingMedium

                    // Title + Reset button
                    RowLayout {
                        Layout.fillWidth: true

                        Tr {
                            key: "settings.layout.title"
                            fallback: "Home Screen Layout"
                            font: Theme.subtitleFont
                            color: Theme.textColor
                        }

                        Item { Layout.fillWidth: true }

                        AccessibleButton {
                            text: TranslationManager.translate("settings.layout.reset", "Reset to Default")
                            accessibleName: TranslationManager.translate("settings.layout.reset", "Reset to Default")
                            onClicked: resetConfirm.open()
                        }
                    }

                    // Instructions
                    Tr {
                        key: "settings.layout.instructions"
                        fallback: "Tap + to add widgets. Drag a widget to reorder it or move it to another zone. Tap a widget to select it, then tap its gear icon (or long-press) to change options."
                        color: Theme.textSecondaryColor
                        font: Theme.captionFont
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                    }

                    // Status Bar zone (visible on all pages)
                    LayoutEditorZone {
                        Layout.fillWidth: true
                        zoneName: "statusBar"
                        dragLayer: chipDragLayer
                        zoneLabel: TranslationManager.translate("settings.layout.zone.statusbar", "Status Bar (All Pages)")
                        items: layoutTab.getZoneItems("statusBar")
                        selectedItemId: layoutTab.selectedItemId
                        zoneSelected: layoutTab.selectedZoneName === "statusBar"

                        onItemTapped: function(itemId) { layoutTab.onItemTapped(itemId, "statusBar") }
                        onZoneTapped: layoutTab.onZoneTapped("statusBar")
                        onItemRemoved: function(itemId) { layoutTab.onItemRemoved(itemId, "statusBar") }
                        onMoveLeft: function(itemId) { layoutTab.onMoveLeft(itemId, "statusBar") }
                        onMoveRight: function(itemId) { layoutTab.onMoveRight(itemId, "statusBar") }
                        onReorder: function(from, to) { layoutWrite.submit("reorderItem", { zoneName: "statusBar", fromIndex: from, toIndex: to }, -1) }
                        onMovedToZone: function(itemId, toZone, index) { layoutTab.onMovedToZone(itemId, "statusBar", toZone, index) }
                        onAddItemRequested: function(type) { layoutWrite.submit("addItem", { type: type, zone: "statusBar", index: -1 }, -1) }
                        onEditCustomRequested: function(itemId, zoneName) { layoutTab.openCustomEditor(itemId, zoneName) }
                        onZoneOptionsRequested: layoutTab.openZoneOptions(zoneName, zoneLabel)

                    }

                    // Zone cards - paired top zones
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacingMedium

                        LayoutEditorZone {
                            Layout.fillWidth: true
                            zoneName: "topLeft"
                            dragLayer: chipDragLayer
                            zoneLabel: TranslationManager.translate("settings.layout.zone.topleft", "Top Bar (Left)")
                            items: layoutTab.getZoneItems("topLeft")
                            selectedItemId: layoutTab.selectedItemId
                            zoneSelected: layoutTab.selectedZoneName === "topLeft"

                            onItemTapped: function(itemId) { layoutTab.onItemTapped(itemId, "topLeft") }
                            onZoneTapped: layoutTab.onZoneTapped("topLeft")
                            onItemRemoved: function(itemId) { layoutTab.onItemRemoved(itemId, "topLeft") }
                            onMoveLeft: function(itemId) { layoutTab.onMoveLeft(itemId, "topLeft") }
                            onMoveRight: function(itemId) { layoutTab.onMoveRight(itemId, "topLeft") }
                            onReorder: function(from, to) { layoutWrite.submit("reorderItem", { zoneName: "topLeft", fromIndex: from, toIndex: to }, -1) }
                            onMovedToZone: function(itemId, toZone, index) { layoutTab.onMovedToZone(itemId, "topLeft", toZone, index) }
                            onAddItemRequested: function(type) { layoutWrite.submit("addItem", { type: type, zone: "topLeft", index: -1 }, -1) }
                            onEditCustomRequested: function(itemId, zoneName) { layoutTab.openCustomEditor(itemId, zoneName) }
                        onZoneOptionsRequested: layoutTab.openZoneOptions(zoneName, zoneLabel)
    
                        }

                        LayoutEditorZone {
                            Layout.fillWidth: true
                            zoneName: "topRight"
                            dragLayer: chipDragLayer
                            zoneLabel: TranslationManager.translate("settings.layout.zone.topright", "Top Bar (Right)")
                            items: layoutTab.getZoneItems("topRight")
                            selectedItemId: layoutTab.selectedItemId
                            zoneSelected: layoutTab.selectedZoneName === "topRight"

                            onItemTapped: function(itemId) { layoutTab.onItemTapped(itemId, "topRight") }
                            onZoneTapped: layoutTab.onZoneTapped("topRight")
                            onItemRemoved: function(itemId) { layoutTab.onItemRemoved(itemId, "topRight") }
                            onMoveLeft: function(itemId) { layoutTab.onMoveLeft(itemId, "topRight") }
                            onMoveRight: function(itemId) { layoutTab.onMoveRight(itemId, "topRight") }
                            onReorder: function(from, to) { layoutWrite.submit("reorderItem", { zoneName: "topRight", fromIndex: from, toIndex: to }, -1) }
                            onMovedToZone: function(itemId, toZone, index) { layoutTab.onMovedToZone(itemId, "topRight", toZone, index) }
                            onAddItemRequested: function(type) { layoutWrite.submit("addItem", { type: type, zone: "topRight", index: -1 }, -1) }
                            onEditCustomRequested: function(itemId, zoneName) { layoutTab.openCustomEditor(itemId, zoneName) }
                        onZoneOptionsRequested: layoutTab.openZoneOptions(zoneName, zoneLabel)
    
                        }
                    }

                    // Center Status zone (readouts)
                    LayoutEditorZone {
                        Layout.fillWidth: true
                        zoneName: "centerStatus"
                        dragLayer: chipDragLayer
                        zoneLabel: TranslationManager.translate("settings.layout.zone.centerstatus", "Center - Top")
                        items: layoutTab.getZoneItems("centerStatus")
                        selectedItemId: layoutTab.selectedItemId
                        zoneSelected: layoutTab.selectedZoneName === "centerStatus"
                        showPositionControls: true
                        yOffset: layoutTab.getZoneYOffset("centerStatus")
                        zoneScale: layoutTab.getZoneScale("centerStatus")

                        onItemTapped: function(itemId) { layoutTab.onItemTapped(itemId, "centerStatus") }
                        onZoneTapped: layoutTab.onZoneTapped("centerStatus")
                        onItemRemoved: function(itemId) { layoutTab.onItemRemoved(itemId, "centerStatus") }
                        onMoveLeft: function(itemId) { layoutTab.onMoveLeft(itemId, "centerStatus") }
                        onMoveRight: function(itemId) { layoutTab.onMoveRight(itemId, "centerStatus") }
                        onReorder: function(from, to) { layoutWrite.submit("reorderItem", { zoneName: "centerStatus", fromIndex: from, toIndex: to }, -1) }
                        onMovedToZone: function(itemId, toZone, index) { layoutTab.onMovedToZone(itemId, "centerStatus", toZone, index) }
                        onAddItemRequested: function(type) { layoutWrite.submit("addItem", { type: type, zone: "centerStatus", index: -1 }, -1) }
                        onEditCustomRequested: function(itemId, zoneName) { layoutTab.openCustomEditor(itemId, zoneName) }
                        onZoneOptionsRequested: layoutTab.openZoneOptions(zoneName, zoneLabel)

                        onMoveUp: layoutWrite.submit("setZoneYOffset", { zoneName: "centerStatus", offset: yOffset - 5 }, -1)
                        onMoveDown: layoutWrite.submit("setZoneYOffset", { zoneName: "centerStatus", offset: yOffset + 5 }, -1)
                        onScaleUp: layoutWrite.submit("setZoneScale", { zoneName: "centerStatus", scale: zoneScale + 0.05 }, -1)
                        onScaleDown: layoutWrite.submit("setZoneScale", { zoneName: "centerStatus", scale: zoneScale - 0.05 }, -1)
                    }

                    // Center Top zone
                    LayoutEditorZone {
                        Layout.fillWidth: true
                        zoneName: "centerTop"
                        dragLayer: chipDragLayer
                        zoneLabel: TranslationManager.translate("settings.layout.zone.centertop", "Center - Action Buttons")
                        items: layoutTab.getZoneItems("centerTop")
                        selectedItemId: layoutTab.selectedItemId
                        zoneSelected: layoutTab.selectedZoneName === "centerTop"
                        showPositionControls: true
                        yOffset: layoutTab.getZoneYOffset("centerTop")
                        zoneScale: layoutTab.getZoneScale("centerTop")

                        onItemTapped: function(itemId) { layoutTab.onItemTapped(itemId, "centerTop") }
                        onZoneTapped: layoutTab.onZoneTapped("centerTop")
                        onItemRemoved: function(itemId) { layoutTab.onItemRemoved(itemId, "centerTop") }
                        onMoveLeft: function(itemId) { layoutTab.onMoveLeft(itemId, "centerTop") }
                        onMoveRight: function(itemId) { layoutTab.onMoveRight(itemId, "centerTop") }
                        onReorder: function(from, to) { layoutWrite.submit("reorderItem", { zoneName: "centerTop", fromIndex: from, toIndex: to }, -1) }
                        onMovedToZone: function(itemId, toZone, index) { layoutTab.onMovedToZone(itemId, "centerTop", toZone, index) }
                        onAddItemRequested: function(type) { layoutWrite.submit("addItem", { type: type, zone: "centerTop", index: -1 }, -1) }
                        onEditCustomRequested: function(itemId, zoneName) { layoutTab.openCustomEditor(itemId, zoneName) }
                        onZoneOptionsRequested: layoutTab.openZoneOptions(zoneName, zoneLabel)

                        onMoveUp: layoutWrite.submit("setZoneYOffset", { zoneName: "centerTop", offset: yOffset - 5 }, -1)
                        onMoveDown: layoutWrite.submit("setZoneYOffset", { zoneName: "centerTop", offset: yOffset + 5 }, -1)
                        onScaleUp: layoutWrite.submit("setZoneScale", { zoneName: "centerTop", scale: zoneScale + 0.05 }, -1)
                        onScaleDown: layoutWrite.submit("setZoneScale", { zoneName: "centerTop", scale: zoneScale - 0.05 }, -1)
                    }

                    // Center Middle zone
                    LayoutEditorZone {
                        Layout.fillWidth: true
                        zoneName: "centerMiddle"
                        dragLayer: chipDragLayer
                        zoneLabel: TranslationManager.translate("settings.layout.zone.centermiddle", "Center - Info")
                        items: layoutTab.getZoneItems("centerMiddle")
                        selectedItemId: layoutTab.selectedItemId
                        zoneSelected: layoutTab.selectedZoneName === "centerMiddle"
                        showPositionControls: true
                        yOffset: layoutTab.getZoneYOffset("centerMiddle")
                        zoneScale: layoutTab.getZoneScale("centerMiddle")

                        onItemTapped: function(itemId) { layoutTab.onItemTapped(itemId, "centerMiddle") }
                        onZoneTapped: layoutTab.onZoneTapped("centerMiddle")
                        onItemRemoved: function(itemId) { layoutTab.onItemRemoved(itemId, "centerMiddle") }
                        onMoveLeft: function(itemId) { layoutTab.onMoveLeft(itemId, "centerMiddle") }
                        onMoveRight: function(itemId) { layoutTab.onMoveRight(itemId, "centerMiddle") }
                        onReorder: function(from, to) { layoutWrite.submit("reorderItem", { zoneName: "centerMiddle", fromIndex: from, toIndex: to }, -1) }
                        onMovedToZone: function(itemId, toZone, index) { layoutTab.onMovedToZone(itemId, "centerMiddle", toZone, index) }
                        onAddItemRequested: function(type) { layoutWrite.submit("addItem", { type: type, zone: "centerMiddle", index: -1 }, -1) }
                        onEditCustomRequested: function(itemId, zoneName) { layoutTab.openCustomEditor(itemId, zoneName) }
                        onZoneOptionsRequested: layoutTab.openZoneOptions(zoneName, zoneLabel)

                        onMoveUp: layoutWrite.submit("setZoneYOffset", { zoneName: "centerMiddle", offset: yOffset - 5 }, -1)
                        onMoveDown: layoutWrite.submit("setZoneYOffset", { zoneName: "centerMiddle", offset: yOffset + 5 }, -1)
                        onScaleUp: layoutWrite.submit("setZoneScale", { zoneName: "centerMiddle", scale: zoneScale + 0.05 }, -1)
                        onScaleDown: layoutWrite.submit("setZoneScale", { zoneName: "centerMiddle", scale: zoneScale - 0.05 }, -1)
                    }

                    // Lower-mid bar: listed above the bottom-bar zones to match its on-screen position.
                    LayoutEditorZone {
                        Layout.fillWidth: true
                        zoneName: "lowerMidBar"
                        dragLayer: chipDragLayer
                        zoneLabel: TranslationManager.translate("settings.layout.zone.lowermidbar", "Lower Mid Bar")
                        items: layoutTab.getZoneItems("lowerMidBar")
                        selectedItemId: layoutTab.selectedItemId
                        zoneSelected: layoutTab.selectedZoneName === "lowerMidBar"
                        showPositionControls: true
                        yOffset: layoutTab.getZoneYOffset("lowerMidBar")
                        zoneScale: layoutTab.getZoneScale("lowerMidBar")

                        onItemTapped: function(itemId) { layoutTab.onItemTapped(itemId, "lowerMidBar") }
                        onZoneTapped: layoutTab.onZoneTapped("lowerMidBar")
                        onItemRemoved: function(itemId) { layoutTab.onItemRemoved(itemId, "lowerMidBar") }
                        onMoveLeft: function(itemId) { layoutTab.onMoveLeft(itemId, "lowerMidBar") }
                        onMoveRight: function(itemId) { layoutTab.onMoveRight(itemId, "lowerMidBar") }
                        onReorder: function(from, to) { layoutWrite.submit("reorderItem", { zoneName: "lowerMidBar", fromIndex: from, toIndex: to }, -1) }
                        onMovedToZone: function(itemId, toZone, index) { layoutTab.onMovedToZone(itemId, "lowerMidBar", toZone, index) }
                        onAddItemRequested: function(type) { layoutWrite.submit("addItem", { type: type, zone: "lowerMidBar", index: -1 }, -1) }
                        onEditCustomRequested: function(itemId, zoneName) { layoutTab.openCustomEditor(itemId, zoneName) }
                        onZoneOptionsRequested: layoutTab.openZoneOptions(zoneName, zoneLabel)

                        onMoveUp: layoutWrite.submit("setZoneYOffset", { zoneName: "lowerMidBar", offset: yOffset - 5 }, -1)
                        onMoveDown: layoutWrite.submit("setZoneYOffset", { zoneName: "lowerMidBar", offset: yOffset + 5 }, -1)
                        onScaleUp: layoutWrite.submit("setZoneScale", { zoneName: "lowerMidBar", scale: zoneScale + 0.05 }, -1)
                        onScaleDown: layoutWrite.submit("setZoneScale", { zoneName: "lowerMidBar", scale: zoneScale - 0.05 }, -1)
                    }

                    // Bottom bar zones
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacingMedium

                        LayoutEditorZone {
                            Layout.fillWidth: true
                            zoneName: "bottomLeft"
                            dragLayer: chipDragLayer
                            zoneLabel: TranslationManager.translate("settings.layout.zone.bottomleft", "Bottom Bar (Left)")
                            items: layoutTab.getZoneItems("bottomLeft")
                            selectedItemId: layoutTab.selectedItemId
                            zoneSelected: layoutTab.selectedZoneName === "bottomLeft"

                            onItemTapped: function(itemId) { layoutTab.onItemTapped(itemId, "bottomLeft") }
                            onZoneTapped: layoutTab.onZoneTapped("bottomLeft")
                            onItemRemoved: function(itemId) { layoutTab.onItemRemoved(itemId, "bottomLeft") }
                            onMoveLeft: function(itemId) { layoutTab.onMoveLeft(itemId, "bottomLeft") }
                            onMoveRight: function(itemId) { layoutTab.onMoveRight(itemId, "bottomLeft") }
                            onReorder: function(from, to) { layoutWrite.submit("reorderItem", { zoneName: "bottomLeft", fromIndex: from, toIndex: to }, -1) }
                            onMovedToZone: function(itemId, toZone, index) { layoutTab.onMovedToZone(itemId, "bottomLeft", toZone, index) }
                            onAddItemRequested: function(type) { layoutWrite.submit("addItem", { type: type, zone: "bottomLeft", index: -1 }, -1) }
                            onEditCustomRequested: function(itemId, zoneName) { layoutTab.openCustomEditor(itemId, zoneName) }
                        onZoneOptionsRequested: layoutTab.openZoneOptions(zoneName, zoneLabel)
    
                        }

                        LayoutEditorZone {
                            Layout.fillWidth: true
                            zoneName: "bottomRight"
                            dragLayer: chipDragLayer
                            zoneLabel: TranslationManager.translate("settings.layout.zone.bottomright", "Bottom Bar (Right)")
                            items: layoutTab.getZoneItems("bottomRight")
                            selectedItemId: layoutTab.selectedItemId
                            zoneSelected: layoutTab.selectedZoneName === "bottomRight"

                            onItemTapped: function(itemId) { layoutTab.onItemTapped(itemId, "bottomRight") }
                            onZoneTapped: layoutTab.onZoneTapped("bottomRight")
                            onItemRemoved: function(itemId) { layoutTab.onItemRemoved(itemId, "bottomRight") }
                            onMoveLeft: function(itemId) { layoutTab.onMoveLeft(itemId, "bottomRight") }
                            onMoveRight: function(itemId) { layoutTab.onMoveRight(itemId, "bottomRight") }
                            onReorder: function(from, to) { layoutWrite.submit("reorderItem", { zoneName: "bottomRight", fromIndex: from, toIndex: to }, -1) }
                            onMovedToZone: function(itemId, toZone, index) { layoutTab.onMovedToZone(itemId, "bottomRight", toZone, index) }
                            onAddItemRequested: function(type) { layoutWrite.submit("addItem", { type: type, zone: "bottomRight", index: -1 }, -1) }
                            onEditCustomRequested: function(itemId, zoneName) { layoutTab.openCustomEditor(itemId, zoneName) }
                        onZoneOptionsRequested: layoutTab.openZoneOptions(zoneName, zoneLabel)

                        }
                    }
                }
            }

            // Right column: live preview + Library. Scrollable so the Library stays
            // reachable even when the (large) preview would otherwise push it off.
            ScrollView {
                id: rightScroll
                // Roughly an even split so the preview is large enough to be useful.
                Layout.preferredWidth: Math.max(Theme.scaled(380), layoutTab.width * 0.42)
                Layout.minimumWidth: Theme.scaled(340)
                Layout.fillHeight: true
                rightPadding: effectiveScrollBarWidth
                contentWidth: availableWidth
                contentHeight: rightContent.implicitHeight
                clip: true

                ColumnLayout {
                    id: rightContent
                    width: rightScroll.availableWidth
                    height: implicitHeight
                    spacing: Theme.spacingMedium

                    Tr {
                        key: "settings.layout.preview"
                        fallback: "Preview"
                        color: Theme.textColor
                        font: Theme.subtitleFont
                        Layout.fillWidth: true
                    }

                    // Live home-screen preview (8:5, matches the 960x600 device reference aspect)
                    Rectangle {
                        id: previewBox
                        Layout.fillWidth: true
                        Layout.preferredHeight: width / 1.6
                        color: Theme.backgroundColor
                        radius: Theme.cardRadius
                        border.color: Theme.borderColor
                        border.width: 1
                        clip: true

                        LayoutPreview {
                            anchors.fill: parent
                            anchors.margins: Theme.scaled(4)
                        }
                    }

                    LibraryPanel {
                        Layout.fillWidth: true
                        SettingsSearch.title: TranslationManager.translate("settings.search.widgetLibrary", "Widget library")
                        // Fill the leftover viewport height, clamped to a usable minimum so the column
                        // scrolls rather than hiding the Library when the preview is tall.
                        Layout.preferredHeight: Math.max(Theme.scaled(340),
                            rightScroll.height - previewBox.height - Theme.scaled(56))

                        selectedItemId: layoutTab.selectedItemId
                        selectedFromZone: layoutTab.selectedFromZone
                        selectedZoneName: layoutTab.selectedZoneName
                    }
                }
            }
        }
    }
}
