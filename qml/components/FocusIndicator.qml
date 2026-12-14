import QtQuick
import QtQuick.Templates as T
import Decenza

Rectangle {
    id: focusIndicator

    // A Control, for visualFocus.
    property T.Control targetItem: parent as T.Control

    // The control's radius lives on its `background`, not on the control, so callers pass it.
    // Adding focusMargin (the ring's inflation) keeps a circle circular.
    property real targetRadius: 0

    anchors.fill: parent
    anchors.margins: -Theme.focusMargin

    // Keyboard focus only, as a browser's :focus-visible: Qt sets visualFocus when
    // focus arrived by Tab, Backtab or a shortcut (qquickcontrol.cpp:124-127,
    // 1433-1437), so a page's initial forceActiveFocus() draws no ring for
    // mouse and touch users. Key handlers that move focus pass Qt.TabFocusReason.
    // With a screen reader on, any focus shows. Users must not override `visible`.
    visible: focusIndicator.targetItem.visualFocus === true
             || (focusIndicator.targetItem.activeFocus && AccessibilityManager.enabled)
    color: "transparent"
    border.width: Theme.focusBorderWidth
    border.color: Theme.focusColor
    radius: focusIndicator.targetRadius > 0 ? focusIndicator.targetRadius + Theme.focusMargin : 4

    SequentialAnimation on border.color {
        running: focusIndicator.visible
        loops: Animation.Infinite

        ColorAnimation {
            to: Qt.lighter(Theme.primaryColor, 1.3)
            duration: 500
        }
        ColorAnimation {
            to: Theme.primaryColor
            duration: 500
        }
    }
}
