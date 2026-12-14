// Delegates below declare their model roles with `required property`; ids from this file then
// resolve statically inside them. See PresetPillRow.qml for the full rationale.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Decenza

Item {
    id: root

    required property string zoneName
    required property var items
    property real zoneScale: 1.0
    // "center" | "left" | "right". Unlike LayoutBarZone (fillRow), only a user spacer
    // suppresses it: a center zone has no distribution.
    property string alignment: "center"
    // "standard" | "surface" | "accentBar". Item text only: a center zone paints no
    // background (only statusBar and lowerMidBar do).
    property string zoneStyle: "standard"
    // Set by LayoutPreview when previewing an unapplied background colour. Transparent = unset.
    property color contentColorOverride: "transparent"
    property color fillColorOverride: "transparent"

    // No "distribution" option by design: items use a fixed, capped cell so buttons never
    // stretch, and equalWidth/spaced both need items to expand, so the editors hide it here.

    // Readouts size to their content; everything else takes the fixed buttonWidth cell.
    function isAutoSized(type) {
        switch (type) {
            case "spacer":
            case "custom":
            case "shotPlan":
            case "temperature":
            case "waterLevel":
            case "connectionStatus":
            case "machineStatus":
            case "steamTemperature":
            case "batteryLevel":
            case "scaleBattery":
            case "scaleWeight":
            case "weather":
            case "ghcSimulator":
            case "clock":
                return true
            default:
                return false
        }
    }

    // zoneScale is baked in so the zone renders at display resolution.
    readonly property int buttonCount: {
        if (!items) return 0
        var count = 0
        for (let i = 0; i < items.length; i++) {
            if (!isAutoSized(items[i].type)) count++
        }
        return count
    }
    readonly property bool hasSpacer: {
        if (!items) return false
        for (let i = 0; i < items.length; i++) {
            if (items[i].type === "spacer") return true
        }
        return false
    }
    readonly property real scaledSpacing: Theme.scaled(10) * zoneScale
    readonly property real availableWidth: width - Theme.scaled(20) * zoneScale -
        (buttonCount > 1 ? (buttonCount - 1) * scaledSpacing : 0)
    readonly property real buttonWidth: buttonCount > 0
        ? Math.min(Theme.scaled(150) * zoneScale, availableWidth / buttonCount) : Theme.scaled(150) * zoneScale
    readonly property real buttonHeight: Theme.scaled(120) * zoneScale

    implicitHeight: contentRow.implicitHeight

    RowLayout {
        id: contentRow
        width: root.width
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.verticalCenter: parent.verticalCenter
        spacing: root.scaledSpacing

        // Leading auto-spacer (center + right alignment); a user spacer positions manually.
        Item { Layout.fillWidth: true; visible: !root.hasSpacer && (root.alignment === "center" || root.alignment === "right") }

        Repeater {
            model: root.items
            delegate: LayoutItemDelegate {
                zoneName: root.zoneName
                zoneTextColor: root.contentColorOverride.a > 0 ? root.contentColorOverride
                                                              : Theme.zoneTextColor(root.zoneStyle)
                zoneValueBold: Theme.zoneValueBold(root.zoneStyle)
                zoneFillOverride: root.fillColorOverride
                zoneStyle: root.zoneStyle
                Layout.preferredWidth: {
                    if (modelData.type === "screensaverFlipClock") {
                        let s = typeof modelData.clockScale === "number" ? modelData.clockScale : 1.0
                        return root.buttonWidth + s * (root.buttonHeight * 3.7 - root.buttonWidth)
                    }
                    // mapScale 1-1.7
                    if (modelData.type === "screensaverShotMap") {
                        let m = typeof modelData.mapScale === "number" ? modelData.mapScale : 1.0
                        return root.buttonWidth * m
                    }
                    // shotScale 1-2.5
                    if (modelData.type === "lastShot") {
                        let ls = typeof modelData.shotScale === "number" ? modelData.shotScale : 1.0
                        return root.buttonWidth * ls
                    }
                    if (root.isAutoSized(modelData.type)) return -1
                    return root.buttonWidth
                }
                // RowLayout never shrinks below implicit width, so an uncapped plan
                // (long bean names) paints past the screen edge; capped, it wraps and elides.
                Layout.maximumWidth: modelData.type === "shotPlan"
                    ? root.availableWidth : Number.POSITIVE_INFINITY
                // A readout must not claim a full buttonHeight cell: in a readout-only zone
                // the padding makes the centre column taller than its content, and
                // IdlePage's lowerMidBarColumnBottom (and carouselOverlapsBand behind it)
                // then hide the lower-mid band over empty space. Types outside isAutoSized
                // (quick-selects, lastShot, screensavers...) still take a full cell.
                Layout.preferredHeight: root.isAutoSized(modelData.type) ? -1 : root.buttonHeight
                // Spacer-only: a readout sizes to its content, it does not fill the row.
                Layout.fillWidth: modelData.type === "spacer"
            }
        }

        // Trailing auto-spacer (center + left alignment).
        Item { Layout.fillWidth: true; visible: !root.hasSpacer && (root.alignment === "center" || root.alignment === "left") }
    }
}
