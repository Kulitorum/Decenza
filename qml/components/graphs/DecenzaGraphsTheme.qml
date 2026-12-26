// Qt Graphs takes axis, plot-area and grid styling from GraphsTheme, not per-axis
// properties, so every graph shares this one.

import QtQuick
import QtGraphs
// Unused here: GraphsView loads this module from C++ and crashes without it, and QtGraphs' qmldir
// does not declare it, so only this import makes windeployqt ship it (QTBUG-153582).
import QtGraphs2D.impl // qmllint disable unused-imports
import Decenza

GraphsTheme {
    // Fixed, in light mode too: a later change of scheme drops every colour below
    // (Qt 6.12.1 qgraphstheme.cpp:1518-1531), and they cover all that a graph here draws.
    colorScheme: GraphsTheme.ColorScheme.Dark

    backgroundColor: "transparent"

    // Darker than the page so the chart reads as a contained card.
    plotAreaBackgroundColor: Qt.darker(Theme.surfaceColor, 1.6)

    grid.mainColor: Qt.rgba(1, 1, 1, 0.35)
    grid.subColor: Qt.rgba(1, 1, 1, 0.18)
    grid.mainWidth: 1
    grid.subWidth: 1

    axisX.mainColor: Qt.rgba(1, 1, 1, 0.85)
    axisY.mainColor: Qt.rgba(1, 1, 1, 0.85)

    // GraphsTheme has no tickLength through 6.12.1 (QTBUG-151286); thin spines and a zero subWidth are
    // the closest lever against the long default tick protrusions.
    axisX.mainWidth: 1
    axisY.mainWidth: 1
    axisX.subWidth: 0
    axisY.subWidth: 0

    labelTextColor: Theme.textSecondaryColor
    axisXLabelFont: Theme.captionFont
    axisYLabelFont: Theme.captionFont
}
