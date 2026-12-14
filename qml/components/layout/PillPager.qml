import QtQuick
import Decenza
import "PillFit.js" as PillFit

// Splits a pill list into pages of at most two rows at a given width
// (descriptive-recipe-names). Used by the bar widgets' dropdowns and IdlePage's rows.
QtObject {
    // The pills as PresetPillRow draws them: {name, icon?, photo?}.
    property var pills: []
    // Width the pills may fill: the row's width less its ring outset on each side.
    property real availWidth: 0
    property int pageIndex: 0

    // advanceWidth(), not a mutated TextMetrics, so measuring in a binding cannot loop.
    // The font is PresetPillRow's pill font.
    readonly property FontMetrics _metrics: FontMetrics {
        font.pixelSize: Theme.scaled(16)
        font.bold: true
    }
    readonly property var sizes: {
        var widths = pills.map(p => PillFit.pillWidth(_metrics.advanceWidth((p && p.name) || ""), p, Theme.scale))
        var packed = PillFit.packPageSizes(widths, Theme.scaled(12), availWidth, 2)
        if (packed.length <= 1)
            return packed
        // Paging shows arrows: repack without their gutters (PresetPillRow.pillsAvailableWidth).
        return PillFit.packPageSizes(widths, Theme.scaled(12), Math.max(0, availWidth - 2 * Theme.scaled(48)), 2)
    }
    readonly property int pageCount: Math.max(1, sizes.length)
    readonly property int _page: Math.max(0, Math.min(pageIndex, sizes.length - 1))
    // Absolute index of the first pill on the current page.
    readonly property int pageStart: {
        var start = 0
        for (let p = 0; p < _page; ++p)
            start += sizes[p]
        return start
    }

    function slice(list: var): var {
        if (!list || list.length === 0)
            return []
        return list.slice(pageStart, pageStart + (sizes[_page] || 0))
    }
    function turn(delta: int): void {
        pageIndex = Math.max(0, Math.min(pageIndex + delta, pageCount - 1))
    }
    function clamp(): void {
        pageIndex = Math.max(0, Math.min(pageIndex, pageCount - 1))
    }
}
