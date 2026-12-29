import QtQuick
import QtTest
import Decenza 1.0

TestCase {
    id: testCase
    name: "MqttPublishingDialog"
    when: windowShown
    visible: true
    width: 740
    height: 540
    property string saved: "machine"
    property int writes: 0

    TextInput { id: editor; echoMode: TextInput.Password }
    QtObject {
        id: mockService
        property bool ready: true
        property int revision: 1
        property string lastOperation
        property var lastArguments
        property int count: 0
        signal operationCompleted(string requestId, string operation, bool success,
                                  var result, string reason, int revision)
        function execute(operation, args, expectedRevision) {
            testCase.compare(expectedRevision, revision)
            lastOperation = operation
            lastArguments = args
            return String(++count)
        }
        function finish(success, reconnecting) {
            if (success) ++revision
            operationCompleted(String(count), lastOperation, success, {reconnecting: !!reconnecting}, success ? "" : "staleSnapshot", revision)
        }
    }
    MqttSettingsRequests {
        id: requests
        service: mockService
        passwordField: editor
    }

    function test_passwordAlreadyReconnected() {
        editor.text = "replacement"
        requests.startConnection(false)
        const before = mockService.count
        mockService.finish(true, true)
        compare(mockService.count, before)
        compare(editor.text, "")
        verify(!requests.busy)
    }

    function test_replaceBeforeConnecting() {
        editor.text = "replacement"
        requests.send("publishDiscovery", {})
        mockService.finish(true)
        compare(editor.text, "replacement")
        requests.startConnection(false)
        compare(mockService.lastArguments.name, "mqttPassword")
        compare(mockService.lastArguments.value, "replacement")
        const before = mockService.count
        mockService.finish(false)
        compare(mockService.count, before)
        compare(editor.text, "replacement")
        requests.startConnection(false)
        mockService.finish(true)
        compare(editor.text, "")
        compare(mockService.lastOperation, "connectToBroker")
        verify(mockService.lastArguments.value === undefined)
        mockService.finish(true)
        verify(!requests.busy)
    }

    function test_enableDuringPasswordSave() {
        editor.text = "new"
        requests.send("setPreference", { name: "mqttPassword", value: editor.text })
        requests.startConnection(true)
        compare(mockService.lastArguments.name, "mqttPassword")
        mockService.finish(true)
        compare(editor.text, "")
        compare(mockService.lastArguments.name, "mqttEnabled")
        compare(mockService.lastArguments.value, true)
        mockService.finish(true)
        verify(!requests.busy)
    }

    MqttPublishingDialog {
        id: dialog
        keys: ["machine", "battery", "coffee", "brews"]
        defaults: ["machine", "battery"]
        selection: testCase.saved
        canSave: true
        onAccepted: {
            testCase.saved = draft.join(",")
            ++testCase.writes
        }
    }

    function test_staleSelection() {
        const previous = saved
        const before = writes
        dialog.open()
        tryCompare(dialog, "opened", true)
        mouseClick(findChild(dialog.contentItem, "mqtt.categories.all"))
        saved = "battery"
        verify(!findChild(dialog.contentItem, "common.save").enabled)
        mouseClick(findChild(dialog.contentItem, "common.cancel"))
        tryCompare(dialog, "visible", false)
        compare(writes, before)
        saved = previous
    }

    function test_draftAndSave() {
        dialog.open()
        tryCompare(dialog, "opened", true)
        const coffee = findChild(dialog.contentItem, "mqtt_coffee")
        verify(!coffee.checked)
        mouseClick(findChild(dialog.contentItem, "mqtt.categories.all"))
        verify(coffee.checked)
        mouseClick(findChild(dialog.contentItem, "common.cancel"))
        tryCompare(dialog, "visible", false)
        compare(writes, 0)
        dialog.open()
        tryCompare(dialog, "opened", true)
        verify(!coffee.checked)
        mouseClick(findChild(dialog.contentItem, "mqtt.categories.defaults"))
        verify(findChild(dialog.contentItem, "mqtt_battery").checked)
        mouseClick(coffee)
        compare(writes, 0)
        mouseClick(findChild(dialog.contentItem, "common.save"))
        tryCompare(dialog, "visible", false)
        compare(writes, 1)
        compare(saved, "machine,battery,coffee")
    }
}
