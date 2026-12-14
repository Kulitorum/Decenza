import QtQuick
import Decenza

// The card-wide "tap anywhere to select this thing" target. Declare it as a child
// of the card's root item with an accessibleName and an onAccessibleClicked handler.
//
//   anchors.fill  — no padding or inter-button gap is dead space (#1798).
//   z: -1         — the card's own buttons are hit-tested first and still win
//                   their taps.
AccessibleMouseArea {
    anchors.fill: parent
    z: -1
}
