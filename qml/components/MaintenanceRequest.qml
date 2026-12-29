pragma ComponentBehavior: Bound

import QtQml
import Decenza

// A page's requests to MaintenanceService: which one is on its way, and why the last one failed.
QtObject {
    id: request

    // Empty: none on its way.
    property string operation: ""
    property string error: ""

    property string _requestId: ""

    function submit(operation: string, args: var): void {
        const id = MaintenanceService.execute(operation, args ?? ({}))
        if (id === "") return
        request._requestId = id
        request.operation = operation
        request.error = ""
    }

    readonly property Connections _completion: Connections {
        target: MaintenanceService
        function onOperationCompleted(requestId, operation, success, result, reason, revision) {
            if (request._requestId === "" || requestId !== request._requestId) return
            request._requestId = ""
            request.operation = ""
            if (!success)
                request.error = reason === "notReady" || reason === "conflict"
                    ? TranslationManager.translate("maintenance.notReady", "The machine was not ready. Wait a moment, then try again.")
                    : TranslationManager.translate("maintenance.operationFailed", "The machine could not start this maintenance action.")
                      + " (" + reason + ")"
            request.finished(operation, success, result)
        }
    }

    signal finished(string operation, bool success, var result)
}
