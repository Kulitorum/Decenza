pragma Singleton

import QtQuick
import Decenza

// The last shot's chart, as a background — one loaded shot and one rendered image for the
// whole app (add-last-shot-chart-background).
//
// A singleton because BackgroundSurface is instantiated per page, per chooser tile and in the
// chooser preview; each loading the shot or running a GraphsView would multiply the cost.
// Rendered once into an image because the chart is static between shots, so steady-state cost
// is one texture. The price is freshness — see `cacheKey`.
QtObject {
    id: root

    // --- What the app reads --------------------------------------------------

    // "" when there is nothing to draw.
    readonly property string imageSource: _renderedUrl

    // Distinguishes "no shot exists" from "not fetched yet", so the fallback does not flash
    // on a cold start.
    readonly property bool ready: _loadState !== "loading"
    readonly property bool hasShot: _loadState === "loaded" && _shotId > 0

    // Set by the page background so the render matches the surface it will fill.
    property real targetWidth: 0
    property real targetHeight: 0

    // --- What the cache key covers -------------------------------------------
    //
    // Every input the render was drawn from, so a change re-renders rather than relying on
    // invalidation at each site; a forgotten one shows the PREVIOUS theme's colours.
    //
    // Theme.scale is excluded: it carries pageScaleMultiplier, which changes with navigation,
    // so it would re-render on every page open. Stroke widths and label sizes reflect the
    // scale at grab time. Font family and role sizes are included because a language/font
    // change repaints axis labels at different metrics. Sizes are rounded so a one-pixel
    // resize does not re-render.
    readonly property string cacheKey: [
        _shotId, _dataRevision,
        Settings.theme.backgroundShotAdvanced ? "adv" : "basic",
        _themeKey,
        _visibilityKey,
        Settings.app.temperatureUnit,
        JSON.stringify(Theme.fontFamilies),
        JSON.stringify(Settings.theme.effectiveFontSizes),
        Math.round(_targetWidth), Math.round(_targetHeight)
    ].join("|")

    // The palette, not the theme name: editing a colour in the theme editor changes the chart
    // without changing which theme is active.
    readonly property string _themeKey:
        Settings.theme.isDarkMode + "/" + JSON.stringify(Settings.theme.customThemeColors)

    readonly property real _targetWidth: targetWidth > 0 ? targetWidth : 1280
    readonly property real _targetHeight: targetHeight > 0 ? targetHeight : 800

    // The curve set, derived from GraphSeries so no series can be left out of the key (an
    // omission is invisible: the previous image keeps drawing). Right-axis mode and flow
    // multiplier change what is drawn, not just its labels.
    readonly property string _visibilityKey: {
        var parts = []
        var entries = GraphSeries.entries
        var hasPortal = shotData.portalSamples && shotData.portalSamples.length > 0
        for (let i = 0; i < entries.length; i++) {
            if (entries[i].portal && !hasPortal) continue
            parts.push(Settings.graph[entries[i].key] ? "1" : "0")
        }
        parts.push(Settings.graph.rightAxisMode)
        parts.push(String(Settings.graph.flowMultiplier))
        return parts.join("")
    }

    // --- Internal state ------------------------------------------------------

    property string _loadState: "loading"   // "loading" | "loaded" | "empty"
    property var shotData: ({})
    property real _shotId: 0
    property string _renderedUrl: ""

    property string _pendingMostRecentRequestId: ""
    property string _pendingShotRequestId: ""
    property bool _loadRequested: false
    property int _dataRevision: 0

    function _clearShot() {
        _shotId = 0
        shotData = ({})
        _renderedUrl = ""
    }

    function _refresh() {
        _loadRequested = true
        _pendingMostRecentRequestId = ""
        _pendingShotRequestId = ""
        _clearShot()
        _loadState = "loading"
        if (HistoryService.ready)
            _pendingMostRecentRequestId = HistoryService.requestMostRecentShotId()
    }

    // Several facade notifications can describe the same revision. Binding to the
    // state avoids duplicate loads while still invalidating requests across reconnects.
    readonly property string historyStateKey: HistoryService.ready + "/" + HistoryService.historyRevision
    onHistoryStateKeyChanged: {
        if (!HistoryService.ready) {
            _pendingMostRecentRequestId = ""
            _pendingShotRequestId = ""
            _clearShot()
            _loadState = "loading"
        } else if (shotBackgroundSelected || _loadRequested) {
            _refresh()
        }
    }

    readonly property Connections _historyWatch: Connections {
        target: HistoryService

        // The facade also emits legacy shotReady signals for other callers. Only
        // our own correlated completions may update the background.
        function onOperationCompleted(requestId, operation, success, result, reason) {
            if (requestId === root._pendingMostRecentRequestId
                    && operation === "mostRecentShotId") {
                root._pendingMostRecentRequestId = ""
                const shotId = success ? Number(result.shotId) : 0
                if (shotId > 0) {
                    root._shotId = shotId
                    root._pendingShotRequestId = HistoryService.requestShot(shotId)
                    return
                }
                if (!success) {
                    WebDebugLogger.warn("Theme", "LastShotChartSource",
                                        "Could not load latest shot: " + reason)
                }
                root._clearShot()
                root._loadState = "empty"
                root._loadRequested = false
            } else if (requestId === root._pendingShotRequestId && operation === "shot") {
                root._pendingShotRequestId = ""
                const shot = success && Number(result.shotId) === root._shotId ? result.shot : null
                // Deletion between lookup and load, or a shot without samples,
                // must fall back to the theme instead of drawing an empty grid.
                if (!shot || (shot.pressure || []).length === 0) {
                    WebDebugLogger.warn("Theme", "LastShotChartSource",
                                        "Could not draw latest shot " + root._shotId + ": "
                                        + (reason || "no samples") + ". Falling back to the theme colour.")
                    root._clearShot()
                    root._loadState = "empty"
                } else {
                    root.shotData = shot
                    root._dataRevision += 1
                    root._loadState = "loaded"
                }
                root._loadRequested = false
            }
        }
    }

    // Gates database access: the singleton is instantiated as soon as anything reads it,
    // including the chooser, and an unguarded load cost two SQLite queries at startup and on
    // every shot for every user.
    // No leading underscore: `_wanted` would need `on_wantedChanged`, which never fires.
    readonly property bool shotBackgroundSelected: Settings.theme.backgroundSource === "shot"

    onShotBackgroundSelectedChanged: {
        if (shotBackgroundSelected) {
            // Unconditionally: shots saved while another background was active were ignored
            // by the history watcher, so the held shot is stale.
            _refresh()
        } else {
            // The renderer was destroyed with its Loader; the grab url it left points at a
            // dead image provider, and BackgroundSurface would bind it on the next selection.
            _renderedUrl = ""
        }
    }

    // Loads without rendering, so the chooser can tell "no shots" from "apply to see it".
    function ensureLoaded() {
        if (_loadState !== "loaded")
            _refresh()
    }

    Component.onCompleted: {
        if (shotBackgroundSelected)
            _refresh()
    }
}
