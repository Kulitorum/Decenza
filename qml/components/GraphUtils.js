.pragma library

// Geometry and colour helpers shared by the graphs.

// `style` is Theme or a ShotGraphStyle, here and below.
function isDark(style) { return style.textColor.hslLightness > 0.5 }

// Darker than the page in a dark theme, so the plot reads as a contained card. A light surface stays
// as it is: darkened, it is a mid grey that the curve colours barely show on.
function plotColor(style) {
    return isDark(style) ? Qt.darker(style.surfaceColor, 1.6) : style.surfaceColor
}

// What a step's label sits on.
function labelPlate(style) {
    return isDark(style) ? Qt.darker(style.surfaceColor, 1.5) : style.surfaceColor
}

// A line or band on the plot: white in a dark theme, black in a light one.
function plotLine(style, darkOpacity, lightOpacity) {
    return isDark(style) ? Qt.rgba(1, 1, 1, darkOpacity) : Qt.rgba(0, 0, 0, lightOpacity)
}

// "Start" sits on the first step's own line, and "End" is only there after a weight stop.
function isStep(markerLabel) { return markerLabel !== "Start" && markerLabel !== "End" }

// Covers a 5 s flush to a several-minute filter brew.
function niceTimeAxisStep(span) {
    if (span <= 5)  return 1
    if (span <= 10) return 2
    if (span <= 30) return 5
    return 10
}

// -1 before the first layout pass has given the plot a width.
function timeAtPixel(pixelX, plot, axisMin, axisMax) {
    if (!plot || plot.width <= 0) return -1
    return axisMin + (pixelX - plot.x) / plot.width * (axisMax - axisMin)
}

// Pads the axis end so the last sample does not sit flush against the right edge.
function paddedAxisEnd(axisEnd, plotWidth, paddingPx) {
    var w = Math.max(1, plotWidth)
    return axisEnd * w / Math.max(1, w - paddingPx)
}

// Interpolates only within recorded PORTAL segments: never beyond the recording or across a
// breakBefore gap. Samples arrive sorted from the history decoder.
function portalReadingAtTime(samples, time) {
    if (!samples || !samples.length || !isFinite(time)) return null
    var low = 0
    var high = samples.length
    while (low < high) {
        var mid = Math.floor((low + high) / 2)
        if (samples[mid].time < time) low = mid + 1
        else high = mid
    }
    if (low < samples.length && samples[low].time === time) return samples[low]
    if (low === 0 || low === samples.length || samples[low].breakBefore) return null
    var a = samples[low - 1]
    var b = samples[low]
    var fraction = (time - a.time) / (b.time - a.time)
    return { ecRaw: a.ecRaw + fraction * (b.ecRaw - a.ecRaw),
             temperatureC: a.temperatureC + fraction * (b.temperatureC - a.temperatureC) }
}

// A new object, so bindings on the map re-evaluate.
function toggledPhaseLabels(hidden, label) {
    var h = Object.assign({}, hidden)
    if (h[label]) delete h[label]
    else h[label] = true
    return h
}
