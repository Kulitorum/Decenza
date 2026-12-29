import QtQuick

// A touch button can run without taking focus from the password editor.
// Keep the draft in the masked field until its own save succeeds.
Connections {
    required property var service
    target: service
    required property TextInput passwordField
    property string pendingId: ""
    property string pendingOperation: ""
    property bool savingPassword: false
    property string afterSave: ""
    property string errorReason: ""
    readonly property bool busy: pendingId.length > 0

    function send(operation: string, args: var): bool {
        if (!service.ready || busy) return false
        errorReason = ""
        pendingOperation = operation
        savingPassword = args.name === "mqttPassword"
        pendingId = service.execute(operation, args, service.revision)
        return true
    }

    function startConnection(enable: bool): void {
        if (passwordField.text.length > 0) {
            if (savingPassword || send("setPreference", { name: "mqttPassword", value: passwordField.text }))
                afterSave = enable ? "enable" : "connect"
            return
        }
        if (enable)
            send("setPreference", { name: "mqttEnabled", value: true })
        else
            send("connectToBroker", {})
    }

    function onOperationCompleted(requestId, operation, success, result, reason, revision) {
        if (requestId !== pendingId || operation !== pendingOperation) return
        const next = afterSave
        afterSave = ""
        if (savingPassword && success)
            passwordField.clear()
        savingPassword = false
        pendingOperation = ""
        pendingId = ""
        if (!success) {
            errorReason = reason.length > 0 ? reason : "failed"
            return
        }
        if (next.length > 0 && !result.reconnecting)
            startConnection(next === "enable")
    }
}
