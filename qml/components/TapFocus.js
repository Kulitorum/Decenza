.pragma library

// Runs `action`, which takes focus from a text field, for a control that can lie over that field.
//
// QTBUG-146020: a tap inside a focused field queues an iOS block that crashes if the field has
// lost focus before it runs (Qt 6.12.1 qtbase/src/plugins/platforms/ios/qiostextinputoverlay.mm:986),
// so the action waits for the next event pass. Once Qt fixes it, call `action()` directly.
function leaveField(action) {
    Qt.callLater(action)
}
