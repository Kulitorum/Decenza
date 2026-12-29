import QtQuick
import QtQuick.Layouts
import QtQuick.Dialogs
import Decenza

KeyboardAwareContainer {
    id: homeAutomationTab
    enabled: !requests.busy
    textFields: [hostField, portField, usernameField, mqttPasswordEditor, baseTopicField, clientIdField]
    targetFlickable: mqttFlickable
    readonly property string operationError: requests.errorReason === "" ? ""
        : requests.errorReason === "invalidBaseTopic"
          ? TranslationManager.translate("mqtt.invalidBaseTopic", "Choose a base topic without +, # or null characters.")
          : requests.errorReason === "invalidCertificate"
          ? TranslationManager.translate("mqtt.caCertificateInvalid", "Not a PEM certificate, so it was not saved.")
          : TranslationManager.translate("settings.homeAutomation.saveFailed", "The setting could not be saved. Review the value and try again.")

    MqttSettingsRequests {
        id: requests
        service: MqttService
        passwordField: mqttPasswordEditor
    }

    function submitPreference(name: string, value: var, extraArguments: var): bool {
        const args = { name: name, value: value }
        if (extraArguments) {
            for (const key in extraArguments)
                args[key] = extraArguments[key]
        }
        return requests.send("setPreference", args)
    }

    function startConnection(enable: bool): void {
        Keyboard.commit()
        requests.startConnection(enable)
    }

    function value(name: string, fallback: var): var {
        return MqttService.snapshot[name] === undefined ? fallback : MqttService.snapshot[name]
    }

    MqttPublishingDialog {
        id: categoriesDialog
        SettingsSearch.overlay: true
        keys: homeAutomationTab.value("mqttCategoryKeys", [])
        defaults: homeAutomationTab.value("mqttCategoryDefaults", [])
        selection: homeAutomationTab.value("mqttCategories", "")
        canSave: MqttService.ready && !requests.busy
        onAccepted: {
            if (!conflict)
                homeAutomationTab.submitPreference("mqttCategories", draft.join(","))
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: Theme.scaled(15)

        // Left column: MQTT Configuration
        SettingsCard {
            searchId: "mqtt"
            title: TranslationManager.translate("mqtt.title", "MQTT")
            description: TranslationManager.translate("settings.search.mqttDesc", "Home automation broker connection")
            keywords: ["mqtt", "home", "assistant", "automation", "broker", "ha"]
            // The header scrolls with the content.
            showHeader: false
            fillContent: true
            Layout.fillWidth: false
            Layout.preferredWidth: Theme.scaled(300)

            Flickable {
                id: mqttFlickable
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentHeight: leftColumn.height
                clip: true

                ColumnLayout {
                    id: leftColumn
                    width: parent.width
                    spacing: Theme.scaled(10)

                    Tr {
                        key: "mqtt.title"
                        fallback: "MQTT"
                        color: Theme.textColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        font.bold: true
                    }

                    // Enable MQTT
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.rightMargin: Theme.scaled(5)

                        Tr {
                            key: "mqtt.enableMqtt"
                            fallback: "Enable MQTT"
                            color: Theme.textColor
                            font.pixelSize: Theme.captionFont.pixelSize
                            Layout.fillWidth: true
                        }

                        StyledSwitch {
                            accessibleName: TranslationManager.translate("mqtt.enableMqtt", "Enable MQTT")
                            checked: homeAutomationTab.value("mqttEnabled", false)
                            onToggled: {
                                if (checked) homeAutomationTab.startConnection(true)
                                else homeAutomationTab.submitPreference("mqttEnabled", false)
                            }
                        }
                    }

                    Tr {
                        key: "mqtt.description"
                        fallback: "Connect to an MQTT broker to publish telemetry and receive commands"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    Text {
                        visible: homeAutomationTab.operationError.length > 0 || !MqttService.ready
                        text: homeAutomationTab.operationError.length > 0
                            ? homeAutomationTab.operationError
                            : TranslationManager.translate("settings.homeAutomation.unavailable", "Home automation settings are not available from the connected host.")
                        color: Theme.errorColor
                        font.pixelSize: Theme.smallFont.pixelSize
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                        Accessible.role: Accessible.AlertMessage
                        Accessible.name: text
                    }

                    Tr {
                        visible: requests.busy
                        key: "common.saving"
                        fallback: "Saving…"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                    }

                    // Separator
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 1
                        color: Theme.borderColor
                    }

                    // Broker Host
                    Tr {
                        key: "mqtt.brokerHost"
                        fallback: "Broker Host"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                    }

                    StyledTextField {
                        id: hostField
                        accessibleName: TranslationManager.translate("mqtt.brokerHost", "Broker Host")
                        Layout.fillWidth: true
                        text: homeAutomationTab.value("mqttBrokerHost", "")
                        onEditingFinished: homeAutomationTab.submitPreference("mqttBrokerHost", text.trim())
                    }

                    // Port
                    Tr {
                        key: "mqtt.port"
                        fallback: "Port"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                    }

                    StyledTextField {
                        id: portField
                        accessibleName: TranslationManager.translate("mqtt.port", "Port")
                        Layout.fillWidth: true
                        text: homeAutomationTab.value("mqttBrokerPort", 1883)
                        inputMethodHints: Qt.ImhDigitsOnly
                        onEditingFinished: {
                            var port = parseInt(text)
                            if (!isNaN(port) && port > 0 && port <= 65535) {
                                homeAutomationTab.submitPreference("mqttBrokerPort", port)
                            }
                        }
                    }

                    // Encrypted connection (TLS)
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.rightMargin: Theme.scaled(5)

                        Tr {
                            key: "mqtt.useTls"
                            fallback: "Encrypted connection (TLS)"
                            color: Theme.textColor
                            font.pixelSize: Theme.captionFont.pixelSize
                            Layout.fillWidth: true
                        }

                        StyledSwitch {
                            accessibleName: TranslationManager.translate("mqtt.useTls", "Encrypted connection (TLS)")
                            checked: homeAutomationTab.value("mqttUseTls", false)
                            onToggled: {
                                // Follow the switch to the standard port, but leave a custom one alone.
                                const port = homeAutomationTab.value("mqttBrokerPort", 1883)
                                const recommendedPort = checked && port === 1883 ? 8883
                                    : !checked && port === 8883 ? 1883 : 0
                                homeAutomationTab.submitPreference("mqttUseTls", checked,
                                    recommendedPort > 0 ? { recommendedPort: recommendedPort } : {})
                            }
                        }
                    }

                    Tr {
                        visible: !homeAutomationTab.value("mqttUseTls", false)
                        key: "mqtt.unencryptedWarning"
                        fallback: "With TLS off, MQTT sends credentials and messages without encryption."
                        color: Theme.warningColor
                        font.pixelSize: Theme.smallFont.pixelSize
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    // CA certificate, for brokers with a self-signed certificate
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: homeAutomationTab.value("mqttUseTls", false)
                        spacing: Theme.scaled(4)

                        Tr {
                            key: "mqtt.caCertificate"
                            fallback: "CA certificate (optional)"
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.smallFont.pixelSize
                        }

                        Tr {
                            key: "mqtt.caCertificateHintFile"
                            fallback: "Only needed if your broker uses a self-signed certificate. Paste or load the CA certificate (PEM)."
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.smallFont.pixelSize
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }

                        ExpandableTextArea {
                            id: caField
                            Layout.fillWidth: true
                            accessibleName: TranslationManager.translate("mqtt.caCertificate", "CA certificate (optional)")
                            placeholderText: "-----BEGIN CERTIFICATE-----"
                            text: ""
                            property bool dirty: false
                            onTextChanged: if (activeFocus) dirty = true
                            property string loadError: ""
                            onEditingFinished: {
                                const pem = text.trim()
                                loadError = ""
                                if (dirty)
                                    dirty = !homeAutomationTab.submitPreference("mqttCaCertificate", pem)
                            }
                        }

                        AccessibleButton {
                            text: TranslationManager.translate("mqtt.caCertificateLoadFile", "Load from file")
                            accessibleName: TranslationManager.translate("mqtt.caCertificateLoadFileAccessible",
                                "Load the MQTT CA certificate from a PEM file")
                            enabled: !caFileReader.busy
                            onClicked: caFilePicker.open()
                        }
                        DecenzaFileDialog {
                            id: caFilePicker
                            title: TranslationManager.translate("mqtt.caCertificateSelectFile", "Select a CA certificate")
                            fileMode: FileDialog.OpenFile
                            nameFilters: ["Certificates (*.pem *.crt *.cer)"]
                            onAccepted: caFileReader.read(selectedFile)
                        }
                        LocalTextFileReader {
                            id: caFileReader
                            onFinished: function(success, text, reason) {
                                if (!success) {
                                    caField.loadError = reason === "fileTooLarge"
                                        ? TranslationManager.translate("mqtt.caCertificateTooLarge", "This file is too large to be a certificate.")
                                        : TranslationManager.translate("mqtt.caCertificateReadFailed", "The file could not be read (%1).").arg(reason)
                                    return
                                }
                                caField.text = text.trim()
                                const sent = homeAutomationTab.submitPreference("mqttCaCertificate", caField.text)
                                caField.dirty = !sent
                                caField.loadError = sent ? "" : TranslationManager.translate("mqtt.caCertificateNotSaved",
                                    "The certificate was not saved. Try again when Decenza is connected.")
                            }
                        }

                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: Theme.smallFont.pixelSize
                            color: caField.loadError ? Theme.errorColor : Theme.textSecondaryColor
                            text: {
                                if (caField.loadError)
                                    return caField.loadError
                                const summary = homeAutomationTab.value("mqttCaCertificateSummary", "")
                                return summary.length > 0
                                    ? TranslationManager.translate("mqtt.caCertificateLoaded", "Trusting: %1").arg(summary)
                                    : TranslationManager.translate("mqtt.caCertificateNone", "Using the system's trusted certificates.")
                            }
                            Accessible.role: Accessible.StaticText
                            Accessible.name: text
                        }

                        AccessibleButton {
                            visible: homeAutomationTab.value("mqttCaCertificateConfigured", false)
                            text: TranslationManager.translate("mqtt.caCertificateClear", "Clear certificate")
                            accessibleName: TranslationManager.translate("mqtt.caCertificateClearAccessible", "Clear the MQTT CA certificate")
                            onClicked: {
                                caField.loadError = ""
                                caField.text = ""
                                homeAutomationTab.submitPreference("mqttCaCertificate", "")
                            }
                        }
                    }

                    // Username
                    Tr {
                        key: "mqtt.username"
                        fallback: "Username (optional)"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                    }

                    StyledTextField {
                        id: usernameField
                        accessibleName: TranslationManager.translate("mqtt.username", "Username (optional)")
                        Layout.fillWidth: true
                        text: homeAutomationTab.value("mqttUsername", "")
                        onEditingFinished: homeAutomationTab.submitPreference("mqttUsername", text)
                    }

                    // Password
                    Tr {
                        key: "mqtt.password"
                        fallback: "Password (optional)"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                    }

                    StyledTextField {
                        id: mqttPasswordEditor
                        accessibleName: TranslationManager.translate("mqtt.password", "Password (optional)")
                        Layout.fillWidth: true
                        text: ""
                        echoMode: TextInput.Password
                        onEditingFinished: if (text.length > 0) homeAutomationTab.submitPreference("mqttPassword", text)
                    }

                    Tr {
                        key: "settings.homeAutomation.passwordStatus"
                        fallback: homeAutomationTab.value("mqttPasswordConfigured", false) ? "A password is saved. Enter a new one to replace it." : "No password is saved."
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                        Layout.fillWidth: true
                    }

                    AccessibleButton {
                        visible: homeAutomationTab.value("mqttPasswordConfigured", false)
                        text: TranslationManager.translate("settings.homeAutomation.clearPassword", "Clear saved password")
                        accessibleName: TranslationManager.translate("settings.homeAutomation.clearPasswordAccessible", "Clear the saved MQTT password")
                        onClicked: homeAutomationTab.submitPreference("mqttPassword", "")
                    }

                    // Base Topic
                    Tr {
                        key: "mqtt.baseTopic"
                        fallback: "Base Topic"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                    }

                    StyledTextField {
                        id: baseTopicField
                        accessibleName: TranslationManager.translate("mqtt.baseTopic", "Base Topic")
                        Layout.fillWidth: true
                        text: homeAutomationTab.value("mqttBaseTopic", "")
                        onEditingFinished: homeAutomationTab.submitPreference("mqttBaseTopic", text)
                    }

                    // Client ID
                    Tr {
                        key: "mqtt.clientId"
                        fallback: "Client ID"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                    }

                    StyledTextField {
                        id: clientIdField
                        Layout.fillWidth: true
                        text: homeAutomationTab.value("mqttClientId", "")
                        // Empty would only regenerate a random one on the next connect.
                        onEditingFinished: if (text.trim().length > 0) homeAutomationTab.submitPreference("mqttClientId", text.trim())
                        accessibleName: TranslationManager.translate("mqtt.clientId", "Client ID")
                    }

                    // Home Assistant device ID
                    Tr {
                        key: "mqtt.deviceId"
                        fallback: "Home Assistant device ID"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(8)

                        Text {
                            Layout.fillWidth: true
                            text: homeAutomationTab.value("mqttDeviceId", "")
                            color: Theme.textColor
                            font.pixelSize: Theme.smallFont.pixelSize
                            elide: Text.ElideMiddle
                            Accessible.role: Accessible.StaticText
                            Accessible.name: TranslationManager.translate("mqtt.deviceId", "Home Assistant device ID") + ": " + text
                        }

                        AccessibleButton {
                            text: TranslationManager.translate("mqtt.newDeviceId", "New device ID")
                            accessibleName: TranslationManager.translate("mqtt.newDeviceIdAccessible", "Give this device a new Home Assistant device ID")
                            onClicked: requests.send("newDeviceId", {})
                        }
                    }

                    Tr {
                        key: "mqtt.clientIdHint"
                        fallback: "The client ID must be unique on the broker. Use New device ID only on a second device restored from the same backup, so it shows up in Home Assistant as its own device."
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    // Connection status
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.scaled(40)
                        color: Theme.insetBackgroundColor
                        radius: Theme.scaled(8)

                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: Theme.scaled(8)

                            Rectangle {
                                Layout.preferredWidth: Theme.scaled(10)
                                Layout.preferredHeight: Theme.scaled(10)
                                radius: width / 2
                                color: homeAutomationTab.value("connected", false) ? Theme.successColor : Theme.textSecondaryColor
                            }

                            Text {
                                text: homeAutomationTab.value("status", "Disconnected")
                                color: Theme.textColor
                                font.pixelSize: Theme.smallFont.pixelSize
                                wrapMode: Text.WordWrap
                                Layout.fillWidth: true
                                Accessible.role: Accessible.StaticText
                                Accessible.name: text
                            }
                        }
                    }

                    // Connect/Disconnect buttons
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(8)

                        AccessibleButton {
                            text: TranslationManager.translate("mqtt.connect", "Connect")
                            accessibleName: TranslationManager.translate("settings.homeAutomation.connectMqtt", "Connect to MQTT broker for home automation")
                            primary: true
                            enabled: MqttService.ready && !homeAutomationTab.value("connected", false)
                                     && homeAutomationTab.value("mqttBrokerHost", "").length > 0
                            onClicked: homeAutomationTab.startConnection(false)
                        }

                        AccessibleButton {
                            text: TranslationManager.translate("mqtt.disconnect", "Disconnect")
                            accessibleName: TranslationManager.translate("settings.homeAutomation.disconnectMqtt", "Disconnect from MQTT broker")
                            // Also while connecting, retrying, or connected with a refused
                            // subscription — none of which reads as `connected`.
                            enabled: MqttService.ready && homeAutomationTab.value("status", "Disconnected") !== "Disconnected"
                                     && homeAutomationTab.value("status", "Disconnected") !== "Disabled"
                            onClicked: requests.send("disconnectFromBroker", {})
                        }

                        Item { Layout.fillWidth: true }
                    }
                }
            }
        }

        // Right column: Options and Info
        SettingsCard {
            searchId: "mqttPublishing"
            title: TranslationManager.translate("mqtt.publishingOptions", "Publishing Options")
            description: TranslationManager.translate("settings.search.mqttPublishingDesc", "What Decenza publishes to the MQTT broker, and how often")
            keywords: ["mqtt", "publish", "interval", "retain", "home assistant", "discovery", "topic"]
            // The header scrolls with the content.
            showHeader: false
            fillContent: true
            Layout.fillWidth: true

            Flickable {
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentHeight: rightColumn.height
                clip: true

                ColumnLayout {
                    id: rightColumn
                    width: parent.width
                    spacing: Theme.scaled(10)

                    Tr {
                        key: "mqtt.publishingOptions"
                        fallback: "Publishing Options"
                        color: Theme.textColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        font.bold: true
                    }

                    AccessibleButton {
                        Layout.fillWidth: true
                        text: TranslationManager.translate("mqtt.categories.title", "Choose what to publish")
                        accessibleName: TranslationManager.translate("mqtt.categories.title", "Choose what to publish")
                        SettingsSearch.keywords: ["categories", "battery", "coffee", "brews", "visualizer", "telemetry"]
                        enabled: MqttService.ready && categoriesDialog.keys.length > 0
                        onClicked: categoriesDialog.open()
                    }

                    // Publish Interval
                    Tr {
                        key: "mqtt.publishInterval"
                        fallback: "Publish Interval"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                    }

                    StyledComboBox {
                        id: intervalCombo
                        Layout.fillWidth: true
                        readonly property var intervals: homeAutomationTab.value("mqttPublishIntervals", [])
                        model: intervals.map(function(ms) {
                            return ms < 1000
                                ? TranslationManager.translate("mqtt.intervalMs", "%1 ms").arg(ms)
                                : TranslationManager.translate("mqtt.intervalSeconds", "%1 s").arg(ms / 1000)
                        })
                        accessibleLabel: TranslationManager.translate("settings.homeautomation.publishinterval", "Publish Interval")
                        currentIndex: intervals.indexOf(homeAutomationTab.value("mqttPublishInterval", 1000))
                        onActivated: function(index) {
                            homeAutomationTab.submitPreference("mqttPublishInterval", intervals[index])
                        }

                        background: Rectangle {
                            color: Theme.insetBackgroundColor
                            radius: Theme.scaled(4)
                            border.color: Theme.borderColor
                            border.width: 1
                        }

                        contentItem: Text {
                            text: intervalCombo.displayText
                            color: Theme.textColor
                            font.pixelSize: Theme.captionFont.pixelSize
                            verticalAlignment: Text.AlignVCenter
                            leftPadding: Theme.scaled(8)
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Tr {
                            Layout.fillWidth: true
                            key: "mqtt.quietIdle"
                            fallback: "Reduce idle telemetry"
                            color: Theme.textColor
                            font: Theme.captionFont
                            wrapMode: Text.WordWrap
                        }
                        StyledSwitch {
                            accessibleName: TranslationManager.translate("mqtt.quietIdle", "Reduce idle telemetry")
                            checked: homeAutomationTab.value("mqttQuietIdle", false)
                            onToggled: homeAutomationTab.submitPreference("mqttQuietIdle", checked)
                        }
                    }
                    Tr {
                        Layout.fillWidth: true
                        key: "mqtt.quietIdleDescription"
                        fallback: "Skip unchanged idle readings and weight changes under 0.5 g. Active operations keep the selected interval."
                        color: Theme.textSecondaryColor
                        font: Theme.smallFont
                        wrapMode: Text.WordWrap
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Tr {
                            Layout.fillWidth: true
                            key: "mqtt.allowTare"
                            fallback: "Allow MQTT scale tare"
                            color: Theme.textColor
                            font: Theme.captionFont
                            wrapMode: Text.WordWrap
                        }
                        StyledSwitch {
                            accessibleName: TranslationManager.translate("mqtt.allowTare", "Allow MQTT scale tare")
                            checked: homeAutomationTab.value("mqttAllowTare", false)
                            onToggled: homeAutomationTab.submitPreference("mqttAllowTare", checked)
                        }
                    }
                    Tr {
                        Layout.fillWidth: true
                        key: "mqtt.allowTareDescription"
                        fallback: "Allow a trusted controller to zero the connected physical scale when the machine is idle or ready."
                        color: Theme.textSecondaryColor
                        font: Theme.smallFont
                        wrapMode: Text.WordWrap
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Tr {
                            Layout.fillWidth: true
                            key: "mqtt.allowFeedback"
                            fallback: "Allow MQTT shot feedback"
                            color: Theme.textColor
                            font: Theme.captionFont
                            wrapMode: Text.WordWrap
                        }
                        StyledSwitch {
                            accessibleName: TranslationManager.translate("mqtt.allowFeedback", "Allow MQTT shot feedback")
                            checked: homeAutomationTab.value("mqttAllowFeedback", false)
                            onToggled: homeAutomationTab.submitPreference("mqttAllowFeedback", checked)
                        }
                    }
                    Tr {
                        Layout.fillWidth: true
                        key: "mqtt.allowFeedbackDescription"
                        fallback: "Allow ratings and tasting notes for published shots. Grant write access only to trusted controllers."
                        color: Theme.textSecondaryColor
                        font: Theme.smallFont
                        wrapMode: Text.WordWrap
                    }

                    // Retain Messages
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.rightMargin: Theme.scaled(5)

                        Tr {
                            key: "mqtt.retainMessages"
                            fallback: "Retain Messages"
                            color: Theme.textColor
                            font.pixelSize: Theme.captionFont.pixelSize
                            Layout.fillWidth: true
                        }

                        StyledSwitch {
                            accessibleName: TranslationManager.translate("mqtt.retainMessages", "Retain Messages")
                            checked: homeAutomationTab.value("mqttRetainMessages", false)
                            onToggled: homeAutomationTab.submitPreference("mqttRetainMessages", checked)
                        }
                    }

                    Tr {
                        key: "mqtt.retainDescription"
                        fallback: "Broker retains last value for new subscribers"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    // Separator
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 1
                        color: Theme.borderColor
                        Layout.topMargin: Theme.scaled(5)
                        Layout.bottomMargin: Theme.scaled(5)
                    }

                    Tr {
                        key: "mqtt.homeAssistant"
                        fallback: "Home Assistant"
                        color: Theme.textColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        font.bold: true
                    }

                    // Home Assistant Discovery
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.rightMargin: Theme.scaled(5)

                        Tr {
                            key: "mqtt.autoDiscovery"
                            fallback: "Auto-Discovery"
                            color: Theme.textColor
                            font.pixelSize: Theme.captionFont.pixelSize
                            Layout.fillWidth: true
                        }

                        StyledSwitch {
                            accessibleName: TranslationManager.translate("mqtt.autoDiscovery", "Auto-Discovery")
                            checked: homeAutomationTab.value("mqttHomeAssistantDiscovery", false)
                            onToggled: homeAutomationTab.submitPreference("mqttHomeAssistantDiscovery", checked)
                        }
                    }

                    Tr {
                        key: "mqtt.autoDiscoveryDescription"
                        fallback: "Automatically creates sensors and switches in Home Assistant"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    AccessibleButton {
                        Layout.fillWidth: true
                        text: TranslationManager.translate("mqtt.publishDiscoveryNow", "Publish Discovery Now")
                        accessibleName: TranslationManager.translate("settings.homeAutomation.publishDiscovery", "Publish Home Assistant discovery message")
                        primary: true
                        enabled: homeAutomationTab.value("connected", false)
                        onClicked: requests.send("publishDiscovery", {})
                    }

                    // Separator
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 1
                        color: Theme.borderColor
                        Layout.topMargin: Theme.scaled(5)
                        Layout.bottomMargin: Theme.scaled(5)
                    }

                    Tr {
                        key: "mqtt.restApi"
                        fallback: "REST API"
                        color: Theme.textColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        font.bold: true
                    }

                    Tr {
                        key: "mqtt.restApiDescription"
                        fallback: "Enable 'Remote Access' in the History & Data tab to use the REST API."
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.smallFont.pixelSize
                        wrapMode: Text.WordWrap
                        Layout.fillWidth: true
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: apiColumn.height + Theme.scaled(16)
                        color: Theme.insetBackgroundColor
                        radius: Theme.scaled(8)
                        visible: homeAutomationTab.value("shotServerRunning", false)

                        ColumnLayout {
                            id: apiColumn
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.margins: Theme.scaled(8)
                            spacing: Theme.scaled(4)

                            Tr {
                                key: "mqtt.availableEndpoints"
                                fallback: "Available Endpoints:"
                                color: Theme.textColor
                                font.pixelSize: Theme.smallFont.pixelSize
                                font.bold: true
                            }

                            Text {
                                text: TranslationManager.translate("settings.homeautomation.apiState", "GET /api/state - Machine state")
                                color: Theme.textSecondaryColor
                                font.pixelSize: Theme.smallFont.pixelSize
                                font.family: Theme.monoFontFamily
                            }

                            Text {
                                text: TranslationManager.translate("settings.homeautomation.apiTelemetry", "GET /api/telemetry - All sensor data")
                                color: Theme.textSecondaryColor
                                font.pixelSize: Theme.smallFont.pixelSize
                                font.family: Theme.monoFontFamily
                            }

                            Text {
                                text: TranslationManager.translate("settings.homeautomation.apiCommand", "POST /api/command - Send wake/sleep")
                                color: Theme.textSecondaryColor
                                font.pixelSize: Theme.smallFont.pixelSize
                                font.family: Theme.monoFontFamily
                            }

                            Text {
                                text: homeAutomationTab.value("shotServerUrl", "")
                                color: Theme.accentColor
                                font.pixelSize: Theme.smallFont.pixelSize
                                Layout.topMargin: Theme.scaled(4)
                            }
                        }
                    }

                    Item { Layout.fillHeight: true }
                }
            }
        }
    }
}
