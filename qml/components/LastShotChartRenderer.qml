import QtQuick
import Decenza

// Renders the last shot's chart to an image, once per change, for the app background
// (add-last-shot-chart-background). Instantiated once, in main.qml: grabToImage() needs a live
// scene graph and a window, so this cannot live in the LastShotChartSource QtObject singleton.
//
// Positioned outside the window rather than hidden: a `visible: false` item is not rendered,
// so grabbing it returns nothing.
Item {
    id: renderer

    // main.qml holds this behind a Loader active only while the shot background is selected,
    // so deselecting DESTROYS this object — cleanup that must survive that lives in
    // LastShotChartSource.
    readonly property bool renderWanted: Settings.theme.backgroundSource === "shot"
                                    && LastShotChartSource.hasShot

    width: Math.round(LastShotChartSource._targetWidth)
    height: Math.round(LastShotChartSource._targetHeight)

    // Offscreen is not culled into stale grabs: dumps either side of a shot, taken offscreen,
    // match their shots. Inside the window it would render a full-size chart behind every page
    // on every frame.
    x: -width - 100
    y: 0
    visible: Settings.theme.backgroundSource === "shot"
    enabled: false

    // See the note on cacheKey in LastShotChartSource.
    property string _renderedKey: ""
    // Holds the grab result alive: its `url` is only valid while the object is.
    property var _grab: null

    // A failed grab leaves _renderedKey stale so a later key change retries, but an idle
    // machine changes nothing for hours, so retry a bounded number of times here.
    property int _grabAttempts: 0

    function _renderIfStale() {
        if (!renderWanted) return
        if (LastShotChartSource.cacheKey === _renderedKey) return
        _grabAttempts = 0
        _framesUntilGrab = 2
    }

    function _grabFailed(why) {
        if (_grabAttempts < 3) {
            _grabAttempts += 1
            _framesUntilGrab = 2
            WebDebugLogger.warn("Theme", "LastShotChartRenderer", ["Shot-chart grab failed (" + why + ") — attempt "
                         + _grabAttempts + " of 3, retrying on the next frame"].map(String).join(" "))
            return
        }
        WebDebugLogger.warn("Theme", "LastShotChartRenderer", ["Shot-chart grab failed three times (" + why + "). The "
                     + "background stays on the theme colour for this session; re-pick the "
                     + "background in Settings > Machine > Theme Mode, or restart, to retry."].map(String).join(" "))
    }

    // No cleanup branch: switching away destroys this object first. The stale-url cleanup is
    // LastShotChartSource.onShotBackgroundSelectedChanged.
    onRenderWantedChanged: if (renderWanted) _renderIfStale()

    readonly property Connections _keyWatch: Connections {
        target: LastShotChartSource
        function onCacheKeyChanged() { renderer._renderIfStale() }
        function onHasShotChanged() { renderer._renderIfStale() }
    }

    // When to grab: after frames finish, not after a delay. GraphsView's work after the data
    // lands scales with sample count — a 250ms delay cleared a 129-sample shot and not a
    // 292-sample one.
    //
    // TWO frames, because one may already have been in flight when the data changed.
    //
    // FrameAnimation, not QQuickWindow::frameSwapped: frameSwapped is emitted on the render
    // thread under the threaded render loop, and grabToImage from there captures a frame mid-
    // build. FrameAnimation ticks on the GUI thread.
    property int _framesUntilGrab: 0

    FrameAnimation {
        running: renderer._framesUntilGrab > 0
        onTriggered: {
            if (renderer._framesUntilGrab <= 0) return
            renderer._framesUntilGrab -= 1
            if (renderer._framesUntilGrab === 0)
                renderer._grabNow()
        }
    }

    function _grabNow() {
        if (!renderWanted) return
        const key = LastShotChartSource.cacheKey
        const ok = renderer.grabToImage(function(result) {
            // `result.image` is a QImage, not a QML value type — its .width is undefined, so a
            // check against it passes for a failed grab. The url is empty exactly on failure.
            if (!result || String(result.url).length === 0) {
                renderer._grabFailed("empty result")
                return
            }
            renderer._grab = result
            renderer._renderedKey = key
            renderer._grabAttempts = 0
            LastShotChartSource._renderedUrl = result.url
            // Reports what the CHART was fed, not what the source holds — and still not the
            // pixels; only an image dump is that.
            WebDebugLogger.info("Theme", "LastShotChartRenderer", ["Shot-chart grab ->", result.url,
                         "chart samples", backgroundChart.pressureData.length,
                         "maxTime", backgroundChart.maxTime,
                         "| source shot", LastShotChartSource._shotId,
                         "samples", (LastShotChartSource.shotData.pressure || []).length].map(String).join(" "))
        })
        if (!ok)
            renderer._grabFailed("grabToImage refused — no window or no size")
    }

    // The chart reloads from onPressureDataChanged via Qt.callLater, so the cache key alone
    // fires before the chart holds the new shot. A Connections ADDS a handler; declaring
    // onPressureDataChanged on the instance below would REPLACE the component's own reload.
    Connections {
        target: backgroundChart
        function onPressureDataChanged() { renderer._renderIfStale() }
    }

    HistoryShotGraph {
        id: backgroundChart

        // Inset by the app chrome so the axis scales land in the content area.
        anchors.fill: parent
        anchors.topMargin: Theme.statusBarHeight
        // Twice the bottom bar: the readouts strip sits above it, and the x-axis ticks under
        // the plot were unreadable among its labels. A heuristic about the default idle
        // layout — content is user-arrangeable, so there is no exact rect to ask for.
        anchors.bottomMargin: Theme.bottomBarHeight * 2
        anchors.leftMargin: Theme.spacingMedium
        anchors.rightMargin: Theme.spacingMedium
        enabled: false

        // The scale is what makes the chart readable; phase labels are per-shot inspection
        // annotations that clutter a full-screen background.
        showLabels: true
        showPhaseLabels: false

        // The chosen background entry decides this, not shotReview/advancedMode.
        advancedMode: Settings.theme.backgroundShotAdvanced

        // The same complete set the review page feeds it, maxTime included (without it every
        // shot drew against a 60-second axis).
        pressureData: LastShotChartSource.shotData.pressure || []
        flowData: LastShotChartSource.shotData.flow || []
        temperatureData: LastShotChartSource.shotData.temperature || []
        weightData: LastShotChartSource.shotData.weight || []
        weightFlowRateData: LastShotChartSource.shotData.weightFlowRate || []
        resistanceData: LastShotChartSource.shotData.resistance || []
        conductanceData: LastShotChartSource.shotData.conductance || []
        darcyResistanceData: LastShotChartSource.shotData.darcyResistance || []
        conductanceDerivativeData: LastShotChartSource.shotData.conductanceDerivative || []
        temperatureMixData: LastShotChartSource.shotData.temperatureMix || []
        portalSamples: LastShotChartSource.shotData.portalSamples || []
        pressureGoalData: LastShotChartSource.shotData.pressureGoal || []
        flowGoalData: LastShotChartSource.shotData.flowGoal || []
        temperatureGoalData: LastShotChartSource.shotData.temperatureGoal || []
        temperatureMixGoalData: LastShotChartSource.shotData.temperatureMixGoal || []
        phaseMarkers: LastShotChartSource.shotData.phases || []
        maxTime: LastShotChartSource.shotData.durationSec || 60
    }
}
