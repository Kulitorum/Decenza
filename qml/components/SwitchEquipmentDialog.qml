import QtQuick
import Decenza

// The browser host uses SharedEquipmentDialog too; this only binds app services and theme.
SharedEquipmentDialog {
    id: root

    SharedEquipmentUiBackend { id: equipmentBackend }
    NativeEquipmentDialogStyle { id: nativeStyle }
    NativeEquipmentDialogText { id: nativeStrings }

    backend: equipmentBackend
    equipmentStyle: nativeStyle
    strings: nativeStrings
    logName: "SwitchEquipmentDialog"
    onLogShown: function(name) {
        WebDebugLogger.info("App", "Popup", name + " dialog shown")
    }
}
