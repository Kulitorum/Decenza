// Bound: delegates declare their roles required and read this file's ids.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Decenza

// Inspect-crosshair values. Hidden by opacity, not visible, to avoid a layout shift.
Flow {
    id: inspectBar

    required property var graph

    Layout.fillWidth: true
    opacity: graph.inspecting ? 1 : 0
    spacing: Theme.spacingMedium

    Text {
        text: inspectBar.graph.inspectTime.toFixed(1) + "s"
        font.family: Theme.captionFont.family
        font.pixelSize: Theme.captionFont.pixelSize
        font.bold: true
        color: Theme.textColor
        Accessible.ignored: true
    }

    Repeater {
        // inspectValues comes from the unscaled source arrays, so these read true mL/s and
        // g/s at any flow multiplier.
        model: {
            var g = inspectBar.graph
            var advanced = Settings.graph.advancedMode
            var vals = g.inspectValues
            // Order matches the legend (GraphSeries).
            var entries = [
                { key: "portalEc",        show: Settings.graph.showPortalEc && advanced },
                { key: "portalTemperature", show: Settings.graph.showPortalTemperature && advanced },
                { key: "pressure",        show: Settings.graph.showPressure },
                { key: "flow",            show: Settings.graph.showFlow },
                { key: "temperature",     show: Settings.graph.showTemperature },
                { key: "mixTemp",         show: Settings.graph.showTemperatureMix && advanced },
                { key: "mixTempGoal",     show: Settings.graph.showTemperatureMixGoal && advanced },
                { key: "weight",          show: Settings.graph.showWeight },
                { key: "weightFlow",      show: Settings.graph.showWeightFlow },
                { key: "resistance",      show: Settings.graph.showResistance && advanced },
                { key: "darcyResistance", show: Settings.graph.showDarcyResistance && advanced },
                { key: "conductance",     show: Settings.graph.showConductance && advanced },
                { key: "dCdt",            show: Settings.graph.showConductanceDerivative && advanced }
            ]
            var items = []
            for (let i = 0; i < entries.length; i++) {
                if (entries[i].show && vals[entries[i].key]) items.push(vals[entries[i].key])
            }
            return items
        }

        delegate: Row {
            id: inspectEntry

            required property var modelData
            spacing: Theme.scaled(4)
            Rectangle {
                width: Theme.scaled(8); height: Theme.scaled(8); radius: Theme.scaled(4)
                anchors.verticalCenter: parent.verticalCenter
                color: {
                    if (inspectEntry.modelData.color !== undefined) return inspectEntry.modelData.color
                    switch (inspectEntry.modelData.name) {
                        case "Pressure": return Theme.pressureColor
                        case "Flow": return Theme.flowColor
                        case "Temp": return Theme.temperatureColor
                        case "Weight": return Theme.weightColor
                        case "Weight flow": return Theme.weightFlowColor
                        case "Resistance": return Theme.resistanceColor
                        case "Conductance": return Theme.conductanceColor
                        case "Darcy R": return Theme.darcyResistanceColor
                        case "dC/dt": return Theme.conductanceDerivativeColor
                        case "Mix temp": return Theme.temperatureMixColor
                        case "Mix temp goal": return Theme.temperatureMixGoalColor
                        default: return Theme.textColor
                    }
                }
            }
            Text {
                text: (inspectEntry.modelData.label ? inspectEntry.modelData.label + " " : "")
                    + inspectEntry.modelData.value.toFixed(inspectEntry.modelData.decimals ?? 1)
                    + (inspectEntry.modelData.unit.length > 0 ? " " + inspectEntry.modelData.unit : "")
                font: Theme.captionFont
                color: Theme.textColor
                Accessible.ignored: true
            }
        }
    }
}
