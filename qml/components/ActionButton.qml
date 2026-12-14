// `layer.effect` declares an inline component, so this file's ids are not statically
// resolvable inside it without this pragma. No delegate here takes a model role.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Templates as T
import QtQuick.Effects
import Decenza

// Templates.Button, not Controls.Button: a style's Button.qml is a composite type
// qmlcachegen cannot walk, so every binding on this type would lose AOT compilation.
T.Button {
    id: control

    property string iconSource: ""
    property color backgroundColor: Theme.primaryColor
    property int iconSize: Theme.scaled(48)

    property string translationKey: ""
    property string translationFallback: ""

    property string accessibleDescriptionKey: "actionbutton.description.default"
    property string accessibleDescriptionFallback: "Tap to select preset. Long-press for more options."

    // Set true when onDoubleClicked is connected; single taps then wait out the double-tap window
    property bool supportDoubleClick: false

    text: translationKey !== "" ? _computedText : ""
    readonly property string _computedText: TranslationManager.translate(control.translationKey, control.translationFallback)

    readonly property string _computedAccessibleDescription: TranslationManager.translate(control.accessibleDescriptionKey, control.accessibleDescriptionFallback)

    property bool _isPressed: false

    focusPolicy: Qt.StrongFocus
    activeFocusOnTab: true

    Accessible.role: Accessible.Button
    Accessible.name: control.text + ". " + control._computedAccessibleDescription
    Accessible.focusable: true
    Accessible.onPressAction: {
        if (control.enabled) {
            control.clicked()
        }
    }

    implicitWidth: Theme.scaled(150)
    implicitHeight: Theme.scaled(120)

    // Insets and padding from qtdeclarative/src/quickcontrols/material/Button.qml, which a
    // Templates root no longer inherits (left/right are Material's values for a non-flat
    // button with text and no icon.source). The padding is inert under centerIn.
    topInset: 6
    bottomInset: 6
    verticalPadding: 14
    leftPadding: 24
    rightPadding: 24

    contentItem: Column {
        spacing: Theme.scaled(10)
        anchors.centerIn: parent
        anchors.verticalCenterOffset: Theme.scaled(4)

        Item {
            anchors.horizontalCenter: parent.horizontalCenter
            width: iconImage.paintedWidth
            height: control.iconSize
            visible: control.iconSource !== ""

            Image {
                id: iconImage
                anchors.centerIn: parent
                source: control.iconSource
                height: control.iconSize
                sourceSize.height: control.iconSize * 2
                fillMode: Image.PreserveAspectFit
                opacity: control.enabled ? 1.0 : 0.5
                Accessible.ignored: true

                layer.enabled: true
                layer.smooth: true
                layer.effect: MultiEffect {
                    colorization: 1.0
                    colorizationColor: control._contentColor
                }
            }
        }

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: control.text
            color: control.enabled ? control._contentColor : Theme.textSecondaryColor
            font: Theme.bodyFont
            Accessible.ignored: true
        }
    }

    readonly property color _effectiveBackground: control.backgroundColor
    readonly property color _contentColor: Theme.contentColorOn(_effectiveBackground, Theme.actionButtonContentColor)

    background: Rectangle {
        radius: Theme.buttonRadius
        color: {
            if (!control.enabled) return Theme.buttonDisabled
            if (control._isPressed) return Qt.darker(control._effectiveBackground, 1.2)
            if (control.hovered || control.activeFocus) return Qt.lighter(control._effectiveBackground, 1.1)
            return control._effectiveBackground
        }

        // Focus indicator
        Rectangle {
            anchors.fill: parent
            anchors.margins: -Theme.focusMargin
            visible: control.activeFocus
            color: "transparent"
            border.width: Theme.focusBorderWidth
            border.color: Theme.focusColor
            radius: parent.radius + Theme.focusMargin
        }

        Behavior on color {
            ColorAnimation { duration: 100 }
        }
    }

    // Clear lastAnnouncedItem so it cannot dangle (crash)
    Component.onDestruction: {
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null &&
            AccessibilityManager.lastAnnouncedItem === control) {
            AccessibilityManager.lastAnnouncedItem = null
        }
    }

    // WithinBounds takes an exclusive grab, blocking Button's own click emission.
    // Without exclusiveSignals a double-tap fires singleTapped for tap 1 as well.
    TapHandler {
        enabled: control.enabled
        longPressThreshold: 0.5
        gesturePolicy: TapHandler.WithinBounds
        exclusiveSignals: TapHandler.SingleTap | TapHandler.DoubleTap
        cursorShape: Qt.PointingHandCursor

        // TapHandler does not suppress tapped/singleTapped after longPressed.
        property bool _longPressTriggered: false

        onPressedChanged: {
            control._isPressed = pressed
            if (!pressed) _longPressTriggered = false
        }

        onLongPressed: {
            _longPressTriggered = true
            var accessibilityMode = typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled
            if (accessibilityMode)
                control.doubleClicked()
            else
                control.pressAndHold()
        }

        onTapped: function(eventPoint, button) {
            if (_longPressTriggered) return
            var accessibilityMode = typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled
            if (accessibilityMode) {
                // First tap announces, second activates. No double-tap detection:
                // TalkBack's own double-tap gesture would be misread as one.
                if (AccessibilityManager.lastAnnouncedItem === control) {
                    control.clicked()
                } else {
                    AccessibilityManager.lastAnnouncedItem = control
                    AccessibilityManager.announce(control.text + ". " + control._computedAccessibleDescription)
                }
                return
            }
            // With double-click support, onSingleTapped / onDoubleTapped decide.
            if (!control.supportDoubleClick)
                control.clicked()
        }

        onSingleTapped: function(eventPoint, button) {
            if (_longPressTriggered || !control.supportDoubleClick) return
            var accessibilityMode = typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled
            if (!accessibilityMode)
                control.clicked()
        }

        onDoubleTapped: function(eventPoint, button) {
            if (_longPressTriggered || !control.supportDoubleClick) return
            var accessibilityMode = typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled
            if (!accessibilityMode)
                control.doubleClicked()
        }
    }

    Keys.onReturnPressed: {
        control.clicked()
    }

    Keys.onEnterPressed: {
        control.clicked()
    }

    Keys.onSpacePressed: {
        control.clicked()
    }

    // Shift+Enter for long-press action
    Keys.onPressed: function(event) {
        if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) &&
            (event.modifiers & Qt.ShiftModifier)) {
            control.pressAndHold()
            event.accepted = true
        }
    }

    onActiveFocusChanged: {
        if (activeFocus && typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
            if (!control._isPressed) {
                AccessibilityManager.lastAnnouncedItem = control
                AccessibilityManager.announce(control.text)
            }
        }
    }
}
