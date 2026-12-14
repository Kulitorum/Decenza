import QtQuick
import Decenza

// Grind + RPM candidate source shared by every surface that edits a grind
// (replace-grind-inputs-with-picker).
//
// The grinder belongs to the VALUE being edited, not the app: the host injects
// the one that owns it (the shot's in post-shot review, the recipe's in the
// wizard, the active one on the brew bar), and notation, click-indexing,
// observed history and RPM capability all resolve against it. With no injected
// model the host resolves the active grinder.
QtObject {
    id: root

    // --- Injected context ---
    property string grinderBrand: ""
    property string grinderModel: ""
    property var _grindContext: null
    property string _pendingContextRequestId: ""
    property int _pendingContextRpm: 0
    readonly property bool rpmCapable: root._grindContext
        ? Boolean(root._grindContext.rpmCapable) : false

    function requestSnapshot(requestId, currentGrind, currentRpm) {
        root._pendingContextRequestId = requestId
        root._pendingContextRpm = currentRpm
        root._grindContext = null
        root._rowsMemo = null
        root._rowsMemoKey = ""
        RecipeContext.requestHistory(requestId, "grindContext", {
            brand: String(root.grinderBrand || ""),
            model: String(root.grinderModel || ""),
            current: String(currentGrind == null ? "" : currentGrind).trim(),
            windowSteps: root.grindWindowSteps
        })
    }

    property Connections historyConnection: Connections {
        target: RecipeContext
        function onHistoryCompleted(requestId, operation, success, result, reason) {
            if (operation !== "grindContext" || requestId !== root._pendingContextRequestId)
                return
            root._pendingContextRequestId = ""
            if (!success) {
                root.snapshotReady(requestId, false, reason, [], [])
                return
            }
            root._grindContext = result
            root._rowsMemo = null
            root._rowsMemoKey = ""
            root.snapshotReady(requestId, true, "",
                               root.grindRowsFor(String(result.current || "")),
                               root.rpmCapable ? root.rpmRowsFor(root._pendingContextRpm) : [])
        }
    }

    // Host-derived from the grinder's shot history.
    function grindStep() {
        if (!root._grindContext)
            return 1.0
        const step = Number(root._grindContext.grindStep)
        return step > 0 ? step : 1.0
    }

    // Host-derived from recorded RPMs; 50 when history is too thin.
    function rpmStep() {
        if (!root.rpmCapable || !root._grindContext)
            return 50
        var s = Number(root._grindContext.rpmStep)
        return s > 0 ? Math.round(s) : 50
    }

    // Neutral anchor when the RPM is unset (0): the RPM wheel centres here so it
    // is adjustable on the first tap. Only a seed — nothing written until picked.
    readonly property int rpmDefaultAnchor: 1000

    // Wheel window half-width, in steps. Load-bearing: assigning a new array to
    // Tumbler.model resets currentIndex to 0 and refills around 0
    // (qquickitemview.cpp:1163-1169), so `currentIndex = middle` must reach
    // outside what was realised. Measured on a Samsung SM-X210, three opens each
    // with the grind changed:
    //
    //   801 rows (±400):  currentIndex= 629/640/633 ms   open 768/770/753 ms
    //   401 rows (±200):  currentIndex=     0/3/2 ms     open   35/41/38 ms
    //
    // A cliff (~300x for 2x the rows); where between 401 and 801 it sits is not
    // established, so re-measure on a slow tablet before raising it. Traversal is
    // not the cause: positionViewAtIndex crossed 400 rows in 16 ms.
    //
    // ±200 steps is ±50 dial units at a 0.25 step, five times the widest real
    // move (Niche 9 -> -1 is 40 steps). The real limits live in the stepper:
    // click-indexed grinders floor at 0, letters clamp A..Z.
    readonly property int grindWindowSteps: 200
    readonly property int rpmWindowSteps: 40

    // --- Stepping algorithm -------------------------------------------------
    function _decimalsOf(x) {
        // 3 decimals, trailing zeros stripped: the picked label is written
        // straight through to the host's store.
        var s = Number(x).toFixed(3).replace(/0+$/, "").replace(/\.$/, "")
        var dot = s.indexOf(".")
        return dot < 0 ? 0 : (s.length - dot - 1)
    }

    // The STEP's precision, but never fewer decimals than the VALUE has: the
    // 1.0 fallback step otherwise reformats a typed "1.1" to "1" on render
    // (#1713). A coarse step giving 1.1 -> 2.1 -> 3.1 is correct.
    function _stepDecimals(step, currentValue) {
        var d = _decimalsOf(step)
        if (currentValue !== undefined && currentValue !== null) {
            let s = String(currentValue).trim()
            if (/^-?\d+(\.\d+)?$/.test(s))
                d = Math.max(d, _decimalsOf(parseFloat(s)))
        }
        return d
    }

    // `orig` is the value stepped FROM; see _stepDecimals().
    function _fmtNum(v, step, orig) {
        return v.toFixed(_stepDecimals(step, orig))
    }

    // The setting `n` steps from `currentString`, or "" to skip (unparseable /
    // below a click-indexed dial floor).
    function stepGrind(currentString, n, step, precomputed) {
        var s = String(currentString == null ? "" : currentString).trim()
        if (s.length === 0)
            return ""

        // 0. Catalog-first: `precomputed` is this row's answer from the host's
        //    stepGrinderSettingRange() (numeric and compound "a+b" notation).
        //    "" (custom grinder, unparseable, click-indexed below floor) or
        //    undefined falls through to the JS branches.
        var viaCatalog = (precomputed !== undefined) ? precomputed : ""
        if (viaCatalog && viaCatalog.length > 0)
            return viaCatalog

        // 1. Pure numeric. Below zero is allowed: a stepless collar's zero is a
        //    user-set calibration reference (Niche Zero). Click-indexed grinders
        //    re-check the floor because the catalog's "" for a below-floor
        //    candidate falls through to here (a Mignon user logging "2.5").
        if (/^-?\d+(\.\d+)?$/.test(s)) {
            let v = parseFloat(s) + n * step
            if (v < 0 && root._grindContext && root._grindContext.clickIndexed)
                return ""
            return _fmtNum(v, step, s)
        }

        // 2. Number embedded in text.
        var m = s.match(/^(\D*)(\d+(?:\.\d+)?)(\D*)$/)
        if (m) {
            let nv = parseFloat(m[2]) + n * step
            if (nv < 0) nv = 0
            return m[1] + _fmtNum(nv, step, m[2]) + m[3]
        }

        // 3. 1-3 letters: step the last one, clamped to A..Z, case kept.
        if (/^[A-Za-z]{1,3}$/.test(s)) {
            let last = s.charAt(s.length - 1)
            let isUpper = last === last.toUpperCase()
            let base = isUpper ? 65 : 97      // 'A' / 'a'
            let ord = last.charCodeAt(0) - base + n
            if (ord < 0) ord = 0
            if (ord > 25) ord = 25
            return s.substring(0, s.length - 1) + String.fromCharCode(base + ord)
        }

        return ""
    }

    // --- Row generation -----------------------------------------------------
    // Every observed setting, current flagged (or prepended when not in
    // history). Uncapped: all of them beat truncating to ~10 (#1605).
    function _observedFallback(cur) {
        var out = []
        var observed = root._grindContext
            ? (root._grindContext.observedSettings || []) : []
        if (!observed || observed.length === 0) {
            if (cur.length > 0)
                out.push({ value: cur, isCurrent: true })
            return out
        }
        var list = observed.slice()
        var idx = list.indexOf(cur)
        if (idx < 0) {
            // An empty current must not become a blank highlighted row.
            if (cur.length > 0)
                out.push({ value: cur, isCurrent: true })
            for (let k = 0; k < list.length; k++)
                out.push({ value: list[k], isCurrent: false })
            return out
        }
        for (let i = 0; i < list.length; i++)
            out.push({ value: list[i], isCurrent: i === idx })
        return out
    }

    // Host-computed median of the grinder's NUMERIC settings; "" when it has
    // none (an all-compound "a+b" history included).
    function _medianObservedAnchor() {
        return root._grindContext
            ? String(root._grindContext.medianAnchor || "") : ""
    }

    // isCurrent marks the anchor's canonical row so _centerWheels lands on it.
    // grindRowsFor treats <= 2 rows as failure.
    function _windowAround(anchor, step) {
        var catalog = root._grindContext
            ? (root._grindContext.medianAnchorCatalog || []) : []
        var canon = root.stepGrind(anchor, 0, step, catalog[root.grindWindowSteps])
        var out = []
        var seen = ({})
        for (let n = -root.grindWindowSteps; n <= root.grindWindowSteps; n++) {
            let v = root.stepGrind(anchor, n, step, catalog[n + root.grindWindowSteps])
            if (v === "" || v === undefined) continue
            if (seen[v]) continue
            seen[v] = true
            out.push({ value: v, isCurrent: v === canon })
        }
        return out
    }

    // One-entry memo of generated lattice rows, a pure function of (cur, step,
    // grinder): reopening unchanged and the text <-> wheel toggle reuse it.
    property var _rowsMemoKey: ""
    property var _rowsMemo: null

    signal snapshotReady(string requestId, bool success, string reason,
                         var grindRows, var rpmRows)

    function _rowsKeyFor(cur, step) {
        return String(cur) + "\u0000" + String(step) + "\u0000"
             + String(root.grinderBrand) + "\u0000" + String(root.grinderModel)
    }

    function grindRowsFor(cur) {
        cur = String(cur == null ? "" : cur).trim()
        if (!root._grindContext || String(root._grindContext.current || "") !== cur)
            return []
        var step = root.grindStep()
        var _key = root._rowsKeyFor(cur, step)
        if (root._rowsMemo !== null && root._rowsMemoKey === _key)
            return root._rowsMemo
        // currentCatalog[i] is the host's answer for row i - grindWindowSteps.
        // Highlight the row equal to the n === 0 value so clamp-edge dedup
        // cannot lose the highlight.
        var catalog = root._grindContext.currentCatalog || []
        var canonicalCurrent = root.stepGrind(cur, 0, step, catalog[root.grindWindowSteps])
        var generated = []
        var seen = ({})
        for (let n = -root.grindWindowSteps; n <= root.grindWindowSteps; n++) {
            let v = root.stepGrind(cur, n, step, catalog[n + root.grindWindowSteps])
            if (v === "" || v === undefined) continue
            if (seen[v]) continue
            seen[v] = true
            generated.push({ value: v, isCurrent: v === canonicalCurrent })
        }
        if (generated.length <= 2) {
            // No lattice. An EMPTY value (new recipe) anchors a wide window on
            // the median so the wheel spins a full range, not ~10 rows (#1605).
            // Unparseable text ("coarse") keeps the observed fallback, which
            // re-commits the user's own value on Done: re-anchoring would replace
            // it, and grind has no untouched-anchor commit gate (GrindPickerDialog).
            if (cur.length === 0) {
                let anchor = root._medianObservedAnchor()
                if (anchor.length > 0) {
                    let win = root._windowAround(anchor, step)
                    if (win.length > 2)
                        return win
                }
            }
            return root._observedFallback(cur)
        }
        root._rowsMemoKey = _key
        root._rowsMemo = generated
        return generated
    }

    // base <= 0 seeds from rpmDefaultAnchor, unhighlighted. RPM stays > 0: a 0
    // row would commit as the explicit-clear sentinel.
    function rpmRowsFor(base) {
        if (!root._grindContext)
            return []
        var rpmSet = base > 0
        var anchor = rpmSet ? base : root.rpmDefaultAnchor
        var rpmStepValue = root.rpmStep()
        var out = []
        var seen = ({})
        for (let n = -root.rpmWindowSteps; n <= root.rpmWindowSteps; n++) {
            let rpm = anchor + n * rpmStepValue
            if (rpm <= 0) continue
            let v = String(rpm)
            if (seen[v]) continue
            seen[v] = true
            out.push({ value: v, isCurrent: rpmSet && n === 0 })
        }
        return out
    }

    // Rows are not reactive: they come from a snapshot requested on open and on
    // the switch back from text mode.
}
