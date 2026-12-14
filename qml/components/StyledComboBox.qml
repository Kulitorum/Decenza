import QtQuick
import QtQuick.Controls
import Decenza

ComboBox {
    id: control

    implicitWidth: Theme.scaled(100)
    implicitHeight: Theme.scaled(36)

    // The field label, so TalkBack announces it rather than the selected value.
    property string accessibleLabel: ""

    // Optional function(index) → string, shown in the dialog instead of textAt(i).
    property var textFunction: null

    // Dialog text for blank items, e.g. "(None)".
    property string emptyItemText: ""

    contentItem: Text {
        text: control.displayText
        font: Theme.bodyFont
        color: control.enabled ? Theme.textColor : Theme.textSecondaryColor
        leftPadding: Theme.scaled(10)
        rightPadding: Theme.scaled(30)
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        Accessible.ignored: true
    }

    indicator: Text {
        x: control.width - width - Theme.scaled(10)
        y: control.height / 2 - height / 2
        text: "\u25BC"
        font.pixelSize: Theme.scaled(10)
        color: control.enabled ? Theme.textSecondaryColor : Qt.darker(Theme.textSecondaryColor, 1.5)
        Accessible.ignored: true
    }

    background: Rectangle {
        implicitHeight: Theme.scaled(36)
        color: control.enabled ? Qt.rgba(1, 1, 1, 0.1) : Qt.rgba(0.5, 0.5, 0.5, 0.1)
        radius: Theme.scaled(8)
        border.color: control.activeFocus ? Theme.primaryColor : "transparent"
        border.width: control.activeFocus ? 1 : 0
    }

    // Suppressed: a Dialog replaces the native popup.
    popup: Popup {
        width: 0
        height: 0
        visible: false
    }

    // Unused, but required by ComboBox.
    delegate: ItemDelegate {
        width: 0
        height: 0
    }

    Accessible.role: Accessible.ComboBox
    Accessible.name: control.accessibleLabel || control.displayText
    Accessible.focusable: true
    Accessible.onPressAction: if (!selectionDialog.visible) selectionDialog.open()

    onVisibleChanged: if (!visible) selectionDialog.close()

    Keys.onSpacePressed: if (!selectionDialog.visible) selectionDialog.open()
    Keys.onReturnPressed: if (!selectionDialog.visible) selectionDialog.open()
    Keys.onEnterPressed: if (!selectionDialog.visible) selectionDialog.open()

    MouseArea {
        anchors.fill: parent
        z: 100
        enabled: control.enabled
        cursorShape: Qt.PointingHandCursor
        Accessible.ignored: true

        onClicked: {
            if (!selectionDialog.visible) selectionDialog.open()
        }
    }

    // A plain JS array avoids model-type issues (QVariant wrapping, delegateModel).
    function _buildItemList() {
        var items = []
        for (let i = 0; i < control.count; i++) {
            items.push(control.textFunction ? control.textFunction(i) : control.textAt(i))
        }
        return items
    }

    SelectionDialog {
        id: selectionDialog
        title: control.accessibleLabel || control.displayText
        options: control._buildItemList()
        currentIndex: control.currentIndex
        emptyItemText: control.emptyItemText
        // Never `control.currentIndex = index`: it deletes the caller's binding, and a
        // reused dialog then shows a stale pick (comboboxselection.h).
        onSelected: function(index, value) {
            ComboBoxSelection.select(control, index)
            control.activated(index)
        }
    }
}
