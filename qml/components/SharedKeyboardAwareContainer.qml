import QtQuick
// Shifts content up when a tracked text field has focus. Uses focus state,
// not Qt.inputMethod, which is unreliable on Android.

Item {
    id: root
    required property SharedKeyboardInteraction keyboardInteraction
    clip: true

    property var textFields: []

    // Scrolled on Android, where adjustPan can't scroll inside Flickables.
    property Flickable targetFlickable: null

    // Set inside a Dialog/Popup, where Android adjustPan doesn't work.
    property bool inOverlay: false

    property real keyboardOffset: 0

    // For Flickable contentHeight bindings; set only in overlay mode.
    property real estimatedKeyboardHeight: 0

    property bool textFieldFocused: false

    default property alias content: contentContainer.data

    function hasActiveFocus() {
        for (let i = 0; i < textFields.length; i++) {
            if (textFields[i] && textFields[i].activeFocus)
                return true
        }
        return false
    }

    function getActiveFocusField() {
        for (let i = 0; i < textFields.length; i++) {
            if (textFields[i] && textFields[i].activeFocus)
                return textFields[i]
        }
        return null
    }

    function dismissTextInput() {
        var field = getActiveFocusField()
        if (field) {
            keyboardInteraction.commitRequested()
            field.focus = false
            keyboardInteraction.hideRequested()
        }
    }

    function updateKeyboardOffset() {
        var focusedField = getActiveFocusField()
        if (!focusedField) {
            keyboardOffset = 0
            return
        }

        // Android's adjustPan already avoids the keyboard, so shifting too would
        // double-shift. It can't scroll a Flickable or reach the Qt overlay.
        if (Qt.platform.os === "android" && !inOverlay) {
            if (targetFlickable)
                ensureFieldVisibleInFlickable(focusedField)
            keyboardOffset = 0
            return
        }

        var kbHeight = keyboardInteraction.keyboardHeight
        if (kbHeight <= 0) {
            if (Qt.platform.os === "android" || Qt.platform.os === "ios")
                kbHeight = root.height * 0.5
            else
                kbHeight = 0
        }

        if (kbHeight <= 0) {
            keyboardOffset = 0
            return
        }

        // Scroll the overlay's Flickable rather than moving the dialog.
        if (inOverlay && targetFlickable) {
            keyboardOffset = 0
            estimatedKeyboardHeight = kbHeight
            // mapToItem for both edges handles scaled parents.
            let overlayFieldTop = focusedField.mapToItem(targetFlickable.contentItem, 0, 0)
            let overlayFieldBottom = focusedField.mapToItem(targetFlickable.contentItem, 0, focusedField.height)
            let overlayMargin = 20
            let overlayVisibleHeight = root.height - kbHeight
            let overlayMaxContentY = Math.max(0, targetFlickable.contentHeight - targetFlickable.height)
            if (overlayFieldBottom.y + overlayMargin > targetFlickable.contentY + overlayVisibleHeight) {
                targetFlickable.contentY = Math.min(
                    overlayFieldBottom.y + overlayMargin - overlayVisibleHeight, overlayMaxContentY)
            }
            return
        }

        var visibleBottom = root.height - kbHeight

        // Undo the current shift.
        var fieldPos = focusedField.mapToItem(root, 0, 0)
        var fieldBottomOriginal = fieldPos.y + focusedField.height + keyboardOffset
        var margin = root.height * 0.05

        keyboardOffset = Math.max(0, fieldBottomOriginal - visibleBottom + margin)
    }

    function ensureFieldVisibleInFlickable(field) {
        if (!targetFlickable) return

        var fieldPos = field.mapToItem(targetFlickable.contentItem, 0, 0)
        var fieldBottom = fieldPos.y + field.height

        // Android only: adjustPan already accounts for the keyboard height.
        var visibleHeight = targetFlickable.height
        var margin = 20
        var maxContentY = Math.max(0, targetFlickable.contentHeight - targetFlickable.height)

        if (fieldPos.y < targetFlickable.contentY + margin) {
            targetFlickable.contentY = Math.max(0, fieldPos.y - margin)
        }
        else if (fieldBottom + margin > targetFlickable.contentY + visibleHeight) {
            targetFlickable.contentY = Math.min(
                fieldBottom + margin - visibleHeight, maxContentY)
        }
    }

    onTextFieldsChanged: {
        for (let i = 0; i < textFields.length; i++) {
            textFields[i].activeFocusChanged.connect(_updateFocusState)
        }
    }

    function _updateFocusState() {
        var wasFocused = textFieldFocused
        textFieldFocused = hasActiveFocus()

        if (textFieldFocused) {
            updateKeyboardOffset()
        } else if (wasFocused) {
            // Deferred: Qt fires activeFocusChanged(false) on the old field
            // before (true) on the new one, and an immediate reset shrinks the
            // Flickable's contentHeight and clamps contentY between fields.
            Qt.callLater(function() {
                if (!hasActiveFocus()) {
                    keyboardOffset = 0
                    estimatedKeyboardHeight = 0
                }
            })
        }
    }

    Item {
        id: contentContainer
        width: parent.width
        height: parent.height
        y: -root.keyboardOffset

        // Observe taps without stealing them from buttons or other controls.
        TapHandler {
            id: dismissTap
            parent: root.targetFlickable || contentContainer
            onTapped: function(eventPoint) {
                var focusedField = root.getActiveFocusField()
                if (focusedField) {
                    let position = dismissTap.parent.mapToItem(focusedField, eventPoint.position.x, eventPoint.position.y)
                    if (focusedField.contains(position))
                        return
                    root.dismissTextInput()
                }
            }
        }

        Behavior on y {
            NumberAnimation { duration: 250; easing.type: Easing.OutQuad }
        }
    }
}
