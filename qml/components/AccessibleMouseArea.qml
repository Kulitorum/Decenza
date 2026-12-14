import QtQuick
import Decenza

// MouseArea with accessibility support:
// - Normal mode: single tap activates, double-tap for special action
// - Accessibility mode: first tap announces, tap-again activates, quick double-tap for special action

MouseArea {
    id: root

    required property string accessibleName

    // The item tracked for "tap again to activate".
    property var accessibleItem: parent

    // Accessible.CheckBox for toggles.
    property int accessibleRole: Accessible.Button

    property bool accessibleChecked: false

    Accessible.role: root.accessibleRole
    Accessible.name: root.accessibleName
    Accessible.checked: root.accessibleChecked
    Accessible.focusable: true

    Accessible.onPressAction: {
        root.accessibleClicked()
    }
    // VoiceOver's press on a CheckBox, RadioButton or Switch role arrives as the TOGGLE
    // action, not press (qtbase/src/plugins/platforms/cocoa/qcocoaaccessibility.mm:336-341).
    Accessible.onToggleAction: root.accessibleClicked()

    // Clear lastAnnouncedItem so it cannot dangle (crash)
    Component.onDestruction: {
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null &&
            AccessibilityManager.lastAnnouncedItem === accessibleItem) {
            AccessibilityManager.lastAnnouncedItem = null
        }
    }

    property bool supportLongPress: false

    property bool supportDoubleClick: false

    // ms
    property int longPressInterval: 500

    // ms
    property int doubleClickInterval: 300

    property bool _longPressTriggered: false
    property bool _isPressed: false
    property real _lastTapTime: 0

    readonly property bool isPressed: _isPressed

    signal accessibleClicked()        // normal mode, or 2nd tap in a11y mode
    signal accessibleDoubleClicked()
    signal accessibleLongPressed()

    cursorShape: Qt.PointingHandCursor

    Timer {
        id: longPressTimer
        interval: root.longPressInterval
        onTriggered: {
            if (root.supportLongPress) {
                root._longPressTriggered = true
                root.accessibleLongPressed()
            }
        }
    }

    // Holds a single tap in normal mode until a double-tap is ruled out
    Timer {
        id: singleTapTimer
        interval: root.doubleClickInterval
        onTriggered: {
            root.accessibleClicked()
        }
    }

    onPressed: {
        _longPressTriggered = false
        _isPressed = true
        if (supportLongPress) {
            longPressTimer.start()
        }
    }

    onReleased: (mouse) => {
        longPressTimer.stop()
        _isPressed = false

        // A press that slid off the area is not a tap: isClick is false once it left
        // (qquickmousearea.cpp:1254, the same test clicked() uses).
        if (_longPressTriggered || !mouse.isClick) {
            return
        }

        var now = Date.now()
        var timeSinceLastTap = now - _lastTapTime
        var isDoubleTap = timeSinceLastTap < doubleClickInterval && timeSinceLastTap > 50  // > 50ms to avoid bounce
        _lastTapTime = now

        var accessibilityMode = typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled

        if (accessibilityMode) {
            // First tap announces, a second tap on the same item activates, so blind
            // users can explore without triggering actions
            if (isDoubleTap && supportDoubleClick) {
                singleTapTimer.stop()
                accessibleDoubleClicked()
            } else if (AccessibilityManager.lastAnnouncedItem === accessibleItem) {
                accessibleClicked()
            } else {
                AccessibilityManager.lastAnnouncedItem = accessibleItem
                AccessibilityManager.announce(root.accessibleName)
            }
        } else {
            if (isDoubleTap && supportDoubleClick) {
                singleTapTimer.stop()
                accessibleDoubleClicked()
            } else if (supportDoubleClick) {
                singleTapTimer.restart()
            } else {
                accessibleClicked()
            }
        }
    }

    onCanceled: {
        longPressTimer.stop()
        singleTapTimer.stop()
        _isPressed = false
    }
}
