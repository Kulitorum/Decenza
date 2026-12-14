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

    // Per-zone options (composable-brew-bar).
    property string distribution: "packed"   // packed | equalWidth | spaced
    property string alignment: "center"       // left | center | right
    property string zoneStyle: "standard"     // standard | surface | accentBar
    // Set by LayoutPreview when previewing an unapplied background colour. Transparent = unset.
    property color contentColorOverride: "transparent"
    property color fillColorOverride: "transparent"
    property string itemSize: "auto"          // auto | compact | large
    property real zoneScale: 1.0

    // Fill modes occupy the full width, so alignment has no effect on them.
    readonly property bool fillWidthMode: distribution === "equalWidth" || distribution === "spaced"

    // A user spacer also needs the full width to expand into (e.g. the status bar's
    // pageTitle-then-spacer layout).
    readonly property bool hasSpacer: {
        for (let i = 0; i < items.length; i++)
            if (items[i].type === "spacer") return true
        return false
    }
    readonly property bool fillRow: fillWidthMode || hasSpacer

    // What the items PAINT, without implicitHeight's bar-height floor: IdlePage uses it to
    // decide whether the centre column reaches the lower-mid band.
    readonly property real contentImplicitHeight: itemsRow.implicitHeight * root.zoneScale

    implicitHeight: Math.max(Theme.bottomBarHeight, root.contentImplicitHeight)
    implicitWidth: itemsRow.implicitWidth * root.zoneScale

    RowLayout {
        id: itemsRow
        anchors.verticalCenter: parent.verticalCenter
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: Theme.spacingMedium

        // Pinned to the alignment edge so scaled content stays where it is aligned.
        scale: root.zoneScale
        transformOrigin: root.alignment === "left" ? Item.Left
            : (root.alignment === "right" ? Item.Right : Item.Center)

        // Alignment via end-fillers that absorb the slack (packed mode, no user spacer).
        // Leading filler: center + right.
        Item {
            Layout.fillWidth: true
            Layout.preferredWidth: 0
            Layout.minimumWidth: 0
            visible: !root.fillRow && (root.alignment === "center" || root.alignment === "right")
        }

        Repeater {
            model: root.items
            delegate: LayoutItemDelegate {
                zoneName: root.zoneName
                itemSize: root.itemSize
                zoneTextColor: root.contentColorOverride.a > 0 ? root.contentColorOverride
                                                              : Theme.zoneTextColor(root.zoneStyle)
                zoneValueBold: Theme.zoneValueBold(root.zoneStyle)
                zoneFillOverride: root.fillColorOverride
                zoneStyle: root.zoneStyle
                // Fill modes: an equal share regardless of content width.
                Layout.fillWidth: modelData.type === "spacer" || root.fillWidthMode
                Layout.preferredWidth: root.fillWidthMode ? 1 : -1
                // RowLayout never shrinks below implicit width; capped, the plan elides.
                Layout.maximumWidth: modelData.type === "shotPlan"
                    ? root.width : Number.POSITIVE_INFINITY
            }
        }

        // Trailing filler: center + left.
        Item {
            Layout.fillWidth: true
            Layout.preferredWidth: 0
            Layout.minimumWidth: 0
            visible: !root.fillRow && (root.alignment === "center" || root.alignment === "left")
        }
    }
}
