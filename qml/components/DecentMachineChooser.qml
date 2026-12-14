import QtQuick
import Decenza

// The machine picker for an account link, shared by the native and browser shells.
SelectionDialog {
    id: chooser
    property var serials: []
    signal serialChosen(string serial)

    title: TranslationManager.translate("decent.machine.chooseTitle", "Which Decent machine is this?")

    function openWith(serialValues, displayLabels) {
        serials = serialValues || []
        options = displayLabels || []
        open()
    }

    onSelected: function(index, value) {
        if (index >= 0 && index < serials.length)
            serialChosen(serials[index])
    }
}
