pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects
import Decenza

DecenzaDialog {
    id: root

    function openSearchResult(title) {
        open()
        Qt.callLater(function() {
            const row = SettingsSearchLocator.findRow(mainColumn, title)
            if (!row) return
            const pos = row.mapToItem(brewFlickable.contentItem, 0, 0)
            brewFlickable.contentY = Math.max(0, Math.min(pos.y - Theme.scaled(10),
                brewFlickable.contentHeight - brewFlickable.height))
        })
    }
    parent: Overlay.overlay
    anchors.centerIn: parent
    // The content column and the height cap both track this width.
    readonly property real _frameWidth: Math.min(Theme.scaled(520),
                                                  (root.parent ? root.parent.width : Theme.scaled(520)) * 0.95)
    width: _frameWidth
    modal: true
    closePolicy: hostWritePending
                 ? Popup.NoAutoClose : Dialog.CloseOnEscape
    browserBackDismissible: !hostWritePending
    browserUnloadDirty: visible && (previewing || brewSnapshotLoading || hostWritePending || staleBrewSettings
        || JSON.stringify(draftSnapshot()) !== JSON.stringify(_openedDraft)
        || (_lastDialogLoadedProfileFilename.length > 0
            && _lastDialogLoadedProfileFilename !== originalProfileFilename))
    padding: 0

    // Announced from onAboutToShow. Don't set 'title' (it creates a built-in
    // header frame) or Accessible properties (Dialog doesn't derive from Item).

    property double temperatureValue: 0
    readonly property double profileTemperature: Number(previewProfile.espressoTemperatureC ?? brewSnapshot.profileTemperatureC ?? 0)

    // Empty-scale virtual zero from the bean capture, so "Weigh" stores the cup as
    // a delta and a non-zeroed scale doesn't bake an offset into the cup weight.
    readonly property real scaleVirtualZero: PreparationService.state.bean.virtualZero

    property double doseValue: 18.0
    property double ratio: Number(RecipeContext.preferences.lastUsedRatio || 2.0)

    // anchorMode is the yield anchor (add-yield-ratio-anchor): which of {ratio,
    // stop-at} was last written. "ratio": stop-at = dose x ratio; "absolute": the
    // ratio derives; "none": the profile answers until the user edits a row.
    // Seeded from the persisted session anchor (brewYieldMode); mutated ONLY by
    // the user editing a row, never by a dose capture.
    property double targetValue: doseValue * ratio
    readonly property double profileTargetWeight: Number(previewProfile.targetWeightG ?? brewSnapshot.profileTargetWeightG ?? 0)
    property string anchorMode: "none"
    readonly property double anchorValue: anchorMode === "ratio" ? ratio : targetValue

    // The host snapshot is the commit baseline for this dialog. User edits stay
    // local until OK, and a stale revision keeps the draft visible for review.
    property var brewSnapshot: ({})
    property var brewDialogSnapshot: ({})
    property string brewRevision: ""
    property bool brewSnapshotLoading: false
    property string _snapshotRequestId: ""
    property string _applyRequestId: ""
    // The Update button in flight, and where it saves: "recipe", "bag" or "profile".
    property string _saveRequestId: ""
    property string _saveTarget: ""
    property string _lastDialogLoadedProfileFilename: ""
    property var _profileLoadRequests: ({})
    property var _preferenceRequests: ({})
    property var _queuedPreferences: ({})
    property string _preferenceWriteId: ""
    property string _pendingRecipeSwitchId: ""
    property var _pendingRecipeSwitches: ({})
    property var _openedDraft: ({})
    property double _observedBeanWeight: 0
    // From the live preferences: the snapshot does not follow a dose capture.
    readonly property double liveDose: Number(preferences.dyeBeanWeight) > 0
        ? Number(preferences.dyeBeanWeight) : 18.0
    property bool _applyPending: false
    property bool staleBrewSettings: false
    readonly property bool hostWritePending: _applyPending || _saveRequestId.length > 0
        || _pendingRecipeSwitchId.length > 0 || Object.keys(_profileLoadRequests).length > 0
    readonly property bool canWriteBrew: MachineControlService.ready && !hostWritePending
        && !brewSnapshotLoading && !staleBrewSettings && brewRevision.length === 64

    // Equipment is read-only (the active package); grind setting + rpm are editable.
    readonly property var preferences: RecipeContext.preferences
    readonly property var currentProfileSummary: ProfileService.currentProfileSummary
    readonly property var currentProfile: currentProfileSummary
    readonly property string equipmentBrand: preferences.dyeGrinderBrand || ""
    readonly property string equipmentModel: preferences.dyeGrinderModel || ""
    // The package's display name, not the raw grinder identity (add-equipment-packages).
    readonly property string equipmentLabel: preferences.dyeEquipmentName || ""
    property string grindSetting: ""
    property int grindRpm: 0

    // Profile
    property string selectedProfileTitle: ""
    property var previewProfile: ({})
    readonly property bool previewing: !!previewProfile.filename
    property string originalProfileFilename: ""

    // An active recipe owns the profile/beans/equipment, so those rows hide and a
    // Recipe quick-switch row takes the Profile row's place.
    readonly property bool recipeActive: RecipeService.activeRecipeId >= 0
    readonly property var activeRecipe: recipeForId(RecipeService.activeRecipeId)
    // Baselines for Temp Delta and Stop-at: the active recipe, else bag, else profile
    // (MainController / core/brewbaseline.h). The highlight, the Temp Delta zero-point
    // and Clear measure against them.
    readonly property double recipeTempBaseline: Number(brewDialogSnapshot.activeBaselineTemperatureC || 0)
    // Yield baseline as an anchor pair (add-yield-ratio-anchor): the active
    // store's {value, mode} from the ladder (recipe -> bag -> profile, folded by
    // MainController), the other row's baseline derived through the dialog's dose
    // so neither row spuriously highlights on a dose change. A ratio-anchored
    // store never falls back to the profile's gram target (#1485).
    readonly property double baselineYieldValue: Number(brewDialogSnapshot.activeBaselineYieldValue || 0)
    readonly property string baselineYieldMode: brewDialogSnapshot.activeBaselineYieldMode || "absolute"
    // True when a recipe or bag actually designs a yield; false = the ladder
    // bottomed out at the profile (baselineYieldMode reads "absolute" there,
    // but Clear must restore anchor mode "none", not arm an absolute).
    readonly property bool baselineIsStoreAnchor: brewDialogSnapshot.activeBaselineYieldSource !== "profile"
    readonly property double baselineStopAt: baselineYieldMode === "ratio"
        ? (doseValue > 0 ? baselineYieldValue * doseValue : 0)
        : baselineYieldValue
    readonly property double baselineRatio: baselineYieldMode === "ratio"
        ? baselineYieldValue
        : ((doseValue > 0 && baselineYieldValue > 0) ? baselineYieldValue / doseValue : 0)
    // Non-archived MRU recipe inventory (same source as the pill row).
    property var recipeChoices: []
    property string selectedRecipeName: ""
    // Failure banner; auto-dismisses unless the settings are stale (the allowed
    // toast use of a timer).
    property string recipeErrorText: ""
    Timer {
        id: recipeErrorTimer
        interval: 4000
        onTriggered: {
            if (!root.staleBrewSettings)
                root.recipeErrorText = ""
        }
    }
    function showRecipeError(msg) {
        recipeErrorText = msg
        recipeErrorTimer.restart()
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled)
            AccessibilityManager.announce(msg, true)
    }

    function clearRecipeError() {
        recipeErrorTimer.stop()
        recipeErrorText = ""
    }

    function getRecipeSuggestions() {
        var names = []
        for (let i = 0; i < recipeChoices.length; i++)
            names.push(recipeChoices[i].name)
        return names
    }

    function recipeForId(id) {
        for (let i = 0; i < recipeChoices.length; i++) {
            if (Number(recipeChoices[i].id) === Number(id))
                return recipeChoices[i]
        }
        return brewDialogSnapshot.activeRecipe || ({})
    }

    // Names can collide; prefer a match whose id differs from the active one, so
    // picking a duplicate name always switches. -1 when nothing matches.
    function resolveRecipeId(name) {
        var fallback = -1
        for (let i = 0; i < recipeChoices.length; i++) {
            let r = recipeChoices[i]
            if (r.name === name) {
                if (r.id !== RecipeService.activeRecipeId)
                    return r.id
                if (fallback < 0)
                    fallback = r.id
            }
        }
        return fallback
    }

    // --- The single yield/ratio Update button (add-yield-ratio-anchor) ---
    // It sits on whichever row is anchored (its location IS the anchor
    // indicator). Destination: the active recipe when it designs a yield (or has
    // nothing to fall through to), else the active bag, else hidden. Never a
    // profile: target_weight is absolute and profiles are shared/exported.
    readonly property string yieldPersistTarget: brewDialogSnapshot.yieldPersistTarget || ""
    readonly property string yieldPersistLabel: yieldPersistTarget === "recipe"
        ? TranslationManager.translate("brewDialog.updateRecipe", "Update Recipe")
        : TranslationManager.translate("brewDialog.updateBag", "Update Bag")
    // The DESTINATION store's own spec (not the ladder baseline). A mode change
    // alone enables the button: it changes behaviour on the next dose change even
    // when the gram value is identical.
    readonly property double storedYieldValue: Number((yieldPersistTarget === "recipe"
        ? (brewDialogSnapshot.activeRecipe || ({})).yieldValue : brewSnapshot.activeBagYieldValue) || 0)
    readonly property string storedYieldMode: (yieldPersistTarget === "recipe"
        ? (brewDialogSnapshot.activeRecipe || ({})).yieldMode : brewSnapshot.activeBagYieldMode) || "none"
    readonly property bool yieldPersistEnabled: {
        if (yieldPersistTarget === "" || anchorMode === "none")
            return false
        if (anchorMode !== storedYieldMode)
            return true
        // One tolerance, 0.1 g: a ratio converts through the dose.
        const gramsPerUnit = anchorMode !== "ratio" ? 1 : doseValue > 0 ? doseValue : 18
        return Math.abs(anchorValue - storedYieldValue) * gramsPerUnit > 0.1
    }
    function persistYieldAnchor() {
        if (canWriteBrew)
            trackSave(yieldPersistTarget, MachineControlService.saveBrewYield(
                brewRevision, anchorMode, anchorValue, SteamService.state.controlContextId))
    }

    function persistTemperature() {
        if (canWriteBrew)
            trackSave(recipeActive ? "recipe" : "profile", MachineControlService.saveBrewTemperature(
                brewRevision, temperatureValue, SteamService.state.controlContextId))
    }

    function trackSave(target, requestId) {
        _saveTarget = target
        _saveRequestId = requestId
        if (!requestId)
            showSaveError("")
    }

    function showSaveError(status) {
        if (status === "conflict")
            showStaleError()
        else if (_saveTarget === "profile")
            showRecipeError(TranslationManager.translate("brewDialog.profileTemperatureFailed", "Couldn't save the profile temperature"))
        else if (_saveTarget === "bag")
            showRecipeError(TranslationManager.translate("brewDialog.bagUpdateFailed", "Couldn't save to the beans"))
        else
            showRecipeError(status === "busy"
                ? TranslationManager.translate("brewDialog.recipeUpdateBusy", "The database was busy — tap Update Recipe again.")
                : TranslationManager.translate("brewDialog.recipeUpdateFailed", "Couldn't save to the recipe"))
    }

    function showStaleError() {
        staleBrewSettings = true
        showRecipeError(TranslationManager.translate("brewDialog.staleBrewSettings", "Brew settings changed elsewhere. Review your values and try again."))
    }

    // Replaces the draft with the live setup.
    // Writes ONLY local root.* values, never Settings, so re-seeding can't stamp
    // dose/grind on a just-activated recipe.
    function seedFromSnapshot(snapshot, keepPreview) {
        if (!snapshot || !snapshot.revision)
            return
        if (!keepPreview) previewProfile = ({})
        brewSnapshot = snapshot
        brewDialogSnapshot = snapshot.brewDialog || ({})
        brewRevision = snapshot.revision
        clearRecipeError()
        selectedProfileTitle = previewing ? previewProfile.title : (currentProfile.title || "")
        selectedRecipeName = recipeActive ? (activeRecipe.name || "") : ""
        staleBrewSettings = false
        _observedBeanWeight = Number(preferences.dyeBeanWeight || 0)
        showValues(snapshot)
        _openedDraft = draftSnapshot()
    }

    function showValues(values) {
        temperatureValue = values.hasTemperatureOverride
            ? Number(values.temperatureC || 0) : profileTemperature
        doseValue = Number(values.doseG) > 0 ? Number(values.doseG) : 18.0
        grindSetting = values.grindSetting || ""
        grindRpm = Number(values.grindRpm || 0)
        showYield(values)
    }

    // What OK sends, under the names the host's snapshot uses.
    function draftSnapshot() {
        return {
            doseG: doseValue,
            grindSetting: grindSetting,
            grindRpm: grindRpm,
            yieldMode: anchorMode,
            yieldValue: anchorValue,
            temperatureC: temperatureValue
        }
    }

    // The live setup, with the values typed here kept unless `replaced` names them. An
    // untyped value always follows the live one: OK sends it on the new revision, where
    // an older value would undo a change made elsewhere.
    function reseedKeepingTyped(snapshot, replaced) {
        if (!snapshot || !snapshot.revision)
            return
        const draft = draftSnapshot()
        const isTyped = field => draft[field] !== _openedDraft[field]
        const typed = {}
        for (const field of ["doseG", "grindSetting", "grindRpm"]) {
            if (isTyped(field) && !replaced.includes(field))
                typed[field] = draft[field]
        }
        // A staged profile owns its defaults even if they match the opening values.
        if ((previewing || isTyped("temperatureC")) && !replaced.includes("temperatureC"))
            Object.assign(typed, {hasTemperatureOverride: true, temperatureC: draft.temperatureC})
        if ((previewing || isTyped("yieldMode") || isTyped("yieldValue")) && !replaced.includes("yieldValue"))
            Object.assign(typed, {yieldMode: draft.yieldMode, yieldValue: draft.yieldValue})

        const previous = brewSnapshot
        seedFromSnapshot(snapshot, true)
        showValues(Object.assign({}, snapshot, typed))
        // Update would now save to another recipe or bag than the one on screen.
        const store = yieldPersistTarget === "recipe" ? "activeRecipeId" : "activeBagId"
        if (yieldPersistTarget !== "" && !replaced.includes(store) && snapshot[store] !== previous[store])
            showStaleError()
    }

    // A bag has no grind, and brings a temperature only as another bean.
    function adoptBag(snapshot) {
        const sameBean = snapshot.beanReplacements === brewSnapshot.beanReplacements
        reseedKeepingTyped(snapshot, ["activeBagId", "doseG", "yieldValue"].concat(sameBean ? [] : ["temperatureC"]))
    }

    // A ratio means the same drink on another profile of its beverage group.
    function adoptProfile(snapshot, sameGroup) {
        const keepsYield = sameGroup && anchorMode === "ratio"
        reseedKeepingTyped(snapshot, ["temperatureC"].concat(keepsYield ? [] : ["yieldValue"]))
    }

    function adoptPackage(snapshot) {
        reseedKeepingTyped(snapshot, ["grindSetting", "grindRpm"])
    }

    // The one place the stored anchor mode enters the dialog: a ratio-anchored
    // session opens ratio-first; "none" shows the profile's target, unanchored.
    function showYield(values) {
        anchorMode = values.yieldMode || "none"
        if (anchorMode === "ratio") {
            ratio = Number(values.yieldValue || values.lastUsedRatio || 2.0)
            targetValue = doseValue > 0 ? doseValue * ratio : profileTargetWeight
        } else if (anchorMode === "absolute") {
            targetValue = Number(values.yieldValue || 0)
            ratio = doseValue > 0 ? targetValue / doseValue : Number(values.lastUsedRatio || 2.0)
        } else {
            targetValue = profileTargetWeight
            ratio = doseValue > 0 && targetValue > 0 ? targetValue / doseValue
                                                     : Number(values.lastUsedRatio || 2.0)
        }
    }

    function getProfileSuggestions() {
        var profiles = ProfileService.availableProfiles
        var titles = []
        for (let i = 0; i < profiles.length; i++)
            titles.push(profiles[i].title)
        return titles
    }

    function loadProfileByTitle(title) {
        // Loading the loaded profile again would drop its unsaved edits and what is dialed.
        if (hostWritePending) return
        // A historical copy has no filename to reload on Cancel. Stage its
        // replacement locally until the host accepts the revision on OK.
        if (!originalProfileFilename && !recipeActive) {
            // The installed plan can differ from its historical namesake.
            const next = ProfileService.profileCatalogInfoForTitle(title)
            if (!next.filename) return
            const groupBefore = previewing ? previewProfile.beverageGroup : currentProfile.beverageGroup
            previewProfile = next
            temperatureValue = profileTemperature
            if (anchorMode !== "ratio" || next.beverageGroup !== groupBefore)
                showYield({yieldMode: "none"})
            return
        }
        if (title === (currentProfile.title || ""))
            return
        var filename = ProfileService.findProfileByTitle(title)
        if (filename.length > 0) {
            const groupBefore = currentProfile.beverageGroup || ""
            const requestId = ProfileService.loadProfile(filename)
            if (requestId) {
                const requests = Object.assign({}, _profileLoadRequests)
                requests[requestId] = {filename: filename, groupBefore: groupBefore}
                _profileLoadRequests = requests
                _lastDialogLoadedProfileFilename = filename
            }
        }
    }

    // Reads the live setup again and passes it to `adopt`; without one it replaces the draft.
    function requestBrewSnapshot(adopt) {
        if (!MachineControlService.ready) {
            brewSnapshotLoading = false
            showRecipeError(TranslationManager.translate("brewDialog.serviceUnavailable", "Brew settings are unavailable. Reconnect and try again."))
            return
        }
        brewSnapshotLoading = true
        const id = MachineControlService.requestBrewSettings()
        if (!id) {
            brewSnapshotLoading = false
            showRecipeError(TranslationManager.translate("brewDialog.serviceUnavailable", "Brew settings are unavailable. Reconnect and try again."))
            return
        }
        _snapshotRequestId = id
        _adoptSnapshot = adopt || null
    }

    property var _adoptSnapshot: null

    function queuePreferenceWrite(name, value) {
        const queued = Object.assign({}, _queuedPreferences)
        queued[name] = value
        _queuedPreferences = queued
        flushPreferenceWrites()
    }

    function flushPreferenceWrites() {
        if (_preferenceWriteId || !RecipeContext.ready)
            return
        const names = Object.keys(_queuedPreferences)
        if (!names.length)
            return
        const name = names[0]
        const id = RecipeContext.newRequestId()
        const queued = Object.assign({}, _queuedPreferences)
        const value = queued[name]
        _preferenceWriteId = id
        _preferenceRequests[id] = {name: name, value: value}
        RecipeContext.setPreference(id, name, value, RecipeContext.revision)
    }

    function saveApply() {
        if (!MachineControlService.ready || brewSnapshotLoading || hostWritePending
                || staleBrewSettings || !brewRevision)
            return
        Keyboard.commit()
        const draft = draftSnapshot()
        if (previewing) draft.profileTitle = previewProfile.title
        const id = MachineControlService.applyBrewSettings(brewRevision, draft,
                                                            SteamService.state.controlContextId)
        if (!id) {
            showRecipeError(TranslationManager.translate("brewDialog.applyFailed", "Couldn't apply brew settings"))
            return
        }
        _applyRequestId = id
        _applyPending = true
    }

    property bool showScaleWarning: false
    property bool lowDoseWarning: doseValue < 3 || showScaleWarning

    // Bean auto-capture is owned by the host; reflect a new measured dose into
    // this dialog without changing the selected yield anchor.
    Connections {
        target: RecipeContext
        function onStateChanged() { root.flushPreferenceWrites() }
        function onPreferencesChanged() {
            // Disconnected, the preferences read empty: that is not a new dose.
            if (!root.visible || !RecipeContext.ready)
                return
            const beanWeight = Number(RecipeContext.preferences.dyeBeanWeight || 0)
            if (beanWeight !== root._observedBeanWeight) {
                root._observedBeanWeight = beanWeight
                if (beanWeight > 0)
                    root.doseValue = beanWeight
            }
        }
        function onPreferenceCompleted(requestId, name, success, currentPreferences, reason) {
            const pending = root._preferenceRequests[requestId]
            if (!pending)
                return
            const requests = Object.assign({}, root._preferenceRequests)
            delete requests[requestId]
            root._preferenceRequests = requests
            const queued = Object.assign({}, root._queuedPreferences)
            // Never replay a failed CAS. Keep only a newer value the user
            // explicitly entered while this request was pending.
            if (queued[name] === pending.value)
                delete queued[name]
            root._queuedPreferences = queued
            if (root._preferenceWriteId === requestId)
                root._preferenceWriteId = ""
            if (!success && root.visible)
                root.showRecipeError(TranslationManager.translate("brewDialog.preferenceWriteFailed", "Couldn't save this brew setting. Review it and try again."))
            root.flushPreferenceWrites()
        }
    }

    // A dose change re-derives the NON-anchored quantity.
    onDoseValueChanged: {
        if (anchorMode === "ratio") {
            targetValue = doseValue * ratio
        } else if (anchorMode === "absolute") {
            if (doseValue > 0)
                ratio = targetValue / doseValue
        } else if (doseValue > 0 && targetValue > 0) {
            ratio = targetValue / doseValue
        }
    }

    onRejected: {
        // Undo a profile picked here. Inert in recipe mode, where the picker is hidden.
        const currentFilename = ProfileService.currentProfileSummary.filename || ""
        if (!recipeActive && originalProfileFilename.length > 0
                && _lastDialogLoadedProfileFilename.length > 0
                && currentFilename === _lastDialogLoadedProfileFilename
                && currentFilename !== originalProfileFilename) {
            ProfileService.loadProfile(originalProfileFilename)
        }
        _lastDialogLoadedProfileFilename = ""
    }

    onAboutToShow: {
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
            let announcement = TranslationManager.translate("brewDialog.dialogAnnouncement", "Brew Settings dialog. Profile: ") + (currentProfile.title || "")
            if ((preferences.dyeBeanBrand || "").length > 0)
                announcement += ". " + TranslationManager.translate("brewDialog.roasterAnnouncementLabel", "Roaster: ") + preferences.dyeBeanBrand
            if ((preferences.dyeBeanType || "").length > 0)
                announcement += ". " + TranslationManager.translate("brewDialog.coffeeAnnouncementLabel", "Coffee: ") + preferences.dyeBeanType
            AccessibilityManager.announce(announcement)
        }

        previewProfile = ({})
        originalProfileFilename = currentProfile.filename || ""
        _lastDialogLoadedProfileFilename = ""
        showScaleWarning = false
        recipeErrorText = ""
        _applyPending = false
        _applyRequestId = ""
        _pendingRecipeSwitchId = ""
        brewRevision = ""
        if (RecipeService.ready)
            RecipeService.requestInventory()
        requestBrewSnapshot()
    }

    onClosed: {
        // Late replies from a previous opening must not seed or dismiss a new draft.
        _snapshotRequestId = ""
        _adoptSnapshot = null
        _applyRequestId = ""
        _applyPending = false
        _saveRequestId = ""
        _pendingRecipeSwitches = ({})
        _profileLoadRequests = ({})
    }

    Connections {
        target: RecipeService
        function onInventoryReady(recipes) {
            root.recipeChoices = recipes
        }
        function onRecipesChanged() {
            root.recipeChoices = RecipeService.recipes
        }
        function onOperationCompleted(requestId, operation, success, resultId, reason) {
            if (root._pendingRecipeSwitches[requestId] !== undefined) {
                const pending = root._pendingRecipeSwitches[requestId]
                const switches = Object.assign({}, root._pendingRecipeSwitches)
                delete switches[requestId]
                root._pendingRecipeSwitches = switches
                if (root._pendingRecipeSwitchId === requestId)
                    root._pendingRecipeSwitchId = ""
                if (root.visible) {
                    if (success)
                        root.requestBrewSnapshot()
                    else {
                        root.selectedRecipeName = root.activeRecipe.name || ""
                        root.showRecipeError(TranslationManager.translate("brewDialog.recipeSwitchFailed", "Couldn't switch to that recipe"))
                    }
                }
            }
        }
    }

    Connections {
        target: ProfileService
        function onOperationCompleted(requestId, operation, filename, success, reason, result) {
            const pending = root._profileLoadRequests[requestId]
            if (!pending)
                return
            const requests = Object.assign({}, root._profileLoadRequests)
            delete requests[requestId]
            root._profileLoadRequests = requests
            if (!success) {
                root.selectedProfileTitle = root.currentProfile.title || ""
                if (root.visible)
                    root.showRecipeError(TranslationManager.translate("brewDialog.profileLoadFailed", "Couldn't load that profile"))
                return
            }
            if (!root.visible)
                return
            root.requestBrewSnapshot(snapshot => root.adoptProfile(snapshot,
                pending.groupBefore === (root.currentProfile.beverageGroup || "")))
        }
    }

    Connections {
        target: MachineControlService
        function onCompleted(requestId, operation, success, message, result) {
            if (requestId === root._snapshotRequestId) {
                root._snapshotRequestId = ""
                root.brewSnapshotLoading = false
                if (!success || !result.snapshot) {
                    if (root.visible)
                        root.showRecipeError(TranslationManager.translate("brewDialog.snapshotFailed", "Couldn't read current brew settings"))
                    return
                }
                const adopt = root._adoptSnapshot
                root._adoptSnapshot = null
                if (adopt)
                    adopt(result.snapshot)
                else
                    root.seedFromSnapshot(result.snapshot)
                return
            }
            if (requestId === root._applyRequestId) {
                root._applyRequestId = ""
                root._applyPending = false
                if (success) {
                    root.accept()
                } else if (root.visible) {
                    if (result.status === "conflict")
                        root.showStaleError()
                    else
                        root.showRecipeError(TranslationManager.translate("brewDialog.applyFailed", "Couldn't apply brew settings"))
                }
                return
            }
            if (requestId === root._saveRequestId) {
                root._saveRequestId = ""
                if (!root.visible)
                    return
                if (!success) {
                    root.showSaveError(result.status)
                    return
                }
                root.reseedKeepingTyped(result.snapshot, [])
                if (result.saved === false)
                    root.showRecipeError(TranslationManager.translate("brewDialog.profileTemperatureAppliedNotSaved", "Temperature applied, but the profile could not be saved to disk."))
            }
        }
    }

    // PICK-ONLY: fills this dialog's local dial (anchoring the ratio) rather than
    // arming the session; OK arms it, like every other field here.
    RatioPresetDialog {
        id: brewRatioPicker
        pickOnly: true
        compareRatio: root.ratio
        onRatioPicked: function(r) {
            root.anchorMode = "ratio"
            root.ratio = r
            if (root.doseValue > 0)
                root.targetValue = root.doseValue * r
        }
    }

    SwitchEquipmentDialog {
        id: switchEquipmentDialog
        onPackageSaved: root.requestBrewSnapshot(root.adoptPackage)
    }

    EquipmentInfoDialog {
        id: equipmentInfoDialog
    }

    ProfileInfoDialog {
        id: profileInfoDialog
        previewProfile: root.previewing ? root.previewProfile : null
        brewTemperatureC: root.temperatureValue
        brewWeightG: root.targetValue
    }

    background: Rectangle {
        color: Theme.dialogBackgroundColor
        radius: Theme.cardRadius
        border.width: 1
        border.color: Theme.borderColor
    }

    contentItem: KeyboardAwareContainer {
        id: keyboardContainer
        implicitHeight: Math.min(mainColumn.implicitHeight,
                                 root.parent ? root.parent.height * 0.9 : mainColumn.implicitHeight)
        implicitWidth: root._frameWidth
        inOverlay: true
        textFields: [
            profileInput.textField, recipeInput.textField
        ]
        targetFlickable: brewFlickable

        Flickable {
            id: brewFlickable
            anchors.fill: parent
            contentHeight: mainColumn.implicitHeight
                           + keyboardContainer.estimatedKeyboardHeight
            contentWidth: parent.width
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            flickableDirection: Flickable.VerticalFlick

        ColumnLayout {
            id: mainColumn
            width: root._frameWidth
            spacing: 0

        // Header: title + Clear / Cancel / OK.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.scaled(50)
            Layout.topMargin: Theme.scaled(10)

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.scaled(20)
                anchors.rightMargin: Theme.scaled(8)
                spacing: Theme.scaled(8)

                Text {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("brewDialog.title", "Brew Settings")
                    font: Theme.titleFont
                    color: Theme.textColor
                    elide: Text.ElideRight
                    Accessible.ignored: true  // Dialog title announced on open
                }

                AccessibleButton {
                    id: clearButton
                    enabled: root.canWriteBrew
                    opacity: enabled ? 1 : 0.5
                    Layout.preferredHeight: Theme.scaled(36)
                    text: TranslationManager.translate("brewDialog.clear", "Clear")
                    accessibleName: TranslationManager.translate("brewDialog.clearAllOverrides", "Clear all overrides")
                    onClicked: {
                        // The active baseline: the recipe's or bag's own yield, else the
                        // profile's. Never edits stored values; Update does.
                        root.previewProfile = ({})
                        root.showValues(Object.assign({}, root.brewSnapshot, {
                            doseG: root.liveDose,
                            hasTemperatureOverride: true,
                            temperatureC: root.recipeTempBaseline,
                            yieldMode: root.baselineIsStoreAnchor ? root.baselineYieldMode : "none",
                            yieldValue: root.baselineYieldValue
                        }))
                        root.selectedProfileTitle = root.currentProfile.title || ""
                    }
                    background: Rectangle {
                        implicitHeight: Theme.scaled(36)
                        radius: Theme.buttonRadius
                        color: "transparent"
                        border.width: 1
                        border.color: Theme.warningColor
                    }
                    contentItem: Text {
                        text: clearButton.text
                        font: Theme.bodyFont
                        color: Theme.warningColor
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                AccessibleButton {
                    id: cancelButton
                    Layout.preferredHeight: Theme.scaled(36)
                    text: TranslationManager.translate("brewDialog.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("brewDialog.cancelBrewSettings", "Cancel brew settings")
                    enabled: !root.hostWritePending
                    onClicked: root.reject()
                    background: Rectangle {
                        implicitHeight: Theme.scaled(36)
                        radius: Theme.buttonRadius
                        color: "transparent"
                        border.width: 1
                        border.color: Theme.textSecondaryColor
                    }
                    contentItem: Text {
                        text: cancelButton.text
                        font: Theme.bodyFont
                        color: Theme.textColor
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                AccessibleButton {
                    id: okButton
                    Layout.preferredHeight: Theme.scaled(36)
                    text: TranslationManager.translate("brewDialog.ok", "OK")
                    accessibleName: TranslationManager.translate("brewDialog.confirmBrewSettings", "Confirm brew settings")
                    enabled: root.canWriteBrew
                    onClicked: {
                        root.saveApply()
                    }
                    background: Rectangle {
                        implicitHeight: Theme.scaled(36)
                        radius: Theme.buttonRadius
                        color: okButton.down || okButton.isPressed ? Qt.darker(Theme.primaryColor, 1.2) : Theme.primaryColor
                    }
                    contentItem: Text {
                        text: okButton.text
                        font: Theme.bodyFont
                        color: Theme.primaryContentColor
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }

                HideKeyboardButton {
                    Layout.alignment: Qt.AlignVCenter
                }
            }

            Rectangle {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                height: 1
                color: Theme.borderColor
            }
        }

        // Profile selector (hidden in recipe mode)
        RowLayout {
            visible: !root.recipeActive
            Layout.fillWidth: true
            Layout.leftMargin: Theme.scaled(20)
            Layout.rightMargin: Theme.scaled(20)
            Layout.topMargin: Theme.scaled(12)
            spacing: Theme.scaled(4)

            Text {
                text: TranslationManager.translate("brewDialog.profileLabel", "Profile:")
                font: Theme.bodyFont
                color: Theme.textSecondaryColor
                Layout.alignment: Qt.AlignVCenter
                Layout.minimumWidth: Theme.scaled(75)
                Accessible.ignored: true
            }

            SuggestionField {
                id: profileInput
                Layout.fillWidth: true
                enabled: root.canWriteBrew
                label: ""
                accessibleName: TranslationManager.translate("brewDialog.profile", "Profile")
                text: root.selectedProfileTitle
                suggestions: root.getProfileSuggestions()
                onTextEdited: function(t) {
                    // The field re-emits its text on blur, and when a load disables it: not a
                    // choice, even where another device has since loaded something else.
                    if (t === root.selectedProfileTitle)
                        return
                    root.selectedProfileTitle = t
                    // Exact match only, so partial typing can't load a short title
                    if (root.getProfileSuggestions().indexOf(t) >= 0)
                        root.loadProfileByTitle(t)
                }
            }

            ProfileInfoButton {
                Layout.alignment: Qt.AlignVCenter
                buttonSize: Theme.scaled(36)
                Layout.preferredWidth: buttonSize
                Layout.preferredHeight: buttonSize
                enabled: root.canWriteBrew
                opacity: enabled ? 1 : 0.5
                profileName: profileInfoDialog.profile.title || ""
                onClicked: profileInfoDialog.open()
            }
        }

        // Recipe quick-switch, the Profile row's slot in recipe mode. The fields
        // re-seed from a fresh snapshot once the activation completes.
        RowLayout {
            visible: root.recipeActive
            Layout.fillWidth: true
            Layout.leftMargin: Theme.scaled(20)
            Layout.rightMargin: Theme.scaled(20)
            Layout.topMargin: Theme.scaled(12)
            spacing: Theme.scaled(4)

            Text {
                text: TranslationManager.translate("brewDialog.recipeLabel", "Recipe:")
                font: Theme.bodyFont
                color: Theme.textSecondaryColor
                Layout.alignment: Qt.AlignVCenter
                Layout.minimumWidth: Theme.scaled(75)
                Accessible.ignored: true
            }

            SuggestionField {
                id: recipeInput
                Layout.fillWidth: true
                enabled: root.canWriteBrew
                label: ""
                accessibleName: TranslationManager.translate("brewDialog.recipe", "Recipe")
                text: root.selectedRecipeName
                suggestions: root.getRecipeSuggestions()
                onTextEdited: function(t) {
                    if (t === root.selectedRecipeName)  // as in the Profile field
                        return
                    root.selectedRecipeName = t
                    // The active recipe's own name is never a switch: the resolver prefers a
                    // non-active id, so it would activate a same-named twin.
                    if (t === (root.activeRecipe.name || ""))
                        return
                    // Exact name match only
                    var id = root.resolveRecipeId(t)
                    if (id >= 0 && id !== RecipeService.activeRecipeId && !root._pendingRecipeSwitchId) {
                        const requestId = RecipeService.requestActivateRecipe(id)
                        if (requestId) {
                            root._pendingRecipeSwitchId = requestId
                            const switches = Object.assign({}, root._pendingRecipeSwitches)
                            switches[requestId] = id
                            root._pendingRecipeSwitches = switches
                        }
                    }
                }
            }

            ProfileInfoButton {
                Layout.alignment: Qt.AlignVCenter
                buttonSize: Theme.scaled(36)
                Layout.preferredWidth: buttonSize
                Layout.preferredHeight: buttonSize
                enabled: root.canWriteBrew
                opacity: enabled ? 1 : 0.5
                profileName: profileInfoDialog.profile.title || ""
                onClicked: profileInfoDialog.open()
            }
        }

        // Beans: active bag summary + Change Beans (hidden in recipe mode)
        RowLayout {
            visible: !root.recipeActive
            Layout.fillWidth: true
            Layout.leftMargin: Theme.scaled(20)
            Layout.rightMargin: Theme.scaled(20)
            Layout.topMargin: Theme.scaled(8)
            spacing: Theme.scaled(4)

            Text {
                text: TranslationManager.translate("brewDialog.beansLabel", "Beans:")
                font: Theme.bodyFont
                color: Theme.textSecondaryColor
                Layout.alignment: Qt.AlignVCenter
                Layout.minimumWidth: Theme.scaled(75)
                Accessible.ignored: true
            }

            BeanSummary {
                id: brewBeanSummary
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
            }

            AccessibleButton {
                Layout.preferredHeight: Theme.scaled(44)
                Layout.alignment: Qt.AlignVCenter
                text: brewBeanSummary.hasBeans
                    ? TranslationManager.translate("beans.button.change", "Change Beans")
                    : TranslationManager.translate("beans.button.select", "Select Beans")
                accessibleName: TranslationManager.translate("beans.button.accessible.change", "Change the selected beans")
                onClicked: brewChangeBeansDialog.open()
            }

            ChangeBeansDialog {
                id: brewChangeBeansDialog
                context: "brew"
                onBagSelected: root.requestBrewSnapshot(root.adoptBag)
            }
        }

        // Content
        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: Theme.scaled(20)
            Layout.topMargin: Theme.scaled(8)
            spacing: Theme.scaled(8)

            // Failure banner
            Rectangle {
                Layout.fillWidth: true
                visible: root.recipeErrorText.length > 0
                color: Theme.surfaceColor
                border.width: 1
                border.color: Theme.errorColor
                radius: Theme.scaled(8)
                implicitHeight: Math.max(recipeErrorLabel.implicitHeight,
                                         reloadBrewButton.visible ? reloadBrewButton.implicitHeight : 0)
                                + Theme.scaled(24)

                Accessible.role: Accessible.AlertMessage
                Accessible.name: recipeErrorLabel.text
                Accessible.focusable: true

                Text {
                    id: recipeErrorLabel
                    anchors.left: parent.left
                    anchors.right: reloadBrewButton.visible ? reloadBrewButton.left : parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.margins: Theme.scaled(12)
                    text: root.recipeErrorText
                    font: Theme.bodyFont
                    color: Theme.errorColor
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    Accessible.ignored: true  // Parent handles accessibility
                }

                AccessibleButton {
                    id: reloadBrewButton
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.rightMargin: Theme.scaled(8)
                    visible: root.staleBrewSettings
                    enabled: !root.brewSnapshotLoading
                    text: TranslationManager.translate("brewDialog.reloadCurrent", "Reload")
                    accessibleName: TranslationManager.translate("brewDialog.reloadCurrentAccessible", "Discard local changes and reload current brew settings")
                    onClicked: root.requestBrewSnapshot()
                }
            }

            // Low dose warning
            Rectangle {
                Layout.fillWidth: true
                visible: root.lowDoseWarning
                color: Theme.surfaceColor
                border.width: 1
                border.color: Theme.warningColor
                radius: Theme.scaled(8)
                implicitHeight: warningText.implicitHeight + Theme.scaled(24)

                Accessible.role: Accessible.AlertMessage
                Accessible.name: warningText.text
                Accessible.focusable: true

                onVisibleChanged: {
                    if (visible && typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
                        AccessibilityManager.announce(TranslationManager.translate("brewDialog.warningPrefix", "Warning: ") + warningText.text)
                    }
                }

                Text {
                    id: warningText
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.margins: Theme.scaled(12)
                    text: TranslationManager.translate("brewDialog.scaleWarning", "Please put the portafilter with coffee on the scale")
                    font: Theme.bodyFont
                    color: Theme.warningColor
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    Accessible.ignored: true  // Parent handles accessibility
                }
            }

            // Temperature input
            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(2)

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(8)

                    Text {
                        text: TranslationManager.translate("brewDialog.tempDeltaLabel", "Temp Delta:")
                        font: Theme.bodyFont
                        color: Theme.textSecondaryColor
                        Layout.alignment: Qt.AlignVCenter
                        // Wider than the shared 75px column: a floor, not a fixed
                        // width, so the label isn't clipped.
                        Layout.minimumWidth: Theme.scaled(75)
                        Accessible.ignored: true  // Label for sighted users; input has accessibleName
                    }

                    // An OFFSET over the whole profile, reading 0° at the active
                    // baseline (recipeTempBaseline: the recipe's temperature when one
                    // is active, else the profile default). temperatureValue stays
                    // absolute; only the presentation is a delta.
                    ValueInput {
                        id: tempInput
                        SettingsSearch.route: "brew"
                        SettingsSearch.title: TranslationManager.translate("brewDialog.brewTempDelta", "Brew temperature offset")
                        SettingsSearch.keywords: ["brew", "temperature", "offset"]
                        Layout.fillWidth: true
                        // Shown in the user's unit (a delta scales ×9/5 for °F, no
                        // origin shift); stored back as a Celsius delta.
                        readonly property real delta: root.temperatureValue - root.recipeTempBaseline
                        readonly property real displayDelta: Theme.cDeltaToDisplay(delta)
                        // Overridden ⟺ Clear would change it.
                        readonly property bool overridden: Math.abs(delta) > 0.1
                        value: displayDelta
                        from: Theme.cDeltaToDisplay(TemperatureDisplay.minBrewC - root.recipeTempBaseline)
                        to: Theme.cDeltaToDisplay(TemperatureDisplay.maxBrewC - root.recipeTempBaseline)
                        stepSize: 1
                        decimals: 0
                        suffix: "°"
                        displayText: (effectiveValue > 0 ? "+" : "") + effectiveValue.toFixed(0) + "°"
                        valueColor: overridden ? Theme.highlightColor : Theme.textColor
                        accentColor: overridden ? Theme.highlightColor : Theme.primaryColor
                        accessibleName: TranslationManager.translate("brewDialog.brewTempDelta", "Brew temperature offset")
                        onValueModified: function(newValue) {
                            root.temperatureValue = root.recipeTempBaseline + Theme.displayToCDelta(newValue)
                        }
                    }

                    // Save the shown temperature to the baseline: the profile normally,
                    // the active recipe's tempOffsetC in recipe mode (writing the
                    // shared profile there would leak into every recipe on it).
                    AccessibleButton {
                        Layout.preferredHeight: Theme.scaled(44)
                        text: root.recipeActive
                            ? TranslationManager.translate("brewDialog.updateRecipe", "Update Recipe")
                            : TranslationManager.translate("brewDialog.updateProfile", "Update Profile")
                        accessibleName: root.recipeActive
                            ? TranslationManager.translate("brewDialog.saveTemperatureToRecipe", "Save temperature to recipe")
                            : TranslationManager.translate("brewDialog.saveTemperatureToProfile", "Save temperature to profile")
                        primary: true
                        // Enabled ⟺ highlighted. `overridden` measures against
                        // recipeTempBaseline, which handles an unset offset and lets the
                        // baseline return to the profile default; the raw stored offset
                        // (0 when unset) would enable this at delta 0. A recipe with no
                        // profile (hot water only) has no temperature to save.
                        enabled: tempInput.overridden && root.canWriteBrew && !root.previewing
                                 && (!root.recipeActive || (root.activeRecipe.profileTitle || "").trim() !== "")
                        onClicked: root.persistTemperature()
                    }
                }

                // The temperatures the machine will actually brew (dialing -2° turns
                // "Recipe: 81 · 91°C" into "Recipe: 79 · 89°C"). No signed offset
                // tag: the stepper above already shows it.
                Text {
                    id: tempSubtext
                    readonly property bool deviatesFromBaseline: Math.abs(root.temperatureValue - root.recipeTempBaseline) > 0.1
                    visible: root.profileTemperature > 0
                    text: {
                        // Read the unit in QML so this binding reacts to unit changes.
                        void(Settings.app.temperatureUnit)
                        // hasOverride false suppresses the signed tag; the anchor is the
                        // dialed value so a frame-less profile still shows the result.
                        var body = TemperatureDisplay.formatForSteps(
                            ProfileService.currentProfileSummary.stepTempsC || [],
                            root.temperatureValue, false, root.temperatureValue,
                            Settings.app.temperatureUnit === "fahrenheit",
                            root.temperatureValue - root.profileTemperature)
                        return root.recipeActive
                            ? TranslationManager.translate("brewDialog.recipeTempStructure", "Recipe: %1").arg(body)
                            : TranslationManager.translate("brewDialog.profileTempStructure", "Profile: %1").arg(body)
                    }
                    font.family: Theme.bodyFont.family
                    font.pixelSize: Theme.scaled(14)
                    font.italic: true
                    color: deviatesFromBaseline ? Theme.highlightColor : Theme.textSecondaryColor
                    Layout.alignment: Qt.AlignHCenter
                    Layout.leftMargin: Theme.scaled(75) + Theme.scaled(8)
                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                }
            }

            // Dose input
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(8)

                Text {
                    text: TranslationManager.translate("brewDialog.doseLabel", "Dose:")
                    font: Theme.bodyFont
                    color: Theme.textSecondaryColor
                    Layout.alignment: Qt.AlignVCenter
                    Layout.minimumWidth: Theme.scaled(75)
                    Accessible.ignored: true  // Label for sighted users; input has accessibleName
                }

                ValueInput {
                    id: doseInput
                    SettingsSearch.route: "brew"
                    SettingsSearch.title: TranslationManager.translate("brewDialog.doseWeight", "Dose weight")
                    SettingsSearch.keywords: ["brew", "coffee", "dose", "beans"]
                    Layout.fillWidth: true
                    // Overridden ⟺ differs from the bag's remembered dose, else 18 g.
                    readonly property bool overridden: Math.abs(root.doseValue - root.liveDose) > 0.05
                    value: root.doseValue
                    from: 1
                    to: 50
                    stepSize: 0.1
                    decimals: 1
                    suffix: "g"
                    valueColor: overridden ? Theme.highlightColor : Theme.textColor
                    accentColor: overridden ? Theme.highlightColor : Theme.primaryColor
                    accessibleName: TranslationManager.translate("brewDialog.doseWeight", "Dose weight")
                    onValueModified: function(newValue) {
                        // A dose edit never changes the yield anchor — the
                        // non-anchored row re-derives via onDoseValueChanged.
                        root.doseValue = newValue
                        if (newValue >= 3) {
                            root.showScaleWarning = false
                        }
                    }
                }

                AccessibleButton {
                    Layout.preferredHeight: Theme.scaled(44)
                    // With a dose cup saved, beans auto-capture; with none, auto-capture
                    // is off and this is the only way to pull the dose from the scale.
                    visible: Number(root.preferences.doseCupTareWeight || 0) <= 0
                    text: TranslationManager.translate("brewDialog.getFromScale", "Get from scale")
                    accessibleName: TranslationManager.translate("brewDialog.getDoseFromScale", "Get dose from scale")
                    primary: true
                    onClicked: {
                        var net = MachineState.scaleWeight - root.scaleVirtualZero
                        if (net >= 3) {
                            root.showScaleWarning = false
                            // A measurement never changes the anchor.
                            root.doseValue = net
                        } else {
                            root.showScaleWarning = true
                        }
                    }
                }
            }

            // Profile recommended dose indicator
            Text {
                readonly property double recommendedDose: Number(root.currentProfileSummary.recommendedDose || 0)
                visible: root.currentProfileSummary.hasRecommendedDose === true && Math.abs(root.doseValue - recommendedDose) > 0.05
                text: TranslationManager.translate("brewDialog.profileDoseIndicator", "Profile: %1g").arg(recommendedDose.toFixed(1))
                font.family: Theme.bodyFont.family
                font.pixelSize: Theme.scaled(11)
                font.italic: true
                color: Theme.textSecondaryColor
                Layout.alignment: Qt.AlignHCenter
                Layout.leftMargin: Theme.scaled(75) + Theme.scaled(8)
                Accessible.role: Accessible.StaticText
                Accessible.name: TranslationManager.translate("brewDialog.profileRecommendedDose", "Profile recommended dose: %1 grams").arg(recommendedDose.toFixed(1))
            }

            // Dose cup: the stored empty-cup weight, set once. Auto-capture
            // subtracts it (net = load − virtualZero − cupTare).
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(8)

                Text {
                    text: TranslationManager.translate("brewDialog.cupTareLabel", "Dose cup:")
                    font: Theme.bodyFont
                    color: Theme.textSecondaryColor
                    Layout.alignment: Qt.AlignVCenter
                    Layout.minimumWidth: Theme.scaled(75)
                    Accessible.ignored: true
                }

                ValueInput {
                    id: cupTareInput
                    SettingsSearch.route: "brew"
                    SettingsSearch.title: TranslationManager.translate("brewDialog.doseCupWeight", "Dose cup weight")
                    SettingsSearch.keywords: ["dose", "cup", "tare", "scale"]
                    Layout.fillWidth: true
                    value: Number(root.preferences.doseCupTareWeight || 0)
                    from: 0
                    to: 500
                    stepSize: 0.1
                    decimals: 1
                    suffix: "g"
                    // Never highlighted: Clear does not reset the cup tare.
                    valueColor: Theme.textColor
                    accentColor: Theme.primaryColor
                    accessibleName: TranslationManager.translate("brewDialog.doseCupWeight", "Dose cup weight")
                    saving: root._preferenceWriteId !== ""
                    onValueCommitted: function(newValue) {
                        root.queuePreferenceWrite("doseCupTareWeight", newValue)
                    }
                }

                AccessibleButton {
                    Layout.preferredHeight: Theme.scaled(44)
                    text: TranslationManager.translate("brewDialog.weighCup", "Weigh")
                    accessibleName: TranslationManager.translate("brewDialog.weighEmptyCup", "Weigh empty cup from scale")
                    primary: true
                    // Disabled until the cup is on the scale, so the button can't no-op.
                    enabled: MachineState.scaleWeight - root.scaleVirtualZero > 0
                    onClicked: root.queuePreferenceWrite("doseCupTareWeight", MachineState.scaleWeight - root.scaleVirtualZero)
                }

                // Bell toggle: the auto-capture confirmation ding
                Item {
                    Layout.preferredWidth: Theme.scaled(36)
                    Layout.preferredHeight: Theme.scaled(36)
                    Layout.alignment: Qt.AlignVCenter
                    SettingsSearch.route: "brew"
                    SettingsSearch.title: TranslationManager.translate("settings.search.captureSound", "Weight capture sound")
                    SettingsSearch.keywords: ["capture", "sound", "bell", "beep", "scale"]

                    Image {
                        id: dingBell
                        anchors.centerIn: parent
                        source: root.preferences.doseCaptureSoundEnabled ? "qrc:/icons/bell.svg" : "qrc:/icons/bell-off.svg"
                        height: Theme.scaled(20)
                        sourceSize.height: Theme.scaled(40)
                        fillMode: Image.PreserveAspectFit
                        layer.enabled: true
                        layer.smooth: true
                        layer.effect: MultiEffect {
                            colorization: 1.0
                            colorizationColor: root.preferences.doseCaptureSoundEnabled ? Theme.primaryTextColor : Theme.textSecondaryColor
                        }
                        Accessible.ignored: true
                    }

                    AccessibleMouseArea {
                        anchors.fill: parent
                        accessibleRole: Accessible.CheckBox
                        accessibleChecked: root.preferences.doseCaptureSoundEnabled === true
                        accessibleName: root.preferences.doseCaptureSoundEnabled
                            ? TranslationManager.translate("brewDialog.captureSoundOn", "Capture sound on")
                            : TranslationManager.translate("brewDialog.captureSoundOff", "Capture sound off")
                        onAccessibleClicked: root.queuePreferenceWrite("doseCaptureSoundEnabled", !root.preferences.doseCaptureSoundEnabled)
                    }
                }
            }

            // Ratio input
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(8)

                Text {
                    text: TranslationManager.translate("brewDialog.ratioLabel2", "Ratio:")
                    font: Theme.bodyFont
                    color: Theme.textSecondaryColor
                    Layout.minimumWidth: Theme.scaled(75)
                    Accessible.ignored: true  // Label for sighted users; input has accessibleName
                }

                // The ratio is a STYLE choice: tapping opens the named-ratio
                // chooser (the user's presets). No +/- stepper: the Stop-at row is
                // the precise control, and the two rows are views of ONE anchor.
                // A custom ratio comes from the chooser's Edit mode.
                Rectangle {
                    id: ratioPick
                    SettingsSearch.route: "brew"
                    SettingsSearch.title: TranslationManager.translate("brewDialog.brewRatio", "Brew ratio")
                    SettingsSearch.keywords: ["brew", "ratio", "yield"]
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(44)
                    // Overridden ≈ Clear would change it. The tolerance is the
                    // stop-at row's 0.1 g converted through the dose, so the two
                    // rows never disagree. Baseline 0 (volume/timer profile) is inert.
                    readonly property bool overridden: root.baselineRatio > 0
                        && Math.abs(root.ratio - root.baselineRatio)
                           * (root.doseValue > 0 ? root.doseValue : 18) > 0.1
                    radius: Theme.scaled(8)
                    color: ratioPickMa.pressed ? Qt.darker(Theme.backgroundColor, 1.1) : "transparent"
                    border.width: 1
                    border.color: overridden ? Theme.highlightColor : Theme.textSecondaryColor

                    Accessible.role: Accessible.Button
                    Accessible.name: TranslationManager.translate("brewDialog.brewRatio", "Brew ratio")
                        + " 1:" + root.ratio.toFixed(1)
                        + (root.anchorMode === "ratio"
                           ? TranslationManager.translate("brewDialog.anchored", " (anchored)")
                           : TranslationManager.translate("brewDialog.derived", " (derived)"))
                        + ". " + TranslationManager.translate(
                            "brewDialog.tapToChooseRatio", "Tap to choose a ratio")
                    Accessible.focusable: true
                    Accessible.onPressAction: brewRatioPicker.open()

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Theme.spacingMedium
                        anchors.rightMargin: Theme.spacingSmall
                        spacing: Theme.spacingSmall
                        Text {
                            Layout.fillWidth: true
                            text: "1:" + root.ratio.toFixed(1)
                            font: Theme.bodyFont
                            color: ratioPick.overridden ? Theme.highlightColor : Theme.textColor
                            horizontalAlignment: Text.AlignHCenter
                            Accessible.ignored: true
                        }
                        ColoredIcon {
                            source: "qrc:/icons/edit.svg"
                            iconWidth: Theme.scaled(16)
                            iconHeight: Theme.scaled(16)
                            iconColor: ratioPick.overridden ? Theme.highlightColor : Theme.primaryTextColor
                            Accessible.ignored: true
                        }
                    }
                    MouseArea {
                        id: ratioPickMa
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: brewRatioPicker.open()
                    }
                }

                // The yield/ratio persist button, here only when the ratio is the anchor.
                AccessibleButton {
                    Layout.preferredHeight: Theme.scaled(44)
                    visible: root.anchorMode === "ratio" && root.yieldPersistTarget !== ""
                    text: root.yieldPersistLabel
                    accessibleName: root.yieldPersistTarget === "recipe"
                        ? TranslationManager.translate("brewDialog.saveRatioToRecipe", "Save ratio to recipe")
                        : TranslationManager.translate("brewDialog.saveRatioToBag", "Save ratio to bean")
                    primary: true
                    enabled: root.yieldPersistEnabled && root.canWriteBrew
                    onClicked: root.persistYieldAnchor()
                }
            }

            // Yield input
            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(2)

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(8)

                    Text {
                        text: TranslationManager.translate("brewDialog.stopAtWeightLabel", "Stop at:")
                        font: Theme.bodyFont
                        color: Theme.textSecondaryColor
                        Layout.alignment: Qt.AlignVCenter
                        Layout.minimumWidth: Theme.scaled(75)
                        Accessible.ignored: true  // Label for sighted users; input has accessibleName
                    }

                    ValueInput {
                        id: targetInput
                        SettingsSearch.route: "brew"
                        SettingsSearch.title: TranslationManager.translate("brewDialog.stopAtWeight", "Stop at weight")
                        SettingsSearch.keywords: ["brew", "yield", "weight", "target"]
                        Layout.fillWidth: true
                        // Overridden ≈ Clear would change it. Against baselineStopAt,
                        // a dose change moves value and baseline together. Baseline 0
                        // (volume/timer profile): any stop-at reads as an override.
                        readonly property bool overridden: Math.abs(root.targetValue - root.baselineStopAt) > 0.1
                        value: root.targetValue
                        from: 1
                        to: 500
                        stepSize: 1
                        decimals: 0
                        suffix: "g"
                        valueColor: overridden ? Theme.highlightColor : Theme.textColor
                        accentColor: overridden ? Theme.highlightColor : Theme.primaryColor
                        accessibleName: TranslationManager.translate("brewDialog.stopAtWeight", "Stop at weight")
                            + (root.anchorMode === "absolute"
                               ? TranslationManager.translate("brewDialog.anchored", " (anchored)")
                               : TranslationManager.translate("brewDialog.derived", " (derived)"))
                        onValueModified: function(newValue) {
                            // Editing the stop-at anchors the absolute (last-written
                            // rule); via Update it converts a ratio recipe back too.
                            root.anchorMode = "absolute"
                            root.targetValue = newValue
                            if (root.doseValue > 0) {
                                root.ratio = newValue / root.doseValue
                            }
                        }
                    }

                    // The yield/ratio persist button, here only when the stop-at is the anchor.
                    AccessibleButton {
                        Layout.preferredHeight: Theme.scaled(44)
                        visible: root.anchorMode === "absolute" && root.yieldPersistTarget !== ""
                        text: root.yieldPersistLabel
                        accessibleName: root.yieldPersistTarget === "recipe"
                            ? TranslationManager.translate("brewDialog.saveStopWeightToRecipe", "Save stop-at-weight to recipe")
                            : TranslationManager.translate("brewDialog.saveStopWeightToBag", "Save stop-at-weight to bean")
                        primary: true
                        enabled: root.yieldPersistEnabled && root.canWriteBrew
                        onClicked: root.persistYieldAnchor()
                    }
                }

                // Baseline reference, shown only while the stop-at deviates from
                // the ACTIVE baseline, so a recipe at its own yield (ratio-anchored
                // included) never shows a spurious "Profile: Xg" (#1485).
                Text {
                    visible: targetInput.overridden && root.baselineStopAt > 0
                    text: root.recipeActive
                        ? TranslationManager.translate("brewDialog.recipeDefault", "Recipe: %1g").arg(root.baselineStopAt.toFixed(0))
                        : (root.baselineIsStoreAnchor
                           ? TranslationManager.translate("brewDialog.bagDefault", "Bean: %1g").arg(root.baselineStopAt.toFixed(0))
                           : TranslationManager.translate("brewDialog.profileDefault", "Profile: %1g").arg(root.profileTargetWeight.toFixed(0)))
                    font.family: Theme.bodyFont.family
                    font.pixelSize: Theme.scaled(11)
                    font.italic: true
                    color: Theme.highlightColor
                    Layout.alignment: Qt.AlignHCenter
                    Layout.leftMargin: Theme.scaled(75) + Theme.scaled(8)
                    Accessible.role: Accessible.StaticText
                    Accessible.name: root.recipeActive
                        ? TranslationManager.translate("brewDialog.recipeStopWeight", "Recipe stop-at-weight: %1 grams").arg(root.baselineStopAt.toFixed(0))
                        : (root.baselineIsStoreAnchor
                           ? TranslationManager.translate("brewDialog.bagStopWeight", "Bean stop-at-weight: %1 grams").arg(root.baselineStopAt.toFixed(0))
                           : TranslationManager.translate("brewDialog.profileDefaultStopWeight", "Profile default stop-at-weight: %1 grams").arg(root.profileTargetWeight.toFixed(0)))
                }
            }

            // Equipment package (read-only) + Switch (hidden in recipe mode)
            RowLayout {
                visible: !root.recipeActive
                Layout.fillWidth: true
                spacing: Theme.scaled(8)

                Text {
                    text: TranslationManager.translate("brewDialog.equipmentLabel", "Equipment:")
                    font: Theme.bodyFont
                    color: Theme.textSecondaryColor
                    Layout.alignment: Qt.AlignVCenter
                    // Widest label: a 75px floor, not a fixed width, so it isn't clipped.
                    Layout.minimumWidth: Theme.scaled(75)
                    Accessible.ignored: true
                }

                Text {
                    Layout.fillWidth: true
                    text: root.equipmentLabel.length > 0
                          ? root.equipmentLabel
                          : TranslationManager.translate("brewDialog.equipmentNotSet", "Not set")
                    font: Theme.bodyFont
                    color: root.equipmentLabel.length > 0 ? Theme.textColor : Theme.textSecondaryColor
                    elide: Text.ElideRight
                    Accessible.role: Accessible.StaticText
                    Accessible.name: TranslationManager.translate("brewDialog.equipmentAccessible", "Equipment: %1").arg(
                        root.equipmentLabel.length > 0 ? root.equipmentLabel
                        : TranslationManager.translate("brewDialog.equipmentNotSet", "Not set"))
                }

                // Info: the active package's full contents
                AccessibleButton {
                    Layout.preferredHeight: Theme.scaled(40)
                    visible: Number(root.brewSnapshot.activeEquipmentId || -1) > 0
                    icon.source: "qrc:/icons/info.svg"
                    accessibleName: TranslationManager.translate("equipment.info.button", "Equipment details")
                    onClicked: equipmentInfoDialog.openFor(Number(root.brewSnapshot.activeEquipmentId || -1))
                }

                AccessibleButton {
                    Layout.preferredHeight: Theme.scaled(40)
                    text: root.equipmentLabel.length > 0
                          ? TranslationManager.translate("brewDialog.switchEquipment", "Switch")
                          : TranslationManager.translate("brewDialog.addEquipment", "Add")
                    accessibleName: TranslationManager.translate("brewDialog.switchEquipmentAccessible", "Switch equipment package")
                    onClicked: switchEquipmentDialog.openPicker()
                }
            }

            // Grind (+ rpm when rpm-adjustable). Commits land on the PENDING
            // grindSetting/grindRpm; the write-through happens on OK.
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(4)

                Text {
                    text: TranslationManager.translate("brewDialog.grindLabel", "Grind:")
                    font: Theme.bodyFont
                    color: Theme.textSecondaryColor
                    Layout.alignment: Qt.AlignVCenter
                    Layout.minimumWidth: Theme.scaled(75)
                    Accessible.ignored: true
                }

                GrindField {
                    SettingsSearch.route: "brew"
                    SettingsSearch.title: TranslationManager.translate("brewDialog.grinderSetting", "Grinder setting")
                    SettingsSearch.keywords: ["brew", "grinder", "grind", "rpm"]
                    // Content-hugging: a full-width box around a short value reads
                    // wrong next to the steppers.
                    Layout.preferredWidth: implicitWidth
                    presentation: "field"
                    grinderBrand: root.equipmentBrand
                    grinderModel: root.equipmentModel
                    grindSetting: root.grindSetting
                    rpmValue: root.grindRpm
                    accessibleName: TranslationManager.translate("brewDialog.grinderSetting", "Grinder setting")
                    // Clears ARE applied here: this is pending state reviewed
                    // before OK. Only the pill, which writes the live dial-in
                    // straight through, swallows them.
                    onGrindCommitted: function(v) { root.grindSetting = v }
                    onRpmCommitted: function(rpm) { root.grindRpm = rpm }
                }
            }
        }
        } // ColumnLayout (mainColumn)
        } // Flickable
    } // KeyboardAwareContainer (contentItem)
}
