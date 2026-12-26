// The delegate reads `legendRoot`; it declares both roles it uses required, so Bound
// cannot break role injection.
pragma ComponentBehavior: Bound

// The one legend renderer for every graph: Qt Graphs has none of its own.
//
// Entry fields: label (string), color, active (bool, default true; drives opacity),
// tip (optional long-press / hover text). `label` and `active`, not `name` and
// `visible`, which collide with QML properties in JS model data (QML_GOTCHAS.md).
//
// Entries wrap when they do not fit, which needs a bounded width from the caller
// (Layout.fillWidth or an explicit width). The consumer applies entryToggled to its series.

import QtQuick
import QtQuick.Layouts
import Decenza

Item {
    id: legendRoot

    property var entries: []

    property bool toggleEnabled: true

    // "dot" or "line" (for goal curves).
    property string swatchStyle: "dot"

    readonly property real _swatchWidth: Theme.scaled(swatchStyle === "line" ? 16 : 10)
    readonly property real _swatchHeight: Theme.scaled(swatchStyle === "line" ? 3 : 10)

    // Single-line width from the model, not from the bounded Flow.implicitWidth (a
    // width -> implicitWidth -> width binding loop). At least the delegates' width, or Flow
    // wraps entries that fit: hence the ceil, and the height read, because advanceWidth() alone
    // does not re-measure when the font changes.
    readonly property real _unwrappedContentWidth: {
        var n = legendRoot.entries.length
        if (n === 0 || legendMetrics.height <= 0)
            return 0
        var total = 0
        for (let i = 0; i < n; i++) {
            let e = legendRoot.entries[i]
            let label = (e && e.label !== undefined) ? e.label : ""
            let entryRowW = legendRoot._swatchWidth + Theme.scaled(6) + Math.ceil(legendMetrics.advanceWidth(label))
            total += entryRowW + Theme.spacingMedium
        }
        total += Theme.spacingSmall * (n - 1)
        return total
    }

    signal entryToggled(int index, bool nowActive)

    implicitWidth: _unwrappedContentWidth
    implicitHeight: legendFlow.implicitHeight
    Layout.fillWidth: true

    FontMetrics {
        id: legendMetrics
        font: Theme.captionFont
    }

    Flow {
        id: legendFlow
        anchors.horizontalCenter: parent.horizontalCenter
        // Bounded width is what makes Flow wrap. Width 0 is the pre-layout transient.
        width: legendRoot.width > 0
               ? Math.min(legendRoot.width, legendRoot._unwrappedContentWidth)
               : legendRoot._unwrappedContentWidth
        spacing: Theme.spacingSmall

        Repeater {
            model: legendRoot.entries

            delegate: Rectangle {
                id: entryDelegate
                required property int index
                required property var modelData

                readonly property string entryLabel: modelData && modelData.label !== undefined ? modelData.label : ""
                readonly property color entryColor: modelData && modelData.color !== undefined ? modelData.color : Theme.textColor
                readonly property bool entryActive: modelData && modelData.active !== undefined ? modelData.active : true
                readonly property string entryTip: modelData && modelData.tip !== undefined ? modelData.tip : ""

                property bool longPressShowing: false

                width: entryRow.implicitWidth + Theme.spacingMedium
                // Touch-sized only when tappable.
                height: legendRoot.toggleEnabled
                        ? Math.max(Theme.scaled(44), entryRow.implicitHeight + Theme.scaled(12))
                        : entryRow.implicitHeight + Theme.scaled(6)
                radius: Theme.scaled(4)
                color: "transparent"
                opacity: entryActive ? 1.0 : 0.4

                Accessible.role: legendRoot.toggleEnabled ? Accessible.CheckBox : Accessible.StaticText
                Accessible.name: entryLabel
                Accessible.checked: entryActive
                Accessible.focusable: legendRoot.toggleEnabled
                Accessible.description: (legendRoot.toggleEnabled && entryTip !== "") ? TranslationManager.translate("graph.tip.longPressHint", "Long-press to view description.") : ""
                Accessible.onPressAction: _toggle()
                // VoiceOver delivers a CheckBox press as toggle (see AccessibleMouseArea).
                Accessible.onToggleAction: _toggle()

                function _toggle() {
                    if (!legendRoot.toggleEnabled) return
                    legendRoot.entryToggled(entryDelegate.index, !entryDelegate.entryActive)
                }

                Row {
                    id: entryRow
                    anchors.centerIn: parent
                    spacing: Theme.scaled(6)

                    Rectangle {
                        width: legendRoot._swatchWidth
                        height: legendRoot._swatchHeight
                        radius: legendRoot.swatchStyle === "line" ? Theme.scaled(1) : width / 2
                        color: entryDelegate.entryColor
                        anchors.verticalCenter: parent.verticalCenter
                    }

                    Text {
                        text: entryDelegate.entryLabel
                        font: Theme.captionFont
                        color: Theme.textSecondaryColor
                        anchors.verticalCenter: parent.verticalCenter
                        Accessible.ignored: true
                    }
                }

                MouseArea {
                    id: entryArea
                    anchors.fill: parent
                    enabled: legendRoot.toggleEnabled || entryDelegate.entryTip !== ""
                    hoverEnabled: entryDelegate.entryTip !== ""
                    preventStealing: true
                    onClicked: entryDelegate._toggle()
                    onPressAndHold: {
                        if (entryDelegate.entryTip === "") return
                        entryDelegate.longPressShowing = true
                        longPressHideTimer.restart()
                    }
                }

                Timer {
                    id: longPressHideTimer
                    interval: 4000
                    onTriggered: entryDelegate.longPressShowing = false
                }

                HoverTip {
                    text: entryDelegate.entryTip
                    shown: (entryArea.containsMouse && entryArea.pressedButtons === 0) || entryDelegate.longPressShowing
                    immediate: entryDelegate.longPressShowing
                }
            }
        }
    }
}
