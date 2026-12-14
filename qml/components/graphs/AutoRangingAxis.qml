// Qt Graphs' ValueAxis does not auto-range; this derives min/max from the
// attached series and re-fits when their points change.

import QtQuick
import QtGraphs

ValueAxis {
    id: root

    property var series: []

    // Fraction of the data span.
    property real padding: 0.05

    // null disables.
    property var minFloor: null
    property var maxCeiling: null

    // Used while no series has data.
    property real fallbackMin: 0
    property real fallbackMax: 1

    // Puts the outermost ticks on the plot edges instead of leaving dead space.
    property bool snapToTickInterval: true

    function _recompute() {
        var lo = Number.POSITIVE_INFINITY
        var hi = Number.NEGATIVE_INFINITY
        var seen = false

        var list = series
        if (!list) return
        for (let i = 0; i < list.length; ++i) {
            let s = list[i]
            if (!s || !s.count) continue
            for (let j = 0; j < s.count; ++j) {
                let p = s.at(j)
                if (!isFinite(p.y)) continue
                if (p.y < lo) lo = p.y
                if (p.y > hi) hi = p.y
                seen = true
            }
        }

        if (!seen) {
            root.min = fallbackMin
            root.max = fallbackMax
            return
        }

        var span = hi - lo
        if (span <= 0) span = Math.max(1, Math.abs(hi)) * 0.1
        var pad = span * padding

        var newMin = lo - pad
        var newMax = hi + pad

        // Snap before clamping so the clamp wins.
        if (snapToTickInterval && tickInterval > 0) {
            newMin = Math.floor(newMin / tickInterval) * tickInterval
            newMax = Math.ceil(newMax / tickInterval) * tickInterval
        }

        if (minFloor !== null && newMin < minFloor) newMin = minFloor
        if (maxCeiling !== null && newMax > maxCeiling) newMax = maxCeiling

        root.min = newMin
        root.max = newMax
    }

    property var _bound: []

    function _bindOne(s) {
        if (!s) return
        // try/catch: series subclasses expose different signals.
        try { s.pointAdded.connect(_recompute) } catch (e) {}
        try { s.pointReplaced.connect(_recompute) } catch (e) {}
        try { s.pointRemoved.connect(_recompute) } catch (e) {}
        try { s.pointsReplaced.connect(_recompute) } catch (e) {}
    }

    function _unbindOne(s) {
        if (!s) return
        try { s.pointAdded.disconnect(_recompute) } catch (e) {}
        try { s.pointReplaced.disconnect(_recompute) } catch (e) {}
        try { s.pointRemoved.disconnect(_recompute) } catch (e) {}
        try { s.pointsReplaced.disconnect(_recompute) } catch (e) {}
    }

    function _rebind() {
        for (let i = 0; i < _bound.length; ++i) _unbindOne(_bound[i])
        _bound = []
        if (!series) return
        for (let k = 0; k < series.length; ++k) {
            _bindOne(series[k])
            _bound.push(series[k])
        }
        _recompute()
    }

    onSeriesChanged: _rebind()
    Component.onCompleted: _rebind()
}
