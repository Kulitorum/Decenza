pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtQuick.Layouts
import Decenza

T.Page {
    id: shotHistoryPage
    // Declarative so it re-evaluates on a language change. This used to be an
    // imperative assignment in onCompleted/onActivated, which ran once and left
    // page titles in the previous language until you navigated away and back.
    readonly property string pageTitle: TranslationManager.translate("shothistory.title", "Shot History")

    objectName: "shotHistoryPage"
    background: ThemedPageBackground {}

    property var selectedShots: []
    property int currentOffset: 0
    property int pageSize: 50
    property bool hasMoreShots: true
    property bool isLoadingMore: false
    property int filteredTotalCount: 0
    property bool _waitingForShotLoad: false
    property string _shotLoadRequestId: ""
    property string _pageRequestId: ""
    property string _pageRequestMode: ""
    property string _deleteRequestId: ""
    property string _preferenceRequestId: ""
    property string _preferenceName: ""
    property bool _closeSavedSearchesOnEmpty: false
    property string historyError: ""
    property bool _waitingForHistoryService: false
    property bool _serviceWasReady: false

    // First activation does a full reset-to-top load. Subsequent activations
    // (returning from a pushed child page like the shot page) re-query the same
    // window and restore the scroll position instead of jumping to the top.
    property bool _initialized: false
    property real _pendingRestoreContentY: -1

    // Wait for the correlated history-service request before popping.
    Connections {
        target: HistoryService
        function onOperationCompleted(requestId, operation, success, result, reason) {
            if (requestId === shotHistoryPage._shotLoadRequestId
                    && operation === "loadShotWithMetadata") {
                shotHistoryPage._shotLoadRequestId = ""
                shotHistoryPage._waitingForShotLoad = false
                if (success)
                    AppShell.backRequested()
                else
                    shotHistoryPage.historyError = TranslationManager.translate(
                        "shothistory.loadShotFailed", "Could not load this shot")
                return
            }
            if (requestId === shotHistoryPage._deleteRequestId && operation === "deleteShots") {
                shotHistoryPage._deleteRequestId = ""
                if (success) {
                    shotHistoryPage.clearSelection()
                    shotHistoryPage.loadShots()
                } else {
                    shotHistoryPage.historyError = TranslationManager.translate(
                        "shothistory.deleteFailed", "Could not delete selected shots")
                }
                return
            }
            if (requestId !== shotHistoryPage._preferenceRequestId || operation !== "preference")
                return
            var preferenceName = shotHistoryPage._preferenceName
            shotHistoryPage._preferenceRequestId = ""
            shotHistoryPage._preferenceName = ""
            if (success) {
                shotHistoryPage.historyError = ""
                if (preferenceName === "savedSearches"
                        && shotHistoryPage._closeSavedSearchesOnEmpty
                        && shotHistoryPage.savedSearches.length === 0)
                    savedSearchesDialog.close()
            } else {
                shotHistoryPage.historyError = TranslationManager.translate(
                    "shothistory.preferenceFailed", "Could not save history preferences")
            }
            shotHistoryPage._closeSavedSearchesOnEmpty = false
        }
    }
    Connections {
        target: HistoryService
        function onStateChanged() {
            if (HistoryService.ready) {
                let reconnected = !shotHistoryPage._serviceWasReady
                shotHistoryPage._serviceWasReady = true
                if (shotHistoryPage._waitingForHistoryService) {
                    shotHistoryPage._waitingForHistoryService = false
                    if (shotHistoryPage._restoringInitialViewport)
                        shotHistoryPage.restoreInitialViewport()
                    else
                        shotHistoryPage.loadShots()
                } else if (reconnected && shotHistoryPage._initialized) {
                    shotHistoryPage.reloadPreservingScroll()
                }
            } else {
                shotHistoryPage._serviceWasReady = false
            }
        }
        function onHistoryDataChanged() {
            if (shotHistoryPage._deleteRequestId.length === 0
                    && shotHistoryPage._initialized && !shotHistoryPage._restoringInitialViewport)
                shotHistoryPage.reloadPreservingScroll()
        }
        function onPageReady(requestId, offset, results, totalCount, reason) {
            if (requestId !== shotHistoryPage._pageRequestId)
                return
            var mode = shotHistoryPage._pageRequestMode
            shotHistoryPage._pageRequestId = ""
            shotHistoryPage._pageRequestMode = ""
            if (reason.length > 0) {
                shotHistoryPage.isLoadingMore = false
                shotHistoryPage._restoringInitialViewport = false
                shotHistoryPage._pendingRestoreContentY = -1
                shotHistoryPage.historyError = TranslationManager.translate(
                    "shothistory.loadFailed", "Could not load shot history")
                return
            }
            shotHistoryPage.historyError = ""
            shotHistoryPage.applyPageResults(offset, results, totalCount, mode)
        }
    }

    // External filter passed from other pages (e.g., AutoFavoritesPage "Show" button)
    property var initialFilter: null
    property var initialSearchText: null
    property var initialSelectedShots: []
    property var initialViewport: null
    property var _historyViewport: null
    property bool _restoringInitialViewport: false
    readonly property var navigationContext: ({initialFilter: initialFilter,
                                               searchText: searchBar.field.displayText,
                                               selectedShots: selectedShots,
                                               viewport: _historyViewport})

    // Sort settings
    readonly property var historyPreferences: HistoryService.preferences
    readonly property var savedSearches: historyPreferences.savedSearches || []
    property string sortField: historyPreferences.sortField || "timestamp"
    property string sortDirection: historyPreferences.sortDirection || "DESC"
    onSortFieldChanged: {
        if (_initialized) Qt.callLater(shotHistoryPage.loadShots)
    }
    onSortDirectionChanged: {
        if (_initialized) Qt.callLater(shotHistoryPage.loadShots)
    }

    readonly property var sortFieldLabels: ({
        "timestamp": TranslationManager.translate("shothistory.sort.date", "Date"),
        "profile_name": TranslationManager.translate("shothistory.sort.profile", "Profile"),
        "bean_brand": TranslationManager.translate("shothistory.sort.roaster", "Roaster"),
        "bean_type": TranslationManager.translate("shothistory.sort.coffee", "Coffee"),
        "enjoyment": TranslationManager.translate("shothistory.sort.rating", "Rating"),
        "ratio": TranslationManager.translate("shothistory.sort.ratio", "Ratio"),
        "duration_seconds": TranslationManager.translate("shothistory.sort.duration", "Duration"),
        "dose_weight": TranslationManager.translate("shothistory.sort.dose", "Dose"),
        "final_weight": TranslationManager.translate("shothistory.sort.yield", "Yield")
    })
    readonly property var sortFieldKeys: [
        "timestamp", "profile_name", "bean_brand", "bean_type",
        "enjoyment", "ratio", "duration_seconds", "dose_weight", "final_weight"
    ]
    readonly property var defaultSortDirections: ({
        "timestamp": "DESC", "profile_name": "ASC", "bean_brand": "ASC",
        "bean_type": "ASC", "enjoyment": "DESC", "ratio": "DESC",
        "duration_seconds": "ASC", "dose_weight": "DESC", "final_weight": "DESC"
    })

    StackView.onActivated: {
        if (!_initialized) {
            _initialized = true
            selectedShots = initialSelectedShots.slice()
            if (initialSearchText !== null)
                searchBar.setTextSilently(initialSearchText)
            else if (initialFilter)
                _populateSearchFromFilter(initialFilter)
            if (initialViewport) {
                _historyViewport = initialViewport
                _restoringInitialViewport = true
                restoreInitialViewport()
            } else {
                loadShots()
            }
        } else {
            // Returning from a pushed child page (the shot page, comparison,
            // post-shot review): re-query the same window so edited ratings or
            // badges stay fresh, then restore where the user was scrolled.
            reloadPreservingScroll()
        }
    }

    function loadShots() {
        _restoringInitialViewport = false
        _historyViewport = null
        loadMoreTimer.stop()
        isLoadingMore = false
        currentOffset = 0
        hasMoreShots = true
        // Explicit reset-to-top entry point (filter/sort/search change, clear
        // filter, batch delete): discard any pending scroll-restore from a
        // superseded reloadPreservingScroll() so it can't be applied to this
        // refreshed result set once its own in-flight request is dropped.
        _pendingRestoreContentY = -1
        shotListView.contentY = 0
        if (!HistoryService.ready) {
            _waitingForHistoryService = true
            historyError = TranslationManager.translate("shothistory.connecting", "Connecting to history…")
            return
        }
        historyError = ""
        var filter = buildFilter()
        _pageRequestMode = "reset"
        _pageRequestId = HistoryService.requestPage(filter, 0, pageSize)
    }

    function restoreInitialViewport() {
        if (!HistoryService.ready) {
            _waitingForHistoryService = true
            return
        }
        _pendingRestoreContentY = initialViewport.y
        _pageRequestMode = "restore"
        _pageRequestId = HistoryService.requestPage(buildFilter(), 0, initialViewport.loaded)
    }

    function saveViewport() {
        if (!_restoringInitialViewport && shotListModel.count > 0)
            _historyViewport = {loaded: Math.min(shotListModel.count, 5000),
                                y: Math.max(0, shotListView.contentY)}
    }

    // Refresh the list without losing the user's place. Re-queries every row
    // that was already loaded (not just the first page) so the model isn't
    // truncated, then restores contentY once the rows are laid out.
    function reloadPreservingScroll() {
        loadMoreTimer.stop()
        isLoadingMore = false
        currentOffset = 0
        hasMoreShots = true
        _pendingRestoreContentY = shotListView.contentY
        var windowSize = Math.max(shotListModel.count, pageSize)
        var filter = buildFilter()
        if (!HistoryService.ready) {
            _waitingForHistoryService = true
            return
        }
        _pageRequestMode = "restore"
        _pageRequestId = HistoryService.requestPage(filter, 0, windowSize)
    }

    function loadMoreShots() {
        if (isLoadingMore || !hasMoreShots) return
        if (!HistoryService.ready || _pageRequestId.length > 0) return
        isLoadingMore = true
        var filter = buildFilter()
        _pageRequestMode = "append"
        _pageRequestId = HistoryService.requestPage(filter, currentOffset, pageSize)
    }

    function applyPageResults(offset, results, totalCount, mode) {
            if (mode === "append") {
                // loadMoreShots result
                for (let i = 0; i < results.length; i++) {
                    shotListModel.append(results[i])
                }
                shotHistoryPage.currentOffset = offset + results.length
                shotHistoryPage.hasMoreShots = offset + results.length < totalCount
                shotHistoryPage.isLoadingMore = false
            } else {
                // Full refresh (loadShots or reloadPreservingScroll)
                let j
                for (j = 0; j < results.length; j++) {
                    if (j < shotListModel.count) {
                        shotListModel.set(j, results[j])
                    } else {
                        shotListModel.append(results[j])
                    }
                }
                while (shotListModel.count > results.length) {
                    shotListModel.remove(shotListModel.count - 1)
                }
                shotHistoryPage.currentOffset = offset + results.length
                shotHistoryPage.hasMoreShots = offset + results.length < totalCount
                if (shotHistoryPage._pendingRestoreContentY >= 0) {
                    let targetY = shotHistoryPage._pendingRestoreContentY
                    shotHistoryPage._pendingRestoreContentY = -1
                    // Defer until the ListView has re-laid-out the refreshed
                    // model so contentHeight is final before we clamp/restore.
                    Qt.callLater(function() {
                        var maxY = Math.max(0, shotListView.contentHeight - shotListView.height)
                        shotListView.contentY = Math.min(targetY, maxY)
                        shotHistoryPage._restoringInitialViewport = false
                        shotHistoryPage.saveViewport()
                    })
                }
            }
            shotHistoryPage.filteredTotalCount = totalCount
            shotHistoryPage.saveViewport()
    }

    function setHistoryPreference(name, value) {
        if (_preferenceRequestId.length > 0 || !HistoryService.ready)
            return false
        _preferenceName = name
        _preferenceRequestId = HistoryService.setPreference(
            name, value, HistoryService.preferencesRevision)
        return _preferenceRequestId.length > 0
    }

    function addSavedSearch(search) {
        var value = search.trim()
        if (value.length === 0 || savedSearches.indexOf(value) >= 0)
            return
        var next = Array.from(savedSearches)
        next.push(value)
        setHistoryPreference("savedSearches", next)
    }

    function removeSavedSearch(search) {
        var next = Array.from(savedSearches).filter(function(value) { return value !== search })
        _closeSavedSearchesOnEmpty = next.length === 0
        if (!setHistoryPreference("savedSearches", next))
            _closeSavedSearchesOnEmpty = false
    }

    function buildFilter() {
        var filter = {}
        // displayText, not text, so the IME's in-progress word is searched too, as
        // SearchField reports it.
        if (searchBar.field.displayText.length > 0) {
            let searchText = searchBar.field.displayText

            // Parse numeric keyword filters from search text
            // Syntax: keyword:N (exact), keyword:N-M (range), keyword:N+ (min only)
            let keywords = [
                { pattern: /\brating:(\d+(?:\.\d+)?)-(\d+(?:\.\d+)?)\b/g, minKey: "minEnjoyment", maxKey: "maxEnjoyment" },
                { pattern: /\brating:(\d+(?:\.\d+)?)\+(?=\s|$)/g, minKey: "minEnjoyment", maxKey: null },
                { pattern: /\brating:(\d+(?:\.\d+)?)\b/g, minKey: "minEnjoyment", maxKey: "maxEnjoyment", exact: true },
                { pattern: /\bdose:(\d+(?:\.\d+)?)-(\d+(?:\.\d+)?)\b/g, minKey: "minDose", maxKey: "maxDose" },
                { pattern: /\bdose:(\d+(?:\.\d+)?)\+(?=\s|$)/g, minKey: "minDose", maxKey: null },
                { pattern: /\bdose:(\d+(?:\.\d+)?)\b/g, minKey: "minDose", maxKey: "maxDose", exact: true },
                { pattern: /\byield:(\d+(?:\.\d+)?)-(\d+(?:\.\d+)?)\b/g, minKey: "minYield", maxKey: "maxYield" },
                { pattern: /\byield:(\d+(?:\.\d+)?)\+(?=\s|$)/g, minKey: "minYield", maxKey: null },
                { pattern: /\byield:(\d+(?:\.\d+)?)\b/g, minKey: "minYield", maxKey: "maxYield", exact: true },
                { pattern: /\btime:(\d+(?:\.\d+)?)-(\d+(?:\.\d+)?)\b/g, minKey: "minDuration", maxKey: "maxDuration" },
                { pattern: /\btime:(\d+(?:\.\d+)?)\+(?=\s|$)/g, minKey: "minDuration", maxKey: null },
                { pattern: /\btime:(\d+(?:\.\d+)?)\b/g, minKey: "minDuration", maxKey: "maxDuration", exact: true },
                { pattern: /\btds:(\d+(?:\.\d+)?)-(\d+(?:\.\d+)?)\b/g, minKey: "minTds", maxKey: "maxTds" },
                { pattern: /\btds:(\d+(?:\.\d+)?)\+(?=\s|$)/g, minKey: "minTds", maxKey: null },
                { pattern: /\btds:(\d+(?:\.\d+)?)\b/g, minKey: "minTds", maxKey: "maxTds", exact: true },
                { pattern: /\bey:(\d+(?:\.\d+)?)-(\d+(?:\.\d+)?)\b/g, minKey: "minEy", maxKey: "maxEy" },
                { pattern: /\bey:(\d+(?:\.\d+)?)\+(?=\s|$)/g, minKey: "minEy", maxKey: null },
                { pattern: /\bey:(\d+(?:\.\d+)?)\b/g, minKey: "minEy", maxKey: "maxEy", exact: true }
            ]

            for (let i = 0; i < keywords.length; i++) {
                let kw = keywords[i]
                let match = kw.pattern.exec(searchText)
                if (match) {
                    if (match.length === 3) {
                        // Range: N-M
                        filter[kw.minKey] = parseFloat(match[1])
                        filter[kw.maxKey] = parseFloat(match[2])
                    } else if (kw.exact) {
                        // Exact: N (set both min and max to same value)
                        filter[kw.minKey] = parseFloat(match[1])
                        filter[kw.maxKey] = parseFloat(match[1])
                    } else {
                        // Min only: N+
                        filter[kw.minKey] = parseFloat(match[1])
                    }
                    // Strip the matched keyword from the search text
                    searchText = searchText.replace(match[0], "")
                }
            }

            // Parse quality flag keywords (channeling:yes, grind:yes, skipframe:yes, puckfailed:yes)
            let flagKeywords = [
                { pattern: /\bchanneling:yes\b/gi, filterKey: "filterChanneling" },
                { pattern: /\bgrind:yes\b/gi, filterKey: "filterGrindIssue" },
                { pattern: /\bskipframe:yes\b/gi, filterKey: "filterSkipFirstFrame" },
                { pattern: /\bpuckfailed:yes\b/gi, filterKey: "filterPourTruncated" }
            ]
            for (let j = 0; j < flagKeywords.length; j++) {
                let fk = flagKeywords[j]
                if (fk.pattern.test(searchText)) {
                    filter[fk.filterKey] = true
                    searchText = searchText.replace(fk.pattern, "")
                }
            }

            // STRING-valued keywords. Every other keyword above is numeric or
            // boolean, so none of them has had to decide where a term ends.
            // Two forms, because names routinely share a leading word
            // ("Dad Monday", "Dad Tuesday"):
            //   recipe:dad             single token
            //   recipe:"dad tuesday"   quoted, spaces allowed
            // Both are SUBSTRING matches, not exact: an auto-suggested recipe
            // name looks like "Hometown Blend Latte · D-Flow / Q", and requiring
            // that typed in full — middot included — would make the keyword
            // unusable. Exactness is the tap-through's job, which compares an id
            // rather than a string. An unterminated quote runs to end-of-string
            // instead of failing.
            //
            // The unquoted branch requires at least one character (\S+, NOT
            // \S*). With \S* a bare "recipe:" matched an EMPTY term, so
            // "recipe: dad" — a space after the colon, which people type — set
            // the no-match sentinel while "dad" stayed in the free text and got
            // ANDed against it, returning zero shots where it used to find Dad
            // Monday and Dad Tuesday. An incomplete keyword is better treated as
            // not-a-keyword and left to free text. The STRIP pass below uses
            // \S* deliberately, so that bare "recipe:" is still removed rather
            // than reaching FTS as the literal word.
            //
            // An explicitly EMPTY quoted term (`recipe:""`) is different — a
            // deliberate narrowing request with nothing to narrow by, so it gets
            // the sentinel and honestly matches nothing.
            //
            // Table-driven like the numeric and flag keywords above, so this
            // grammar is stated ONCE. It was written out twice, and the \S+ fix
            // recorded above had to be found and applied to a single copy.
            // `bag:` matches a bag's coffee name, roaster and roast date
            // combined — identity is spread over all three, and a user narrowing
            // by `bag:"guji 2026-07"` cannot be expected to know which field
            // holds which word. (Roast dates are stored ISO, so a month reads
            // "2026-07"; `bag:july` matches nothing.) Its storage-side name is
            // `bagTerm`, not `bagName`, so it never reads as the banner's
            // `bagLabel`.
            let stringKeywords = [
                { pattern: /\brecipe:(?:"([^"]*)"?|(\S+))/i, filterKey: "recipeName",
                  strip: /\brecipe:(?:"[^"]*"?|\S*)/gi },
                { pattern: /\bbag:(?:"([^"]*)"?|(\S+))/i,    filterKey: "bagTerm",
                  strip: /\bbag:(?:"[^"]*"?|\S*)/gi }
            ]
            for (let sk = 0; sk < stringKeywords.length; sk++) {
                let kwd = stringKeywords[sk]
                let m = kwd.pattern.exec(searchText)
                if (!m) continue
                let term = (m[1] !== undefined ? m[1] : m[2]) || ""
                term = term.trim()
                filter[kwd.filterKey] = term.length > 0 ? term : " "
                searchText = searchText.replace(m[0], "")
            }

            // Strip any remaining keyword tokens (e.g. duplicate dose:18 dose:20)
            searchText = searchText.replace(/\b(rating|dose|yield|time|tds|ey):\d+(?:\.\d+)?(?:-\d+(?:\.\d+)?|\+)?/g, "")
            searchText = searchText.replace(/\b(channeling|temp|grind|skipframe|puckfailed):yes\b/gi, "")
            // Same table, so a keyword can never be parsed without being stripped.
            for (let sp = 0; sp < stringKeywords.length; sp++)
                searchText = searchText.replace(stringKeywords[sp].strip, "")

            // Pass remaining text as FTS search (skipped when exact initialFilter is active)
            searchText = searchText.trim().replace(/\s+/g, " ")
            if (searchText.length > 0 && !initialFilter) {
                filter.searchText = searchText
            }
        }
        // Merge initialFilter (from AutoFavoritesPage "Show", the recipe
        // tap-through, and the Custom widget's History actions).
        //
        // Everything is forwarded EXCEPT the banner labels. This used to be two
        // hand-written allowlists, which read as the schema and were not:
        // parseFilterMap() accepts ~30 keys and the lists covered 13, so a
        // caller sending `roastLevel` or `minEnjoyment` — both understood by
        // storage — had it dropped here in silence while the banner, which reads
        // initialFilter DIRECTLY, still announced "Filtered:" over an unfiltered
        // list. parseFilterMap is the schema; an unknown key is inert there.
        //
        // The exclusions are labels, not filters: recipeName and bagLabel exist
        // for the banner's text. recipeName in particular IS a real query term in
        // parseFilterMap (the `recipe:` keyword's substring match), so forwarding
        // it would silently widen an exact id filter into a name search.
        // tst_customwidgethtml asserts the widget helpers only emit keys storage
        // reads, which is where a typo like `bagID` is caught — at build time,
        // rather than by a runtime warning nobody reads.
        if (initialFilter) {
            let bannerOnlyKeys = ["recipeName", "bagLabel", "equipmentLabel"]
            for (let key in initialFilter) {
                if (bannerOnlyKeys.indexOf(key) >= 0)
                    continue
                let val = initialFilter[key]
                if (val !== undefined && val !== null && val !== "")
                    filter[key] = val
            }
        }

        filter.sortField = sortField
        filter.sortDirection = sortDirection
        return filter
    }

    // Tap-through from a row's recipe name. Goes through initialFilter — the same
    // channel the Auto-Favorites "Show" button uses — so the banner, its Clear
    // control, and the free-text suppression all come for free. recipeName rides
    // along for the banner label only; the query matches on the id.
    function filterByRecipe(recipeId, recipeName) {
        if (!recipeId || recipeId <= 0)
            return
        applyInitialFilter({ "recipeId": recipeId, "recipeName": recipeName || "" })
    }


    // Mirror a filter's human-readable terms into the search box so the user can
    // edit or save it. ONE definition, used by both entry points: the push path
    // (StackView.onActivated) and the already-showing path (applyInitialFilter).
    // They previously disagreed — push populated, apply cleared — so the same
    // widget tap left a different screen depending on whether History happened to
    // be open, which is also how the destructive-clear bug below stayed invisible
    // in testing.
    //
    // Id-matched filters (recipeId, bagId) contribute nothing here on purpose:
    // their labels are not search terms, and typing one back would widen an exact
    // filter into a substring match.
    function _populateSearchFromFilter(f) {
        var parts = []
        if (f.beanBrand) parts.push(f.beanBrand)
        if (f.beanType) parts.push(f.beanType)
        if (f.profileName) parts.push(f.profileName)
        if (f.grinderBrand) parts.push(f.grinderBrand)
        if (f.grinderModel) parts.push(f.grinderModel)
        if (f.grinderSetting) parts.push(f.grinderSetting)
        searchBar.setTextSilently(parts.join(" "))
    }

    // Apply an arbitrary initialFilter — used both by the in-page tap-throughs
    // and by main.qml's goToShotHistory() when Shot History is already showing.
    //
    // `null`/empty means the caller explicitly asked for everything (the plain
    // "Go to History" action), so it clears. A widget action that found NO
    // context does not reach this function at all — goToShotHistory() returns
    // early — because clearing on "nothing to filter by" turns a narrowing button
    // into one that destroys the user's filter and typed search.
    function applyInitialFilter(f) {
        Keyboard.commit()
        var hasFilter = f && Object.keys(f).length > 0
        initialFilter = hasFilter ? f : null
        _populateSearchFromFilter(hasFilter ? f : {})
        loadShots()
    }

    // The banner's Clear control. Kept as its own name because that is what the
    // call site means; the body is just the empty case of applyInitialFilter.
    function clearInitialFilter() {
        applyInitialFilter(null)
    }

    function toggleSelection(shotId) {
        var idx = selectedShots.indexOf(shotId)
        if (idx >= 0) {
            selectedShots.splice(idx, 1)
        } else {
            selectedShots.push(shotId)
        }
        selectedShots = selectedShots.slice()  // Trigger binding update
    }

    function isSelected(shotId) {
        return selectedShots.indexOf(shotId) >= 0
    }

    function clearSelection() {
        selectedShots = []
    }

    function openComparison() {
        if (selectedShots.length < 2)
            return
        ComparisonService.setShots(selectedShots.slice())
        AppShell.shotComparisonRequested()
    }

    function deleteSelectedShots() {
        var toDelete = selectedShots.slice()  // snapshot before signals can modify selectedShots
        if (toDelete.length === 0 || _deleteRequestId.length > 0)
            return
        _deleteRequestId = HistoryService.deleteShots(toDelete)
    }

    // The shots the shot page can step through (the selection, else the whole list),
    // newest first whatever the list's sort, since the page's buttons say Newer and Older.
    function getNavigableShotIds() {
        let ids = selectedShots.slice()
        if (ids.length === 0)
            for (let i = 0; i < shotListModel.count; i++) ids.push(shotListModel.get(i).id)
        return ids.sort(function(a, b) { return b - a })
    }

    function openShotDetail(shotId) {
        // A row opened outside the selection is on its own.
        var shotIds = getNavigableShotIds()
        AppShell.shotDetailRequested(shotId, shotIds.indexOf(shotId) >= 0 ? shotIds : [])
    }

    ListModel {
        id: shotListModel
    }

    // Filter bar
    // Keyboard handling for the search field, tap-outside dismissal included.
    KeyboardAwareContainer {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: bottomBar.top
        textFields: [searchBar.field]

        ColumnLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.standardMargin
            anchors.rightMargin: Theme.standardMargin
            anchors.topMargin: Theme.pageTopMargin
            spacing: Theme.spacingMedium

            // Header row with selection count and compare button
            Item {
                id: selectionRegion
                Layout.fillWidth: true
                Layout.preferredHeight: selectionRow.implicitHeight

                Flickable {
                    anchors.fill: parent
                    contentWidth: Math.max(width, selectionRow.implicitWidth)
                    contentHeight: height
                    flickableDirection: Flickable.HorizontalFlick
                    interactive: contentWidth > width
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    visible: shotHistoryPage.selectedShots.length > 0

                    RowLayout {
                        id: selectionRow
                        width: Math.max(selectionRegion.width, implicitWidth)
                        height: selectionRegion.height
                        spacing: Theme.spacingMedium

                        Text {
                            text: shotHistoryPage.selectedShots.length + " " + TranslationManager.translate("shothistory.selected", "selected")
                            font: Theme.labelFont
                            color: Theme.textSecondaryColor
                            Layout.fillWidth: true
                        }

                        AccessibleButton {
                            text: TranslationManager.translate("shothistory.clear", "Clear")
                            accessibleName: TranslationManager.translate("shotHistory.clearSelection", "Clear shot selection")
                            onClicked: shotHistoryPage.clearSelection()
                        }

                        AccessibleButton {
                            text: TranslationManager.translate("shothistory.delete", "Delete")
                            accessibleName: TranslationManager.translate("shotHistory.deleteSelected", "Delete selected shots")
                            destructive: true
                            enabled: HistoryService.ready && shotHistoryPage._deleteRequestId.length === 0
                            onClicked: bulkDeleteConfirmDialog.open()
                        }

                        AccessibleButton {
                            text: TranslationManager.translate("shothistory.compare", "Compare")
                            accessibleName: TranslationManager.translate("shotHistory.compareShots", "Compare selected shots side by side")
                            primary: true
                            enabled: shotHistoryPage.selectedShots.length >= 2
                            onClicked: shotHistoryPage.openComparison()
                        }
                    }
                }
            }

            // Filter row
            Flickable {
                id: filterScroller
                Layout.fillWidth: true
                Layout.preferredHeight: filterRow.implicitHeight
                contentWidth: Math.max(width, filterRow.implicitWidth)
                contentHeight: height
                flickableDirection: Flickable.HorizontalFlick
                interactive: contentWidth > width
                boundsBehavior: Flickable.StopAtBounds
                clip: true

                RowLayout {
                    id: filterRow
                    width: Math.max(filterScroller.width, implicitWidth)
                    height: filterScroller.height
                    spacing: Theme.spacingSmall

                    SearchField {
                        id: searchBar
                        Layout.fillWidth: true
                        Layout.minimumWidth: Theme.scaled(120)
                        placeholder: TranslationManager.translate("shothistory.searchplaceholder", "Search shots...")
                        // An edit drops the exact-match filter a caller opened the page
                        // with; the text search takes over. One query per edit: a reply
                        // overtaken by a newer query is dropped (m_filterSerial in
                        // ShotHistoryStorage::requestShotsFiltered).
                        onQueryChanged: {
                            if (shotHistoryPage.initialFilter)
                                shotHistoryPage.initialFilter = null
                            shotHistoryPage.loadShots()
                        }
                    }

                    AccessibleButton {
                        text: TranslationManager.translate("shothistory.keywords", "Keywords")
                        accessibleName: TranslationManager.translate("shothistory.searchhelp", "Search syntax help")
                        onClicked: searchHelpDialog.open()
                    }

                    AccessibleButton {
                        text: TranslationManager.translate("shothistory.save", "Save")
                        accessibleName: TranslationManager.translate("shothistory.saveSearch", "Save current search")
                        enabled: searchBar.field.text.trim().length > 0
                                 && shotHistoryPage.savedSearches.indexOf(searchBar.field.text.trim()) === -1
                                 && shotHistoryPage._preferenceRequestId.length === 0
                        onClicked: shotHistoryPage.addSavedSearch(searchBar.field.text.trim())
                    }

                    AccessibleButton {
                        text: TranslationManager.translate("shothistory.saved", "Saved")
                        accessibleName: TranslationManager.translate("shothistory.openSavedSearches", "Open saved searches")
                        icon.source: "qrc:/icons/list.svg"
                        enabled: shotHistoryPage.savedSearches.length > 0
                        onClicked: savedSearchesDialog.open()
                    }

                    SortControls {
                        keys: shotHistoryPage.sortFieldKeys
                        labels: shotHistoryPage.sortFieldLabels
                        defaultDirections: shotHistoryPage.defaultSortDirections
                        field: shotHistoryPage.sortField
                        direction: shotHistoryPage.sortDirection
                        onSortChanged: function(field, direction) {
                            shotHistoryPage.setHistoryPreference("sort", {
                                "field": field,
                                "direction": direction
                            })
                        }
                    }
                }
            }

            // Filter banner (shown when initialFilter is active)
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: filterBannerRow.implicitHeight + Theme.spacingSmall * 2
                radius: Theme.scaled(8)
                color: Qt.alpha(Theme.primaryColor, 0.15)
                visible: shotHistoryPage.initialFilter !== null

                RowLayout {
                    id: filterBannerRow
                    anchors.fill: parent
                    anchors.margins: Theme.spacingSmall
                    spacing: Theme.spacingSmall

                    Text {
                        text: {
                            if (!shotHistoryPage.initialFilter) return ""
                            var parts = []
                            if (shotHistoryPage.initialFilter.recipeName) parts.push(shotHistoryPage.initialFilter.recipeName)
                            if (shotHistoryPage.initialFilter.bagLabel) parts.push(shotHistoryPage.initialFilter.bagLabel)
                            if (shotHistoryPage.initialFilter.beanBrand) parts.push(shotHistoryPage.initialFilter.beanBrand)
                            if (shotHistoryPage.initialFilter.beanType) parts.push(shotHistoryPage.initialFilter.beanType)
                            if (shotHistoryPage.initialFilter.profileName) parts.push(shotHistoryPage.initialFilter.profileName)
                            // Equipment, then the grind setting, as SEPARATE clauses.
                            // They used to be one: the setting was nested inside a
                            // guard on grinderBrand/grinderModel. An auto-favourite
                            // card now filters by `equipmentId` and sends no brand or
                            // model, so that guard went false and the banner claimed
                            // a narrower filter than the query was applying — the
                            // user's shots on their other basket absent, with nothing
                            // on screen saying why. `equipmentLabel` is banner-only:
                            // it names the package the id selects.
                            var pkg = shotHistoryPage.initialFilter.equipmentLabel
                                || ((shotHistoryPage.initialFilter.grinderBrand || "") + " "
                                    + (shotHistoryPage.initialFilter.grinderModel || "")).trim()
                            if (pkg) parts.push(pkg)
                            if (shotHistoryPage.initialFilter.grinderSetting)
                                parts.push(TranslationManager.translate("shothistory.filter.grind", "grind %1")
                                           .arg(shotHistoryPage.initialFilter.grinderSetting))
                            if (shotHistoryPage.initialFilter.minDose !== undefined && shotHistoryPage.initialFilter.maxDose !== undefined) {
                                let mid = (shotHistoryPage.initialFilter.minDose + shotHistoryPage.initialFilter.maxDose) / 2
                                parts.push(TranslationManager.translate("shothistory.filter.doseGrams", "%1g dose").arg(mid.toFixed(1)))
                            }
                            if (shotHistoryPage.initialFilter.targetWeight !== undefined && shotHistoryPage.initialFilter.targetWeight >= 0) {
                                parts.push(TranslationManager.translate("shothistory.filter.yieldGrams", "%1g yield").arg(shotHistoryPage.initialFilter.targetWeight.toFixed(1)))
                            }
                            return TranslationManager.translate("shothistory.filteredBy", "Filtered:") + " " + parts.join(" \u00B7 ")
                        }
                        font.family: Theme.labelFont.family
                        font.pixelSize: Theme.labelFont.pixelSize
                        color: Theme.primaryColor
                        elide: Text.ElideRight
                        Layout.fillWidth: true
                        Accessible.ignored: true
                    }

                    AccessibleButton {
                        text: TranslationManager.translate("shothistory.clearFilter", "Clear")
                        accessibleName: TranslationManager.translate("shothistory.clearFilterAccessible", "Clear favorites filter")
                        icon.source: "qrc:/icons/cross.svg"
                        onClicked: shotHistoryPage.clearInitialFilter()
                    }
                }
            }

            // Shot count
            Text {
                text: {
                    var loaded = shotListModel.count
                    var filtered = shotHistoryPage.filteredTotalCount
                    var total = HistoryService.totalShots
                    var countText = loaded + " " + TranslationManager.translate("shothistory.shots", "shots")
                    if (filtered > loaded) {
                        countText += " (" + TranslationManager.translate("shothistory.of", "of") + " " + filtered + ")"
                    }
                    if (filtered < total) {
                        countText += " [" + TranslationManager.translate("shothistory.filtered", "filtered") + "]"
                    }
                    return countText
                }
                font: Theme.captionFont
                color: Theme.textSecondaryColor
            }

            // Shot list
            ListView {
                id: shotListView
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: shotListModel
                spacing: Theme.spacingSmall
                boundsBehavior: Flickable.StopAtBounds

                // Dismiss keyboard when user starts scrolling
                onMovementStarted: {
                    if (searchBar.field.activeFocus) {
                        searchBar.field.focus = false
                        Keyboard.hide()
                    }
                }
                // Infinite scroll - load more when near bottom
                onContentYChanged: {
                    shotHistoryPage.saveViewport()
                    if (!shotHistoryPage.isLoadingMore && shotHistoryPage.hasMoreShots && contentHeight > 0) {
                        let threshold = contentHeight - height - Theme.scaled(200)
                        if (contentY > threshold) {
                            loadMoreTimer.restart()
                        }
                    }
                }

                Timer {
                    id: loadMoreTimer
                    interval: 100
                    onTriggered: shotHistoryPage.loadMoreShots()
                }

                delegate: Rectangle {
                    id: shotDelegate

                    // The ListView's model role object, declared rather than injected.
                    required property var model

                    width: shotListView.width
                    height: Math.max(Theme.scaled(90), shotContentRow.implicitHeight + Theme.spacingMedium * 2)
                    radius: Theme.cardRadius
                    color: shotHistoryPage.isSelected(model.id) ? Qt.darker(Theme.cardBackgroundColor, 1.2) : Theme.cardBackgroundColor
                    border.color: shotHistoryPage.isSelected(model.id) ? Theme.primaryColor : "transparent"
                    border.width: shotHistoryPage.isSelected(model.id) ? 2 : 0

                    property int shotEnjoyment: model.enjoyment0to100 || 0

                    // Accessibility: row is a button whose primary action opens shot detail.
                    // Note: visual tap toggles selection (line 696); TalkBack double-tap opens detail
                    // because detail view is the more useful primary action for screen reader users.
                    // A shot made with a recipe (history-recipe-identity). The name
                    // and drink type ride in with the shot list itself (one LEFT
                    // JOIN in requestShotsFiltered), NOT resolved per delegate.
                    // Gated on the NAME resolving, not just on the id. The invariant
                    // that a shot-linked recipe is never hard-deleted is enforced in
                    // exactly one function (RecipeStorage::requestDeleteRecipe) and
                    // there is no FK behind it, while a non-merge import does a
                    // wholesale DELETE FROM recipes. If an id ever fails to resolve,
                    // falling back to the profile row is a correct-looking row; an
                    // id-only gate would instead render an EMPTY identity line with
                    // the profile already demoted away from it.
                    property bool hasRecipe: (model.recipeId || 0) > 0 && !!model.recipeName
                    property bool recipeIsArchived: hasRecipe && (model.recipeArchived === true)

                    // Profile plus the shot's temperature override. Rendered on the
                    // identity line for a recipe-less shot and at the head of the
                    // secondary line otherwise — one function so the two placements
                    // cannot drift.
                    function profileText() {
                        var name = model.profileName || ""
                        var tempOvr = model.temperatureOverrideC || 0
                        if (tempOvr > 0)
                            return name + " (" + Math.round(Theme.cToDisplay(tempOvr)) + Theme.tempUnitSuffix() + ")"
                        return name
                    }

                    function beanText() {
                        return (model.beanBrand || "") + (model.beanType ? " " + model.beanType : "")
                    }

                    // Everything on the secondary line except the pinned grind. The
                    // profile leads it only when the recipe took the identity slot.
                    function secondaryText() {
                        var bean = beanText()
                        if (!hasRecipe)
                            return bean
                        var profile = profileText()
                        if (profile && bean) return profile + " · " + bean
                        return profile || bean
                    }

                    // Grind, with the RPM half paired when recorded (variable-RPM
                    // grinders). Always labelled — it sits among other numbers on the
                    // metrics line, where a bare "8.75 · 1500" identifies nothing.
                    function grindText() {
                        var grind = model.grinderSetting || ""
                        if (!grind) return ""
                        if (model.rpm > 0) grind += " · " + model.rpm
                        return TranslationManager.translate("shothistory.metric.grind", "Grind") + " " + grind
                    }

                    function portalText() {
                        var ec = model.portalMeanEc || 0
                        if (ec <= 0) return ""
                        var ey = model.drinkEyPct || 0
                        var estEy = model.portalEstEyPct || 0
                        var parts = [TranslationManager.translate("shothistory.portal.ec", "EC %1").arg(ec.toFixed(2))]
                        if (ey > 0)
                            parts.push(TranslationManager.translate("shothistory.portal.ey", "EY %1%").arg(ey.toFixed(1)))
                        else if (estEy > 0)
                            parts.push(TranslationManager.translate("shothistory.portal.estimatedEy", "~EY %1%").arg(estEy.toFixed(1))
                                + (model.portalEstimateReliable ? "" : (" (" + TranslationManager.translate(
                                    "shothistory.portal.uncertain", "uncertain") + ")")))
                        else if (model.portalEstimateUnavailable)
                            parts.push(TranslationManager.translate("shothistory.portal.estimateUnavailable", "~EY unavailable"))
                        return parts.join(" \u00b7 ")
                    }

                    Accessible.role: Accessible.Button
                    Accessible.name: {
                        var parts = []
                        // Recipe first: for a user who named it themselves it is the
                        // strongest identity on the row, and it is the only thing here
                        // the profile/bean text cannot imply.
                        if (shotDelegate.hasRecipe) {
                            // The archived state is DIMMED visually, so it has to be
                            // spoken too — colour is never the only carrier.
                            parts.push(model.recipeArchived
                                       ? TranslationManager.translate("shothistory.accessible.recipeArchived",
                                                                      "%1 (archived recipe)").arg(model.recipeName)
                                       : model.recipeName)
                        }
                        if (model.profileName) parts.push(model.profileName)
                        if (model.dateTime) parts.push(model.dateTime)
                        var bean = (model.beanBrand || "") + (model.beanType ? " " + model.beanType : "")
                        if (bean) parts.push(bean)
                        var doseVal = model.doseWeightG || 0
                        var yieldVal = model.finalWeightG || 0
                        if (doseVal > 0 && yieldVal > 0)
                            parts.push(doseVal.toFixed(1) + "g to " + yieldVal.toFixed(1) + "g")
                        // Pre-existing gap: the grind is on the row but was never spoken,
                        // so the one number a dialing-in user scans for was unreachable by
                        // screen reader. Same helper as the visible metric, so the two
                        // cannot word it differently.
                        var grindSpoken = shotDelegate.grindText()
                        if (grindSpoken) parts.push(grindSpoken)
                        var portalSpoken = shotDelegate.portalText()
                        if (portalSpoken) parts.push(portalSpoken)
                        if (shotDelegate.shotEnjoyment > 0) parts.push(shotDelegate.shotEnjoyment + "%")
                        // Same keys the visible QualityBadges use, so the spoken row and the
                        // badges cannot drift apart or disagree in a translated locale. These
                        // were four hardcoded English strings until this change.
                        var issues = []
                        if (model.pourTruncatedDetected)
                            issues.push(TranslationManager.translate("badges.puckFailed", "Puck failed"))
                        if (model.channelingDetected)
                            issues.push(TranslationManager.translate("badges.channeling", "Channeling detected"))
                        if (model.grindIssueDetected)
                            issues.push(TranslationManager.translate("badges.grindIssue", "Grind issue"))
                        if (model.skipFirstFrameDetected)
                            issues.push(TranslationManager.translate("badges.skipFirstFrame", "First step skipped"))
                        if (issues.length > 0) parts.push(issues.join(", "))
                        // The cloud icon is the only thing carrying "uploaded" in this row, and it
                        // is Accessible.ignored — without this the state was unreachable by screen
                        // reader, which is the failure CLAUDE.md means by "never the only carrier".
                        if (model.hasVisualizerUpload)
                            parts.push(TranslationManager.translate("shotdetail.uploadedtovisualizer",
                                                                    "Uploaded to Visualizer"))
                        return parts.join(", ")
                    }
                    Accessible.focusable: true
                    Accessible.onPressAction: shotHistoryPage.openShotDetail(model.id)

                    RowLayout {
                        id: shotContentRow
                        anchors.fill: parent
                        anchors.margins: Theme.spacingMedium
                        spacing: Theme.spacingMedium

                        // Selection checkbox
                        CheckBox {
                            id: checkBox
                            checked: shotHistoryPage.isSelected(shotDelegate.model.id)
                            onClicked: shotHistoryPage.toggleSelection(shotDelegate.model.id)
                            Accessible.role: Accessible.CheckBox
                            Accessible.name: TranslationManager.translate("shothistory.accessible.compare", "Compare")
                            Accessible.checked: checked
                            Accessible.focusable: true

                            indicator: Rectangle {
                                implicitWidth: Theme.scaled(24)
                                implicitHeight: Theme.scaled(24)
                                radius: Theme.scaled(4)
                                color: checkBox.checked ? Theme.primaryColor : "transparent"
                                border.color: checkBox.checked ? Theme.primaryColor : Theme.borderColor
                                border.width: 2

                                ColoredIcon {
                                    anchors.centerIn: parent
                                    source: "qrc:/icons/tick.svg"
                                    iconWidth: Theme.scaled(16)
                                    iconHeight: Theme.scaled(16)
                                    // primaryContrastColor, not primaryColor: the indicator's fill is
                                    // Theme.primaryColor when checked, so a primaryColor tick is drawn
                                    // blue-on-blue and cannot be seen. Same class as SettingsPage's
                                    // white-on-white search icon — visible only by looking at the app.
                                    iconColor: Theme.primaryContrastColor
                                    visible: checkBox.checked
                                }
                            }
                        }

                        // Shot info — all text is decorative (already summarized in row Accessible.name)
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Theme.scaled(2)

                            // Identity line. A recipe-driven shot puts the recipe here
                            // — for a user who named the recipe themselves it is the
                            // strongest handle on the row, and the profile is machinery
                            // by comparison. The profile is not dropped, it moves to the
                            // secondary line below, carrying its own temperature
                            // override with it (the override belongs to the profile, not
                            // to the recipe, whose stored temperature is a baseline).
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Theme.spacingSmall

                                Text {
                                    text: shotDelegate.model.dateTime || ""
                                    font: Theme.subtitleFont
                                    color: Theme.textColor
                                    Accessible.ignored: true
                                }

                                // Themed SVG, not an emoji — a colour glyph in a plain
                                // Text crashes the render thread on macOS.
                                //
                                // ThemedIcon, NOT ColoredIcon: the latter is a Button
                                // that absorbs clicks by design (ColoredIcon.qml:35),
                                // which would punch a dead spot into the row where
                                // tap-to-select works everywhere else.
                                ThemedIcon {
                                    visible: shotDelegate.hasRecipe
                                    source: DrinkType.icon(shotDelegate.model.recipeDrinkType || "")
                                    iconSize: Theme.scaled(16)
                                    color: shotDelegate.recipeIsArchived ? Theme.textSecondaryColor
                                                                         : Theme.primaryColor
                                    Layout.alignment: Qt.AlignVCenter
                                    Accessible.ignored: true
                                }

                                Text {
                                    id: identityText
                                    textFormat: Text.StyledText
                                    text: Theme.replaceEmojiWithImg(
                                              shotDelegate.hasRecipe ? (shotDelegate.model.recipeName || "")
                                                                     : shotDelegate.profileText(),
                                              Theme.labelFont.pixelSize)
                                    font: Theme.labelFont
                                    // Archived recipes dim. The row's Accessible.name says
                                    // "archived" as well, so the colour is not the only
                                    // carrier of the state.
                                    color: shotDelegate.recipeIsArchived ? Theme.textSecondaryColor
                                                                         : Theme.primaryColor
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight

                                    // Tap the recipe name to see every shot made with it.
                                    // A real action, so it is its own focusable stop rather
                                    // than being folded into the row's summary; on a
                                    // recipe-less row this collapses and the profile name
                                    // stays plain text as before.
                                    Accessible.ignored: !shotDelegate.hasRecipe
                                    Accessible.role: Accessible.Button
                                    Accessible.name: TranslationManager.translate(
                                                         "shothistory.accessible.showRecipeShots",
                                                         "Show all shots using %1").arg(shotDelegate.model.recipeName || "")
                                    Accessible.focusable: shotDelegate.hasRecipe
                                    Accessible.onPressAction: shotHistoryPage.filterByRecipe(
                                                                  shotDelegate.model.recipeId,
                                                                  shotDelegate.model.recipeName)

                                    // Sized to the PAINTED TEXT, not to the item: this Text
                                    // is Layout.fillWidth, so anchors.fill would claim the
                                    // whole remaining strip of the row. That stole two
                                    // things from every recipe row — a tap on the blank
                                    // space right of a short name (previously: toggle
                                    // selection) and press-and-hold anywhere on that strip
                                    // (previously: open detail), because the row's own
                                    // MouseArea sits at z: -1 and never sees a press this
                                    // one accepts.
                                    MouseArea {
                                        anchors.left: parent.left
                                        anchors.top: parent.top
                                        anchors.bottom: parent.bottom
                                        width: Math.min(parent.width, parent.implicitWidth)
                                        enabled: shotDelegate.hasRecipe
                                        onClicked: shotHistoryPage.filterByRecipe(
                                                       shotDelegate.model.recipeId,
                                                       shotDelegate.model.recipeName)
                                        // Forwarded so the row's gesture still works over
                                        // the name itself, not just around it.
                                        onPressAndHold: shotHistoryPage.openShotDetail(shotDelegate.model.id)
                                    }
                                }
                            }

                            // Secondary line: identity only (profile · bean). The grind
                            // used to trail it here as a "(8)" parenthetical, where a long
                            // roaster name silently elided it away — it now sits on the
                            // metrics line below, beside the other dial-in numbers.
                            Text {
                                id: secondaryIdentity
                                textFormat: Text.StyledText
                                text: Theme.replaceEmojiWithImg(shotDelegate.secondaryText(),
                                                                Theme.labelFont.pixelSize)
                                font: Theme.labelFont
                                color: Theme.textSecondaryColor
                                Layout.fillWidth: true
                                elide: Text.ElideRight
                                visible: text !== ""
                                Accessible.ignored: true
                            }

                            RowLayout {
                                spacing: Theme.spacingLarge

                                Text {
                                    text: {
                                        var dose = (shotDelegate.model.doseWeightG || 0).toFixed(1)
                                        var actual = (shotDelegate.model.finalWeightG || 0).toFixed(1)
                                        var yieldText = actual + "g"
                                        var target = shotDelegate.model.targetWeightG || 0
                                        if (target > 0 && Math.abs(target - shotDelegate.model.finalWeightG) > 0.5) {
                                            yieldText = actual + "g (" + Math.round(target) + "g)"
                                        }
                                        return dose + "g \u2192 " + yieldText
                                    }
                                    font: Theme.labelFont
                                    color: Theme.textSecondaryColor
                                    Accessible.ignored: true
                                }

                                Text {
                                    text: TranslationManager.translate("shothistory.metric.time", "Time")
                                          + " " + (shotDelegate.model.durationSec || 0).toFixed(1) + "s"
                                    font: Theme.labelFont
                                    color: Theme.textSecondaryColor
                                    Accessible.ignored: true
                                }

                                // Grind lives on the metrics line with the other dial-in
                                // numbers, labelled because "8.75 · 1500" says nothing on
                                // its own. It sets no elide: on the identity line it used
                                // to be a trailing "(8)" parenthetical that a long roaster
                                // name silently ate, and this line carries only short
                                // numbers so nothing crowds it out. (Not a guarantee —
                                // a RowLayout can still squeeze an un-elided Text below
                                // its implicit width and clip it. Add Layout.minimumWidth
                                // if this ever needs to be one.)
                                Text {
                                    text: shotDelegate.grindText()
                                    font: Theme.labelFont
                                    color: Theme.textSecondaryColor
                                    visible: text !== ""
                                    Accessible.ignored: true
                                }

                                Text {
                                    text: shotDelegate.portalText()
                                    font: Theme.labelFont
                                    color: Theme.portalEcColor
                                    visible: text !== ""
                                    Accessible.ignored: true
                                }

                                // "Uploaded to Visualizer". Chrome, so a themed icon rather than
                                // the Twemoji cloud this used to reach for: that asset's fills are
                                // baked in at #CCD6DD/#E1E8ED, near-white, which all but vanished
                                // against a light-mode row and could not follow the theme at all.
                                // Matches the same indicator on the shot page.
                                ThemedIcon {
                                    source: "qrc:/icons/CloudUpload.svg"
                                    iconSize: Theme.scaled(16)
                                    color: Theme.successColor
                                    visible: shotDelegate.model.hasVisualizerUpload
                                    // Announced as part of the row's Accessible.name instead.
                                    Accessible.ignored: true
                                }

                                // Quality issue indicator dots. Order: red puckFailed first
                                // (most severe — shot has no tuning signal), then channeling
                                // (red), grind (orange), skipFirstFrame (red).
                                Rectangle {
                                    Layout.preferredWidth: Theme.scaled(8); Layout.preferredHeight: Theme.scaled(8); radius: Theme.scaled(4)
                                    color: Theme.errorColor
                                    visible: shotDelegate.model.pourTruncatedDetected ?? false
                                    Accessible.ignored: true
                                }
                                Rectangle {
                                    Layout.preferredWidth: Theme.scaled(8); Layout.preferredHeight: Theme.scaled(8); radius: Theme.scaled(4)
                                    color: Theme.errorColor
                                    visible: shotDelegate.model.channelingDetected ?? false
                                    Accessible.ignored: true
                                }
                                Rectangle {
                                    Layout.preferredWidth: Theme.scaled(8); Layout.preferredHeight: Theme.scaled(8); radius: Theme.scaled(4)
                                    color: Theme.warningColor
                                    visible: shotDelegate.model.grindIssueDetected ?? false
                                    Accessible.ignored: true
                                }
                                Rectangle {
                                    Layout.preferredWidth: Theme.scaled(8); Layout.preferredHeight: Theme.scaled(8); radius: Theme.scaled(4)
                                    color: Theme.errorColor
                                    visible: shotDelegate.model.skipFirstFrameDetected ?? false
                                    Accessible.ignored: true
                                }
                            }
                        }

                        // Rating percentage
                        Text {
                            text: shotDelegate.shotEnjoyment > 0 ? shotDelegate.shotEnjoyment + "%" : ""
                            font.pixelSize: Theme.scaled(16)
                            font.bold: true
                            color: Theme.warningColor
                            Layout.preferredWidth: Theme.scaled(45)
                            horizontalAlignment: Text.AlignRight
                            visible: shotDelegate.shotEnjoyment > 0
                            Accessible.ignored: true
                        }

                        // Load Profile button
                        Rectangle {
                            Layout.preferredWidth: loadButtonText.implicitWidth + Theme.scaled(20)
                            Layout.preferredHeight: Theme.scaled(40)
                            radius: Theme.scaled(20)
                            color: Theme.warningColor
                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("shothistory.accessible.load", "Load profile")
                            Accessible.focusable: true
                            Accessible.onPressAction: loadArea.clicked(null)

                            Text {
                                id: loadButtonText
                                anchors.centerIn: parent
                                text: TranslationManager.translate("shotHistory.button.load", "Load")
                                font.pixelSize: Theme.scaled(14)
                                font.bold: true
                                color: Theme.primaryContrastColor
                                Accessible.ignored: true
                            }

                            MouseArea {
                                id: loadArea
                                anchors.fill: parent
                                onClicked: {
                                    shotHistoryPage._waitingForShotLoad = true
                                    shotHistoryPage._shotLoadRequestId = HistoryService.loadShotWithMetadata(
                                        shotDelegate.model.id)
                                }
                            }
                        }

                        // Create-recipe button (promote this shot to a recipe —
                        // opens the composer prefilled from the shot, add-recipes).
                        // Hidden when the shot already came FROM a recipe: offering to
                        // create one from it then reads as broken.
                        Rectangle {
                            visible: !shotDelegate.hasRecipe
                            Layout.preferredWidth: recipeButtonText.implicitWidth + Theme.scaled(20)
                            Layout.preferredHeight: Theme.scaled(40)
                            radius: Theme.scaled(20)
                            color: Theme.primaryColor
                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("shothistory.accessible.recipe", "Create recipe from this shot")
                            Accessible.focusable: true
                            Accessible.onPressAction: recipeArea.clicked(null)

                            Text {
                                id: recipeButtonText
                                anchors.centerIn: parent
                                text: TranslationManager.translate("shotHistory.button.recipe", "Recipe")
                                font.pixelSize: Theme.scaled(14)
                                font.bold: true
                                color: Theme.primaryContrastColor
                                Accessible.ignored: true
                            }

                            MouseArea {
                                id: recipeArea
                                anchors.fill: parent
                                onClicked: {
                                    AppShell.recipeWizardRequested("create", { promoteShotId: shotDelegate.model.id })
                                }
                            }
                        }

                        // Opens the shot on its page, with the list to step through.
                        Rectangle {
                            Layout.preferredWidth: Theme.scaled(40)
                            Layout.preferredHeight: Theme.scaled(40)
                            radius: Theme.scaled(20)
                            color: Theme.primaryColor
                            Accessible.role: Accessible.Button
                            Accessible.name: TranslationManager.translate("shothistory.accessible.details", "View details")
                            Accessible.focusable: true
                            Accessible.onPressAction: detailArea.clicked(null)

                            Text {
                                anchors.centerIn: parent
                                text: ">"
                                font.pixelSize: Theme.scaled(20)
                                font.bold: true
                                color: Theme.primaryContrastColor
                                Accessible.ignored: true
                            }

                            MouseArea {
                                id: detailArea
                                anchors.fill: parent
                                onClicked: shotHistoryPage.openShotDetail(shotDelegate.model.id)
                            }
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        z: -1
                        onClicked: shotHistoryPage.toggleSelection(shotDelegate.model.id)
                        onPressAndHold: shotHistoryPage.openShotDetail(shotDelegate.model.id)
                    }
                }

                footer: Item {
                    width: shotListView.width
                    height: shotHistoryPage.isLoadingMore ? Theme.scaled(50) : 0
                    visible: shotHistoryPage.isLoadingMore

                    Text {
                        anchors.centerIn: parent
                        text: TranslationManager.translate("shothistory.loading", "Loading more...")
                        font: Theme.labelFont
                        color: Theme.textSecondaryColor
                    }
                }

                // Empty state
                Tr {
                    anchors.centerIn: parent
                    key: "shothistory.noshots"
                    fallback: "No shots found"
                    font: Theme.bodyFont
                    color: Theme.textSecondaryColor
                    visible: shotListModel.count === 0 && shotHistoryPage.historyError.length === 0
                }

                Text {
                    anchors.centerIn: parent
                    visible: shotHistoryPage.historyError.length > 0
                    text: shotHistoryPage.historyError
                    font: Theme.bodyFont
                    color: Theme.textSecondaryColor
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }
        }
    }

    // Bottom bar
    BottomBar {
        id: bottomBar
        title: TranslationManager.translate("shothistory.title", "Shot History")
        rightText: HistoryService.totalShots + " " + TranslationManager.translate("shothistory.shots", "shots")
        onBackClicked: AppShell.backRequested()
    }

    DecenzaDialog {
        id: bulkDeleteConfirmDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Theme.scaled(360)
        modal: true
        padding: 0

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 1
            border.color: Theme.borderColor
        }

        contentItem: ColumnLayout {
            spacing: 0

            // Title
            Text {
                text: TranslationManager.translate("shothistory.deleteconfirmtitle", "Delete Shots?")
                font: Theme.titleFont
                color: Theme.textColor
                Accessible.ignored: true
                Layout.fillWidth: true
                Layout.topMargin: Theme.scaled(20)
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
            }

            // Message
            Text {
                text: TranslationManager.translate("shothistory.deleteconfirmmessage", "Permanently delete %1 shot(s) from history?").arg(shotHistoryPage.selectedShots.length)
                font: Theme.bodyFont
                color: Theme.textSecondaryColor
                wrapMode: Text.Wrap
                Accessible.ignored: true
                Layout.fillWidth: true
                Layout.topMargin: Theme.scaled(10)
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                Layout.bottomMargin: Theme.scaled(20)
            }

            // Buttons
            RowLayout {
                spacing: Theme.scaled(10)
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                Layout.bottomMargin: Theme.scaled(20)

                AccessibleButton {
                    text: TranslationManager.translate("shothistory.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("shothistory.cancelDelete", "Cancel delete")
                    Layout.fillWidth: true
                    onClicked: bulkDeleteConfirmDialog.close()
                }

                AccessibleButton {
                    text: TranslationManager.translate("shothistory.delete", "Delete")
                    accessibleName: TranslationManager.translate("shothistory.confirmDelete", "Confirm delete shots")
                    destructive: true
                    Layout.fillWidth: true
                    enabled: HistoryService.ready && shotHistoryPage._deleteRequestId.length === 0
                    onClicked: {
                        bulkDeleteConfirmDialog.close()
                        shotHistoryPage.deleteSelectedShots()
                    }
                }
            }
        }
    }

    function insertSearchKeyword(keyword) {
        var currentText = searchBar.field.text
        if (currentText.length > 0 && !currentText.endsWith(" ")) {
            currentText += " "
        }
        searchBar.field.text = currentText + keyword
        searchHelpDialog.close()
        searchBar.field.forceActiveFocus()
        Keyboard.show()
    }

    // Saved searches dialog
    DecenzaDialog {
        id: savedSearchesDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(Theme.scaled(400), shotHistoryPage.width - Theme.scaled(40))
        modal: true
        padding: 0

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 1
            border.color: Theme.borderColor
        }

        contentItem: ColumnLayout {
            spacing: 0

            Text {
                text: TranslationManager.translate("shothistory.savedSearchesTitle", "Saved Searches")
                font: Theme.titleFont
                color: Theme.textColor
                Accessible.ignored: true
                Layout.fillWidth: true
                Layout.topMargin: Theme.scaled(20)
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
            }

            ListView {
                id: savedSearchesList
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, Theme.scaled(300))
                Layout.topMargin: Theme.scaled(10)
                Layout.leftMargin: Theme.scaled(10)
                Layout.rightMargin: Theme.scaled(10)
                clip: true
                model: shotHistoryPage.savedSearches
                spacing: Theme.scaled(2)

                delegate: Item {
                    id: savedSearchDelegate

                    required property var modelData

                    readonly property bool _accessibilityMode: typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled

                    function deleteSearch(): void {
                        shotHistoryPage.removeSavedSearch(savedSearchDelegate.modelData)
                        if (shotHistoryPage.savedSearches.length === 1)
                            savedSearchesDialog.close()
                    }

                    width: savedSearchesList.width
                    height: Theme.scaled(44) + (_accessibilityMode ? Theme.scaled(40) : 0)

                    ColumnLayout {
                        anchors.fill: parent
                        spacing: 0

                        RowLayout {
                            Layout.fillWidth: true
                            Layout.preferredHeight: Theme.scaled(44)
                            Layout.rightMargin: Theme.scaled(4)
                            spacing: Theme.spacingSmall

                            // Apply and delete are sibling accessible elements with separate
                            // bounds: nested, a screen reader finds only the outer one.
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                radius: Theme.scaled(6)
                                color: applyArea.pressed ? Qt.darker(Theme.surfaceColor, 1.1) : "transparent"

                                Accessible.role: Accessible.Button
                                Accessible.name: TranslationManager.translate("shothistory.applySavedSearch", "Apply search: %1").arg(savedSearchDelegate.modelData)
                                Accessible.focusable: true
                                Accessible.onPressAction: applyArea.clicked(null)

                                Text {
                                    anchors.fill: parent
                                    anchors.leftMargin: Theme.scaled(10)
                                    verticalAlignment: Text.AlignVCenter
                                    text: savedSearchDelegate.modelData
                                    font: Theme.bodyFont
                                    color: Theme.textColor
                                    elide: Text.ElideRight
                                    Accessible.ignored: true
                                }

                                MouseArea {
                                    id: applyArea
                                    anchors.fill: parent
                                    onClicked: {
                                        searchBar.field.text = savedSearchDelegate.modelData
                                        savedSearchesDialog.close()
                                    }
                                }
                            }

                            // Inline delete; accessibility mode shows the larger button below instead.
                            Rectangle {
                                visible: !savedSearchDelegate._accessibilityMode
                                Layout.preferredWidth: Theme.scaled(28)
                                Layout.preferredHeight: Theme.scaled(28)
                                radius: Theme.scaled(14)
                                color: deleteArea.pressed ? Qt.darker(Theme.errorColor, 1.2) : Theme.errorColor

                                Accessible.role: Accessible.Button
                                Accessible.name: TranslationManager.translate("shothistory.deleteSavedSearch", "Delete search: %1").arg(savedSearchDelegate.modelData)
                                Accessible.focusable: true
                                Accessible.onPressAction: deleteArea.clicked(null)

                                Image {
                                    anchors.centerIn: parent
                                    source: "qrc:/icons/cross.svg"
                                    sourceSize.width: Theme.scaled(12)
                                    sourceSize.height: Theme.scaled(12)
                                    Accessible.ignored: true
                                }

                                MouseArea {
                                    id: deleteArea
                                    anchors.fill: parent
                                    onClicked: savedSearchDelegate.deleteSearch()
                                }
                            }
                        }

                        AccessibleButton {
                            visible: savedSearchDelegate._accessibilityMode
                            text: TranslationManager.translate("shothistory.delete", "Delete")
                            accessibleName: TranslationManager.translate("shothistory.deleteSavedSearch", "Delete search: %1").arg(savedSearchDelegate.modelData)
                            destructive: true
                            Layout.fillWidth: true
                            Layout.preferredHeight: Theme.scaled(36)
                            Layout.leftMargin: Theme.scaled(10)
                            Layout.rightMargin: Theme.scaled(4)
                            onClicked: savedSearchDelegate.deleteSearch()
                        }
                    }
                }
            }

            // Close button
            AccessibleButton {
                text: TranslationManager.translate("shothistory.close", "Close")
                accessibleName: TranslationManager.translate("shothistory.closeSavedSearches", "Close saved searches")
                Layout.alignment: Qt.AlignRight
                Layout.topMargin: Theme.scaled(12)
                Layout.rightMargin: Theme.scaled(20)
                Layout.bottomMargin: Theme.scaled(20)
                onClicked: savedSearchesDialog.close()
            }
        }
    }


    // Search syntax help dialog
    DecenzaDialog {
        id: searchHelpDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        // Width follows content between a design minimum and a screen-bounded maximum, so a wider
        // font (fallback, or a host font that beat the bundled one) or a long translation widens
        // the dialog instead of pushing its third column under the clip. The grid cells also
        // elide, so at the screen bound the layout degrades to shortened text rather than
        // content that is simply not there. (#1469, #1537)
        //
        // No binding loop: a Text's implicitWidth is its natural unwrapped/unelided width, which
        // does not depend on the width it is allocated — so content -> width is one-directional.
        width: Math.min(Math.max(Theme.scaled(420), searchHelpColumn.implicitWidth),
                        shotHistoryPage.width - Theme.scaled(40))
        modal: true
        padding: 0

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 1
            border.color: Theme.borderColor
        }

        // Height-capped + scrollable so a wider or fallback system font (or a long
        // translation) can never push the dialog off-screen — it scrolls instead.
        // Flickable, deliberately NOT ScrollView. ScrollView adopts its child as contentItem
        // and drives that child's geometry from contentWidth/contentHeight — which fights a
        // ColumnLayout, since the layout also sizes itself. The observable result was a
        // scroll range of ~2px with rows below it unreachable, verified on the running app
        // at labelSize 26. Flickable never touches its children's geometry, so the layout's
        // implicitHeight stays purely content-driven and contentHeight is honest.
        contentItem: Flickable {
            id: searchHelpFlick
            // Leaves room for the footer, so dialog height (content + footer) still fits
            // the page. Without subtracting it the footer pushed the dialog past the
            // window edge at large font sizes.
            implicitHeight: Math.min(searchHelpColumn.implicitHeight,
                                     shotHistoryPage.height - Theme.scaled(80)
                                         - searchHelpDialog.footer.implicitHeight)
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            // Width pinned to the viewport so there is never a horizontal scroll — the dialog
            // widens to fit instead, and past the screen bound the grid cells elide.
            contentWidth: width
            contentHeight: searchHelpColumn.implicitHeight

            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            ColumnLayout {
                id: searchHelpColumn
                width: searchHelpFlick.width
                spacing: 0

                Text {
                    text: TranslationManager.translate("shothistory.searchhelptitle", "Search Syntax")
                    font: Theme.titleFont
                    color: Theme.textColor
                    Accessible.ignored: true
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.scaled(20)
                    Layout.leftMargin: Theme.scaled(20)
                    Layout.rightMargin: Theme.scaled(20)
                }

                Text {
                    text: TranslationManager.translate("shothistory.searchhelpintro", "Use keywords to filter by numeric fields.\nTap a keyword below to add it to your search.")
                    font: Theme.bodyFont
                    color: Theme.textSecondaryColor
                    wrapMode: Text.Wrap
                    Accessible.ignored: true
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.scaled(10)
                    Layout.leftMargin: Theme.scaled(20)
                    Layout.rightMargin: Theme.scaled(20)
                }

                // Keyword reference grid
                GridLayout {
                    columns: 3
                    columnSpacing: Theme.scaled(12)
                    rowSpacing: Theme.scaled(6)
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.scaled(12)
                    Layout.leftMargin: Theme.scaled(20)
                    Layout.rightMargin: Theme.scaled(20)

                    // Header row
                    Text { text: TranslationManager.translate("shothistory.helpheaderkeyword", "Keyword"); font.bold: true; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textColor; Accessible.ignored: true }
                    Text { text: TranslationManager.translate("shothistory.helpheaderfilters", "Filters"); font.bold: true; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                    Text { text: TranslationManager.translate("shothistory.helpheaderexample", "Example"); font.bold: true; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }

                    // Data rows — keyword column is tappable to insert into search
                    SearchKeywordChip {
                        keyword: "rating:"
                        onPicked: shotHistoryPage.insertSearchKeyword(keyword)
                    }
                    Text { text: TranslationManager.translate("shothistory.helprating", "Enjoyment (0-100)"); font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                    Text { text: "rating:70+"; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }

                    SearchKeywordChip {
                        keyword: "dose:"
                        onPicked: shotHistoryPage.insertSearchKeyword(keyword)
                    }
                    Text { text: TranslationManager.translate("shothistory.helpdose", "Dose weight (g)"); font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                    Text { text: "dose:16-18"; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }

                    SearchKeywordChip {
                        keyword: "yield:"
                        onPicked: shotHistoryPage.insertSearchKeyword(keyword)
                    }
                    Text { text: TranslationManager.translate("shothistory.helpyield", "Yield weight (g)"); font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                    Text { text: "yield:30-40"; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }

                    SearchKeywordChip {
                        keyword: "time:"
                        onPicked: shotHistoryPage.insertSearchKeyword(keyword)
                    }
                    Text { text: TranslationManager.translate("shothistory.helptime", "Duration (seconds)"); font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                    Text { text: "time:25-35"; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }

                    SearchKeywordChip {
                        keyword: "tds:"
                        onPicked: shotHistoryPage.insertSearchKeyword(keyword)
                    }
                    Text { text: TranslationManager.translate("shotHistory.label.tds", "TDS"); font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                    Text { text: "tds:1.3-1.5"; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }

                    SearchKeywordChip {
                        keyword: "ey:"
                        onPicked: shotHistoryPage.insertSearchKeyword(keyword)
                    }
                    Text { text: TranslationManager.translate("shothistory.helpey", "Extraction yield (%)"); font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                    Text { text: "ey:18-22"; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }

                    // recipe: — a name, where every keyword above takes a number.
                    SearchKeywordChip {
                        keyword: "recipe:"
                        onPicked: shotHistoryPage.insertSearchKeyword(keyword)
                    }
                    Text { text: TranslationManager.translate("shothistory.helprecipe", "Recipe name (quote it if it has spaces)"); font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                    Text { text: "recipe:\"dad tuesday\""; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }

                    // Quality flag keywords
                    SearchKeywordChip {
                        keyword: "channeling:yes"
                        onPicked: shotHistoryPage.insertSearchKeyword(keyword)
                    }
                    Text { text: TranslationManager.translate("shothistory.helpchanneling", "Channeling detected"); font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                    Text { text: "channeling:yes"; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }

                    SearchKeywordChip {
                        keyword: "grind:yes"
                        onPicked: shotHistoryPage.insertSearchKeyword(keyword)
                    }
                    Text { text: TranslationManager.translate("shothistory.helpgrind", "Grind issue"); font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                    Text { text: "grind:yes"; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }

                    SearchKeywordChip {
                        keyword: "skipframe:yes"
                        onPicked: shotHistoryPage.insertSearchKeyword(keyword)
                    }
                    Text { text: TranslationManager.translate("shothistory.helpskipframe", "First step skipped"); font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                    Text { text: "skipframe:yes"; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }

                    SearchKeywordChip {
                        keyword: "puckfailed:yes"
                        onPicked: shotHistoryPage.insertSearchKeyword(keyword)
                    }
                    Text { text: TranslationManager.translate("shothistory.helppuckfailed", "Puck failed"); font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                    Text { text: "puckfailed:yes"; font.pixelSize: Theme.labelFont.pixelSize; color: Theme.textSecondaryColor; Accessible.ignored: true; Layout.fillWidth: true; elide: Text.ElideRight }
                }

                // Syntax explanation
                Text {
                    text: TranslationManager.translate("shothistory.searchhelpsyntax",
                        "Syntax: N (exact), N-M (range), N+ (minimum)\nQuality flags: channeling:yes, grind:yes, skipframe:yes, puckfailed:yes\nCombine keywords with text: ethiopia dose:18 channeling:yes")
                    font: Theme.captionFont
                    color: Theme.textSecondaryColor
                    wrapMode: Text.Wrap
                    Accessible.ignored: true
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.scaled(12)
                    Layout.leftMargin: Theme.scaled(20)
                    Layout.rightMargin: Theme.scaled(20)
                }

            }
        }

        // Close lives in the footer, outside the scrolling content, so it is reachable at
        // any font size and window height. While it was the last child of the scrolling
        // column, large text pushed it to the very end of the scroll range where it sat
        // half under the dialog edge — verified on a small window at labelSize 26.
        footer: Item {
            implicitHeight: helpCloseButton.implicitHeight + Theme.scaled(24)

            AccessibleButton {
                id: helpCloseButton
                text: TranslationManager.translate("shothistory.close", "Close")
                accessibleName: TranslationManager.translate("shothistory.closeHelp", "Close search help")
                anchors.right: parent.right
                anchors.rightMargin: Theme.scaled(20)
                anchors.verticalCenter: parent.verticalCenter
                onClicked: searchHelpDialog.close()
            }
        }
    }

}
