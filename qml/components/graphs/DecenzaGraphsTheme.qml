// Qt Graphs takes axis, plot-area and grid styling from GraphsTheme, not per-axis
// properties, so every graph shares this one. No app singletons, for ShotGraphView.

import QtQuick
import QtGraphs
// Unused here: GraphsView loads this module from C++ and crashes without it, and QtGraphs' qmldir
// does not declare it, so only this import makes windeployqt ship it (QTBUG-153582).
import QtGraphs2D.impl // qmllint disable unused-imports
import "../GraphUtils.js" as GraphUtils

GraphsTheme {
    id: graphsTheme

    required property var graphStyle  // Theme or a ShotGraphStyle

    // Fixed, in light mode too: a later change of scheme drops every colour below
    // (Qt 6.12.1 qgraphstheme.cpp:1518-1531), and they cover all that a graph here draws.
    colorScheme: GraphsTheme.ColorScheme.Dark

    backgroundColor: "transparent"

    plotAreaBackgroundColor: GraphUtils.plotColor(graphsTheme.graphStyle)

    // Fainter on a light plot, so the step markers still stand out from it.
    grid.mainColor: GraphUtils.plotLine(graphsTheme.graphStyle, 0.35, 0.15)
    grid.subColor: GraphUtils.plotLine(graphsTheme.graphStyle, 0.18, 0.08)
    grid.mainWidth: 1
    grid.subWidth: 1

    axisX.mainColor: GraphUtils.plotLine(graphsTheme.graphStyle, 0.85, 0.6)
    axisY.mainColor: GraphUtils.plotLine(graphsTheme.graphStyle, 0.85, 0.6)

    // GraphsTheme has no tickLength through 6.12.1 (QTBUG-151286); thin spines and a zero subWidth are
    // the closest lever against the long default tick protrusions.
    axisX.mainWidth: 1
    axisY.mainWidth: 1
    axisX.subWidth: 0
    axisY.subWidth: 0

    labelTextColor: graphsTheme.graphStyle.textSecondaryColor
    axisXLabelFont: graphsTheme.graphStyle.captionFont
    axisYLabelFont: graphsTheme.graphStyle.captionFont
}
