// The Repeater delegates read this file's ids; both declare their roles required.
pragma ComponentBehavior: Bound

import QtQuick
import QtGraphs
import Decenza
import "GraphUtils.js" as GraphUtils

// Profile editor preview. The outer Item holds the frame overlays and legend as
// siblings of the GraphsView: children of it would be swallowed by its paint.
Item {
    id: chart
    Accessible.role: Accessible.Graphic
    Accessible.name: TranslationManager.translate("profileGraph.accessibleName", "Profile graph")

    // For parent pages that hit-test against the plot.
    readonly property rect plotArea: graphsView.plotArea

    property var frames: []
    property int selectedFrameIndex: -1
    property double targetWeight: 0
    property double targetVolume: 0

    // Call when frame properties change in place.
    function refresh() {
        recomputeFrameDurations()
        updateCurves()
        var savedFrames = frames
        frameRepeater.model = []
        frameRepeater.model = savedFrames
    }

    // Normalized preinfusion absorption shape, from de1app D-Flow demo_graph
    // empirical data; scaled to each pressure-pump preinfusion frame.
    readonly property var simTimeFrac: [0, 0.066, 0.135, 0.201, 0.267, 0.333, 0.402, 0.469, 0.535, 0.600, 1.0]
    readonly property var simFlowFrac: [0, 0.675, 0.916, 1.000, 0.988, 0.723, 0.349, 0.157, 0.072, 0.048, 0.036]
    readonly property var simPresFrac: [0, 0,     0,     0,     0.700, 0.930, 1.000, 1.000, 1.000, 1.000, 1.000]

    // A plain property, not a binding: a var-array binding can fail to
    // re-evaluate on frames assignment.
    property var frameDurations: []

    function recomputeFrameDurations() {
        var durations = []
        for (let i = 0; i < frames.length; i++) {
            durations.push(estimateFrameDuration(frames[i], i))
        }
        frameDurations = durations
    }

    function estimateFrameDuration(frame, index) {
        var secs = frame.seconds || 0
        if (secs <= 0) return 0
        var pump = frame.pump || "pressure"

        // Preinfusion: up to 15 s regardless of exit conditions, as de1app's
        // demo_graph shows the idealized curve.
        if (index === 0 && secs > 2) {
            return Math.min(secs, 15)
        }

        if (frame.exit_if) {
            if (pump === "flow" && secs > 8) return 8
            if (secs > 15) return 15
        }

        if (secs >= 60 && pump === "flow") {
            let flowRate = frame.flow || 0
            if (flowRate > 0) {
                let target = targetWeight > 0 ? targetWeight : targetVolume
                if (target > 0) {
                    return Math.min(secs, Math.max(target / flowRate + 3, 10))
                }
            }
            return Math.min(secs, 60)
        }

        return secs
    }

    property double totalDuration: {
        var total = 0
        for (let i = 0; i < frameDurations.length; i++) {
            total += frameDurations[i]
        }
        return Math.max(total, 5)
    }

    signal frameSelected(int index)
    signal frameDoubleClicked(int index)

    GraphsView {
        id: graphsView
        anchors.fill: parent
        anchors.bottomMargin: legendRow.height + Theme.scaled(6)
        // Room for the hand-drawn temperature labels.
        anchors.rightMargin: Theme.scaled(28)
        // Qt's margins are a fixed 20 px (qgraphsview_p.h:334-335), which flattens the plot in a
        // small window. The top one clears half of the highest axis label.
        marginTop: Theme.scaled(8)
        marginBottom: 0
        theme: DecenzaGraphsTheme { graphStyle: Theme }

        axisX: timeAxis
        axisY: pressureAxis

        ValueAxis {
            id: timeAxis
            min: 0
            max: chart.totalDuration * 1.1
            tickInterval: Math.max(5, Math.ceil(chart.totalDuration / 5))
            subTickCount: 0
            labelFormat: "%.0f"
        }

        // Pressure/Flow axis (left Y)
        ValueAxis {
            id: pressureAxis
            min: 0
            max: 12
            tickInterval: 3
            subTickCount: 0
            labelFormat: "%.0f"
        }

        LineSeries {
            id: pressureSeries0
            color: Theme.pressureGoalColor
            width: Theme.graphLineWidth * 3
        }

        LineSeries {
            id: flowSeries0
            color: Theme.flowGoalColor
            width: Theme.graphLineWidth * 3
        }

        LineSeries {
            id: temperatureSeries0
            axisY: tempAxis
            color: Theme.temperatureGoalColor
            width: Theme.graphLineWidth * 2
        }
    }

    // Hidden axes reserve no plot space (axisrenderer.cpp:1117/1144, 6.12.1).
    ValueAxis {
        id: tempAxis
        visible: false
        min: 80
        max: 100
    }

    // Right-axis temperature labels. The scale stays Celsius; only the text
    // converts to the display unit.
    Item {
        id: rightAxisLabels
        x: graphsView.plotArea.x + graphsView.plotArea.width + Theme.scaled(2)
        y: graphsView.plotArea.y
        width: chart.width - x
        height: graphsView.plotArea.height

        Repeater {
            model: 5
            Text {
                required property int index
                property real value: tempAxis.max - index * (tempAxis.max - tempAxis.min) / 4
                text: Theme.cToDisplay(value).toFixed(0)
                x: 0
                y: index / 4 * rightAxisLabels.height - height / 2
                font: Theme.captionFont
                color: Theme.temperatureColor
                Accessible.ignored: true
            }
        }
    }

    Item {
        id: frameOverlays
        anchors.fill: parent

        Repeater {
            id: frameRepeater
            model: chart.frames

            delegate: Item {
                id: frameDelegate

                required property int index
                required property var modelData
                property var frame: modelData

                Accessible.role: Accessible.ListItem
                Accessible.name: (frame ? (frame.name || ("Frame " + (index + 1))) : "") +
                                 (index === chart.selectedFrameIndex ? ", selected" : "")
                Accessible.focusable: true
                Accessible.onPressAction: bgMouseArea.clicked(null)
                property double frameStart: {
                    var start = 0
                    for (let i = 0; i < index; i++) {
                        start += (chart.frameDurations[i] || 0)
                    }
                    return start
                }
                property double frameDuration: chart.frameDurations[index] || 0

                x: graphsView.plotArea.x + (frameStart / (chart.totalDuration * 1.1)) * graphsView.plotArea.width
                y: graphsView.plotArea.y
                width: (frameDuration / (chart.totalDuration * 1.1)) * graphsView.plotArea.width
                height: graphsView.plotArea.height

                Rectangle {
                    anchors.fill: parent
                    color: {
                        if (frameDelegate.index === chart.selectedFrameIndex) {
                            return Qt.rgba(Theme.accentColor.r, Theme.accentColor.g, Theme.accentColor.b, 0.3)
                        }
                        const opacity = frameDelegate.index % 2 === 0 ? 0.05 : 0.02
                        return GraphUtils.plotLine(Theme, opacity, opacity)
                    }
                    border.width: frameDelegate.index === chart.selectedFrameIndex ? Theme.scaled(2) : Theme.scaled(1)
                    border.color: frameDelegate.index === chart.selectedFrameIndex ?
                        Theme.accentColor : GraphUtils.plotLine(Theme, 0.2, 0.2)
                }

                Item {
                    id: labelContainer
                    property real visualWidth: labelText.implicitHeight + Theme.scaled(8)
                    property real visualHeight: labelText.implicitWidth + Theme.scaled(8)

                    x: parent.width / 2 - visualWidth / 2
                    y: Theme.scaled(4)
                    width: visualWidth
                    height: visualHeight

                    Text {
                        id: labelText
                        anchors.centerIn: parent
                        text: frameDelegate.frame ? (frameDelegate.frame.name || ("Frame " + (frameDelegate.index + 1))) : ""
                        color: Theme.textColor
                        font.pixelSize: Theme.scaled(14)
                        font.bold: frameDelegate.index === chart.selectedFrameIndex
                        rotation: -90
                        transformOrigin: Item.Center
                        opacity: 0.9
                        Accessible.ignored: true
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        Accessible.ignored: true
                        onClicked: {
                            chart.selectedFrameIndex = frameDelegate.index
                            chart.frameSelected(frameDelegate.index)
                        }
                        onDoubleClicked: {
                            chart.frameDoubleClicked(frameDelegate.index)
                        }
                    }
                }

                MouseArea {
                    id: bgMouseArea
                    anchors.fill: parent
                    z: -1
                    Accessible.ignored: true
                    onClicked: {
                        chart.selectedFrameIndex = frameDelegate.index
                        chart.frameSelected(frameDelegate.index)
                    }
                    onDoubleClicked: {
                        chart.frameDoubleClicked(frameDelegate.index)
                    }
                }
            }
        }
    }

    function updateCurves() {
        pressureSeries0.clear()
        flowSeries0.clear()
        var tempPts = []

        if (frames.length === 0) {
            temperatureSeries0.clear()
            return
        }

        var time = 0
        var currentPressure = 0
        var currentFlow = 0
        var hadPreinfusion = false
        var residualFlow = 0.3       // flow after preinfusion saturation

        pressureSeries0.append(0, 0)
        flowSeries0.append(0, 0)

        for (let i = 0; i < frames.length; i++) {
            let frame = frames[i]
            let duration = frameDurations[i] || 0
            let startTime = time
            let endTime = time + duration
            let isSmooth = frame.transition === "smooth"
            let pump = frame.pump || "pressure"
            let temp = frame.temperature || 93

            if (duration <= 0) {
                time = endTime
                continue
            }

            // Flow-pump preinfusion: flow holds at target, pressure builds to the exit.
            if (pump === "flow" && !hadPreinfusion && i === 0 && frame.exit_if && duration >= 2) {
                hadPreinfusion = true
                let piFlow = frame.flow || 4.0
                let piExitP = frame.exit_pressure_over || 4.0

                for (let jp = i + 1; jp < frames.length; jp++) {
                    if ((frames[jp].pump || "pressure") === "flow" && (frames[jp].flow || 0) > 0) {
                        residualFlow = frames[jp].flow
                        break
                    }
                }

                let piSteps = Math.min(10, Math.max(4, Math.round(duration)))
                for (let kp = 0; kp <= piSteps; kp++) {
                    let fracPI = kp / piSteps
                    let tPI = startTime + fracPI * duration
                    let flowFracPI = Math.min(1.0, fracPI * 3)
                    let flowPI = piFlow * flowFracPI
                    let pEase = fracPI * fracPI * (3 - 2 * fracPI)
                    let pressPI = pEase * piExitP
                    pressureSeries0.append(tPI, pressPI)
                    flowSeries0.append(tPI, flowPI)
                    tempPts.push({ x: tPI, y: temp })
                }
                currentPressure = piExitP
                currentFlow = piFlow
                time = endTime
                continue
            }

            if (pump === "pressure") {
                let targetP = frame.pressure || 0

                if (!hadPreinfusion && duration >= 2) {
                    hadPreinfusion = true
                    let peakFlow = Math.min(frame.flow || 8.0, 8.5)

                    for (let j = i + 1; j < frames.length; j++) {
                        if ((frames[j].pump || "pressure") === "flow" && (frames[j].flow || 0) > 0) {
                            residualFlow = frames[j].flow
                            break
                        }
                    }

                    for (let k = 0; k < simTimeFrac.length; k++) {
                        let t = startTime + simTimeFrac[k] * duration
                        let p = simPresFrac[k] * targetP
                        let rawFlow = simFlowFrac[k] * peakFlow
                        let f = Math.max(rawFlow, residualFlow * simPresFrac[k])
                        pressureSeries0.append(t, p)
                        flowSeries0.append(t, f)
                        tempPts.push({ x: t, y: temp })
                    }
                    currentPressure = targetP
                    currentFlow = residualFlow
                } else {
                    let startP = (isSmooth && currentPressure > 0) ? currentPressure : targetP

                    if (isSmooth && Math.abs(startP - targetP) > 0.5 && duration >= 2) {
                        let steps = Math.min(8, Math.max(3, Math.round(duration / 2)))
                        for (let s = 0; s <= steps; s++) {
                            let frac = s / steps
                            let tPt = startTime + frac * duration
                            let ease = frac * frac * (3 - 2 * frac)
                            let pPt = startP + ease * (targetP - startP)
                            let flowPt = residualFlow + (pPt / Math.max(1, targetP)) * residualFlow * 0.5
                            pressureSeries0.append(tPt, pPt)
                            flowSeries0.append(tPt, flowPt)
                            tempPts.push({ x: tPt, y: temp })
                        }
                    } else {
                        pressureSeries0.append(startTime, startP)
                        pressureSeries0.append(endTime, targetP)
                        flowSeries0.append(startTime, residualFlow)
                        flowSeries0.append(endTime, residualFlow)
                        tempPts.push({ x: startTime, y: temp })
                        tempPts.push({ x: endTime, y: temp })
                    }
                    currentPressure = targetP
                    currentFlow = residualFlow
                }

            } else if (pump === "flow") {
                let targetFlow = frame.flow || 0
                let limiter = frame.max_flow_or_pressure || 0

                // flow=0 with smooth continues the previous rate (A-Flow)
                let effectiveFlow = targetFlow
                if (targetFlow <= 0 && isSmooth) {
                    effectiveFlow = currentFlow > 0 ? currentFlow : 0
                }

                let flowPressure = limiter > 0 ? limiter : (currentPressure > 0 ? currentPressure * 0.7 : 0)

                if (isSmooth && duration >= 2) {
                    let steps2 = Math.min(8, Math.max(3, Math.round(duration / 2)))
                    for (let s2 = 0; s2 <= steps2; s2++) {
                        let frac2 = s2 / steps2
                        let tPt2 = startTime + frac2 * duration
                        let ease2 = frac2 * frac2 * (3 - 2 * frac2)
                        pressureSeries0.append(tPt2, currentPressure + ease2 * (flowPressure - currentPressure))
                        flowSeries0.append(tPt2, currentFlow + ease2 * (effectiveFlow - currentFlow))
                        tempPts.push({ x: tPt2, y: temp })
                    }
                } else {
                    // Fast: ramp over up to 4 s, approximating machine PID settling
                    let rampTime = Math.min(4.0, duration * 0.4)
                    let rampEnd = startTime + rampTime
                    let rampSteps = Math.max(3, Math.round(rampTime * 2))

                    for (let sr = 0; sr <= rampSteps; sr++) {
                        let fracR = sr / rampSteps
                        let tR = startTime + fracR * rampTime
                        let easeR = fracR * fracR * (3 - 2 * fracR)
                        pressureSeries0.append(tR, currentPressure + easeR * (flowPressure - currentPressure))
                        flowSeries0.append(tR, currentFlow + easeR * (effectiveFlow - currentFlow))
                        tempPts.push({ x: tR, y: temp })
                    }

                    pressureSeries0.append(endTime, flowPressure)
                    flowSeries0.append(endTime, effectiveFlow)
                    tempPts.push({ x: endTime, y: temp })
                }

                currentPressure = flowPressure
                currentFlow = effectiveFlow
            }

            time = endTime
        }

        temperatureSeries0.replace(tempPts)
    }

    onFramesChanged: { recomputeFrameDurations(); updateCurves() }
    Component.onCompleted: { recomputeFrameDurations(); updateCurves() }

    // Legend (display-only)
    CustomLegend {
        id: legendRow
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.scaled(2)
        width: parent.width
        toggleEnabled: false
        swatchStyle: "line"
        entries: [
            { label: TranslationManager.translate("profileGraph.pressure", "Pressure"), color: Theme.pressureGoalColor },
            { label: TranslationManager.translate("profileGraph.flow", "Flow"), color: Theme.flowGoalColor },
            { label: TranslationManager.translate("profileGraph.temp", "Temp"), color: Theme.temperatureGoalColor }
        ]
    }
}
