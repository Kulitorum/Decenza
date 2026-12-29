// Bound: Loader sourceComponents reference outer ids. No Repeater or delegate here, so no
// `required property` is needed.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtQuick.Layouts
import QtQuick.Window
import Decenza
import "../components/BagName.js" as BagName
import "../components/EquipmentSummaryFormat.js" as EquipmentSummaryFormat
import "../components/layout/PillFit.js" as PillFit

T.Page {
    id: idlePage
    // Declarative so it re-evaluates on a language change.
    readonly property string pageTitle: TranslationManager.translate("idle.pageTitle", "Idle")

    objectName: "idlePage"
    StatusToast { id: homeOperationToast; error: true; durationMs: 5000 }

    function showHomeOperationError(message) {
        var text = message || TranslationManager.translate(
            "idle.operationFailed", "The selection could not be changed. Please try again.")
        homeOperationToast.show(text)
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null
                && AccessibilityManager.enabled)
            AccessibilityManager.announce(text, true)
    }
    background: ThemedPageBackground {}

    StackView.onActivated: {
        // A picker popup destroyed while open (e.g. a layout rebuild) never fired
        // onClosed, so clear any leftover slide offset.
        idlePage.releasePanelClearance()
        if (AppShell.pendingBrewDialog) {
            AppShell.pendingBrewDialog = false
            AppShell.brewSettingsRequested()
        }
    }

    // Developer shortcut: hold the top-right corner to simulate a completed shot.
    // Simulation Mode only: it saves into the real shot history and clears the
    // current shot notes, and the corner is easy to hold by accident on a release tablet.
    Item {
        // DE1Device.simulationMode is the live state; Settings.app.simulationMode is the
        // choice for the next launch, and Ctrl+D changes only the device's.
        visible: DE1Device.simulationMode
        anchors.top: parent.top
        anchors.right: parent.right
        width: Theme.scaled(80)
        height: Theme.scaled(80)
        z: 100

        Timer {
            id: fakeShortHoldTimer
            interval: 5000
            onTriggered: {
                WebDebugLogger.debug("Shot", "IdlePage", ["DEV: Simulating completed shot"].map(String).join(" "))
                HomePresetActions.generateFakeShot()
            }
        }

        MouseArea {
            anchors.fill: parent
            onPressed: fakeShortHoldTimer.start()
            onReleased: fakeShortHoldTimer.stop()
            onCanceled: fakeShortHoldTimer.stop()
        }
    }

    // ============================================================
    // Layout configuration
    // ============================================================

    // Same host-backed snapshot StatusBar and the layout editors use.
    property var layoutConfig: {
        var raw = LayoutService.layoutConfiguration
        try {
            return JSON.parse(raw)
        } catch(e) {
            return { zones: {} }
        }
    }

    property var topLeftItems: layoutConfig.zones ? (layoutConfig.zones.topLeft || []) : []
    property var topRightItems: layoutConfig.zones ? (layoutConfig.zones.topRight || []) : []
    property var centerStatusItems: layoutConfig.zones ? (layoutConfig.zones.centerStatus || []) : []
    property var centerTopItems: layoutConfig.zones ? (layoutConfig.zones.centerTop || []) : []
    property var centerMiddleItems: layoutConfig.zones ? (layoutConfig.zones.centerMiddle || []) : []
    property var bottomLeftItems: layoutConfig.zones ? (layoutConfig.zones.bottomLeft || []) : []
    property var bottomRightItems: layoutConfig.zones ? (layoutConfig.zones.bottomRight || []) : []
    property var lowerMidBarItems: layoutConfig.zones ? (layoutConfig.zones.lowerMidBar || []) : []

    // Reading layoutConfig makes these method-backed bindings refresh with the snapshot.
    property int centerStatusYOffset: { var d = layoutConfig; return LayoutService.getZoneYOffset("centerStatus") }
    property int centerTopYOffset: { var d = layoutConfig; return LayoutService.getZoneYOffset("centerTop") }
    property int centerMiddleYOffset: { var d = layoutConfig; return LayoutService.getZoneYOffset("centerMiddle") }

    property real centerStatusScale: { var d = layoutConfig; return LayoutService.getZoneScale("centerStatus") }
    property real centerTopScale: { var d = layoutConfig; return LayoutService.getZoneScale("centerTop") }
    property real centerMiddleScale: { var d = layoutConfig; return LayoutService.getZoneScale("centerMiddle") }

    // Every zone must be wired to its options explicitly: an unpassed option silently
    // falls back to the zone component's default, not what LayoutPreview shows.
    function zoneOpts(zone: string): var {
        return (layoutConfig.zoneOptions && layoutConfig.zoneOptions[zone]) || ({})
    }

    // "compact" | "large"; bars grow to fit large items.
    function zoneItemSize(zone: string): string {
        return zoneOpts(zone).itemSize || "compact"
    }

    // ============================================================
    // Transient panel clearance (idle-page-panel-clearance)
    // A quick-picker popup makes room by sliding the OTHER idle content, never
    // itself: a lower-half popup lifts the content UP, an upper-half one pushes it
    // DOWN. A view offset only; saved zone config is untouched.
    // ============================================================
    property real bottomPanelClearance: 0   // content above slides up (lower-half popup)
    property real topPanelClearance: 0      // content below slides down (upper-half popup)

    // Upper bound so a slide never pushes content off-screen under a bar.
    readonly property real _maxPanelClearance:
        Math.max(0, idlePage.height - Theme.statusBarHeight - Theme.bottomBarHeight - Theme.scaled(120))

    // Un-offset extents of the movable idle content (read raw so the test can't
    // feed back into the offset it produces).
    //
    // Uses the SOLVED lowerMidBarBottom, which descends when the column crowds the
    // band; bottomBar.y or the rest position would mis-measure once it slides. The
    // squeeze moves only the band's top edge, so it does not affect this.
    //
    // The band's BOX bottom, not its painted bottom: over-requesting clearance for
    // a popup is safe, under-requesting is not.
    readonly property real _idleContentBottom: {
        var colBottom = centerContent.y + centerContent.height
        var bandBottom = lowerMidBarVisible ? idlePage.lowerMidBarBottom : 0
        return Math.max(colBottom, bandBottom)
    }
    readonly property real _idleContentTop: centerContent.y

    // Called by a picker as its popup opens; panelTop is in idlePage coords.
    //
    // topPanelClearance slides the centre column DOWN but not the band, so an
    // upper-half picker makes the band yield too, exactly as a carousel does.
    function requestPanelClearance(panelTop: real, panelHeight: real): void {
        var panelBottom = panelTop + panelHeight
        if ((panelTop + panelBottom) / 2 >= idlePage.height / 2) {
            let up = idlePage._idleContentBottom - panelTop + Theme.spacingSmall
            idlePage.bottomPanelClearance = Math.max(0, Math.min(up, idlePage._maxPanelClearance))
            idlePage.topPanelClearance = 0
        } else {
            let down = panelBottom - idlePage._idleContentTop + Theme.spacingSmall
            idlePage.topPanelClearance = Math.max(0, Math.min(down, idlePage._maxPanelClearance))
            idlePage.bottomPanelClearance = 0
        }
    }
    function releasePanelClearance() {
        idlePage.bottomPanelClearance = 0
        idlePage.topPanelClearance = 0
    }

    // An open center-zone carousel grows the centre column down towards the
    // bottom-anchored lower-mid band. The band yields, cheapest first: it descends
    // into the empty gap under it (lowerMidBarBottom), then shrinks until its content
    // clears the column (lowerMidBarClearHeight), and only then is HIDDEN. Shrinking
    // moves only the band's own top edge, so nothing above it re-flows. (Centre-zone
    // readouts sized to content re-flow the column once, at rest: PR Kulitorum/Decenza#1848.)
    //
    // Compares VALUES, never the rendered lowerMidBar.y: the band's height and
    // bottomMargin and the preset row all animate with independent lag, so a
    // rendered-geometry predicate goes transiently true mid-animation and flashes
    // the fade on every carousel open. A switch straight to a shorter preset row
    // (LayoutActions assigns activePresetFunction directly, never via "") un-squeezes
    // the band, which is intended.
    //
    // Gated on an open carousel while lowerMidBarClearHeight is not: a column that
    // crowds the band with no preset row open squeezes it to the minimum and then
    // overlaps, with no fade, so the resting idle screen is unchanged.
    readonly property bool carouselOverlapsBand: {
        if (idlePage.activePresetFunction === "" || !idlePage.lowerMidBarVisible)
            return false
        return idlePage.lowerMidBarClearHeight < idlePage.lowerMidBarMinHeight
    }

    Component.onCompleted: {
        BagService.requestInventory()
        EquipmentService.requestInventory()
        RecipeService.requestInventory()
    }

    // A pager's width is its row's Loader width (the pill-row id lives inside the
    // Loader's Component scope), less PresetPillRow's ringOutset on each side.
    readonly property real _pillRingOutset: Theme.scaled(PillFit.selectionRing) + Theme.focusMargin
    function _pillAvail(rowWidth: real): real { return Math.max(0, rowWidth - 2 * _pillRingOutset) }

    // The three MRU rows hold their order while open (PresetInventory). The
    // StackView check matters: activePresetFunction is NOT cleared by navigation,
    // so without it anything created on e.g. the Recipes page would sit at the tail.
    function _orderFrozen(row: var): bool {
        return activePresetFunction === row && StackView.status === StackView.Active
    }
    // Which MRU row is open, so the close edge can be detected in one place.
    property string _openMruRow: ""
    function _liftOrderFreeze(row: var): void {
        if (row === "recipes") {
            recipeInventory.release()
            RecipeService.requestInventory()
        } else if (row === "beans") {
            bagInventory.release()
            BagService.requestInventory()
        } else if (row === "equipment") {
            equipmentInventory.release()
            EquipmentService.requestInventory()
        }
    }

    // Beans pill row (bean-bag-inventory): pills are bags, selection is
    // activeBagId, no dirty state (edits write through). inventoryReady is MRU-ordered.
    PresetInventory { id: bagInventory }
    readonly property alias inventoryBags: bagInventory.items
    readonly property var _bagPills: inventoryBags.map(function(b) { return HomePresetActions.bagPill(b) })
    readonly property PillPager beanPager: PillPager {
        pills: idlePage._bagPills
        availWidth: idlePage._pillAvail(beanPresetLoader.width)
    }
    readonly property var visibleBags: beanPager.slice(inventoryBags)
    readonly property var visibleBagPills: beanPager.slice(_bagPills)

    function startCurrentEspresso() { HomePresetActions.startEspresso() }

    Connections {
        target: BagService
        function onInventoryReady(bags) {
            bagInventory.adopt(bags, idlePage._orderFrozen("beans"))
            idlePage.beanPager.clamp()
        }
        function onBagsChanged() {
            BagService.requestInventory()
        }
        function onInventoryFailed() {
            idlePage.showHomeOperationError(TranslationManager.translate(
                "idle.bagInventoryFailed", "Could not load coffee bags. Reconnect and try again."))
        }
        function onBagActivated(bagId, success) {
            if (bagId !== idlePage._pendingBagActivationId) return
            idlePage._pendingBagActivationId = -1
            if (!success) idlePage.showHomeOperationError()
        }
    }
    property double _pendingBagActivationId: -1



    readonly property var brewUiPreferences: RecipeContext.preferences

    // Equipment pill row (add-basket-equipment): pills are packages, paged into
    // two-row pages (descriptive-recipe-names).
    PresetInventory { id: equipmentInventory }
    readonly property alias inventoryEquipment: equipmentInventory.items
    readonly property var _equipmentPills: inventoryEquipment.map(p => HomePresetActions.equipmentPill(p))
    readonly property PillPager equipmentPager: PillPager {
        pills: idlePage._equipmentPills
        availWidth: idlePage._pillAvail(equipmentPresetLoader.width)
    }
    readonly property var visibleEquipment: equipmentPager.slice(inventoryEquipment)

    Connections {
        target: EquipmentService
        function onInventoryReady(packages) {
            equipmentInventory.adopt(packages, idlePage._orderFrozen("equipment"))
            idlePage.equipmentPager.clamp()
        }
        function onPackagesChanged() {
            EquipmentService.requestInventory()
        }
        function onInventoryFailed(reason) {
            idlePage.showHomeOperationError(TranslationManager.translate(
                "idle.equipmentInventoryFailed", "Could not load equipment. Reconnect and try again."))
        }
        function onOperationCompleted(requestId, success, resultId, reason) {
            if (requestId !== idlePage._pendingEquipmentSelectionRequestId) return
            idlePage._pendingEquipmentSelectionRequestId = ""
            if (!success) idlePage.showHomeOperationError()
        }
    }
    property string _pendingEquipmentSelectionRequestId: ""

    // Recipe pill row (add-recipes): activation runs through MainController's
    // single path.
    PresetInventory { id: recipeInventory }
    readonly property alias inventoryRecipes: recipeInventory.items
    readonly property var _recipePills: inventoryRecipes.map(function(r) { return HomePresetActions.recipePill(r) })
    readonly property PillPager recipePager: PillPager {
        pills: idlePage._recipePills
        availWidth: idlePage._pillAvail(recipePresetLoader.width)
    }
    readonly property var visibleRecipes: recipePager.slice(inventoryRecipes)
    readonly property var visibleRecipePills: recipePager.slice(_recipePills)

    Connections {
        target: RecipeService
        function onInventoryReady(recipes) {
            recipeInventory.adopt(recipes, idlePage._orderFrozen("recipes"))
            idlePage.recipePager.clamp()
        }
        function onRecipesChanged() {
            RecipeService.requestInventory()
        }
        function onInventoryFailed(reason) {
            idlePage.showHomeOperationError(TranslationManager.translate(
                "idle.recipeInventoryFailed", "Could not load recipes. Reconnect and try again."))
        }
    }

    // The selected favorite is an ABSOLUTE index, so taps and selection map through the page.
    readonly property PillPager profilePager: PillPager {
        pills: HomePresetActions.favoritePills
        availWidth: idlePage._pillAvail(espressoColumnLoader.width)
    }
    readonly property var visibleProfiles: profilePager.slice(ProfileService.favoriteProfiles)

    // Flush and hot-water also select by ABSOLUTE index (Settings.brew).
    readonly property PillPager flushPager: PillPager {
        pills: idlePage.brewUiPreferences.flushPresets || []
        availWidth: idlePage._pillAvail(flushPresetLoader.width)
    }
    readonly property var visibleFlush: flushPager.slice(brewUiPreferences.flushPresets || [])

    readonly property PillPager hotWaterPager: PillPager {
        pills: idlePage.brewUiPreferences.waterVesselPresets || []
        availWidth: idlePage._pillAvail(hotWaterPresetLoader.width)
    }
    readonly property var visibleWaterVessels: hotWaterPager.slice(brewUiPreferences.waterVesselPresets || [])

    // Recipe selection is host-owned and shared with the compact RecipesItem.
    function tryStartRecipe(recipe: var): void { HomePresetActions.tapRecipe(recipe.id) }

    // Read by center-zone action items.
    property string activePresetFunction: ""  // "", "steam", "espresso", "hotwater", "flush", "beans", "equipment", "recipes"
    property bool _preparationRowSyncPending: false
    property string _pendingPreparationRowMode: ""

    function isPreparationMode(mode: string): bool {
        return PreparationService.state.isPreparationMode(mode)
    }

    // The row is local presentation state. Selecting a preparation row requests
    // the host mode and opens only after the host confirms it; closing the row
    // leaves host mode intact.
    function togglePresetFunction(mode: string): void {
        if (activePresetFunction === mode) {
            if (_pendingPreparationRowMode === mode)
                _pendingPreparationRowMode = ""
            activePresetFunction = ""
            return
        }
        if (mode === "recipes" && !HomePresetActions.selectPreparationMode("espresso"))
            return
        if (isPreparationMode(mode)) {
            if (!PreparationService.state.available)
                return
            _pendingPreparationRowMode = mode
            if (!PreparationService.state.selectMode(mode)) {
                if (_pendingPreparationRowMode === mode)
                    _pendingPreparationRowMode = ""
                return
            }
            if (mode === "steam")
                HomePresetActions.offerMilkSample("idleRow")
            if (PreparationService.state.mode === mode) {
                _pendingPreparationRowMode = ""
                activePresetFunction = mode
                return
            }
            // The row opens on the host's modeChanged.
            return
        }
        activePresetFunction = mode
    }

    function syncPreparationModeToRow() {
        if (StackView.status !== StackView.Active || !PreparationService.state.available)
            return
        if (_pendingPreparationRowMode !== "") {
            if (PreparationService.state.mode === _pendingPreparationRowMode) {
                activePresetFunction = PreparationService.state.mode
                _pendingPreparationRowMode = ""
            }
            return
        }
        // Follow host mode changes only while a preparation row is already open.
        // A closed row stays closed until this client requests one.
        if (isPreparationMode(activePresetFunction))
            activePresetFunction = PreparationService.state.mode
    }

    function preparationStateChanged() {
        if (!PreparationService.state.available)
            _pendingPreparationRowMode = ""
        if (StackView.status === StackView.Active) {
            syncPreparationModeToRow()
            _preparationRowSyncPending = false
        } else {
            _preparationRowSyncPending = true
        }
    }

    // The host owns bean-weight capture and dose updates; this page only presents them.
    property bool beanCaptureShown: false
    property string beanCaptureText: ""
    Timer { id: idleBeanCaptureTimer; interval: 3500; onTriggered: idlePage.beanCaptureShown = false }
    readonly property WeightCaptureState beanCapture: PreparationService.state.bean
    Connections {
        target: PreparationService.state
        function onBeanCaptured(grams) {
            if (idlePage.StackView.status !== StackView.Active
                    || PreparationService.state.mode !== "espresso")
                return
            idlePage.beanCaptureText = TranslationManager.translate("idle.doseCaptured", "Dose set: %1g").arg(grams.toFixed(1))
            idlePage.beanCaptureShown = true
            idleBeanCaptureTimer.restart()
            if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null
                    && AccessibilityManager.enabled)
                AccessibilityManager.announce(idlePage.beanCaptureText)
        }
    }

    // Published on Theme for DoseWeightItem, which can live outside IdlePage (the
    // persistent status bar) and so cannot reach beanCapture. Stricter than the
    // panel readout below, which keeps ticking for an already-captured load;
    // -1 = not weighing. The engine's re-arm (net change > rearmDelta) drops
    // isCaptured, so adding beans after capture goes live again.
    Binding {
        target: Theme
        property: "doseLiveNetG"
        value: (idlePage.visible && idlePage.beanCapture.active && idlePage.beanCapture.loadPresent && !idlePage.beanCapture.isCaptured
                && idlePage.brewUiPreferences.doseCupTareWeight > 0)
               ? Math.max(0, idlePage.beanCapture.netWeight) : -1
    }
    Binding {
        target: Theme
        property: "doseCaptureFlash"
        value: idlePage.visible && idlePage.beanCaptureShown
    }

    // The host owns milk capture and steam-time learning; this page offers a sample
    // when the Steam row opens. The toast is window-level, where the app's others sit.
    StatusToast { id: milkCaptureToast; parent: idlePage.Overlay.overlay; durationMs: 3500 }
    MilkCapture {
        id: idleMilkCapture
        onMilkCaptured: function(milk, t) {
            if (idlePage.StackView.status !== StackView.Active
                    || PreparationService.state.mode !== "steam")
                return
            const text = t > 0
                ? TranslationManager.translate("idle.steamCaptured", "Steam time: %1s for %2g milk").arg(t).arg(milk.toFixed(0))
                : TranslationManager.translate("scale.milkCaptured", "Milk captured: %1 g").arg(milk.toFixed(0))
            milkCaptureToast.show(text)
            if (AccessibilityManager.enabled)
                AccessibilityManager.announce(text)
        }
    }

    // Explain the settling wait without depending on the optional capture sound.
    Text {
        id: waitForBellHint
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: Theme.scaled(70)
        z: 1500
        width: Math.min(parent.width - Theme.scaled(32), implicitWidth)
        leftPadding: Theme.scaled(12)
        rightPadding: Theme.scaled(12)
        topPadding: Theme.scaled(8)
        bottomPadding: Theme.scaled(8)
        wrapMode: Text.WordWrap
        horizontalAlignment: Text.AlignHCenter
        // Outside [minNet, maxNet] no capture will ever fire, so don't tell the user
        // to wait for a bell that can't ring (a too-heavy cup or the wrong vessel).
        readonly property bool beansSettling: idlePage.beanCapture.active && !idlePage.beanCapture.isCaptured
                                              && idlePage.brewUiPreferences.doseCupTareWeight > 0
                                              && idlePage.beanCapture.loadPresent
                                              && idlePage.beanCapture.netWeight >= idlePage.beanCapture.minNet
                                              && idlePage.beanCapture.netWeight <= idlePage.beanCapture.maxNet
        readonly property bool milkSettling: idleMilkCapture.active && !idleMilkCapture.isCaptured
                                            && idleMilkCapture.cupWeight > 0
                                            && idleMilkCapture.loadPresent
                                            && idleMilkCapture.netWeight >= idleMilkCapture.minNet
                                            && idleMilkCapture.netWeight <= idleMilkCapture.maxNet
        readonly property string milkHint: SteamLabels.captureHint(idleMilkCapture)
        visible: beansSettling || milkSettling || milkHint !== ""
        text: milkHint !== "" ? milkHint
            : TranslationManager.translate("scale.waitForStableCapture", "Keep on the scale until the weight is captured")
        color: Theme.textColor
        font: Theme.bodyFont
        Rectangle { anchors.fill: parent; z: -1; color: Theme.cardBackgroundColor; radius: Theme.cardRadius }
    }

    StackView.onStatusChanged: {
        // The milk offer ends with the page, so the Steam row closes with it rather
        // than coming back showing the weight unarmed.
        if (StackView.status !== StackView.Active) {
            if (activePresetFunction === "steam")
                activePresetFunction = ""
            HomePresetActions.withdrawMilkSample("idleRow")
        }
        if (StackView.status === StackView.Active && _preparationRowSyncPending) {
            syncPreparationModeToRow()
            _preparationRowSyncPending = false
        }
        // Coming back with a row still open: an item created on the page we left
        // may have arrived mid-pop, while _orderFrozen() was true again. Take one
        // fresh list unfrozen so it shows MRU-first, not at the tail.
        if (StackView.status === StackView.Active && _openMruRow !== "")
            _liftOrderFreeze(_openMruRow)
    }

    Connections {
        target: PreparationService.state
        function onModeChanged() { idlePage.preparationStateChanged() }
        function onAvailableChanged() { idlePage.preparationStateChanged() }
        function onActionFailed(action, message) {
            if (idlePage._pendingPreparationRowMode === action)
                idlePage._pendingPreparationRowMode = ""
        }
    }

    onActivePresetFunctionChanged: {
        // A local close or inventory selection cancels any unacknowledged mode
        // request so a late host echo cannot reopen a row over the user's choice.
        if (_pendingPreparationRowMode !== "" && activePresetFunction !== _pendingPreparationRowMode)
            _pendingPreparationRowMode = ""
        if (activePresetFunction !== "steam")
            HomePresetActions.withdrawMilkSample("idleRow")
        var nowOpen = (activePresetFunction === "recipes" || activePresetFunction === "beans"
                       || activePresetFunction === "equipment") ? activePresetFunction : ""
        if (_openMruRow !== "" && _openMruRow !== nowOpen)
            _liftOrderFreeze(_openMruRow)
        _openMruRow = nowOpen

        // Rows (re)open on the first page, the most-recent items.
        if (activePresetFunction === "recipes") recipePager.pageIndex = 0
        else if (activePresetFunction === "beans") beanPager.pageIndex = 0
        else if (activePresetFunction === "espresso") profilePager.pageIndex = 0
        else if (activePresetFunction === "equipment") equipmentPager.pageIndex = 0
        else if (activePresetFunction === "flush") flushPager.pageIndex = 0
        else if (activePresetFunction === "hotwater") hotWaterPager.pageIndex = 0
        if (activePresetFunction === "steam") {
            HomePresetActions.announceSteamPitchers()
        } else if (AccessibilityManager.enabled && activePresetFunction !== "") {
            let names = []
            let selectedName = ""
            let noun = TranslationManager.translate("idle.accessible.presets", "presets")
            function pick(list, index) { return index >= 0 ? list[index] : "" }
            switch (activePresetFunction) {
                case "espresso":
                    names = idlePage.visibleProfiles.map(p => p.name)
                    selectedName = pick(names, idlePage.profilePager.onPage(HomePresetActions.selectedFavoriteIndex))
                    break
                case "hotwater":
                    names = idlePage.visibleWaterVessels.map(p => p.name)
                    selectedName = pick(names, idlePage.hotWaterPager.onPage(idlePage.brewUiPreferences.selectedWaterVessel))
                    break
                case "flush":
                    names = idlePage.visibleFlush.map(p => p.name)
                    selectedName = pick(names, idlePage.flushPager.onPage(idlePage.brewUiPreferences.selectedFlushPreset))
                    break
                case "beans":
                    names = idlePage.visibleBags.map(b => BagName.shortName(b))
                    selectedName = pick(names, idlePage.visibleBags.findIndex(b => b.id === BagService.activeBagId))
                    noun = TranslationManager.translate("idle.accessible.bags", "bags")
                    break
                case "equipment":
                    names = idlePage.visibleEquipment.map(p => EquipmentSummaryFormat.packageTitle(p))
                    selectedName = pick(names, idlePage.visibleEquipment.findIndex(p => p.id === EquipmentService.activePackageId))
                    noun = TranslationManager.translate("idle.accessible.equipmentPackages", "equipment packages")
                    break
                case "recipes":
                    names = idlePage.visibleRecipes.map(r => r.name)
                    selectedName = pick(names, idlePage.visibleRecipes.findIndex(r => r.id === MachineControlService.selectedRecipeId))
                    noun = TranslationManager.translate("idle.accessible.recipes", "recipes")
                    break
            }
            HomePresetActions.announcePills(names, selectedName, noun)
        }
    }

    // Click away to hide presets (off in accessibility mode to prevent mis-clicks)
    MouseArea {
        anchors.fill: parent
        z: -1
        enabled: idlePage.activePresetFunction !== "" &&
                 !(typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled)
        onClicked: idlePage.activePresetFunction = ""
    }

    // ============================================================
    // Top info section (from layout topLeft/topRight zones)
    // ============================================================
    ColumnLayout {
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Theme.standardMargin
        anchors.topMargin: Theme.pageTopMargin
        spacing: Theme.scaled(20)

        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            spacing: Theme.scaled(50)

            LayoutBarZone {
                zoneName: "topLeft"
                items: idlePage.topLeftItems
                distribution: idlePage.zoneOpts("topLeft").distribution || "packed"
                alignment: idlePage.zoneOpts("topLeft").alignment || "center"
                zoneStyle: idlePage.zoneOpts("topLeft").style || "standard"
                itemSize: idlePage.zoneItemSize("topLeft")
            }

            Item { Layout.fillWidth: true }

            LayoutBarZone {
                zoneName: "topRight"
                items: idlePage.topRightItems
                distribution: idlePage.zoneOpts("topRight").distribution || "packed"
                alignment: idlePage.zoneOpts("topRight").alignment || "center"
                zoneStyle: idlePage.zoneOpts("topRight").style || "standard"
                itemSize: idlePage.zoneItemSize("topRight")
            }
        }
    }

    // ============================================================
    // Center content (from layout centerTop/centerMiddle zones)
    // ============================================================
    ColumnLayout {
        id: centerContent
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.verticalCenterOffset: Theme.scaled(50)
        anchors.leftMargin: Theme.standardMargin
        anchors.rightMargin: Theme.standardMargin
        spacing: Theme.scaled(20)
        transform: Translate {
            y: -idlePage.bottomPanelClearance + idlePage.topPanelClearance
            // qmllint disable Quick.layout-positioning
            // False positive: this `y` is the Translate's, not the layout-managed item's.
            // Layout.topMargin, the linter's alternative, would re-measure the layout
            // on every animation frame.
            Behavior on y { NumberAnimation { duration: 200; easing.type: Easing.OutQuad } }
            // qmllint enable Quick.layout-positioning
        }

        // Status readouts (temp, water level, connection)
        LayoutCenterZone {
            Layout.fillWidth: true
            Layout.topMargin: idlePage.centerStatusYOffset
            zoneName: "centerStatus"
            items: idlePage.centerStatusItems
            visible: idlePage.centerStatusItems.length > 0
            zoneScale: idlePage.centerStatusScale
            alignment: idlePage.zoneOpts("centerStatus").alignment || "center"
            zoneStyle: idlePage.zoneOpts("centerStatus").style || "standard"
        }

        // Main action buttons from centerTop zone
        LayoutCenterZone {
            id: centerTopZone
            Layout.fillWidth: true
            Layout.topMargin: idlePage.centerTopYOffset
            zoneName: "centerTop"
            items: idlePage.centerTopItems
            zoneScale: idlePage.centerTopScale
            alignment: idlePage.zoneOpts("centerTop").alignment || "center"
            zoneStyle: idlePage.zoneOpts("centerTop").style || "standard"
        }

        // Inline preset rows (for center-zone action buttons)
        Item {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredHeight: idlePage.activePresetFunction !== "" ? activePresetRow.implicitHeight : 0
            Layout.fillWidth: true
            Layout.maximumWidth: Theme.scaled(900)
            Layout.leftMargin: Theme.standardMargin
            Layout.rightMargin: Theme.standardMargin
            clip: true

            property var activePresetRow: {
                switch (idlePage.activePresetFunction) {
                    case "steam": return steamPresetLoader
                    case "espresso": return espressoColumnLoader
                    case "hotwater": return hotWaterPresetLoader
                    case "flush": return flushPresetLoader
                    case "beans": return beanPresetLoader
                    case "equipment": return equipmentPresetLoader
                    case "recipes": return recipePresetLoader
                    default: return steamPresetLoader
                }
            }

            Behavior on Layout.preferredHeight {
                NumberAnimation { duration: 200; easing.type: Easing.OutQuad }
            }

            Loader {
                id: steamPresetLoader
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                active: idlePage.activePresetFunction === "steam"
                visible: active

                sourceComponent: SteamPitcherPicker {
                    width: parent ? parent.width : 0
                    maxWidth: steamPresetLoader.width
                    milkSurface: "idleRow"
                }
            }

            Loader {
                id: espressoColumnLoader
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                active: idlePage.activePresetFunction === "espresso"
                visible: active
                sourceComponent: Column {
                    width: parent ? parent.width : 0
                    spacing: Theme.scaled(8)

                    PresetPillRow {
                        anchors.horizontalCenter: parent.horizontalCenter
                        maxWidth: espressoColumnLoader.width

                        presets: idlePage.visibleProfiles
                        selectedIndex: idlePage.profilePager.onPage(HomePresetActions.selectedFavoriteIndex)
                        supportLongPress: true
                        modified: ProfileService.profileModified
                        modifiedIsReadOnly: ProfileService.isCurrentProfileReadOnly

                        pageCount: idlePage.profilePager.pageCount
                        pageIndex: idlePage.profilePager.pageIndex
                        prevPageAccessibleName: TranslationManager.translate("idle.pagination.previousProfiles", "Previous profiles")
                        nextPageAccessibleName: TranslationManager.translate("idle.pagination.nextProfiles", "Next profiles")
                        onPageChangeRequested: function(delta) {
                            idlePage.profilePager.turn(delta)
                        }

                        onPresetSelected: function(index) {
                            const preset = ProfileService.favoriteProfiles[idlePage.profilePager.pageStart + index]
                            if (preset && preset.filename) HomePresetActions.tapProfile(preset.filename)
                        }

                        onPresetLongPressed: function(index) {
                            var absIndex = idlePage.profilePager.pageStart + index
                            var preset = ProfileService.favoriteProfiles[absIndex]
                            if (preset && preset.filename) {
                                if (preset.filename !== ProfileService.currentProfileSummary.filename) {
                                    HomePresetActions.loadProfile(preset.filename)
                                }
                                profilePreviewPopup.profileFilename = preset.filename
                                profilePreviewPopup.profileName = preset.name || ""
                                profilePreviewPopup.open()
                            }
                        }
                    }

                    // Green pill showing non-favorite profile name
                    Row {
                        anchors.horizontalCenter: parent.horizontalCenter
                        visible: HomePresetActions.selectedFavoriteIndex === -1 && MachineControlService.appCanStart
                        spacing: Theme.scaled(8)

                        Rectangle {
                            id: nonFavoriteProfilePill
                            width: nonFavoriteProfileText.implicitWidth + Theme.scaled(40)
                            height: Theme.scaled(50)
                            radius: Theme.scaled(10)
                            color: Theme.successColor

                            activeFocusOnTab: true
                            Accessible.role: Accessible.Button
                            Accessible.name: (ProfileService.currentProfileSummary.name || "") + " " + TranslationManager.translate("idle.accessible.startespresso", "Start espresso")
                            Accessible.focusable: true
                            Accessible.onPressAction: idleNonFavMouseArea.clicked(null)
                            Keys.onReturnPressed: function(event) { idleNonFavMouseArea.clicked(null); event.accepted = true }
                            Keys.onSpacePressed: function(event) { idleNonFavMouseArea.clicked(null); event.accepted = true }

                            Text {
                                id: nonFavoriteProfileText
                                anchors.centerIn: parent
                                text: ProfileService.currentProfileSummary.name || ""
                                color: Theme.textOnFill(Theme.successColor)
                                font.pixelSize: Theme.scaled(16)
                                font.bold: true
                                Accessible.ignored: true
                            }

                            MouseArea {
                                id: idleNonFavMouseArea
                                anchors.fill: parent
                                onClicked: idlePage.startCurrentEspresso()
                            }
                        }

                        ProfileInfoButton {
                            anchors.verticalCenter: parent.verticalCenter
                            profileFilename: ProfileService.currentProfileSummary.filename || ""
                            profileName: ProfileService.currentProfileSummary.name || ""

                            onClicked: {
                                AppShell.profileInfoRequested(ProfileService.currentProfileSummary.filename || "",
                                                              ProfileService.currentProfileSummary.name || "")
                            }
                        }
                    }

                    // Bean weight readout
                    Row {
                        anchors.horizontalCenter: parent.horizontalCenter
                        visible: ScaleDevice.realScaleConnected
                                 && idlePage.brewUiPreferences.doseCupTareWeight > 0
                        spacing: Theme.scaled(8)

                        Text {
                            id: weighBeansText
                            horizontalAlignment: Text.AlignHCenter
                            readonly property bool showingPlacePrompt: !idlePage.beanCaptureShown
                                && !idlePage.beanCapture.loadPresent
                            text: {
                                if (idlePage.beanCaptureShown)
                                    return idlePage.beanCaptureText
                                if (idlePage.beanCapture.loadPresent)
                                    return idlePage.beanCapture.netWeight.toFixed(1) + " g " + TranslationManager.translate("idle.label.onScale", "on scale")
                                // The beep hint only when the sound will play (default off),
                                // same rule as the pitcher prompt.
                                return TranslationManager.translate("idle.label.placeBeansOnScale", "Place Beans on Scale") + "\n"
                                     + (idlePage.brewUiPreferences.doseCaptureSoundEnabled
                                         ? TranslationManager.translate("idle.label.placeBeansHint", "(and wait for the beep before removing)")
                                         : TranslationManager.translate("idle.label.placeHintNoSound", "(hold still until the weight registers)"))
                            }
                            color: idlePage.beanCaptureShown ? Theme.primaryTextColor : Theme.textSecondaryColor
                            font: Theme.labelFont
                            Accessible.role: Accessible.StaticText
                            Accessible.name: text
                            onShowingPlacePromptChanged: if (!showingPlacePrompt) opacity = 1.0
                            PromptPulse on opacity {
                                running: weighBeansText.showingPlacePrompt
                            }
                        }
                    }
                }
            }

            Loader {
                id: hotWaterPresetLoader
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                active: idlePage.activePresetFunction === "hotwater"
                visible: active
                sourceComponent: PresetPillRow {
                    maxWidth: hotWaterPresetLoader.width
                    presets: idlePage.visibleWaterVessels
                    selectedIndex: idlePage.hotWaterPager.onPage(idlePage.brewUiPreferences.selectedWaterVessel)

                    pageCount: idlePage.hotWaterPager.pageCount
                    pageIndex: idlePage.hotWaterPager.pageIndex
                    prevPageAccessibleName: TranslationManager.translate("idle.pagination.previousHotWater", "Previous vessels")
                    nextPageAccessibleName: TranslationManager.translate("idle.pagination.nextHotWater", "Next vessels")
                    onPageChangeRequested: function(delta) {
                        idlePage.hotWaterPager.turn(delta)
                    }

                    onPresetSelected: function(index) { HomePresetActions.tapWaterVessel(idlePage.hotWaterPager.pageStart + index) }
                }
            }

            Loader {
                id: flushPresetLoader
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                active: idlePage.activePresetFunction === "flush"
                visible: active
                sourceComponent: PresetPillRow {
                    maxWidth: flushPresetLoader.width
                    presets: idlePage.visibleFlush
                    selectedIndex: idlePage.flushPager.onPage(idlePage.brewUiPreferences.selectedFlushPreset)

                    pageCount: idlePage.flushPager.pageCount
                    pageIndex: idlePage.flushPager.pageIndex
                    prevPageAccessibleName: TranslationManager.translate("idle.pagination.previousFlush", "Previous flushes")
                    nextPageAccessibleName: TranslationManager.translate("idle.pagination.nextFlush", "Next flushes")
                    onPageChangeRequested: function(delta) {
                        idlePage.flushPager.turn(delta)
                    }

                    onPresetSelected: function(index) { HomePresetActions.tapFlushPreset(idlePage.flushPager.pageStart + index) }
                }
            }

            Loader {
                id: beanPresetLoader
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                active: idlePage.activePresetFunction === "beans"
                visible: active
                sourceComponent: PresetPillRow {
                    id: inlineBeanPresetRow
                    maxWidth: beanPresetLoader.width
                    presets: idlePage.visibleBagPills
                    selectedIndex: {
                        var list = idlePage.visibleBags
                        for (let i = 0; i < list.length; ++i) {
                            if (list[i].id === BagService.activeBagId) return i
                        }
                        return -1
                    }

                    pageCount: idlePage.beanPager.pageCount
                    pageIndex: idlePage.beanPager.pageIndex
                    prevPageAccessibleName: TranslationManager.translate("idle.pagination.previousBeans", "Previous beans")
                    nextPageAccessibleName: TranslationManager.translate("idle.pagination.nextBeans", "Next beans")
                    onPageChangeRequested: function(delta) {
                        idlePage.beanPager.turn(delta)
                    }

                    onPresetSelected: function(index) {
                        var bag = idlePage.visibleBags[index]
                        if (!bag) return
                        idlePage._pendingBagActivationId = bag.id
                        BagService.requestActivateBag(bag.id)
                    }
                }
            }

            Loader {
                id: equipmentPresetLoader
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                active: idlePage.activePresetFunction === "equipment"
                visible: active
                sourceComponent: PresetPillRow {
                    maxWidth: equipmentPresetLoader.width
                    presets: idlePage.equipmentPager.slice(idlePage._equipmentPills)
                    selectedIndex: idlePage.visibleEquipment.findIndex(p => p.id === EquipmentService.activePackageId)

                    pageCount: idlePage.equipmentPager.pageCount
                    pageIndex: idlePage.equipmentPager.pageIndex
                    prevPageAccessibleName: TranslationManager.translate("idle.pagination.previousEquipment", "Previous equipment")
                    nextPageAccessibleName: TranslationManager.translate("idle.pagination.nextEquipment", "Next equipment")
                    onPageChangeRequested: function(delta) {
                        idlePage.equipmentPager.turn(delta)
                    }

                    onPresetSelected: function(index) {
                        var pkg = idlePage.visibleEquipment[index]
                        if (!pkg) return
                        var requestId = EquipmentService.newRequestId()
                        idlePage._pendingEquipmentSelectionRequestId = requestId
                        EquipmentService.activatePackage(pkg.id, true, requestId)
                    }
                }
            }

            Loader {
                id: recipePresetLoader
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                active: idlePage.activePresetFunction === "recipes"
                visible: active
                sourceComponent: PresetPillRow {
                    maxWidth: recipePresetLoader.width
                    presets: idlePage.visibleRecipePills
                    selectedIndex: {
                        var list = idlePage.visibleRecipes
                        for (let i = 0; i < list.length; ++i) {
                            if (list[i].id === MachineControlService.selectedRecipeId) return i
                        }
                        return -1
                    }

                    pageCount: idlePage.recipePager.pageCount
                    pageIndex: idlePage.recipePager.pageIndex
                    prevPageAccessibleName: TranslationManager.translate("idle.pagination.previousRecipes", "Previous recipes")
                    nextPageAccessibleName: TranslationManager.translate("idle.pagination.nextRecipes", "Next recipes")
                    onPageChangeRequested: function(delta) {
                        idlePage.recipePager.turn(delta)
                    }

                    onPresetSelected: function(index) {
                        var recipe = idlePage.visibleRecipes[index]
                        if (!recipe) return
                        // First tap selects (and activates); a second tap starts the shot.
                        idlePage.tryStartRecipe(recipe)
                    }
                }
            }
        }

        // Center middle zone (shot plan, etc.)
        LayoutCenterZone {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: idlePage.centerMiddleYOffset
            zoneName: "centerMiddle"
            items: idlePage.centerMiddleItems
            zoneScale: idlePage.centerMiddleScale
            alignment: idlePage.zoneOpts("centerMiddle").alignment || "center"
            zoneStyle: idlePage.zoneOpts("centerMiddle").style || "standard"
        }
    }

    // ============================================================
    // Lower-mid bar (optional, from layout lowerMidBar zone)
    // Full-width band above the bottom action bar. Hidden unless the viewport has
    // room for it plus a minimum center height: a heuristic on total free height,
    // not a guarantee against overlap on mid-height viewports.
    // ============================================================
    readonly property var lowerMidBarOptions: zoneOpts("lowerMidBar")
    readonly property int lowerMidBarYOffset: { var d = layoutConfig; return LayoutService.getZoneYOffset("lowerMidBar") }
    readonly property real lowerMidBarScale: { var d = layoutConfig; return LayoutService.getZoneScale("lowerMidBar") }
    readonly property bool lowerMidBarHasItems: idlePage.lowerMidBarItems.length > 0
    // Declared once: the squeeze switches on whether the band paints, so the guard
    // in lowerMidBarContentTopFactor and the Rectangle's fill must agree.
    readonly property string lowerMidBarStyle: idlePage.lowerMidBarOptions.style || "standard"
    readonly property color lowerMidBarFill: Theme.zoneBackgroundColor(idlePage.lowerMidBarStyle)

    // The band's size when nothing crowds it, and the baseline the figures below
    // measure against; NOT the render floor (lowerMidBarMinHeight). scaled(82) is
    // this zone's own minimum, not Theme.bottomBarHeight (scaled(70), Theme.qml:712),
    // which LayoutBarZone.qml:41 applies to lmbZone.implicitHeight.
    readonly property real lowerMidBarRestHeight: Math.max(Theme.scaled(82), lmbZone.implicitHeight)
    // Floors the rendered height (lowerMidBarCurrentHeight) AND is the fade threshold
    // (carouselOverlapsBand, which only fades with a carousel open).
    //
    // It does NOT keep the widgets tappable: the squeeze is a render scale, and
    // QQuickItem::scale transforms hit testing too, so tap areas shrink with
    // lowerMidBarContentScale. At restHeight scaled(82) the worst content scale is
    // ~0.54; a tall band (itemSize "large", or a zone scale) reaches ~0.31, well
    // under Theme.touchTargetMin. A proportional max(touchTargetMin, restHeight * 0.6)
    // caps that at 0.6 only by hiding the band instead. Small beats absent: a band
    // too small to tap can still be read, and its widgets are reachable from their pages.
    //
    // The SM-X210 Steam-row case does not justify this: the slide alone resolves it
    // (clear 69.07 against even a 65.4 floor).
    readonly property real lowerMidBarMinHeight: Theme.touchTargetMin

    // bottomBar.top displaced by the user's signed zone Y-offset.
    readonly property real lowerMidBarRestBottom:
        bottomBar.y + idlePage.lowerMidBarYOffset
    // Below the rest position only for a NEGATIVE offset (a lift over empty space),
    // limited by the bottom bar. A positive offset already overlaps the bar: no slide.
    readonly property real lowerMidBarMaxBottom:
        Math.max(idlePage.lowerMidBarRestBottom, bottomBar.y)

    // The FIRST and cheapest thing the band gives up when crowded: an upward offset
    // is a decorative gap, and reclaiming it buys height at 1/k per unit, where
    // shrinking costs legibility and fading costs the widgets. Descends only as far
    // as full height requires, never past the bar or above the user's position, so
    // an uncrowded layout never moves.
    //
    // Measured on SM-X210 with the Steam preset row open: offset -40, worth 40/k = 43
    // units of height. Clearing the fade threshold needed 33 (clear was 25.9 against
    // a floor of 59); full height needed 83. The band ends at 69 of 109, scale 0.64:
    // the slide makes it visible, the shrink is what it still costs.
    readonly property real lowerMidBarBottom: {
        var wantFullHeight = idlePage.lowerMidBarColumnBottom
            + idlePage.lowerMidBarRestHeight * idlePage.lowerMidBarContentTopFactor
        return Math.max(idlePage.lowerMidBarRestBottom,
                        Math.min(idlePage.lowerMidBarMaxBottom, wantFullHeight))
    }

    // k, for the height at which the band's CONTENT clears the centre column.
    //
    // The band paints its items centred, and lowerMidBarRestHeight carries a floor
    // (scaled(82) here, Theme.bottomBarHeight inside LayoutBarZone) that a short row
    // does not fill, so measuring the column against the band's top EDGE counts
    // padding nothing draws in. contentImplicitHeight is the unfloored painted
    // height, so this compares content against content.
    //
    // Subtracting the intrusion from the rest height OVER-corrects: giving up S of
    // height moves the content's top edge down by S·k, k ≥ 1/2, so the band can end
    // at half the height it needed and trip the fade. With bottom 1000, rest 100 and
    // content 40 (k = 0.7), a column at 940 needs 85.7; the subtraction gave 60, an
    // extra 18 spent. Fixing only the padding leaves it too TALL (R(1-k) + D, or 90).
    //
    // With height h the content's top edge sits at
    //     bottom - h*(1/2 + contentH0/(2*restHeight))
    // so clearing the column gives h directly. k is that bracket, in [1/2, 1], so
    // the division is well conditioned.
    readonly property real lowerMidBarContentTopFactor: {
        // A band that PAINTS a background is drawn edge to edge, so the column must
        // clear the whole rect. Only "standard" is transparent (Theme.qml:598-602).
        if (idlePage.lowerMidBarFill.a > 0)
            return 1.0
        var rest = idlePage.lowerMidBarRestHeight
        if (rest <= 0) return 1.0
        // Defensive: rest is floored at implicitHeight, itself floored at
        // contentImplicitHeight, so this bites only mid-evaluation. Pins k to [1/2, 1].
        return 0.5 + Math.min(rest, lmbZone.contentImplicitHeight) / (2 * rest)
    }

    // Includes topPanelClearance: the column's Translate carries it and the band's
    // does not (the bottom term cancels; both slide together). Without it an
    // upper-half picker under-measures the column by that much.
    readonly property real lowerMidBarColumnBottom:
        centerContent.y + centerContent.height + idlePage.topPanelClearance
        + Theme.spacingMedium

    // The TALLEST the band may be while its content clears the column: a ceiling,
    // clamped away in the normal case.
    //
    // No input depends on the band's RENDERED size, which keeps it loop-free:
    //   - the column never reads the band, and bottomBar is anchored to the page;
    //   - rest height and factor come from lmbZone.implicitHeight and
    //     contentImplicitHeight, both content-driven (itemsRow.implicitHeight times
    //     zoneScale, LayoutBarZone.qml:39, under a constant floor, :41). itemsRow
    //     anchors to its parent's verticalCenter/left/right (LayoutBarZone.qml:46-48),
    //     so it measures the parent's WIDTH, never its height;
    //   - the path lowerMidBarBottom → _idleContentBottom → requestPanelClearance →
    //     topPanelClearance → lowerMidBarColumnBottom → lowerMidBarBottom closes, but
    //     cannot loop: requestPanelClearance is imperative, and its branch reading
    //     _idleContentBottom writes only bottomPanelClearance, which cancels out of
    //     lowerMidBarColumnBottom. Keep it that way.
    //
    // So the squeeze may NOT run through zoneScale, which is in both content
    // expressions. It is a render transform instead: QQuickItem::setScale only marks
    // BasicTransform dirty and emits no geometry change
    // (qtdeclarative/src/quick/items/qquickitem.cpp:6448-6460).
    readonly property real lowerMidBarClearHeight: {
        if (!idlePage.lowerMidBarVisible) return idlePage.lowerMidBarRestHeight
        return (idlePage.lowerMidBarBottom - idlePage.lowerMidBarColumnBottom)
            / idlePage.lowerMidBarContentTopFactor
    }

    // Not "full height": LayoutPreview.qml's lowerMidFullHeight means the UN-squeezed
    // height, this file's lowerMidBarRestHeight.
    readonly property real lowerMidBarCurrentHeight: Math.max(
        idlePage.lowerMidBarMinHeight,
        Math.min(idlePage.lowerMidBarRestHeight, idlePage.lowerMidBarClearHeight))
    // A squeezed band shrinks its contents instead of clipping them.
    readonly property real lowerMidBarContentScale: idlePage.lowerMidBarRestHeight > 0
        ? idlePage.lowerMidBarCurrentHeight / idlePage.lowerMidBarRestHeight
        : 1.0
    // The REST height, never the squeezed one: lowerMidBarClearHeight reads
    // lowerMidBarVisible, so the squeezed height closes fits → visible → clearHeight
    // → currentHeight → fits, a binding loop whose values latch non-deterministically.
    readonly property bool lowerMidBarFits:
        (idlePage.height - Theme.statusBarHeight - Theme.bottomBarHeight - lowerMidBarRestHeight) >= Theme.scaled(220)
    readonly property bool lowerMidBarVisible: lowerMidBarHasItems && lowerMidBarFits

    Rectangle {
        id: lowerMidBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: bottomBar.top
        // Negative offset (the editor's "up") lifts the band off the bottom bar.
        anchors.bottomMargin: bottomBar.y - idlePage.lowerMidBarBottom
        Behavior on anchors.bottomMargin {
            NumberAnimation { duration: 200; easing.type: Easing.OutQuad }
        }
        visible: idlePage.lowerMidBarVisible
        height: visible ? idlePage.lowerMidBarCurrentHeight : 0
        Behavior on height { NumberAnimation { duration: 200; easing.type: Easing.OutQuad } }
        color: idlePage.lowerMidBarFill
        // `enabled: false` stops the faded band swallowing taps meant for the bottom
        // bar, and is also what hides it from TalkBack/VoiceOver, which still
        // traverse a transparent item: enabled propagates to every widget in it.
        opacity: idlePage.carouselOverlapsBand ? 0 : 1
        enabled: !idlePage.carouselOverlapsBand
        // Does NOT hide the contents: Qt's bridge flattens an ignored node
        // (unignoredChildren() in qaccessiblequickitem.cpp) and promotes every
        // descendant with its own role past it. Harmless; do not rely on it.
        // `visible: false` would remove the subtree but collapse the band's place.
        Accessible.ignored: idlePage.carouselOverlapsBand
        Behavior on opacity { NumberAnimation { duration: 200; easing.type: Easing.OutQuad } }
        transform: Translate {
            y: -idlePage.bottomPanelClearance
            Behavior on y { NumberAnimation { duration: 200; easing.type: Easing.OutQuad } }
        }

        // Laid out at REST height and scaled, so scale alone carries the squeeze.
        // anchors.fill would size it to the squeezed height and the scale would
        // then shrink it a second time.
        LayoutBarZone {
            id: lmbZone
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.leftMargin: Theme.spacingMedium
            anchors.rightMargin: Theme.spacingMedium
            height: idlePage.lowerMidBarRestHeight
            scale: idlePage.lowerMidBarContentScale
            // Shrinks toward the band's bottom edge, pinned to the ALIGNMENT edge as
            // LayoutBarZone.qml:52-54 does for zoneScale: with plain Item.Bottom a
            // left- or right-aligned band would slide inward by (1 - scale) * width / 2.
            transformOrigin: {
                var a = idlePage.lowerMidBarOptions.alignment || "center"
                if (a === "left") return Item.BottomLeft
                if (a === "right") return Item.BottomRight
                return Item.Bottom
            }
            Behavior on scale { NumberAnimation { duration: 200; easing.type: Easing.OutQuad } }
            zoneName: "lowerMidBar"
            items: idlePage.lowerMidBarItems
            distribution: idlePage.lowerMidBarOptions.distribution || "packed"
            alignment: idlePage.lowerMidBarOptions.alignment || "center"
            zoneStyle: idlePage.lowerMidBarStyle
            itemSize: idlePage.lowerMidBarOptions.itemSize || "compact"
            zoneScale: idlePage.lowerMidBarScale
        }
    }

    // ============================================================
    // Bottom bar (from layout bottomLeft/bottomRight zones)
    // ============================================================
    Rectangle {
        id: bottomBar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: Math.max(Theme.bottomBarHeight, blZone.implicitHeight, brZone.implicitHeight)
        // Same glass scrim as StatusBar and the shared BottomBar.
        color: Theme.glassChrome
               ? Theme.chromeFill(Theme.surfaceColor)
               : Theme.bottomBarColor
        // opacity < 1 forces the scrim through the alpha pass, or the bar renders
        // opaque. See docs/CLAUDE_MD/QML_GOTCHAS.md "Translucent element renders opaque".
        opacity: Theme.glassChrome ? 0.99 : 1.0

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.spacingMedium
            anchors.rightMargin: Theme.spacingMedium
            spacing: Theme.spacingMedium

            LayoutBarZone {
                id: blZone
                zoneName: "bottomLeft"
                items: idlePage.bottomLeftItems
                distribution: idlePage.zoneOpts("bottomLeft").distribution || "packed"
                alignment: idlePage.zoneOpts("bottomLeft").alignment || "center"
                zoneStyle: idlePage.zoneOpts("bottomLeft").style || "standard"
                itemSize: idlePage.zoneItemSize("bottomLeft")
                Layout.fillHeight: true
            }

            Item { Layout.fillWidth: true }

            LayoutBarZone {
                id: brZone
                zoneName: "bottomRight"
                items: idlePage.bottomRightItems
                distribution: idlePage.zoneOpts("bottomRight").distribution || "packed"
                alignment: idlePage.zoneOpts("bottomRight").alignment || "center"
                zoneStyle: idlePage.zoneOpts("bottomRight").style || "standard"
                itemSize: idlePage.zoneItemSize("bottomRight")
                Layout.fillHeight: true
            }
        }
    }

    ProfilePreviewPopup {
        id: profilePreviewPopup
    }

    NextShotReminderDialog {
        onHomeScreen: idlePage.StackView.status === StackView.Active
    }

    BackflushReminderDialog {
        onHomeScreen: idlePage.StackView.status === StackView.Active
    }
}
