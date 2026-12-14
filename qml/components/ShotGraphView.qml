// The delegates below read this file's ids; Bound makes them statically resolvable. Each
// declares every injected role it uses required, so Bound cannot break role injection.
pragma ComponentBehavior: Bound

import QtQuick
import QtGraphs
import "GraphUtils.js" as GraphUtils

// GraphsView's scene graph paints over its direct QQuickItem children, so the overlays
// (FastLineRenderer traces, marker labels, right-axis labels) are its siblings. Goal
// curves and phase-marker lines are native series inside it.
Item {
    id: chart

    required property ShotGraphData graphData
    required property ShotGraphOptions graphOptions
    required property ShotGraphStyle graphStyle
    required property real portalLabelWidth
    property Component portalOverlayComponent: null
    property bool accessibilityEnabled: false
    property var lastAnnouncedItem: null

    // Alias so a host-owned optional portal overlay can reach this GraphsView.
    readonly property alias graphsViewRef: graphsView
    readonly property alias timeAxisRef: timeAxis
    readonly property alias pressureAxisRef: pressureAxis
    readonly property alias temperatureAxisRef: tempRange
    readonly property alias flowAxisRef: flowRange
    readonly property alias weightAxisRef: weightRange

    // The plot rect in THIS item's coordinates, for the sibling overlays. graphsView.plotArea
    // is in the view's own coordinates, which sit below a top margin.
    readonly property rect plotArea: Qt.rect(graphsView.x + graphsView.plotArea.x,
                                             graphsView.y + graphsView.plotArea.y,
                                             graphsView.plotArea.width,
                                             graphsView.plotArea.height)

    readonly property bool advancedMode: chart.graphOptions.advancedMode

    // Right axis: "weight", "temperature" or "flow".
    property string rightAxisMode: chart.graphOptions.rightAxisMode
    function toggleRightAxis() { chart.rightAxisTapped() }

    // 1, 2 or 3, applied alike to flow, weight flow and the flow goal: their divergence is
    // what this graph shows, so scaling one alone would fake it.
    property int flowMultiplier: chart.graphOptions.flowMultiplier

    // timeAxis.max is set imperatively by recalcMax() to avoid the binding loop
    // max → relayout → plotArea → cachedPlotWidth → recalcMax.
    property double minTime: 5.0
    property double paddingPixels: chart.graphStyle.scaled(5)
    property double cachedPlotWidth: 1
    property double _lastAxisMax: 5.0

    // Ticks readable from a 5 s warm-up through a 60 s+ pour.
    function recalcMax() {
        // No snap-to-tick, so live data always reaches the right edge.
        var raw = GraphUtils.paddedAxisEnd(chart.graphData.rawTime, cachedPlotWidth, paddingPixels)
        var newMax = Math.max(minTime, raw)
        var step = GraphUtils.niceTimeAxisStep(newMax)
        if (newMax !== _lastAxisMax || timeAxis.tickInterval !== step) {
            _lastAxisMax = newMax
            timeAxis.max = newMax
            timeAxis.tickInterval = step
        }
    }

    Connections {
        target: chart.graphData
        function onRawTimeChanged() { chart.recalcMax() }
    }

    // Read once per change: the pump-mode bars each look up their neighbour, and every read
    // of graphData.phaseMarkers rebuilds the list in C++.
    readonly property var _phaseMarkers: chart.graphData.phaseMarkers

    signal fastSeriesReady(FastLineRenderer pressure, FastLineRenderer flow,
                           FastLineRenderer temperature, FastLineRenderer weight,
                           FastLineRenderer weightFlow, FastLineRenderer resistance,
                           FastLineRenderer conductance, FastLineRenderer darcyResistance,
                           FastLineRenderer temperatureMix)
    signal rightAxisTapped()
    signal accessibilityAnnouncementRequested(string announcement)
    signal accessibilityExplorationRequested(string announcement, var item)
    signal accessibilityExplorationCleared(var item)

    // Vertical lines for the markers labelled `label` ("" = every frame transition), as one
    // series' points with a NaN between lines.
    function _markerLines(label: string): var {
        var pts = []
        for (const m of chart._phaseMarkers) {
            const edge = m.label === "Start" || m.label === "End"
            if (label ? m.label !== label : edge) continue
            if (pts.length) pts.push(Qt.point(NaN, NaN))
            pts.push(Qt.point(m.time, 0), Qt.point(m.time, 12))
        }
        return pts
    }

    Component.onCompleted: {
        chart.fastSeriesReady(
            traceLayer.pressureRenderer, traceLayer.flowRenderer, traceLayer.temperatureRenderer,
            traceLayer.weightRenderer, traceLayer.weightFlowRenderer, traceLayer.resistanceRenderer,
            traceLayer.conductanceRenderer, traceLayer.darcyResistanceRenderer,
            traceLayer.temperatureMixRenderer
        )
        recalcMax()
    }

    GraphsView {
        id: graphsView
        anchors.fill: parent
        // Room for the manual right-axis labels and the legend; Qt Graphs reserves no
        // right margin.
        anchors.rightMargin: chart.graphStyle.scaled(55) + chart.portalLabelWidth
        anchors.topMargin: chart.graphStyle.scaled(10)
        theme: GraphsTheme {
            colorScheme: chart.graphStyle.darkMode ? GraphsTheme.ColorScheme.Dark
                                                   : GraphsTheme.ColorScheme.Light
            backgroundColor: "transparent"
            plotAreaBackgroundColor: Qt.darker(chart.graphStyle.surfaceColor, 1.6)
            grid.mainColor: Qt.rgba(1, 1, 1, 0.35)
            grid.subColor: Qt.rgba(1, 1, 1, 0.18)
            grid.mainWidth: 1
            grid.subWidth: 1
            axisX.mainColor: Qt.rgba(1, 1, 1, 0.85)
            axisY.mainColor: Qt.rgba(1, 1, 1, 0.85)
            axisX.mainWidth: 1
            axisY.mainWidth: 1
            axisX.subWidth: 0
            axisY.subWidth: 0
            labelTextColor: chart.graphStyle.textSecondaryColor
            axisXLabelFont: chart.graphStyle.captionFont
            axisYLabelFont: chart.graphStyle.captionFont
        }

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
            titleText: chart.graphStyle.timeAxisTitle
        }

        // Labels at 0, 3, 6, 9, 12.
        ValueAxis {
            id: pressureAxis
            min: 0
            max: 12
            tickInterval: 3
            subTickCount: 0
            labelFormat: "%.0f"
            // At 2x/3x the flow traces map through a shrunken range, so the axis reads true
            // for pressure alone; the title is the only sign of that in a bug-report screenshot.
            titleText: chart.flowMultiplier === 1 ? "bar / mL·g/s" : "bar"
        }

        // === DASHED GOAL CURVES AND MARKER LINES ===
        // As few series as possible: any series change re-renders every series, and goals
        // change each sample. A hidden series gets no points, so it triggers nothing.

        // Each goal is one series; its segments are separated by a NaN point.
        LineSeries {
            id: pressureGoalSeries
            values: pressureGoalSeries.visible ? chart.graphData.pressureGoalPoints : []
            color: chart.graphStyle.pressureGoalColor
            width: chart.graphStyle.scaled(2)
            strokeStyle: LineSeries.StrokeStyle.DashLine
            dashPattern: [4, 4]
            visible: chart.graphOptions.showPressure
        }

        LineSeries {
            id: flowGoalSeries
            // Same multiplier as the flow trace it targets.
            axisY: flowRange
            values: flowGoalSeries.visible ? chart.graphData.flowGoalPoints : []
            color: chart.graphStyle.flowGoalColor
            width: chart.graphStyle.scaled(2)
            strokeStyle: LineSeries.StrokeStyle.DashLine
            dashPattern: [4, 4]
            visible: chart.graphOptions.showFlow
        }

        LineSeries {
            id: temperatureGoalSeries
            axisY: tempRange
            values: temperatureGoalSeries.visible ? chart.graphData.temperatureGoalPoints : []
            color: chart.graphStyle.temperatureGoalColor
            width: chart.graphStyle.scaled(2)
            strokeStyle: LineSeries.StrokeStyle.DashLine
            dashPattern: [4, 4]
            visible: chart.graphOptions.showTemperature
        }

        // Mix temperature goal (SetMixTemp) — advanced, reads against the Mix temp line.
        LineSeries {
            id: mixGoalSeries
            axisY: tempRange
            values: mixGoalSeries.visible ? chart.graphData.temperatureMixGoalPoints : []
            color: chart.graphStyle.temperatureMixGoalColor
            width: chart.graphStyle.scaled(2)
            strokeStyle: LineSeries.StrokeStyle.DashLine
            dashPattern: [4, 4]
            visible: chart.graphOptions.showTemperatureMixGoal && chart.advancedMode
        }

        // Phase markers: Start and End dash-dot, frame transitions dotted.
        LineSeries {
            values: chart._markerLines("Start")
            color: chart.graphStyle.accentColor
            width: chart.graphStyle.scaled(2)
            strokeStyle: LineSeries.StrokeStyle.DashLine
            dashPattern: [4, 2, 1, 2]
        }

        LineSeries {
            values: chart._markerLines("End")
            color: chart.graphStyle.stopMarkerColor
            width: chart.graphStyle.scaled(2)
            strokeStyle: LineSeries.StrokeStyle.DashLine
            dashPattern: [4, 2, 1, 2]
        }

        LineSeries {
            values: chart._markerLines("")
            color: chart.graphStyle.frameMarkerColor
            width: chart.graphStyle.scaled(1)
            strokeStyle: LineSeries.StrokeStyle.DashLine
            dashPattern: [1, 3]
        }
    }

    Loader {
        id: portalOverlay
        anchors.fill: parent
        sourceComponent: chart.portalOverlayComponent
    }

    // === HIDDEN RIGHT-AXIS RANGES ===
    // Native series map through these (a per-series axisY exists since Qt 6.10),
    // FastLineRenderer reads their min/max, GraphRightAxisLabels draws the labels. A hidden
    // axis reserves no plot space (axisrenderer.cpp:1082).
    ValueAxis {
        id: tempRange
        visible: false
        min: 40
        max: 100
    }

    // Flow-family mapping: at 3x the traces map 0-4 mL/s across the plot while the left
    // axis reads 0-12 bar. The right-axis labels read this object too, so they cannot drift.
    ValueAxis {
        id: flowRange
        visible: false
        min: pressureAxis.min
        max: pressureAxis.max / chart.flowMultiplier
    }

    ValueAxis {
        id: weightRange
        visible: false
        min: 0
        // Live shots may bump SAW past the profile target (#792 +10g button). A target of 0
        // means SAW disabled, hence > 0 rather than `||`.
        max: Math.max(10, Math.max(
            chart.graphData.profileTargetWeight > 0 ? chart.graphData.profileTargetWeight : 0,
            chart.graphData.machineTargetWeight > 0 ? chart.graphData.machineTargetWeight : 0,
            36) * 1.1)
    }

    // Also compiled by the browser feasibility target, so native callers supply the
    // singleton-derived values and register samples through fastSeriesReady.
    FastLineTraceLayer {
        id: traceLayer
        x: 0; y: 0
        width: chart.width; height: chart.height
        plotX: chart.plotArea.x; plotY: chart.plotArea.y
        plotWidth: chart.plotArea.width; plotHeight: chart.plotArea.height
        minX: timeAxis.min; maxX: timeAxis.max
        pressureMin: pressureAxis.min; pressureMax: pressureAxis.max
        temperatureMin: tempRange.min; temperatureMax: tempRange.max
        weightMin: weightRange.min; weightMax: weightRange.max
        flowMin: pressureAxis.min; flowMax: pressureAxis.max / chart.flowMultiplier
        pressureColor: chart.graphStyle.pressureColor
        flowColor: chart.graphStyle.flowColor
        temperatureColor: chart.graphStyle.temperatureColor
        weightColor: chart.graphStyle.weightColor
        weightFlowColor: chart.graphStyle.weightFlowColor
        resistanceColor: chart.graphStyle.resistanceColor
        conductanceColor: chart.graphStyle.conductanceColor
        darcyResistanceColor: chart.graphStyle.darcyResistanceColor
        temperatureMixColor: chart.graphStyle.temperatureMixColor
        thickLineWidth: chart.graphStyle.scaled(3)
        thinLineWidth: chart.graphStyle.scaled(2)
        showPressure: chart.graphOptions.showPressure
        showFlow: chart.graphOptions.showFlow
        showTemperature: chart.graphOptions.showTemperature
        showWeight: chart.graphOptions.showWeight
        showWeightFlow: chart.graphOptions.showWeightFlow
        showResistance: chart.graphOptions.showResistance
        showConductance: chart.graphOptions.showConductance
        showDarcyResistance: chart.graphOptions.showDarcyResistance
        showTemperatureMix: chart.graphOptions.showTemperatureMix
        advancedMode: chart.advancedMode
    }

    Repeater {
        id: markerLabels
        model: chart._phaseMarkers

        delegate: Item {
            id: markerDelegate
            required property int index
            required property var modelData
            property double markerTime: modelData.time
            property string markerLabel: modelData.label
            property bool isStart: modelData.label === "Start"
            property bool isEnd: modelData.label === "End"

            x: chart.plotArea.x + (markerTime / timeAxis.max) * chart.plotArea.width
            y: chart.plotArea.y
            height: chart.plotArea.height
            visible: markerTime <= timeAxis.max && markerTime >= 0

            Text {
                id: markerText
                textFormat: Text.PlainText
                text: (markerDelegate.isStart || markerDelegate.isEnd)
                      ? markerDelegate.markerLabel
                      : markerDelegate.markerLabel + (markerDelegate.modelData.transitionSuffix || "")
                font.pixelSize: chart.graphStyle.scaled(18)
                font.bold: markerDelegate.isStart || markerDelegate.isEnd
                color: markerDelegate.isStart ? chart.graphStyle.accentColor : (markerDelegate.isEnd ? chart.graphStyle.stopMarkerColor : Qt.rgba(1, 1, 1, 0.8))
                rotation: -90
                transformOrigin: Item.TopLeft
                x: chart.graphStyle.scaled(4)
                y: chart.graphStyle.scaled(8) + width
                Accessible.ignored: true

                Rectangle {
                    z: -1
                    anchors.fill: parent
                    anchors.margins: chart.graphStyle.scaled(-2)
                    color: Qt.darker(chart.graphStyle.surfaceColor, 1.5)
                    radius: chart.graphStyle.scaled(2)
                }
            }

            GraphEndMarkerArea {
                visible: markerDelegate.isEnd
                x: markerText.x - chart.graphStyle.scaled(10)
                y: markerText.y - markerText.width - chart.graphStyle.scaled(10)
                width: markerText.height + chart.graphStyle.scaled(20)
                height: markerText.width + chart.graphStyle.scaled(20)

                accessibleName: {
                    var stopWeight = chart.graphData.weightAtStop.toFixed(1)
                    var finalWeight = chart.graphData.finalWeight.toFixed(1)
                    var diff = (chart.graphData.finalWeight - chart.graphData.weightAtStop).toFixed(1)
                    return "End marker. Weight at stop: " + stopWeight + " grams. " +
                           "Final settled weight: " + finalWeight + " grams. " +
                           "Drip amount: " + diff + " grams."
                }
                accessibilityItem: markerDelegate
                accessibilityEnabled: chart.accessibilityEnabled
                previouslyAnnounced: chart.lastAnnouncedItem === markerDelegate

                onAccessibleClicked: chart.accessibilityAnnouncementRequested(accessibleName)
                onExplorationRequested: function(announcement, item) {
                    chart.accessibilityExplorationRequested(announcement, item)
                }
                onExplorationCleared: function(item) {
                    chart.accessibilityExplorationCleared(item)
                }
            }
        }
    }

    Repeater {
        id: pumpModeIndicators
        model: chart._phaseMarkers

        delegate: Rectangle {
            required property int index
            required property var modelData
            property double markerTime: modelData.time
            property bool isFlowMode: modelData.isFlowMode || false
            property double nextTime: {
                var markers = chart._phaseMarkers
                if (index < markers.length - 1) {
                    return markers[index + 1].time
                }
                return Math.min(chart.graphData.rawTime, timeAxis.max)
            }

            x: chart.plotArea.x + (markerTime / timeAxis.max) * chart.plotArea.width
            y: chart.plotArea.y + chart.plotArea.height - chart.graphStyle.scaled(4)
            width: Math.max(0, ((nextTime - markerTime) / timeAxis.max) * chart.plotArea.width)
            height: chart.graphStyle.scaled(4)
            color: isFlowMode ? chart.graphStyle.flowColor : chart.graphStyle.pressureColor
            opacity: 0.8
            visible: markerTime <= timeAxis.max && modelData.label !== "Start"
        }
    }

    // Shared with the history graph; GraphRightAxisLabels says why it is hand-drawn.
    GraphRightAxisLabelsView {
        style: chart.graphStyle
        x: chart.plotArea.x + chart.plotArea.width + chart.graphStyle.scaled(4)
        y: chart.plotArea.y
        width: chart.width - x
        height: chart.plotArea.height

        mode: chart.rightAxisMode
        weightMin: weightRange.min
        weightMax: weightRange.max
        tempMin: tempRange.min
        tempMax: tempRange.max
        flowMin: flowRange.min
        flowMax: flowRange.max
        onTapped: chart.toggleRightAxis()
    }
}
