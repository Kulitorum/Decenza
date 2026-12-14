import QtQuick
import Decenza

// Shared page `background:` (add-custom-background, design.md Decision 6a). Drawing
// lives in BackgroundSurface, which the chooser's tiles and preview also use, so the
// chooser shows what a page renders.
BackgroundSurface {
    id: pageBackground

    // Set by pages that draw a graph of their own: a live shot over the last shot's chart
    // is two sets of same-coloured curves at different scales. Opt-in per page, so a
    // forgotten page is visible rather than a drifted name list. Other backgrounds stay.
    property bool suppressShotChart: false
    shotChart: !suppressShotChart && Settings.theme.backgroundSource === "shot"

    // Only the page reports its size: the chooser's thumbnail BackgroundSurfaces would
    // re-render the chart at thumbnail resolution.
    onWidthChanged: _reportSize()
    onHeightChanged: _reportSize()
    Component.onCompleted: _reportSize()

    function _reportSize() {
        if (width > 0 && height > 0) {
            LastShotChartSource.targetWidth = width
            LastShotChartSource.targetHeight = height
        }
    }
}
