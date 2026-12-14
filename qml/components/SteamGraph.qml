// The delegate reads `chart` and `rightAxisLabels`; it declares its one role, `index`,
// required, so Bound cannot break role injection.
pragma ComponentBehavior: Bound

import QtQuick
import QtGraphs
import Decenza

// GraphsView paints over children that are not its series or axes, so the
// FastLineRenderer overlays are its siblings.
Item {
    id: chart

    // Persisted, so native and paired-browser bindings stay in sync.
    property bool showPressure: SteamService.state.showSteamPressure
    property bool showFlow: SteamService.state.showSteamFlow
    property bool showTemperature: SteamService.state.showSteamTemperature

    // Temperature is a FastLineRenderer, not a series, so no axis carries this range: it
    // maps against these scalars and its labels are drawn on the right margin.
    property real tempMin: 100
    property real tempMax: 180

    // Auto-expanding time axis, as in ShotGraphView
    property double minTime: 5.0
    property double paddingPixels: Theme.scaled(5)
    property double cachedPlotWidth: 1
    property double _lastAxisMax: 5.0
    property bool _recalcInProgress: false  // Re-entry guard: axis changes trigger plotArea updates

    // The plot rect in THIS item's coordinates, for the sibling overlays. graphsView.plotArea
    // is in the view's own coordinates, which sit below a top margin.
    readonly property rect plotArea: Qt.rect(graphsView.x + graphsView.plotArea.x,
                                             graphsView.y + graphsView.plotArea.y,
                                             graphsView.plotArea.width,
                                             graphsView.plotArea.height)

    Component.onCompleted: {
        SteamService.graph.registerFastSeries(pressureRenderer, flowRenderer, temperatureRenderer)
        recalcMax()
    }

    // Ticks readable from a 5 s warm-up through a 60 s+ steam session.
    function _niceTimeAxisStep(span) {
        if (span <= 5)  return 1
        if (span <= 10) return 2
        if (span <= 30) return 5
        return 10
    }

    function recalcMax() {
        if (_recalcInProgress) return
        _recalcInProgress = true
        // No snap-to-tick, so live data reaches the right edge.
        var raw = SteamService.graph.rawTime * cachedPlotWidth / Math.max(1, cachedPlotWidth - paddingPixels)
        var newMax = Math.max(minTime, raw)
        var step = _niceTimeAxisStep(newMax)
        if (newMax !== _lastAxisMax || timeAxis.tickInterval !== step) {
            _lastAxisMax = newMax
            timeAxis.max = newMax
            timeAxis.tickInterval = step
        }
        _recalcInProgress = false
    }

    Connections {
        target: SteamService.graph
        function onRawTimeChanged() { chart.recalcMax() }
    }

    GraphsView {
        id: graphsView
        anchors.fill: parent
        // Room for the manual temperature labels; Qt Graphs reserves no right margin.
        anchors.rightMargin: Theme.scaled(55)
        anchors.topMargin: Theme.scaled(10)
        theme: DecenzaGraphsTheme {}

        axisX: timeAxis
        axisY: pressureAxis

        onPlotAreaChanged: {
            var w = Math.max(1, graphsView.plotArea.width)
            if (Math.abs(w - chart.cachedPlotWidth) > 1) {
                chart.cachedPlotWidth = w
                chart.recalcMax()
            }
        }

        ValueAxis {
            id: timeAxis
            min: 0
            max: chart.minTime
            tickInterval: 10
            subTickCount: 0
            labelFormat: "%.0f"
            // On the axis, not an overlay: Qt Graphs reserves layout space for axis titles
            // (axisrenderer.cpp:662-698); the overlay from PR Kulitorum/Decenza#1146 sat on the plot.
            titleText: TranslationManager.translate("graph.axis.time", "Time (s)")
        }

        // Steam pressure is typically 0–4 bar. Labels at 0, 2, 4, 6.
        ValueAxis {
            id: pressureAxis
            min: 0
            max: 6
            tickInterval: 2
            subTickCount: 0
            labelFormat: "%.0f"
            titleText: "bar / mL/s"
        }

        // Flow goal
        LineSeries {
            values: SteamService.graph.flowGoalPoints
            color: Theme.flowGoalColor
            width: Theme.scaled(2)
            strokeStyle: LineSeries.StrokeStyle.DashLine
            dashPattern: [4, 4]
            visible: chart.showFlow
        }
    }

    // === LIVE DATA — FastLineRenderer (pre-allocated VBO) ===

    FastLineRenderer {
        id: pressureRenderer
        x: chart.plotArea.x; y: chart.plotArea.y
        width: chart.plotArea.width; height: chart.plotArea.height
        color: Theme.pressureColor
        lineWidth: Theme.scaled(3)
        minX: timeAxis.min; maxX: timeAxis.max
        minY: pressureAxis.min; maxY: pressureAxis.max
        visible: chart.showPressure
    }

    FastLineRenderer {
        id: flowRenderer
        x: chart.plotArea.x; y: chart.plotArea.y
        width: chart.plotArea.width; height: chart.plotArea.height
        color: Theme.flowColor
        lineWidth: Theme.scaled(3)
        minX: timeAxis.min; maxX: timeAxis.max
        minY: pressureAxis.min; maxY: pressureAxis.max
        visible: chart.showFlow
    }

    FastLineRenderer {
        id: temperatureRenderer
        x: chart.plotArea.x; y: chart.plotArea.y
        width: chart.plotArea.width; height: chart.plotArea.height
        color: Theme.temperatureColor
        lineWidth: Theme.scaled(3)
        minX: timeAxis.min; maxX: timeAxis.max
        minY: chart.tempMin; maxY: chart.tempMax
        visible: chart.showTemperature
    }

    Item {
        id: rightAxisLabels
        x: chart.plotArea.x + chart.plotArea.width + Theme.scaled(4)
        y: chart.plotArea.y
        width: chart.width - x
        height: chart.plotArea.height

        Accessible.role: Accessible.StaticText
        Accessible.name: TranslationManager.translate("steamGraph.rightAxis", "Temperature axis")
        Accessible.ignored: true

        Repeater {
            model: 5
            Text {
                required property int index
                property real value: chart.tempMax - index * (chart.tempMax - chart.tempMin) / 4
                text: Theme.cToDisplay(value).toFixed(0)
                x: 0
                y: index / 4 * rightAxisLabels.height - height / 2
                font: Theme.captionFont
                color: Theme.temperatureColor
                Accessible.ignored: true
            }
        }

        Text {
            text: Theme.tempUnitSuffix()
            font: Theme.captionFont
            color: Theme.temperatureColor
            rotation: 90
            transformOrigin: Item.Center
            x: Theme.scaled(24)
            y: rightAxisLabels.height / 2 - height / 2
            Accessible.ignored: true
        }
    }

    // === TAPPABLE LEGEND ===

    CustomLegend {
        id: legend
        x: chart.plotArea.x
        y: chart.plotArea.y + Theme.scaled(4)
        // Bounded to the plot width so it wraps rather than overflows.
        width: Math.min(implicitWidth, chart.plotArea.width)

        entries: [
            { label: TranslationManager.translate("steamGraph.legend.pressure", "Pressure"), color: Theme.pressureColor, active: chart.showPressure },
            { label: TranslationManager.translate("steamGraph.legend.flow", "Flow"), color: Theme.flowColor, active: chart.showFlow },
            { label: TranslationManager.translate("steamGraph.legend.temperature", "Temperature"), color: Theme.temperatureColor, active: chart.showTemperature }
        ]

        onEntryToggled: (index, nowActive) => {
            if (index === 0)
                SteamService.request("set-steam-graph-trace",
                                     { trace: "pressure", enabled: nowActive,
                                       expectedEnabled: chart.showPressure },
                                     SteamService.state.controlContextId)
            else if (index === 1)
                SteamService.request("set-steam-graph-trace",
                                     { trace: "flow", enabled: nowActive,
                                       expectedEnabled: chart.showFlow },
                                     SteamService.state.controlContextId)
            else if (index === 2)
                SteamService.request("set-steam-graph-trace",
                                     { trace: "temperature", enabled: nowActive,
                                       expectedEnabled: chart.showTemperature },
                                     SteamService.state.controlContextId)
        }
    }
}
