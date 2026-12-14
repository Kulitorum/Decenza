pragma Singleton

import QtQuick
import Decenza
import "BagName.js" as BagName
import "EquipmentSummaryFormat.js" as EquipmentSummaryFormat

// One select/second-tap policy for Home rows and compact layout pickers.
QtObject {
    id: actions

    property var pendingControl: []
    property var pendingProfiles: []
    property var pendingRecipes: []
    property var pendingConnections: []
    readonly property int selectedFavoriteIndex: {
        const filename = ProfileService.currentProfileSummary.filename || ""
        const favorites = ProfileService.favoriteProfiles
        for (let i = 0; i < favorites.length; ++i) {
            if (favorites[i].filename === filename) return i
        }
        return -1
    }

    // The bar's dropdowns open one at a time. A bar item that takes a double-tap holds
    // its tap for that window, so two items tapped in quick succession both open.
    property var _openBarPopup: null
    function barPopupOpening(popup: var): void {
        if (_openBarPopup && _openBarPopup !== popup)
            _openBarPopup.close()
        _openBarPopup = popup
    }
    // False for a popup another one replaced: its exit ends after the new one opens.
    function barPopupClosed(popup: var): bool {
        if (_openBarPopup !== popup)
            return false
        _openBarPopup = null
        return true
    }

    // With an active GHC the group head starts operations, so a second tap on the
    // selected entry is ignored rather than sent to be refused (#2256).
    function secondTapMayStart(): bool {
        return MachineControlService.appCanStart
    }

    function trackControl(requestId: string): void {
        if (requestId) pendingControl = pendingControl.concat([requestId])
    }

    function selectPreparationMode(mode: string): bool {
        if (!PreparationService.state.available) {
            failed(TranslationManager.translate("idle.operationFailed",
                "The selection could not be changed. Please try again."))
            return false
        }
        return PreparationService.state.selectMode(mode)
    }

    function sleepMachine() {
        trackControl(MachineControlService.sleepMachine(SteamService.state.controlContextId))
    }
    function wakeMachine() {
        trackControl(MachineControlService.wakeMachine(SteamService.state.controlContextId))
    }
    function requestIdle() {
        trackControl(MachineControlService.requestIdle(SteamService.state.controlContextId))
    }
    function disconnectMachine() {
        trackControl(MachineControlService.disconnectMachine(SteamService.state.controlContextId))
    }
    function generateFakeShot() {
        trackControl(MachineControlService.generateFakeShot(SteamService.state.controlContextId))
    }
    function scanForDevices() {
        trackControl(MachineControlService.scanForDevices())
    }
    function tareScale() {
        pendingConnections = pendingConnections.concat([SettingsConnectionsService.execute("tareScale")])
    }
    function reconnectPortal() {
        pendingConnections = pendingConnections.concat([SettingsConnectionsService.execute("reconnectPortal")])
    }
    function toggleSteamHeater() {
        trackControl(MachineControlService.toggleSteamHeater(SteamService.state.controlContextId))
    }
    function toggleCharging() {
        trackControl(MachineControlService.toggleCharging(SteamService.state.controlContextId))
    }
    function loadPreviousProfile() {
        trackControl(MachineControlService.loadPreviousProfile(SteamService.state.controlContextId))
    }

    function applyTemperatureOverride(valueC: double): void {
        const expectedOverride = {
            hasOverride: Settings.brew.hasTemperatureOverride,
            valueC: Settings.brew.temperatureOverride
        }
        const summary = ProfileService.currentProfileSummary
        const expectedProfile = {
            filename: summary.filename || "",
            title: summary.title || ""
        }
        trackControl(MachineControlService.applyTemperatureOverride(
            SteamService.state.controlContextId, expectedProfile, expectedOverride, valueC))
    }

    function loadProfile(filename: string): void {
        pendingProfiles = pendingProfiles.concat([ProfileService.loadProfile(filename)])
    }

    function tapProfile(filename: string): void {
        if (filename === ProfileService.currentProfileSummary.filename) {
            if (secondTapMayStart()) startEspresso()
        } else
            loadProfile(filename)
    }

    // One pill per recipe or bag, for the Home rows and the compact pickers.
    // A stale recipe (linked bag finished) dims but still activates.
    function recipePill(recipe: var): var {
        const stale = recipe.stale === true
        return { name: recipe.name || "",
                 icon: DrinkType.icon(DrinkType.fromRecipeMap(recipe)),
                 photo: bagPhoto(recipe.bagId || 0,
                                 recipe.bag && recipe.bag.beanBaseId ? String(recipe.bag.beanBaseId) : ""),
                 dimmed: stale,
                 stateHint: stale ? TranslationManager.translate("recipes.pill.bagFinished", "bag finished") : "" }
    }
    // The favourite profiles as pills. The selected one is measured with the modified
    // marker PresetPillRow adds to it ("*" or " (modified)").
    readonly property var favoritePills: ProfileService.favoriteProfiles.map((f, i) => {
        var name = (f && f.name) || ""
        if (ProfileService.profileModified && i === actions.selectedFavoriteIndex)
            name = ProfileService.isCurrentProfileReadOnly
                ? name + " " + TranslationManager.translate("presets.modified", "(modified)")
                : "*" + name
        return { name: name }
    })
    function equipmentPill(pkg: var): var {
        return { name: EquipmentSummaryFormat.packageTitle(pkg) }
    }
    // Announces a pill list as it opens: "3 bags: A, B, C. B is selected".
    function announcePills(names: var, selectedName: string, noun: string): void {
        if (!AccessibilityManager.enabled || names.length === 0)
            return
        var text = names.length + " " + noun + ": " + names.join(", ")
        if (selectedName !== "")
            text += ". " + selectedName + " " + TranslationManager.translate("idle.accessible.isSelected", "is selected")
        AccessibilityManager.announce(text)
    }
    function announceSteamPitchers(): void {
        // Resolve the selection through the helper, not by position: the built-in
        // "Heater off" pitcher is stored as a sentinel, which a `>= 0` index test misses.
        announcePills(SteamService.state.steamPitcherPresets.map(p => SteamLabels.pitcherName(p)),
                      SteamLabels.pitcherName(SteamService.getSteamPitcherPreset(SteamService.state.selectedSteamPitcher)),
                      TranslationManager.translate("idle.accessible.presets", "presets"))
    }
    function bagPill(bag: var): var {
        return { name: BagName.shortName(bag),
                 photo: bagPhoto(bag.id || 0, bag.beanBaseId ? String(bag.beanBaseId) : "") }
    }
    // Only a photo already in the cache, never a download. Reading imageRevision
    // makes the calling binding re-run when a cache lookup answers.
    function bagPhoto(bagId: double, canonicalId: string): string {
        return BeanUiService.imageRevision >= 0 ? BeanUiService.storedBagPhoto(bagId, canonicalId) : ""
    }

    function tapRecipe(recipeId: double): void {
        if (recipeId === MachineControlService.selectedRecipeId) {
            if (!secondTapMayStart()) return
            trackControl(MachineControlService.startRecipe(SteamService.state.controlContextId, recipeId))
        } else {
            pendingRecipes = pendingRecipes.concat([recipeId])
            RecipeService.requestActivateRecipe(recipeId)
        }
    }

    // Milk is weighed only while a sample is offered by the idle pitcher row, the compact
    // steam popup on the idle page, or the review-page milk button. Lifting the weighed
    // pitcher ends the offer and the surface withdraws it when it closes, so a load
    // set down later (an espresso cup) is never taken for milk. A withdraw needs no
    // bookkeeping: the host ignores one for a surface with no open offer.
    function offerMilkSample(surface: string): bool {
        return PreparationService.state.startMilkAttempt(surface)
    }
    function withdrawMilkSample(surface: string): void {
        PreparationService.state.cancelMilkAttempt(surface)
    }

    function selectSteamPitcher(index: int): void {
        trackControl(MachineControlService.selectSteamPitcher(index, SteamService.getSteamPitcherPreset(index)))
    }

    // A tap anywhere in the steam row: a pitcher, or the purge entry after them.
    // Returns "started" (steam or a purge), "selected" (a pitcher), or "ignored".
    function tapSteamRowEntry(index: int): string {
        if (index >= (SteamService.state.steamPitcherPresets || []).length) {
            startSteamPurge()
            return "started"
        }
        return tapSteamPitcher(index)
    }

    function startSteamPurge(): void {
        if (MachineState.phase === MachineState.Phase.SteamPurge)
            return
        trackControl(MachineControlService.startSteamPurge(SteamService.state.controlContextId))
    }

    function tapSteamPitcher(index: int): string {
        const preset = SteamService.getSteamPitcherPreset(index)
        if (!preset.disabled && index === SteamService.state.selectedSteamPitcherDisplayIndex) {
            if (!secondTapMayStart()) return "ignored"
            startSteam()
            return "started"
        }
        selectSteamPitcher(index)
        return "selected"
    }

    function tapWaterVessel(index: int): void {
        if (index === RecipeContext.preferences.selectedWaterVessel) {
            if (secondTapMayStart()) startHotWater()
        } else
            trackControl(MachineControlService.selectWaterVessel(index, (RecipeContext.preferences.waterVesselPresets || [])[index] || {}))
    }

    function tapFlushPreset(index: int): void {
        if (index === RecipeContext.preferences.selectedFlushPreset) {
            if (secondTapMayStart()) startFlush()
        } else
            trackControl(MachineControlService.selectFlushPreset(index, (RecipeContext.preferences.flushPresets || [])[index] || {}))
    }

    function startEspresso() {
        if (MachineControlService.selectedRecipeId > 0) {
            trackControl(MachineControlService.startRecipe(SteamService.state.controlContextId,
                MachineControlService.selectedRecipeId))
        } else {
            trackControl(MachineControlService.startEspresso(SteamService.state.controlContextId,
                ProfileService.currentProfileSummary.filename || ""))
        }
    }
    function startSteam() {
        trackControl(MachineControlService.startSteam(SteamService.state.controlContextId,
            SteamService.state.selectedSteamPitcher,
            SteamService.getSteamPitcherPreset(SteamService.state.selectedSteamPitcher)))
    }
    function startHotWater() {
        trackControl(MachineControlService.startHotWater(SteamService.state.controlContextId,
            RecipeContext.preferences.selectedWaterVessel,
            (RecipeContext.preferences.waterVesselPresets || [])[RecipeContext.preferences.selectedWaterVessel] || {}))
    }
    function startFlush() {
        trackControl(MachineControlService.startFlush(SteamService.state.controlContextId,
            RecipeContext.preferences.selectedFlushPreset,
            (RecipeContext.preferences.flushPresets || [])[RecipeContext.preferences.selectedFlushPreset] || {}))
    }

    function finish(kind: string, requestId: var, success: bool, message: string): void {
        const ids = actions[kind]
        const index = ids.indexOf(requestId)
        if (index < 0) return
        const remaining = ids.slice()
        remaining.splice(index, 1)
        actions[kind] = remaining
        if (!success) failed(message || TranslationManager.translate(
            "idle.operationFailed", "The selection could not be changed. Please try again."))
    }

    property Connections preparationResults: Connections {
        target: PreparationService
        function onCompleted(requestId, action, success, message) {
            if (!success && PreparationService.state.isPreparationMode(action))
                actions.failed(message || TranslationManager.translate("idle.operationFailed",
                    "The selection could not be changed. Please try again."))
        }
    }
    property Connections controlResults: Connections {
        target: MachineControlService
        function onCompleted(requestId, operation, success, message, result) {
            if (operation === "generate-fake-shot" && success
                    && actions.pendingControl.indexOf(requestId) >= 0 && result.shotId > 0)
                AppShell.postShotReviewRequested(result.shotId, true)
            actions.finish("pendingControl", requestId, success, message)
        }
    }
    property Connections profileResults: Connections {
        target: ProfileService
        function onOperationCompleted(requestId, operation, filename, success, reason, result) {
            actions.finish("pendingProfiles", requestId, success, reason)
        }
    }
    property Connections connectionResults: Connections {
        target: SettingsConnectionsService
        function onOperationCompleted(requestId, operation, success, result, reason) {
            actions.finish("pendingConnections", requestId, success, reason)
        }
    }
    property Connections recipeResults: Connections {
        target: RecipeService
        function onRecipeActivated(recipeId, success) {
            actions.finish("pendingRecipes", recipeId, success, RecipeService.operationError)
        }
    }

    signal failed(string message)
}
