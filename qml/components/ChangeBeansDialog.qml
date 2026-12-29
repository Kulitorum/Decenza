// The results delegate and the manual-entry Component read `root`, `resultsList` and
// `canonicalPreviewPopup`; Bound makes them resolvable. The delegate must declare its
// injected roles (`modelData`, `index`) required, or every result renders blank at runtime.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza
import "ValueText.js" as ValueText
import "BagName.js" as BagName
import "DateUtils.js" as DateUtils

// "Change Beans" (bean-bag-inventory): one ranked search across inventory bags,
// Bean Base canonical and shot history, then a Bag Details form for non-inventory
// picks. By `context`:
//   "brew" / "inventory" / "idle"  ->  set BagService.activeBagId
//   "postShot" / "historicalShot"  ->  rewrite only that shot's snapshot
// openForEdit(bag) updates a bag row in place.
DecenzaDialog {
    id: root
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(Theme.scaled(560), parent ? parent.width * 0.95 : Theme.scaled(560))
    modal: true
    closePolicy: (_awaitingCreate || _awaitingUpdate || _selectionPending)
        ? Dialog.NoAutoClose : Dialog.CloseOnEscape
    browserBackDismissible: !_awaitingCreate && !_awaitingUpdate && !_selectionPending
    browserUnloadDirty: visible && mode === "form"
        && (_awaitingCreate || _awaitingUpdate || _selectionPending
            || JSON.stringify(formFields()) !== JSON.stringify(_openedFields))
    padding: 0

    property string context: "brew"   // "brew" | "inventory" | "idle" | "postShot" | "historicalShot"
    property var shotId: 0            // shot to retag (postShot / historicalShot)
    property string reviewSessionId: ""
    readonly property bool selectionPending: _selectionPending
    property var selectedBagId: BagService.activeBagId

    // False: a saved new bag is not made the active bag (bagSelected still fires).
    property bool activateOnSave: true

    // "search" -> ranked result list; "form" -> bag details form
    property string mode: "search"
    // "create" -> requestCreateBag on confirm; "edit" -> requestUpdateBag
    property string formMode: "create"
    // A history pick places the bean in a finished bag, so the bag's own dose,
    // yield and notes would be discarded: the form does not offer them.
    readonly property bool formHasBagOnlyFields: !(context === "historicalShot" && formMode !== "edit")
    // Bag kind (add-recipe-wizard-tea): set by the entry point, immutable after
    // creation. Tea is subtraction over the coffee form: no Visualizer canonical
    // lane (coffee-only database), no roast level or canonical link.
    property string bagKind: "coffee"
    readonly property bool isTea: bagKind === "tea"
    property int editBagId: -1
    // The saved bag's id, or 0 for a bag not yet saved: services refuse -1 (#2323).
    readonly property int savedBagId: formMode === "edit" && editBagId > 0 ? editBagId : 0
    property bool _awaitingCreate: false
    // Bean Search in the new-bag form: a snapshot of the identity when Suggestions
    // was tapped (never bound to the fields — typing must not search Visualizer).
    property bool _suggestionsShown: false
    property string _suggestRoaster: ""
    property string _suggestCoffee: ""
    property string _suggestRoastLevel: ""
    property string _suggestBeanBaseId: ""
    property string _suggestLink: ""
    // Editing the coffee after Suggestions makes the shown suggestion (and any
    // Apply/Create chosen from it) about a different coffee: hide it until re-asked.
    onFRoasterChanged: if (_suggestionsShown && fRoaster.trim() !== _suggestRoaster) _suggestionsShown = false
    onFCoffeeChanged: if (_suggestionsShown && fCoffee.trim() !== _suggestCoffee) _suggestionsShown = false
    property bool _awaitingUpdate: false
    property int _pendingUpdateBagId: -1
    property string _pendingUpdateReason: ""
    property bool _selectionPending: false
    property int _selectionBagId: -1
    property var _selectionBag: ({})
    property bool _armedForm: false   // openForEdit pre-armed the form
    property string errorMessage: ""
    onErrorMessageChanged: {
        if (root.visible && root.errorMessage.length > 0 && AccessibilityManager.enabled)
            AccessibilityManager.announce(root.errorMessage)
    }

    // Form state (editable controls write back via onTextEdited)
    property string fRoaster: ""
    property string fCoffee: ""
    property string fRoastDate: ""
    property string fRoastLevel: ""
    property string fBeanBaseId: ""
    property string fBeanBaseData: ""
    // True when the user linked/unlinked Bean Base in this edit session —
    // Save then propagates the bag's link to all its shots.
    property bool fLinkDirty: false
    property string fDose: ""         // text form; "" = unset
    property string fYield: ""
    // Yield anchor (add-yield-ratio-anchor): a fixed weight OR a ratio of the
    // dose. The last-edited field is the anchor; the other is derived.
    property string fYieldRatio: ""   // text form; "" = unset
    property string fYieldAnchor: "none"   // "none" | "absolute" | "ratio"
    function syncDerivedBagYield() {
        var d = ValueText.typedNumber(fDose)
        if (fYieldAnchor === "ratio") {
            let r = ValueText.typedNumber(fYieldRatio)
            fYield = (d > 0 && r > 0) ? (d * r).toFixed(1) : ""
        } else if (fYieldAnchor === "absolute") {
            let y = ValueText.typedNumber(fYield)
            fYieldRatio = (d > 0 && y > 0) ? (y / d).toFixed(1) : ""
        }
    }
    property string fNotes: ""
    property bool fFreeze: false
    property string fFrozenDate: ""
    property string fDefrostDate: ""
    // storageHint is the plan for beans out of the freezer ("" = unset);
    // openedDate marks the portion leaving airtight storage, a different event
    // from defrostDate. Neither is freeze-gated; frozenDate alone decides frozen-ness.
    property string fStorageHint: ""
    property string fOpenedDate: ""

    // Bean details (add-bag-detail-editing): working keys of the beanBaseData
    // blob. A canonical link prefills them; it never locks a field.
    property string fOrigin: ""
    property string fRegion: ""
    property string fFarm: ""
    property string fProducer: ""
    property string fVariety: ""
    property string fElevation: ""
    property string fProcess: ""
    property string fHarvest: ""
    property string fQualityScore: ""
    property string fPlaceOfPurchase: ""
    property string fTastingNotes: ""
    property string fLink: ""
    // Tea detail keys (add-recipe-wizard-tea). brewTempC / leafGramsPer100Ml seed
    // the recipe wizard, so they must land in the blob (extraction normalizes
    // them to Celsius / per-100ml).
    property string fTeaType: ""
    property string fGarden: ""
    property string fCultivar: ""
    property string fFlush: ""
    property string fBrewTempC: ""
    property string fLeafRatio: ""
    property string fSteepTime: ""
    property bool detailsExpanded: false
    // Product URL when the form opened; changing it to a non-empty value
    // re-resolves the bag image on save. Clearing it keeps the cached image.
    property string _openedLink: ""
    // "Get info from page": the configured AI extracts bean details from the
    // product page, filling only EMPTY fields.
    property bool fetchingInfo: false
    property string infoStatus: ""
    // Product photo URL for a bag being CREATED: the cache key is the row id,
    // which doesn't exist until onBagCreated.
    property string _extractedImageUrl: ""
    // What the last extraction REPLACED (not merely filled): [{field, from, to}].
    property var _extractionCorrections: []
    // A product page the AI found for a bag with no URL by any deterministic
    // route. A suggestion until accepted: a model's guess in `link` would be read
    // as fact by the photo chain, the extraction and every later shot snapshot.
    property string _suggestedUrl: ""
    property var _suggestedFields: ({})
    property string _scanQuery: ""
    property string _searchIdentity: ""
    readonly property string pageIdentity: JSON.stringify([fRoaster.trim(), fCoffee.trim(), fLink.trim(), fRoastDate])
    onPageIdentityChanged: invalidatePage()
    function invalidatePage() {
        if (fetchingInfo) {
            abandonInfoExtraction()
            fetchingInfo = false
            infoStatus = ""
        }
        _extractedImageUrl = ""
        if (_searchIdentity && _searchIdentity !== pageIdentity) {
            _searchIdentity = ""
            _pageSearchToken = ""
            _searchingForPage = false
            _pendingSuggestion = ""
            _suggestedUrl = ""
            _suggestedFields = ({})
            _explicitSearch = false
        }
    }
    property bool _searchingForPage: false
    // One search per dialog session; the durable "never again for this bag"
    // fact is `linkDead` on the bag's blob.
    property bool _pageSearchDone: false
    // Captured at send time, not bound to the form: a token tracking live fields
    // stops matching when the user types and strands the in-flight reply.
    property string _pageSearchToken: ""
    property string _pageSearchOperationId: ""
    property int _pageSearchSeq: 0
    // A found URL is probed before it is offered.
    property string _pendingSuggestion: ""
    // Separate from infoStatus, so the search result is not overwritten when
    // the read of the found page starts.
    property string findPageStatus: ""
    // URL captured at click time; completion signals are gated on this, so
    // editing the URL mid-fetch neither wedges the busy flag nor lets a stale
    // extraction fill the form.
    property string _fetchUrl: ""
    property string _infoOperationId: ""
    property string _extractionRequestId: ""
    // The local read's failure code when the provider was asked to fetch instead.
    property string _pageFailure: ""
    // A search the USER asked for: read the found page on accept, and say so
    // when the search comes back empty.
    property bool _explicitSearch: false

    // The rule lives in BeanBaseBlob::linkIsUsable. Passing fBeanBaseData and
    // fLink as arguments is what re-evaluates the binding; a Q_INVOKABLE alone wouldn't.
    readonly property bool linkIsUsable:
        BeanUiService.linkIsUsable(root.fBeanBaseData, root.fLink)

    // supportsProductPageSearch() is Q_INVOKABLE, so a binding over it records
    // no dependency; reading `selectedProvider` (NOTIFY providerChanged) is what
    // re-evaluates this on a provider switch, and is a real condition too.
    readonly property bool canFindProductPage:
        BeanUiService
        && BeanUiService.isConfigured
        && String(BeanUiService.selectedProvider).length > 0
        && BeanUiService.supportsProductPageSearch()

    // Stable failure codes from the C++ layers -> translated messages; other
    // strings (Qt transport errors, provider errors) pass through verbatim.
    function infoErrorText(error) {
        switch (error) {
        case "searchNotRun":
            return TranslationManager.translate("changebeans.searchNotRun", "The AI did not search the web. Try again or enter the URL.")
        case "configurationChanged":
            return TranslationManager.translate("scan.configurationChanged", "AI settings changed. Try again.")
        case "urlFetchUnsupported":
            return TranslationManager.translate("changebeans.form.getInfo.urlFetchUnsupported",
                "This page needs the AI to fetch it, which the configured provider can't do")
        case "webSearchUnsupported":
            return TranslationManager.translate("changebeans.form.getInfo.webSearchUnsupported",
                "The configured provider can't search the web")
        case "invalidUrl":
            return TranslationManager.translate("changebeans.form.getInfo.invalidUrl", "Not a valid web address")
        case "notAWebPage":
            return TranslationManager.translate("changebeans.form.getInfo.notAWebPage", "That address is not a web page")
        case "emptyPage":
            return TranslationManager.translate("changebeans.form.getInfo.emptyPage", "The page returned no readable text")
        case "blocked":
            return TranslationManager.translate("changebeans.form.getInfo.blocked", "The shop's website refused the request. Try again later")
        case "archiveEmpty":
            return TranslationManager.translate("changebeans.form.getInfo.archiveEmpty",
                "The product page was not found. The archived copy has too little readable text to extract details.")
        case "extractionError":
            return TranslationManager.translate("changebeans.form.getInfo.extractionError",
                "The AI reported it couldn't extract the details.")
        case "archiveUnavailable":
            return TranslationManager.translate("changebeans.form.getInfo.archiveUnavailable",
                "The product page was not found. The Internet Archive is temporarily unavailable. Try again later.")
        case "busy":
            return TranslationManager.translate("changebeans.form.getInfo.busy", "The AI is busy — try again in a moment")
        case "notConfigured":
            return TranslationManager.translate("changebeans.form.getInfo.notConfigured", "No AI provider configured")
        case "unreadable":
            return TranslationManager.translate("changebeans.form.getInfo.unreadable", "Could not read the AI's response")
        }
        return error
    }

    readonly property var formBeanBase: {
        if (!fBeanBaseData || fBeanBaseData.length === 0) return ({})
        try { return JSON.parse(fBeanBaseData) } catch (e) {
            // The C++ merge refuses to touch a corrupt blob, so the stored
            // data survives — but the form renders blank detail fields.
            WebDebugLogger.warn("BeanBase", "ChangeBeansDialog", ["corrupt beanBaseData for bag", editBagId, e].map(String).join(" "))
            return ({})
        }
    }
    readonly property var _formAttrParts: {
        var parts = []
        if (fOrigin) parts.push(fOrigin)
        if (fVariety) parts.push(fVariety)
        if (fProcess) parts.push(fProcess)
        return parts
    }
    // Plain join for accessibility; joinWithBullet (HTML-escaped) for display.
    readonly property string formAttrLine: _formAttrParts.join("  ·  ")
    readonly property string formAttrLineRich: Theme.joinWithBullet(_formAttrParts)

    // Called on every fBeanBaseData mutation. Reads the stored blob, NOT
    // `stagedBlob`, which is derived FROM these fields.
    function syncDetailFieldsFromBlob() {
        var bb = formBeanBase
        function s(key) { return bb[key] !== undefined && bb[key] !== null ? String(bb[key]) : "" }
        fOrigin = s("origin"); fRegion = s("region"); fFarm = s("farm")
        fProducer = s("producer"); fVariety = s("variety"); fElevation = s("elevation")
        fProcess = s("process"); fHarvest = s("harvest"); fQualityScore = s("qualityScore")
        fPlaceOfPurchase = s("placeOfPurchase"); fTastingNotes = s("tastingNotes"); fLink = s("link")
        fTeaType = s("teaType"); fGarden = s("garden"); fCultivar = s("cultivar")
        fFlush = s("flush"); fBrewTempC = s("brewTempC"); fLeafRatio = s("leafGramsPer100Ml")
        fSteepTime = s("steepTime")
    }

    // For BeanBaseBlob::mergeEditorDetails. Every key is always present: an
    // emptied field removes its key.
    function detailEdits() {
        var edits = {
            "origin": fOrigin, "region": fRegion, "farm": fFarm,
            "producer": fProducer, "variety": fVariety, "elevation": fElevation,
            "process": fProcess, "harvest": fHarvest, "qualityScore": fQualityScore,
            "placeOfPurchase": fPlaceOfPurchase, "tastingNotes": fTastingNotes, "link": fLink,
            "teaType": fTeaType, "garden": fGarden, "cultivar": fCultivar,
            "flush": fFlush, "brewTempC": fBrewTempC, "leafGramsPer100Ml": fLeafRatio,
            "steepTime": fSteepTime
        }
        return edits
    }

    // Form values merged over the stored blob; feeds Save and the Revert gate.
    readonly property string stagedBlob: BeanUiService.mergeEditorDetails(
        fBeanBaseData, detailEdits(), fRoaster, fCoffee, fRoastLevel)
    readonly property bool canRevert: fBeanBaseId.length > 0
        && BeanUiService.blobDiffersFromCanonical(stagedBlob)

    // Restores canonical values, drops user additions the canonical entry
    // lacked, and saves: a revert persists like any edit (and pushes to Visualizer).
    function performRevert() {
        var reverted = BeanUiService.revertToCanonical(stagedBlob)
        fBeanBaseData = reverted
        syncDetailFieldsFromBlob()
        var bb = formBeanBase
        if (bb.roasterName) fRoaster = String(bb.roasterName)
        if (bb.roastName) fCoffee = String(bb.roastName)
        fRoastLevel = bb.degree ? String(bb.degree) : ""
        confirmForm()
    }

    // --- Manual-entry autosuggest (history + Bean Base canonical) ---
    // Refreshed as the user types (C++ debounces + caches).
    property var formCanonicalEntries: []
    property string _formCanonicalQuery: ""
    function requestFormCanonical(q) {
        // Coffee-only database.
        if (isTea) {
            formCanonicalEntries = []
            _formCanonicalQuery = ""
            return
        }
        q = q.trim()
        if (q.length < 2) {
            formCanonicalEntries = []
            _formCanonicalQuery = ""
            return
        }
        _formCanonicalQuery = q.toLowerCase()
        BeanUiService.search(q)
    }

    // History suggestion lists, refreshed at defined moments. Nothing may query
    // from inside a suggestion binding: both re-evaluate on every keystroke
    // (onTextEdited rewrites fRoaster, the canonical search rewrites
    // formCanonicalEntries), and a memo that writes what the binding reads is a
    // binding loop. Bean types refresh when the roaster is COMMITTED (blur or a
    // suggestion pick); the user must leave the roaster field to reach coffee.
    property var _historyRoasters: []
    property var _historyBeanTypes: []

    property string _roastersRequest: ""
    property string _beanTypesRequest: ""
    property string _shotUpdateRequest: ""

    function _refreshHistoryLists() {
        _roastersRequest = RecipeContext.newRequestId()
        RecipeContext.requestHistory(_roastersRequest, "distinctBeanBrands", {})
        _refreshBeanTypes()
    }

    function _refreshBeanTypes() {
        _beanTypesRequest = RecipeContext.newRequestId()
        RecipeContext.requestHistory(_beanTypesRequest, "distinctBeanTypesForBrand", {beanBrand: root.fRoaster})
    }

    Connections {
        target: RecipeContext
        function onHistoryCompleted(id, operation, success, result, reason) {
            if (id === root._roastersRequest) {
                root._roastersRequest = ""
                root._historyRoasters = success ? result.values : []
            } else if (id === root._beanTypesRequest) {
                root._beanTypesRequest = ""
                root._historyBeanTypes = success ? result.values : []
            }
        }
    }
    Connections {
        target: ShotReviewActions
        function onActionCompleted(id, operation, success, result, reason) {
            if (id === root._shotUpdateRequest && operation === "updateReviewShot") {
                root._shotUpdateRequest = ""
                if (!success) {
                    root._selectionPending = false
                    root.errorMessage = result.refused
                        ? TranslationManager.translate("changebeans.selection.shotUpdateRefusedDates",
                              "These bean details can't be saved: the roast, frozen, defrost and opened dates must be in order and not in the future.")
                        : TranslationManager.translate("changebeans.selection.shotUpdateFailed",
                              "Could not update the shot's bean details. Please try again.")
                    return
                }
                root.finishSelection()
            }
        }
    }

    function roasterSuggestions() {
        var out = root._historyRoasters.slice()
        for (let i = 0; i < formCanonicalEntries.length; i++) {
            let name = formCanonicalEntries[i].roasterName
            if (name && out.indexOf(name) === -1) out.push(name)
        }
        return out
    }

    function coffeeSuggestions() {
        var out = root._historyBeanTypes.slice()
        for (let i = 0; i < formCanonicalEntries.length; i++) {
            let entry = formCanonicalEntries[i]
            if (fRoaster.length > 0 && entry.roasterName
                && entry.roasterName.toLowerCase() !== fRoaster.toLowerCase())
                continue
            if (entry.roastName && out.indexOf(entry.roastName) === -1) out.push(entry.roastName)
        }
        return out
    }

    // A coffee suggestion from Bean Base carries the canonical link; apply it
    // like a search-bar pick.
    function adoptCanonicalByName(coffeeName) {
        for (let i = 0; i < formCanonicalEntries.length; i++) {
            let entry = formCanonicalEntries[i]
            if (entry.roastName !== coffeeName) continue
            if (fRoaster.length > 0 && entry.roasterName
                && entry.roasterName.toLowerCase() !== fRoaster.toLowerCase())
                continue
            selectCatalogEntry(entry)
            BeanUiService.fetchCanonicalDetails(entry)
            return
        }
    }

    Connections {
        target: BeanUiService
        function onSearchResults(query, entries) {
            if (root.mode !== "form") return
            if (query.toLowerCase() !== root._formCanonicalQuery) return
            root.formCanonicalEntries = entries
        }
    }

    // Host only: the part that says whether a found page belongs to the roaster.
    function urlHost(url) {
        var m = String(url).match(/^https?:\/\/([^\/?#]+)/)
        return m ? m[1] : String(url)
    }

    // No usable URL by any deterministic route: ask the provider to find the
    // product page. Once per bag per session (every run is a paid call). Every
    // decline below the re-entry guard is logged, so a log answers "did the app try?"
    function maybeFindProductPage() {
        if (root._pageSearchDone || root._searchingForPage)
            return
        if (root.linkIsUsable) {
            root.noteSearchDeclined("link usable")
            return
        }
        // Its own key, NOT linkDead: a bag whose stored URL died is exactly the
        // case this search exists for.
        if (root.formBeanBase.aiPageSearched) {
            root.noteSearchDeclined("already searched")
            return
        }
        if (!root.canFindProductPage) {
            root.noteSearchDeclined(BeanUiService && BeanUiService.isConfigured
                                    ? "provider cannot search" : "no provider")
            return
        }
        root._pageSearchDone = true
        root.startProductPageSearch(false)
    }

    // Remembered so the same question is never bought twice. Silent for the
    // automatic search; a press with no visible result reads as a broken button.
    function reportNoProductPage() {
        if (root._explicitSearch)
            root.findPageStatus = TranslationManager.translate(
                "changebeans.form.findPage.notFound",
                "Couldn't find a product page for this bag")
        root._explicitSearch = false
        root.markNoProductPage()
    }

    function noteSearchDeclined(reason) {
        if (BeanUiService && BeanUiService.logProductPageSearchDeclined !== undefined)
            BeanUiService.logProductPageSearchDeclined(reason)
    }

    // Does NOT consult `aiPageSearched` or `_pageSearchDone`: those cap AUTOMATIC
    // spending, not a user's press. This function owns `_explicitSearch`: a caller
    // that set it could strand it on a decline, and a later accepted suggestion
    // would then extract unasked.
    function startProductPageSearch(explicit_) {
        root._explicitSearch = false
        if (root._searchingForPage)
            return
        if (root.fRoaster.trim().length === 0 || root.fCoffee.trim().length === 0) {
            root.noteSearchDeclined("identity incomplete")
            if (explicit_)
                root.findPageStatus = root.isTea
                    ? TranslationManager.translate("changebeans.form.needTea", "Enter the brand and tea name first")
                    : TranslationManager.translate("changebeans.form.findPage.needIdentity", "Enter the roaster and coffee first")
            return
        }
        root._explicitSearch = explicit_
        root._searchIdentity = root.pageIdentity
        root._suggestedFields = ({})
        root._searchingForPage = true
        root.findPageStatus = ""
        root._pageSearchSeq++
        // The bag id and a counter, so a reply for a bag the user has moved on
        // from is discarded even when the next bag is the same coffee.
        root._pageSearchToken = "findpage:" + root.editBagId + ":" + root._pageSearchSeq
        root._pageSearchOperationId = BeanUiService.findProductPage(
            root._pageSearchToken, root.fRoaster.trim(), root.fCoffee.trim(), root.bagKind, root.savedBagId,
            root.fRoastDate, !explicit_ && root.fromScan ? root.scanRevision : "")
    }

    // Entered directly (the bag has a URL) or after a search found one.
    function startPageExtraction(url) {
        abandonInfoExtraction()
        root.fetchingInfo = true
        root._fetchUrl = url
        root._pageFailure = ""
        root.infoStatus = TranslationManager.translate(
            "changebeans.form.getInfo.fetching", "Reading page…")
        root._infoOperationId = BeanUiService.fetchPageText(root._fetchUrl, root.savedBagId)
    }

    // The shop refused this device and the AI then came back empty or failed.
    // Errors raised before any fetch (busy, not configured) still show alone.
    function blockedEverywhere(error) {
        return root._pageFailure === "blocked"
            && ["busy", "notConfigured", "urlFetchUnsupported"].indexOf(error) < 0
    }
    readonly property string blockedEverywhereText: TranslationManager.translate(
        "changebeans.form.getInfo.blockedEverywhere",
        "The shop's website blocks automated requests, from this device and from the AI. Enter the details by hand")

    function abandonInfoExtraction() {
        const operationId = root._infoOperationId
        root._infoOperationId = ""
        root._extractionRequestId = ""
        BeanUiService.abandonPageOperation(operationId)
    }

    // For the correction report: the fields' own labels, never the raw key.
    function detailFieldLabel(key) {
        switch (key) {
        case "origin": return TranslationManager.translate("beanbase.details.origin", "Origin")
        case "region": return TranslationManager.translate("beanbase.details.region", "Region")
        case "farm": return TranslationManager.translate("beanbase.details.farm", "Farm")
        case "producer": return TranslationManager.translate("beanbase.details.producer", "Producer")
        case "variety": return TranslationManager.translate("beanbase.details.variety", "Variety")
        case "elevation": return TranslationManager.translate("beanbase.details.elevation", "Elevation")
        case "process": return TranslationManager.translate("beanbase.details.process", "Process")
        case "harvest": return TranslationManager.translate("beanbase.details.harvest", "Harvest")
        case "tastingNotes": return TranslationManager.translate("beanbase.details.tastingNotes", "Tasting notes")
        case "degree": return TranslationManager.translate("changebeans.form.roastLevel", "Roast level")
        case "teaType": return TranslationManager.translate("beanbase.details.teaType", "Tea type")
        case "garden": return TranslationManager.translate("beanbase.details.garden", "Garden")
        case "cultivar": return TranslationManager.translate("beanbase.details.cultivar", "Cultivar")
        case "flush": return TranslationManager.translate("beanbase.details.flush", "Flush")
        case "brewTempC": return TranslationManager.translate("beanbase.details.brewTemp", "Brew temperature")
        case "leafGramsPer100Ml": return TranslationManager.translate("beanbase.details.leafRatio", "Leaf per 100 ml")
        case "steepTime": return TranslationManager.translate("beanbase.details.steepTime", "Steep time")
        }
        return key
    }

    function applyPageDetails(fields) {
        var current = {
            "origin": root.fOrigin, "region": root.fRegion,
            "farm": root.fFarm, "producer": root.fProducer,
            "variety": root.fVariety, "elevation": root.fElevation,
            "process": root.fProcess, "harvest": root.fHarvest,
            "tastingNotes": root.fTastingNotes, "degree": root.fRoastLevel,
            "teaType": root.fTeaType, "garden": root.fGarden,
            "cultivar": root.fCultivar, "flush": root.fFlush,
            "brewTempC": root.fBrewTempC,
            "leafGramsPer100Ml": root.fLeafRatio,
            "steepTime": root.fSteepTime
        }
        const page = Object.assign({}, fields)
        for (const key in Object.assign({}, root.labelValues, root.scanEdits))
            delete page[key === "degree" ? "roastLevel" : key]
        // Compare against the original defaults without linking an unconfirmed match.
        const baseline = root.fromScan && root.scanBest && !root.fBeanBaseId
            ? JSON.stringify(root.scanBest) : root.fBeanBaseData
        var outcome = BeanUiService.applyExtraction(baseline, page, current)
        var written = outcome.applied || ({})
        if (root.fromScan)
            root.scanWebValues = Object.assign({}, root.scanWebValues, written)
        var setters = {
            "origin": function(v) { root.fOrigin = v },
            "region": function(v) { root.fRegion = v },
            "farm": function(v) { root.fFarm = v },
            "producer": function(v) { root.fProducer = v },
            "variety": function(v) { root.fVariety = v },
            "elevation": function(v) { root.fElevation = v },
            "process": function(v) { root.fProcess = v },
            "harvest": function(v) { root.fHarvest = v },
            "tastingNotes": function(v) { root.fTastingNotes = v },
            "degree": function(v) { root.fRoastLevel = v },
            "teaType": function(v) { root.fTeaType = v },
            "garden": function(v) { root.fGarden = v },
            "cultivar": function(v) { root.fCultivar = v },
            "flush": function(v) { root.fFlush = v },
            "brewTempC": function(v) { root.fBrewTempC = v },
            "leafGramsPer100Ml": function(v) { root.fLeafRatio = v },
            "steepTime": function(v) { root.fSteepTime = v }
        }
        var applied = 0
        for (let key in written) {
            if (setters[key]) {
                setters[key](String(written[key]))
                applied++
            }
        }
        root._extractionCorrections = outcome.corrections || []
        // The model's image URL (SPA pages have no og:image).
        // Create mode stashes it until the row id exists.
        // replaceBagImageFromUrl, not cacheBagImageFromUrl: a
        // cached photo of the OLD page must not win.
        let imgKey = BeanUiService.bagImageKey(root.savedBagId, root.fBeanBaseId)
        if (fields["imageUrl"]) {
            if (imgKey.length > 0)
                BeanUiService.replaceBagImageFromUrl(imgKey, String(fields["imageUrl"]))
            else
                root._extractedImageUrl = String(fields["imageUrl"])
        } else if (imgKey.length > 0 && root._pageFailure !== "blocked") {
            // Retries a photo an earlier attempt missed; a
            // failed refresh keeps the current photo.
            BeanUiService.refreshBagImage(imgKey, root.fCoffee.trim(), root._fetchUrl)
        }
        root.detailsExpanded = true
        // Name each correction's field, old and new value: a
        // count alone hides that something shown has changed.
        var corrected = root._extractionCorrections.length
        if (corrected > 0) {
            let names = []
            for (let c = 0; c < root._extractionCorrections.length; ++c) {
                let corr = root._extractionCorrections[c]
                names.push(root.detailFieldLabel(corr.field)
                           + " " + corr.from + " \u2192 " + corr.to)
            }
            let justFilled = applied - corrected
            root.infoStatus = justFilled > 0
                ? TranslationManager.translate(
                    "changebeans.form.getInfo.corrected",
                    "%1 field(s) filled, %2 corrected from the page: %3")
                    .arg(justFilled).arg(corrected).arg(names.join(", "))
                : TranslationManager.translate(
                    "changebeans.form.getInfo.correctedOnly",
                    "%1 field(s) corrected from the page: %2")
                    .arg(corrected).arg(names.join(", "))
        } else {
            root.infoStatus = applied > 0
                ? TranslationManager.translate("changebeans.form.getInfo.applied",
                      "%1 field(s) filled from the page").arg(applied)
                : root.blockedEverywhere("") && Object.keys(fields).length === 0
                ? root.blockedEverywhereText
                : Object.keys(fields).length > 0
                ? TranslationManager.translate("changebeans.form.getInfo.kept",
                      "Page read. Kept existing details.")
                : TranslationManager.translate("changebeans.form.getInfo.nothing",
                      "Nothing new found on the page")
        }
        const differences = []
        for (const key in root.labelValues) {
            const incoming = fields[key === "degree" ? "roastLevel" : key]
            if (incoming && String(incoming).trim().toLowerCase() !== String(current[key]).trim().toLowerCase())
                differences.push(root.detailFieldLabel(key) + " — " + incoming)
        }
        if (differences.length)
            root.infoStatus += "\n" + TranslationManager.translate("changebeans.form.getInfo.pageDiffers",
                "On the page: %1").arg(differences.join(", "))
        if (fields.imageUrl)
            root.infoStatus += "\n" + TranslationManager.translate("changebeans.form.getInfo.photoLink",
                "Found a product photo link.")
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled)
            AccessibilityManager.announce(root.infoStatus)
    }

    function searchAfterScan(query, entries) {
        if (!root.visible || !root.fromScan || !root._scanQuery || query.toLowerCase() !== root._scanQuery)
            return
        root._scanQuery = ""
        if (root._awaitingCreate || root.fBeanBaseId || root.fLink.trim()
                || query.toLowerCase() !== (root.fRoaster + " " + root.fCoffee).trim().toLowerCase())
            return
        const ranked = BeanUiService.rankScanMatches(entries, root.fRoaster, root.fCoffee, root.labelValues)
        editLinkBar.showScanMatches(ranked.entries)
        const review = !ranked.best && ranked.entries.length > 0
        WebDebugLogger.info("BeanBase", "ChangeBeansDialog",
            "Scan matches=" + ranked.entries.length + " roasterKnown=" + !!root.fRoaster.trim()
            + " coffeeKnown=" + !!root.fCoffee.trim() + " webRoaster=" + !!root.webRoaster
            + " webCoffee=" + !!root.webCoffee + " best=" + !!ranked.best
            + " catalogUrl=" + ranked.hasLink + " openReview=" + review)
        if (review) editLinkBar.openScanReview()
        if (!root.fRoaster.trim() || !root.fCoffee.trim() || root.fetchingInfo || root._searchingForPage)
            return
        if (ranked.best) {
            root.scanBest = ranked.best
            const defaults = ranked.defaults
            // Keep a printed or previously accepted URL ahead of catalog defaults.
            if (root._suggestedUrl || root._pendingSuggestion) delete defaults.link
            root.setCatalogDetails(defaults)
        }
        if (ranked.hasLink || root._suggestedUrl || root._pendingSuggestion
                || root.scanEdits.link !== undefined) return
        root.maybeFindProductPage()
    }

    function offerWebPage(url, fields) {
        _searchIdentity = pageIdentity
        _suggestedFields = fields || ({})
        _pendingSuggestion = String(url)
        const known = BeanUiService.linkState(_pendingSuggestion)
        if (known !== "unknown")
            acceptOrDropSuggestion(known)
        else
            BeanUiService.probeLinkState(_pendingSuggestion)
    }

    component DismissPageButton: AccessibleButton {
        text: TranslationManager.translate("common.button.dismiss", "Dismiss")
        accessibleName: TranslationManager.translate(
            "changebeans.form.findPage.dismiss.accessible",
            "Dismiss the suggested product page")
        onClicked: {
            root._suggestedUrl = ""
            root._suggestedFields = ({})
            root._searchIdentity = ""
            root._explicitSearch = false
        }
    }

    function useSuggestedPage() {
        var accepted = root._suggestedUrl
        const details = root._suggestedFields
        const explicitSearch = root._explicitSearch
        root._searchIdentity = ""
        root._explicitSearch = false
        root._suggestedFields = ({})
        root.fLink = accepted
        if (root.fromScan) {
            // Accepting a page supersedes an earlier edit, including clearing the URL.
            delete root.scanEdits.link
            root.scanWebValues.link = accepted
        }
        root.fLinkDirty = true
        root._suggestedUrl = ""
        if (Object.keys(details).length > 0) {
            root._fetchUrl = accepted.trim()
            root._pageFailure = ""
            root.applyPageDetails(details)
        } else if (explicitSearch) {
            root.startPageExtraction(accepted.trim())
        }
    }

    function acceptOrDropSuggestion(state) {
        if (root._pendingSuggestion.length === 0)
            return
        // Only a PROVEN "none" discards it: an inconclusive probe is not evidence
        // the page is gone, and the user, shown the host, still has to accept.
        if (state === "none") {
            root._pendingSuggestion = ""
            root.reportNoProductPage()
            return
        }
        root._suggestedUrl = root._pendingSuggestion
        root._pendingSuggestion = ""
    }

    // Edit mode only: a bag being created has no row yet. Patches the STORED
    // blob, never the form's working copy: persisting that would save the user's
    // unsaved edits behind Cancel, and write `beanBaseData` without `beanBaseId`.
    function markNoProductPage() {
        if (root.formMode !== "edit" || root.editBagId <= 0)
            return
        BagService.requestMarkAiPageSearched(root.editBagId)
        // So reopening does not search again before the storage round-trip lands.
        var blob = root.formBeanBase
        if (!blob.aiPageSearched) {
            blob.aiPageSearched = true
            root.fBeanBaseData = JSON.stringify(blob)
        }
    }

    function linkStateLabel(linkState) {
        switch (linkState) {
        case "archived":
            return TranslationManager.translate("changebeans.link.archived", "Archived page")
        case "none":
            return TranslationManager.translate("changebeans.link.none", "No page")
        }
        return ""
    }

    function sourceLabel(sources, tier) {
        if (tier === 0)
            return TranslationManager.translate("changebeans.source.inventory", "In inventory")
        switch (sources) {
        case "beanbase":
            return TranslationManager.translate("changebeans.source.beanbase", "Bean Base")
        case "history":
            return TranslationManager.translate("changebeans.source.history", "History")
        case "beanbase+history":
            return TranslationManager.translate("changebeans.source.beanbase", "Bean Base")
                + "  ·  " + TranslationManager.translate("changebeans.source.history", "History")
        }
        return ""
    }

    property url scanFront
    property string scanWeight: ""
    property string scanCodes: ""
    property string webRoaster: ""
    property string webCoffee: ""
    property var labelValues: ({})
    property var scanEdits: ({})
    property var scanWebValues: ({})
    property var scanBest: null

    function discardScanMatch(identityChanged) {
        _scanQuery = ""
        if (editLinkBar.reviewingScan) editLinkBar.showScanMatches([])
        const clearWeb = identityChanged && Object.keys(scanWebValues).length > 0
        if (identityChanged) {
            webRoaster = ""
            webCoffee = ""
        }
        if (!scanBest && !clearWeb) return
        if (clearWeb) scanWebValues = ({})
        scanBest = null
        setCatalogDetails(fBeanBaseId ? JSON.parse(BeanUiService.revertToCanonical(fBeanBaseData)) : {})
    }
    property string scanRevision: ""
    readonly property bool fromScan: scanFront.toString().length > 0

    function clearScan() {
        BeanUiService.releaseCapture(scanFront)
        scanFront = ""
        scanWeight = ""
        scanCodes = ""
        webRoaster = ""
        webCoffee = ""
        labelValues = ({})
        scanEdits = ({})
        scanWebValues = ({})
        scanBest = null
        scanRevision = ""
    }

    BagScanner {
        id: scanner
        bagKind: root.bagKind
        onSettingsRequested: {
            root.close()
            AppShell.aiSettingsRequested()
        }
        onManualEntryRequested: {
            if (root.mode === "search") root.openManualEntry(searchField.field.text)
        }
        onScanned: (fields, frontPhoto, revision) => root.applyScan(fields, frontPhoto, revision)
    }

    function applyScan(fields, frontPhoto, revision) {
        root.openManualEntry(fields.coffee || fields.suggestedCoffee || "")
        root.webCoffee = fields.suggestedCoffee || ""
        root.scanRevision = revision
        root.scanFront = frontPhoto
        root.webRoaster = fields.suggestedRoaster || ""
        root.fRoaster = fields.roaster || root.webRoaster
        root.fRoastDate = fields.roastDate || ""
        root.scanWeight = fields.weightGrams || ""
        const outcome = BeanUiService.applyExtraction("", fields, ({}))
        root.labelValues = outcome.applied
        const enriched = BeanUiService.applyExtraction(outcome.blob, fields.webFields || {}, outcome.applied)
        root.scanWebValues = enriched.applied
        root.fBeanBaseData = enriched.blob
        root.syncDetailFieldsFromBlob()
        root.fRoastLevel = outcome.applied.degree || enriched.applied.degree || ""
        root.detailsExpanded = true
        if (fields.barcode || fields.upc)
            root.scanCodes = TranslationManager.translate("scan.codes", "Barcode %1 · AI digits %2")
                .arg(fields.barcode || "—").arg(fields.upc || "—")
        // A web identification without a vendor URL already used the scan's search.
        root._pageSearchDone = root.isTea || !!fields.searched || !!root.webRoaster || !!root.webCoffee
        root._suggestedUrl = fields.qrUrl || fields.productUrl || ""
        if (fields.suggestedUrl && !root._suggestedUrl) {
            root._pageSearchDone = true
            root.offerWebPage(fields.suggestedUrl, fields.webFields)
        } else if (root._suggestedUrl) {
            root._pageSearchDone = true
            root._searchIdentity = root.pageIdentity
        }
        if (!root.isTea && (root.fRoaster.trim() || root.fCoffee.trim())) {
            const query = (root.fRoaster + " " + root.fCoffee).trim()
            editLinkBar.prefill(query)
            editLinkBar.showScanMatches([])
            if (query.length >= 2) {
                root._scanQuery = query.toLowerCase()
                BeanUiService.search(query)
            }
        }
    }

    // Link only after confirmation. Capture the catalog snapshot before
    // overlaying printed values and any corrections made in the form.
    function selectCatalogEntry(entry) {
        // An explicit pick confirms the displayed identity, just like manual
        // entry. Storage rejects a link whose snapshot names another coffee.
        fBeanBaseId = String(entry.id || "")
        if (fromScan) {
            // A confirmed alias of the best match still describes the scanned product.
            if (!scanBest || !entry.id || entry.id !== scanBest.id) {
                const equivalent = BeanUiService.rankScanMatches([entry], fRoaster, fCoffee, labelValues)
                if (!equivalent.best) scanWebValues = ({})
            }
            scanBest = null
            webRoaster = ""
            webCoffee = ""
        }
        if (entry.roasterName) fRoaster = entry.roasterName
        if (entry.roastName) fCoffee = entry.roastName
        setCatalogDetails(entry)
        fLinkDirty = true
    }

    function setCatalogDetails(entry) {
        let data = JSON.stringify(entry)
        if (fromScan) {
            const edits = Object.assign({}, scanWebValues, labelValues, scanEdits)
            fRoastLevel = edits.degree ?? entry.degree ?? ""
            data = BeanUiService.mergeEditorDetails(data, edits, fRoaster, fCoffee, fRoastLevel)
        }
        fBeanBaseData = data
        syncDetailFieldsFromBlob()
    }

    function resetForm() {
        clearScan()
        abandonInfoExtraction()
        fRoaster = ""; fCoffee = ""; fRoastDate = ""; fRoastLevel = ""
        fBeanBaseId = ""; fBeanBaseData = ""
        fLinkDirty = false
        fDose = ""; fYield = ""; fYieldRatio = ""; fYieldAnchor = "none"; fNotes = ""
        fFreeze = false; fFrozenDate = ""; fDefrostDate = ""
        fStorageHint = ""; fOpenedDate = ""
        syncDetailFieldsFromBlob()   // blob is empty
        detailsExpanded = false
        _openedLink = ""
        fetchingInfo = false
        infoStatus = ""
        _fetchUrl = ""
        _extractedImageUrl = ""
        _extractionCorrections = []
        _suggestedUrl = ""
        _suggestedFields = ({})
        _scanQuery = ""
        _searchIdentity = ""
        _pendingSuggestion = ""
        findPageStatus = ""
        _pageSearchToken = ""
        _searchingForPage = false
        _pageSearchDone = false
        _explicitSearch = false
        errorMessage = ""
    }

    // formFields() as the edit form opened, so a save sends only what changed.
    property var _openedFields: ({})

    // After the context's selection ran. `bag` has CoffeeBag-shaped keys.
    signal bagSelected(int bagId, var bag)

    // A Visualizer pull changed the bag being edited: refill the form if nothing
    // has been typed into it yet.
    Connections {
        target: BagService
        enabled: root.visible && root.formMode === "edit" && root.editBagId > 0
        function onBagPulledFromVisualizer(bagId) {
            if (bagId === root.editBagId)
                BagService.requestBag(bagId)
        }
        function onBagReady(bagId, bag) {
            if (bagId !== root.editBagId || !bag || bag.id === undefined) return
            if (JSON.stringify(root.formFields()) !== JSON.stringify(root._openedFields)) return
            root.prefillFromBag(bag)
            root.fRoastDate = bag.roastDate || ""
            root.fNotes = bag.notes || ""
            root.fFrozenDate = bag.frozenDate || ""
            root.fDefrostDate = bag.defrostDate || ""
            root.fFreeze = root.fFrozenDate.length > 0
            root.fStorageHint = bag.storageHint || ""
            root.fOpenedDate = bag.openedDate || ""
            root._openedFields = root.formFields()
        }
        function onOperationFailed(bagId, operation, reason) {
            if (operation === "update" && root._awaitingUpdate && bagId === root._pendingUpdateBagId)
                root._pendingUpdateReason = reason
        }
        function onBagUpdated(bagId, success, refusal) {
            if (!root._awaitingUpdate || bagId !== root._pendingUpdateBagId) return
            root._awaitingUpdate = false
            root._pendingUpdateBagId = -1
            if (!success) {
                let failureReason = root._pendingUpdateReason || refusal
                root.errorMessage = failureReason === "conflict"
                    ? TranslationManager.translate("changebeans.form.updateConflict",
                        "This bag changed elsewhere. Reopen it and review the latest values.")
                    : TranslationManager.translate("changebeans.form.updateFailed",
                        "Could not save the bag changes. Please review the current data and try again.")
                root._pendingUpdateReason = ""
                return
            }
            root._pendingUpdateReason = ""
            root.close()
        }
    }

    Connections {
        target: BagService
        function onBagActivated(bagId, success) {
            if (root.context === "postShot" || root.context === "historicalShot") return
            if (!root._selectionPending || bagId !== root._selectionBagId) return
            if (!success) {
                root._selectionPending = false
                root.errorMessage = TranslationManager.translate(
                    "changebeans.selection.activateFailed", "Could not select this bag. Please try again.")
                return
            }
            root.finishSelection()
        }
    }

    function prefillFromBag(bag) {
        fRoaster = bag.roasterName || ""
        fCoffee = bag.coffeeName || ""
        fRoastLevel = bag.roastLevel || ""
        fBeanBaseId = bag.beanBaseId ? String(bag.beanBaseId) : ""
        fBeanBaseData = bag.beanBaseData || ""
        syncDetailFieldsFromBlob()
        _openedLink = fLink
        // toFixed(1), not String(): 37.8 must not prefill as "37.800000000000004".
        fDose = (bag.doseWeightG ?? 0) > 0 ? Number(bag.doseWeightG).toFixed(1) : ""
        // Search-model history rows carry the same yieldValue/yieldMode keys as bags.
        var yMode = bag.yieldMode || "none"
        var yVal = bag.yieldValue ?? 0
        if ((yMode === "ratio" || yMode === "absolute") && yVal > 0) {
            fYieldAnchor = yMode
            if (yMode === "ratio") { fYieldRatio = Number(yVal).toFixed(1); fYield = "" }
            else { fYield = Number(yVal).toFixed(1); fYieldRatio = "" }
        } else {
            fYieldAnchor = "none"; fYield = ""; fYieldRatio = ""
        }
        syncDerivedBagYield()
    }

    // Tier 1-4 result -> creation form. Roast date is never inferred: a new bag
    // is a new roast date. Identity stays editable, linked or not (add-bag-detail-editing).
    function openFormFromResult(row) {
        resetForm()
        formMode = "create"
        editBagId = -1
        prefillFromBag(row)
        fRoastDate = ""
        mode = "form"
        _openedFields = formFields()
        if (fBeanBaseId.length === 0)
            editLinkBar.prefill([fRoaster, fCoffee].filter(function(x) { return x.length > 0 }).join(" "))
    }

    // Saved as a new bag; the finished bag stays finished, with its shots.
    function openRestock(bag) {
        bagKind = String(bag.kind || "") === "tea" ? "tea" : "coffee"
        var template = BagService.restockTemplate(bag)
        openFormFromResult(template)
        // The template carries the old bag's habits: frozen (from today) and storage.
        fFrozenDate = template.frozenDate || ""
        fFreeze = fFrozenDate.length > 0
        fStorageHint = template.storageHint || ""
        _openedFields = formFields()
        _armedForm = true
        open()
    }

    // `typed`: what the user searched for and did not find.
    function openManualEntry(typed) {
        resetForm()
        formMode = "create"
        editBagId = -1
        if (typed)
            fCoffee = String(typed).trim()
        mode = "form"
        _openedFields = formFields()
    }

    // "Bag of Tea" (add-recipe-wizard-tea): the caller passes hasTeaBags because
    // it has the inventory list; the dialog would only know it async.
    function openTeaEntry(hasTeaBags) {
        bagKind = "tea"
        if (hasTeaBags) {
            open()
            return
        }
        openManualEntry()
        _armedForm = true
        open()
    }

    // Updates the bag row in place; activeBagId untouched.
    function openForEdit(bag) {
        resetForm()
        bagKind = String(bag.kind || "") === "tea" ? "tea" : "coffee"
        formMode = "edit"
        editBagId = bag.id
        prefillFromBag(bag)
        fRoastDate = bag.roastDate || ""
        fNotes = bag.notes || ""
        fFrozenDate = bag.frozenDate || ""
        fDefrostDate = bag.defrostDate || ""
        fFreeze = fFrozenDate.length > 0
        fStorageHint = bag.storageHint || ""
        fOpenedDate = bag.openedDate || ""
        _openedFields = formFields()
        mode = "form"
        _armedForm = true
        open()
        // onBagReady takes Visualizer's copy while the form is untouched.
        BeanUiService.refreshVisualizerBag(bag.id)
        if (fBeanBaseId.length === 0)
            editLinkBar.prefill([fRoaster, fCoffee].filter(function(x) { return x.length > 0 }).join(" "))
        maybeFindProductPage()
    }

    // "Find in Bean Base" on the bag card.
    function openForEditAndLink(bag) {
        openForEdit(bag)
        if (fBeanBaseId.length === 0)
            editLinkBar.prefillAndSearch([fRoaster, fCoffee].filter(function(x) { return x.length > 0 }).join(" "))
    }

    // `bag` must carry the bag-shaped keys. `keepActive`: a just-created bag
    // that must not take over the selection.
    function applySelection(bagId, bag, keepActive) {
        if (_selectionPending) return
        errorMessage = ""
        _selectionPending = true
        _selectionBagId = bagId
        _selectionBag = bag
        if (root.context === "historicalShot" || root.context === "postShot") {
            updateShotSnapshot(bagId, bag)
            return
        } else {
            if (root.activateOnSave && !keepActive) {
                BagService.requestActivateBag(bagId)
                return
            }
            finishSelection()
        }
    }

    function updateShotSnapshot(bagId, bag) {
        var sid = root.shotId ?? 0
        if (sid <= 0 || root.reviewSessionId === "") {
            _selectionPending = false
            errorMessage = TranslationManager.translate(
                "changebeans.selection.shotUpdateFailed", "Could not update the shot's bean details. Please try again.")
            return
        }
        // A bean confirmed in the form (bagId -1) sends values, which the host
        // places in a bag (bean-values "Finding a bag for a bean").
        var metadata = bagId > 0 ? { "bagId": bagId } : {
            "beanBrand": bag.roasterName || "",
            "beanType": bag.coffeeName || "",
            "roastDate": bag.roastDate || "",
            "roastLevel": bag.roastLevel || "",
            "beanBaseJson": bag.beanBaseData || "",
            "beanBaseId": bag.beanBaseId ? String(bag.beanBaseId) : "",
            "frozenDate": bag.frozenDate || "",
            "defrostDate": bag.defrostDate || "",
            "storageHint": bag.storageHint || "",
            "openedDate": bag.openedDate || ""
        }
        _shotUpdateRequest = ShotReviewActions.executeFileOperation("updateReviewShot", {
            reviewId: root.reviewSessionId, shotId: sid, metadata: metadata
        })
        if (_shotUpdateRequest === "") {
            _selectionPending = false
            errorMessage = TranslationManager.translate(
                "changebeans.selection.shotUpdateFailed", "Could not update the shot's bean details. Please try again.")
        }
    }

    function finishSelection() {
        if (!_selectionPending) return
        var id = _selectionBagId
        var bag = _selectionBag
        _selectionPending = false
        _selectionBagId = -1
        _selectionBag = ({})
        root.bagSelected(id, bag)
        root.close()
    }

    // Inventory rows carry the bag id under "id" (CoffeeBag::toVariantMap);
    // `bagId` is only set on non-inventory rows (-1).
    function resolveBagId(row) {
        if (row.bagId !== undefined && row.bagId > 0) return row.bagId
        if (row.id !== undefined && row.id > 0) return row.id
        return -1
    }

    function selectResult(row) {
        var bagId = resolveBagId(row)
        if (row.tier === 0 && bagId > 0) {
            if (root.context === "inventory") {
                // "Add New Bag": an inventory pick means another bag of the same
                // coffee. A roast date that already has a bag reuses it
                // (bag-inventory-view).
                openFormFromResult(row)
            } else {
                applySelection(bagId, row)
            }
        } else {
            openFormFromResult(row)
        }
    }

    function confirmForm() {
        Keyboard.commit()
        for (const field of [roastDateField, frozenDateField, defrostDateField, openedDateField])
            field.commit()
        errorMessage = ""
        if (fRoaster.trim().length === 0 && fCoffee.trim().length === 0) {
            errorMessage = root.isTea
                ? TranslationManager.translate("changebeans.form.teaRequired", "Enter a brand or tea name")
                : TranslationManager.translate("changebeans.form.identityRequired", "Enter a roaster or coffee name")
            return
        }
        // Create mode does this in onBagCreated, once the bag is known new, not reused.
        var imageKey = BeanUiService.bagImageKey(savedBagId, fBeanBaseId)
        if (formMode === "edit" && imageKey.length > 0 && fLink.trim() !== _openedLink && fLink.trim().length > 0)
            BeanUiService.refreshBagImage(imageKey, fCoffee.trim(), fLink.trim())
        var fields = formFields()
        if (formMode === "edit") {
            // Only what changed here, so a field Visualizer changed meanwhile is
            // not overwritten. A link change replaces the blob whole.
            let changed = BagService.editChanges(_openedFields, fields, fLinkDirty)
            if (Object.keys(changed).length > 0) {
                _pendingUpdateBagId = editBagId
                _pendingUpdateReason = ""
                _awaitingUpdate = true
                BagService.requestUpdateBag(editBagId, changed)
            } else {
                root.close()
            }
        } else if (root.context === "historicalShot") {
            // Placed, not created: a bag this makes is finished and stays out
            // of the inventory (change-beans-dialog).
            applySelection(-1, fields)
        } else {
            _awaitingCreate = true
            BagService.requestCreateBag(fields)
        }
    }

    // As requestUpdateBag/requestCreateBag take them.
    function formFields() {
        var mergedBlob = stagedBlob
        var fields = {
            "roasterName": fRoaster.trim(),
            "coffeeName": fCoffee.trim(),
            "roastDate": fRoastDate.length === 10 ? fRoastDate : "",
            // Tea bags carry no roast level (teaType lives in the blob).
            "roastLevel": isTea ? "" : fRoastLevel,
            "beanBaseId": fBeanBaseId,
            "beanBaseData": mergedBlob,
            "doseWeightG": ValueText.typedNumber(fDose),
            // Only the anchor is stored.
            "yieldValue": fYieldAnchor === "ratio"
                ? (ValueText.typedNumber(fYieldRatio) > 0
                   ? Math.max(RecipeContext.preferences.minRatio, Math.min(RecipeContext.preferences.maxRatio, ValueText.typedNumber(fYieldRatio))) : 0)
                : ValueText.typedNumber(fYield),
            "yieldMode": (fYieldAnchor === "ratio" && ValueText.typedNumber(fYieldRatio) > 0) ? "ratio"
                       : (fYieldAnchor === "absolute" && ValueText.typedNumber(fYield) > 0) ? "absolute"
                       : "none",
            "notes": fNotes,
            "frozenDate": fFreeze ? (fFrozenDate.length === 10 ? fFrozenDate : DateUtils.toIso()) : "",
            // Written in every freeze state: the plan matters most while frozen.
            "storageHint": fStorageHint
        }
        if (fromScan && ValueText.typedNumber(scanWeight) > 0)
            fields.startWeightG = ValueText.typedNumber(scanWeight)
        // kind is immutable after creation.
        if (formMode !== "edit")
            fields["kind"] = bagKind
        if (formMode === "edit") {
            // defrostDate follows the freeze toggle, unlike storageHint/openedDate:
            // frozenDate and defrostDate are one axis, retired together. Clearing
            // across axes is the error; within one axis it is coherent.
            fields["defrostDate"] = fFreeze ? (fDefrostDate.length === 10 ? fDefrostDate : "") : ""
            // Edit-mode only: a portion's first shot stamps it
            // (MainController::onShotEnded). Independent of the freeze axis.
            fields["openedDate"] = fOpenedDate.length === 10 ? fOpenedDate : ""
        } else {
            fields["defrostDate"] = ""
            fields["inInventory"] = true
        }
        return fields
    }

    DecenzaDialog {
        id: revertConfirmDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(Theme.scaled(420), parent ? parent.width * 0.9 : Theme.scaled(420))
        modal: true
        closePolicy: Dialog.CloseOnEscape
        padding: Theme.scaled(20)

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 1
            border.color: Theme.borderColor
        }

        contentItem: ColumnLayout {
            spacing: Theme.scaled(16)

            Accessible.role: Accessible.Dialog
            Accessible.name: trRevertConfirm.text

            Tr {
                id: trRevertConfirm
                Layout.fillWidth: true
                key: "changebeans.form.revert.confirm"
                fallback: "Restore the original Bean Base data? Your edits to the bean details are discarded and the bag is saved."
                font: Theme.bodyFont
                color: Theme.textColor
                wrapMode: Text.Wrap
                Accessible.ignored: true
            }

            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: Theme.scaled(10)

                AccessibleButton {
                    text: TranslationManager.translate("common.button.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("common.button.cancel", "Cancel")
                    onClicked: revertConfirmDialog.close()
                }
                AccessibleButton {
                    text: TranslationManager.translate("changebeans.form.revert.confirmButton", "Revert & save")
                    accessibleName: TranslationManager.translate("changebeans.form.revert.accessible", "Revert edited values to the original Bean Base data and save")
                    onClicked: {
                        revertConfirmDialog.close()
                        root.performRevert()
                    }
                }
            }
        }
    }

    function continueAfterPhoto(bagId, bag) {
        if (bag.openedBags?.length && root.context !== "postShot" && root.context !== "historicalShot") {
            root._awaitingCreate = true
            finishBagPicker.newBag = bag
            finishBagPicker.chosen = -1
            finishBagPicker.open()
            return
        }
        root.selectCreatedBag(bagId, bag)
    }

    LocalFileTransfer {
        id: fallbackUpload
        property var savedBag: null
        property var savedId
        property string key: ""
        onFinished: function(success, result, reason) {
            if (!success) { complete(false); return }
            BeanUiService.saveScanFallback(key, result.transferId)
        }
        function complete(success) {
            if (!savedBag) return
            const bag = savedBag
            savedBag = null
            key = ""
            root._awaitingCreate = false
            if (!success) {
                reusedBagToast.parent = root.parent
                reusedBagToast.show(TranslationManager.translate("scan.photoFailed",
                    "Bag saved. Could not keep the front photo."))
            }
            root.continueAfterPhoto(savedId, bag)
        }
    }
    Connections {
        target: BeanUiService
        function onBagImageImported(key) {
            if (key === fallbackUpload.key) fallbackUpload.complete(true)
        }
        function onBagImageImportFailed(key, reason) {
            if (key === fallbackUpload.key) fallbackUpload.complete(false)
        }
    }

    Connections {
        target: BagService
        function onBagCreated(bagId, bag) {
            if (!root._awaitingCreate) return
            root._awaitingCreate = false
            if (bagId <= 0) {
                root.errorMessage = TranslationManager.translate(
                    "changebeans.form.createFailed", "Could not save the bag — please try again")
                return
            }
            // Warm the image now that the row id (its cache key) exists; linked
            // bags were warmed at entry pick. An extraction photo URL wins, keyed
            // on the canonical id when set (extract-then-pick: the card reads the
            // canonical id). A reused bag keeps its own photo.
            const reused = bag.reused === true
            // Storage may have rejected a near-match and removed its canonical ID.
            const savedCanonical = String(bag.beanBaseId ?? "")
            const savedKey = BeanUiService.bagImageKey(bagId, savedCanonical)
            if (!reused && root._extractedImageUrl.length > 0)
                BeanUiService.replaceBagImageFromUrl(
                    savedKey,
                    root._extractedImageUrl)
            else if (!reused && savedCanonical.length === 0 && root.fLink.trim().length > 0)
                BeanUiService.ensureBagImage(
                    savedKey, root.fCoffee.trim(), root.fLink.trim())
            else if (!reused && root.fLink.trim().length > 0 && root.fLink.trim() !== root._openedLink)
                BeanUiService.refreshBagImage(
                    savedKey, root.fCoffee.trim(), root.fLink.trim())
            if (reused) {
                const reusedMessage = TranslationManager.translate("changebeans.form.reusedBag",
                    "You already have this roast, so its bag was reopened. Use Edit to change its details.")
                // A Popup places its declared items in its content item, which
                // hides on close (qquickpopup.cpp:2421 contentData -> qquickitem.cpp:3414
                // setParentItem); root.parent is Overlay.overlay (set at the top).
                reusedBagToast.parent = root.parent
                reusedBagToast.show(reusedMessage)
                AccessibilityManager.announce(reusedMessage)
            }
            if (!reused && root.fromScan) {
                root._awaitingCreate = true
                fallbackUpload.savedBag = bag
                fallbackUpload.savedId = bagId
                fallbackUpload.key = savedKey
                if (!fallbackUpload.start([root.scanFront], "bagPhoto", ({})))
                    fallbackUpload.complete(false)
                return
            }
            root.continueAfterPhoto(bagId, bag)
        }

        function onOperationCompleted(requestId, operation, bagId, success, result, reason) {
            if (!finishBagPicker.finishRequest || requestId !== finishBagPicker.finishRequest) return
            finishBagPicker.finishRequest = ""
            if (!success) {
                const message = TranslationManager.translate("changebeans.finishFailed",
                    "New bag saved. Could not finish the other bag. Check Beans.")
                reusedBagToast.parent = root.parent
                reusedBagToast.show(message)
                AccessibilityManager.announce(message)
            }
            finishBagPicker.resume()
        }
    }

    SelectionDialog {
        id: finishBagPicker
        property var newBag: null
        property int chosen: -1
        property string finishRequest: ""
        title: TranslationManager.translate("changebeans.finishTitle", "Finish an open bag?")
        cancelLabel: TranslationManager.translate("changebeans.keepOpen", "Keep all bags open")
        options: (newBag?.openedBags ?? []).map(bag => bag.roastDate
            ? TranslationManager.translate("changebeans.finishRoast", "Finish roast %1").arg(BagLifecycleLabels.formatDate(bag.roastDate))
            : TranslationManager.translate("changebeans.finishOpened", "Finish bag opened %1 (#%2)").arg(BagLifecycleLabels.formatDate(bag.openedDate)).arg(bag.id))
        onSelected: function(index, value) { chosen = index }
        onClosed: {
            if (!newBag || !root.visible) return
            if (chosen < 0) {
                resume()
                return
            }
            const old = newBag.openedBags[chosen]
            finishRequest = BagService.requestUpdateBag(old.id, {inInventory: false}, old)
        }

        function resume() {
            const saved = newBag
            newBag = null
            root._awaitingCreate = false
            if (root.visible && saved) root.selectCreatedBag(saved.id, saved)
        }
    }

    function selectCreatedBag(bagId, bag) {
        // A bag all in the freezer doesn't take over from the bag in use: a new
        // one the form froze, or a reused one frozen with no portion thawed.
        const inFreezer = bag.reused === true ? (bag.frozenDate ?? "") !== "" && (bag.defrostDate ?? "") === ""
                                 : root.fFreeze
        const keepActive = inFreezer && BagService.activeBagId > 0
        root.applySelection(bagId, bag, keepActive)
        // The Apply or Create recipe chosen in the form, now that the bag exists.
        if (root.context !== "postShot" && root.context !== "historicalShot"
            && root._suggestionsShown && newBagSuggestions.pendingAction !== "")
            newBagSuggestions.runPending(bagId, bag.roasterName ?? "", bag.coffeeName ?? "", bag.beanBaseId ?? "",
                                         !keepActive)
    }

    // One instance for every result's info button, re-pointed at the tapped row.
    BeanBaseDetailsPopup {
        id: canonicalPreviewPopup
        isTea: root.isTea
    }

    StatusToast { id: reusedBagToast }

    onAboutToShow: {
        // Tea mode drops the Visualizer canonical lane and keeps only tea bags.
        BeanSearchService.bagKind = isTea ? "tea" : ""
        if (!_armedForm) {
            mode = "search"
            errorMessage = ""
            searchField.setTextSilently("")
            BeanSearchService.query = ""
            BeanSearchService.refresh()
        }
        _armedForm = false
    }

    onOpened: {
        _refreshHistoryLists()
        _suggestionsShown = false
        if (mode === "search")
            searchField.field.forceActiveFocus()
        else if (fRoaster.length === 0 && fCoffee.length === 0)
            roasterInput.forceActiveFocus()
        else if (isTea)
            teaHarvestField.textField.forceActiveFocus()
        else
            roastDateField.textField.forceActiveFocus()

        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
            AccessibilityManager.announce(mode === "search"
                ? (root.isTea ? TranslationManager.translate("changebeans.accessible.searchTea", "Search past tea bags")
                              : TranslationManager.translate("changebeans.accessible.searchOpened", "Change Beans dialog. Search beans"))
                : formTitleText.text)
        }
    }

    onClosed: {
        scanner.close()
        clearScan()
        BeanUiService.abandonDiagnosticOperation(root._pageSearchOperationId)
        root._pageSearchOperationId = ""
        root._pageSearchToken = ""
        root._pendingSuggestion = ""
        root._scanQuery = ""
        abandonInfoExtraction()
        _awaitingCreate = false
        finishBagPicker.newBag = null
        finishBagPicker.finishRequest = ""
        finishBagPicker.close()
        // A late page result must not spend an AI call for a closed form.
        fetchingInfo = false
        infoStatus = ""
        _fetchUrl = ""
    }

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.width: 1
        border.color: Theme.borderColor
    }

    contentItem: KeyboardAwareContainer {
        id: keyboardContainer
        inOverlay: true
        implicitWidth: root.width
        implicitHeight: Math.min(mainColumn.implicitHeight,
                                 root.parent ? root.parent.height * 0.9 : mainColumn.implicitHeight)
        textFields: [searchField.field, roasterInput.textField, coffeeInput.textField, roastDateField.textField,
                     editLinkBar.textField, teaTypeField.textField, gardenField.textField, cultivarField.textField,
                     brewTempField.textField, leafRatioField.textField, steepTimeField.textField,
                     teaHarvestField.textField, scanWeightInput, doseInput, yieldInput, yieldRatioInput,
                     notesInput, frozenDateField.textField, defrostDateField.textField,
                     openedDateField.textField,
                     originField.textField, regionField.textField, farmField.textField,
                     producerField.textField, varietyField.textField, elevationField.textField,
                     processField.textField, harvestField.textField, qualityScoreField.textField,
                     placeOfPurchaseField.textField, tastingNotesField.textField, urlField.textField]
        targetFlickable: formFlickable

        ColumnLayout {
            id: mainColumn
            anchors.fill: parent
            spacing: 0

            // ===== Header =====
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(50)
                Layout.topMargin: Theme.scaled(10)

                Text {
                    id: formTitleText
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.scaled(20)
                    anchors.verticalCenter: parent.verticalCenter
                    text: {
                        if (root.mode === "search")
                            return root.context === "inventory"
                                ? TranslationManager.translate("changebeans.title.addBag", "Add Bag")
                                : TranslationManager.translate("changebeans.title", "Change Beans")
                        return root.formMode === "edit"
                            ? TranslationManager.translate("changebeans.title.editBag", "Edit Bag")
                            : TranslationManager.translate("changebeans.title.newBag", "New Bag")
                    }
                    font: Theme.titleFont
                    color: Theme.textColor
                    Accessible.ignored: true  // announced on open
                }

                // In the header so they're reachable without scrolling.
                Row {
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.scaled(8)
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: Theme.scaled(8)

                    HideKeyboardButton {
                        anchors.verticalCenter: parent.verticalCenter
                    }

                    AccessibleButton {
                        visible: root.mode === "form"
                        anchors.verticalCenter: parent.verticalCenter
                        height: Theme.scaled(38)
                        leftPadding: Theme.scaled(14)
                        rightPadding: Theme.scaled(14)
                        text: TranslationManager.translate("common.cancel", "Cancel")
                        accessibleName: TranslationManager.translate("changebeans.form.accessible.cancel", "Cancel bag details")
                        enabled: !root._awaitingCreate && !root._awaitingUpdate
                        onClicked: root.close()
                    }

                    AccessibleButton {
                        visible: root.mode === "form"
                        anchors.verticalCenter: parent.verticalCenter
                        height: Theme.scaled(38)
                        leftPadding: Theme.scaled(14)
                        rightPadding: Theme.scaled(14)
                        primary: true
                        enabled: !root._awaitingCreate && !root._awaitingUpdate && !root._selectionPending
                        text: root.formMode === "edit" || root.context === "historicalShot"
                            ? TranslationManager.translate("common.save", "Save")
                            : TranslationManager.translate("changebeans.form.create", "Add Bag")
                        accessibleName: root.formMode === "edit"
                            ? TranslationManager.translate("changebeans.form.accessible.save", "Save bag changes")
                            : root.context === "historicalShot"
                            ? TranslationManager.translate("changebeans.form.accessible.saveShotBean", "Save these beans to the shot")
                            : TranslationManager.translate("changebeans.form.accessible.create", "Create bag")
                        onClicked: root.confirmForm()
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

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                Layout.topMargin: Theme.spacingSmall
                visible: root.fromScan && root.mode === "form" && scanStatus.text.length > 0
                Text {
                    id: scanStatus
                    Layout.fillWidth: true
                    textFormat: Text.PlainText
                    font: Theme.captionFont
                    color: Theme.textColor
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                    text: {
                        if (root._awaitingCreate) return TranslationManager.translate("scan.saving", "Saving bag…")
                        if (root._scanQuery) return TranslationManager.translate("scan.lookup", "Checking Bean Base…")
                        if (root._searchingForPage || root._pendingSuggestion)
                            return TranslationManager.translate("scan.findPage", "Finding product page…")
                        if (root.fetchingInfo) return root.infoStatus
                        if (root._suggestedUrl)
                            return root._suggestedUrl
                        if (root.scanBest)
                            return TranslationManager.translate("scan.best", "Best match: %1").arg(root.scanBest.roastName)
                        return root.findPageStatus
                    }
                    onTextChanged: if (root.visible && root.fromScan && text && AccessibilityManager.enabled)
                        AccessibilityManager.announce(text)
                }
                AccessibleButton {
                    id: scanAction
                    visible: !root._awaitingCreate && !root._scanQuery && !root._searchingForPage
                        && !root._pendingSuggestion && !root.fetchingInfo && (!!root._suggestedUrl || !!root.scanBest)
                    text: root._suggestedUrl ? TranslationManager.translate("changebeans.form.findPage.use", "Use this page")
                         : TranslationManager.translate("scan.link", "Link")
                    accessibleName: text + " " + scanStatus.text
                    onClicked: {
                        if (root._suggestedUrl) root.useSuggestedPage()
                        else if (root.scanBest) editLinkBar.entrySelected(root.scanBest)
                    }
                }
                DismissPageButton { visible: scanAction.visible && !!root._suggestedUrl }
            }

            Text {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                Layout.topMargin: Theme.spacingSmall
                Layout.bottomMargin: Theme.spacingSmall
                visible: root.errorMessage.length > 0
                text: root.errorMessage
                textFormat: Text.PlainText
                font: Theme.bodyFont
                color: Theme.warningColor
                wrapMode: Text.Wrap
                Accessible.role: Accessible.AlertMessage
                Accessible.name: text
                Accessible.focusable: true
            }

            // ===== Search page =====
            ColumnLayout {
                visible: root.mode === "search"
                Layout.fillWidth: true
                Layout.margins: Theme.scaled(16)
                spacing: Theme.scaled(10)

                // Stays visible while typing, when the placeholder is gone.
                Text {
                    Layout.fillWidth: true
                    // Tea searches past tea bags only (no Bean Base for tea).
                    text: root.isTea
                        ? TranslationManager.translate("changebeans.search.labelTea", "Search your past tea bags")
                        : TranslationManager.translate("changebeans.search.label", "Search your bags and the Loffee Labs Bean Base")
                    font: Theme.captionFont
                    color: Theme.textSecondaryColor
                    wrapMode: Text.Wrap
                    Accessible.ignored: true  // the field below carries the name
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(8)

                    SearchField {
                        id: searchField
                        Layout.fillWidth: true
                        placeholder: root.isTea
                            ? TranslationManager.translate("changebeans.teaPlaceholder", "Search brand or tea")
                            : TranslationManager.translate("changebeans.search.placeholder", "Search roaster or coffee")
                        accessibleName: root.isTea
                            ? TranslationManager.translate("changebeans.accessible.searchTea", "Search past tea bags")
                            : TranslationManager.translate("changebeans.search.accessible", "Search beans")
                        // The Bean Base lane debounces its own requests (BeanBaseClient::search).
                        onQueryChanged: function(query) { BeanSearchService.query = query }
                    }

                    BusyIndicator {
                        running: BeanSearchService.searching
                        visible: running
                        implicitWidth: Theme.scaled(28)
                        implicitHeight: Theme.scaled(28)
                        Accessible.ignored: true
                    }
                }

                ListView {
                    id: resultsList
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(340)
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    model: BeanSearchService.results
                    spacing: Theme.scaled(4)

                    delegate: Rectangle {
                        id: resultRow
                        required property var modelData
                        required property int index

                        width: resultsList.width
                        height: Theme.scaled(56)
                        radius: Theme.scaled(8)
                        color: Theme.backgroundColor
                        border.width: 1
                        border.color: resultRow.isActiveBag ? Theme.primaryColor : Theme.borderColor
                        Accessible.ignored: true

                        // Delegates are recreated on every model reset, so the
                        // one-shot get() read stays in sync with the row data.
                        readonly property var rowData: BeanSearchService.get(resultRow.index)
                        readonly property int rowBagId: root.resolveBagId(resultRow.rowData)
                        readonly property bool isActiveBag: resultRow.modelData.tier === 0 && rowBagId > 0
                            && rowBagId === root.selectedBagId

                        // Only canonical-sourced rows carry a blob beyond what
                        // the row shows; it tells same-name near-duplicates apart.
                        readonly property bool canPreview:
                            (resultRow.modelData.sources === "beanbase" || resultRow.modelData.sources === "beanbase+history")
                            && ((resultRow.rowData && resultRow.rowData.beanBaseData) || "").length > 0

                        readonly property string primaryText: BagName.fullName(resultRow.modelData)

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.scaled(12)
                            anchors.rightMargin: Theme.scaled(12)
                            spacing: Theme.scaled(8)
                            // Above the row overlay so the info button gets its
                            // own taps; taps on the Texts and chips fall through.
                            z: 1

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: Theme.scaled(2)

                                Text {
                                    Layout.fillWidth: true
                                    text: resultRow.primaryText
                                    // Bean Base free text — never let AutoText parse it as markup
                                    textFormat: Text.PlainText
                                    font.family: Theme.bodyFont.family
                                    font.pixelSize: Theme.bodyFont.pixelSize
                                    font.bold: true
                                    color: Theme.textColor
                                    elide: Text.ElideRight
                                    Accessible.ignored: true
                                }

                                Text {
                                    Layout.fillWidth: true
                                    visible: text.length > 0
                                    // Bean Base rows have no roast date; their detail
                                    // line tells same-name near-duplicates apart.
                                    text: resultRow.modelData.roastDate || resultRow.modelData.detail || ""
                                    textFormat: Text.PlainText
                                    font: Theme.captionFont
                                    color: Theme.textSecondaryColor
                                    elide: Text.ElideRight
                                    Accessible.ignored: true
                                }
                            }

                            // Details preview
                            StyledIconButton {
                                Layout.alignment: Qt.AlignVCenter
                                visible: resultRow.canPreview
                                implicitWidth: Theme.scaled(36)
                                implicitHeight: Theme.scaled(36)
                                icon.source: "qrc:/icons/info.svg"
                                accessibleName: root.isTea
                                    ? TranslationManager.translate("bagcard.accessible.teaDetails", "Show all tea details")
                                    : TranslationManager.translate("changebeans.result.details", "Show all bean details")
                                onClicked: {
                                    canonicalPreviewPopup.beanBaseJson =
                                        (resultRow.rowData && resultRow.rowData.beanBaseData) || ""
                                    canonicalPreviewPopup.open()
                                }
                            }

                            // Source chip
                            Rectangle {
                                Layout.alignment: Qt.AlignVCenter
                                implicitWidth: chipText.implicitWidth + Theme.scaled(16)
                                implicitHeight: chipText.implicitHeight + Theme.scaled(8)
                                radius: height / 2
                                color: resultRow.modelData.tier === 0 ? Theme.primaryColor : Theme.backgroundColor
                                border.width: resultRow.modelData.tier === 0 ? 0 : 1
                                border.color: Theme.textSecondaryColor

                                Text {
                                    id: chipText
                                    anchors.centerIn: parent
                                    text: root.sourceLabel(resultRow.modelData.sources, resultRow.modelData.tier)
                                    font: Theme.captionFont
                                    color: resultRow.modelData.tier === 0 ? Theme.primaryContentColor : Theme.textSecondaryColor
                                    Accessible.ignored: true
                                }
                            }

                            Rectangle {
                                Layout.alignment: Qt.AlignVCenter
                                visible: linkChipText.text.length > 0
                                implicitWidth: linkChipText.implicitWidth + Theme.scaled(16)
                                implicitHeight: linkChipText.implicitHeight + Theme.scaled(8)
                                radius: height / 2
                                color: Theme.backgroundColor
                                border.width: 1
                                border.color: Theme.textSecondaryColor

                                Text {
                                    id: linkChipText
                                    anchors.centerIn: parent
                                    text: root.linkStateLabel(resultRow.modelData.linkState)
                                    font: Theme.captionFont
                                    color: Theme.textSecondaryColor
                                    Accessible.ignored: true
                                }
                            }
                        }

                        AccessibleMouseArea {
                            anchors.fill: parent
                            accessibleName: resultRow.primaryText
                                + (resultRow.modelData.detail ? ", " + resultRow.modelData.detail : "")
                                + ", " + root.sourceLabel(resultRow.modelData.sources, resultRow.modelData.tier)
                                + (root.linkStateLabel(resultRow.modelData.linkState)
                                    ? ", " + root.linkStateLabel(resultRow.modelData.linkState) : "")
                                + (resultRow.isActiveBag
                                    ? ", " + TranslationManager.translate("accessibility.selected", "selected") : "")
                            accessibleItem: resultRow
                            onAccessibleClicked: {
                                Keyboard.commit()
                                root.selectResult(BeanSearchService.get(resultRow.index))
                            }
                        }
                    }

                    // Tier 5: manual entry, not in the model. First while the
                    // search is empty, last once a query narrows things.
                    header: BeanSearchService.query.length === 0 ? manualEntryComponent : null
                    footer: BeanSearchService.query.length > 0 ? manualEntryComponent : null

                    Component {
                        id: manualEntryComponent
                        Item {
                        width: resultsList.width
                        height: Theme.scaled(60)

                        RowLayout {
                            anchors.fill: parent
                            anchors.topMargin: Theme.scaled(4)
                            anchors.bottomMargin: Theme.scaled(4)
                            spacing: Theme.scaled(8)
                            uniformCellSizes: true

                            AccessibleButton {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                visible: root.context === "inventory"
                                text: TranslationManager.translate("scan.bag", "Scan bag")
                                accessibleName: text
                                onClicked: { Keyboard.commit(); scanner.open() }
                            }
                            AccessibleButton {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                icon.source: "qrc:/icons/plus.svg"
                                text: TranslationManager.translate("changebeans.enterManually", "Enter manually")
                                accessibleName: root.isTea
                                    ? TranslationManager.translate("changebeans.manualTea", "Enter tea details manually")
                                    : TranslationManager.translate("changebeans.accessible.enterManually", "Enter bean details manually")
                                onClicked: {
                                    Keyboard.commit()
                                    root.openManualEntry(searchField.field.text)
                                }
                            }
                        }
                        }
                    }
                }

                AccessibleButton {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(44)
                    text: TranslationManager.translate("common.cancel", "Cancel")
                    accessibleName: root.isTea ? text
                        : TranslationManager.translate("changebeans.accessible.cancel", "Cancel changing beans")
                    onClicked: root.close()
                }
            }

            // ===== Bag details form =====
            Flickable {
                id: formFlickable
                visible: root.mode === "form"
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(formColumn.implicitHeight + keyboardContainer.estimatedKeyboardHeight,
                                                 root.parent ? root.parent.height * 0.9 - Theme.scaled(60) : formColumn.implicitHeight)
                contentHeight: formColumn.implicitHeight + keyboardContainer.estimatedKeyboardHeight
                contentWidth: width
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick

                ColumnLayout {
                    id: formColumn
                    width: formFlickable.width
                    spacing: Theme.scaled(10)

                    Item { Layout.preferredHeight: Theme.scaled(6) }

                    // First-time tea entry opens directly on the blank form.
                    AccessibleButton {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                        visible: root.isTea && root.context === "inventory" && root.formMode === "create"
                            && !root.fromScan && !root.fCoffee && !root.fRoaster && !root.browserUnloadDirty
                        text: TranslationManager.translate("scan.bag", "Scan bag")
                        accessibleName: text
                        onClicked: { Keyboard.commit(); scanner.open() }
                    }

                    // --- Bean Base link (edit mode: saving propagates it to every
                    // shot pulled with this bag). Shown in create mode too, so a
                    // history pick is linkable without a save first.
                    Item {
                        visible: !root.isTea
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                        implicitHeight: editLinkBar.implicitHeight

                        BeanBaseSearchBar {
                            id: editLinkBar
                            anchors.left: parent.left
                            anchors.right: parent.right
                            linked: root.fBeanBaseId.length > 0
                            linkedLabel: {
                                var bb = root.formBeanBase
                                var name = [bb.roasterName || root.fRoaster, bb.roastName || root.fCoffee]
                                    .filter(function(x) { return x && x.length > 0 }).join(" ")
                                return name
                            }

                            onQueryEdited: if (root.fromScan) root.discardScanMatch(false)
                            onEntrySelected: function(entry) {
                                root.selectCatalogEntry(entry)
                                // Merged in onCanonicalDetails.
                                BeanUiService.fetchCanonicalDetails(entry)
                                BeanUiService.ensureBagImage(
                                    String(entry.id || ""), entry.roastName || "", entry.link || "")
                            }
                            onUnlinkRequested: {
                                root.fBeanBaseId = ""
                                if (root.fromScan) root.setCatalogDetails({})
                                else {
                                    root.fBeanBaseData = ""
                                    root.syncDetailFieldsFromBlob()
                                }
                                root.fLinkDirty = true
                            }
                        }
                    }

                    Connections {
                        target: BeanUiService
                        function onStateChanged() {
                            // A remote probe may have been acknowledged before the connection dropped.
                            if (!BeanUiService.ready && root._pendingSuggestion)
                                root.acceptOrDropSuggestion("unknown")
                        }
                        function onLinkStateResolved(url, state) {
                            if (url === root._pendingSuggestion)
                                root.acceptOrDropSuggestion(state)
                        }
                        function onPageTextReady(url, text, operationId) {
                            if (!root.fetchingInfo || operationId !== root._infoOperationId
                                    || url !== root._fetchUrl) return
                            root.infoStatus = TranslationManager.translate(
                                "changebeans.form.getInfo.extracting", "Extracting details…")
                            root._extractionRequestId = BeanUiService.extractCoffeeBagDetails(
                                url, text, root.bagKind, operationId)
                        }
                        function onPageTextFailed(url, error, operationId) {
                            if (!root.fetchingInfo || operationId !== root._infoOperationId
                                    || url !== root._fetchUrl) return
                            // Stage 2 (add-recipe-wizard-tea): an empty or blocked
                            // page goes to the provider's own web fetch.
                            if (BeanUiService.providerFetchMayRead(error) && BeanUiService.supportsUrlExtraction()) {
                                root.infoStatus = error === "blocked"
                                    ? TranslationManager.translate("changebeans.form.getInfo.stage2Blocked",
                                        "The shop's website refused the request — asking the AI to fetch it…")
                                    : TranslationManager.translate("changebeans.form.getInfo.stage2",
                                        "Page is script-rendered — asking the AI to fetch it…")
                                root._pageFailure = error
                                root._extractionRequestId = BeanUiService.extractCoffeeBagDetailsFromUrl(
                                    url, url, root.bagKind, operationId)
                                return
                            }
                            root.fetchingInfo = false
                            root.infoStatus = (error === "archiveUnavailable" || error === "archiveEmpty")
                                ? root.infoErrorText(error)
                                : TranslationManager.translate("changebeans.form.getInfo.pageFailed",
                                      "Couldn't read the page: %1").arg(root.infoErrorText(error))
                            if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled)
                                AccessibilityManager.announce(root.infoStatus)
                        }
                    }

                    Connections {
                        target: BeanUiService
                        function onSearchResults(query, entries) {
                            root.searchAfterScan(query, entries)
                        }
                        function onSearchFailed(query, status) {
                            if (status !== "superseded") root.searchAfterScan(query, [])
                            else if (root._scanQuery === query.toLowerCase()) root._scanQuery = ""
                        }
                        function onProductPageFound(requestToken, url, fields) {
                            if (requestToken !== root._pageSearchToken) return
                            root._searchingForPage = false
                            root.offerWebPage(url, fields)
                        }
                        function onProductPageSearchFailed(requestToken, error) {
                            if (requestToken !== root._pageSearchToken) return
                            root._searchingForPage = false
                            var wasExplicit = root._explicitSearch
                            if (error === "notFound") {
                                root.reportNoProductPage()
                                return
                            }
                            root._explicitSearch = false
                            if (error === "busy") {
                                // Transient and nothing was spent: it must not
                                // consume the one-shot.
                                root._pageSearchDone = false
                                if (wasExplicit)
                                    root.findPageStatus = root.infoErrorText("busy")
                                return
                            }
                            // notConfigured / webSearchUnsupported / a provider
                            // error (expired key, 401, 429, quota).
                            root.findPageStatus = TranslationManager.translate(
                                "changebeans.form.findPage.failed",
                                "Couldn't search for a product page: %1").arg(root.infoErrorText(error))
                            if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null
                                    && AccessibilityManager.enabled)
                                AccessibilityManager.announce(root.findPageStatus)
                        }
                        // Fill empty fields, correct Bean Base values, never touch
                        // one the user typed. The rule lives in
                        // BeanBaseBlob::applyExtraction, shared with web and MCP.
                        function onBagDetailsExtracted(requestId, requestToken, fields) {
                            if (!root.fetchingInfo || requestId !== root._extractionRequestId
                                    || requestToken !== root._fetchUrl) return
                            root._extractionRequestId = ""
                            root.fetchingInfo = false
                            root.applyPageDetails(fields)
                        }
                        function onBagDetailsExtractionFailed(requestId, requestToken, error) {
                            if (!root.fetchingInfo || requestId !== root._extractionRequestId
                                    || requestToken !== root._fetchUrl) return
                            root._extractionRequestId = ""
                            root.fetchingInfo = false
                            // Name the AI's own error: an overloaded provider is
                            // not the shop refusing it (#2322).
                            root.infoStatus = root.blockedEverywhere(error)
                                ? TranslationManager.translate("changebeans.form.getInfo.blockedThenAiFailed",
                                      "The shop's website refused this device, and the AI failed: %1")
                                      .arg(root.infoErrorText(error))
                                : root.infoErrorText(error)
                            if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled)
                                AccessibilityManager.announce(root.infoStatus)
                        }
                    }

                    Connections {
                        target: BeanUiService
                        function onCanonicalDetails(canonicalId, attrs) {
                            if (root.mode !== "form" || root.fBeanBaseId !== canonicalId)
                                return
                            try {
                                let blob = JSON.parse(root.fBeanBaseData)
                                for (let key in attrs)
                                    blob[key] = attrs[key]
                                root.setCatalogDetails(blob)
                            } catch (e) {
                                // Without the log this is indistinguishable from
                                // an empty API result.
                                WebDebugLogger.warn("BeanBase", "ChangeBeansDialog", ["dropping enrichment, corrupt staged blob:", e].map(String).join(" "))
                            }
                        }
                    }

                    Text {
                        visible: root.fromScan && text.length > 0
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.scaled(20)
                        textFormat: Text.PlainText
                        text: [root.webRoaster && root.webRoaster === root.fRoaster
                                  ? (root.isTea ? TranslationManager.translate("scan.checkBrand", "Check the suggested tea brand.")
                                      : TranslationManager.translate("scan.checkRoaster", "Check the roaster suggested by web search."))
                                  : "", root.webCoffee && root.webCoffee === root.fCoffee
                                  ? (root.isTea ? TranslationManager.translate("scan.checkTea", "Check the suggested tea name.")
                                      : TranslationManager.translate("scan.checkCoffee", "Check the coffee name suggested by web search."))
                                  : "", Object.keys(root.scanWebValues).length && !root.webRoaster && !root.webCoffee
                                  ? TranslationManager.translate("scan.checkDetails", "Check the details suggested by web search.")
                                  : "", root.scanCodes].filter(Boolean).join("\n")
                        color: Theme.textSecondaryColor
                        font: Theme.bodyFont
                        wrapMode: Text.Wrap
                    }
                    FieldRow {
                        visible: root.fromScan
                        labelKey: "scan.weight"
                        labelFallback: "Weight (g)"
                        StyledTextField {
                            Layout.fillWidth: true
                            id: scanWeightInput
                            text: root.scanWeight
                            placeholder: TranslationManager.translate("changebeans.form.grams", "g")
                            accessibleName: TranslationManager.translate("scan.grams", "Bag weight in grams")
                            inputMethodHints: Qt.ImhFormattedNumbersOnly
                            onTextEdited: root.scanWeight = text
                        }
                    }

                    // --- Identity: editable, linked or not ---
                    FieldRow {
                        labelKey: root.isTea ? "changebeans.form.brand" : "changebeans.form.roaster"
                        labelFallback: root.isTea ? "Brand:" : "Roaster:"

                        SuggestionField {
                            id: roasterInput
                            Layout.fillWidth: true
                            text: root.fRoaster
                            suggestions: root.roasterSuggestions()
                            accessibleName: root.isTea
                                ? TranslationManager.translate("changebeans.form.brand.accessible", "Brand")
                                : TranslationManager.translate("changebeans.form.roaster.accessible", "Roaster")
                            onTextEdited: function(t) {
                                if (root.fromScan) root.discardScanMatch(true)
                                root.fRoaster = t
                                root.requestFormCanonical(t)
                            }
                            // Not in onTextEdited: that fires per character and
                            // this runs a query.
                            onInputBlurred: root._refreshBeanTypes()
                            onSuggestionSelected: root._refreshBeanTypes()
                        }
                    }

                    FieldRow {
                        labelKey: root.isTea ? "changebeans.form.tea" : "changebeans.form.coffee"
                        labelFallback: root.isTea ? "Tea:" : "Coffee:"

                        SuggestionField {
                            id: coffeeInput
                            Layout.fillWidth: true
                            text: root.fCoffee
                            suggestions: root.coffeeSuggestions()
                            accessibleName: root.isTea
                                ? TranslationManager.translate("changebeans.form.tea.accessible", "Tea name")
                                : TranslationManager.translate("changebeans.form.coffee.accessible", "Coffee name")
                            onTextEdited: function(t) {
                                if (root.fromScan) root.discardScanMatch(true)
                                root.fCoffee = t
                                root.requestFormCanonical(root.fRoaster.length > 0 ? root.fRoaster + " " + t : t)
                            }
                            // A Bean Base suggestion pick links the bag too.
                            onSuggestionSelected: function(t) { root.adoptCanonicalByName(t) }
                        }
                    }

                    DetailField {
                        id: teaHarvestField
                        visible: root.isTea
                        labelKey: "beanbase.details.harvest"; labelFallback: "Harvest"
                        accessibleText: TranslationManager.translate("changebeans.details.flush.accessible", "Harvest or flush")
                        value: root.fFlush
                        detailKey: "flush"
                        onEdited: function(t) { root.fFlush = t }
                    }

                    // Keep a previously recorded roast date editable.
                    BeanDateField {
                        id: roastDateField
                        visible: !root.isTea || (root.formMode === "edit" && !!root._openedFields.roastDate)
                        labelKey: "changebeans.form.roastDate"
                        labelFallback: "Roasted"
                        value: root.fRoastDate
                        fieldAccessibleName: TranslationManager.translate("changebeans.form.roastDate.accessible", "Roast date, optional.")
                        calendarAccessibleName: TranslationManager.translate("changebeans.form.roastDate.openCalendar", "Open calendar to pick roast date")
                        onValueEdited: function(dateString) { root.fRoastDate = dateString }
                    }

                    // --- Roast level: a canonical degree outside the combo levels
                    // (e.g. "Light To Medium-light") shows as display text.
                    FieldRow {
                        visible: !root.isTea
                        labelKey: "changebeans.form.roastLevel"
                        labelFallback: "Roast level"

                        StyledComboBox {
                            id: roastLevelCombo
                            Layout.fillWidth: true
                            accessibleLabel: TranslationManager.translate("changebeans.form.roastLevel.accessible", "Roast level")
                            model: ["",
                                TranslationManager.translate("shotmetadata.roastlevel.light", "Light"),
                                TranslationManager.translate("shotmetadata.roastlevel.mediumlight", "Medium-Light"),
                                TranslationManager.translate("shotmetadata.roastlevel.medium", "Medium"),
                                TranslationManager.translate("shotmetadata.roastlevel.mediumdark", "Medium-Dark"),
                                TranslationManager.translate("shotmetadata.roastlevel.dark", "Dark")]
                            currentIndex: Math.max(0, model.indexOf(root.fRoastLevel))
                            displayText: root.fRoastLevel.length > 0 && currentIndex <= 0
                                ? root.fRoastLevel : currentText
                            onActivated: {
                                root.fRoastLevel = currentIndex > 0 ? currentText : ""
                                if (root.fromScan) root.scanEdits.degree = root.fRoastLevel
                            }
                        }
                    }

                    // --- Suggestions (new bag): Apply or Create recipe is carried
                    // out when the bag is saved (onBagCreated).
                    AccessibleButton {
                        visible: root.formMode === "create" && !root.isTea
                                 && root.context !== "postShot" && root.context !== "historicalShot"
                                 && root.fRoaster.trim().length > 0 && root.fCoffee.trim().length > 0
                        text: root._suggestionsShown
                              ? TranslationManager.translate("changebeans.form.refreshSuggestions", "Refresh suggestions")
                              : TranslationManager.translate("bagcard.suggestions", "Suggestions")
                        accessibleName: TranslationManager.translate("changebeans.form.accessible.suggestions",
                            "Suggestions: your history and the Visualizer community's for the coffee entered")
                        onClicked: {
                            root._suggestRoaster = root.fRoaster.trim()
                            root._suggestCoffee = root.fCoffee.trim()
                            root._suggestRoastLevel = root.fRoastLevel
                            root._suggestBeanBaseId = root.fBeanBaseId
                            root._suggestLink = root.fLink.trim()
                            root._suggestionsShown = true
                        }
                    }

                    CommunitySuggestionsCard {
                        id: newBagSuggestions
                        Layout.fillWidth: true
                        deferActions: true
                        isCoffee: !root.isTea
                        beanBrand: root._suggestionsShown && root.formMode === "create" ? root._suggestRoaster : ""
                        beanType: root._suggestionsShown && root.formMode === "create" ? root._suggestCoffee : ""
                        roastLevel: root._suggestRoastLevel
                        beanBaseId: root._suggestBeanBaseId
                        productUrl: root._suggestLink
                        // A frozen new bag doesn't take over the active bag (onBagCreated).
                        selectOnApply: !(root.fFreeze && BagService.activeBagId > 0)
                    }

                    // --- Bean details (add-bag-detail-editing), collapsed by default ---
                    // Header styled like StyledComboBox (36 / r8) so it reads as
                    // tappable; a bare label + right-arrow read as navigation.
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                        Layout.preferredHeight: Theme.scaled(36)
                        radius: Theme.scaled(8)
                        color: Theme.dropdownColor

                        Accessible.role: Accessible.Button
                        Accessible.name: trBeanDetails.text
                            + (root.formAttrLine.length > 0 ? ", " + root.formAttrLine : "")
                            + ", " + (root.detailsExpanded
                                ? TranslationManager.translate("common.expanded", "expanded")
                                : TranslationManager.translate("common.collapsed", "collapsed"))
                        Accessible.focusable: true
                        Accessible.onPressAction: detailsHeaderArea.clicked(null)

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.scaled(12)
                            anchors.rightMargin: Theme.scaled(12)
                            spacing: Theme.scaled(6)

                            Text {
                                id: trBeanDetails
                                text: root.isTea
                                    ? TranslationManager.translate("changebeans.form.teaDetails", "Tea details")
                                    : TranslationManager.translate("changebeans.form.beanDetails", "Bean details")
                                font: Theme.bodyFont
                                color: Theme.textColor
                                Accessible.ignored: true
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: !root.detailsExpanded && root.formAttrLine.length > 0
                                text: root.formAttrLineRich
                                textFormat: Text.StyledText
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                elide: Text.ElideRight
                                Accessible.ignored: true
                            }

                            Item { visible: root.detailsExpanded || root.formAttrLine.length === 0; Layout.fillWidth: true }

                            ColoredIcon {
                                source: "qrc:/icons/ArrowLeft.svg"
                                iconWidth: Theme.scaled(12)
                                iconHeight: Theme.scaled(12)
                                iconColor: Theme.textSecondaryColor
                                // ArrowLeft points west: -90 = down, +90 = up.
                                rotation: root.detailsExpanded ? 90 : -90
                                Accessible.ignored: true
                            }
                        }

                        MouseArea {
                            id: detailsHeaderArea
                            anchors.fill: parent
                            onClicked: root.detailsExpanded = !root.detailsExpanded
                        }
                    }

                    ColumnLayout {
                        visible: root.detailsExpanded
                        Layout.fillWidth: true
                        spacing: Theme.scaled(10)

                        DetailField {
                            id: urlField
                            labelKey: "changebeans.form.url"; labelFallback: "URL"
                            accessibleText: root.isTea
                                ? TranslationManager.translate("changebeans.teaUrl", "Tea product page URL")
                                : TranslationManager.translate("changebeans.form.url.accessible", "Roaster product page URL")
                            value: root.fLink
                            detailKey: "link"
                            onEdited: function(t) { root.fLink = t }
                        }

                        // The AI-found product page, offered rather than applied.
                        ColumnLayout {
                            Layout.leftMargin: Theme.scaled(20)
                            Layout.rightMargin: Theme.scaled(20)
                            Layout.fillWidth: true
                            spacing: Theme.scaled(4)
                            visible: !root.fromScan && (root._searchingForPage || root._suggestedUrl.length > 0
                                      || root._pendingSuggestion.length > 0
                                      || root.findPageStatus.length > 0)

                            Text {
                                Layout.fillWidth: true
                                visible: root._searchingForPage
                                         || root._pendingSuggestion.length > 0
                                text: TranslationManager.translate(
                                    "changebeans.form.findPage.searching",
                                    "No product URL — asking the AI to find one…")
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                wrapMode: Text.Wrap
                                Accessible.role: Accessible.StaticText
                                Accessible.name: text
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: root.findPageStatus.length > 0
                                text: root.findPageStatus
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                wrapMode: Text.Wrap
                                Accessible.role: Accessible.StaticText
                                Accessible.name: text
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: root._suggestedUrl.length > 0
                                text: TranslationManager.translate(
                                    "changebeans.form.findPage.found",
                                    "Found a possible product page at %1 — use it?")
                                    .arg(root.urlHost(root._suggestedUrl))
                                font: Theme.captionFont
                                color: Theme.textColor
                                wrapMode: Text.Wrap
                                Accessible.role: Accessible.StaticText
                                Accessible.name: text
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: root._suggestedUrl.length > 0
                                text: root._suggestedUrl
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                wrapMode: Text.WrapAnywhere
                                Accessible.ignored: true
                            }

                            // AccessibleButton, not ActionButton, which stretches
                            // to its layout; the trailing spacer keeps content width.
                            RowLayout {
                                Layout.fillWidth: true
                                visible: root._suggestedUrl.length > 0
                                spacing: Theme.scaled(10)

                                AccessibleButton {
                                    text: TranslationManager.translate(
                                        "changebeans.form.findPage.use", "Use this page")
                                    accessibleName: TranslationManager.translate(
                                        "changebeans.form.findPage.use.accessible",
                                        "Use the product page the AI found for this bag")
                                    onClicked: root.useSuggestedPage()
                                }
                                DismissPageButton {}

                                Item { Layout.fillWidth: true }
                            }
                        }

                        // "Get info from page". Needs a configured provider either
                        // way, or the press spends a page fetch to report none.
                        RowLayout {
                            id: infoRow
                            Layout.leftMargin: Theme.scaled(20)
                            Layout.rightMargin: Theme.scaled(20)
                            spacing: Theme.scaled(10)
                            // canFindProductPage already tests isConfigured.
                            readonly property bool canGetInfo: root.canFindProductPage
                                     || (root.linkIsUsable && BeanUiService
                                         && BeanUiService.isConfigured)
                            // A saved bag only. A bag being created from a Bean Base result
                            // already has a key (the canonical id), so the key alone is not enough.
                            readonly property string photoKey: root.savedBagId > 0
                                ? BeanUiService.bagImageKey(root.savedBagId, root.fBeanBaseId) : ""
                            // The bag the photo is for, fixed when the upload starts: the
                            // dialog is reused, so photoKey may be another bag by the end.
                            property string photoImportKey: ""
                            readonly property bool photoBusy: bagPhotoUpload.busy || photoImportKey.length > 0
                            visible: canGetInfo || photoKey.length > 0

                            // The screensaver's photo path: pick a file, upload it
                            // through ImportService, then the bean service keeps it.
                            function startPhotoUpload(fileUrl: url): void {
                                if (photoBusy || photoKey.length === 0 || !ImportService.ready || !BeanUiService.ready) return
                                photoImportKey = photoKey
                                root.infoStatus = TranslationManager.translate(
                                    "changebeans.form.addPhoto.adding", "Adding photo…")
                                if (!bagPhotoUpload.start([fileUrl], "bagPhoto", ({})))
                                    finishPhoto(false, "uploadUnavailable")
                            }
                            function finishPhoto(success: bool, reason: string): void {
                                photoImportKey = ""
                                root.infoStatus = success
                                    ? TranslationManager.translate("changebeans.form.addPhoto.added", "Photo added")
                                    : reason === "cancelled" ? ""
                                    : reason === "invalidImage"
                                    ? TranslationManager.translate("changebeans.form.addPhoto.invalid",
                                        "That file isn't a photo the app can read")
                                    : TranslationManager.translate("changebeans.form.addPhoto.failed",
                                        "Couldn't add the photo (%1)").arg(reason)
                                if (root.infoStatus.length > 0 && AccessibilityManager.enabled)
                                    AccessibilityManager.announce(root.infoStatus)
                            }

                            DecenzaFileDialog {
                                id: bagPhotoPicker
                                title: TranslationManager.translate("changebeans.form.addPhoto.pick", "Choose a bag photo")
                                nameFilters: ["Photos (*.jpg *.jpeg *.png *.webp)"]
                                onAccepted: infoRow.startPhotoUpload(selectedFile)
                            }
                            LocalFileTransfer {
                                id: bagPhotoUpload
                                onFinished: function(success, result, reason) {
                                    if (!success) { infoRow.finishPhoto(false, reason); return }
                                    BeanUiService.importBagImage(infoRow.photoImportKey, result.transferId)
                                }
                            }
                            Connections {
                                target: BeanUiService
                                function onBagImageImported(key) {
                                    if (key === infoRow.photoImportKey) infoRow.finishPhoto(true, "")
                                }
                                function onBagImageImportFailed(key, reason) {
                                    if (key === infoRow.photoImportKey) infoRow.finishPhoto(false, reason)
                                }
                            }

                            AccessibleButton {
                                visible: infoRow.canGetInfo && !root._suggestedUrl
                                enabled: !root.fetchingInfo && !root._searchingForPage
                                         && !root._pendingSuggestion && !root._suggestedUrl
                                // Without a URL it finds the page first; the label
                                // says so, or the press reads as a no-op meanwhile.
                                text: root.linkIsUsable
                                    ? TranslationManager.translate("changebeans.form.getInfo", "Get info from page")
                                    : TranslationManager.translate("changebeans.form.getInfo.findFirst",
                                        "Find page & get info")
                                accessibleName: root.isTea
                                    ? (root.linkIsUsable
                                        ? TranslationManager.translate("changebeans.form.getTeaInfo", "Fill empty tea details from the product page using AI")
                                        : TranslationManager.translate("changebeans.form.findTeaInfo", "Use AI to find the product page and fill empty tea details"))
                                    : root.linkIsUsable
                                    ? TranslationManager.translate("changebeans.form.getInfo.accessible",
                                        "Fetch the product page and fill empty bean detail fields using AI")
                                    : TranslationManager.translate("changebeans.form.getInfo.findFirst.accessible",
                                        "Ask the AI to find this bag's product page, then fill empty bean detail fields from it")
                                onClicked: {
                                    if (root.linkIsUsable) {
                                        root.startPageExtraction(root.fLink.trim())
                                        return
                                    }
                                    // Explicit, so not capped by the automatic marker.
                                    root.startProductPageSearch(true)
                                }
                            }

                            AccessibleButton {
                                visible: infoRow.photoKey.length > 0
                                enabled: !infoRow.photoBusy && ImportService.ready && BeanUiService.ready
                                text: TranslationManager.translate("changebeans.form.addPhoto", "Add photo")
                                accessibleName: TranslationManager.translate("changebeans.form.addPhoto.accessible",
                                    "Choose a photo file to use as this bag's photo")
                                onClicked: bagPhotoPicker.open()
                            }

                            Text {
                                Layout.fillWidth: true
                                visible: root.infoStatus.length > 0
                                text: root.infoStatus
                                textFormat: Text.PlainText
                                font: Theme.captionFont
                                color: Theme.textSecondaryColor
                                wrapMode: Text.Wrap
                                Accessible.role: Accessible.StaticText
                                Accessible.name: text
                            }
                        }

                        DetailField {
                            id: originField
                            labelKey: "beanbase.details.origin"; labelFallback: "Origin"
                            accessibleText: TranslationManager.translate("beanbase.details.origin", "Origin")
                            value: root.fOrigin
                            detailKey: "origin"
                            onEdited: function(t) { root.fOrigin = t }
                        }
                        DetailField {
                            id: regionField
                            labelKey: "beanbase.details.region"; labelFallback: "Region"
                            accessibleText: TranslationManager.translate("beanbase.details.region", "Region")
                            value: root.fRegion
                            detailKey: "region"
                            onEdited: function(t) { root.fRegion = t }
                        }
                        // Tea details (add-recipe-wizard-tea). The brewing values
                        // seed the recipe wizard, so they live here, not in notes.
                        DetailField {
                            id: teaTypeField
                            visible: root.isTea
                            labelKey: "changebeans.details.teaType"; labelFallback: "Type"
                            accessibleText: TranslationManager.translate("changebeans.details.teaType.accessible", "Tea type, e.g. black, green, oolong")
                            value: root.fTeaType
                            detailKey: "teaType"
                            onEdited: function(t) { root.fTeaType = t }
                        }
                        DetailField {
                            id: gardenField
                            visible: root.isTea
                            labelKey: "changebeans.details.garden"; labelFallback: "Garden"
                            accessibleText: TranslationManager.translate("changebeans.details.garden.accessible", "Estate or garden")
                            value: root.fGarden
                            detailKey: "garden"
                            onEdited: function(t) { root.fGarden = t }
                        }
                        DetailField {
                            id: cultivarField
                            visible: root.isTea
                            labelKey: "changebeans.details.cultivar"; labelFallback: "Cultivar"
                            accessibleText: TranslationManager.translate("changebeans.details.cultivar.accessible", "Cultivar")
                            value: root.fCultivar
                            detailKey: "cultivar"
                            onEdited: function(t) { root.fCultivar = t }
                        }
                        DetailField {
                            id: brewTempField
                            visible: root.isTea
                            labelKey: "changebeans.details.brewTemp"; labelFallback: "Brew temp (°C)"
                            accessibleText: TranslationManager.translate("changebeans.details.brewTemp.accessible", "Vendor brew temperature in Celsius")
                            value: root.fBrewTempC
                            detailKey: "brewTempC"
                            onEdited: function(t) { root.fBrewTempC = t }
                        }
                        DetailField {
                            id: leafRatioField
                            visible: root.isTea
                            labelKey: "changebeans.details.leafRatio"; labelFallback: "Leaf (g/100ml)"
                            accessibleText: TranslationManager.translate("changebeans.details.leafRatio.accessible", "Leaf grams per 100 milliliters of water")
                            value: root.fLeafRatio
                            detailKey: "leafGramsPer100Ml"
                            onEdited: function(t) { root.fLeafRatio = t }
                        }
                        DetailField {
                            id: steepTimeField
                            visible: root.isTea
                            labelKey: "changebeans.details.steepTime"; labelFallback: "Steep time"
                            accessibleText: TranslationManager.translate("changebeans.details.steepTime.accessible", "Steep time, e.g. 3 to 5 minutes")
                            value: root.fSteepTime
                            detailKey: "steepTime"
                            onEdited: function(t) { root.fSteepTime = t }
                        }

                        DetailField {
                            id: farmField
                            visible: !root.isTea
                            labelKey: "beanbase.details.farm"; labelFallback: "Farm"
                            accessibleText: TranslationManager.translate("beanbase.details.farm", "Farm")
                            value: root.fFarm
                            detailKey: "farm"
                            onEdited: function(t) { root.fFarm = t }
                        }
                        DetailField {
                            id: producerField
                            visible: !root.isTea
                            labelKey: "beanbase.details.producer"; labelFallback: "Producer"
                            accessibleText: TranslationManager.translate("beanbase.details.producer", "Producer")
                            value: root.fProducer
                            detailKey: "producer"
                            onEdited: function(t) { root.fProducer = t }
                        }
                        DetailField {
                            id: varietyField
                            visible: !root.isTea
                            labelKey: "beanbase.details.variety"; labelFallback: "Variety"
                            accessibleText: TranslationManager.translate("beanbase.details.variety", "Variety")
                            value: root.fVariety
                            detailKey: "variety"
                            onEdited: function(t) { root.fVariety = t }
                        }
                        DetailField {
                            id: elevationField
                            labelKey: "beanbase.details.elevation"; labelFallback: "Elevation"
                            accessibleText: TranslationManager.translate("beanbase.details.elevation", "Elevation")
                            value: root.fElevation
                            detailKey: "elevation"
                            onEdited: function(t) { root.fElevation = t }
                        }
                        DetailField {
                            id: processField
                            visible: !root.isTea
                            labelKey: "beanbase.details.process"; labelFallback: "Process"
                            accessibleText: TranslationManager.translate("beanbase.details.process", "Process")
                            value: root.fProcess
                            detailKey: "process"
                            onEdited: function(t) { root.fProcess = t }
                        }
                        DetailField {
                            id: harvestField
                            visible: !root.isTea
                            labelKey: "beanbase.details.harvest"; labelFallback: "Harvest"
                            accessibleText: TranslationManager.translate("beanbase.details.harvest", "Harvest")
                            value: root.fHarvest
                            detailKey: "harvest"
                            onEdited: function(t) { root.fHarvest = t }
                        }
                        DetailField {
                            id: qualityScoreField
                            labelKey: "beanbase.details.qualityScore"; labelFallback: "Quality score"
                            accessibleText: TranslationManager.translate("beanbase.details.qualityScore", "Quality score")
                            value: root.fQualityScore
                            detailKey: "qualityScore"
                            onEdited: function(t) { root.fQualityScore = t }
                        }
                        DetailField {
                            id: placeOfPurchaseField
                            labelKey: "beanbase.details.placeOfPurchase"; labelFallback: "Purchased at"
                            accessibleText: TranslationManager.translate("beanbase.details.placeOfPurchase", "Purchased at")
                            value: root.fPlaceOfPurchase
                            detailKey: "placeOfPurchase"
                            onEdited: function(t) { root.fPlaceOfPurchase = t }
                        }
                        DetailField {
                            id: tastingNotesField
                            labelKey: "beanbase.details.tastingNotes"; labelFallback: "Tasting notes"
                            accessibleText: TranslationManager.translate("beanbase.details.tastingNotes", "Tasting notes")
                            value: root.fTastingNotes
                            detailKey: "tastingNotes"
                            onEdited: function(t) { root.fTastingNotes = t }
                        }
                        AccessibleButton {
                            Layout.leftMargin: Theme.scaled(20)
                            visible: root.canRevert
                            text: TranslationManager.translate("changebeans.form.revert", "Revert to Bean Base data")
                            accessibleName: TranslationManager.translate("changebeans.form.revert.accessible", "Revert edited values to the original Bean Base data and save")
                            onClicked: revertConfirmDialog.open()
                        }
                    }

                    // --- Freeze tracking ---
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                        spacing: Theme.scaled(8)

                        Tr {
                            key: "changebeans.form.freeze"
                            fallback: "Stored frozen"
                            font: Theme.bodyFont
                            color: Theme.textSecondaryColor
                            Accessible.ignored: true
                        }

                        StyledSwitch {
                            id: freezeSwitch
                            checked: root.fFreeze
                            accessibleName: TranslationManager.translate("changebeans.form.freeze.accessible", "Track this bag as frozen")
                            onToggled: {
                                root.fFreeze = checked
                                if (checked && root.fFrozenDate.length !== 10)
                                    root.fFrozenDate = DateUtils.toIso()
                            }
                        }

                        Item { Layout.fillWidth: true }
                    }

                    BeanDateField {
                        id: frozenDateField
                        visible: root.fFreeze
                        labelKey: "changebeans.form.frozenDate"
                        labelFallback: "Frozen"
                        minimumIso: root.fRoastDate
                        value: root.fFrozenDate
                        fieldAccessibleName: TranslationManager.translate("changebeans.form.frozenDate.accessible", "Frozen date.")
                        calendarAccessibleName: TranslationManager.translate("changebeans.form.frozenDate.openCalendar", "Open calendar to pick frozen date")
                        onValueEdited: function(dateString) { root.fFrozenDate = dateString }
                    }

                    // Edit mode only: "Thaw" on the bag card is the everyday path.
                    BeanDateField {
                        id: defrostDateField
                        visible: root.fFreeze && root.formMode === "edit"
                        labelKey: "changebeans.form.defrostDate"
                        labelFallback: "Thawed"
                        minimumIso: root.fFrozenDate
                        value: root.fDefrostDate
                        fieldAccessibleName: TranslationManager.translate("changebeans.form.defrostDate.accessible", "Thawed date, optional.")
                        calendarAccessibleName: TranslationManager.translate("changebeans.form.defrostDate.openCalendar", "Open calendar to pick the thawed date")
                        onValueEdited: function(dateString) { root.fDefrostDate = dateString }
                    }

                    // --- Out-of-freezer storage: a plan, always shown. The enum
                    // has no "frozen" value, so it cannot disagree with frozenDate. ---
                    FieldRow {
                        // Translated here: an empty labelKey passes labelFallback through.
                        labelFallback: root.fFreeze
                            ? TranslationManager.translate("changebeans.form.storageHint.afterThaw", "After thawing")
                            : TranslationManager.translate("changebeans.form.storageHint.label", "Storage")

                        StyledComboBox {
                            id: storageHintCombo
                            Layout.fillWidth: true
                            // CoffeeBag::storageHintOptions(), shared with the web editor.
                            readonly property var options: BagService.storageHintOptions()
                            accessibleLabel: TranslationManager.translate("changebeans.form.storageHint.accessible", "Storage type when out of the freezer")
                            model: options.map(function(o) { return TranslationManager.translate(o.labelKey, o.label) })
                            currentIndex: Math.max(0, options.findIndex(function(o) { return o.value === root.fStorageHint }))
                            onActivated: root.fStorageHint = options[currentIndex].value
                        }
                    }

                    // Edit mode only: a portion's first shot stamps it. Not
                    // freeze-gated: a thawed bag can carry both dates.
                    BeanDateField {
                        id: openedDateField
                        visible: root.formMode === "edit"
                        labelKey: "changebeans.form.openedDate"
                        labelFallback: "Opened"
                        minimumIso: root.fRoastDate
                        value: root.fOpenedDate
                        fieldAccessibleName: TranslationManager.translate("changebeans.form.openedDate.accessible", "Opened date, optional.")
                        calendarAccessibleName: TranslationManager.translate("changebeans.form.openedDate.openCalendar", "Open calendar to pick opened date")
                        onValueEdited: function(dateString) { root.fOpenedDate = dateString }
                    }

                    FieldRow {
                        visible: root.formHasBagOnlyFields
                        labelKey: "changebeans.form.dose"
                        labelFallback: "Dose"

                        StyledTextField {
                            id: doseInput
                            Layout.fillWidth: true
                            text: root.fDose
                            placeholder: TranslationManager.translate("changebeans.form.grams", "g")
                            accessibleName: TranslationManager.translate("changebeans.form.dose.accessible", "Dose weight in grams")
                            inputMethodHints: Qt.ImhFormattedNumbersOnly
                            onTextEdited: {
                                root.fDose = text
                                // The anchor never moves.
                                root.syncDerivedBagYield()
                            }
                        }

                        Tr {
                            key: "changebeans.form.yield"
                            fallback: "Yield:"
                            font: Theme.bodyFont
                            color: Theme.textSecondaryColor
                            Accessible.ignored: true
                        }

                        // Blank = no yield of its own (the profile answers).
                        StyledTextField {
                            id: yieldInput
                            Layout.fillWidth: true
                            text: root.fYield
                            opacity: root.fYieldAnchor === "ratio" ? 0.55 : 1.0
                            placeholder: TranslationManager.translate("changebeans.form.yieldOverride.placeholder", "Profile default")
                            accessibleName: TranslationManager.translate("changebeans.form.yieldOverride.accessible", "Yield in grams, blank to follow the profile default")
                            inputMethodHints: Qt.ImhFormattedNumbersOnly
                            onTextEdited: {
                                root.fYield = text
                                root.fYieldAnchor = ValueText.typedNumber(text) > 0 ? "absolute" : "none"
                                if (root.fYieldAnchor === "none")
                                    root.fYieldRatio = ""
                                root.syncDerivedBagYield()
                            }
                        }

                        Tr {
                            key: "changebeans.form.ratio"
                            fallback: "Ratio 1:"
                            font: Theme.bodyFont
                            color: Theme.textSecondaryColor
                            Accessible.ignored: true
                        }

                        StyledTextField {
                            id: yieldRatioInput
                            Layout.fillWidth: true
                            text: root.fYieldRatio
                            opacity: root.fYieldAnchor === "ratio" ? 1.0 : 0.55
                            placeholder: TranslationManager.translate("changebeans.form.ratioMultiplier", "x")
                            accessibleName: TranslationManager.translate("changebeans.form.yieldRatio.accessible", "Yield as a ratio of the dose, blank to follow the profile default")
                            inputMethodHints: Qt.ImhFormattedNumbersOnly
                            onTextEdited: {
                                root.fYieldRatio = text
                                root.fYieldAnchor = ValueText.typedNumber(text) > 0 ? "ratio" : "none"
                                if (root.fYieldAnchor === "none")
                                    root.fYield = ""
                                root.syncDerivedBagYield()
                            }
                        }
                    }

                    ColumnLayout {
                        visible: root.formHasBagOnlyFields
                        Layout.fillWidth: true
                        spacing: Theme.scaled(10)

                        FieldRow {
                            labelKey: "changebeans.form.notes"
                            labelFallback: "Notes"

                            StyledTextField {
                                id: notesInput
                                Layout.fillWidth: true
                                text: root.fNotes
                                accessibleName: TranslationManager.translate("changebeans.form.notes.accessible", "Bag notes")
                                onTextEdited: root.fNotes = text
                            }
                        }
                    }

                    Item { Layout.preferredHeight: Theme.scaled(8) }
                }
            }
        }
    }

    // Labelled form row: shared-width label + caller-supplied controls
    component DetailField: FieldRow {
        id: detailRow
        property string accessibleText: ""
        property string value: ""
        property alias textField: detailInput
        required property string detailKey
        signal edited(string text)
        StyledTextField {
            id: detailInput
            Layout.fillWidth: true
            text: detailRow.value
            accessibleName: detailRow.accessibleText
            onTextEdited: {
                if (root.fromScan) root.scanEdits[detailRow.detailKey] = text
                detailRow.edited(text)
            }
        }
    }

    component FieldRow: RowLayout {
        id: fieldRow
        property string labelKey: ""
        property string labelFallback: ""

        Layout.fillWidth: true
        Layout.leftMargin: Theme.scaled(20)
        Layout.rightMargin: Theme.scaled(20)
        spacing: Theme.scaled(6)

        // No colon. A colon in the fallback needs its own key per label, translated
        // apart from the details popup's (German drifted: "Aufbereitung:" vs
        // "Prozess"); a hardcoded ":" breaks French spacing ("Jardin :").
        Text {
            text: TranslationManager.translate(fieldRow.labelKey, fieldRow.labelFallback)
            font: Theme.bodyFont
            color: Theme.textSecondaryColor
            Layout.alignment: Qt.AlignVCenter
            // A minimum (the shared 85px column), not a fixed width: Segoe UI renders wider than
            // Roboto/San Francisco at the same pixel size.
            Layout.minimumWidth: Theme.scaled(85)
            Accessible.ignored: true
        }
    }

    // Locale-ordered date entry, always STORED as ISO yyyy-mm-dd. No inputMask: a
    // masked field exposes its "____-__-__" skeleton to TalkBack/VoiceOver.
    component BeanDateField: FieldRow {
        id: dateField

        property string value: ""                  // ISO yyyy-mm-dd or ""
        property string minimumIso: ""             // "" = none
        property string fieldAccessibleName: ""
        property string calendarAccessibleName: ""
        property alias textField: dateInput
        property bool _typed: false                // cleared by commit()
        signal valueEdited(string dateString)      // ISO yyyy-mm-dd or ""

        // An incomplete/invalid entry reverts to the stored value. Also called from
        // confirmForm(): tapping Save does not take focus. Only typed text commits:
        // an untouched field showing a value it cannot display (a legacy
        // "12.15.2025") must not save it as blank.
        function commit() {
            if (!dateField._typed)
                return
            dateField._typed = false
            if (dateInput.text.replace(/\D/g, "").length === 0) {
                dateField.valueEdited("")
                dateInput.text = ""
                return
            }
            var iso = DateUtils.localizedToIso(dateInput.text, dateField._order)
            if (iso.length > 0 && iso <= DateUtils.toIso()
                    && (!DateUtils.isIsoDate(dateField.minimumIso) || iso >= dateField.minimumIso)) {
                dateField.valueEdited(iso)
                dateInput.text = DateUtils.isoToLocalized(iso, dateField._order, dateField._sep)
            } else {
                dateInput.text = DateUtils.isoToLocalized(dateField.value, dateField._order, dateField._sep)
            }
        }

        readonly property string _dateFormat: Qt.locale().dateFormat(Locale.ShortFormat)
        readonly property var _order: DateUtils.dateOrderFromFormat(dateField._dateFormat)
        readonly property string _sep: DateUtils.dateSeparatorFromFormat(dateField._dateFormat)
        readonly property string _placeholder: dateField._order.map(function(k) {
            return k === "y" ? "yyyy" : (k === "M" ? "mm" : "dd")
        }).join(dateField._sep)
        // Words are translated here because DateUtils cannot reach TranslationManager.
        readonly property string _orderHint:
            TranslationManager.translate("dateentry.orderHint", "Enter %1.").replace("%1",
                DateUtils.orderWords(dateField._order,
                    ({ y: TranslationManager.translate("dateentry.segment.year", "year"),
                       M: TranslationManager.translate("dateentry.segment.month", "month"),
                       d: TranslationManager.translate("dateentry.segment.day", "day") }),
                    TranslationManager.translate("dateentry.orderConnector", ", then ")))

        StyledTextField {
            id: dateInput
            Layout.fillWidth: true
            placeholder: dateField._placeholder
            // A template, so translators control ordering and spacing.
            accessibleName: TranslationManager.translate("dateentry.fieldAccessible", "%1 %2 %3")
                .replace("%1", dateField.fieldAccessibleName)
                .replace("%2", dateField._orderHint)
                .replace("%3", TranslationManager.translate("dateentry.calendarHint", "Or use the calendar button next to this field."))
            inputMethodHints: Qt.ImhDigitsOnly | Qt.ImhPreferNumbers

            // Set imperatively: user editing breaks a `text:` binding.
            Component.onCompleted:
                text = DateUtils.isoToLocalized(dateField.value, dateField._order, dateField._sep)
            Connections {
                target: dateField
                function onValueChanged() {
                    if (!dateInput.activeFocus)
                        dateInput.text = DateUtils.isoToLocalized(dateField.value, dateField._order, dateField._sep)
                }
            }

            // Reassigning `text` sends the caret to the end; restore it by the
            // count of digits before it, which separator insertion does not change.
            onTextEdited: {
                dateField._typed = true
                var digitsBeforeCaret = text.substring(0, cursorPosition).replace(/\D/g, "").length
                var formatted = DateUtils.formatAsTyped(text, dateField._order, dateField._sep)
                if (formatted !== text)
                    text = formatted
                cursorPosition = DateUtils.caretForDigits(text, digitsBeforeCaret)
            }

            onEditingFinished: dateField.commit()
        }

        AccessibleButton {
            Layout.preferredWidth: Theme.scaled(44)
            Layout.preferredHeight: Theme.scaled(44)
            accessibleName: dateField.calendarAccessibleName
            leftPadding: Theme.scaled(8)
            rightPadding: Theme.scaled(8)
            icon.source: Theme.emojiToImage("\u{1F4C5}")
            icon.width: Theme.scaled(20)
            icon.height: Theme.scaled(20)
            text: ""
            onClicked: (datePickerLoader.ensure() as DatePickerDialog)?.openWithDate(dateField.value)
        }

        // Built on first open: four 42-day calendars cost ~30 ms each time a host
        // page is built. Invisible so the row lays out without it.
        OnDemandLoader {
            id: datePickerLoader
            visible: false
            sourceComponent: Component {
                DatePickerDialog {
                    allowFuture: false
                    minimumIso: dateField.minimumIso
                    onDateSelected: function(dateString) { dateField.valueEdited(dateString) }
                }
            }
        }
    }
}
