.pragma library

// Idle pill-row fit (descriptive-recipe-names): greedy left-to-right packing into pages
// of at most `maxRows` rows. Returns per-page pill COUNTS, which vary page to page.
// Callers go through PillPager.qml.
//
//   widths:     pillWidth() results, in order
//   availWidth: the row's width less its selection ring, and less the arrow gutter
//               once the row pages
function packPageSizes(widths, spacing, availWidth, maxRows) {
    var n = widths.length
    if (n === 0)
        return [0]
    // Width unknown yet (pre-layout): one page, avoids a transient arrow flash.
    if (!(availWidth > 0))
        return [n]

    var pages = []
    var i = 0
    while (i < n) {
        var rowsUsed = 1
        var rowW = 0
        var count = 0
        while (i + count < n) {
            var w = widths[i + count]
            if (rowW === 0) {
                // A row's first pill goes on it even if it alone exceeds availWidth.
                rowW = w
                count++
            } else if (rowW + spacing + w <= availWidth) {
                rowW += spacing + w
                count++
            } else if (rowsUsed < maxRows) {
                rowsUsed++
                rowW = w
                count++
            } else {
                break
            }
        }
        if (count === 0)
            count = 1
        pages.push(count)
        i += count
    }
    return pages
}

// Width of one PresetPillRow pill, the one definition every caller measures with.
// `preset` may carry `icon` and/or `photo` (bag photo URL); `scale` is Theme.scale,
// rounded as Theme.scaled() rounds. All sizes unscaled; the label font is bold.
var pillPadding = 40
var fontSize = 16
var spacing = 12
var arrowGutter = 48
var selectionRing = 3
var iconSize = 20
var photoSize = 34
var contentGap = 6
function scaled(value, scale) {
    return Math.round(value * scale)
}
function pillWidth(textWidth, preset, scale) {
    var w = textWidth + scaled(pillPadding, scale)
    if (preset && preset.icon)
        w += scaled(iconSize, scale) + scaled(contentGap, scale)
    if (preset && preset.photo)
        w += scaled(photoSize, scale) + scaled(contentGap, scale)
    return w
}

// Keep the pill order the user is looking at (#1673). Inventory is ordered by
// last_used DESC and activating a pill touches last_used, so the next inventoryReady
// would repack pills under the user's finger. While the row is open, `prev` is the list
// on screen: known rows keep their positions, new rows append, removed rows drop. The
// caller lifts the freeze on close.
function keepOrder(prev, next, idKey) {
    if (!prev || prev.length === 0 || !next || next.length === 0)
        return next
    var position = ({})
    for (var p = 0; p < prev.length; ++p) {
        var prevId = prev[p][idKey]
        if (prevId !== undefined)
            position[prevId] = p
    }
    var known = []
    var added = []
    for (var n = 0; n < next.length; ++n) {
        var id = next[n][idKey]
        if (id !== undefined && position[id] !== undefined)
            known.push({ order: position[id], row: next[n] })
        else
            added.push(next[n])
    }
    known.sort(function(a, b) { return a.order - b.order })
    var out = []
    for (var k = 0; k < known.length; ++k)
        out.push(known[k].row)
    return out.concat(added)
}
