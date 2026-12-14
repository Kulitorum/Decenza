import QtQuick
import Decenza

MouseArea {
    id: root

    required property string accessibleName

    // Read after the name, e.g. "Tap to toggle presets. Double-tap or long-press to
    // select profile."
    property string accessibleDescription: ""

    // The item tracked for "tap again to activate".
    property var accessibleItem: parent

    // False means accessibleLongPressed never fires, so a handler declared without
    // it is dead code that looks live (gated by tst_customwidgethtml). A widget whose
    // tap is the only route to its page must not set it unconditionally: a slow press
    // would swallow the tap.
    property bool supportLongPress: false

    // Adds a delay to single taps.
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

    Accessible.role: Accessible.Button
    Accessible.name: root.accessibleName
    Accessible.description: root.accessibleDescription
    Accessible.focusable: true

    Accessible.onPressAction: {
        root.accessibleClicked()
    }

    // Clear lastAnnouncedItem so it cannot dangle (crash)
    Component.onDestruction: {
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null &&
            AccessibilityManager.lastAnnouncedItem === accessibleItem) {
            AccessibilityManager.lastAnnouncedItem = null
        }
    }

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

    onPressed: function(mouse) {
        _longPressTriggered = false
        _isPressed = true
        if (supportLongPress) {
            longPressTimer.start()
        }
        // Keep it from reaching a Button underneath
        mouse.accepted = true
    }

    onReleased: function(mouse) {
        longPressTimer.stop()
        _isPressed = false

        // A press that slid off the area is not a tap (see AccessibleMouseArea).
        if (_longPressTriggered || !mouse.isClick) {
            return
        }

        var now = Date.now()
        var timeSinceLastTap = now - _lastTapTime
        var isDoubleTap = timeSinceLastTap < doubleClickInterval && timeSinceLastTap > 50  // > 50ms to avoid bounce
        _lastTapTime = now

        var accessibilityMode = typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled

        if (accessibilityMode) {
            // First tap announces, a second tap on the same item activates. No
            // double-tap detection here: TalkBack's "double-tap to activate" would be
            // misread as one, so screen reader users get secondary actions by long-press.
            if (AccessibilityManager.lastAnnouncedItem === accessibleItem) {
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
