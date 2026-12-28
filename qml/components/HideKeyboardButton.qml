import QtQuick
import Decenza
import "TapFocus.js" as TapFocus

// Circular button to dismiss the soft keyboard inside modal dialogs.
// The global hide-keyboard button in main.qml is behind the modal overlay
// and can't be tapped, so modal dialogs with text inputs need their own.
//
// Place inside a dialog header or content area, anchored to a right edge.
Rectangle {
    id: root

    width: Theme.scaled(36)
    height: Theme.scaled(36)
    radius: Theme.scaled(18)
    color: Theme.primaryColor
    visible: _hasTextInputFocus && (Qt.platform.os === "android" || Qt.platform.os === "ios")

    // Window.window is reactive in Qt 6 (windowChanged + activeFocusItemChanged).
    property bool _hasTextInputFocus: {
        var item = root.Window.window ? root.Window.window.activeFocusItem : null
        if (!item) return false
        return "cursorPosition" in item
    }

    Accessible.ignored: true

    ThemedIcon {
        anchors.centerIn: parent
        source: "qrc:/icons/hide-keyboard.svg"
        iconSize: Theme.scaled(20)
        color: Theme.primaryContentColor
        Accessible.ignored: true
    }

    AccessibleMouseArea {
        anchors.fill: parent
        accessibleName: TranslationManager.translate("main.hidekeyboard", "Hide keyboard")
        accessibleItem: root
        onAccessibleClicked: {
            // Must clear focus BEFORE hiding keyboard, otherwise
            // KeyboardAwareContainer sees focus + no keyboard and reopens it
            TapFocus.leaveField(function() {
                var window = root.Window.window
                if (window && window.activeFocusItem)
                    window.activeFocusItem.focus = false
                Keyboard.hide()
            })
        }
    }
}
