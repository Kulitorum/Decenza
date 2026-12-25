pragma ComponentBehavior: Bound

import QtQml
import Decenza

// One request at a time to a feature of the connected machine. The values shown are always the
// machine's own: a request ends once it has reported what it now holds.
QtObject {
    id: action

    required property string feature
    // Empty while the connected machine does not have it.
    readonly property var snapshot: MachineFeaturesService.snapshot[feature] ?? ({})
    // A ValueInput enables on this, not `ready`, and binds its `saving` to `busy`.
    readonly property bool connected: MachineFeaturesService.ready
    readonly property bool busy: _requestId.length > 0
    readonly property bool ready: connected && !busy

    property string _requestId: ""
    property string _operation: ""
    property var _arguments: ({})

    // What was submitted while it is on its way, so a control does not jump back in between.
    function displayedValue(operation: string, name: string, machineValue: var): var {
        return busy && _operation === operation ? _arguments[name] : machineValue
    }

    function submit(operation: string, args: var): void {
        if (ready) _send(operation, args)
    }

    // Takes the place of a request still on its way: a stop must not wait for a start.
    function submitNow(operation: string, args: var): void {
        if (connected) _send(operation, args)
    }

    function _send(operation: string, args: var): void {
        _operation = operation
        _arguments = args
        _requestId = MachineFeaturesService.execute(feature, operation, args)
    }

    readonly property Connections _completion: Connections {
        target: MachineFeaturesService
        function onOperationCompleted(requestId, operation, success, result, reason) {
            if (requestId !== action._requestId) return
            action._requestId = ""
            if (!success)
                action.failed(TranslationManager.translate("machineFeature.notTaken",
                    "The machine did not take the change. What it holds is shown."))
        }
    }

    signal failed(string message)
}
