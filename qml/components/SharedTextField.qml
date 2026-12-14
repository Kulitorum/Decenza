import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material

TextField {
    id: control

    required property FormControlStyle controlStyle

    // Disappears on focus or text, with no floating animation.
    property string placeholder: ""
    // Overrides placeholder for screen readers.
    property string accessibleName: ""
    property color fieldColor: controlStyle.insetBackgroundColor

    property bool accessibilityMode: false
    readonly property bool _accessibilityMode: accessibilityMode
    property bool _a11yActivated: false

    signal keyboardShowRequested()
    signal keyboardHideRequested()

    // Subproperties, so callers can override one without competing with a whole-font binding.
    font.family: controlStyle.font.family
    font.pixelSize: controlStyle.font.pixelSize
    font.bold: controlStyle.font.bold
    font.italic: controlStyle.font.italic
    font.letterSpacing: controlStyle.font.letterSpacing
    color: controlStyle.textColor
    placeholderText: ""  // Disable Material's floating placeholder.
    activeFocusOnTab: true

    Accessible.role: Accessible.EditableText
    Accessible.name: accessibleName || placeholder || placeholderText
    // Never hand a masked password to a screen reader.
    Accessible.description: echoMode === TextInput.Normal ? text : ""
    Accessible.focusable: true

    // In accessibility mode only this double-tap shows the keyboard, not TalkBack
    // explore-by-touch focus.
    Accessible.onPressAction: {
        if (control._accessibilityMode)
            control._a11yActivated = true
        // Outside accessibility mode too, so VoiceOver and switch access still activate it.
        control.forceActiveFocus()
        control.keyboardShowRequested()
    }

    // Suppress the input method when screen-reader exploration moves focus here.
    // Connections lets a consumer keep its own onActiveFocusChanged handler.
    Connections {
        target: control
        function onActiveFocusChanged() {
            if (control.activeFocus && control._accessibilityMode && !control._a11yActivated)
                control.keyboardHideRequested()
            if (!control.activeFocus)
                control._a11yActivated = false
        }
    }

    // The Wasm accessibility bridge needs ValueChanged for programmatic text
    // changes as well as edits; Qt 6.12's own TextUpdated event is not handled
    // by its editable-text bridge (QTBUG-151711, fixed in 6.12.2). Wait for displayTextChanged: textChanged
    // precedes the accessible display-value update (qtdeclarative/src/quick/
    // items/qquicktextinput.cpp:3818-3824,3064-3077). Native is a no-op here.
    Connections {
        target: control
        function onDisplayTextChanged() {
            AccessibleValueChange.notifyTextValueChanged(control)
        }
    }

    // Disables Material's floating label.
    Material.containerStyle: Material.Outlined

    // The 8px insets land the implicit height at ~36, matching ValueInput,
    // SuggestionField and StyledComboBox.
    leftPadding: controlStyle.scaled(12)
    rightPadding: controlStyle.scaled(12)
    topPadding: controlStyle.scaled(8)
    bottomPadding: controlStyle.scaled(8)

    Keys.onReturnPressed: function(event) {
        control.focus = false
        control.keyboardHideRequested()
    }
    Keys.onEnterPressed: function(event) {
        control.focus = false
        control.keyboardHideRequested()
    }

    background: Rectangle {
        color: control.fieldColor
        radius: control.controlStyle.scaled(8)
        border.color: control.activeFocus ? control.controlStyle.primaryColor
                                          : control.controlStyle.textSecondaryColor
        border.width: 1

        // Decorative placeholder; accessible label is on the TextField itself.
        Text {
            Accessible.ignored: true
            anchors.fill: parent
            anchors.leftMargin: control.leftPadding
            anchors.rightMargin: control.rightPadding
            verticalAlignment: Text.AlignVCenter
            text: control.placeholder || control.placeholderText
            color: control.controlStyle.textSecondaryColor
            font: control.controlStyle.font
            elide: Text.ElideRight
            visible: !control.text && !control.activeFocus
        }
    }
}
