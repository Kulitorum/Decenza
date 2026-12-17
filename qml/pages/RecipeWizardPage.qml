// Bound: every Repeater delegate here declares `modelData` required -- without it,
// role injection stops and every tile (drink type, bag, equipment, pitcher, vessel)
// renders blank at runtime, silently.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtQuick.Layouts
import Decenza
import "../components/BagName.js" as BagName
import "../components/DateUtils.js" as DateUtils
import "../components/EquipmentSummaryFormat.js" as EquipmentSummaryFormat
import "../components/GrindSuggestionText.js" as GrindSuggestionText

// Recipe wizard (add-recipe-wizard-tea): one page for all recipe creation and
// editing. Entry points: blank, from a shot (`promoteShotId`), clone (`prefill`).
//
// Creation walks drink type → bean → profile → details → summary; picker steps
// auto-advance on tap. The summary is the edit page: edit/clone/promote land on it,
// and tapping a row reopens that step. Templates set per-type defaults but never
// restrict — the summary can add/remove the milk and hot-water blocks.
//
// Details prefill priority (never over a user edit): latest shot with the chosen
// bean+profile → (tea) the bag's brewing data → the profile's recommended numbers.
// Tea default temps and the profile type-match table live in src/core/drinktypes.h.
T.Page {
    id: wizardPage
    NativeFormControlStyle { id: recipeNameControlStyle }
    readonly property string pageTitle: mode === "edit" ? TranslationManager.translate("recipes.wizard.editTitle", "Edit Recipe") : TranslationManager.translate("recipes.wizard.createTitle", "New Recipe")

    objectName: "recipeWizardPage"
    background: ThemedPageBackground {}

    // "create" | "edit". Create starts from `prefill` or `promoteShotId`.
    property string mode: "create"
    property int editRecipeId: -1
    property var prefill: ({})
    property real promoteShotId: 0

    // Back/Escape steps back like the bottom-bar arrow (Main.qml would pop the
    // page), so leaving always funnels through the unsaved-changes guard.
    focus: true
    Keys.onReleased: function(event) {
        if (event.key === Qt.Key_Back || event.key === Qt.Key_Escape) {
            event.accepted = true
            goBackOneStep()
        }
    }

    // --- step machine ----------------------------------------------------
    // "drink" | "bean" | "profile" | "details" | "summary". A step opened from
    // the summary returns to it on selection instead of advancing.
    property string currentStep: "drink"

    // A switch, not `[...].indexOf()`: qmlcachegen assigns QJSList::indexOf()'s
    // qsizetype straight into StackLayout.currentIndex's int, a -Wshorten-64-to-32
    // error under -Werror. -1 for an unknown step leaves the StackLayout blank.
    function _stepIndex(step: string): int {
        switch (step) {
        case "drink":   return 0
        case "bean":    return 1
        case "profile": return 2
        case "details": return 3
        case "summary": return 4
        }
        return -1
    }
    property bool _fromSummary: false
    // The wizard opened on the summary (edit / promote / clone): back from the
    // summary then exits instead of stepping back to details.
    property bool _enteredAtSummary: false
    // The details step is a sequence of one-facet windows, shared by the creation
    // walk and summary-card jumps: "equipment" → "numbers" → "steam"/"water" (only
    // the blocks the drink has). Equipment comes first because the grinder's rpm
    // capability gates the numbers window's rpm field.
    property string _detailsPage: "equipment"

    // A package's name, else its grinder, else its basket.
    function equipmentName(pkg) {
        return EquipmentSummaryFormat.packageTitle(pkg)
            || ((pkg.basketBrand || "") + " " + (pkg.basketModel || "")).trim()
    }

    function detailsPages() {
        var pages = ["equipment", "numbers"]
        if (fHasMilk) pages.push("steam")
        if (fHasWater) pages.push("water")
        return pages
    }
    readonly property bool isLastDetailsPage: {
        var pages = detailsPages()
        return pages.indexOf(_detailsPage) >= pages.length - 1
    }
    function detailsAdvance() {
        var pages = detailsPages()
        var i = pages.indexOf(_detailsPage)
        if (i < 0 || i >= pages.length - 1) {
            _fromSummary = false
            currentStep = "summary"
        } else {
            _detailsPage = pages[i + 1]
        }
    }
    // Backs both the Continue button and the equipment tiles' auto-advance.
    function detailsContinue() {
        if (_fromSummary) {
            _fromSummary = false
            currentStep = "summary"
        } else {
            detailsAdvance()
        }
    }

    function openStep(step) {
        _fromSummary = (currentStep === "summary")
        _enterStep(step)
    }
    function stepDone(nextStep) {
        if (_fromSummary) {
            _fromSummary = false
            _enterStep("summary")
        } else {
            _enterStep(nextStep)
        }
    }
    function _enterStep(step) {
        currentStep = step
        if (step === "bean")
            BagService.requestInventory()
        // The profile step's ranking request lives in ProfilePicker, reactive
        // to its bean properties.
    }

    // Exits only from the first step, or from the summary when the wizard
    // opened there.
    function goBackOneStep() {
        if (_fromSummary) {
            _fromSummary = false
            _enterStep("summary")
            return
        }
        switch (currentStep) {
        case "drink":
            requestExit()
            break
        case "bean":
            _enterStep("drink")
            break
        case "profile":
            _enterStep("bean")
            break
        case "details": {
            let pages = detailsPages()
            let i = pages.indexOf(_detailsPage)
            if (i > 0) {
                _detailsPage = pages[i - 1]
            } else if (isHotWaterTea) {
                // "Just hot water" is picked ON the profile step: return there
                // with the tea profile list restored, undoing the hot-water pre-seed.
                fDrinkType = "tea"
                setWaterIncluded(false)
                _enterStep("profile")
            } else {
                _enterStep("profile")
            }
            break
        }
        case "summary":
            if (_enteredAtSummary)
                requestExit()
            else {
                // Re-enter at the last details window so Continue returns
                // straight to the summary.
                _detailsPage = detailsPages().slice(-1)[0]
                _enterStep("details")
            }
            break
        default:
            requestExit()
        }
    }

    // --- drink-type templates ---------------------------------------------
    // `beverages` uses the profile JSON beverage_type vocabulary (empty =
    // espresso). `milk`/`water` blocks are switched on when the type is picked;
    // `grind` gates the grind field. Tea default temps come from
    // ProfileService.defaultTeaTempC.
    readonly property var templates: ({
        espresso:     { beverages: ["espresso", ""], bagKind: "coffee",
                        milk: false, water: false, grind: true, isTea: false },
        filter:       { beverages: ["filter", "pourover"], bagKind: "coffee",
                        milk: false, water: false, grind: true, isTea: false },
        americano:    { beverages: ["espresso", ""], bagKind: "coffee",
                        milk: false, water: true, waterOrder: "after", grind: true, isTea: false },
        long_black:   { beverages: ["espresso", ""], bagKind: "coffee",
                        milk: false, water: true, waterOrder: "before", grind: true, isTea: false },
        latte:        { beverages: ["espresso", ""], bagKind: "coffee",
                        milk: true, water: false, grind: true, isTea: false },
        latte_hotwater: { beverages: ["espresso", ""], bagKind: "coffee",
                        milk: true, water: true, waterOrder: "before", grind: true, isTea: false },
        tea:          { beverages: ["tea_portafilter"], bagKind: "tea",
                        milk: false, water: false, grind: false, isTea: true },
        tea_hotwater: { beverages: [], bagKind: "tea",
                        milk: false, water: true, waterOrder: "after", grind: false, isTea: true }
    })
    readonly property var activeTemplate: templates[fDrinkType] || templates.espresso
    readonly property bool isTeaDrink: activeTemplate.isTea === true
    readonly property bool isHotWaterTea: fDrinkType === "tea_hotwater"

    // The picker uses DrinkType's LONG labels ("Latte / Cappuccino");
    // everything downstream uses the short ones.
    function drinkTypeLabel(t) { return DrinkType.longLabel(t) }
    function drinkTypeIcons(t) { return DrinkType.icons(t) }

    // --- form state -------------------------------------------------------
    property string fDrinkType: ""
    property string fProfileTitle: ""
    property string fProfileJson: ""
    property real fProfileTempC: 0
    property real fTempDeltaC: 0
    // The stored offset as loaded; the tea save path keeps it verbatim when
    // the profile's temperature can't be resolved (uninstalled profile).
    property real fLoadedTempOffsetC: 0
    property bool _submitting: false
    // The specific bag this recipe is made with (recipes-bag-links-ui-polish);
    // two open bags of one bean are distinct choices. 0 = no bag.
    property real fBagId: 0
    property string fBeanBaseId: ""
    property string fRoaster: ""
    property string fCoffee: ""
    property string fBagBlob: ""          // selected bag's beanBaseData (tea brewing seeds)
    property real fEquipmentId: 0
    property bool _equipmentChoiceMade: false
    property string fEquipmentName: ""
    // The recipe package's grinder, never the active one (grind-value-entry).
    property string fEquipmentGrinderBrand: ""
    property string fEquipmentGrinderModel: ""
    // From the RECIPE's package, not the active grinder, which would ignore the
    // package the equipment window just made the user choose.
    readonly property bool fEquipmentRpmCapable:
        Boolean(_selectedPackage && _selectedPackage.rpmCapable)
    readonly property real minimumRatio: Number(RecipeContext.preferences.minRatio) || 0.5
    readonly property real maximumRatio: Number(RecipeContext.preferences.maxRatio) || 100.0
    // Grind always lives on the recipe (fix-recipe-grind-integrity). 0 rpm = unset.
    property string fGrind: ""
    property int fRpmPinned: 0
    property bool fHasMilk: false
    property real fMilkWeightG: 0
    property string fPitcherName: ""
    // The built-in "Heater off" entry, chosen deliberately: distinct from naming
    // no pitcher (silence), and the app resolves the two differently.
    property bool fHeaterOff: false
    property bool fWaitForShot: false
    property int fPitcherDurationSec: 0
    property int fPitcherFlow: 0
    property real fPitcherTemperatureC: 0
    property real fPitcherWeightG: 0
    property real fPitcherSecondsPerGram: 0
    property string _loadedSteamJson: ""
    property bool _steamChoiceEdited: false
    property bool _loadedSteamHasDetails: false
    property bool _steamRemoved: false
    // A clone is an editable copy of a saved recipe, not a shot prefill.
    readonly property bool _fromSavedRecipe: mode === "edit" || (prefill && prefill.clonedFromRecipeId > 0)
    readonly property bool legacySteamSettings: _fromSavedRecipe && !fHasMilk && !_steamRemoved
        && (fPitcherName !== "" || fHeaterOff || fMilkWeightG > 0
            || (!_steamChoiceEdited && _loadedSteamHasDetails))
    property bool fHasWater: false
    property string fVesselName: ""
    property int fVesselVolume: 0
    property string fWaterAmountMode: "fixed"
    property real fWaterRatio: 2.5
    readonly property real waterEspressoTargetG: {
        let bag = {}
        for (let i = 0; i < _bags.length; ++i)
            if (_bags[i].id === fBagId) bag = _bags[i]
        return RecipeContext.recipeYieldPreview({yieldMode: fYieldMode,
            yieldValue: fYieldMode === "ratio" ? (parseFloat(ratioField.text) || 0) : (parseFloat(yieldField.text) || 0),
            doseG: parseFloat(doseField.text) || 0}, bag, fProfileYieldG, resolveProfileObj() || {})
    }
    property string fVesselMode: "weight"
    property int fVesselFlowRate: 40
    property real fVesselTemperatureC: 0
    property string fWaterOrder: "after"
    property string _loadedWaterJson: ""
    property bool _waterChoiceEdited: false
    property bool _loadedWaterHasDetails: false
    property bool _waterRemoved: false
    readonly property bool legacyWaterSettings: _fromSavedRecipe && !fHasWater && !_waterRemoved
        && (fVesselName !== "" || (!_waterChoiceEdited && _loadedWaterHasDetails))
    readonly property bool showSavedGrind: activeTemplate.grind
        || (_fromSavedRecipe && (fGrind.trim() !== "" || fRpmPinned > 0))
    property string errorMessage: ""
    property string _autoName: ""

    // Lowercased non-archived recipe names, minus the one being edited. Feeds
    // suggestName()'s collision qualifier and the `nameInUse` save gate
    // (block-duplicate-active-names). Empty until onInventoryReady lands: both
    // then read as "no collision" and the storage guard refuses a real duplicate.
    property var _existingRecipeNames: []
    property string _promoteShotRequestId: ""
    property bool _promoteShotWaitingForHistory: false
    property string _latestShotRequestId: ""
    property var _latestShotQuery: ({})
    property bool _latestShotWaitingForHistory: false
    property string _latestGrindRequestId: ""
    property var _latestGrindQuery: ({})
    property bool _latestGrindWaitingForHistory: false
    property string _grindDefaultRequestId: ""
    property bool _grindDefaultWaiting: false
    property bool _grindUserEdited: false
    property string _grindDefaultContext: ""
    // The history reply, kept so a later grind suggestion can be weighed against it.
    property var _grindDefaultResult: ({})
    // "" = this bean's own shot with this profile; "ugs" = the grind suggestion;
    // "grinderProfile" = any bean's with this profile on this grinder; "grinder" =
    // the grinder's last grind.
    property string _grindDefaultSource: ""

    function requestPromotedShotWhenReady() {
        if (!_promoteShotWaitingForHistory || promoteShotId <= 0
            || !visible || !RecipeContext.historyReady)
            return
        _promoteShotWaitingForHistory = false
        _promoteShotRequestId = RecipeContext.newRequestId()
        RecipeContext.requestHistory(_promoteShotRequestId, "shot", { shotId: promoteShotId })
    }

    function retryDeferredHistoryReads() {
        if (!visible || !RecipeContext.historyReady)
            return
        requestPromotedShotWhenReady()
        if (_latestShotWaitingForHistory)
            requestLatestShotForSelection()
        if (_latestGrindWaitingForHistory)
            requestLatestGrindForSelection()
        if (_grindDefaultWaiting)
            requestRecipeGrindDefault()
    }

    onVisibleChanged: {
        if (visible) {
            retryDeferredHistoryReads()
            requestGrindHint()
        }
    }

    // Yield anchor (add-yield-ratio-anchor): "none" | "absolute" | "ratio". Only
    // the anchor is stored; the other field shows the derived value, dimmed.
    property string fYieldMode: "none"

    function syncDerivedYieldFields() {
        var d = parseFloat(doseField.text) || 0
        if (fYieldMode === "ratio") {
            let r = parseFloat(ratioField.text) || 0
            yieldField.text = (d > 0 && r > 0) ? (d * r).toFixed(1) : ""
        } else if (fYieldMode === "absolute") {
            let y = parseFloat(yieldField.text) || 0
            ratioField.text = (d > 0 && y > 0) ? (y / d).toFixed(1) : ""
        } else {
            // Unanchored: both empty unless one gets typed into.
        }
    }

    // A recipe's bean is its bag; fBeanBaseId/fRoaster/fCoffee only display it.
    readonly property bool hasBean: fBagId > 0
    // Edit mode only; empty when creating.
    property string _originalName: ""
    // Cause of the last refused save, from recipeUpdateFailed.
    property string _saveFailReason: ""
    // Snapshot the persisted editable fields before they seed the form. The
    // storage service compares this with the row inside the update transaction.
    property var _originalEditableSnapshot: ({})
    property bool _saveConflict: false

    // Re-saving the name a recipe already has is never a collision, or a recipe
    // already sharing a name could not be edited at all.
    readonly property bool nameInUse: {
        var n = recipeNameEditor.text.trim().toLowerCase()
        if (n.length === 0) return false
        if (n === _originalName.trim().toLowerCase()) return false
        return _existingRecipeNames.indexOf(n) >= 0
    }
    readonly property bool canSave: RecipeService.ready && !RecipeService.busy
        && (!fHasWater || fWaterAmountMode !== "ratio" || RecipeContext.waterAmountPreview(
            Object.assign({hasWater: true, vesselName: fVesselName}, recipeVesselSnapshot()), waterEspressoTargetG).valid)
        && !_saveConflict
        && RecipeService.isSaveValid(recipeNameEditor.text, fProfileTitle, buildHotWaterJson())
        && !nameInUse

    // The wizard state shaped like a stored recipe map, so the summary's
    // RecipeDrinkCard shows the card the management page will show after save.
    readonly property var previewMap: ({
        name: recipeNameEditor.text,
        drinkType: fDrinkType,
        profileTitle: fProfileTitle,
        bagId: fBagId,
        bag: fBagId > 0 ? { id: fBagId, beanBaseId: fBeanBaseId, roasterName: fRoaster, coffeeName: fCoffee }
                        : undefined,
        doseG: parseFloat(doseField.text) || 0,
        yieldValue: fYieldMode === "ratio"
            ? ((parseFloat(ratioField.text) || 0) > 0
               ? Math.max(minimumRatio, Math.min(maximumRatio, parseFloat(ratioField.text))) : 0)
            : (parseFloat(yieldField.text) || 0),
        yieldMode: (fYieldMode === "ratio" && (parseFloat(ratioField.text) || 0) > 0) ? "ratio"
                 : (fYieldMode === "absolute" && (parseFloat(yieldField.text) || 0) > 0) ? "absolute"
                 : "none",
        tempOffsetC: isTeaDrink
            ? (fProfileTempC > 0
                ? (fTeaTempC > 0 && Math.abs(fTeaTempC - fProfileTempC) > 0.05
                    ? fTeaTempC - fProfileTempC : 0)
                : fLoadedTempOffsetC)
            : (Math.abs(fTempDeltaC) > 0.05 ? fTempDeltaC : 0),
        grindPinned: showSavedGrind ? fGrind.trim() : "",
        steamJson: buildSteamJson(),
        hotWaterJson: buildHotWaterJson()
    })

    // Auto-suggested name "<Bean> <DrinkType> · <Profile>", applied only while the
    // field is empty or still holds the previous suggestion. SHORT type labels;
    // the type word is skipped when the bean already ends with it. The profile is
    // always included (#1548: one bean made many ways must stay distinguishable
    // and searchable by profile).
    function suggestName() {
        var bean = (fCoffee !== "" ? fCoffee : fRoaster).trim()
        var typeWord = fDrinkType !== "" ? DrinkType.shortLabel(fDrinkType) : ""
        var parts = []
        if (bean !== "") parts.push(bean)
        if (typeWord !== "") {
            let stutter = bean !== ""
                && bean.toLowerCase().endsWith(" " + typeWord.toLowerCase())
            if (bean.toLowerCase() === typeWord.toLowerCase())
                stutter = true
            if (!stutter) parts.push(typeWord)
        }
        var base = parts.join(" ")
        var profile = cleanProfileForName(fProfileTitle, typeWord)
        if (profile !== "")
            base = base === "" ? profile : (base + " · " + profile)

        if (base === "")
            return

        // On a collision (a name-string match only), qualify with the draft's
        // yield, else dose — never a bare counter. Inventory not loaded → `base`.
        var suggestion = base
        if (nameCollides(base)) {
            let yq = yieldQualifierText()
            let dq = doseQualifierText()
            if (yq !== "" && !nameCollides(base + " " + yq))
                suggestion = base + " " + yq
            else if (dq !== "" && !nameCollides(base + " " + dq))
                suggestion = base + " " + dq
            else if (yq !== "")
                suggestion = base + " " + yq
            else if (dq !== "")
                suggestion = base + " " + dq
        }

        if (suggestion === "" || (recipeNameEditor.text !== "" && recipeNameEditor.text !== _autoName))
            return
        recipeNameEditor.text = suggestion
        _autoName = suggestion
    }

    // Profile token for a suggested name: strip the D-Flow/ or A-Flow/ editor
    // prefix, then drop a trailing word that repeats the drink-type word.
    function cleanProfileForName(title, typeWord) {
        var p = (title || "").trim()
        if (p === "")
            return ""
        var lower = p.toLowerCase()
        if (lower.indexOf("d-flow/") === 0 || lower.indexOf("a-flow/") === 0)
            p = p.substring(p.indexOf("/") + 1).trim()
        if (typeWord && typeWord !== "") {
            let lp = p.toLowerCase(), lt = typeWord.toLowerCase()
            if (lp === lt)
                return ""
            if (lp.endsWith(" " + lt))
                p = p.substring(0, p.length - lt.length - 1).trim()
        }
        return p
    }

    function nameCollides(candidate) {
        var c = (candidate || "").trim().toLowerCase()
        if (c === "")
            return false
        for (let i = 0; i < _existingRecipeNames.length; ++i)
            if (_existingRecipeNames[i] === c)
                return true
        return false
    }

    // Collision qualifiers: ratio → "1:2.5", yield / dose → "40g" (".0" trimmed).
    function yieldQualifierText() {
        if (fYieldMode === "ratio") {
            let r = parseFloat(ratioField.text) || 0
            return r > 0 ? "1:" + trimNumForName(r) : ""
        }
        if (fYieldMode === "absolute") {
            let y = parseFloat(yieldField.text) || 0
            return y > 0 ? trimNumForName(y) + "g" : ""
        }
        return ""
    }
    function doseQualifierText() {
        var d = parseFloat(doseField.text) || 0
        return d > 0 ? trimNumForName(d) + "g" : ""
    }
    function trimNumForName(v) {
        return Number(v).toFixed(1).replace(/\.0$/, "")
    }


    Component.onCompleted: {
        if (mode === "edit" && editRecipeId > 0) {
            currentStep = "summary"
            _enteredAtSummary = true
            RecipeService.requestRecipe(editRecipeId)
        } else if (promoteShotId > 0) {
            currentStep = "summary"
            _enteredAtSummary = true
            _promoteShotWaitingForHistory = true
            requestPromotedShotWhenReady()
        } else if (prefill && Object.keys(prefill).length > 0) {
            currentStep = "summary"
            _enteredAtSummary = true
            applyRecipeMap(prefill)
            recipeNameEditor.focusInput()
            recipeNameEditor.selectAll()
            captureBaseline()
        } else {
            currentStep = "drink"
            captureBaseline()
        }
        // Every entry path needs the existing-name set: edit mode is exactly where
        // a rename collision happens. Issued last because runAsync uses a single
        // FIFO SerialDbWorker, and this full-table scan would delay the load above.
        RecipeService.requestInventory()
    }

    // --- state <-> JSON helpers -------------------------------------------

    function applyRecipeMap(r) {
        recipeNameEditor.text = r.name || ""
        // Only an edited recipe owns its name; a clone/promote is new, so any
        // collision there must block (block-duplicate-active-names).
        if (mode === "edit" && editRecipeId > 0)
            _originalName = recipeNameEditor.text
        fProfileTitle = r.profileTitle || ""
        fProfileJson = r.profileJson || ""
        fBagId = r.bagId || 0
        const bag = fBagId > 0 ? (r.bag || {}) : {}
        fBeanBaseId = bag.beanBaseId || ""
        fRoaster = bag.roasterName || ""
        fCoffee = bag.coffeeName || ""
        fEquipmentId = r.equipmentId || 0
        doseField.text = r.doseG > 0 ? Number(r.doseG).toFixed(1) : ""
        // The anchored field gets the stored value. A legacy prefill map still
        // carrying yieldG seeds an absolute.
        fYieldMode = ((r.yieldMode === "ratio" || r.yieldMode === "absolute")
                      && (r.yieldValue || 0) > 0) ? r.yieldMode
                   : ((r.yieldG || 0) > 0 ? "absolute" : "none")
        if (fYieldMode === "ratio") {
            ratioField.text = Number(r.yieldValue).toFixed(1)
            yieldField.text = ""
        } else if (fYieldMode === "absolute") {
            yieldField.text = Number((r.yieldValue || 0) > 0 ? r.yieldValue : r.yieldG).toFixed(1)
            ratioField.text = ""
        } else {
            yieldField.text = ""
            ratioField.text = ""
        }
        syncDerivedYieldFields()
        fLoadedTempOffsetC = r.tempOffsetC || 0
        refreshProfileTemp()
        // Loaded verbatim, never re-derived against the profile temp, so a profile
        // temperature edit cannot manufacture a phantom offset (recipe-relative-temp-offset).
        fTempDeltaC = r.tempOffsetC || 0
        // Tea edits an ABSOLUTE temperature but stores the offset. Edit/clone/promote
        // all load here (never via applyDetailsPrefill), so seed it or the save would
        // discard the stored temperature. Unresolvable profile → 0; the save path
        // then keeps fLoadedTempOffsetC.
        fTeaTempC = (r.drinkType && String(r.drinkType).indexOf("tea") === 0
                     && fProfileTempC > 0) ? fProfileTempC + (r.tempOffsetC || 0) : 0
        fGrind = r.grindPinned || ""
        fRpmPinned = r.rpmPinned || 0
        _grindUserEdited = true
        applySteamJson(r.steamJson || "")
        applyHotWaterJson(r.hotWaterJson || "")
        // Stored type, else derived from the blocks (legacy pre-migration-28 recipe).
        fDrinkType = r.drinkType || deriveDrinkType()
        // Loading an existing recipe counts as "already filled" — a later async
        // history reply must not overwrite the saved numbers.
        _detailsUserEdited = true
        _numbersSource = "saved"
        if (fEquipmentId > 0)
            EquipmentService.requestInventory()
        refreshBagDetails()
    }

    // QML-side mirror of Recipe::deriveDrinkType (blocks + the selected
    // profile's beverage_type, resolvable here because ProfileService is).
    function deriveDrinkType() {
        var bev = ""
        if (fProfileTitle !== "") {
            const info = ProfileService.profileCatalogInfoForTitle(fProfileTitle)
            bev = String(info.beverageType || "").toLowerCase()
        }
        if (fProfileTitle === "" && fHasWater) return "tea_hotwater"
        if (bev === "tea_portafilter") return "tea"
        if (fHasMilk && fHasWater) return "latte_hotwater"
        if (fHasMilk) return "latte"
        if (fHasWater) return fWaterOrder === "before" ? "long_black" : "americano"
        if (bev === "filter" || bev === "pourover") return "filter"
        return "espresso"
    }

    function applySteamJson(json) {
        _loadedSteamJson = json || ""
        _steamChoiceEdited = false; _loadedSteamHasDetails = false; _steamRemoved = false
        fHasMilk = false; fMilkWeightG = 0; fHeaterOff = false; fWaitForShot = false
        fPitcherName = ""; fPitcherDurationSec = 0; fPitcherFlow = 0; fPitcherTemperatureC = 0
        fPitcherWeightG = 0
        if (!json || json === "")
            return
        try {
            let s = JSON.parse(json)
            _loadedSteamHasDetails = Object.keys(s).some(function(k) { return k !== "hasMilk" })
            fHasMilk = !!s.hasMilk
            fMilkWeightG = s.milkWeightG || 0
            fHeaterOff = !!s.heaterOff
            fPitcherName = s.pitcherName || ""
            fWaitForShot = !fHeaterOff && fPitcherName !== "" && s.waitForShot === true
            fPitcherDurationSec = s.durationSec || 0
            fPitcherFlow = s.flow || 0
            fPitcherTemperatureC = s.temperatureC || 0
            fPitcherWeightG = s.pitcherWeightG || 0
            fPitcherSecondsPerGram = s.secondsPerGram || 0
        } catch (e) {
            WebDebugLogger.warn("Recipes", "RecipeWizardPage", ["RecipeWizard: bad steam JSON:", e].map(String).join(" "))
        }
    }

    function buildSteamJson() {
        // A new recipe must not inherit a shot's ambient pitcher when milk was
        // not included; existing recipes lack provenance, so edit keeps theirs.
        if (!fHasMilk && _steamRemoved)
            return ""
        if (_fromSavedRecipe && !fHasMilk && !_steamChoiceEdited)
            return _loadedSteamJson
        if (!fHasMilk && !legacySteamSettings)
            return ""
        if (!fHasMilk && fMilkWeightG <= 0 && fPitcherName === "" && !fHeaterOff)
            return ""
        var s = { hasMilk: fHasMilk }
        if (fMilkWeightG > 0) s.milkWeightG = fMilkWeightG
        // Mutually exclusive: the built-in entry carries no values, so writing
        // both would leave activation resolving two contradictory answers.
        if (fHeaterOff) {
            s.heaterOff = true
        } else if (fPitcherName !== "") {
            s.pitcherName = fPitcherName
            if (fWaitForShot) s.waitForShot = true
            s.durationSec = fPitcherDurationSec
            s.flow = fPitcherFlow
            s.temperatureC = fPitcherTemperatureC
            // Lets activation restore a deleted pitcher's empty weight, which milk capture needs.
            if (fPitcherWeightG > 0) s.pitcherWeightG = fPitcherWeightG
            if (fPitcherSecondsPerGram > 0) s.secondsPerGram = fPitcherSecondsPerGram
        }
        return JSON.stringify(s)
    }

    function applyHotWaterJson(json) {
        _loadedWaterJson = json || ""
        _waterChoiceEdited = false; _loadedWaterHasDetails = false; _waterRemoved = false
        fHasWater = false; fVesselName = ""; fVesselVolume = 0
        fVesselMode = "weight"; fVesselFlowRate = 40; fVesselTemperatureC = 0
        fWaterOrder = "after"
        fWaterAmountMode = "fixed"; fWaterRatio = 2.5
        if (!json || json === "")
            return
        try {
            let w = JSON.parse(json)
            _loadedWaterHasDetails = Object.keys(w).some(function(k) { return k !== "hasWater" })
            fHasWater = !!w.hasWater
            fVesselName = w.vesselName || ""
            fVesselVolume = w.volume || 0
            fWaterAmountMode = w.amountMode ?? ""
            fWaterRatio = Number(w.waterToEspressoRatio ?? 2.5)
            fVesselMode = w.mode || "weight"
            fVesselFlowRate = w.flowRate || 40
            fVesselTemperatureC = w.temperatureC || 0
            fWaterOrder = w.order === "before" ? "before" : "after"
        } catch (e) {
            WebDebugLogger.warn("Recipes", "RecipeWizardPage", ["RecipeWizard: bad hot water JSON:", e].map(String).join(" "))
        }
    }

    function buildHotWaterJson() {
        if (!fHasWater && _waterRemoved)
            return ""
        if (_fromSavedRecipe && !fHasWater && !_waterChoiceEdited)
            return _loadedWaterJson
        if (!fHasWater && !legacyWaterSettings)
            return ""
        var w = { hasWater: fHasWater, order: fWaterOrder }
        if (fVesselName !== "") {
            const vessel = recipeVesselSnapshot()
            w.vesselName = fVesselName
            w.amountMode = vessel.amountMode
            if (vessel.amountMode === "ratio") w.waterToEspressoRatio = vessel.waterToEspressoRatio
            else w.volume = vessel.volume
            w.mode = vessel.mode
            w.flowRate = vessel.flowRate
            w.temperatureC = vessel.temperatureC
        }
        return JSON.stringify(w)
    }

    // Promote fallback when the shot predates steam snapshots. Mirrors
    // currentSteamSpecJson().
    function currentSteamSnapshot() {
        var s = {}
        // "Heater off" is a PITCHER, snapshotted like any other. Resolved through
        // getSteamPitcherPreset so the sentinel and the display slot both answer.
        var current = SteamService.getSteamPitcherPreset(SteamService.state.selectedSteamPitcher)
        if (current && current.disabled === true) {
            s.heaterOff = true
        } else if (current && (current.name || "") !== "") {
            s.pitcherName = current.name
            s.durationSec = current.duration || 0
            s.flow = current.flow || 0
            s.temperatureC = current.temperature || 0
            if ((current.pitcherWeightG || 0) > 0)
                s.pitcherWeightG = current.pitcherWeightG
            if ((current.secondsPerGram || 0) > 0)
                s.secondsPerGram = current.secondsPerGram
        }
        if (SteamService.state.lastSteamMilkG > 0)
            s.milkWeightG = SteamService.state.lastSteamMilkG
        return Object.keys(s).length > 0 ? JSON.stringify(s) : ""
    }

    function prefillFromShot(shot) {
        // Route through `prefill` so save() picks up the provenance fields.
        prefill = ({
            name: "",
            profileTitle: shot.profileName || "",
            profileJson: shot.profileJson || "",
            // The shot's bag is the recipe's bean; a pre-bag shot gives none.
            // Its names show until the bag read fills the bag's own.
            bagId: shot.bagId > 0 ? shot.bagId : 0,
            bag: shot.bagId > 0 ? { roasterName: shot.beanBrand || "", coffeeName: shot.beanType || "" } : undefined,
            equipmentId: shot.equipmentId || 0,
            doseG: shot.doseWeightG || 0,
            // Copies the shot's recorded ANCHOR (add-yield-ratio-anchor); a legacy
            // shot promotes its target as absolute, never a ratio from target ÷ dose
            // (the dose is post-shot editable). Mirrors RecipePromotion::fieldsFromShotRecord.
            yieldValue: (shot.yieldMode === "ratio" || shot.yieldMode === "absolute")
                ? (shot.yieldAnchorValue || 0) : (shot.targetWeightG || 0),
            yieldMode: (shot.yieldMode === "ratio" || shot.yieldMode === "absolute")
                ? shot.yieldMode : ((shot.targetWeightG || 0) > 0 ? "absolute" : "none"),
            // The shot's override is a frozen ABSOLUTE, converted to an offset below
            // once applyRecipeMap has resolved the profile temperature.
            tempOffsetC: 0,
            // The shot's own recorded grind is the recipe's default.
            grindPinned: shot.grinderSetting || "",
            rpmPinned: shot.rpm || 0,
            steamJson: shot.steamJson && shot.steamJson !== "" ? shot.steamJson
                                                               : currentSteamSnapshot(),
            hotWaterJson: shot.hotWaterJson || "",
            createdFromShotId: promoteShotId
        })
        applyRecipeMap(prefill)
        // Offset = the shot's absolute override − the SHOT's profile snapshot
        // temperature, which the override was relative to (recipe-relative-temp-offset).
        // Same anchor as RecipePromotion::fieldsFromShotRecord; the installed
        // profile's temperature is only the fallback for a snapshot-less shot.
        if ((shot.temperatureOverrideC || 0) > 0) {
            let promoteAnchor = 0
            if (shot.profileJson && String(shot.profileJson).length > 0) {
                try {
                    promoteAnchor = Number(JSON.parse(shot.profileJson).espresso_temperature) || 0
                } catch (e) {
                    WebDebugLogger.warn("Recipes", "RecipeWizardPage", ["RecipeWizard: shot profile snapshot JSON unparsable:", e].map(String).join(" "))
                }
            }
            if (promoteAnchor <= 0)
                promoteAnchor = fProfileTempC
            if (promoteAnchor > 0) {
                let promoteOffset = shot.temperatureOverrideC - promoteAnchor
                if (Math.abs(promoteOffset) < 0.05)
                    promoteOffset = 0
                if (isTeaDrink)
                    fTeaTempC = shot.temperatureOverrideC
                else
                    fTempDeltaC = promoteOffset
            }
        }
        var bean = BagName.shotFullName(shot)
        recipeNameEditor.text = bean !== "" ? bean : (shot.profileName || "")
        recipeNameEditor.selectAll()
        captureBaseline()
    }

    // Target yield for the summary hero's plan line.
    property real fProfileYieldG: 0
    // The selected profile's frame temperatures: the hero renders ITS profile's
    // temps, never the loaded one (recipe-relative-temp-offset).
    property var fProfileStepTemps: []
    function refreshProfileTemp() {
        fProfileTempC = 0
        fProfileYieldG = 0
        fProfileStepTemps = []
        if (fProfileTitle === "")
            return
        var d = ProfileService.profileSummaryForTitle(fProfileTitle)
        if ((!d || Object.keys(d).length === 0) && fProfileJson !== "") {
            // Embedded fallback for a renamed/uninstalled profile, the same ladder
            // the recipe cards use.
            try { d = JSON.parse(fProfileJson) } catch (e) {
                WebDebugLogger.warn("Recipes", "RecipeWizardPage", ["RecipeWizard: embedded profile JSON unparsable:", e].map(String).join(" "))
                d = null
            }
        }
        if (!d)
            return
        fProfileTempC = Number(d.baseTempC !== undefined ? d.baseTempC : d.espresso_temperature) || 0
        fProfileYieldG = Number(d.yieldG !== undefined ? d.yieldG : d.target_weight) || 0
        var temps = []
        if (d.stepTempsC && d.stepTempsC.length > 0)
            temps = d.stepTempsC.slice()
        else {
            let steps = d.steps || []
            for (let i = 0; i < steps.length; ++i) {
                let stTemp = steps[i] ? Number(steps[i].temperature) : 0
                if (stTemp > 0)
                    temps.push(stTemp)
            }
        }
        // Never empty for a resolved profile with no per-step temps, or the hero
        // renders the loaded profile instead (see RecipesPage.refreshProfileNumbers).
        fProfileStepTemps = temps.length > 0 ? temps : (fProfileTempC > 0 ? [fProfileTempC] : [])
    }

    // Re-resolve the linked bag's roast level and tea blob, for edit/clone loads
    // where the bag map isn't in hand.
    function refreshBagDetails() {
        if (!hasBean)
            return
        BagService.requestInventory()
        BagService.requestBag(fBagId)  // a finished bag is not in the inventory
    }

    // The exact map save() persists (plus a create-only requestToken), and the
    // dirty check's basis: "unsaved changes" means save() would store something new.
    function buildSaveMap() {
        var map = {
            name: recipeNameEditor.text.trim(),
            drinkType: fDrinkType !== "" ? fDrinkType : deriveDrinkType(),
            profileTitle: fProfileTitle,
            profileJson: fProfileJson,
            bagId: fBagId,
            equipmentId: fEquipmentId,
            doseG: parseFloat(doseField.text) || 0,
            // Ratio clamps to the host's min/max so the stored spec never
            // disagrees with what activation arms.
            yieldValue: fYieldMode === "ratio"
                ? ((parseFloat(ratioField.text) || 0) > 0
                   ? Math.max(minimumRatio, Math.min(maximumRatio, parseFloat(ratioField.text))) : 0)
                : (parseFloat(yieldField.text) || 0),
            yieldMode: (fYieldMode === "ratio" && (parseFloat(ratioField.text) || 0) > 0) ? "ratio"
                     : (fYieldMode === "absolute" && (parseFloat(yieldField.text) || 0) > 0) ? "absolute"
                     : "none",
            // The offset IS the stored value (recipe-relative-temp-offset); 0 = the
            // profile's own temperature. Tea edits the absolute (fTeaTempC) and converts
            // here; an unresolvable profile keeps the loaded offset, which the absolute
            // UI could never display.
            tempOffsetC: isTeaDrink
                ? (fProfileTempC > 0
                    ? (fTeaTempC > 0 && Math.abs(fTeaTempC - fProfileTempC) > 0.05
                        ? fTeaTempC - fProfileTempC : 0)
                    : fLoadedTempOffsetC)
                : (Math.abs(fTempDeltaC) > 0.05 ? fTempDeltaC : 0),
            // Grind lives on the recipe (fix-recipe-grind-integrity). Tea gets no
            // grind by default; an existing saved value stays until cleared.
            grindPinned: showSavedGrind ? fGrind.trim() : "",
            rpmPinned: showSavedGrind ? fRpmPinned : 0,
            steamJson: buildSteamJson(),
            hotWaterJson: buildHotWaterJson()
        }
        if (prefill && prefill.createdFromShotId)
            map.createdFromShotId = prefill.createdFromShotId
        if (prefill && prefill.clonedFromRecipeId)
            map.clonedFromRecipeId = prefill.clonedFromRecipeId
        return map
    }

    function save() {
        // Re-entry guard: a second tap mid-request would submit twice, and in
        // create mode the token guard would silently discard the first reply.
        if (_submitting || !RecipeService.ready || RecipeService.busy || _saveConflict)
            return
        Keyboard.commit()  // IME: flush the in-progress word first
        errorMessage = ""
        var name = recipeNameEditor.text.trim()
        if (name === "") {
            errorMessage = TranslationManager.translate("recipes.wizard.errorNoName", "A recipe needs a name")
            return
        }
        if (!RecipeService.isSaveValid(name, fProfileTitle, buildHotWaterJson())) {
            errorMessage = TranslationManager.translate("recipes.wizard.errorNoProfile",
                "A recipe needs a profile (unless it is a hot-water drink)")
            return
        }
        var map = buildSaveMap()
        _submitting = true
        _saveFailReason = ""   // never inherit a previous attempt's cause
        if (mode === "edit" && editRecipeId > 0) {
            RecipeService.requestUpdateRecipe(editRecipeId, map, _originalEditableSnapshot)
        } else {
            // recipeCreated is a broadcast (MCP/web creates race this one): the
            // handler pops only on OUR token.
            _createToken = "wizard-" + Date.now() + "-" + Math.floor(Math.random() * 1e9)
            map.requestToken = _createToken
            RecipeService.requestCreateRecipe(map)
        }
    }
    property string _createToken: ""

    // --- unsaved-changes guard ----------------------------------------------
    // Snapshot of buildSaveMap() once the entry state is fully in hand; "dirty"
    // compares against it, covering every field without per-control bookkeeping.
    property string _baselineJson: ""
    function captureBaseline() {
        _baselineJson = JSON.stringify(buildSaveMap())
    }
    function hasUnsavedChanges() {
        // No baseline yet (load in flight): anything typed now would be
        // overwritten by applyRecipeMap anyway, so never block the exit.
        if (_baselineJson === "")
            return false
        Keyboard.commit()  // IME: flush the in-progress word first
        return JSON.stringify(buildSaveMap()) !== _baselineJson
    }
    // Browser beforeunload must observe the same draft comparison without
    // committing an IME composition as the interactive leave guard does.
    readonly property bool browserHasUnsavedChanges: _baselineJson !== ""
        && JSON.stringify(buildSaveMap()) !== _baselineJson

    // Every cancel/back path funnels here (save-success pops and the deleted-recipe
    // bail deliberately do not). Early creation-walk steps exit silently unless
    // something saveable exists; from details/summary any unsaved change prompts,
    // even an unsaveable one: Discard plus a disabled Save beats a silent discard.
    function requestExit() {
        var earlyWalk = !_enteredAtSummary
            && currentStep !== "summary" && currentStep !== "details"
        if (hasUnsavedChanges() && (canSave || !earlyWalk))
            exitDialog.open()
        else
            AppShell.backRequested()
    }

    // The error label exists only on the summary and details steps, but the exit
    // dialog's Save can fire from a walk step: land on the summary so it is seen.
    function showSaveError() {
        if (currentStep !== "summary" && currentStep !== "details") {
            _fromSummary = false
            _enterStep("summary")
        }
    }

    // --- wizard step actions -----------------------------------------------

    // Inclusion controls serialization, not the draft: toggling a block back
    // on restores the user's pitcher, milk amount, vessel and water settings.
    function setMilkIncluded(included) {
        _steamChoiceEdited = true
        _steamRemoved = !included
        fHasMilk = included
    }

    function setWaterIncluded(included) {
        _waterChoiceEdited = true
        _waterRemoved = !included
        fHasWater = included
    }

    function selectDrinkType(type) {
        var was = fDrinkType
        if (type === "tea_hotwater" && fWaterAmountMode === "ratio") {
            const preview = RecipeContext.waterAmountPreview(
                Object.assign({hasWater: true}, recipeVesselSnapshot()), waterEspressoTargetG)
            fVesselVolume = preview.valid ? preview.amountG : 100
            fWaterAmountMode = "fixed"
            fVesselMode = "weight"
        }
        fDrinkType = type
        var t = templates[type]
        // Only on an actual change: revisiting from the summary must not
        // clobber tuned blocks.
        if (was !== type) {
            if (fHasMilk !== (t.milk === true)) {
                setMilkIncluded(t.milk === true)
            }
            if (fHasWater !== (t.water === true)) {
                setWaterIncluded(t.water === true)
            }
            if (t.water === true) {
                fWaterOrder = t.waterOrder || "after"
            }
            // Crossing the coffee/tea boundary invalidates the bag choice.
            if (was !== "" && (templates[was] || {}).bagKind !== t.bagKind) {
                fBagId = 0; fBeanBaseId = ""; fRoaster = ""; fCoffee = ""; fBagBlob = ""
                _grindDefaultRequestId = ""
                _grindDefaultWaiting = false
                _grindDefaultContext = ""
                _grindDefaultSource = ""
                _grindDefaultResult = ({})
                if (!_grindUserEdited) { fGrind = ""; fRpmPinned = 0 }
                requestGrindHint()
            }
            // Hot-water tea has no profile; other switches keep it (the profile
            // step re-checks it against the new filter set).
            if (type === "tea_hotwater")
                { fProfileTitle = ""; fProfileJson = ""; fProfileTempC = 0; fProfileYieldG = 0; fProfileStepTemps = [] }
            // Per-drink-type equipment default (last recipe of this type).
            RecipeService.requestLastEquipmentForDrinkType(type)
        }
        suggestName()
        stepDone("bean")
    }

    function selectBean(bag) {
        _grindDefaultRequestId = ""
        _grindDefaultWaiting = false
        _grindDefaultContext = ""
        _grindDefaultSource = ""
        if (!_grindUserEdited) {
            fGrind = ""
            fRpmPinned = 0
        }
        if (!bag) {
            fBagId = 0
            fBeanBaseId = ""; fRoaster = ""; fCoffee = ""; fBagBlob = ""
            _selectedBagRoastLevel = ""; _selectedBagRoastDate = ""
        } else {
            // The tile IS the bag: link exactly this one, no identity resolution.
            fBagId = bag.id || 0
            fBeanBaseId = bag.beanBaseId || ""
            fRoaster = bag.roasterName || ""
            fCoffee = bag.coffeeName || ""
            fBagBlob = bag.beanBaseData || ""
            _selectedBagRoastLevel = bag.roastLevel || ""
            _selectedBagRoastDate = bag.roastDate || ""
            suggestName()
        }
        requestRecipeGrindDefault()
        stepDone(isHotWaterTea ? "details" : "profile")
        if (currentStep === "details")
            applyDetailsPrefill()
        else if (currentStep === "summary")
            requestGrindHint()
    }

    function selectProfile(entry) {
        fProfileTitle = entry.title
        fProfileJson = ""  // installed profile: resolve by title
        if (fDrinkType === "tea_hotwater")
            fDrinkType = "tea"
        var detail = ProfileService.profileSummaryForTitle(entry.title)
        const recommendedDose = Number(detail.recommendedDose) || 0
        const targetWeight = Number(detail.yieldG) || 0
        if ((recommendedDose > 0 && doseField.text === "")
            || (targetWeight > 0 && yieldField.text === ""))
            _numbersSource = "profile"
        if (recommendedDose > 0 && doseField.text === "") {
            doseField.text = recommendedDose.toFixed(1)
            syncDerivedYieldFields()
        }
        if (targetWeight > 0 && yieldField.text === "" && fYieldMode === "none") {
            yieldField.text = targetWeight.toFixed(1)
            fYieldMode = "absolute"
            syncDerivedYieldFields()
        }
        fProfileTempC = Number(detail.baseTempC) || 0
        fProfileYieldG = targetWeight
        var pickedTemps = []
        if (detail.stepTempsC && detail.stepTempsC.length > 0)
            pickedTemps = detail.stepTempsC.slice()
        else {
            let pickedSteps = detail.steps || []
            for (let psi = 0; psi < pickedSteps.length; ++psi) {
                let psTemp = pickedSteps[psi] ? Number(pickedSteps[psi].temperature) : 0
                if (psTemp > 0)
                    pickedTemps.push(psTemp)
            }
        }
        // Same non-empty fallback as refreshProfileTemp().
        fProfileStepTemps = pickedTemps.length > 0 ? pickedTemps : (fProfileTempC > 0 ? [fProfileTempC] : [])
        // Tea temp is left to applyDetailsPrefill: pre-seeding it here would keep
        // that chain's `fTeaTempC <= 0` gate shut.
        suggestName()
        refreshGrindDefault()
        stepDone("details")
        applyDetailsPrefill()
    }

    function selectJustHotWater() {
        fDrinkType = "tea_hotwater"
        fProfileTitle = ""; fProfileJson = ""; fProfileTempC = 0; fProfileYieldG = 0
        setWaterIncluded(true)
        fWaterOrder = "after"
        suggestName()
        stepDone("details")
        applyDetailsPrefill()
    }

    // `pkg` is a flattened package map, or { isNone: true } / null to clear.
    function selectEquipment(pkg) {
        _equipmentChoiceMade = true
        if (!pkg || pkg.isNone) {
            fEquipmentId = 0
            fEquipmentName = ""
            fEquipmentGrinderBrand = ""; fEquipmentGrinderModel = ""
            _selectedPackage = ({})
            requestGrindHint()
            refreshGrindDefault()
            return
        }
        fEquipmentId = pkg.id
        fEquipmentName = equipmentName(pkg)
        fEquipmentGrinderBrand = pkg.grinderBrand || ""
        fEquipmentGrinderModel = pkg.grinderModel || ""
        _selectedPackage = pkg
        requestGrindHint()
        refreshGrindDefault()
    }

    // Scoped to the selected package (0 = unscoped); cleared first so a stale hint
    // never lingers while the reply is in flight. The number beside it follows
    // _grindSuggestionRequest.
    function requestGrindHint() {
        grindHint = ""
        requestLatestGrindForSelection()
    }

    // The currently-linked package is always kept, even if retired, so the
    // selection stays visible.
    function equipmentTileModel() {
        var arr = [{ isNone: true }]
        for (let i = 0; i < _packages.length; ++i) {
            let p = _packages[i]
            if (p.inInventory !== false || p.id === fEquipmentId)
                arr.push(p)
        }
        return arr
    }

    // Snapshots the preset onto the recipe BY VALUE, never a preset index.
    function selectPitcher(preset) {
        _steamChoiceEdited = true
        if (preset.disabled === true) {
            fHeaterOff = true
            fWaitForShot = false
            fPitcherName = ""; fPitcherDurationSec = 0
            fPitcherFlow = 0; fPitcherTemperatureC = 0; fPitcherWeightG = 0
            fPitcherSecondsPerGram = 0
            return
        }
        fHeaterOff = false
        fPitcherName = preset.name || ""
        fPitcherDurationSec = preset.duration || 0
        fPitcherFlow = preset.flow || 0
        fPitcherTemperatureC = preset.temperature || 0
        fPitcherWeightG = preset.pitcherWeightG || 0
        fPitcherSecondsPerGram = preset.secondsPerGram || 0
    }

    // The built-in entry carries no stored name, so the view translates it, as
    // the Steam page does.
    function pitcherTileTitle(preset) {
        return SteamLabels.pitcherName(preset)
    }

    // Includes the recipe's OWN pitcher when its preset has since been disabled,
    // renamed or deleted (same rule as vesselTileModel() and equipmentTileModel()):
    // the recipe's by-value snapshot still names it.
    function pitcherTileModel() {
        var arr = []
        var presets = SteamService.state.steamPitcherPresets
        var found = false
        // Every entry, including the built-in "Heater off": a drink may steam nothing.
        for (let i = 0; i < presets.length; ++i) {
            arr.push(presets[i])
            if (RecipeContext.presetNamed(presets[i], fPitcherName))
                found = true
        }
        if (!found && fPitcherName !== "") {
            arr.push({ name: fPitcherName, duration: fPitcherDurationSec,
                       flow: fPitcherFlow, temperature: fPitcherTemperatureC,
                       pitcherWeightG: fPitcherWeightG,
                       secondsPerGram: fPitcherSecondsPerGram })
        }
        return arr
    }

    // Compact "45s · 62°C" metadata line for a pitcher preset tile.
    function pitcherTileMeta(preset) {
        var parts = []
        if ((preset.duration || 0) > 0)
            parts.push(preset.duration + "s")
        if ((preset.temperature || 0) > 0)
            parts.push(Theme.formatTemperature(preset.temperature, 0))
        return parts.join(" · ")
    }

    // BY VALUE, never a preset index: presets can be renamed, reordered or
    // deleted after save, and an index would silently point at another vessel.
    function recipeVesselSnapshot() {
        const vessel = {name: fVesselName, vesselName: fVesselName, mode: fVesselMode,
            flowRate: fVesselFlowRate, temperatureC: fVesselTemperatureC}
        if (fWaterAmountMode !== "") vessel.amountMode = fWaterAmountMode
        if (fWaterAmountMode === "ratio") vessel.waterToEspressoRatio = fWaterRatio
        else vessel.volume = fVesselVolume
        const presets = RecipeContext.preferences.waterVesselPresets || []
        const index = RecipeContext.presetIndex(presets, fVesselName)
        const result = RecipeContext.waterVesselSnapshot(vessel, index >= 0 ? presets[index] : {})
        if (result.amountMode === undefined && result.volume > 0) result.amountMode = "fixed"
        result.temperature = result.temperatureC
        return result
    }

    function editRecipeVessel(addNew) {
        const index = addNew ? -1
            : RecipeContext.presetIndex(RecipeContext.preferences.waterVesselPresets || [], fVesselName)
        const vessel = addNew ? {} : recipeVesselSnapshot()
        if (!addNew && vessel.amountMode === undefined) vessel.amountMode = "fixed"
        recipeVesselEditor.openFor(vessel, index)
    }

    function selectVessel(preset) {
        _waterChoiceEdited = true
        fVesselName = preset.name || ""
        fVesselVolume = preset.volume || 0
        fWaterAmountMode = preset.amountMode || "fixed"
        fWaterRatio = Number(preset.waterToEspressoRatio ?? 2.5)
        fVesselMode = preset.mode || "weight"
        // `!== undefined`, not `|| 40`: a preset really set to 0 must survive
        // (the same idiom as HotWaterPage).
        fVesselFlowRate = preset.flowRate !== undefined ? preset.flowRate : 40
        fVesselTemperatureC = preset.temperatureC ?? preset.temperature ?? 0
    }

    // Americano and long black differ only in water order, so flipping the order
    // flips the type, or the recipe saves as "Americano" while
    // DrinkType.fromRecipe() reads its blocks as a long black.
    function setWaterOrder(order) {
        _waterChoiceEdited = true
        fWaterOrder = order
        if (fDrinkType === "americano" || fDrinkType === "long_black")
            fDrinkType = order === "before" ? "long_black" : "americano"
    }

    // Includes the recipe's OWN vessel when its preset has since been renamed or
    // deleted, so the window still shows what the recipe holds (as
    // equipmentTileModel() keeps a retired package).
    function vesselTileModel() {
        var presets = RecipeContext.preferences.waterVesselPresets || []
        var arr = []
        var found = false
        for (let i = 0; i < presets.length; ++i) {
            const chosen = RecipeContext.presetNamed(presets[i], fVesselName)
            arr.push(chosen ? recipeVesselSnapshot() : presets[i])
            found = found || chosen
        }
        if (!found && fVesselName !== "") {
            arr.push(recipeVesselSnapshot())
        }
        return arr
    }

    // Bands sit around the seeded presets, "Cup" at 200 and "Mug" at 350
    // (settings_brew.cpp), so the artwork agrees with the name on a fresh install.
    // Volume and weight share the numbers (water is ~1 g/ml). No usable volume →
    // NO icon: a mug on a 0-volume preset would hide the problem.
    function vesselTileIcon(preset) {
        var v = preset.amountMode === "ratio"
            ? RecipeContext.waterAmountPreview(Object.assign({hasWater: true, vesselName: preset.name}, preset), waterEspressoTargetG).amountG
            : (preset.volume || 0)
        if (v <= 0) return ""
        if (v <= 250) return "qrc:/icons/cup.svg"
        if (v <= 400) return "qrc:/icons/mug.svg"
        return "qrc:/icons/glass-full.svg"
    }

    // Amount in the preset's OWN mode (ml or g) plus temperature, e.g.
    // "200g · 96°C" — never name-only, since two vessels can share a name.
    function vesselTileMeta(preset) {
        var parts = []
        if (preset.amountMode === "ratio") {
            const preview = RecipeContext.waterAmountPreview(Object.assign({hasWater: true, vesselName: preset.name}, preset), waterEspressoTargetG)
            parts.push(Number(preset.waterToEspressoRatio).toFixed(1) + "×")
            if (preview.valid) parts.push(preview.amountG + "g")
        }
        if ((preset.volume || 0) > 0)
            parts.push(preset.volume + (preset.mode === "volume" ? "ml" : "g"))
        if ((preset.temperature || 0) > 0)
            parts.push(Theme.formatTemperature(preset.temperature, 0))
        return parts.join(" · ")
    }

    // --- details prefill (history → tea bag data → profile defaults) -------

    // Absolute tea temperature (vendor numbers are steeping temps; the tea
    // details step edits the absolute rather than an offset).
    property real fTeaTempC: 0
    property var _teaBrewing: ({})
    // The latest grind for this bean (or similar-roast beans), plus a UGS
    // DIRECTION when dialed for another profile. Numbers come only via grindSuggestion.
    property string grindHint: ""
    // A number for the picked profile on this bag replaces the direction-only
    // hint, worded like the Genius Grind popup.
    readonly property GrindSuggestionRequest _grindSuggestionRequest: GrindSuggestionRequest {
        active: wizardPage.visible && wizardPage.activeTemplate.grind === true && wizardPage.hasBean
        packageId: wizardPage.fEquipmentId
        roaster: wizardPage.fRoaster
        coffee: wizardPage.fCoffee
        roastDate: wizardPage._selectedBagRoastDate
        profileTitle: wizardPage.fProfileTitle
    }
    readonly property var grindSuggestion: _grindSuggestionRequest.suggestion
    readonly property bool _hasGrindSuggestion: (grindSuggestion.setting || "") !== ""
    readonly property string grindSuggestionText: {
        if (!_hasGrindSuggestion) return ""
        const g = grindSuggestion
        const when = DateUtils.shotTimeLabel(Number(g.startTimestamp || 0), Qt.locale(),
                                             Settings.app.use12HourTime)
        return TranslationManager.translate("recipes.wizard.grindSuggestion.lead", "Suggested starting grind for %1: %2.")
                   .arg(fProfileTitle).arg(g.setting)
               + " " + GrindSuggestionText.sourceLine(g, fProfileTitle, when, TranslationManager.translate)
    }
    // Set once the user types in a details field (or a recipe loads). Profile/bag
    // seeds fill synchronously; the async shot-history reply OVERWRITES them
    // (design D6: history that worked wins) only while this is false.
    property bool _detailsUserEdited: false

    // Shown to the user: "history" | "profile" | "teabag" | "saved" | "" (nothing seeded).
    property string _numbersSource: ""
    readonly property string numbersHint: {
        var origin = ""
        switch (_numbersSource) {
        case "history":
            origin = TranslationManager.translate("recipes.wizard.numbers.fromHistory",
                "Prefilled from your last shot with these beans and this profile — the numbers that worked.")
            break
        case "profile":
            origin = TranslationManager.translate("recipes.wizard.numbers.fromProfile",
                "Prefilled with the profile's own recommended numbers.")
            break
        case "teabag":
            origin = TranslationManager.translate("recipes.wizard.numbers.fromTeaBag",
                "Prefilled from the tea's brewing instructions.")
            break
        case "saved":
            origin = TranslationManager.translate("recipes.wizard.numbers.saved",
                "The recipe's saved numbers.")
            break
        }
        var why = isTeaDrink
            ? TranslationManager.translate("recipes.wizard.numbers.whyTea",
                "Adjust the leaf amount and steeping temperature to taste.")
            : TranslationManager.translate("recipes.wizard.numbers.why",
                "Change them to make this drink your own — the temp offset shifts the "
                + "profile's brew temperature (0° = as the profile was designed).")
        return origin === "" ? why : origin + " " + why
    }

    // --- summary-card value builders (enrich-recipe-editor-cards) -----------
    // Each card reads out what editing THAT card changes, and no value repeats:
    // recipe-overridden numbers on Details, profile shape on Profile, bag on
    // Bean, package (minus the recipe-owned grind/rpm) on Equipment.

    // The EFFECTIVE brew temperature (the hero's plan-line number), never a signed
    // offset. One value, not the per-frame "84 · 94°C" form, which would collide
    // with the details card's " · " joins. "" when unset or unresolvable.
    function summaryEffectiveTempStr() {
        if (isHotWaterTea)
            return fVesselTemperatureC > 0 ? Theme.formatTemperature(fVesselTemperatureC, 0) : ""
        if (isTeaDrink)
            return fTeaTempC > 0 ? Theme.formatTemperature(fTeaTempC, 0) : ""
        if (fProfileTempC > 0)
            return Theme.formatTemperature(fProfileTempC + fTempDeltaC, 0)
        return ""
    }

    function summaryDetailsValue() {
        var parts = []
        var dose = parseFloat(doseField.text) || 0
        var yieldG = parseFloat(yieldField.text) || 0
        var ratioV = parseFloat(ratioField.text) || 0
        if (isHotWaterTea) {
            if (fWaterAmountMode === "ratio") parts.push(vesselTileMeta(recipeVesselSnapshot()))
            else if (fVesselVolume > 0)
                parts.push(fVesselVolume + (fVesselMode === "volume" ? "ml" : "g"))
        } else if (fYieldMode === "ratio" && ratioV > 0) {
            parts.push(dose > 0
                ? dose.toFixed(1) + "g → " + (dose * ratioV).toFixed(1) + "g (1:" + ratioV.toFixed(1) + ")"
                : "1:" + ratioV.toFixed(1))
        } else if (dose > 0 && yieldG > 0) {
            parts.push(dose.toFixed(1) + "g → " + yieldG.toFixed(1) + "g")
        } else if (dose > 0) {
            parts.push(dose.toFixed(1) + "g")
        } else if (yieldG > 0) {
            parts.push(TranslationManager.translate("recipes.wizard.summary.yield", "yield %1g").arg(yieldG.toFixed(1)))
        }
        var tempStr = summaryEffectiveTempStr()
        if (tempStr !== "")
            parts.push(tempStr)
        if (showSavedGrind) {
            let g = fGrind.trim()
            if (g !== "")
                parts.push(TranslationManager.translate("recipes.wizard.summary.grind", "grind %1").arg(g))
            if (fRpmPinned > 0)
                parts.push(TranslationManager.translate("equipment.card.lastRpm", "%1 rpm").arg(fRpmPinned))
        }
        return parts.length > 0 ? parts.join(" · ") : "—"
    }

    // The photo is the card's BeanThumbnail, rendered separately.
    function summaryBeanValue() {
        var name = (fCoffee !== "" ? fCoffee : fRoaster)
        var detail = []
        if (fCoffee !== "" && fRoaster !== "")
            detail.push(fRoaster)
        if (_selectedBagRoastLevel !== "")
            detail.push(_selectedBagRoastLevel)
        var age = bagRoastAgeLine()
        if (age !== "")
            detail.push(age)
        return detail.length > 0 ? name + "\n" + detail.join(" · ") : name
    }

    // Mirrors the bean step's per-tile roastAgeLine, from the selected-bag state.
    function bagRoastAgeLine() {
        var date = String(_selectedBagRoastDate || "")
        if (date === "")
            return ""
        var parsed = Date.fromLocaleString(Qt.locale("C"), date, "yyyy-MM-dd")
        if (isNaN(parsed.getTime()))
            return date
        var days = Math.floor((Date.now() - parsed.getTime()) / 86400000)
        return days >= 0 ? date + " · " + days + "d" : date
    }

    // For the Bean card's BeanThumbnail (the bean-image cache key follows the bag).
    function bagImageLink() {
        if (fBagBlob === "")
            return ""
        try { return JSON.parse(fBagBlob).link || "" }
        catch (e) { WebDebugLogger.warn("Recipes", "RecipeWizardPage", ["RecipeWizard: bad bag blob JSON:", e].map(String).join(" ")); return "" }
    }

    // What PICKING A PROFILE brings: name, editor/type, notable beverage type and
    // shape, EXCLUDING the Details-owned temp/dose/yield/grind.
    function summaryProfileValue() {
        if (fProfileTitle === "")
            return "—"
        var info = ProfileService.profileCatalogInfoForTitle(fProfileTitle)
        var parts = [fProfileTitle]
        var meta = []
        var et = profileEditorLabel(info ? (info.editorType || "") : "")
        if (et !== "")
            meta.push(et)
        var bev = profileBeverageLabel(info ? (info.beverageType || "") : "")
        if (bev !== "")
            meta.push(bev)
        if (meta.length > 0)
            parts.push(meta.join(" · "))
        var shape = summaryProfileShape()
        if (shape !== "")
            parts.push(shape)
        return parts.join("\n")
    }

    // D-Flow/A-Flow are proper nouns; the rest are localized.
    function profileEditorLabel(code) {
        switch (code) {
        case "dflow": return "D-Flow"
        case "aflow": return "A-Flow"
        case "pressure": return TranslationManager.translate("recipes.wizard.profileType.pressure", "Pressure profile")
        case "flow": return TranslationManager.translate("recipes.wizard.profileType.flow", "Flow profile")
        case "advanced": return TranslationManager.translate("recipes.wizard.profileType.advanced", "Advanced profile")
        }
        return ""
    }

    // Only NOTABLE beverage types earn a line — espresso is the default and is
    // already conveyed by the drink card, so it (and empty) render nothing.
    function profileBeverageLabel(bev) {
        switch (String(bev).toLowerCase()) {
        case "filter": return TranslationManager.translate("recipes.wizard.profileBeverage.filter", "Filter")
        case "pourover": return TranslationManager.translate("recipes.wizard.profileBeverage.pourover", "Pour-over")
        case "tea_portafilter": return TranslationManager.translate("recipes.wizard.profileBeverage.tea", "Tea")
        }
        return ""
    }

    // Installed by title, else the embedded JSON: the refreshProfileTemp ladder.
    function resolveProfileObj() {
        if (fProfileTitle === "")
            return null
        var summary = ProfileService.profileSummaryForTitle(fProfileTitle)
        if (summary && Object.keys(summary).length > 0)
            return summary
        if (fProfileJson !== "") {
            try { return JSON.parse(fProfileJson) }
            catch (e) { WebDebugLogger.warn("Recipes", "RecipeWizardPage", ["RecipeWizard: embedded profile JSON unparsable:", e].map(String).join(" ")); return null }
        }
        return null
    }

    function summaryProfileShape() {
        var d = resolveProfileObj()
        if (!d)
            return ""
        const frameCount = Number(d.stepCount) || (d.steps ? d.steps.length : 0)
        if (frameCount === 0)
            return ""
        const maxP = Number(d.maximumPressure) || 0
        const maxF = Number(d.maximumFlow) || 0
        var bits = [TranslationManager.translate("recipes.wizard.profileShape.frames", "%1 frames").arg(frameCount)]
        if (maxP > 0)
            bits.push(TranslationManager.translate("recipes.wizard.profileShape.peakPressure", "peak %1 bar").arg(maxP.toFixed(1)))
        if (maxF > 0)
            bits.push(TranslationManager.translate("recipes.wizard.profileShape.maxFlow", "max %1 ml/s").arg(maxF.toFixed(1)))
        return bits.join(" · ")
    }

    // The card's "Reset to profile" action. Marks the fields user-edited so the
    // async history reply cannot overwrite a deliberate reset.
    function resetNumbersToProfile() {
        var dose = 0
        if (fProfileTitle !== "") {
            let d = ProfileService.profileSummaryForTitle(fProfileTitle)
            if (d && Object.keys(d).length > 0) {
                dose = d.recommendedDose || 0
                fProfileTempC = d.baseTempC || 0
                fProfileYieldG = d.yieldG || 0
            }
        }
        doseField.text = dose > 0 ? Number(dose).toFixed(1) : ""
        yieldField.text = fProfileYieldG > 0 ? Number(fProfileYieldG).toFixed(1) : ""
        fYieldMode = fProfileYieldG > 0 ? "absolute" : "none"
        ratioField.text = ""
        syncDerivedYieldFields()
        fTempDeltaC = 0
        if (isTeaDrink)
            fTeaTempC = fProfileTempC > 0 ? fProfileTempC
                : ProfileService.defaultTeaTempC(String(_teaBrewing.teaType || ""))
        _detailsUserEdited = true
        _numbersSource = "profile"
    }

    function requestLatestShotForSelection() {
        _latestShotRequestId = ""
        _latestShotWaitingForHistory = false
        if (!hasBean || fProfileTitle === "")
            return
        _latestShotQuery = ({ beanBrand: fRoaster, beanType: fCoffee,
                              profileName: fProfileTitle })
        if (!visible || !RecipeContext.historyReady) {
            _latestShotWaitingForHistory = true
            return
        }
        _latestShotRequestId = RecipeContext.newRequestId()
        RecipeContext.requestHistory(_latestShotRequestId, "latestShotForBeanProfile",
                                     _latestShotQuery)
    }

    function requestRecipeGrindDefault() {
        _grindDefaultRequestId = ""
        _grindDefaultWaiting = false
        _grindDefaultResult = ({})
        if (mode !== "create" || promoteShotId > 0 || _grindUserEdited
                || !hasBean || !activeTemplate.grind || fEquipmentId <= 0)
            return
        if (!visible || !RecipeContext.historyReady) {
            _grindDefaultWaiting = true
            return
        }
        _grindDefaultRequestId = RecipeContext.newRequestId()
        RecipeContext.requestHistory(_grindDefaultRequestId, "recipeGrindDefault",
            { beanBaseId: fBeanBaseId, beanBrand: fRoaster, beanType: fCoffee,
              equipmentId: fEquipmentId, profileName: fProfileTitle })
    }

    // The default depends on the grinder (and, for its fallback, the profile),
    // so one from the previous choice must go.
    function refreshGrindDefault() {
        if (_grindUserEdited)
            return
        fGrind = ""
        fRpmPinned = 0
        _grindDefaultContext = ""
        _grindDefaultSource = ""
        requestRecipeGrindDefault()
    }

    // A new recipe's grind: this bean's own shot with this profile on this grinder,
    // else the UGS-chart suggestion, else the grinder's history from other beans.
    function applyGrindDefault() {
        if (mode !== "create" || promoteShotId > 0 || _grindUserEdited)
            return
        const r = _grindDefaultResult || {}
        const own = r.grinderSetting && !r.source
        if (!own && _hasGrindSuggestion) {
            fGrind = grindSuggestion.setting
            fRpmPinned = Number(grindSuggestion.startRpm || 0)
            _grindDefaultSource = "ugs"
            _grindDefaultContext = ""
            return
        }
        fGrind = r.grinderSetting ? String(r.grinderSetting) : ""
        fRpmPinned = Number(r.rpm) || 0
        _grindDefaultSource = String(r.source || "")
        _grindDefaultContext = [r.source ? r.coffeeName : "", r.profileName, r.equipmentName]
            .filter(function(value) { return value && String(value).length > 0 }).join(" · ")
    }
    onGrindSuggestionChanged: applyGrindDefault()

    function requestLatestGrindForSelection() {
        _latestGrindRequestId = ""
        _latestGrindWaitingForHistory = false
        if (!activeTemplate.grind || (!hasBean && _selectedBagRoastLevel === ""))
            return
        _latestGrindQuery = ({ beanBrand: fRoaster, beanType: fCoffee,
                               roastLevel: _selectedBagRoastLevel, equipmentId: fEquipmentId })
        if (!visible || !RecipeContext.historyReady) {
            _latestGrindWaitingForHistory = true
            return
        }
        _latestGrindRequestId = RecipeContext.newRequestId()
        RecipeContext.requestHistory(_latestGrindRequestId, "latestGrindForBean",
                                     _latestGrindQuery)
    }

    function applyLatestShot(shot) {
        if (!shot || Object.keys(shot).length === 0
            || String(shot.profileName || "") !== fProfileTitle
            || String(shot.beanBrand || "") !== fRoaster
            || String(shot.beanType || "") !== fCoffee || _detailsUserEdited)
            return
        _numbersSource = "history"
        if (shot.doseWeightG > 0)
            doseField.text = Number(shot.doseWeightG).toFixed(1)
        if (shot.yieldMode === "ratio" && (shot.yieldAnchorValue || 0) > 0) {
            fYieldMode = "ratio"
            ratioField.text = Number(shot.yieldAnchorValue).toFixed(1)
        } else if (shot.targetWeightG > 0) {
            fYieldMode = "absolute"
            yieldField.text = Number(shot.targetWeightG).toFixed(1)
        }
        syncDerivedYieldFields()
        if (shot.temperatureOverrideC > 0) {
            if (isTeaDrink)
                fTeaTempC = shot.temperatureOverrideC
            else if (fProfileTempC > 0)
                fTempDeltaC = shot.temperatureOverrideC - fProfileTempC
        }
        suggestName()
    }

    function applyLatestGrind(grind) {
        if (!activeTemplate.grind || !grind
            || String(grind.queryBrand || "") !== String(_latestGrindQuery.beanBrand || "")
            || String(grind.queryType || "") !== String(_latestGrindQuery.beanType || "")
            || String(grind.queryRoast || "") !== String(_latestGrindQuery.roastLevel || "")
            || String(grind.queryEquipmentId || 0) !== String(_latestGrindQuery.equipmentId || 0)
            || String(grind.queryEquipmentId || 0) !== String(fEquipmentId)
            || String(grind.queryBrand || "") !== fRoaster
            || String(grind.queryType || "") !== fCoffee
            || String(grind.queryRoast || "") !== _selectedBagRoastLevel)
            return
        if (!grind.grinderSetting) {
            grindHint = ""
            return
        }
        var g = String(grind.grinderSetting || "")
        var src = String(grind.profileName || "")
        if (g === "") { grindHint = ""; return }
        var parts = []
        if (grind.matchLevel === "bean")
            parts.push(TranslationManager.translate("recipes.wizard.grindHint.bean",
                "Last grind for this bean: %1 (with %2).").arg(g).arg(src))
        else
            parts.push(TranslationManager.translate("recipes.wizard.grindHint.similar",
                "Similar beans (%1) last ground at %2 (with %3).")
                .arg(_selectedBagRoastLevel).arg(g).arg(src))
        if (src !== "" && fProfileTitle !== "" && src !== fProfileTitle) {
            const dir = ProfileService.grindDirectionBetween(src, fProfileTitle)
            if (dir === "finer")
                parts.push(TranslationManager.translate("recipes.wizard.grindHint.finer",
                    "%1 typically grinds finer — start finer than that.").arg(fProfileTitle))
            else if (dir === "coarser")
                parts.push(TranslationManager.translate("recipes.wizard.grindHint.coarser",
                    "%1 typically grinds coarser — start coarser than that.").arg(fProfileTitle))
        }
        grindHint = parts.join(" ")
    }

    function applyDetailsPrefill() {
        // The creation walk reaches details here, at the equipment window.
        _detailsPage = "equipment"
        EquipmentService.requestInventory()
        if (isTeaDrink) {
            _teaBrewing = ({})
            if (fBagBlob !== "") {
                try { _teaBrewing = JSON.parse(fBagBlob) } catch (e) { _teaBrewing = ({}); WebDebugLogger.warn("Recipes", "RecipeWizardPage", ["RecipeWizard: bad bag blob JSON:", e].map(String).join(" ")) }
            }
            let stated = parseFloat(_teaBrewing.brewTempC) || 0
            let typeMatched = fProfileTitle !== ""
                && ProfileService.teaProfileMatchesType(fProfileTitle, String(_teaBrewing.teaType || ""))
            if (fTeaTempC <= 0 && (stated > 0 || parseFloat(_teaBrewing.leafGramsPer100Ml) > 0))
                _numbersSource = "teabag"
            if (fTeaTempC <= 0) {
                // Vendor temp applies verbatim for hot-water tea, and for portafilter
                // tea only when the profile is NOT type-matched (a matched profile's
                // temp already encodes the portafilter adaptation).
                if (isHotWaterTea && stated > 0)
                    fTeaTempC = stated
                else if (!typeMatched && stated > 0)
                    fTeaTempC = stated
                else if (fProfileTempC > 0)
                    fTeaTempC = fProfileTempC
                else
                    fTeaTempC = ProfileService.defaultTeaTempC(String(_teaBrewing.teaType || ""))
            }
            // Leaf dose from the bag's ratio × the target volume.
            let ratio = parseFloat(_teaBrewing.leafGramsPer100Ml) || 0
            if (doseField.text === "" && ratio > 0) {
                let volumeMl = isHotWaterTea ? fVesselVolume : (parseFloat(yieldField.text) || 0)
                if (volumeMl > 0)
                    doseField.text = (ratio * volumeMl / 100).toFixed(1)
            }
        }
        requestLatestShotForSelection()
        requestGrindHint()
        // Re-run now dose/yield are seeded, so a collision qualifier uses real numbers.
        suggestName()
    }

    // --- profile step (ProfilePicker host properties) -----------------------
    // Ranking lives in ProfilePicker (design D3); this host supplies only the
    // bean identity and the beverage constraint.

    property string _selectedBagRoastLevel: ""
    // For the summary Bean card's "<date> · <age>d" line.
    property string _selectedBagRoastDate: ""

    // Tea type extracted from the bag blob, for ProfilePicker's teaType prop
    // (drives its tier-② tea-type-match reason). "" outside a tea drink.
    readonly property string _wizardTeaType: {
        if (!isTeaDrink || fBagBlob === "") return ""
        try { return String(JSON.parse(fBagBlob).teaType || "") }
        catch (e) { WebDebugLogger.warn("Recipes", "RecipeWizardPage", ["RecipeWizard: bad bag blob JSON:", e].map(String).join(" ")); return "" }
    }

    // activeTemplate.beverages minus the "" placeholder (empty/unknown already
    // normalizes to espresso inside ProfileService::filterProfiles).
    readonly property var _wizardAllowedBeverages: {
        var out = []
        var bevs = activeTemplate.beverages || []
        for (let i = 0; i < bevs.length; ++i) {
            if (bevs[i] !== "") out.push(bevs[i])
        }
        return out
    }

    // --- connections --------------------------------------------------------

    Connections {
        target: RecipeContext
        function onStateChanged() {
            wizardPage.retryDeferredHistoryReads()
        }
        function onHistoryCompleted(requestId, operation, success, result, reason) {
            if (operation === "recipeGrindDefault" && requestId === wizardPage._grindDefaultRequestId) {
                wizardPage._grindDefaultRequestId = ""
                if (success) {
                    wizardPage._grindDefaultResult = result || {}
                    wizardPage.applyGrindDefault()
                } else if (!RecipeContext.historyReady) {
                    wizardPage._grindDefaultWaiting = true
                }
                return
            }
            if (operation === "shot" && requestId === wizardPage._promoteShotRequestId) {
                wizardPage._promoteShotRequestId = ""
                if (success && result && Object.keys(result).length > 0)
                    wizardPage.prefillFromShot(result)
                else if (!success && !RecipeContext.historyReady)
                    wizardPage._promoteShotWaitingForHistory = true
                return
            }
            if (operation === "latestShotForBeanProfile"
                    && requestId === wizardPage._latestShotRequestId) {
                wizardPage._latestShotRequestId = ""
                if (success)
                    wizardPage.applyLatestShot(result)
                else if (!RecipeContext.historyReady)
                    wizardPage._latestShotWaitingForHistory = true
                return
            }
            if (operation === "latestGrindForBean"
                    && requestId === wizardPage._latestGrindRequestId) {
                wizardPage._latestGrindRequestId = ""
                if (success)
                    wizardPage.applyLatestGrind(result)
                else if (!RecipeContext.historyReady)
                    wizardPage._latestGrindWaitingForHistory = true
            }
        }
    }

    Connections {
        target: RecipeService
        function onRecipeReady(recipeId, recipe) {
            if (wizardPage.mode !== "edit" || recipeId !== wizardPage.editRecipeId)
                return
            if (Object.keys(recipe).length > 0) {
                wizardPage._originalEditableSnapshot = RecipeService.editableSnapshot(recipe)
                wizardPage._saveConflict = false
                wizardPage.applyRecipeMap(recipe)
                wizardPage.captureBaseline()
            } else {
                // Deleted between opening the list and the load landing: leave
                // rather than show a blank form that can only fail to save.
                WebDebugLogger.warn("Recipes", "RecipeWizardPage", ["RecipeWizard: recipe", wizardPage.editRecipeId,
                             "no longer exists — leaving edit"].map(String).join(" "))
                AppShell.backRequested()
            }
        }
        function onRecipeCheckFailed(recipeId) {
            if (wizardPage.mode !== "edit" || recipeId !== wizardPage.editRecipeId)
                return
            wizardPage.errorMessage = TranslationManager.translate(
                "recipes.wizard.errorLoad", "Could not load this recipe")
            wizardPage.showSaveError()
        }
        function onRecipeCreated(recipeId, recipe) {
            // Only OUR create: a concurrent MCP/web create must neither pop
            // this page nor show a phantom save error.
            if (wizardPage._createToken === ""
                || (recipe.requestToken || "") !== wizardPage._createToken)
                return
            if (wizardPage.mode !== "edit" && wizardPage._submitting) {
                wizardPage._submitting = false
                wizardPage._createToken = ""
                if (recipeId > 0) {
                    AppShell.backRequested()
                } else {
                    // Name the cause when storage gave one, so the user can act on it.
                    wizardPage.errorMessage = (recipe && recipe.error === "nameInUse")
                        ? TranslationManager.translate("recipes.dialog.nameInUse",
                              "That name is already in use — choose a different name.")
                        : TranslationManager.translate("recipes.wizard.errorSave", "Could not save the recipe")
                    wizardPage.showSaveError()
                }
            }
        }
        function onRecipeUpdateFailed(recipeId, reason) {
            // Lands just before recipeUpdated(false). Gated on _submitting, or another
            // surface failing a rename of THIS recipe while the wizard sits open would
            // latch a reason that a later, unrelated failure of ours reports.
            if (wizardPage.mode === "edit" && wizardPage._submitting
                && recipeId === wizardPage.editRecipeId) {
                wizardPage._saveFailReason = reason
                if (reason === "conflict")
                    wizardPage._saveConflict = true
            }
        }
        function onRecipeUpdated(recipeId, success) {
            if (wizardPage.mode === "edit" && recipeId === wizardPage.editRecipeId
                && wizardPage._submitting) {
                wizardPage._submitting = false
                if (success) {
                    wizardPage._saveFailReason = ""
                    AppShell.backRequested()
                } else {
                    // "busy" (database locked by another write) is the one cause
                    // where trying again works, so say so.
                    wizardPage.errorMessage = wizardPage._saveFailReason === "nameInUse"
                        ? TranslationManager.translate("recipes.dialog.nameInUse",
                              "That name is already in use — choose a different name.")
                        : wizardPage._saveFailReason === "conflict"
                        ? TranslationManager.translate("recipes.wizard.errorConflict",
                              "This recipe changed after you opened it. Your draft is still here; reopen it to review the saved version.")
                        : wizardPage._saveFailReason === "busy"
                        ? TranslationManager.translate("recipes.wizard.errorSaveBusy",
                              "The database was busy — tap Save again.")
                        : TranslationManager.translate("recipes.wizard.errorSave", "Could not save the recipe")
                    wizardPage._saveFailReason = ""
                    wizardPage.showSaveError()
                }
            }
        }
        function onInventoryReady(list) {
            var names = []
            for (let i = 0; i < list.length; ++i) {
                let r = list[i]
                if (wizardPage.mode === "edit" && (r.id || 0) === wizardPage.editRecipeId)
                    continue
                let n = ((r && r.name) || "").trim().toLowerCase()
                if (n !== "")
                    names.push(n)
            }
            wizardPage._existingRecipeNames = names
        }
        function onLastEquipmentForDrinkTypeFailed(drinkType) {
            if (drinkType !== wizardPage.fDrinkType || wizardPage.fEquipmentId > 0 || wizardPage._equipmentChoiceMade)
                return
            var message = TranslationManager.translate("recipes.wizard.equipmentDefaultFailed",
                "Could not load the usual equipment for this drink. Please choose equipment manually.")
            equipmentDefaultError.show(message)
            AccessibilityManager.announce(message, true)
        }
        function onLastEquipmentForDrinkTypeReady(drinkType, equipmentId) {
            // Only fills an EMPTY equipment choice. No recipe of this type yet → the
            // active package (design D10), so the row prefills instead of "None".
            if (drinkType !== wizardPage.fDrinkType || wizardPage.fEquipmentId > 0 || wizardPage._equipmentChoiceMade)
                return
            var id = equipmentId > 0 ? equipmentId : EquipmentService.activePackageId
            if (id > 0) {
                wizardPage.fEquipmentId = id
                EquipmentService.requestInventory()
                wizardPage.requestGrindHint()
                wizardPage.refreshGrindDefault()
            }
        }
    }

    StatusToast { id: equipmentDefaultError; error: true; durationMs: 5000 }

    property var _bags: []
    // The linked bag's own fields replace whatever the wizard showed; the grind
    // hint, latest-shot lookup and suggested name are keyed on them.
    function _applyLinkedBag(b) {
        const namesChanged = (b.roasterName || "") !== fRoaster || (b.coffeeName || "") !== fCoffee
        const levelChanged = (b.roastLevel || "") !== _selectedBagRoastLevel
        fBeanBaseId = b.beanBaseId || ""
        fRoaster = b.roasterName || ""
        fCoffee = b.coffeeName || ""
        _selectedBagRoastLevel = b.roastLevel || ""
        _selectedBagRoastDate = b.roastDate || ""
        if (fBagBlob === "")
            fBagBlob = b.beanBaseData || ""
        if (namesChanged) {
            requestLatestShotForSelection()
            suggestName()
        }
        if (namesChanged || levelChanged)
            requestGrindHint()
    }
    property var _packages: []
    // The linked package's flattened map (EquipmentPackageView.toVariantMap), for
    // the summary Equipment card. Empty until inventory resolves / a package is picked.
    property var _selectedPackage: ({})
    Connections {
        target: BagService
        function onInventoryReady(bags) {
            wizardPage._bags = bags
            if (wizardPage.hasBean) {
                for (let i = 0; i < bags.length; ++i) {
                    if (bags[i].id === wizardPage.fBagId) {
                        wizardPage._applyLinkedBag(bags[i])
                        return
                    }
                }
            }
        }
        function onBagReady(bagId, bag) {
            if (wizardPage.hasBean && bagId === wizardPage.fBagId && bag && bag.id)
                wizardPage._applyLinkedBag(bag)
        }
    }
    Connections {
        target: EquipmentService
        function onInventoryReady(packages) {
            wizardPage._packages = packages
            if (wizardPage.fEquipmentId > 0) {
                for (let i = 0; i < packages.length; ++i) {
                    if (packages[i].id === wizardPage.fEquipmentId) {
                        wizardPage.fEquipmentName = wizardPage.equipmentName(packages[i])
                        wizardPage.fEquipmentGrinderBrand = packages[i].grinderBrand || ""
                        wizardPage.fEquipmentGrinderModel = packages[i].grinderModel || ""
                        wizardPage._selectedPackage = packages[i]
                        return
                    }
                }
                wizardPage.fEquipmentGrinderBrand = ""
                wizardPage.fEquipmentGrinderModel = ""
                wizardPage._selectedPackage = ({})
            }
            // Creation walk only (edit/clone carry their package, and a summary-card
            // jump must show the window): default to the ACTIVE package, and with
            // exactly ONE in-inventory package fill it in and skip the window.
            // Back from the numbers window still reaches it.
            if (wizardPage.fEquipmentId <= 0 && !wizardPage._equipmentChoiceMade && !wizardPage._fromSummary
                    && wizardPage.currentStep === "details"
                    && wizardPage._detailsPage === "equipment") {
                let inInv = packages.filter(function(p) { return p.inInventory !== false })
                if (inInv.length === 1) {
                    wizardPage.selectEquipment(inInv[0])
                    wizardPage._detailsPage = "numbers"
                } else if (inInv.length > 1) {
                    let activeId = EquipmentService.activePackageId
                    for (let j = 0; j < inInv.length; j++)
                        if (inInv[j].id === activeId) {
                            wizardPage.selectEquipment(inInv[j])
                            break
                        }
                }
            }
        }
    }

    Tr { id: trNone; key: "recipes.composer.none"; fallback: "None"; visible: false }
    Tr { id: trNoBean; key: "recipes.wizard.noBean"; fallback: "No bean"; visible: false }
    Tr { id: trNoTea; key: "recipes.wizard.noTea"; fallback: "No tea"; visible: false }
    Tr { id: trJustHotWater; key: "recipes.wizard.justHotWater"; fallback: "Just hot water — no profile"; visible: false }

    // --- Reusable pieces ----------------------------------------------------

    component NumberField: ColumnLayout {
        id: numberField
        property string label: ""
        property alias text: numberInput.text
        property alias input: numberInput
        // A DERIVED value (the non-anchored yield/ratio half): still editable, and
        // editing it anchors it (add-yield-ratio-anchor).
        property bool dim: false
        signal edited(string newText)
        spacing: Theme.scaled(4)
        Label {
            text: numberField.label
            font: Theme.captionFont
            color: Theme.textSecondaryColor
            Accessible.ignored: true
        }
        StyledTextField {
            id: numberInput
            Layout.fillWidth: true
            opacity: numberField.dim ? 0.55 : 1.0
            inputMethodHints: Qt.ImhFormattedNumbersOnly
            Accessible.name: numberField.label
            onTextEdited: numberField.edited(text)
        }
    }

    component SectionCard: Rectangle {
        id: sectionCard
        property string title: ""
        // Collapsed: title + a one-line summary until tapped, keeping the
        // ready-to-save prefills out of the way.
        property bool collapsible: false
        property bool expanded: true
        property string summary: ""
        default property alias content: contentColumn.data
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        implicitHeight: cardColumn.implicitHeight + 2 * Theme.spacingMedium
        radius: Theme.cardRadius
        color: Theme.cardBackgroundColor
        border.color: Theme.borderColor
        border.width: 1
        ColumnLayout {
            id: cardColumn
            anchors.fill: parent
            anchors.margins: Theme.spacingMedium
            spacing: Theme.spacingSmall
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingSmall
                Label {
                    visible: sectionCard.title !== ""
                    Layout.fillWidth: true
                    text: sectionCard.title
                    font: Theme.subtitleFont
                    color: Theme.textColor
                    Accessible.role: Accessible.Heading
                    Accessible.name: text
                }
                // Edit glyph only while collapsed; expanded cards edit in place.
                ColoredIcon {
                    visible: sectionCard.collapsible && !sectionCard.expanded
                    source: "qrc:/icons/edit.svg"
                    iconWidth: Theme.scaled(16)
                    iconHeight: Theme.scaled(16)
                    iconColor: Theme.textSecondaryColor
                    Accessible.ignored: true
                }
            }
            Label {
                visible: sectionCard.collapsible && !sectionCard.expanded
                Layout.fillWidth: true
                text: sectionCard.summary
                font: Theme.bodyFont
                color: Theme.textColor
                wrapMode: Text.WordWrap
                Accessible.ignored: true
            }
            ColumnLayout {
                id: contentColumn
                visible: !sectionCard.collapsible || sectionCard.expanded
                Layout.fillWidth: true
                spacing: Theme.spacingSmall
            }
        }
        // Collapsed card: the whole card is the "open it" tap target.
        AccessibleMouseArea {
            anchors.fill: parent
            enabled: sectionCard.collapsible && !sectionCard.expanded
            visible: enabled
            accessibleName: sectionCard.title + ", " + sectionCard.summary + ", "
                + TranslationManager.translate("recipes.wizard.accessible.tapToAdjust", "tap to adjust")
            accessibleItem: sectionCard
            onAccessibleClicked: sectionCard.expanded = true
        }
    }

    // The tap-to-select tile every picker window uses.
    component ChoiceTile: Rectangle {
        id: choiceTile
        property string title: ""
        property string meta: ""
        property bool selected: false
        // Optional qrc:/icons/… SVG, purely visual: the accessible name is built
        // from the text alone.
        property string iconSource: ""
        signal chosen()
        width: Math.min(Theme.scaled(240),
            (parent && parent.width > 0) ? parent.width : Theme.scaled(240))
        implicitHeight: Math.max(choiceTileRow.implicitHeight, Theme.scaled(30))
            + 2 * Theme.spacingMedium
        radius: Theme.cardRadius
        color: selected ? Qt.alpha(Theme.primaryColor, 0.12) : Theme.cardBackgroundColor
        border.color: tileTap.activeFocus ? Theme.focusColor : selected ? Theme.primaryColor : Theme.borderColor
        border.width: selected || tileTap.activeFocus ? 2 : 1
        RowLayout {
            id: choiceTileRow
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: Theme.spacingMedium
            anchors.rightMargin: Theme.spacingMedium
            spacing: Theme.spacingSmall
            ThemedIcon {
                visible: choiceTile.iconSource !== ""
                Layout.alignment: Qt.AlignVCenter
                // A bare Item publishes no implicit minimum, so a long title could
                // shrink the icon to nothing while the unclipped fixed-sourceSize
                // Image kept drawing over the title.
                Layout.preferredWidth: iconSize
                Layout.minimumWidth: iconSize
                source: choiceTile.iconSource
                iconSize: Theme.scaled(26)
                color: choiceTile.selected ? Theme.primaryColor : Theme.iconColor
                Accessible.ignored: true
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(2)
                Label {
                    Layout.fillWidth: true
                    text: choiceTile.title
                    font: Theme.bodyFont
                    color: Theme.textColor
                    wrapMode: Text.WordWrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    Accessible.ignored: true
                }
                Label {
                    visible: choiceTile.meta !== ""
                    Layout.fillWidth: true
                    text: choiceTile.meta
                    font: Theme.captionFont
                    color: Theme.textSecondaryColor
                    elide: Text.ElideRight
                    Accessible.ignored: true
                }
            }
        }
        AccessibleMouseArea {
            id: tileTap
            anchors.fill: parent
            activeFocusOnTab: true
            Keys.onReturnPressed: choiceTile.chosen()
            Keys.onEnterPressed: choiceTile.chosen()
            Keys.onSpacePressed: choiceTile.chosen()
            accessibleName: choiceTile.title
                + (choiceTile.meta !== "" ? ", " + choiceTile.meta : "")
                + (choiceTile.selected
                    ? ", " + TranslationManager.translate("common.selected", "selected") : "")
            accessibleItem: choiceTile
            onAccessibleClicked: choiceTile.chosen()
        }
    }

    function showSummaryControl(item: Item): void {
        const y = item.mapToItem(summaryColumn, 0, 0).y
        if (y < summaryScroll.contentY)
            summaryScroll.contentY = y
        else if (y + item.height > summaryScroll.contentY + summaryScroll.height)
            summaryScroll.contentY = y + item.height - summaryScroll.height
    }

    // A tappable summary card styled like a collapsed SectionCard (title + value
    // + ONE pencil glyph); tap anywhere to reopen the owning step.
    component SummaryRow: Rectangle {
        id: summaryRow
        property string label: ""
        property string value: ""
        property string step: ""
        // The details window this card jumps to ("equipment"/"numbers"/"steam"/"water").
        property string detailsPage: ""
        // Optional leading photo (Bean card), keyed like the hero / bean-step tiles.
        property bool showThumbnail: false
        property string thumbnailKey: ""
        property string thumbnailLink: ""
        property string thumbnailIcon: "qrc:/icons/coffeebeans.svg"
        property string thumbnailFallback: ""
        // Header controls left of the edit glyph (the Profile card's (i)/KB
        // buttons); their tap areas win over the card-wide target at z:-1.
        property alias headerActions: actions.data
        readonly property alias tap: rowTap
        required property Item nextControl
        // REPLACES the value Label when set (the Equipment card's EquipmentSummary).
        property Component contentComponent: null
        // Announced value for accessibility when contentComponent is used.
        property string accessibleValue: value
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        implicitHeight: summaryRowBody.implicitHeight + 2 * Theme.spacingMedium
        radius: Theme.cardRadius
        color: Theme.cardBackgroundColor
        border.color: rowTap.activeFocus ? Theme.focusColor : Theme.borderColor
        border.width: 1
        RowLayout {
            id: summaryRowBody
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Theme.spacingMedium
            spacing: Theme.spacingMedium
            BeanThumbnail {
                visible: summaryRow.showThumbnail
                Layout.preferredWidth: Theme.scaled(56)
                Layout.preferredHeight: Theme.scaled(56)
                Layout.alignment: Qt.AlignTop
                imageKey: summaryRow.thumbnailKey
                link: summaryRow.thumbnailLink
                fallbackName: summaryRow.thumbnailFallback
                iconSource: summaryRow.thumbnailIcon
                iconSize: Theme.scaled(24)
                imageSourceSize: Theme.scaled(120)
            }
            ColumnLayout {
                id: summaryRowColumn
                Layout.fillWidth: true
                spacing: Theme.spacingSmall
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingSmall
                    Label {
                        text: summaryRow.label
                        font: Theme.subtitleFont
                        color: Theme.textColor
                        Accessible.ignored: true
                    }
                    Item { Layout.fillWidth: true }
                    RowLayout {
                        id: actions
                        visible: children.length > 0
                        Layout.alignment: Qt.AlignVCenter
                    }
                    // Must be mouse-transparent: the card's tap target sits at z:-1
                    // so header actions win, and a click-absorbing ColoredIcon here
                    // swallowed taps on the pencil (#1606). ThemedIcon lets them through.
                    ThemedIcon {
                        source: "qrc:/icons/edit.svg"
                        iconSize: Theme.scaled(16)
                        color: Theme.textSecondaryColor
                        Accessible.ignored: true
                    }
                }
                Loader {
                    Layout.fillWidth: true
                    active: summaryRow.contentComponent !== null
                    visible: active
                    sourceComponent: summaryRow.contentComponent
                }
                Label {
                    visible: summaryRow.contentComponent === null
                    Layout.fillWidth: true
                    text: summaryRow.value
                    font: Theme.bodyFont
                    color: Theme.textColor
                    wrapMode: Text.WordWrap
                    Accessible.ignored: true
                }
            }
        }
        // Card-wide select target: sits under the header-action buttons so
        // their taps win, while a tap anywhere else opens the step.
        CardTapArea {
            id: rowTap
            activeFocusOnTab: true
            // Sets the reverse link and skips hidden/disabled targets
            // (Qt 6.12 qquickitem.cpp, setTab and setFocusNavigation).
            KeyNavigation.tab: summaryRow.nextControl
            Keys.onReturnPressed: rowTap.accessibleClicked()
            Keys.onEnterPressed: rowTap.accessibleClicked()
            Keys.onSpacePressed: rowTap.accessibleClicked()
            onActiveFocusChanged: if (activeFocus) wizardPage.showSummaryControl(summaryRow)
            accessibleName: summaryRow.label + ", " + summaryRow.accessibleValue
            accessibleItem: parent
            onAccessibleClicked: {
                if (summaryRow.step === "details" && summaryRow.detailsPage !== "")
                    wizardPage._detailsPage = summaryRow.detailsPage
                wizardPage.openStep(summaryRow.step)
            }
        }
    }

    // --- Page body -----------------------------------------------------------

    KeyboardAwareContainer {
        anchors.fill: parent
        anchors.topMargin: Theme.pageTopMargin
        anchors.bottomMargin: Theme.bottomBarHeight
        textFields: [recipeNameEditor.inputField, doseField.input, yieldField.input, wizardProfilePicker.searchInput]

        ColumnLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.standardMargin
            anchors.rightMargin: Theme.standardMargin
            spacing: Theme.spacingMedium

            // Breadcrumb chips during the creation walk, tappable to reopen a step.
            Flow {
                Layout.fillWidth: true
                Layout.topMargin: Theme.spacingSmall
                visible: wizardPage.currentStep !== "summary"
                spacing: Theme.spacingSmall

                Repeater {
                    model: [
                        { step: "drink", value: wizardPage.fDrinkType !== ""
                            ? wizardPage.drinkTypeLabel(wizardPage.fDrinkType) : "" },
                        { step: "bean", value: wizardPage.hasBean
                            ? (wizardPage.fCoffee !== "" ? wizardPage.fCoffee : wizardPage.fRoaster) : "" },
                        { step: "profile", value: wizardPage.fProfileTitle }
                    ]
                    delegate: Rectangle {
                        id: stepChip
                        required property var modelData

                        visible: stepChip.modelData.value !== "" && wizardPage.currentStep !== stepChip.modelData.step
                        radius: height / 2
                        color: Theme.cardBackgroundColor
                        border.color: Theme.borderColor
                        border.width: 1
                        implicitHeight: Theme.scaled(34)
                        implicitWidth: chipLabel.implicitWidth + 2 * Theme.spacingMedium
                        Label {
                            id: chipLabel
                            anchors.centerIn: parent
                            text: stepChip.modelData.value
                            font: Theme.captionFont
                            color: Theme.textColor
                            Accessible.ignored: true
                        }
                        AccessibleMouseArea {
                            anchors.fill: parent
                            accessibleName: TranslationManager.translate(
                                "recipes.wizard.accessible.chip", "Change %1").arg(stepChip.modelData.value)
                            accessibleItem: parent
                            onAccessibleClicked: wizardPage.openStep(stepChip.modelData.step)
                        }
                    }
                }
            }

            StackLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                currentIndex: wizardPage._stepIndex(wizardPage.currentStep)

                // ===== Step 1: drink type =====
                ColumnLayout {
                    spacing: Theme.spacingMedium
                    Label {
                        Layout.topMargin: Theme.spacingMedium
                        text: TranslationManager.translate("recipes.wizard.chooseDrink", "What are you making?")
                        font: Theme.subtitleFont
                        color: Theme.textColor
                        Accessible.role: Accessible.Heading
                        Accessible.name: text
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.spacingMedium
                        Repeater {
                            model: ["espresso", "latte", "latte_hotwater", "filter", "americano", "long_black", "tea"]
                            delegate: Rectangle {
                                id: drinkTile
                                required property var modelData

                                radius: Theme.cardRadius
                                color: Theme.cardBackgroundColor
                                border.color: wizardPage.fDrinkType === drinkTile.modelData
                                    ? Theme.primaryColor : Theme.borderColor
                                border.width: wizardPage.fDrinkType === drinkTile.modelData ? 2 : 1
                                implicitWidth: Theme.scaled(170)
                                implicitHeight: Theme.scaled(120)
                                ColumnLayout {
                                    anchors.centerIn: parent
                                    spacing: Theme.spacingSmall
                                    // A row so a combination drink (Latte + Water)
                                    // shows both its glyphs.
                                    RowLayout {
                                        Layout.alignment: Qt.AlignHCenter
                                        spacing: Theme.spacingSmall
                                        Repeater {
                                            model: wizardPage.drinkTypeIcons(drinkTile.modelData)
                                            delegate: ThemedIcon {
                                                required property string modelData
                                                source: modelData
                                                iconSize: Theme.scaled(44)
                                                color: Theme.textColor
                                                Accessible.ignored: true
                                            }
                                        }
                                    }
                                    Label {
                                        Layout.alignment: Qt.AlignHCenter
                                        text: wizardPage.drinkTypeLabel(drinkTile.modelData)
                                        font: Theme.bodyFont
                                        color: Theme.textColor
                                        Accessible.ignored: true
                                    }
                                }
                                AccessibleMouseArea {
                                    anchors.fill: parent
                                    accessibleName: wizardPage.drinkTypeLabel(drinkTile.modelData)
                                    accessibleItem: parent
                                    onAccessibleClicked: wizardPage.selectDrinkType(drinkTile.modelData)
                                }
                            }
                        }
                    }
                }

                // ===== Step 2: bean (kind-filtered) =====
                ColumnLayout {
                    spacing: Theme.spacingSmall
                    // Kind-filtered open bags (tea drinks list tea bags only).
                    readonly property var kindBags: {
                        var kind = wizardPage.activeTemplate.bagKind
                        var out = []
                        for (let i = 0; i < wizardPage._bags.length; ++i) {
                            let b = wizardPage._bags[i]
                            let bKind = String(b.kind || "") === "tea" ? "tea" : "coffee"
                            if (bKind === kind)
                                out.push(b)
                        }
                        return out
                    }
                    Label {
                        Layout.topMargin: Theme.spacingMedium
                        text: wizardPage.isTeaDrink
                            ? TranslationManager.translate("recipes.wizard.chooseTea", "Which tea?")
                            : TranslationManager.translate("recipes.wizard.chooseBean", "Which beans?")
                        font: Theme.subtitleFont
                        color: Theme.textColor
                        Accessible.role: Accessible.Heading
                        Accessible.name: text
                    }
                    // Without this the skip row alone reads like the inventory vanished.
                    Label {
                        visible: parent.kindBags.length === 0
                        Layout.fillWidth: true
                        text: wizardPage.isTeaDrink
                            ? TranslationManager.translate("recipes.wizard.noTeaBags",
                                  "No bags of tea in your inventory yet — add one below, or continue without one.")
                            : TranslationManager.translate("recipes.wizard.noCoffeeBags",
                                  "No open bags in your inventory yet — add one below, or continue without one.")
                        font: Theme.bodyFont
                        color: Theme.textSecondaryColor
                        wrapMode: Text.WordWrap
                        Accessible.role: Accessible.StaticText
                        Accessible.name: text
                    }
                    // Bag TILE grid (recipes-bag-links-ui-polish): one tile per open bag,
                    // no dedup, so two bags of one bean are distinct choices. Add-new and
                    // No-bean render as ghost tiles at the end.
                    Flickable {
                        id: bagGridFlick
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        contentHeight: bagGrid.implicitHeight + Theme.scaled(16)
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        readonly property var gridModel:
                            parent.kindBags.concat([{ isAddNew: true }, { isNone: true }])

                        function roastAgeLine(bag) {
                            var date = String(bag.roastDate || "")
                            if (date === "") return ""
                            var parsed = Date.fromLocaleString(Qt.locale("C"), date, "yyyy-MM-dd")
                            if (isNaN(parsed.getTime())) return date
                            var days = Math.floor((Date.now() - parsed.getTime()) / 86400000)
                            return days >= 0 ? date + " · " + days + "d" : date
                        }

                        Flow {
                            id: bagGrid
                            width: bagGridFlick.width
                            spacing: Theme.spacingMedium

                            Repeater {
                                model: bagGridFlick.gridModel
                                delegate: Rectangle {
                                    id: bagTile
                                    required property var modelData

                                    readonly property bool isGhost: bagTile.modelData.isAddNew === true || bagTile.modelData.isNone === true
                                    readonly property bool isSelected: !isGhost && wizardPage.fBagId > 0
                                        && bagTile.modelData.id === wizardPage.fBagId
                                    readonly property string tileTitle: bagTile.modelData.isAddNew
                                        ? (wizardPage.isTeaDrink
                                            ? TranslationManager.translate("recipes.wizard.addNewTea", "Add a new tea…")
                                            : TranslationManager.translate("recipes.wizard.addNewCoffee", "Add a new coffee…"))
                                        : bagTile.modelData.isNone
                                            ? (wizardPage.isTeaDrink ? trNoTea.text : trNoBean.text)
                                            : BagName.shortName(bagTile.modelData)
                                    width: Theme.scaled(170)
                                    height: Theme.scaled(190)
                                    radius: Theme.cardRadius
                                    color: isGhost ? "transparent" : Theme.cardBackgroundColor
                                    border.color: isSelected ? Theme.primaryColor : "transparent"
                                    border.width: isSelected ? 2 : 0

                                    // Ghost tiles: dashed border, same size.
                                    Canvas {
                                        anchors.fill: parent
                                        visible: bagTile.isGhost
                                        onPaint: {
                                            var ctx = getContext("2d")
                                            ctx.reset()
                                            ctx.strokeStyle = Theme.borderColor
                                            ctx.lineWidth = 1
                                            ctx.setLineDash([6, 5])
                                            var r = Theme.cardRadius
                                            ctx.beginPath()
                                            ctx.roundedRect(0.5, 0.5, width - 1, height - 1, r, r)
                                            ctx.stroke()
                                        }
                                        Accessible.ignored: true
                                    }
                                    Rectangle {
                                        anchors.fill: parent
                                        visible: !bagTile.isGhost && !bagTile.isSelected
                                        color: "transparent"
                                        radius: parent.radius
                                        border.color: Theme.borderColor
                                        border.width: 1
                                    }

                                    ColumnLayout {
                                        anchors.fill: parent
                                        anchors.margins: Theme.spacingSmall
                                        spacing: Theme.scaled(4)

                                        // Keyed by canonical id, else the bag's own "bag-<id>" key.
                                        BeanThumbnail {
                                            visible: !bagTile.isGhost
                                            Layout.fillWidth: true
                                            Layout.preferredHeight: Theme.scaled(90)
                                            imageKey: {
                                                if (bagTile.isGhost) return ""
                                                return BeanUiService.bagImageKey(bagTile.modelData.id,
                                                    bagTile.modelData.beanBaseId ? String(bagTile.modelData.beanBaseId) : "")
                                            }
                                            fallbackName: bagTile.isGhost ? "" : (bagTile.modelData.coffeeName || "")
                                            link: {
                                                if (bagTile.isGhost || !bagTile.modelData.beanBaseData
                                                    || String(bagTile.modelData.beanBaseData).length === 0)
                                                    return ""
                                                try { return JSON.parse(bagTile.modelData.beanBaseData).link || "" } catch (e) { return "" }
                                            }
                                            iconSource: wizardPage.isTeaDrink
                                                ? "qrc:/icons/tea.svg" : "qrc:/icons/coffeebeans.svg"
                                            iconSize: Theme.scaled(28)
                                            imageSourceSize: Theme.scaled(180)
                                        }
                                        ColoredIcon {
                                            visible: bagTile.isGhost
                                            Layout.alignment: Qt.AlignHCenter
                                            Layout.topMargin: Theme.scaled(30)
                                            source: bagTile.modelData.isAddNew ? "qrc:/icons/plus.svg"
                                                : (wizardPage.isTeaDrink ? "qrc:/icons/tea.svg" : "qrc:/icons/coffeebeans.svg")
                                            iconWidth: Theme.scaled(32)
                                            iconHeight: Theme.scaled(32)
                                            iconColor: bagTile.modelData.isAddNew ? Theme.primaryColor : Theme.textSecondaryColor
                                            Accessible.ignored: true
                                        }
                                        Label {
                                            visible: !bagTile.isGhost && (bagTile.modelData.roasterName || "") !== ""
                                            Layout.fillWidth: true
                                            text: bagTile.modelData.roasterName || ""
                                            font: Theme.captionFont
                                            color: Theme.textSecondaryColor
                                            elide: Text.ElideRight
                                            Accessible.ignored: true
                                        }
                                        Label {
                                            Layout.fillWidth: true
                                            Layout.alignment: bagTile.isGhost ? Qt.AlignHCenter : Qt.AlignLeft
                                            horizontalAlignment: bagTile.isGhost ? Text.AlignHCenter : Text.AlignLeft
                                            text: bagTile.tileTitle
                                            font: Theme.bodyFont
                                            color: bagTile.modelData.isAddNew ? Theme.primaryColor : Theme.textColor
                                            wrapMode: Text.WordWrap
                                            maximumLineCount: 2
                                            elide: Text.ElideRight
                                            Accessible.ignored: true
                                        }
                                        Label {
                                            visible: !bagTile.isGhost && bagGridFlick.roastAgeLine(bagTile.modelData) !== ""
                                            Layout.fillWidth: true
                                            text: bagTile.isGhost ? "" : bagGridFlick.roastAgeLine(bagTile.modelData)
                                            font: Theme.captionFont
                                            color: Theme.textSecondaryColor
                                            elide: Text.ElideRight
                                            Accessible.ignored: true
                                        }
                                        Item { Layout.fillHeight: true }
                                    }

                                    AccessibleMouseArea {
                                        anchors.fill: parent
                                        accessibleName: bagTile.isGhost ? bagTile.tileTitle
                                            : (BagName.fullName(bagTile.modelData)
                                               + (bagGridFlick.roastAgeLine(bagTile.modelData) !== ""
                                                   ? ", " + bagGridFlick.roastAgeLine(bagTile.modelData) : ""))
                                        accessibleItem: bagTile
                                        onAccessibleClicked: {
                                            if (bagTile.modelData.isAddNew) {
                                                // Coffee: the search-first flow (it may be in Bean
                                                // Base / history). Tea: the tea entry, form-first
                                                // when none exist.
                                                if (wizardPage.isTeaDrink)
                                                    wizardBeansDialog.openTeaEntry(bagGridFlick.gridModel.length > 2)
                                                else {
                                                    wizardBeansDialog.bagKind = "coffee"
                                                    wizardBeansDialog.open()
                                                }
                                                return
                                            }
                                            wizardPage.selectBean(bagTile.modelData.isNone ? null : bagTile.modelData)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // ===== Step 3: profile (shared ProfilePicker — profile-picker /
                // recipe-wizard specs) =====
                ColumnLayout {
                    spacing: Theme.spacingSmall
                    Label {
                        Layout.topMargin: Theme.spacingMedium
                        text: TranslationManager.translate("recipes.wizard.chooseProfile", "Which profile?")
                        font: Theme.subtitleFont
                        color: Theme.textColor
                        Accessible.role: Accessible.Heading
                        Accessible.name: text
                    }
                    ProfilePicker {
                        id: wizardProfilePicker
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        beanBrand: wizardPage.fRoaster
                        beanType: wizardPage.fCoffee
                        // Coffee only: a tea bag's roast level isn't a coffee
                        // roast affinity signal.
                        roastLevel: wizardPage.isTeaDrink ? "" : wizardPage._selectedBagRoastLevel
                        teaType: wizardPage._wizardTeaType
                        allowedBeverageTypes: wizardPage._wizardAllowedBeverages
                        // The recipe's profile, not the machine's: on this
                        // step "current" means what the recipe holds.
                        highlightedFilename: wizardPage.fProfileTitle !== ""
                            ? ProfileService.findProfileByTitle(wizardPage.fProfileTitle) : ""
                        // No chip on initially (recipe-wizard spec); the Beverage
                        // chip group hides itself because allowedBeverageTypes is
                        // non-empty (design D6).
                        initialChips: ({})

                        onProfileChosen: function(filename, title) {
                            wizardPage.selectProfile({ title: title, name: filename })
                        }
                    }
                    // Tea only: a profile-less hot-water recipe, visible regardless
                    // of the picker's search/chips (recipe-wizard spec).
                    ItemDelegate {
                        visible: wizardPage.isTeaDrink
                        Layout.fillWidth: true
                        contentItem: Label {
                            text: trJustHotWater.text
                            font: Theme.bodyFont
                            color: Theme.textColor
                        }
                        Accessible.role: Accessible.Button
                        Accessible.name: trJustHotWater.text
                        onClicked: wizardPage.selectJustHotWater()
                    }
                }

                // ===== Step 4: details (drink-type specific) =====
                // A PINNED header (caption + Continue) above the scrolling cards,
                // so Continue is never pushed off screen.
                ColumnLayout {
                    spacing: Theme.spacingSmall

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: Theme.spacingSmall
                        spacing: Theme.spacingMedium
                        Label {
                            Layout.fillWidth: true
                            // Entered at the summary, this step commits directly:
                            // no second Save press.
                            text: wizardPage._enteredAtSummary
                                ? TranslationManager.translate("recipes.wizard.detailsOptionalEdit",
                                      "Everything here is optional — adjust it and Save.")
                                : TranslationManager.translate("recipes.wizard.detailsWalk",
                                      "Everything here is optional and prefilled. "
                                      + "Adjust it if you like, then continue.")
                            font: Theme.captionFont
                            color: Theme.textSecondaryColor
                            wrapMode: Text.WordWrap
                            Accessible.role: Accessible.StaticText
                            Accessible.name: text
                        }
                        AccessibleButton {
                            visible: wizardPage._enteredAtSummary
                            Layout.alignment: Qt.AlignVCenter
                            text: TranslationManager.translate("common.cancel", "Cancel")
                            accessibleName: TranslationManager.translate("recipes.composer.accessible.cancel", "Cancel recipe editing")
                            onClicked: wizardPage.requestExit()
                        }
                        AccessibleButton {
                            visible: wizardPage._enteredAtSummary
                            Layout.alignment: Qt.AlignVCenter
                            primary: true
                            enabled: wizardPage.canSave
                            text: TranslationManager.translate("common.save", "Save")
                            accessibleName: TranslationManager.translate("recipes.composer.accessible.save", "Save the recipe")
                            onClicked: wizardPage.save()
                        }
                        AccessibleButton {
                            visible: !wizardPage._enteredAtSummary
                            Layout.alignment: Qt.AlignVCenter
                            primary: true
                            // The LAST window says "Review": the next stop is the
                            // summary with Save, so it never reads like a commit.
                            text: wizardPage._fromSummary
                                ? TranslationManager.translate("common.done", "Done")
                                : (wizardPage.isLastDetailsPage
                                    ? TranslationManager.translate("recipes.wizard.review", "Review")
                                    : TranslationManager.translate("common.continue", "Continue"))
                            accessibleName: text
                            onClicked: wizardPage.detailsContinue()
                        }
                    }

                    // Pinned with the header (matching the summary step) so a
                    // save failure from the details step is never hidden.
                    Label {
                        visible: wizardPage.errorMessage !== ""
                        Layout.fillWidth: true
                        text: wizardPage.errorMessage
                        font: Theme.bodyFont
                        color: Theme.errorColor
                        wrapMode: Text.WordWrap
                        Accessible.role: Accessible.StaticText
                        Accessible.name: text
                    }

                    Flickable {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    contentHeight: detailsColumn.implicitHeight + Theme.scaled(24)
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    GridLayout {
                        id: detailsColumn
                        width: parent.width
                        // One facet per window, so a single column keeps each
                        // card full-width.
                        columns: 1
                        columnSpacing: Theme.spacingMedium
                        rowSpacing: Theme.spacingMedium

                        SectionCard {
                            id: numbersCard
                            visible: wizardPage._detailsPage === "numbers"
                            collapsible: false
                            title: wizardPage.isTeaDrink
                                ? TranslationManager.translate("recipes.wizard.sectionLeafTemp", "Leaf & temperature")
                                : TranslationManager.translate("recipes.wizard.sectionDoseYield", "Dose, yield & temperature")
                            Label {
                                Layout.fillWidth: true
                                text: wizardPage.numbersHint
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                wrapMode: Text.WordWrap
                                Accessible.role: Accessible.StaticText
                                Accessible.name: text
                            }
                            // WRAPS rather than squeezing (add-yield-ratio-anchor):
                            // dose+yield+ratio+temp don't fit a narrow card, and squeezing
                            // clipped "36.0" to "6.0". Bound to the CARD's width, never
                            // this grid's own, or the columns binding would feed back into
                            // the layout. Invisible children take no cell, so the tea
                            // variants reflow for free.
                            GridLayout {
                                Layout.fillWidth: true
                                columns: numbersCard.width >= Theme.scaled(620) ? 4 : 2
                                columnSpacing: Theme.spacingMedium
                                rowSpacing: Theme.spacingSmall
                                NumberField {
                                    id: doseField
                                    Layout.preferredWidth: Theme.scaled(120)
                                    label: wizardPage.isTeaDrink
                                        ? TranslationManager.translate("recipes.wizard.leafDose", "Leaf (g)")
                                        : TranslationManager.translate("recipes.composer.doseLabel", "Dose (g)")
                                    onEdited: {
                                        wizardPage._detailsUserEdited = true
                                        wizardPage.syncDerivedYieldFields()
                                    }
                                }
                                // Yield anchor pair (add-yield-ratio-anchor): the LAST
                                // EDITED of yield/ratio is the anchor; clearing it clears
                                // the yield entirely (mode "none").
                                NumberField {
                                    id: yieldField
                                    visible: !wizardPage.isHotWaterTea
                                    Layout.preferredWidth: Theme.scaled(120)
                                    label: TranslationManager.translate("recipes.composer.yieldLabel", "Yield (g)")
                                    dim: wizardPage.fYieldMode === "ratio"
                                    onEdited: function(newText) {
                                        wizardPage._detailsUserEdited = true
                                        wizardPage.fYieldMode = (parseFloat(newText) || 0) > 0 ? "absolute" : "none"
                                        if (wizardPage.fYieldMode === "none")
                                            ratioField.text = ""
                                        wizardPage.syncDerivedYieldFields()
                                    }
                                }
                                // Ratio: a STYLE choice from the user's named presets
                                // (Ristretto / Normale / Lungo), the same tap-to-choose
                                // control as Brew Settings' Ratio row. "Pick…" when
                                // unset so the presets are discoverable.
                                ColumnLayout {
                                    id: ratioField
                                    visible: !wizardPage.isHotWaterTea && !wizardPage.isTeaDrink
                                    // The typed-value API the rest of the page uses
                                    // (syncDerivedYieldFields, save map, applyRecipeMap).
                                    property string text: ""
                                    readonly property double _r: parseFloat(text) || 0
                                    Layout.preferredWidth: Theme.scaled(120)
                                    // Load-bearing: the tap control is a bare Rectangle
                                    // (implicitWidth 0), so a crowded row would shrink it to
                                    // nothing and elide the value to "…". Fits "1:2.5" +
                                    // the edit icon.
                                    Layout.minimumWidth: Theme.scaled(96)
                                    spacing: Theme.scaled(4)
                                    Label {
                                        text: TranslationManager.translate("recipes.composer.ratioLabel", "Ratio")
                                        font: Theme.captionFont
                                        color: Theme.textSecondaryColor
                                        Accessible.ignored: true
                                    }
                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: Theme.scaled(40)
                                        radius: Theme.scaled(8)
                                        color: wizardRatioMa.pressed ? Qt.darker(Theme.backgroundColor, 1.1) : "transparent"
                                        border.width: 1
                                        border.color: Theme.textSecondaryColor
                                        opacity: wizardPage.fYieldMode === "ratio" ? 1.0 : 0.55
                                        Accessible.role: Accessible.Button
                                        Accessible.name: TranslationManager.translate(
                                            "recipes.composer.chooseNamedRatio", "Choose a named brew ratio")
                                            + (ratioField._r > 0 ? ". 1:" + ratioField._r.toFixed(1) : "")
                                        Accessible.focusable: true
                                        Accessible.onPressAction: wizardRatioPicker.open()
                                        RowLayout {
                                            anchors.fill: parent
                                            anchors.leftMargin: Theme.spacingSmall
                                            anchors.rightMargin: Theme.spacingSmall
                                            spacing: Theme.scaled(2)
                                            Text {
                                                Layout.fillWidth: true
                                                text: ratioField._r > 0
                                                    ? "1:" + ratioField._r.toFixed(1)
                                                    : TranslationManager.translate("recipes.composer.pickRatio", "Pick…")
                                                font: Theme.bodyFont
                                                color: ratioField._r > 0 ? Theme.textColor : Theme.textSecondaryColor
                                                horizontalAlignment: Text.AlignHCenter
                                                elide: Text.ElideRight
                                                Accessible.ignored: true
                                            }
                                            ColoredIcon {
                                                source: "qrc:/icons/edit.svg"
                                                iconWidth: Theme.scaled(14)
                                                iconHeight: Theme.scaled(14)
                                                iconColor: Theme.primaryColor
                                                Accessible.ignored: true
                                            }
                                        }
                                        MouseArea {
                                            id: wizardRatioMa
                                            anchors.fill: parent
                                            cursorShape: Qt.PointingHandCursor
                                            onClicked: wizardRatioPicker.open()
                                        }
                                    }
                                }
                                // Coffee drinks: temperature as an OFFSET on the
                                // profile (shot-plan semantics). Tea: absolute.
                                ColumnLayout {
                                    visible: !wizardPage.isTeaDrink
                                    Layout.fillWidth: true
                                    spacing: Theme.scaled(4)
                                    // The RESULTING temperature beside the caption (#1604):
                                    // "+2°" alone gives no target. On the caption row, not
                                    // below the stepper, so this column stays as tall as
                                    // Dose/Yield/Ratio and the inputs align.
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: Theme.scaled(6)
                                        Label {
                                            text: TranslationManager.translate("recipes.composer.tempOffsetLabel", "Temp offset")
                                            font: Theme.captionFont
                                            color: Theme.textSecondaryColor
                                            Accessible.ignored: true
                                        }
                                        // formatForSteps with the picked profile's frames: the
                                        // wizard edits an arbitrary profile, not the machine's
                                        // current one. baselineShiftC shifts every frame by
                                        // fTempDeltaC; hasOverride is false because its signed
                                        // tag would repeat the stepper below.
                                        Text {
                                            visible: wizardPage.fProfileTempC > 0
                                            Layout.fillWidth: true
                                            text: {
                                                // Theme reads the unit in QML so this
                                                // binding updates on a °C/°F switch.
                                                return "→ " + TemperatureDisplay.formatForSteps(
                                                    wizardPage.fProfileStepTemps,
                                                    wizardPage.fProfileTempC,
                                                    false,
                                                    wizardPage.fProfileTempC,
                                                    Theme.tempIsFahrenheit(),
                                                    wizardPage.fTempDeltaC)
                                            }
                                            font.family: Theme.bodyFont.family
                                            font.pixelSize: Theme.captionFont.pixelSize
                                            font.italic: true
                                            elide: Text.ElideRight
                                            color: Math.abs(wizardPage.fTempDeltaC) > 0.1
                                                ? Theme.temperatureColor : Theme.textSecondaryColor
                                            Accessible.role: Accessible.StaticText
                                            Accessible.name: text
                                        }
                                    }
                                    ValueInput {
                                        Layout.preferredWidth: Theme.scaled(190)
                                        enabled: wizardPage.fProfileTempC > 0
                                        readonly property real displayDelta: Theme.cDeltaToDisplay(wizardPage.fTempDeltaC)
                                        value: displayDelta
                                        from: wizardPage.fProfileTempC > 0
                                            ? Theme.cDeltaToDisplay(70 - wizardPage.fProfileTempC) : -10
                                        to: wizardPage.fProfileTempC > 0
                                            ? Theme.cDeltaToDisplay(100 - wizardPage.fProfileTempC) : 10
                                        stepSize: 1
                                        decimals: 0
                                        suffix: "°"
                                        displayText: (displayDelta > 0 ? "+" : "") + displayDelta.toFixed(0) + "°"
                                        valueColor: Math.abs(wizardPage.fTempDeltaC) > 0.1 ? Theme.temperatureColor : Theme.textSecondaryColor
                                        accentColor: Theme.temperatureColor
                                        accessibleName: TranslationManager.translate("recipes.composer.tempOffsetAccessible", "Brew temperature offset")
                                        onValueModified: function(newValue) {
                                            wizardPage.fTempDeltaC = Theme.displayToCDelta(newValue)
                                            wizardPage._detailsUserEdited = true
                                        }
                                    }
                                }
                                NumberField {
                                    // Portafilter tea only: an ABSOLUTE steep temperature,
                                    // converted to the stored offset. Hot-water tea's
                                    // temperature belongs to the water vessel (recipe-model).
                                    // Disabled when the profile can't be resolved: the save
                                    // path then keeps the stored offset, so input here would
                                    // be silently discarded.
                                    visible: wizardPage.isTeaDrink && !wizardPage.isHotWaterTea
                                    enabled: wizardPage.fProfileTempC > 0
                                    Layout.preferredWidth: Theme.scaled(120)
                                    label: TranslationManager.translate("recipes.wizard.teaTemp", "Temp (°C)")
                                    text: wizardPage.fTeaTempC > 0 ? String(Math.round(wizardPage.fTeaTempC)) : ""
                                    onEdited: function(newText) {
                                        wizardPage.fTeaTempC = parseFloat(newText) || 0
                                        wizardPage._detailsUserEdited = true
                                    }
                                }
                            }
                            // Only this card reverts: the others have no canonical source.
                            AccessibleButton {
                                visible: wizardPage.fProfileTitle !== ""
                                Layout.alignment: Qt.AlignRight
                                height: Theme.scaled(36)
                                _customFontSize: Theme.captionFont.pixelSize
                                leftPadding: Theme.scaled(10)
                                rightPadding: Theme.scaled(10)
                                text: TranslationManager.translate("recipes.wizard.resetToProfile", "Reset to profile")
                                accessibleName: TranslationManager.translate(
                                    "recipes.wizard.accessible.resetToProfile",
                                    "Reset dose, yield, and temperature to the profile's values")
                                onClicked: wizardPage.resetNumbersToProfile()
                            }
                        }

                        // Equipment BEFORE grind: the rpm field depends on the chosen
                        // grinder's rpm capability, so the user sees the choice before
                        // the field it gates (fix-recipe-grind-integrity).
                        SectionCard {
                            visible: wizardPage._detailsPage === "equipment"
                            title: TranslationManager.translate("recipes.composer.sectionEquipment", "Equipment")
                            Label {
                                Layout.fillWidth: true
                                text: TranslationManager.translate("recipes.wizard.equipmentHint",
                                      "Prefilled from the gear you last used for this drink — pick a "
                                      + "different package only if this recipe uses another grinder or basket.")
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                wrapMode: Text.WordWrap
                            }
                            // Inline tiles (no dialog); "None" clears the link, and
                            // picking one moves on.
                            Flow {
                                Layout.fillWidth: true
                                spacing: Theme.spacingMedium
                                Repeater {
                                    model: wizardPage.equipmentTileModel()
                                    delegate: ChoiceTile {
                                        id: equipmentTile
                                        required property var modelData

                                        readonly property bool isNone: equipmentTile.modelData.isNone === true
                                        readonly property string grinder:
                                            ((equipmentTile.modelData.grinderBrand || "") + " " + (equipmentTile.modelData.grinderModel || "")).trim()
                                        readonly property string basket:
                                            ((equipmentTile.modelData.basketBrand || "") + " " + (equipmentTile.modelData.basketModel || "")).trim()
                                        title: isNone ? trNone.text
                                            : (equipmentTile.modelData.name || grinder || basket)
                                        meta: {
                                            if (isNone) return ""
                                            var parts = []
                                            if (grinder !== "" && grinder !== title) parts.push(grinder)
                                            if (basket !== "") parts.push(basket)
                                            return parts.join(" · ")
                                        }
                                        selected: isNone
                                            ? wizardPage.fEquipmentId <= 0
                                            : equipmentTile.modelData.id === wizardPage.fEquipmentId
                                        onChosen: {
                                            wizardPage.selectEquipment(isNone ? null : equipmentTile.modelData)
                                            wizardPage.detailsContinue()
                                        }
                                    }
                                }
                            }
                        }

                        SectionCard {
                            id: grindCard
                            visible: wizardPage.showSavedGrind && wizardPage._detailsPage === "numbers"
                            collapsible: false
                            title: TranslationManager.translate("recipes.composer.grindLabel", "Grind")
                            Label {
                                visible: wizardPage.hasBean
                                Layout.fillWidth: true
                                text: TranslationManager.translate("recipes.wizard.grindHistoryHelp",
                                      "This recipe's own grind. "
                                      + "Adjusting the grind while this recipe is selected keeps it up "
                                      + "to date.")
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                wrapMode: Text.WordWrap
                            }
                            Label {
                                visible: wizardPage._grindDefaultContext !== ""
                                         || wizardPage._grindDefaultSource === "ugs"
                                Layout.fillWidth: true
                                text: wizardPage._grindDefaultSource === "ugs"
                                      ? TranslationManager.translate("recipes.wizard.grindHistoryUgs",
                                            "No shots of this bean with this profile on this grinder yet. Starting from the suggestion below.")
                                      : (wizardPage._grindDefaultSource === "grinderProfile"
                                       ? TranslationManager.translate("recipes.wizard.grindHistoryGrinderProfile",
                                             "No shots of this bean with this profile on this grinder yet. Starting from its last grind with this profile: %1")
                                       : wizardPage._grindDefaultSource === "grinder"
                                       ? TranslationManager.translate("recipes.wizard.grindHistoryGrinder",
                                             "No shots with this profile on this grinder yet. Starting from its last grind: %1")
                                       : TranslationManager.translate("recipes.wizard.grindHistoryContext",
                                             "Last used with: %1")).arg(wizardPage._grindDefaultContext)
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                wrapMode: Text.WordWrap
                            }
                            // The knowledge-base grind hint as a callout.
                            Rectangle {
                                visible: wizardPage.grindHint !== "" || wizardPage._hasGrindSuggestion
                                Layout.fillWidth: true
                                implicitHeight: grindHintRow.implicitHeight + 2 * Theme.spacingSmall
                                radius: Theme.scaled(8)
                                color: Qt.alpha(Theme.primaryColor, 0.10)
                                RowLayout {
                                    id: grindHintRow
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.leftMargin: Theme.spacingSmall
                                    anchors.rightMargin: Theme.spacingSmall
                                    spacing: Theme.spacingSmall
                                    ColoredIcon {
                                        Layout.alignment: Qt.AlignTop
                                        source: "qrc:/icons/info.svg"
                                        iconWidth: Theme.scaled(18)
                                        iconHeight: Theme.scaled(18)
                                        iconColor: Theme.primaryColor
                                        Accessible.ignored: true
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: wizardPage._hasGrindSuggestion ? wizardPage.grindSuggestionText
                                                                             : wizardPage.grindHint
                                        font: Theme.captionFont
                                        color: Theme.textColor
                                        wrapMode: Text.WordWrap
                                        Accessible.role: Accessible.StaticText
                                        Accessible.name: text
                                    }
                                    // Tap to accept. It fills the field by itself only as a
                                    // new recipe's default (applyGrindDefault).
                                    AccessibleButton {
                                        // Also when only the RPM differs: Use pins it too.
                                        visible: wizardPage._hasGrindSuggestion
                                                 && (wizardPage.fGrind.trim() !== wizardPage.grindSuggestion.setting
                                                     || (Number(wizardPage.grindSuggestion.startRpm || 0) > 0
                                                         && wizardPage.fRpmPinned !== Number(wizardPage.grindSuggestion.startRpm)))
                                        // A refresh keeps the old number on screen until the new one lands.
                                        enabled: !wizardPage._grindSuggestionRequest.pending
                                        Layout.alignment: Qt.AlignVCenter
                                        _customFontSize: Theme.captionFont.pixelSize
                                        text: TranslationManager.translate("recipes.wizard.grindSuggestion.use", "Use %1")
                                                  .arg(wizardPage.grindSuggestion.setting || "")
                                        accessibleName: text
                                        onClicked: {
                                            wizardPage.fGrind = wizardPage.grindSuggestion.setting
                                            // A setting at another RPM is a different grind.
                                            const rpm = Number(wizardPage.grindSuggestion.startRpm || 0)
                                            if (rpm > 0) wizardPage.fRpmPinned = rpm
                                            wizardPage._grindUserEdited = true
                                            wizardPage._grindDefaultContext = ""
                                            wizardPage._grindDefaultSource = ""
                                            wizardPage._detailsUserEdited = true
                                        }
                                    }
                                }
                            }
                            // One tap-to-open control for grind and rpm; context is the
                            // RECIPE's package, never the active grinder.
                            GrindField {
                                Layout.fillWidth: true
                                presentation: "field"
                                grinderBrand: wizardPage.fEquipmentGrinderBrand
                                grinderModel: wizardPage.fEquipmentGrinderModel
                                grindSetting: wizardPage.fGrind
                                rpmValue: wizardPage.fRpmPinned
                                accessibleName: TranslationManager.translate("recipes.composer.grindLabel", "Grind")
                                onGrindCommitted: function(v) {
                                    wizardPage.fGrind = v
                                    wizardPage._grindUserEdited = true
                                    wizardPage._grindDefaultContext = ""
                                    wizardPage._grindDefaultSource = ""
                                    wizardPage._detailsUserEdited = true
                                }
                                onRpmCommitted: function(rpm) {
                                    wizardPage.fRpmPinned = rpm
                                    wizardPage._grindUserEdited = true
                                    wizardPage._grindDefaultContext = ""
                                    wizardPage._grindDefaultSource = ""
                                    wizardPage._detailsUserEdited = true
                                }
                            }
                            AccessibleButton {
                                visible: wizardPage.fRpmPinned > 0 && !wizardPage.fEquipmentRpmCapable
                                text: TranslationManager.translate("recipes.wizard.clearSavedRpm", "Remove saved RPM (%1)").arg(wizardPage.fRpmPinned)
                                accessibleName: text
                                onClicked: {
                                    wizardPage.fRpmPinned = 0
                                    wizardPage._grindUserEdited = true
                                    wizardPage._grindDefaultContext = ""
                                    wizardPage._grindDefaultSource = ""
                                    wizardPage._detailsUserEdited = true
                                }
                            }
                        }

                        // Milk block (latte template, or added on the summary). No
                        // milk-weight capture: milk is weighed each time you steam.
                        SectionCard {
                            visible: (wizardPage.fHasMilk || wizardPage.legacySteamSettings) && wizardPage._detailsPage === "steam"
                            title: TranslationManager.translate("recipes.composer.sectionSteam", "Steam")
                            Label {
                                Layout.fillWidth: true
                                text: TranslationManager.translate("recipes.composer.pitcherHeatHint",
                                      "Pick the pitcher you steam this drink with — its preset sets the "
                                      + "steam time and flow. You'll weigh the milk when you steam. With "
                                      + "Let the recipe decide on, heating starts at selection unless you choose to wait for the shot on the summary. "
                                      + "Pick Heater off to keep the boiler cold.")
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                wrapMode: Text.WordWrap
                            }
                            // Pitcher tiles, like equipment: picking one moves on.
                            Flow {
                                Layout.fillWidth: true
                                spacing: Theme.spacingMedium
                                Repeater {
                                    model: wizardPage.pitcherTileModel()
                                    delegate: ChoiceTile {
                                        id: pitcherTile
                                        required property var modelData

                                        title: wizardPage.pitcherTileTitle(pitcherTile.modelData)
                                        meta: wizardPage.pitcherTileMeta(pitcherTile.modelData)
                                        iconSource: "qrc:/icons/pitcher.svg"
                                        selected: pitcherTile.modelData.disabled === true
                                            ? wizardPage.fHeaterOff
                                            : (!wizardPage.fHeaterOff
                                               && RecipeContext.presetNamed(pitcherTile.modelData, wizardPage.fPitcherName))
                                        onChosen: {
                                            wizardPage.selectPitcher(pitcherTile.modelData)
                                            wizardPage.detailsContinue()
                                        }
                                    }
                                }
                            }
                        }

                        // Hot-water block (americano/long black/hot-water tea
                        // templates, or added on the summary).
                        SectionCard {
                            visible: (wizardPage.fHasWater || wizardPage.legacyWaterSettings) && wizardPage._detailsPage === "water"
                            title: TranslationManager.translate("recipes.composer.sectionHotWater", "Hot water")
                            // Order BEFORE the vessel: the vessel tile moves on by itself,
                            // so the order is offered while the user is still here.
                            ColumnLayout {
                                // A drink with BOTH milk and water pours the water first, so
                                // no order choice. Gated on the blocks, not fDrinkType: the
                                // summary's "Add milk" adds milk without rewriting the type.
                                visible: !wizardPage.isHotWaterTea
                                    && !(wizardPage.fHasMilk && wizardPage.fHasWater)
                                Layout.fillWidth: true
                                spacing: Theme.spacingSmall
                                Label {
                                    text: TranslationManager.translate("recipes.composer.waterOrder", "When to add the water")
                                    font: Theme.captionFont
                                    color: Theme.textSecondaryColor
                                    Accessible.ignored: true
                                }
                                Flow {
                                    Layout.fillWidth: true
                                    spacing: Theme.spacingMedium
                                    ChoiceTile {
                                        title: TranslationManager.translate("recipes.composer.waterAfter", "After espresso (Americano)")
                                        selected: wizardPage.fWaterOrder !== "before"
                                        onChosen: wizardPage.setWaterOrder("after")
                                    }
                                    ChoiceTile {
                                        title: TranslationManager.translate("recipes.composer.waterBefore", "Before espresso (long black)")
                                        selected: wizardPage.fWaterOrder === "before"
                                        onChosen: wizardPage.setWaterOrder("before")
                                    }
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                text: TranslationManager.translate("recipes.wizard.vesselHint",
                                      "Pick the vessel this drink is poured into — its preset sets the "
                                      + "water amount and temperature.")
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                wrapMode: Text.WordWrap
                                Accessible.role: Accessible.StaticText
                                Accessible.name: text
                            }
                            RowLayout {
                                AccessibleButton {
                                    text: TranslationManager.translate("water.vessel.add", "Add vessel")
                                    accessibleName: text
                                    onClicked: wizardPage.editRecipeVessel(true)
                                }
                                AccessibleButton {
                                    visible: wizardPage.fVesselName !== ""
                                    text: TranslationManager.translate("water.vessel.edit", "Edit vessel")
                                    accessibleName: text
                                    onClicked: wizardPage.editRecipeVessel(false)
                                }
                            }
                            // Vessel tiles, like the pitchers: picking one moves on.
                            Flow {
                                Layout.fillWidth: true
                                spacing: Theme.spacingMedium
                                Repeater {
                                    model: wizardPage.vesselTileModel()
                                    delegate: ChoiceTile {
                                        id: vesselTile
                                        required property var modelData

                                        title: vesselTile.modelData.name || ""
                                        meta: wizardPage.vesselTileMeta(vesselTile.modelData)
                                        iconSource: wizardPage.vesselTileIcon(vesselTile.modelData)
                                        selected: RecipeContext.presetNamed(vesselTile.modelData, wizardPage.fVesselName)
                                        onChosen: {
                                            wizardPage.selectVessel(vesselTile.modelData)
                                            wizardPage.detailsContinue()
                                        }
                                    }
                                }
                            }
                            Label {
                                visible: (RecipeContext.preferences.waterVesselPresets || []).length === 0
                                Layout.fillWidth: true
                                text: TranslationManager.translate("recipes.wizard.noVessels",
                                      "No water vessels saved yet — use Add vessel to create one.")
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                wrapMode: Text.WordWrap
                                Accessible.role: Accessible.StaticText
                                Accessible.name: text
                            }
                        }

                    }
                    }
                }

                // ===== Step 5: summary — the edit page =====
                // Pinned header (name + Cancel/Save + errors) above the scrolling
                // body, as on the details step.
                ColumnLayout {
                    onVisibleChanged: if (visible) summaryCancel.forceActiveFocus()
                    spacing: Theme.spacingSmall

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: Theme.spacingSmall
                        spacing: Theme.spacingMedium
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Theme.scaled(4)
                            RecipeNameEditor {
                                id: recipeNameEditor
                                nextFocusItem: summaryCancel
                                Layout.fillWidth: true
                                controlStyle: recipeNameControlStyle
                                labelText: TranslationManager.translate(
                                    "recipes.composer.nameLabel", "Recipe name") + " *"
                                placeholderText: TranslationManager.translate(
                                    "recipes.composer.namePlaceholder", "e.g. Morning cappuccino")
                                conflictText: TranslationManager.translate("recipes.dialog.nameInUse",
                                    "That name is already in use — choose a different name.")
                                nameConflict: wizardPage.nameInUse
                                fieldAccessibleName: TranslationManager.translate(
                                    "recipes.composer.nameLabel", "Recipe name")
                                captionFont: Theme.captionFont
                                conflictColor: Theme.warningColor
                                accessibilityMode: AccessibilityManager.enabled
                                onKeyboardShowRequested: Keyboard.show()
                                onKeyboardHideRequested: Keyboard.hide()
                            }
                        }
                        AccessibleButton {
                            id: summaryCancel
                            activeFocusOnTab: true
                            KeyNavigation.tab: summarySave
                            Layout.alignment: Qt.AlignBottom
                            text: TranslationManager.translate("common.cancel", "Cancel")
                            accessibleName: TranslationManager.translate("recipes.composer.accessible.cancel", "Cancel recipe editing")
                            onClicked: wizardPage.requestExit()
                        }
                        AccessibleButton {
                            id: summarySave
                            activeFocusOnTab: true
                            KeyNavigation.tab: drinkRow.tap
                            Layout.alignment: Qt.AlignBottom
                            primary: true
                            enabled: wizardPage.canSave
                            text: TranslationManager.translate("common.save", "Save")
                            accessibleName: TranslationManager.translate("recipes.composer.accessible.save", "Save the recipe")
                            onClicked: wizardPage.save()
                        }
                    }

                    // Pinned with the header so a save failure is never
                    // hidden below the scroll.
                    Label {
                        visible: wizardPage.errorMessage !== ""
                        Layout.fillWidth: true
                        text: wizardPage.errorMessage
                        font: Theme.bodyFont
                        color: Theme.errorColor
                        wrapMode: Text.WordWrap
                        Accessible.role: Accessible.StaticText
                        Accessible.name: text
                    }

                    Flickable {
                        id: summaryScroll
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        contentHeight: summaryColumn.implicitHeight + Theme.scaled(24)
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                    ColumnLayout {
                        id: summaryColumn
                        width: parent.width
                        spacing: Theme.spacingMedium

                        // WYSIWYG hero: the same card the Recipes page renders (design D4).
                        RecipeDrinkCard {
                            Layout.fillWidth: true
                            recipe: wizardPage.previewMap
                            active: false
                            profileTempC: wizardPage.fProfileTempC
                            profileYieldG: wizardPage.fProfileYieldG
                            profileStepTemps: wizardPage.fProfileStepTemps
                            imageKey: BeanUiService.bagImageKey(wizardPage.fBagId, wizardPage.fBeanBaseId)
                        }

                        GridLayout {
                            Layout.fillWidth: true
                            columns: wizardPage.width >= Theme.scaled(720) ? 2 : 1
                            columnSpacing: Theme.spacingMedium
                            rowSpacing: Theme.spacingMedium

                        SummaryRow {
                            id: drinkRow
                            nextControl: beanRow.tap
                            label: TranslationManager.translate("recipes.wizard.rowDrink", "Drink")
                            value: wizardPage.fDrinkType !== ""
                                ? wizardPage.drinkTypeLabel(wizardPage.fDrinkType) : "—"
                            step: "drink"
                        }
                        SummaryRow {
                            id: beanRow
                            nextControl: profileSummaryRow.tap
                            label: wizardPage.isTeaDrink
                                ? TranslationManager.translate("recipes.wizard.rowTea", "Tea")
                                : TranslationManager.translate("recipes.wizard.rowBean", "Bean")
                            showThumbnail: wizardPage.hasBean
                            thumbnailKey: BeanUiService.bagImageKey(wizardPage.fBagId, wizardPage.fBeanBaseId)
                            thumbnailLink: wizardPage.bagImageLink()
                            thumbnailFallback: wizardPage.fCoffee
                            thumbnailIcon: wizardPage.isTeaDrink
                                ? "qrc:/icons/tea.svg" : "qrc:/icons/coffeebeans.svg"
                            value: wizardPage.hasBean
                                ? wizardPage.summaryBeanValue()
                                : (wizardPage.isTeaDrink ? trNoTea.text : trNoBean.text)
                            step: "bean"
                        }
                        SummaryRow {
                            id: profileSummaryRow
                            nextControl: knowledgeAction
                            visible: !wizardPage.isHotWaterTea
                            label: TranslationManager.translate("recipes.wizard.rowProfile", "Profile")
                            value: wizardPage.summaryProfileValue()
                            accessibleValue: wizardPage.fProfileTitle !== "" ? wizardPage.fProfileTitle : "—"
                            step: "profile"
                            // The profile tiles' KB popup and Profile Info page, reachable
                            // from the summary.
                            headerActions: RowLayout {
                                spacing: Theme.spacingSmall
                                readonly property string profileFilename:
                                    wizardPage.fProfileTitle !== ""
                                        ? ProfileService.findProfileByTitle(wizardPage.fProfileTitle) : ""
                                readonly property bool hasKb: {
                                    if (wizardPage.fProfileTitle === "") return false
                                    var info = ProfileService.profileCatalogInfoForTitle(wizardPage.fProfileTitle)
                                    return info && info.hasKnowledgeBase === true
                                }
                                ColoredIcon {
                                    visible: parent.hasKb
                                    source: "qrc:/icons/sparkle.svg"
                                    iconWidth: Theme.scaled(18)
                                    iconHeight: Theme.scaled(18)
                                    iconColor: knowledgeAction.activeFocus ? Theme.focusColor : Theme.textSecondaryColor
                                    Accessible.ignored: true
                                    AccessibleMouseArea {
                                        id: knowledgeAction
                                        activeFocusOnTab: true
                                        KeyNavigation.tab: profileInfoAction
                                        Keys.onReturnPressed: knowledgeAction.accessibleClicked()
                                        Keys.onSpacePressed: knowledgeAction.accessibleClicked()
                                        onActiveFocusChanged: if (activeFocus) wizardPage.showSummaryControl(profileSummaryRow)
                                        anchors.fill: parent
                                        anchors.margins: Theme.scaled(-6)
                                        accessibleName: TranslationManager.translate(
                                            "profileselector.accessible.view_knowledge",
                                            "View AI knowledge base")
                                        accessibleItem: parent
                                        onAccessibleClicked:
                                            wizardKnowledgeDialog.openFor(wizardPage.fProfileTitle)
                                    }
                                }
                                ProfileInfoButton {
                                    id: profileInfoAction
                                    activeFocusOnTab: true
                                    KeyNavigation.tab: equipmentSummaryRow.tap
                                    Keys.onReturnPressed: profileInfoAction.clicked()
                                    Keys.onSpacePressed: profileInfoAction.clicked()
                                    onActiveFocusChanged: if (activeFocus) wizardPage.showSummaryControl(profileSummaryRow)
                                    visible: parent.profileFilename !== ""
                                    Layout.preferredWidth: Theme.scaled(26)
                                    Layout.preferredHeight: Theme.scaled(26)
                                    buttonSize: Theme.scaled(26)
                                    profileFilename: parent.profileFilename
                                    profileName: wizardPage.fProfileTitle
                                    onClicked: AppShell.profileInfoRequested(parent.profileFilename, wizardPage.fProfileTitle)
                                }
                            }
                        }
                        // Equipment ABOVE the numbers: the rpm field is gated by the
                        // grinder's capability, matching the walk order.
                        SummaryRow {
                            id: equipmentSummaryRow
                            nextControl: numbersRow.tap
                            label: TranslationManager.translate("recipes.composer.sectionEquipment", "Equipment")
                            // Text fallback while no package is resolved.
                            value: wizardPage.fEquipmentId > 0 ? wizardPage.fEquipmentName : trNone.text
                            accessibleValue: value
                            step: "details"
                            detailsPage: "equipment"
                            // A resolved package renders through EquipmentSummary, minus
                            // its recipe-owned grind/rpm.
                            contentComponent: (wizardPage.fEquipmentId > 0
                                && wizardPage._selectedPackage
                                && wizardPage._selectedPackage.id === wizardPage.fEquipmentId)
                                ? equipmentSummaryComponent : null
                        }
                        SummaryRow {
                            id: numbersRow
                            nextControl: steamRow.tap
                            label: wizardPage.showSavedGrind
                                ? TranslationManager.translate("recipes.wizard.rowDoseYieldTempGrind", "Dose, yield, temp & grind")
                                : TranslationManager.translate("recipes.wizard.rowDoseYieldTemp", "Dose, yield & temp")
                            value: wizardPage.summaryDetailsValue()
                            step: "details"
                            detailsPage: "numbers"
                        }
                        // Every stored block gets a visible row: a latte's
                        // milk shows ON the summary, not only behind an edit.
                        SummaryRow {
                            id: steamRow
                            nextControl: waitForShotSwitch
                            visible: wizardPage.fHasMilk || wizardPage.legacySteamSettings
                            label: wizardPage.legacySteamSettings
                                ? TranslationManager.translate("recipes.wizard.savedSteam", "Saved steam settings (milk off)")
                                : TranslationManager.translate("recipes.wizard.rowSteam", "Steam / milk")
                            value: {
                                var parts = []
                                if (wizardPage.fHeaterOff)
                                    parts.push(SteamLabels.heaterOffName)
                                else if (wizardPage.fPitcherName !== "")
                                    parts.push(wizardPage.fPitcherName)
                                if (wizardPage.fMilkWeightG > 0)
                                    parts.push(TranslationManager.translate(
                                        "recipes.list.milkWeight", "%1g milk").arg(wizardPage.fMilkWeightG))
                                if (wizardPage.legacySteamSettings) {
                                    if (wizardPage.fPitcherDurationSec > 0) parts.push(wizardPage.fPitcherDurationSec + "s")
                                    if (wizardPage.fPitcherFlow > 0)
                                        parts.push(TranslationManager.translate("recipes.wizard.savedFlow", "flow %1").arg(wizardPage.fPitcherFlow))
                                    if (wizardPage.fPitcherTemperatureC > 0)
                                        parts.push(Theme.formatTemperature(wizardPage.fPitcherTemperatureC, 0))
                                }
                                return parts.length > 0 ? parts.join(" · ") : "—"
                            }
                            step: "details"
                            detailsPage: "steam"
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            // As the cards (whose implicit width is 0): the switch and hint
                            // report their unwrapped text width, which would claim the column.
                            Layout.preferredWidth: 0
                            visible: steamRow.visible && !wizardPage.fHeaterOff
                                && wizardPage.fPitcherName !== "" && wizardPage.fProfileTitle !== ""
                            StyledSwitch {
                                id: waitForShotSwitch
                                Layout.fillWidth: true
                                activeFocusOnTab: true
                                KeyNavigation.tab: waterRow.tap
                                onActiveFocusChanged: if (activeFocus) wizardPage.showSummaryControl(parent)
                                text: TranslationManager.translate("recipes.wizard.waitForShot", "Wait until the first shot to heat steam")
                                accessibleName: text
                                Accessible.description: delayHint.visible ? delayHint.text : ""
                                checked: wizardPage.fWaitForShot
                                onToggled: {
                                    wizardPage._steamChoiceEdited = true
                                    wizardPage.fWaitForShot = checked
                                }
                                FocusIndicator {}
                            }
                            Label {
                                id: delayHint
                                Layout.fillWidth: true
                                visible: SettingsPreferencesService.preferences["brew.letRecipeDecide"] === false
                                text: TranslationManager.translate("recipes.wizard.enableRecipeHeating",
                                    "To use this delay, turn on Let the recipe decide in Machine settings.")
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                wrapMode: Text.WordWrap
                                Accessible.ignored: true
                            }
                        }
                        SummaryRow {
                            id: waterRow
                            nextControl: milkButton
                            visible: wizardPage.fHasWater || wizardPage.legacyWaterSettings
                            label: wizardPage.legacyWaterSettings
                                ? TranslationManager.translate("recipes.wizard.savedWater", "Saved water settings (water off)")
                                : TranslationManager.translate("recipes.wizard.rowHotWater", "Hot water")
                            value: {
                                var parts = []
                                if (wizardPage.fVesselName !== "")
                                    parts.push(wizardPage.fVesselName)
                                if (wizardPage.fWaterAmountMode === "ratio")
                                    parts.push(wizardPage.vesselTileMeta(wizardPage.recipeVesselSnapshot()))
                                else if (wizardPage.fVesselVolume > 0)
                                    parts.push(wizardPage.fVesselVolume
                                        + (wizardPage.fVesselMode === "volume" ? "ml" : "g"))
                                if (wizardPage.legacyWaterSettings && wizardPage.fVesselTemperatureC > 0)
                                    parts.push(Theme.formatTemperature(wizardPage.fVesselTemperatureC, 0))
                                if (wizardPage.legacyWaterSettings && wizardPage.fVesselFlowRate > 0)
                                    parts.push(TranslationManager.translate("recipes.wizard.savedFlow", "flow %1").arg(wizardPage.fVesselFlowRate))
                                if (!wizardPage.isHotWaterTea)
                                    parts.push(wizardPage.fWaterOrder === "before"
                                        ? TranslationManager.translate("recipes.wizard.waterBeforeShort", "before the espresso")
                                        : TranslationManager.translate("recipes.wizard.waterAfterShort", "after the espresso"))
                                return parts.length > 0 ? parts.join(" · ") : "—"
                            }
                            step: "details"
                            detailsPage: "water"
                        }
                        }

                        // Template escape hatches: any block combination the
                        // model allows stays expressible.
                        Flow {
                            Layout.fillWidth: true
                            Layout.topMargin: Theme.spacingSmall
                            spacing: Theme.spacingMedium
                            AccessibleButton {
                                id: milkButton
                                activeFocusOnTab: true
                                KeyNavigation.tab: removeSteamButton
                                onActiveFocusChanged: if (activeFocus) wizardPage.showSummaryControl(milkButton)
                                text: wizardPage.fHasMilk
                                    ? TranslationManager.translate("recipes.wizard.removeMilk", "Remove milk")
                                    : TranslationManager.translate("recipes.wizard.addMilk", "Add milk")
                                accessibleName: text
                                onClicked: {
                                    wizardPage.setMilkIncluded(!wizardPage.fHasMilk)
                                    if (wizardPage.fHasMilk) {
                                        wizardPage._detailsPage = "steam"
                                        wizardPage.openStep("details")
                                    }
                                }
                            }
                            AccessibleButton {
                                id: removeSteamButton
                                activeFocusOnTab: true
                                KeyNavigation.tab: waterButton
                                onActiveFocusChanged: if (activeFocus) wizardPage.showSummaryControl(removeSteamButton)
                                visible: wizardPage.legacySteamSettings
                                text: TranslationManager.translate("recipes.wizard.removeSavedSteam", "Remove saved steam settings")
                                accessibleName: text
                                onClicked: {
                                    wizardPage._steamChoiceEdited = true
                                    wizardPage._steamRemoved = true
                                }
                            }
                            AccessibleButton {
                                id: waterButton
                                activeFocusOnTab: true
                                KeyNavigation.tab: removeWaterButton
                                onActiveFocusChanged: if (activeFocus) wizardPage.showSummaryControl(waterButton)
                                text: wizardPage.fHasWater
                                    ? TranslationManager.translate("recipes.wizard.removeWater", "Remove hot water")
                                    : TranslationManager.translate("recipes.wizard.addWater", "Add hot water")
                                accessibleName: text
                                onClicked: {
                                    wizardPage.setWaterIncluded(!wizardPage.fHasWater)
                                    if (wizardPage.fHasWater) {
                                        wizardPage._detailsPage = "water"
                                        wizardPage.openStep("details")
                                    }
                                }
                            }
                            AccessibleButton {
                                id: removeWaterButton
                                activeFocusOnTab: true
                                KeyNavigation.tab: recipeNameEditor.inputField
                                onActiveFocusChanged: if (activeFocus) wizardPage.showSummaryControl(removeWaterButton)
                                visible: wizardPage.legacyWaterSettings
                                text: TranslationManager.translate("recipes.wizard.removeSavedWater", "Remove saved water settings")
                                accessibleName: text
                                onClicked: { wizardPage._waterChoiceEdited = true; wizardPage._waterRemoved = true }
                            }
                        }
                    }
                    }
                }
            }
        }
    }

    // Create-a-bag ON the bean step (add-recipe-wizard-tea), in the right kind
    // mode. The created bag becomes the active bag (inventory context, as on the
    // Beans page) and is selected as this recipe's bean.
    ChangeBeansDialog {
        id: wizardBeansDialog
        context: "inventory"
        onBagSelected: function(bagId, bag) {
            if (wizardPage.currentStep === "bean")
                wizardPage.selectBean(bag)
        }
    }

    // Opened from the Profile summary card's sparkle.
    ProfileKnowledgeDialog {
        id: wizardKnowledgeDialog
    }

    // Grind setting and rpm are deliberately not passed: they are recipe-owned
    // and appear on the Details card.
    Component {
        id: equipmentSummaryComponent
        EquipmentSummary {
            grinderName: wizardPage._selectedPackage.name || ""
            grinderBrand: wizardPage._selectedPackage.grinderBrand || ""
            grinderModel: wizardPage._selectedPackage.grinderModel || ""
            grinderBurrs: wizardPage._selectedPackage.grinderBurrs || ""
            basketBrand: wizardPage._selectedPackage.basketBrand || ""
            basketModel: wizardPage._selectedPackage.basketModel || ""
            puckPrepCanonical: wizardPage._selectedPackage.puckPrepCanonical || ""
        }
    }

    // Closing it (Esc / tap outside) keeps editing.
    UnsavedChangesDialog {
        id: exitDialog
        itemType: "recipe"
        showSaveAs: false
        onLeaveCancelled: AppShell.browserBackCancelled()
        canSave: wizardPage.canSave
        onDiscardClicked: AppShell.backRequested()
        onSaveClicked: wizardPage.save()
    }

    BottomBar {
        barColor: "transparent"
        onBackClicked: wizardPage.goBackOneStep()
    }

    WaterVesselDialog {
        id: recipeVesselEditor
        recipeEditing: true
        allowRatio: !wizardPage.isHotWaterTea
        espressoTargetG: wizardPage.waterEspressoTargetG
        onSaved: function(vessel, index) {
            wizardPage.selectVessel(vessel)
            wizardPage._detailsUserEdited = true
        }
    }

    // PICK-ONLY: fills the wizard's field and anchors the ratio, never touching
    // the live session — this page designs a recipe, it does not arm the next brew.
    RatioPresetDialog {
        id: wizardRatioPicker
        pickOnly: true
        compareRatio: parseFloat(ratioField.text) || 0
        onRatioPicked: function(r) {
            ratioField.text = Number(r).toFixed(1)
            wizardPage.fYieldMode = "ratio"
            wizardPage._detailsUserEdited = true
            wizardPage.syncDerivedYieldFields()
        }
    }
}
