// Bound so the scale-picker ComboBox delegate resolves `scalePicker` as a qualified id.
// Every delegate here must declare each model role it reads as a required property:
// under Bound, role injection stops and the delegate breaks silently at runtime.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

Item {
    id: connectionsTab

    // The facade returns an empty map until its QtRO replica is ready (and after
    // disconnect); this fallback keeps the snapshot's shape so bindings never read `undefined`.
    readonly property var connectionSnapshot: SettingsConnectionsService.ready
        ? SettingsConnectionsService.snapshot
        : ({
            bluetoothAvailable: false,
            scanning: false,
            scaleConnecting: false,
            scaleConnectionFailed: false,
            usb: ({
                available: Qt.platform.os !== "ios",
                de1Connected: false,
                portName: "",
                serialNumber: ""
            })
        })
    readonly property var knownScales: connectionSnapshot.knownScales || []
    readonly property string primaryScaleAddress: connectionSnapshot.primaryScaleAddress || ""
    readonly property string savedRefractometerAddress: connectionSnapshot.savedRefractometerAddress || ""
    readonly property string savedRefractometerName: connectionSnapshot.savedRefractometerName || ""
    readonly property string savedRefractometerModel: connectionSnapshot.savedRefractometerModel || ""
    readonly property var discoveredDevices: connectionSnapshot.discoveredDevices || []
    readonly property var discoveredScales: connectionSnapshot.discoveredScales || []
    readonly property var discoveredRefractometers: connectionSnapshot.discoveredRefractometers || []
    readonly property var de1State: connectionSnapshot.de1 || ({
        connected: false,
        connecting: false,
        simulationMode: false,
        connectionType: "",
        firmwareVersion: "",
        stateString: ""
    })
    readonly property var usbState: connectionSnapshot.usb || ({
        available: Qt.platform.os !== "ios",
        de1Connected: false,
        portName: "",
        serialNumber: ""
    })
    readonly property var scaleState: connectionSnapshot.scale || ({})
    readonly property var portalState: connectionSnapshot.portal || ({
        state: "disconnected", active: false, owned: false, machineBusy: false, devices: [],
        savedAddress: "", savedName: "", errorMessage: "", syncDisplay: false,
        canControlDisplay: false, displayCommandStatus: "", lastPacket: "", packetCount: 0,
        hasReading: false, ecRaw: 0, temperatureC: 0
    })
    readonly property var firmwareState: connectionSnapshot.hdsFirmware || ({
        checking: false, updateAvailable: false, installedVersion: "", availableVersion: "",
        releaseNotes: "", releaseNotesLoading: false, updateStarted: false, updateError: ""
    })
    readonly property var refractometerFirmware: connectionSnapshot.difluidFirmware || ({
        updateAvailable: false, installedVersion: "", availableVersion: "", releaseNotes: "",
        state: "idle", failure: "", serverMessage: "", deviceReady: false,
        signInRequired: false, signingIn: false, signInFailure: "", upToDate: false, remembersSignIn: false,
        checking: false, checkFailed: false
    })
    readonly property bool usbAvailable: usbState.available === true
    readonly property var preferences: SettingsPreferencesService.preferences
    property var pendingActions: ({})
    property string lastManualWifiHost: ""
    property string manualWifiProbeRequestId: ""
    property string manualWifiConnectRequestId: ""
    property string supportEmailClipboardRequestId: ""

    function preference(key: string, fallback: var): var {
        var value = preferences[key]
        return value === undefined ? fallback : value
    }

    function request(operation: string, args: var): string {
        var id = SettingsConnectionsService.execute(operation, args || ({}))
        if (id.length) {
            let updated = Object.assign({}, pendingActions)
            updated[id] = operation
            pendingActions = updated
        }
        return id
    }

    function completeRequest(requestId: string, operation: string,
                             success: bool, result: var, reason: string): void {
        if (pendingActions[requestId] !== operation) return
        var updated = Object.assign({}, pendingActions)
        delete updated[requestId]
        pendingActions = updated
        if (!success) {
            if (operation === "probeManualWifi" && requestId === manualWifiProbeRequestId) {
                manualWifiProbeRequestId = ""
                addWifiScaleDialog.mdnsSearching = false
            }
            if (operation === "connectManualWifi" && requestId === manualWifiConnectRequestId) {
                manualWifiConnectRequestId = ""
                // A probe can finish between the click and host dispatch; reopen with
                // the address so the user can retry after the stale-probe refusal.
                addWifiScaleDialog.open()
                wifiScaleHostField.text = lastManualWifiHost
                wifiScaleHostField.forceActiveFocus()
            }
            connectionOperationError.show(TranslationManager.translate(
                "settings.connections.operationFailed", "The connection action could not be completed (%1).")
                .arg(reason))
            return
        }
    }

    PreferenceWrite {
        id: connectionPreferenceWrite
        domain: "connections"
        onFailed: function(message) { connectionOperationError.show(message) }
    }
    PreferenceWrite {
        id: appPreferenceWrite
        domain: "app"
        onFailed: function(message) { connectionOperationError.show(message) }
    }
    StatusToast { id: connectionOperationError; error: true }
    StatusToast { id: logDownloadResult }
    SystemLogDownload {
        id: connectionLogDownload
        active: connectionsTab.visible
        onFinished: function(success, reason) {
            shareLogDialog.close()
            logDownloadResult.error = !success
            const message = success
                ? TranslationManager.translate("settings.debug.logSaved", "The log file was saved.")
                : TranslationManager.translate("settings.debug.logSaveFailed", "The log file could not be saved (%1).").arg(reason)
            logDownloadResult.show(message)
            AccessibilityManager.announce(message)
        }
    }

    Connections {
        target: SettingsConnectionsService
        function onOperationCompleted(requestId, operation, success, result, reason) {
            connectionsTab.completeRequest(requestId, operation, success, result, reason)
        }
    }

    Connections {
        target: LocalClipboard
        function onOperationCompleted(requestId, operation, success, text, reason) {
            if (requestId !== connectionsTab.supportEmailClipboardRequestId
                    || operation !== "writeText") return
            connectionsTab.supportEmailClipboardRequestId = ""
            if (!success) {
                connectionOperationError.show(TranslationManager.translate(
                    "common.copyFailed", "Could not copy to the clipboard."))
                return
            }
            emailBox.copied = true
            copyResetTimer.restart()
        }
    }

    function copySupportEmail(): void {
        if (supportEmailClipboardRequestId.length > 0)
            return
        emailBox.copied = false
        const requestId = LocalClipboard.newRequestId()
        supportEmailClipboardRequestId = requestId
        if (!LocalClipboard.writeText(requestId, "decenzalogs@kulitorum.com")) {
            supportEmailClipboardRequestId = ""
            connectionOperationError.show(TranslationManager.translate(
                "common.copyFailed", "Could not copy to the clipboard."))
        }
    }

    // PORTAL discovery runs continuously in the background for a saved device's
    // reconnect. An unpaired PORTAL nearby must not change this screen until the
    // user presses Scan, so the discovered list ignores portalState.devices until then.
    property bool portalScanTriggered: false

    // ─── Network card state ───
    readonly property var shotServerSnapshot: ShotServerSettingsService.ready
                                                ? ShotServerSettingsService.snapshot
                                                : ({ running: false, url: "", webSecurityEnabled: false,
                                                     hasTotpSecret: false, remoteWebEnabled: false,
                                                     tunnelAvailable: false })
    readonly property bool networkEnabled: preference("network.shotServerEnabled", false) === true
    readonly property bool remoteWebEnabled: preference("network.remoteWebEnabled", false) === true
    // The Tailscale node runs for either remote route, and both need Enable Network.
    readonly property bool tailscaleInUse: networkEnabled && (remoteWebEnabled
        || (preference("mcp.remoteMcpEnabled", false) === true
            && preference("mcp.remoteMcpMode", "custom") === "tailscale"))
    property string remoteWebSafeUrl: ""
    property string tailscaleLoginUrl: ""
    property string remoteUrlsRequestId: ""
    property string lastRemoteUrlsSignature: ""
    property string shotServerPrivateRequestId: ""
    property string shotServerPrivateOperation: ""
    property string networkClipboardRequestId: ""
    property bool copyingTotpSecret: false

    PreferenceWrite {
        id: networkPreferenceWrite
        domain: "network"
        onFailed: function(message) { connectionOperationError.show(message) }
    }
    ExternalUrlOpener { id: networkUrlOpener }

    function openExternal(url: string): void {
        const reservation = networkUrlOpener.reserve()
        if (!reservation || !networkUrlOpener.openReserved(reservation, url))
            connectionOperationError.show(TranslationManager.translate("common.openLinkFailed", "Could not open this link."))
    }

    function copyText(value: string, isTotpSecret: bool): void {
        if (networkClipboardRequestId.length > 0 || value.length === 0)
            return
        const requestId = LocalClipboard.newRequestId()
        networkClipboardRequestId = requestId
        copyingTotpSecret = isTotpSecret
        if (isTotpSecret)
            totpSetupDialog.totpSecretCopied = false
        if (!LocalClipboard.writeText(requestId, value)) {
            networkClipboardRequestId = ""
            connectionOperationError.show(TranslationManager.translate("common.copyFailed", "Could not copy to the clipboard."))
        }
    }

    function executeShotServer(operation: string, args: var): void {
        shotServerPrivateOperation = operation
        shotServerPrivateRequestId = ShotServerSettingsService.execute(operation, args || ({}))
    }

    // URLs are never in the snapshot; fetch them when the snapshot says one changed.
    function refreshRemoteUrls(): void {
        if (!ShotServerSettingsService.ready || !tailscaleInUse) {
            remoteWebSafeUrl = ""
            tailscaleLoginUrl = ""
            lastRemoteUrlsSignature = ""
            return
        }
        const signature = [shotServerSnapshot.remoteWebReady === true,
                           shotServerSnapshot.tailscaleLoginPending === true,
                           shotServerSnapshot.remoteAccessStatus || "",
                           shotServerSnapshot.remoteUrlRevision || 0].join("|")
        if (signature === lastRemoteUrlsSignature || remoteUrlsRequestId.length > 0)
            return
        lastRemoteUrlsSignature = signature
        remoteUrlsRequestId = ShotServerSettingsService.execute("requestRemoteWebUrls", {})
    }

    function remoteAccessStatusText(): string {
        switch (shotServerSnapshot.remoteAccessStatus || "off") {
        case "active":
            return TranslationManager.translate("settings.ai.remoteMcp.status.activeTailscale", "Active — public Funnel URL ready")
        case "starting":
            return TranslationManager.translate("settings.ai.remoteMcp.status.starting", "Starting…")
        case "publishing":
            return TranslationManager.translate("settings.ai.remoteMcp.status.publishing", "Funnel is on — waiting for Tailscale to bring up the public address. This can take a few minutes after starting.")
        case "reconnecting":
            return TranslationManager.translate("settings.ai.remoteMcp.status.reconnecting", "Reconnecting…")
        case "error":
            return TranslationManager.translate("settings.ai.remoteMcp.status.error", "Error: %1").arg(shotServerSnapshot.remoteAccessStatusDetail || "")
        default:
            return TranslationManager.translate("settings.ai.remoteMcp.status.off", "Off")
        }
    }

    onTailscaleInUseChanged: refreshRemoteUrls()
    Component.onCompleted: Qt.callLater(connectionsTab.refreshRemoteUrls)

    Connections {
        target: ShotServerSettingsService
        function onStateChanged() { connectionsTab.refreshRemoteUrls() }
        function onOperationCompleted(requestId, operation, success, result, reason) {
            if (requestId === connectionsTab.remoteUrlsRequestId && operation === "requestRemoteWebUrls") {
                connectionsTab.remoteUrlsRequestId = ""
                connectionsTab.remoteWebSafeUrl = success ? (result.safeUrl || "") : ""
                connectionsTab.tailscaleLoginUrl = success ? (result.loginUrl || "") : ""
                Qt.callLater(connectionsTab.refreshRemoteUrls)
                return
            }
            if (requestId !== connectionsTab.shotServerPrivateRequestId
                    || operation !== connectionsTab.shotServerPrivateOperation) return
            connectionsTab.shotServerPrivateRequestId = ""
            connectionsTab.shotServerPrivateOperation = ""
            if (operation === "generateTotpSetup") {
                if (!success) { connectionOperationError.show(reason); return }
                totpSetupDialog.totpSecret = result.secret || ""
                totpSetupDialog.totpUri = result.uri || ""
                totpSetupDialog.open()
            } else if (operation === "completeTotpSetup") {
                totpSetupDialog.verifying = false
                if (success) totpSetupDialog.close()
                else {
                    totpSetupDialog.verifyError = TranslationManager.translate(
                        "settings.data.totpverifyfailed", "Invalid code. Please try again.")
                    totpCodeField.text = ""
                    totpCodeField.forceActiveFocus()
                }
            } else if (operation === "resetTotpSecret") {
                if (success) totpResetDialog.close()
                else connectionOperationError.show(reason)
            } else if (operation === "rotateRemoteWebToken") {
                if (success) {
                    connectionsTab.remoteWebSafeUrl = result.safeUrl || ""
                    connectionsTab.lastRemoteUrlsSignature = ""
                    AccessibilityManager.announce(TranslationManager.translate("settings.network.remoteWeb.rotated",
                        "New Remote Web Access link created. Browsers using the old one are signed out."))
                } else connectionOperationError.show(TranslationManager.translate("settings.network.remoteWeb.rotateFailed",
                    "Could not create a new Remote Web Access link."))
            } else if (operation === "forgetTailscale") {
                if (success) AccessibilityManager.announce(TranslationManager.translate("settings.ai.remoteMcp.tailscaleSignout.done", "Signed out of Tailscale. Sign in again to use remote access."))
                else connectionOperationError.show(TranslationManager.translate("settings.ai.remoteMcp.tailscaleSignout.failed", "Could not clear the Tailscale identity. Please try again."))
            }
        }
    }
    Connections {
        target: LocalClipboard
        function onOperationCompleted(requestId, operation, success, text, reason) {
            if (requestId !== connectionsTab.networkClipboardRequestId || operation !== "writeText") return
            connectionsTab.networkClipboardRequestId = ""
            if (!success) {
                connectionOperationError.show(TranslationManager.translate("common.copyFailed", "Could not copy to the clipboard."))
                return
            }
            if (connectionsTab.copyingTotpSecret) {
                totpSetupDialog.totpSecretCopied = true
                secretCopyTimer.restart()
            } else {
                AccessibilityManager.announce(TranslationManager.translate("settings.network.copied", "Copied"))
            }
        }
    }

    // TOTP Setup Dialog
    DecenzaDialog {
        id: totpSetupDialog
        parent: Overlay.overlay
        // qmllint disable Quick.layout-positioning
        // False positive: ForbiddenChildrenPropertyValidatorPass checks only lexical nesting in a
        // Layout. A Popup is not an Item, and `parent: Overlay.overlay` reparents it out at runtime.
        x: Math.round((parent.width - width) / 2)
        // qmllint enable Quick.layout-positioning
        y: {
            if (totpCodeField.activeFocus) {
                let kbHeight = Keyboard.rectangle.height;
                if (kbHeight <= 0 && (Qt.platform.os === "android" || Qt.platform.os === "ios"))
                    kbHeight = parent.height * 0.45;
                let availableHeight = parent.height - kbHeight;
                return Math.round(Math.max(Theme.scaled(10), (availableHeight - height) / 2));
            }
            return Math.round((parent.height - height) / 2);
        }
        // qmllint disable Quick.layout-positioning
        // Same false positive as above.
        width: Theme.scaled(380)
        padding: 0
        modal: true

        Behavior on y { NumberAnimation { duration: 250; easing.type: Easing.OutQuad } }
        // qmllint enable Quick.layout-positioning

        property string totpSecret: ""
        property bool totpSecretCopied: false
        property string totpUri: ""
        property string verifyError: ""
        property bool verifying: false

        onOpened: {
            totpSecretCopied = false
            secretCopyTimer.stop()
        }

        onClosed: {
            totpCodeField.text = "";
            verifyError = "";
            verifying = false;
            totpSecretCopied = false
            secretCopyTimer.stop()
        }

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 1
            border.color: Theme.borderColor
        }

        contentItem: ColumnLayout {
            spacing: 0

            // Header
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(50)

                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.scaled(20)
                    anchors.verticalCenter: parent.verticalCenter
                    text: TranslationManager.translate("settings.data.totpsetuptitle", "Set Up Authenticator")
                    font: Theme.titleFont
                    color: Theme.textColor
                }

                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 1
                    color: Theme.borderColor
                }
            }

            // Body
            ColumnLayout {
                Layout.fillWidth: true
                Layout.margins: Theme.scaled(20)
                spacing: Theme.scaled(12)

                Text {
                    Layout.fillWidth: true
                    visible: !totpCodeField.activeFocus
                    text: TranslationManager.translate("settings.data.totpsetupinstructions",
                        "Scan this QR code with your authenticator app (Apple Passwords, Google Authenticator, Microsoft Authenticator, or similar).")
                    color: Theme.textSecondaryColor
                    font.pixelSize: Theme.captionFont.pixelSize
                    wrapMode: Text.WordWrap
                }

                // QR code
                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: Theme.scaled(200)
                    Layout.preferredHeight: Theme.scaled(200)
                    visible: !totpCodeField.activeFocus
                    color: "#ffffff"
                    radius: Theme.scaled(8)
                    Accessible.role: Accessible.Graphic
                    Accessible.name: TranslationManager.translate("settings.data.qrcodeAccessible",
                        "QR code for authenticator app setup. Use the manual code below if you cannot scan.")

                    QrCode {
                        anchors.fill: parent
                        anchors.margins: Theme.scaled(8)
                        value: totpSetupDialog.totpUri
                        Accessible.ignored: true
                    }
                }

                // Manual entry secret
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: !totpCodeField.activeFocus
                    spacing: Theme.scaled(4)

                    Text {
                        text: TranslationManager.translate("settings.data.totpmanualentry", "Or enter this code manually:")
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.captionFont.pixelSize
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(6)

                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: Theme.scaled(36)
                            color: Theme.backgroundColor
                            radius: Theme.scaled(4)
                            border.color: Theme.borderColor
                            border.width: 1

                            TextInput {
                                anchors.fill: parent
                                anchors.margins: Theme.scaled(6)
                                text: totpSetupDialog.totpSecret
                                readOnly: true
                                selectByMouse: true
                                horizontalAlignment: TextInput.AlignHCenter
                                verticalAlignment: TextInput.AlignVCenter
                                clip: true
                                color: Theme.textColor
                                font.family: Theme.monoFontFamily
                                font.pixelSize: Theme.captionFont.pixelSize
                                font.bold: true

                                Accessible.role: Accessible.StaticText
                                Accessible.name: TranslationManager.translate("settings.data.totpsecretAccessible",
                                    "Secret code for manual entry: ") + totpSetupDialog.totpSecret
                            }
                        }

                        AccessibleButton {
                            text: totpSetupDialog.totpSecretCopied && secretCopyTimer.running ?
                                  TranslationManager.translate("settings.data.copied", "Copied") :
                                  TranslationManager.translate("settings.data.copy", "Copy")
                            accessibleName: TranslationManager.translate("settings.data.copySecretAccessible",
                                "Copy secret code to clipboard")
                            enabled: connectionsTab.networkClipboardRequestId.length === 0
                            onClicked: connectionsTab.copyText(totpSetupDialog.totpSecret, true)

                            Timer {
                                id: secretCopyTimer
                                interval: 2000
                            }
                        }
                    }
                }

                // Verification code input
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(4)

                    Text {
                        text: TranslationManager.translate("settings.data.totpverify",
                            "Enter a code from your authenticator to verify:")
                        color: Theme.textColor
                        font.pixelSize: Theme.captionFont.pixelSize
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(8)

                        StyledTextField {
                            id: totpCodeField
                            Layout.fillWidth: true
                            maximumLength: 6
                            inputMethodHints: Qt.ImhDigitsOnly
                            horizontalAlignment: TextInput.AlignHCenter
                            font.pixelSize: Theme.bodyFont.pixelSize
                            font.bold: true
                            font.letterSpacing: Theme.scaled(4)
                            enabled: !totpSetupDialog.verifying
                            accessibleName: TranslationManager.translate("settings.data.totpCodeFieldAccessible",
                                "Six digit verification code from authenticator app")

                            onTextChanged: {
                                totpSetupDialog.verifyError = "";
                            }

                            Keys.onReturnPressed: {
                                if (text.length === 6) totpVerifyButton.clicked();
                            }
                        }

                        AccessibleButton {
                            id: totpVerifyButton
                            primary: true
                            text: totpSetupDialog.verifying ?
                                  TranslationManager.translate("settings.data.verifying", "Verifying...") :
                                  TranslationManager.translate("settings.data.verify", "Verify")
                            accessibleName: TranslationManager.translate("settings.data.verifyAccessible",
                                "Verify authenticator code to complete setup")
                            enabled: totpCodeField.text.length === 6 && !totpSetupDialog.verifying
                                     && ShotServerSettingsService.ready && !ShotServerSettingsService.busy
                            onClicked: {
                                Keyboard.commit()
                                totpSetupDialog.verifying = true;
                                connectionsTab.executeShotServer("completeTotpSetup",
                                    {secret: totpSetupDialog.totpSecret, code: totpCodeField.text});
                            }
                        }
                    }

                    Text {
                        visible: totpSetupDialog.verifyError !== ""
                        text: totpSetupDialog.verifyError
                        color: Theme.errorColor
                        font.pixelSize: Theme.captionFont.pixelSize
                    }
                }

                AccessibleButton {
                    Layout.alignment: Qt.AlignRight
                    text: TranslationManager.translate("common.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("settings.data.cancelTotpSetup",
                        "Cancel authenticator setup")
                    onClicked: totpSetupDialog.close()
                }
            }
        }
    }

    // TOTP Reset Confirmation Dialog
    DecenzaDialog {
        id: totpResetDialog
        parent: Overlay.overlay
        // qmllint disable Quick.layout-positioning
        // Same false positive as above.
        anchors.centerIn: parent
        width: Theme.scaled(380)
        // qmllint enable Quick.layout-positioning
        padding: 0
        modal: true

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 1
            border.color: Theme.borderColor
        }

        contentItem: ColumnLayout {
            spacing: 0

            // Header
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(50)

                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.scaled(20)
                    anchors.verticalCenter: parent.verticalCenter
                    text: TranslationManager.translate("settings.data.resetsecuritytitle", "Reset Security?")
                    font: Theme.titleFont
                    color: Theme.warningColor
                }

                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 1
                    color: Theme.borderColor
                }
            }

            // Body
            ColumnLayout {
                Layout.fillWidth: true
                Layout.margins: Theme.scaled(20)
                spacing: Theme.scaled(15)

                Text {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("settings.data.resetsecuritybody",
                        "This will remove your authenticator setup and sign out all web sessions. You will need to set up your authenticator app again.")
                    color: Theme.textColor
                    font: Theme.bodyFont
                    wrapMode: Text.WordWrap
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(10)

                    Item { Layout.fillWidth: true }

                    AccessibleButton {
                        text: TranslationManager.translate("common.cancel", "Cancel")
                        accessibleName: TranslationManager.translate("settings.data.cancelResetSecurity",
                            "Cancel security reset")
                        onClicked: totpResetDialog.close()
                    }

                    AccessibleButton {
                        destructive: true
                        text: TranslationManager.translate("settings.data.confirmreset", "Reset")
                        enabled: ShotServerSettingsService.ready && !ShotServerSettingsService.busy
                        accessibleName: TranslationManager.translate("settings.data.confirmResetAccessible",
                            "Confirm: remove authenticator and sign out all sessions")
                        onClicked: {
                            connectionsTab.executeShotServer("resetTotpSecret", {});
                        }
                    }
                }
            }
        }
    }

    // Confirm signing out of Tailscale (wipes the embedded node's identity).
    DecenzaDialog {
        id: tailscaleSignoutDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent ? parent.width - Theme.scaled(32) : Theme.scaled(360), Theme.scaled(420))
        modal: true
        closePolicy: Dialog.CloseOnEscape | Dialog.CloseOnPressOutside

        onOpened: AccessibilityManager.announce(tailscaleSignoutTitle.text)

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.scaled(12)
            border.color: Theme.borderColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: Theme.scaled(12)

            Text {
                id: tailscaleSignoutTitle
                Layout.fillWidth: true
                text: TranslationManager.translate("settings.ai.remoteMcp.tailscaleSignout.confirmTitle", "Sign out of Tailscale?")
                color: Theme.textColor
                font.family: Theme.subtitleFont.family
                font.pixelSize: Theme.subtitleFont.pixelSize
                font.bold: true
                wrapMode: Text.WordWrap
            }
            Text {
                Layout.fillWidth: true
                text: TranslationManager.translate("settings.ai.remoteMcp.tailscaleSignout.confirmBody", "This clears this device's Tailscale identity. Remote access stops working until you sign in again, and you'll get a fresh login link. Use this to recover from a login that keeps failing.")
                color: Theme.textSecondaryColor
                font.pixelSize: Theme.captionFont.pixelSize
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(8)
                Item { Layout.fillWidth: true }
                AccessibleButton {
                    text: TranslationManager.translate("common.button.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("common.button.cancel", "Cancel")
                    onClicked: tailscaleSignoutDialog.close()
                }
                AccessibleButton {
                    text: TranslationManager.translate("settings.ai.remoteMcp.tailscaleSignout.button", "Sign out")
                    accessibleName: TranslationManager.translate("settings.ai.remoteMcp.tailscaleSignout.accessible", "Sign out of Tailscale and clear this device's tailnet identity")
                    destructive: true
                    onClicked: {
                        connectionsTab.executeShotServer("forgetTailscale", {})
                        tailscaleSignoutDialog.close()
                    }
                }
            }
        }
    }

    // Step-by-step Tailscale Funnel setup instructions.
    DecenzaDialog {
        id: tailscaleSetupDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent ? parent.width - Theme.scaled(32) : Theme.scaled(480), Theme.scaled(520))
        modal: true
        closePolicy: Dialog.CloseOnEscape | Dialog.CloseOnPressOutside

        readonly property string aclSnippet:
            '"nodeAttrs": [\n  { "target": ["autogroup:member"], "attr": ["funnel"] },\n],'

        onOpened: AccessibilityManager.announce(tsSetupTitle.text)

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.scaled(12)
            border.color: Theme.borderColor
            border.width: 1
        }

        contentItem: Flickable {
            implicitHeight: Math.min(tsSetupCol.implicitHeight,
                tailscaleSetupDialog.parent ? tailscaleSetupDialog.parent.height - Theme.scaled(120) : Theme.scaled(560))
            contentHeight: tsSetupCol.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: tsSetupCol
                width: parent.width
                spacing: Theme.scaled(12)

                Text {
                    id: tsSetupTitle
                    Layout.fillWidth: true
                    text: TranslationManager.translate("settings.ai.remoteMcp.setup.title", "Set up Tailscale Funnel")
                    color: Theme.textColor
                    font.family: Theme.subtitleFont.family
                    font.pixelSize: Theme.subtitleFont.pixelSize
                    font.bold: true
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("settings.network.tailscaleSetup.intro", "A one-time setup on your Tailscale account lets Decenza publish a public address for Remote Web Access and AI connectors. Do both steps in the Tailscale admin console, then come back: Decenza connects automatically, with no restart.")
                    color: Theme.textSecondaryColor
                    font.pixelSize: Theme.captionFont.pixelSize
                    wrapMode: Text.WordWrap
                }

                // Step 1 — HTTPS certificates
                Tr {
                    key: "settings.ai.remoteMcp.setup.step1"
                    fallback: "1.  Enable HTTPS certificates"
                    color: Theme.textColor
                    font.pixelSize: Theme.labelFont.pixelSize
                    font.bold: true
                }
                Text {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("settings.ai.remoteMcp.setup.step1body", "On the DNS page, scroll to the bottom and turn on “HTTPS Certificates”.")
                    color: Theme.textSecondaryColor
                    font.pixelSize: Theme.captionFont.pixelSize
                    wrapMode: Text.WordWrap
                }
                AccessibleButton {
                    text: TranslationManager.translate("settings.ai.remoteMcp.setup.openDns", "Open DNS settings ↗")
                    accessibleName: TranslationManager.translate("settings.ai.remoteMcp.setup.openDnsAccessible", "Open Tailscale DNS settings in browser")
                    onClicked: connectionsTab.openExternal("https://login.tailscale.com/admin/dns")
                }

                // Step 2 — Funnel node attribute
                Tr {
                    key: "settings.ai.remoteMcp.setup.step2"
                    fallback: "2.  Allow Funnel for this device"
                    color: Theme.textColor
                    font.pixelSize: Theme.labelFont.pixelSize
                    font.bold: true
                }
                Text {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("settings.ai.remoteMcp.setup.step2body", "Open Access controls and click “JSON editor” at the top. On the right, open the “Funnel” panel and click “Add Funnel to policy”, then Save (the red button). No typing needed.")
                    color: Theme.textSecondaryColor
                    font.pixelSize: Theme.captionFont.pixelSize
                    wrapMode: Text.WordWrap
                }
                Text {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("settings.ai.remoteMcp.setup.step2fallback", "Don’t see it? Paste this rule after the first “{” in the JSON editor instead, then Save:")
                    color: Theme.textSecondaryColor
                    font.pixelSize: Theme.captionFont.pixelSize
                    font.italic: true
                    wrapMode: Text.WordWrap
                }
                Rectangle {
                    Layout.fillWidth: true
                    color: Theme.backgroundColor
                    border.color: Theme.borderColor
                    border.width: 1
                    radius: Theme.scaled(6)
                    Layout.preferredHeight: tsSnippetText.implicitHeight + Theme.scaled(16)
                    Text {
                        id: tsSnippetText
                        anchors.fill: parent
                        anchors.margins: Theme.scaled(8)
                        text: tailscaleSetupDialog.aclSnippet
                        color: Theme.textColor
                        // Real family names, not "monospace": no platform has that family,
                        // so Qt runs a font-alias sweep (~66 ms, with a warning). Ordered
                        // macOS / Windows / Linux. Qt.font() because `font.families:` is not
                        // assignable as a grouped property (fails at load). Same as Theme.qml.
                        font: Qt.font({
                            families: ["Menlo", "Consolas", "DejaVu Sans Mono", "Courier New"],
                            pixelSize: Theme.captionFont.pixelSize
                        })
                        wrapMode: Text.WrapAnywhere
                        Accessible.name: TranslationManager.translate("settings.ai.remoteMcp.setup.snippetAccessible", "Tailscale ACL rule to grant Funnel")
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(8)
                    AccessibleButton {
                        text: TranslationManager.translate("settings.ai.remoteMcp.setup.copyRule", "Copy rule")
                        accessibleName: TranslationManager.translate("settings.ai.remoteMcp.setup.copyRuleAccessible", "Copy the Tailscale Funnel ACL rule to clipboard")
                        onClicked: {
                            connectionsTab.copyText(tailscaleSetupDialog.aclSnippet, false)
                        }
                    }
                    AccessibleButton {
                        text: TranslationManager.translate("settings.ai.remoteMcp.setup.openAcls", "Open Access controls ↗")
                        accessibleName: TranslationManager.translate("settings.ai.remoteMcp.setup.openAclsAccessible", "Open Tailscale access controls in browser")
                        onClicked: connectionsTab.openExternal("https://login.tailscale.com/admin/acls")
                    }
                }

                Item { Layout.fillHeight: true; Layout.minimumHeight: Theme.scaled(4) }
                RowLayout {
                    Layout.fillWidth: true
                    Item { Layout.fillWidth: true }
                    AccessibleButton {
                        text: TranslationManager.translate("common.button.done", "Done")
                        accessibleName: TranslationManager.translate("common.button.done", "Done")
                        primary: true
                        onClicked: tailscaleSetupDialog.close()
                    }
                }
            }
        }
    }

    // Confirm replacing the Remote Web Access link (signs out every browser on it).
    DecenzaDialog {
        id: rotateRemoteWebDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent ? parent.width - Theme.scaled(32) : Theme.scaled(360), Theme.scaled(420))
        modal: true
        closePolicy: Dialog.CloseOnEscape | Dialog.CloseOnPressOutside

        onOpened: AccessibilityManager.announce(rotateRemoteWebTitle.text)

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.scaled(12)
            border.color: Theme.borderColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: Theme.scaled(12)

            Text {
                id: rotateRemoteWebTitle
                Layout.fillWidth: true
                text: TranslationManager.translate("settings.network.remoteWeb.rotateConfirmTitle", "Create a new link?")
                color: Theme.textColor
                font.family: Theme.subtitleFont.family
                font.pixelSize: Theme.subtitleFont.pixelSize
                font.bold: true
                wrapMode: Text.WordWrap
            }
            Text {
                Layout.fillWidth: true
                text: TranslationManager.translate("settings.network.remoteWeb.rotateConfirmBody", "The current Remote Web Access link stops working at once, and every browser using it is signed out. Scan the new code on each phone. The AI connector is not affected.")
                color: Theme.textSecondaryColor
                font.pixelSize: Theme.captionFont.pixelSize
                wrapMode: Text.WordWrap
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(8)
                Item { Layout.fillWidth: true }
                AccessibleButton {
                    text: TranslationManager.translate("common.button.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("common.button.cancel", "Cancel")
                    onClicked: rotateRemoteWebDialog.close()
                }
                AccessibleButton {
                    text: TranslationManager.translate("settings.ai.remoteMcp.rotateButton", "Rotate")
                    accessibleName: TranslationManager.translate("settings.network.remoteWeb.rotateAccessible", "Rotate the Remote Web Access link")
                    destructive: true
                    onClicked: {
                        connectionsTab.executeShotServer("rotateRemoteWebToken", {})
                        rotateRemoteWebDialog.close()
                    }
                }
            }
        }
    }

    DecenzaDialog {
        id: hdsFirmwareUpdateDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: TranslationManager.translate("connections.hdsUpdateTitle", "Update Half Decent Scale")
        closePolicy: Dialog.CloseOnEscape | Dialog.CloseOnPressOutside
        width: Math.min((parent ? parent.width : Theme.scaled(460)) * 0.9, Theme.scaled(460))
        padding: Theme.scaled(20)
        onOpened: {
            connectionsTab.request("loadHdsReleaseNotes", {})
            hdsStartUpdateButton.forceActiveFocus()
        }
        readonly property bool updateStarted: connectionsTab.firmwareState.updateStarted === true
        onUpdateStartedChanged: {
            if (opened && updateStarted)
                AccessibilityManager.announce(TranslationManager.translate("connections.hdsUpdateRequested",
                    "Update requested. The scale restarts if it accepts, and shows any problem on its own display."))
        }

        readonly property string rejectionText: connectionsTab.firmwareState.updateError !== ""
            ? TranslationManager.translate("connections.hdsUpdateRejected",
                                           "The scale refused this update: %1")
                  .arg(connectionsTab.firmwareState.updateError)
            : ""

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.primaryContrastColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: Theme.scaled(12)
            // DecenzaDialog is a Popup, so the dialog semantics go on its Item content.
            Accessible.role: Accessible.Dialog
            Accessible.name: hdsFirmwareUpdateDialog.rejectionText !== ""
                ? hdsFirmwareUpdateDialog.title + ". " + hdsFirmwareUpdateDialog.rejectionText
                : hdsFirmwareUpdateDialog.title

            Text {
                font.pixelSize: Theme.bodyFont.pixelSize
                Layout.fillWidth: true
                text: TranslationManager.translate("connections.hdsUpdateVersions",
                                                   "Version %1 is available (installed: %2).")
                    .arg(connectionsTab.firmwareState.availableVersion)
                    .arg(connectionsTab.firmwareState.installedVersion)
                color: Theme.textColor
                wrapMode: Text.Wrap
                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }

            Text {
                font.pixelSize: Theme.bodyFont.pixelSize
                Layout.fillWidth: true
                // Only WiFi replies in-band to a refusal (ScaleDevice::firmwareUpdateRejected);
                // on Bluetooth and USB this stays empty even when the scale refuses.
                visible: hdsFirmwareUpdateDialog.rejectionText !== ""
                text: hdsFirmwareUpdateDialog.rejectionText
                color: Theme.errorColor
                wrapMode: Text.Wrap
                Accessible.ignored: true  // read as part of the dialog's name
            }

            Text {
                font.pixelSize: Theme.bodyFont.pixelSize
                Layout.fillWidth: true
                visible: !connectionsTab.firmwareState.updateStarted
                text: TranslationManager.translate("connections.hdsUpdateExplain",
                                                   "The scale will install this version on its own. Keep it powered and within WiFi range until it restarts.")
                color: Theme.textSecondaryColor
                wrapMode: Text.Wrap
                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }

            Text {
                font.pixelSize: Theme.bodyFont.pixelSize
                Layout.fillWidth: true
                visible: connectionsTab.firmwareState.updateStarted
                // Bluetooth and USB carry no acknowledgement, and a restart is the only
                // positive evidence any transport offers, so this claims no more.
                text: TranslationManager.translate("connections.hdsUpdateRequested",
                                                   "Update requested. The scale restarts if it accepts, and shows any problem on its own display.")
                color: Theme.textSecondaryColor
                wrapMode: Text.Wrap
                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }

            FirmwareReleaseNotes {
                Layout.fillWidth: true
                notes: connectionsTab.firmwareState.releaseNotes
                loading: connectionsTab.firmwareState.releaseNotesLoading === true
            }

            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: Theme.scaled(8)

                AccessibleButton {
                    text: connectionsTab.firmwareState.updateStarted
                        ? TranslationManager.translate("common.button.close", "Close")
                        : TranslationManager.translate("common.cancel", "Cancel")
                    accessibleName: text
                    subtle: true
                    onClicked: hdsFirmwareUpdateDialog.close()
                }

                AccessibleButton {
                    id: hdsStartUpdateButton
                    visible: !connectionsTab.firmwareState.updateStarted
                    text: TranslationManager.translate("connections.hdsStartUpdate", "Start update")
                    accessibleName: TranslationManager.translate("connections.hdsStartUpdate", "Start update")
                    primary: true
                    onClicked: connectionsTab.request("startHdsFirmwareUpdate", {})
                }
            }
        }
    }

    // WiFi firmware update for a DiFluid R2 or RS. The device installs it itself; this
    // collects the network to use and follows the device until the update has begun.
    DecenzaDialog {
        id: refractometerUpdateDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        closePolicy: Dialog.CloseOnEscape | Dialog.CloseOnPressOutside
        width: Math.min((parent ? parent.width : Theme.scaled(460)) * 0.9, Theme.scaled(460))
        padding: 0

        readonly property var update: connectionsTab.refractometerFirmware
        readonly property bool signInStep: update.signInRequired === true
        readonly property bool updateStep: !signInStep && update.updateAvailable === true
        readonly property bool busy: update.state === "unlocking" || update.state === "connecting"
        readonly property bool begun: update.state === "begun"
        readonly property string statusText: {
            if (update.state === "unlocking")
                return TranslationManager.translate("connections.refractometerUpdateUnlocking",
                                                    "Preparing the refractometer…")
            if (update.state === "connecting")
                return TranslationManager.translate("connections.refractometerUpdateConnecting",
                                                    "The refractometer is connecting to WiFi…")
            if (begun)
                return TranslationManager.translate("connections.refractometerUpdateBegun",
                                                    "Update has begun. The refractometer updates on its own and switches off when it is done. You can close this.")
            if (update.state !== "failed") return ""
            switch (update.failure) {
            case "serverRefused":
                return TranslationManager.translate("connections.refractometerUpdateServerRefused",
                                                    "DiFluid's server could not authorise the update.")
                    + (update.serverMessage ? " (" + update.serverMessage + ")" : "")
            case "wrongPassword":
                return TranslationManager.translate("connections.refractometerUpdateWrongPassword",
                                                    "The refractometer could not join the network. Check the WiFi password.")
            case "noInternet":
                return TranslationManager.translate("connections.refractometerUpdateNoInternet",
                                                    "This network cannot reach the internet. Use a 2.4 GHz network with internet access.")
            case "deviceLost":
                return TranslationManager.translate("connections.refractometerUpdateDeviceLost",
                                                    "The refractometer disconnected before reporting a result. If it had begun updating, it finishes on its own.")
            default:
                return TranslationManager.translate("connections.refractometerUpdateNoAnswer",
                                                    "The refractometer did not accept the update. Switch it off and on, then try again.")
            }
        }
        readonly property string signInStatus: update.signingIn
            ? TranslationManager.translate("connections.difluidSigningIn", "Signing in to DiFluid…")
            : update.signInFailure === "refused"
              ? TranslationManager.translate("connections.difluidSignInRefused", "DiFluid did not accept that email and password.")
              : update.signInFailure
                ? TranslationManager.translate("connections.difluidSignInUnreachable", "Could not reach DiFluid. Check the connection and try again.")
                : ""
        readonly property string checkResultText: {
            if (signInStep || updateStep || update.deviceReady !== true) return ""
            if (update.upToDate === true)
                return TranslationManager.translate("connections.refractometerUpToDate", "Firmware %1 is up to date.").arg(update.installedVersion)
            if (update.checkFailed === true)
                return TranslationManager.translate("connections.refractometerCheckFailed",
                                                    "DiFluid could not be reached. Try again later.")
            if (update.checking === true)
                return TranslationManager.translate("connections.refractometerChecking", "Checking for firmware…")
            return ""
        }
        onStatusTextChanged: if (opened && statusText !== "") AccessibilityManager.announce(statusText)
        onSignInStatusChanged: if (opened && signInStatus !== "") AccessibilityManager.announce(signInStatus)
        onCheckResultTextChanged: if (opened && checkResultText !== "") AccessibilityManager.announce(checkResultText)

        function signIn() {
            Keyboard.commit()  // flush in-progress IME word before reading text
            if (difluidEmailField.text.trim().length === 0 || difluidPasswordField.text.length === 0
                    || update.signingIn) return
            connectionsTab.request("signInDiFluid", {
                email: difluidEmailField.text.trim(),
                password: difluidPasswordField.text,
                remember: difluidRememberSwitch.checked
            })
            difluidPasswordField.text = ""
        }

        function submit() {
            Keyboard.commit()  // flush in-progress IME word before reading text
            if (refractometerSsidField.text.length === 0 || busy) return
            connectionsTab.request("startDiFluidFirmwareUpdate", {
                ssid: refractometerSsidField.text,
                password: refractometerPasswordField.text
            })
            refractometerPasswordField.text = ""
        }

        onOpened: (signInStep ? difluidEmailField : refractometerSsidField).forceActiveFocus()
        onUpdateStepChanged: if (opened && updateStep) refractometerSsidField.forceActiveFocus()
        onClosed: {
            refractometerPasswordField.text = ""
            difluidPasswordField.text = ""
        }

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.primaryContrastColor
            border.width: 1
        }

        contentItem: KeyboardAwareContainer {
            id: refractometerUpdateKb
            inOverlay: true
            textFields: [difluidEmailField, difluidPasswordField, refractometerSsidField, refractometerPasswordField]
            targetFlickable: refractometerUpdateFlick
            implicitWidth: refractometerUpdateDialog.availableWidth
            implicitHeight: Math.min(refractometerUpdateCol.implicitHeight,
                                     refractometerUpdateDialog.parent ? refractometerUpdateDialog.parent.height * 0.9
                                                                      : refractometerUpdateCol.implicitHeight)
            Accessible.role: Accessible.Dialog
            Accessible.name: [refractometerUpdateTitle.text, refractometerUpdateDialog.signInStatus,
                              refractometerUpdateDialog.checkResultText, refractometerUpdateDialog.statusText]
                .filter(function(t) { return t !== "" }).join(". ")

            Flickable {
                id: refractometerUpdateFlick
                anchors.fill: parent
                contentHeight: refractometerUpdateCol.implicitHeight + refractometerUpdateKb.estimatedKeyboardHeight
                contentWidth: parent.width
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick

                ColumnLayout {
                    id: refractometerUpdateCol
                    x: Theme.scaled(20)
                    width: parent.width - Theme.scaled(40)
                    spacing: Theme.scaled(12)

                    Text {
                        id: refractometerUpdateTitle
                        Layout.fillWidth: true
                        Layout.topMargin: Theme.scaled(20)
                        text: TranslationManager.translate("connections.refractometerUpdateTitle", "Update refractometer")
                        color: Theme.textColor
                        font: Theme.subtitleFont
                        wrapMode: Text.Wrap
                        Accessible.ignored: true
                    }

                    Text {
                        font.pixelSize: Theme.bodyFont.pixelSize
                        Layout.fillWidth: true
                        visible: refractometerUpdateDialog.signInStep
                        text: TranslationManager.translate("connections.difluidSignInExplain",
                                                           "DiFluid only shares firmware updates with a signed-in account. Sign in with your DiFluid email and password.")
                        color: Theme.textSecondaryColor
                        wrapMode: Text.Wrap
                        Accessible.role: Accessible.StaticText
                        Accessible.name: text
                    }

                    StyledTextField {
                        id: difluidEmailField
                        Layout.fillWidth: true
                        visible: refractometerUpdateDialog.signInStep
                        enabled: !refractometerUpdateDialog.update.signingIn
                        placeholder: TranslationManager.translate("connections.difluidEmail", "DiFluid email")
                        accessibleName: TranslationManager.translate("connections.difluidEmail", "DiFluid email")
                        inputMethodHints: Qt.ImhEmailCharactersOnly | Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                    }

                    StyledTextField {
                        id: difluidPasswordField
                        Layout.fillWidth: true
                        visible: refractometerUpdateDialog.signInStep
                        enabled: !refractometerUpdateDialog.update.signingIn
                        echoMode: TextInput.Password
                        placeholder: TranslationManager.translate("connections.difluidPassword", "DiFluid password")
                        accessibleName: TranslationManager.translate("connections.difluidPassword", "DiFluid password")
                        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText | Qt.ImhSensitiveData
                        Keys.onReturnPressed: refractometerUpdateDialog.signIn()
                        Keys.onEnterPressed: refractometerUpdateDialog.signIn()
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: refractometerUpdateDialog.signInStep
                        spacing: Theme.scaled(8)

                        Text {
                            font.pixelSize: Theme.bodyFont.pixelSize
                            Layout.fillWidth: true
                            text: TranslationManager.translate("connections.difluidRemember",
                                                               "Remember my DiFluid sign-in so Decenza can renew it every 30 days")
                            color: Theme.textColor
                            wrapMode: Text.Wrap
                            Accessible.ignored: true
                        }

                        StyledSwitch {
                            id: difluidRememberSwitch
                            checked: true
                            enabled: !refractometerUpdateDialog.update.signingIn
                            accessibleName: TranslationManager.translate("connections.difluidRememberName",
                                                                         "Remember my DiFluid sign-in")
                        }
                    }

                    Text {
                        font.pixelSize: Theme.bodyFont.pixelSize
                        Layout.fillWidth: true
                        visible: refractometerUpdateDialog.signInStatus !== ""
                        text: refractometerUpdateDialog.signInStatus
                        textFormat: Text.PlainText
                        color: refractometerUpdateDialog.update.signInFailure ? Theme.errorColor : Theme.textColor
                        wrapMode: Text.Wrap
                        Accessible.ignored: true
                    }

                    Text {
                        font.pixelSize: Theme.bodyFont.pixelSize
                        Layout.fillWidth: true
                        visible: refractometerUpdateDialog.checkResultText !== ""
                        text: refractometerUpdateDialog.checkResultText
                        textFormat: Text.PlainText
                        color: Theme.textColor
                        wrapMode: Text.Wrap
                        Accessible.ignored: true
                    }

                    Text {
                        font.pixelSize: Theme.bodyFont.pixelSize
                        Layout.fillWidth: true
                        visible: refractometerUpdateDialog.updateStep
                        text: TranslationManager.translate("connections.hdsUpdateVersions",
                                                           "Version %1 is available (installed: %2).")
                            .arg(refractometerUpdateDialog.update.availableVersion)
                            .arg(refractometerUpdateDialog.update.installedVersion)
                        textFormat: Text.PlainText
                        color: Theme.textColor
                        wrapMode: Text.Wrap
                        Accessible.role: Accessible.StaticText
                        Accessible.name: text
                    }

                    Text {
                        font.pixelSize: Theme.bodyFont.pixelSize
                        Layout.fillWidth: true
                        visible: refractometerUpdateDialog.updateStep && !refractometerUpdateDialog.begun
                        text: TranslationManager.translate("connections.refractometerUpdateExplain",
                                                           "The refractometer joins this WiFi network and downloads the update itself. The network must be 2.4 GHz. Starting sends the refractometer's serial number to DiFluid.")
                        color: Theme.textSecondaryColor
                        wrapMode: Text.Wrap
                        Accessible.role: Accessible.StaticText
                        Accessible.name: text
                    }

                    StyledTextField {
                        id: refractometerSsidField
                        Layout.fillWidth: true
                        visible: refractometerUpdateDialog.updateStep && !refractometerUpdateDialog.begun
                        enabled: !refractometerUpdateDialog.busy
                        placeholder: TranslationManager.translate("connections.refractometerUpdateSsid", "WiFi network name")
                        accessibleName: TranslationManager.translate("connections.refractometerUpdateSsid", "WiFi network name")
                        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                    }

                    StyledTextField {
                        id: refractometerPasswordField
                        Layout.fillWidth: true
                        visible: refractometerUpdateDialog.updateStep && !refractometerUpdateDialog.begun
                        enabled: !refractometerUpdateDialog.busy
                        echoMode: TextInput.Password
                        placeholder: TranslationManager.translate("connections.refractometerUpdatePassword", "WiFi password")
                        accessibleName: TranslationManager.translate("connections.refractometerUpdatePassword", "WiFi password")
                        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText | Qt.ImhSensitiveData
                        Keys.onReturnPressed: refractometerUpdateDialog.submit()
                        Keys.onEnterPressed: refractometerUpdateDialog.submit()
                    }

                    Text {
                        font.pixelSize: Theme.bodyFont.pixelSize
                        Layout.fillWidth: true
                        visible: refractometerUpdateDialog.statusText !== ""
                        text: refractometerUpdateDialog.statusText
                        textFormat: Text.PlainText
                        color: refractometerUpdateDialog.update.state === "failed" ? Theme.errorColor : Theme.textColor
                        wrapMode: Text.Wrap
                        Accessible.ignored: true
                    }

                    FirmwareReleaseNotes {
                        Layout.fillWidth: true
                        visible: refractometerUpdateDialog.updateStep && refractometerUpdateDialog.update.releaseNotes !== ""
                        notes: refractometerUpdateDialog.update.releaseNotes
                    }

                    RowLayout {
                        Layout.alignment: Qt.AlignRight
                        Layout.bottomMargin: Theme.scaled(16)
                        spacing: Theme.scaled(8)

                        AccessibleButton {
                            text: refractometerUpdateDialog.begun || refractometerUpdateDialog.busy
                                  || refractometerUpdateDialog.checkResultText !== ""
                                ? TranslationManager.translate("common.button.close", "Close")
                                : TranslationManager.translate("common.cancel", "Cancel")
                            accessibleName: text
                            subtle: true
                            onClicked: refractometerUpdateDialog.close()
                        }

                        AccessibleButton {
                            visible: refractometerUpdateDialog.signInStep
                            enabled: !refractometerUpdateDialog.update.signingIn
                                     && difluidEmailField.text.trim().length > 0 && difluidPasswordField.text.length > 0
                            text: TranslationManager.translate("connections.difluidSignIn", "Sign in")
                            accessibleName: TranslationManager.translate("connections.difluidSignInName", "Sign in to DiFluid")
                            primary: true
                            onClicked: refractometerUpdateDialog.signIn()
                        }

                        AccessibleButton {
                            visible: refractometerUpdateDialog.updateStep && !refractometerUpdateDialog.begun
                            enabled: !refractometerUpdateDialog.busy && refractometerSsidField.text.length > 0
                            text: TranslationManager.translate("connections.hdsStartUpdate", "Start update")
                            accessibleName: TranslationManager.translate("connections.refractometerStartUpdate",
                                                                         "Start refractometer update")
                            primary: true
                            onClicked: refractometerUpdateDialog.submit()
                        }
                    }
                }
            }
        }
    }

    Connections {
        target: SettingsConnectionsService
        function onStateChanged() {
            if (!SettingsConnectionsService.ready) {
                connectionsTab.manualWifiProbeRequestId = ""
                connectionsTab.manualWifiConnectRequestId = ""
                addWifiScaleDialog.mdnsSearching = false
            }
            if (!connectionsTab.firmwareState.updateAvailable)
                hdsFirmwareUpdateDialog.close()
            // A failure or a begun update stays readable after the device drops.
            if (!connectionsTab.refractometerFirmware.deviceReady
                    && connectionsTab.refractometerFirmware.state === "idle")
                refractometerUpdateDialog.close()
        }
        function onActiveHdsScaleChanged() {
            hdsFirmwareUpdateDialog.close()
        }
    }

    // Share Log Dialog
    DecenzaDialog {
        id: shareLogDialog
        onClosed: connectionLogDownload.cancel()
        modal: true
        anchors.centerIn: parent
        closePolicy: Dialog.CloseOnEscape | Dialog.CloseOnPressOutside
        width: Math.min(parent.width * 0.85, Theme.scaled(400))
        padding: 0

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.primaryContrastColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: 0

            // Title
            Text {
                Layout.fillWidth: true
                Layout.topMargin: Theme.scaled(20)
                Layout.bottomMargin: Theme.scaled(15)
                text: TranslationManager.translate("settings.bluetooth.shareLogTitle", "Share Scale Debug Log")
                color: Theme.textColor
                font.pixelSize: Theme.bodyFont.pixelSize
                font.bold: true
                horizontalAlignment: Text.AlignHCenter
            }

            // Content
            Text {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                text: TranslationManager.translate("settings.bluetooth.shareLogInstructions", "Send the debug log to:")
                color: Theme.textColor
                font.pixelSize: Theme.labelFont.pixelSize
            }

            // Email address box
            Rectangle {
                id: emailBox
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                Layout.topMargin: Theme.scaled(10)
                Layout.preferredHeight: Theme.scaled(40)
                color: emailMouseArea.containsMouse
                       ? Qt.rgba(Theme.accentColor.r, Theme.accentColor.g, Theme.accentColor.b, 0.25)
                       : Qt.rgba(Theme.accentColor.r, Theme.accentColor.g, Theme.accentColor.b, 0.15)
                radius: Theme.scaled(6)
                border.color: Theme.accentColor
                border.width: 1

                property bool copied: false

                Accessible.role: Accessible.Button
                Accessible.name: TranslationManager.translate("settings.bluetooth.copyemail", "Copy email address") + " decenzalogs@kulitorum.com"
                Accessible.focusable: true
                Accessible.onPressAction: emailMouseArea.clicked(null)

                RowLayout {
                    anchors.centerIn: parent
                    spacing: Theme.scaled(8)

                    Text {
                        text: emailBox.copied
                              ? TranslationManager.translate("common.copied", "✓ Copied!")
                              : "decenzalogs@kulitorum.com"
                        color: Theme.accentColor
                        font.pixelSize: Theme.bodyFont.pixelSize
                        font.bold: true
                        Accessible.ignored: true
                    }

                    Text {
                        text: "⧉"
                        color: Theme.accentColor
                        font.pixelSize: Theme.bodyFont.pixelSize
                        visible: !emailBox.copied
                        Accessible.ignored: true
                    }
                }

                MouseArea {
                    id: emailMouseArea
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    hoverEnabled: true
                    enabled: connectionsTab.supportEmailClipboardRequestId.length === 0
                    onClicked: connectionsTab.copySupportEmail()
                }

                Timer {
                    id: copyResetTimer
                    interval: 2000
                    onTriggered: emailBox.copied = false
                }
            }

            // Instructions
            Text {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                Layout.topMargin: Theme.scaled(12)
                text: TranslationManager.translate("settings.bluetooth.shareLogInclude", "Please include your scale model and describe the issue.")
                color: Theme.textSecondaryColor
                font.pixelSize: Theme.captionFont.pixelSize
                wrapMode: Text.Wrap
            }

            ProgressBar {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                visible: connectionLogDownload.busy
                indeterminate: true
                Accessible.name: TranslationManager.translate("settings.debug.preparingLog", "Preparing log download")
            }

            // Buttons row
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: Theme.scaled(20)
                Layout.bottomMargin: Theme.scaled(15)
                Layout.leftMargin: Theme.scaled(20)
                Layout.rightMargin: Theme.scaled(20)
                spacing: Theme.scaled(12)

                Text {
                    id: shareLogCancel
                    text: TranslationManager.translate("common.cancel", "Cancel")
                    color: Theme.accentColor
                    font.pixelSize: Theme.labelFont.pixelSize

                    Accessible.role: Accessible.Button
                    Accessible.name: shareLogCancel.text
                    Accessible.focusable: true
                    Accessible.onPressAction: shareLogDialog.close()

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: shareLogDialog.close()
                    }
                }

                Item { Layout.fillWidth: true }

                // Share button
                Rectangle {
                    Layout.preferredWidth: Theme.scaled(140)
                    Layout.preferredHeight: Theme.scaled(36)
                    enabled: connectionLogDownload.ready && !connectionLogDownload.busy
                    opacity: enabled ? 1 : 0.5
                    color: Theme.accentColor
                    radius: Theme.scaled(6)

                    Accessible.role: Accessible.Button
                    Accessible.name: TranslationManager.translate("settings.bluetooth.shareNow", "Share Log File")
                    Accessible.focusable: true
                    Accessible.onPressAction: shareLogArea.clicked(null)

                    Text {
                        anchors.centerIn: parent
                        text: TranslationManager.translate("settings.bluetooth.shareNow", "Share Log File")
                        color: Theme.textOnFill(Theme.accentColor)
                        font.pixelSize: Theme.labelFont.pixelSize
                        font.bold: true
                        Accessible.ignored: true
                    }

                    MouseArea {
                        id: shareLogArea
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            // The system log, not the scale log: the scale-only file omits
                            // the DE1 and everything else that ran alongside the failure.
                            if (!connectionLogDownload.start("zip"))
                                connectionOperationError.show(TranslationManager.translate(
                                    "settings.connections.logDownloadUnavailable", "The debug log download is unavailable."))
                        }
                    }
                }
            }
        }
    }

    // Add WiFi Scale Dialog: an IP address or mDNS name for a scale discovery isn't finding.
    DecenzaDialog {
        id: addWifiScaleDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        closePolicy: Dialog.CloseOnEscape | Dialog.CloseOnPressOutside
        width: Math.min((parent ? parent.width : Theme.scaled(420)) * 0.85, Theme.scaled(420))
        padding: 0

        // mDNS lookup state. A found hostname is offered as a one-tap shortcut.
        property bool mdnsSearching: false
        property string mdnsHostname: ""
        property string mdnsIp: ""
        readonly property bool mdnsFound: mdnsHostname.length > 0

        onOpened: {
            wifiScaleHostField.text = connectionsTab.lastManualWifiHost
            wifiScaleHostField.forceActiveFocus()
            if (connectionsTab.manualWifiProbeRequestId.length === 0) {
                mdnsHostname = ""
                mdnsIp = ""
                mdnsSearching = true
                connectionsTab.manualWifiProbeRequestId =
                    connectionsTab.request("probeManualWifi", {})
            } else {
                mdnsSearching = mdnsHostname.length === 0
            }
        }

        function submitWifiScale() {
            Keyboard.commit()  // flush in-progress IME word before reading text
            var host = wifiScaleHostField.text.trim()
            if (host.length === 0)
                return
            connectionsTab.lastManualWifiHost = host
            var probeRequestId = connectionsTab.manualWifiProbeRequestId
            connectionsTab.manualWifiProbeRequestId = ""
            addWifiScaleDialog.close()
            connectionsTab.manualWifiConnectRequestId =
                connectionsTab.request("connectManualWifi", probeRequestId.length
                    ? { hostname: host, probeRequestId: probeRequestId }
                    : { hostname: host })
        }

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.primaryContrastColor
            border.width: 1
        }

        contentItem: KeyboardAwareContainer {
            id: wifiScaleKbContainer
            inOverlay: true
            textFields: [wifiScaleHostField]
            targetFlickable: wifiScaleFlick
            implicitWidth: addWifiScaleDialog.availableWidth
            implicitHeight: Math.min(wifiScaleCol.implicitHeight,
                                     addWifiScaleDialog.parent ? addWifiScaleDialog.parent.height * 0.9
                                                               : wifiScaleCol.implicitHeight)

            Flickable {
                id: wifiScaleFlick
                anchors.fill: parent
                contentHeight: wifiScaleCol.implicitHeight + wifiScaleKbContainer.estimatedKeyboardHeight
                contentWidth: parent.width
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick

                ColumnLayout {
                    id: wifiScaleCol
                    width: parent.width
                    spacing: 0

                    // Title
                    Text {
                        Layout.fillWidth: true
                        Layout.topMargin: Theme.scaled(20)
                        Layout.bottomMargin: Theme.scaled(15)
                        text: TranslationManager.translate("settings.bluetooth.addWifiScaleTitle", "Add WiFi Scale")
                        color: Theme.textColor
                        font.pixelSize: Theme.bodyFont.pixelSize
                        font.bold: true
                        horizontalAlignment: Text.AlignHCenter
                    }

                    // Instructions
                    Text {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                        text: TranslationManager.translate("settings.bluetooth.addWifiScaleInstructions",
                              "Enter the scale's IP address or name.")
                        color: Theme.textColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        wrapMode: Text.Wrap
                    }

                    // mDNS searching indicator
                    Text {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                        Layout.topMargin: Theme.scaled(12)
                        visible: addWifiScaleDialog.mdnsSearching && !addWifiScaleDialog.mdnsFound
                        text: TranslationManager.translate("settings.bluetooth.mdnsSearching",
                                                           "Searching the network for a scale...")
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.captionFont.pixelSize
                        font.italic: true
                    }

                    // mDNS-discovered scale suggestion
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                        Layout.topMargin: Theme.scaled(12)
                        Layout.preferredHeight: visible ? mdnsRow.implicitHeight + Theme.scaled(16) : 0
                        visible: addWifiScaleDialog.mdnsFound
                        color: Qt.darker(Theme.accentColor, 1.4)
                        radius: Theme.scaled(6)
                        border.color: Theme.accentColor
                        border.width: 1

                        RowLayout {
                            id: mdnsRow
                            anchors.fill: parent
                            anchors.margins: Theme.scaled(8)
                            spacing: Theme.scaled(8)

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: Theme.scaled(2)

                                Text {
                                    Layout.fillWidth: true
                                    text: TranslationManager.translate("settings.bluetooth.mdnsFoundTitle",
                                                                       "Scale found on this network")
                                    color: Theme.textColor
                                    font.pixelSize: Theme.labelFont.pixelSize
                                    font.bold: true
                                    wrapMode: Text.Wrap
                                }
                                Text {
                                    Layout.fillWidth: true
                                    text: addWifiScaleDialog.mdnsHostname
                                        + (addWifiScaleDialog.mdnsIp.length > 0
                                           ? " (" + addWifiScaleDialog.mdnsIp + ")"
                                           : "")
                                    color: Theme.textSecondaryColor
                                    font.pixelSize: Theme.captionFont.pixelSize
                                    wrapMode: Text.Wrap
                                }
                            }

                            AccessibleButton {
                                text: TranslationManager.translate("settings.bluetooth.mdnsFoundUse", "Use")
                                accessibleName: TranslationManager.translate("settings.bluetooth.mdnsFoundUseAccessible",
                                                                              "Use the discovered WiFi scale")
                                primary: true
                                onClicked: {
                                    var host = addWifiScaleDialog.mdnsHostname
                                    var ip = addWifiScaleDialog.mdnsIp
                                    connectionsTab.lastManualWifiHost = host
                                    var probeRequestId = connectionsTab.manualWifiProbeRequestId
                                    connectionsTab.manualWifiProbeRequestId = ""
                                    addWifiScaleDialog.close()
                                    var args = { hostname: host, resolvedIp: ip }
                                    if (probeRequestId.length)
                                        args.probeRequestId = probeRequestId
                                    connectionsTab.manualWifiConnectRequestId =
                                        connectionsTab.request("connectManualWifi", args)
                                }
                            }
                        }
                    }

                    // IP / name input
                    StyledTextField {
                        id: wifiScaleHostField
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                        Layout.topMargin: Theme.scaled(12)
                        placeholder: TranslationManager.translate("settings.bluetooth.addWifiScalePlaceholder", "192.168.1.50 or hds.local")
                        accessibleName: TranslationManager.translate("settings.bluetooth.addWifiScaleField", "WiFi scale IP address or name")
                        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
                        Keys.onReturnPressed: addWifiScaleDialog.submitWifiScale()
                        Keys.onEnterPressed: addWifiScaleDialog.submitWifiScale()
                    }

                    // Buttons row
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.topMargin: Theme.scaled(20)
                        Layout.bottomMargin: Theme.scaled(15)
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                        spacing: Theme.scaled(12)

                        Item { Layout.fillWidth: true }

                        AccessibleButton {
                            text: TranslationManager.translate("common.cancel", "Cancel")
                            accessibleName: TranslationManager.translate("common.cancel", "Cancel")
                            subtle: true
                            onClicked: addWifiScaleDialog.close()
                        }

                        AccessibleButton {
                            text: TranslationManager.translate("settings.bluetooth.connect", "Connect")
                            accessibleName: TranslationManager.translate("settings.bluetooth.addWifiScaleConnect", "Connect to WiFi scale")
                            primary: true
                            enabled: wifiScaleHostField.text.trim().length > 0
                            onClicked: addWifiScaleDialog.submitWifiScale()
                        }
                    }
                }
            }
        }
    }

    // Shown when the typed address is not verified as an HDS scale (timeout or socket
    // error). Without it the user silently gets a saved primary redialed forever (#1281).
    DecenzaDialog {
        id: manualWifiFailedDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        closePolicy: Dialog.CloseOnEscape | Dialog.CloseOnPressOutside
        width: Math.min((parent ? parent.width : Theme.scaled(420)) * 0.85, Theme.scaled(420))
        padding: Theme.scaled(20)

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.primaryContrastColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: Theme.scaled(12)

            Text {
                Layout.fillWidth: true
                text: TranslationManager.translate("settings.bluetooth.manualWifiFailed.title",
                                                   "No scale found")
                color: Theme.textColor
                font.pixelSize: Theme.bodyFont.pixelSize
                font.bold: true
                horizontalAlignment: Text.AlignHCenter
            }

            Text {
                Layout.fillWidth: true
                text: TranslationManager.translate("settings.bluetooth.manualWifiFailed.body",
                                                   "Couldn't verify a Decent WiFi scale at %1. Check the address and that the scale is on the same network, then try again.").arg(connectionsTab.lastManualWifiHost)
                color: Theme.textColor
                font.pixelSize: Theme.labelFont.pixelSize
                wrapMode: Text.Wrap
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(12)

                Item { Layout.fillWidth: true }

                AccessibleButton {
                    text: TranslationManager.translate("common.button.ok", "OK")
                    accessibleName: TranslationManager.translate("common.accessibility.dismissDialog", "Dismiss dialog")
                    primary: true
                    onClicked: manualWifiFailedDialog.close()
                }
            }
        }
    }

    Connections {
        target: SettingsConnectionsService
        function onManualWifiValidationFailed(requestId, hostnameOrIp) {
            if (requestId !== connectionsTab.manualWifiConnectRequestId) return
            connectionsTab.manualWifiConnectRequestId = ""
            connectionsTab.lastManualWifiHost = hostnameOrIp
            // Don't stack on top of the entry dialog if the user reopened it
            if (addWifiScaleDialog.opened) addWifiScaleDialog.close()
            manualWifiFailedDialog.open()
        }
        function onManualWifiValidationSucceeded(requestId, hostnameOrIp) {
            if (requestId !== connectionsTab.manualWifiConnectRequestId) return
            connectionsTab.manualWifiConnectRequestId = ""
            // The scale-connected indicator reports success; close a reopened entry dialog.
            if (addWifiScaleDialog.opened) addWifiScaleDialog.close()
        }
        function onManualWifiValidationCancelled(requestId) {
            if (requestId !== connectionsTab.manualWifiConnectRequestId) return
            connectionsTab.manualWifiConnectRequestId = ""
        }
        function onManualWifiMdnsDiscovered(requestId, hostname, ip) {
            if (requestId !== connectionsTab.manualWifiProbeRequestId) return
            if (!addWifiScaleDialog.opened) {
                addWifiScaleDialog.mdnsHostname = hostname
                addWifiScaleDialog.mdnsIp = ip
                addWifiScaleDialog.mdnsSearching = false
                return
            }
            if (wifiScaleHostField.text.length > 0) {
                addWifiScaleDialog.mdnsSearching = false
                return
            }
            addWifiScaleDialog.mdnsHostname = hostname
            addWifiScaleDialog.mdnsIp = ip
            addWifiScaleDialog.mdnsSearching = false
        }
        function onManualWifiMdnsProbeFinished(requestId) {
            if (requestId !== connectionsTab.manualWifiProbeRequestId) return
            connectionsTab.manualWifiProbeRequestId = ""
            addWifiScaleDialog.mdnsSearching = false
        }
    }

    GridLayout {
        anchors.fill: parent
        columns: connectionsTab.width >= connectionsTab.height ? 2 : 1
        columnSpacing: Theme.spacingMedium
        rowSpacing: Theme.spacingMedium

        // Left column: Network on top, Machine below it. It scrolls when both do not
        // fit, rather than squeezing Machine below what its content needs.
        Flickable {
            id: leftColumn
            Layout.fillWidth: true
            Layout.fillHeight: true
            implicitWidth: leftColumnLayout.implicitWidth
            contentHeight: leftColumnLayout.height
            clip: true
            boundsBehavior: Flickable.StopAtBounds

        ColumnLayout {
            id: leftColumnLayout
            width: leftColumn.width
            height: Math.max(leftColumn.height,
                             networkCard.implicitHeight + spacing + machineCard.contentImplicitHeight)
            spacing: Theme.spacingMedium

            SettingsCard {
                id: networkCard
                searchId: "networkCard"
                title: TranslationManager.translate("settings.network.title", "Network")
                description: TranslationManager.translate("settings.network.description", "Web access, sign-in security and Remote Web Access through Tailscale")
                keywords: ["network", "server", "http", "https", "web", "browser", "remote", "share", "security", "totp", "authenticator", "password", "encryption", "tailscale", "funnel", "qr", "phone"]
                showHeader: false
                spacing: Theme.scaled(10)

                Tr {
                    key: "settings.network.title"
                    fallback: "Network"
                    color: Theme.textColor
                    font.pixelSize: Theme.bodyFont.pixelSize
                    font.bold: true
                    Accessible.role: Accessible.Heading
                }

                // Enable Network (stored as shotServerEnabled)
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(8)

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(2)
                        Tr {
                            key: "settings.network.enable"
                            fallback: "Enable Network"
                            color: Theme.textColor
                            font.pixelSize: Theme.labelFont.pixelSize
                        }
                        Tr {
                            key: "settings.data.enableserverdesc"
                            fallback: "Access shot data, layout editor, and AI from your browser"
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.labelFont.pixelSize
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                        }
                    }

                    StyledSwitch {
                        SettingsSearch.keywords: ["server"]
                        checked: networkPreferenceWrite.displayedValue("shotServerEnabled", connectionsTab.networkEnabled)
                        accessibleName: TranslationManager.translate("settings.network.enable", "Enable Network")
                        enabled: networkPreferenceWrite.ready && !BrowserDisplay.remoteWebAccess
                        onToggled: networkPreferenceWrite.submit("shotServerEnabled", checked)
                    }
                }

                // Each of these would end this browser's own connection, with no
                // way back from here.
                Tr {
                    Layout.fillWidth: true
                    visible: BrowserDisplay.remoteWebAccess
                    key: "settings.network.remoteHere"
                    fallback: "You're connected through Remote Web Access. Turning the network or Remote Web Access off, signing out of Tailscale and making a new link are done on the device or from home."
                    color: Theme.warningColor
                    font.pixelSize: Theme.labelFont.pixelSize
                    wrapMode: Text.WordWrap
                }

                // LAN address
                RowLayout {
                    id: serverStatusRow
                    Layout.fillWidth: true
                    spacing: Theme.scaled(6)
                    visible: connectionsTab.networkEnabled

                    property bool serverRunning: connectionsTab.shotServerSnapshot.running === true
                    property bool secured: serverStatusRow.serverRunning && connectionsTab.shotServerSnapshot.webSecurityEnabled === true &&
                                           connectionsTab.shotServerSnapshot.hasTotpSecret === true

                    Rectangle {
                        Layout.preferredWidth: Theme.scaled(8)
                        Layout.preferredHeight: Theme.scaled(8)
                        radius: Theme.scaled(4)
                        color: !serverStatusRow.serverRunning ? Theme.errorColor :
                               serverStatusRow.secured ? Theme.successColor : Theme.textSecondaryColor
                        Accessible.ignored: true
                    }

                    Text {
                        text: {
                            if (!ShotServerSettingsService.ready)
                                return TranslationManager.translate("settings.data.serverUnavailable",
                                    "Host server status is unavailable while disconnected.");
                            if (!serverStatusRow.serverRunning)
                                return TranslationManager.translate("settings.data.serverstarting", "Starting...");
                            var url = connectionsTab.shotServerSnapshot.url || "";
                            if (serverStatusRow.secured)
                                return url + " • " + TranslationManager.translate("settings.data.secured", "Secured");
                            return url;
                        }
                        color: serverStatusRow.secured ? Theme.successColor :
                               serverStatusRow.serverRunning ? Theme.textColor : Theme.textSecondaryColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        font.underline: serverStatusRow.serverRunning
                        Layout.fillWidth: true
                        elide: Text.ElideMiddle

                        AccessibleMouseArea {
                            anchors.fill: parent
                            enabled: serverStatusRow.serverRunning
                            accessibleName: TranslationManager.translate("settings.search.serverAddress", "Open web server address")
                            accessibleRole: Accessible.Link
                            cursorShape: Qt.PointingHandCursor
                            onAccessibleClicked: connectionsTab.openExternal(connectionsTab.shotServerSnapshot.url || "")
                        }
                    }
                }

                // Require authenticator code
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(8)
                    visible: connectionsTab.networkEnabled

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(2)
                        Tr {
                            key: "settings.data.requireAuthenticator"
                            fallback: "Require authenticator code"
                            color: Theme.textColor
                            font.pixelSize: Theme.labelFont.pixelSize
                        }
                        Tr {
                            key: "settings.data.requireAuthenticatorDescription"
                            fallback: "Require a code from your authenticator app to sign in."
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.labelFont.pixelSize
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                        }
                    }

                    StyledSwitch {
                        SettingsSearch.keywords: ["enable", "security"]
                        checked: networkPreferenceWrite.displayedValue("webSecurityEnabled", connectionsTab.preference("network.webSecurityEnabled", false))
                        accessibleName: TranslationManager.translate("settings.data.requireAuthenticator", "Require authenticator code")
                        enabled: networkPreferenceWrite.ready
                        onToggled: networkPreferenceWrite.submit("webSecurityEnabled", checked)
                    }
                }

                AccessibleButton {
                    Layout.fillWidth: true
                    primary: true
                    visible: connectionsTab.networkEnabled && connectionsTab.shotServerSnapshot.webSecurityEnabled === true
                             && connectionsTab.shotServerSnapshot.hasTotpSecret !== true
                    text: TranslationManager.translate("settings.data.setuptotp", "Set Up Authenticator")
                    accessibleName: TranslationManager.translate("settings.data.setuptotpAccessible",
                        "Set up authenticator app for web access security")
                    enabled: ShotServerSettingsService.ready && !ShotServerSettingsService.busy
                    onClicked: connectionsTab.executeShotServer("generateTotpSetup", {})
                }

                AccessibleButton {
                    Layout.fillWidth: true
                    destructive: true
                    visible: connectionsTab.networkEnabled && connectionsTab.shotServerSnapshot.webSecurityEnabled === true
                             && connectionsTab.shotServerSnapshot.hasTotpSecret === true
                    text: TranslationManager.translate("settings.data.resettotp", "Reset Security")
                    accessibleName: TranslationManager.translate("settings.data.resettotpAccessible",
                        "Remove authenticator and all web sessions")
                    enabled: ShotServerSettingsService.ready && !ShotServerSettingsService.busy
                    onClicked: totpResetDialog.open()
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: Theme.borderColor
                    Accessible.ignored: true
                }

                // Remote Web Access
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(8)

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(2)
                        Tr {
                            key: "settings.network.remoteWeb"
                            fallback: "Remote Web Access"
                            color: Theme.textColor
                            font.pixelSize: Theme.labelFont.pixelSize
                        }
                        Text {
                            Layout.fillWidth: true
                            text: connectionsTab.shotServerSnapshot.tunnelAvailable !== true
                                ? TranslationManager.translate("settings.ai.remoteMcp.mode.tailscaleUnavailable", "Not included in this build.")
                                : !connectionsTab.networkEnabled
                                ? TranslationManager.translate("settings.network.remoteWeb.needsNetwork", "Turn on Enable Network first.")
                                : TranslationManager.translate("settings.network.remoteWeb.description",
                                    "Open the web interface from anywhere, such as your phone, through a private Tailscale link.")
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.labelFont.pixelSize
                            wrapMode: Text.WordWrap
                        }
                    }

                    StyledSwitch {
                        checked: networkPreferenceWrite.displayedValue("remoteWebEnabled", connectionsTab.remoteWebEnabled)
                        accessibleName: TranslationManager.translate("settings.network.remoteWeb", "Remote Web Access")
                        enabled: networkPreferenceWrite.ready && connectionsTab.networkEnabled
                                 && connectionsTab.shotServerSnapshot.tunnelAvailable === true
                                 && !BrowserDisplay.remoteWebAccess
                        onToggled: networkPreferenceWrite.submit("remoteWebEnabled", checked)
                    }
                }

                // Tailscale node: shared by Remote Web Access and the remote MCP connector.
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(8)
                    visible: connectionsTab.tailscaleInUse && connectionsTab.shotServerSnapshot.tunnelAvailable === true

                    Text {
                        Layout.fillWidth: true
                        text: TranslationManager.translate("settings.network.tailscaleStatus", "Tailscale: %1")
                            .arg(connectionsTab.remoteAccessStatusText())
                        color: (connectionsTab.shotServerSnapshot.remoteAccessStatus || "off") === "error" ? Theme.errorColor
                             : (connectionsTab.shotServerSnapshot.remoteAccessStatus || "off") === "active" ? Theme.successColor
                             : Theme.textSecondaryColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        wrapMode: Text.WordWrap
                    }

                    // Sign-in, while the node waits for the user to authorize it.
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(6)
                        visible: connectionsTab.tailscaleLoginUrl.length > 0

                        Tr {
                            key: "settings.ai.remoteMcp.tailscaleLoginLabel"
                            fallback: "Sign in to Tailscale"
                            color: Theme.textColor
                            font.pixelSize: Theme.labelFont.pixelSize
                            font.bold: true
                        }
                        Tr {
                            key: "settings.ai.remoteMcp.tailscaleLoginHint"
                            fallback: "Open this link (or scan the code) to authorize this device on your tailnet. You may also need to approve Funnel for it in the Tailscale admin console."
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.labelFont.pixelSize
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.scaled(8)
                            Text {
                                Layout.fillWidth: true
                                text: connectionsTab.tailscaleLoginUrl
                                color: Theme.accentColor
                                font.pixelSize: Theme.labelFont.pixelSize
                                wrapMode: Text.WrapAnywhere
                                AccessibleMouseArea {
                                    anchors.fill: parent
                                    accessibleName: TranslationManager.translate("settings.ai.remoteMcp.tailscaleLoginAccessible", "Open Tailscale login page")
                                    accessibleRole: Accessible.Link
                                    cursorShape: Qt.PointingHandCursor
                                    onAccessibleClicked: connectionsTab.openExternal(connectionsTab.tailscaleLoginUrl)
                                }
                            }
                            AccessibleButton {
                                text: TranslationManager.translate("common.button.copy", "Copy")
                                accessibleName: TranslationManager.translate("settings.ai.remoteMcp.tailscaleLoginCopy", "Copy Tailscale login URL")
                                onClicked: connectionsTab.copyText(connectionsTab.tailscaleLoginUrl, false)
                            }
                        }
                        Rectangle {
                            Layout.alignment: Qt.AlignHCenter
                            Layout.preferredWidth: Theme.scaled(150)
                            Layout.preferredHeight: Theme.scaled(150)
                            color: "#ffffff"
                            radius: Theme.scaled(8)
                            Accessible.role: Accessible.Graphic
                            Accessible.name: TranslationManager.translate("settings.ai.remoteMcp.tailscaleLoginQr", "QR code of the Tailscale login URL")
                            QrCode {
                                anchors.fill: parent
                                anchors.margins: Theme.scaled(8)
                                value: connectionsTab.tailscaleLoginUrl
                                Accessible.ignored: true
                            }
                        }
                    }

                    // One-time Funnel setup
                    AccessibleButton {
                        Layout.fillWidth: true
                        visible: connectionsTab.shotServerSnapshot.tailscaleSetupNeeded === true
                        text: TranslationManager.translate("settings.ai.remoteMcp.tailscaleSetupButton", "Set up Tailscale Funnel (one-time)…")
                        accessibleName: TranslationManager.translate("settings.ai.remoteMcp.tailscaleSetupAccessible", "Open Tailscale Funnel setup instructions")
                        warning: (connectionsTab.shotServerSnapshot.remoteAccessStatus || "off") === "error"
                        onClicked: tailscaleSetupDialog.open()
                    }
                }

                // The safe URL, once the public address answers.
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(6)
                    visible: connectionsTab.networkEnabled && connectionsTab.remoteWebEnabled
                             && connectionsTab.remoteWebSafeUrl.length > 0

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(8)
                        Text {
                            Layout.fillWidth: true
                            text: connectionsTab.remoteWebSafeUrl
                            color: Theme.accentColor
                            font.pixelSize: Theme.labelFont.pixelSize
                            font.underline: true
                            wrapMode: Text.WrapAnywhere
                            AccessibleMouseArea {
                                anchors.fill: parent
                                accessibleName: TranslationManager.translate("settings.network.remoteWeb.openAccessible",
                                    "Open the Remote Web Access link in your browser")
                                accessibleRole: Accessible.Link
                                cursorShape: Qt.PointingHandCursor
                                onAccessibleClicked: connectionsTab.openExternal(connectionsTab.remoteWebSafeUrl)
                            }
                        }
                        AccessibleButton {
                            text: TranslationManager.translate("common.button.copy", "Copy")
                            accessibleName: TranslationManager.translate("settings.network.remoteWeb.copyAccessible", "Copy Remote Web Access link")
                            onClicked: connectionsTab.copyText(connectionsTab.remoteWebSafeUrl, false)
                        }
                    }
                    Rectangle {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.preferredWidth: Theme.scaled(150)
                        Layout.preferredHeight: Theme.scaled(150)
                        color: "#ffffff"
                        radius: Theme.scaled(8)
                        Accessible.role: Accessible.Graphic
                        Accessible.name: TranslationManager.translate("settings.network.remoteWeb.qrAccessible",
                            "QR code of the Remote Web Access link. Use the Copy button if you cannot scan it.")
                        QrCode {
                            anchors.fill: parent
                            anchors.margins: Theme.scaled(8)
                            value: connectionsTab.remoteWebSafeUrl
                            Accessible.ignored: true
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        text: connectionsTab.shotServerSnapshot.webSecurityEnabled === true
                            ? TranslationManager.translate("settings.network.remoteWeb.secured",
                                "Scan with your phone. You'll be asked for your authenticator code.")
                            : TranslationManager.translate("settings.network.remoteWeb.unsecured",
                                "Anyone with this link can control your machine. Turn on “Require authenticator code” to also ask for a code.")
                        color: connectionsTab.shotServerSnapshot.webSecurityEnabled === true ? Theme.textSecondaryColor : Theme.warningColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        wrapMode: Text.WordWrap
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(8)
                        Tr {
                            Layout.fillWidth: true
                            key: "settings.network.remoteWeb.rotateHint"
                            fallback: "New link: signs out every browser using this one. The AI connector keeps working."
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.labelFont.pixelSize
                            wrapMode: Text.WordWrap
                        }
                        AccessibleButton {
                            text: TranslationManager.translate("settings.ai.remoteMcp.rotateButton", "Rotate")
                            accessibleName: TranslationManager.translate("settings.network.remoteWeb.rotateAccessible", "Rotate the Remote Web Access link")
                            destructive: true
                            enabled: ShotServerSettingsService.ready && !ShotServerSettingsService.busy
                                     && !BrowserDisplay.remoteWebAccess
                            onClicked: rotateRemoteWebDialog.open()
                        }
                    }
                }

                // Sign out of Tailscale: the recovery for a login that keeps failing,
                // so it stays reachable while the node waits for login.
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(8)
                    visible: connectionsTab.tailscaleInUse && connectionsTab.shotServerSnapshot.tunnelAvailable === true

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(2)
                        Tr {
                            key: "settings.ai.remoteMcp.tailscaleSignout.label"
                            fallback: "Sign out of Tailscale"
                            color: Theme.textColor
                            font.pixelSize: Theme.labelFont.pixelSize
                        }
                        Tr {
                            key: "settings.ai.remoteMcp.tailscaleSignout.hint"
                            fallback: "Clears this device's tailnet identity. Use this if login keeps failing (\"device already exists\" or a 403 error) — then sign in again with the account you want."
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.labelFont.pixelSize
                            wrapMode: Text.WordWrap
                            Layout.fillWidth: true
                        }
                    }
                    AccessibleButton {
                        text: TranslationManager.translate("settings.ai.remoteMcp.tailscaleSignout.button", "Sign out")
                        accessibleName: TranslationManager.translate("settings.ai.remoteMcp.tailscaleSignout.accessible", "Sign out of Tailscale and clear this device's tailnet identity")
                        destructive: true
                        enabled: ShotServerSettingsService.ready && !ShotServerSettingsService.busy
                                 && !BrowserDisplay.remoteWebAccess
                        onClicked: tailscaleSignoutDialog.open()
                    }
                }
            }

            // Machine Connection
            SettingsCard {
                id: machineCard
                searchId: "machineConnection"
                title: TranslationManager.translate("settings.bluetooth.machine", "Machine")
                description: TranslationManager.translate("settings.search.machineConnectionDesc", "Connect to DE1 via Bluetooth or USB")
                keywords: ["ble", "bluetooth", "usb", "pair", "connect", "device", "machine"]
                showHeader: false
                fillContent: true
                spacing: Theme.scaled(10)

                // === USB-C view (never on iOS) ===
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: connectionsTab.usbAvailable && connectionsTab.usbState.de1Connected
                    spacing: Theme.scaled(10)

                    // Title row with status badge
                    RowLayout {
                        Layout.fillWidth: true

                        Text {
                            text: TranslationManager.translate("connections.usb.de1Title", "DE1 Machine (USB)")
                            color: Theme.textColor
                            font.pixelSize: Theme.bodyFont.pixelSize
                            font.bold: true
                        }

                        Item { Layout.fillWidth: true }

                        Rectangle {
                            Layout.preferredWidth: usbStatusText.implicitWidth + Theme.scaled(16)
                            Layout.preferredHeight: Theme.scaled(24)
                            radius: Theme.scaled(12)
                            color: connectionsTab.de1State.connected
                                   ? Qt.rgba(Theme.successColor.r, Theme.successColor.g, Theme.successColor.b, 0.2)
                                   : Qt.rgba(Theme.warningColor.r, Theme.warningColor.g, Theme.warningColor.b, 0.2)

                            Text {
                                id: usbStatusText
                                anchors.centerIn: parent
                                text: connectionsTab.de1State.connected ? TranslationManager.translate("connections.connected", "Connected") : TranslationManager.translate("connections.connecting", "Connecting...")
                                color: connectionsTab.de1State.connected ? Theme.successColor : Theme.warningColor
                                font.pixelSize: Theme.captionFont.pixelSize
                                font.bold: true
                            }
                        }
                    }

                    // Connection type indicator
                    Text {
                        text: TranslationManager.translate("settings.connections.transport", "Transport:") + " " + (connectionsTab.de1State.connectionType || "USB-C")
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.labelFont.pixelSize
                    }

                    // Port info
                    Text {
                        text: TranslationManager.translate("settings.connections.port", "Port:") + " " + (connectionsTab.usbAvailable ? connectionsTab.usbState.portName : "")
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.labelFont.pixelSize
                    }

                    // Serial number
                    Text {
                        text: TranslationManager.translate("settings.connections.serial", "Serial:") + " " + (connectionsTab.usbAvailable ? connectionsTab.usbState.serialNumber : "")
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        visible: connectionsTab.usbAvailable && connectionsTab.usbState.serialNumber !== ""
                    }

                    // Firmware version
                    Text {
                        text: TranslationManager.translate("settings.bluetooth.firmware", "Firmware:") + " " + (connectionsTab.de1State.firmwareVersion || TranslationManager.translate("settings.bluetooth.unknown", "Unknown"))
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        visible: connectionsTab.de1State.connected
                    }

                    // Machine state
                    Text {
                        text: TranslationManager.translate("settings.connections.state", "State:") + " " + connectionsTab.de1State.stateString
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        visible: connectionsTab.de1State.connected
                    }

                    AccessibleButton {
                        text: TranslationManager.translate("settings.connections.disconnect", "Disconnect USB")
                        accessibleName: TranslationManager.translate("settings.connections.accessible.disconnectUsb", "Disconnect DE1 USB connection")
                        Layout.alignment: Qt.AlignLeft
                        onClicked: connectionsTab.request("disconnectUsb", {})
                    }

                    // USB-C connection log. Reads [DE1] from the system log like the BLE
                    // branch below, so the two views of one machine never disagree, and
                    // there is no per-signal wiring to go stale. [Bluetooth] because the
                    // scale paired below needs the radio, and an adapter fault carries
                    // neither device's marker.
                    SubsystemLogView {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumHeight: Theme.scaled(120)
                        markers: ["[DE1]", "[Bluetooth]"]
                        accessibleName: TranslationManager.translate("settings.connections.usbLog", "USB connection log")
                    }
                }

                // === BLE view (always on iOS) ===
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: !connectionsTab.usbAvailable || !connectionsTab.usbState.de1Connected
                    spacing: Theme.scaled(10)

                    Tr {
                        key: "settings.bluetooth.machine"
                        fallback: "Machine"
                        color: Theme.textColor
                        font.pixelSize: Theme.bodyFont.pixelSize
                        font.bold: true
                    }

                    // Bluetooth off warning
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: btOffRow.implicitHeight + Theme.scaled(16)
                        color: Qt.rgba(Theme.errorColor.r, Theme.errorColor.g, Theme.errorColor.b, 0.15)
                        radius: Theme.scaled(6)
                        border.color: Theme.errorColor
                        border.width: 1
                        visible: !connectionsTab.connectionSnapshot.bluetoothAvailable

                        RowLayout {
                            id: btOffRow
                            anchors {
                                left: parent.left
                                right: parent.right
                                verticalCenter: parent.verticalCenter
                                margins: Theme.scaled(10)
                            }
                            spacing: Theme.scaled(8)

                            Image {
                                source: "qrc:/icons/bluetooth.svg"
                                // sourceSize is load-bearing: without it bluetooth.svg's 649×649
                                // viewBox is the implicit size RowLayout uses, a giant icon on Linux (#830).
                                sourceSize.width: Theme.scaled(18)
                                sourceSize.height: Theme.scaled(18)
                                Layout.preferredWidth: Theme.scaled(18)
                                Layout.preferredHeight: Theme.scaled(18)
                                fillMode: Image.PreserveAspectFit
                            }

                            Tr {
                                Layout.fillWidth: true
                                key: "settings.bluetooth.btOff"
                                fallback: "Bluetooth is turned off. Enable Bluetooth to connect to your DE1."
                                color: Theme.errorColor
                                font.pixelSize: Theme.labelFont.pixelSize
                                wrapMode: Text.Wrap
                                Accessible.ignored: true
                            }

                            AccessibleButton {
                                text: TranslationManager.translate("settings.bluetooth.openSettings", "Open Settings")
                                accessibleName: TranslationManager.translate("settings.bluetooth.btOff", "Bluetooth is turned off. Enable Bluetooth to connect to your DE1.") + " " + TranslationManager.translate("settings.bluetooth.openBtSettings", "Open Bluetooth settings")
                                onClicked: connectionsTab.request("openBluetoothSettings", {})
                            }
                        }

                        Accessible.ignored: true
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Tr {
                            key: "settings.bluetooth.status"
                            fallback: "Status:"
                            color: Theme.textSecondaryColor
                        }

                        Tr {
                            key: "settings.bluetooth.connected"
                            fallback: "Connected"
                            visible: connectionsTab.de1State.connected && !connectionsTab.de1State.simulationMode
                            color: Theme.successColor
                        }

                        Tr {
                            key: "settings.bluetooth.simulated"
                            fallback: "Simulated"
                            visible: connectionsTab.de1State.connected && connectionsTab.de1State.simulationMode
                            color: Theme.warningColor
                        }

                        Tr {
                            key: "settings.bluetooth.disconnected"
                            fallback: "Disconnected"
                            visible: !connectionsTab.de1State.connected
                            color: Theme.errorColor
                        }

                    }

                    Text {
                        text: TranslationManager.translate("settings.bluetooth.firmware", "Firmware:") + " " + (connectionsTab.de1State.firmwareVersion || TranslationManager.translate("settings.bluetooth.unknown", "Unknown"))
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        visible: connectionsTab.de1State.connected && !connectionsTab.de1State.simulationMode
                    }

                    ListView {
                        id: de1DeviceList
                        SettingsSearch.title: TranslationManager.translate("settings.search.discoveredMachines", "Discovered machines")
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.scaled(60)
                        clip: true
                        visible: !connectionsTab.de1State.connected
                        model: connectionsTab.discoveredDevices

                        delegate: ItemDelegate {
                            id: delegate
                            required property var modelData

                            width: ListView.view.width
                            contentItem: Text {
                                text: delegate.modelData.name + " (" + delegate.modelData.address + ")"
                                color: Theme.textColor
                            }
                            background: Rectangle {
                                color: delegate.hovered ? Theme.accentColor : "transparent"
                                radius: Theme.scaled(4)
                            }

                            // The row sets contentItem rather than `text`, so Qt has no
                            // string to derive a default accessible name from.
                            Accessible.role: Accessible.Button
                            Accessible.name: delegate.modelData.name + " (" + delegate.modelData.address + ")"
                            Accessible.focusable: true
                            Accessible.onPressAction: delegate.clicked()

                            onClicked: connectionsTab.request("connectDe1", { address: delegate.modelData.address })
                        }

                        // A ListView's visual child is reparented to its contentItem
                        // (qquickflickable.cpp:2476, 6.12.1), so `parent` is not the list: read count
                        // by id, and centre on the list's height (contentItem is zero-high when empty).
                        Tr {
                            anchors.horizontalCenter: parent.horizontalCenter
                            y: (de1DeviceList.height - height) / 2
                            key: "settings.bluetooth.noDevices"
                            fallback: "No devices found"
                            visible: de1DeviceList.count === 0
                            color: Theme.textSecondaryColor
                        }
                    }

                    // DE1 connection log at INFO and above: the same [DE1] lines a submitted
                    // log contains. [Bluetooth] because an off or wedged adapter stops the DE1
                    // connecting, and that fault carries neither device's marker.
                    SubsystemLogView {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.minimumHeight: Theme.scaled(120)
                        markers: ["[DE1]", "[Bluetooth]"]
                        accessibleName: TranslationManager.translate("settings.connections.de1Log", "DE1 connection log")
                    }
                }

                // Serial USB toggle — not available on iOS
                RowLayout {
                    visible: connectionsTab.usbAvailable
                    Layout.fillWidth: true
                    spacing: Theme.scaled(15)

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 0
                        Text {
                            text: TranslationManager.translate("connections.usb.serialLabel", "Scan for USB devices")
                            font.pixelSize: Theme.labelFont.pixelSize
                            color: Theme.textColor
                            Accessible.ignored: true
                        }
                        Text {
                            Layout.fillWidth: true
                            text: TranslationManager.translate("connections.usb.serialDesc", "Look for a DE1 or scale connected by USB cable. Disable to save battery; you can still find one with Scan for Devices.")
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.captionFont.pixelSize
                            wrapMode: Text.WordWrap
                            Accessible.ignored: true
                        }
                    }

                    Item { Layout.fillWidth: true }

                    StyledSwitch {
                        checked: connectionPreferenceWrite.displayedValue("usbSerialEnabled", connectionsTab.preference("connections.usbSerialEnabled", false))
                        accessibleName: TranslationManager.translate("settings.connections.accessible.enableSerialUsb", "Scan for USB-connected devices")
                        onToggled: connectionPreferenceWrite.submit("usbSerialEnabled", checked)
                    }
                }
            }

        }
        }

        SettingsCard {
            searchId: "scaleConnection"
            title: TranslationManager.translate("settings.bluetooth.scalesRefractometer", "Scales / Refractometer")
            description: TranslationManager.translate("settings.search.scaleConnectionDesc", "Pair a Bluetooth scale or refractometer")
            keywords: ["scale", "acaia", "decent", "felicita", "weight", "pair", "tds", "refractometer", "atago"]
            // The header scrolls with the content, inside the Flickable.
            showHeader: false
            fillContent: true
            clip: true

            Flickable {
                id: scaleFlick
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: width
                contentHeight: scaleColumn.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                flickableDirection: Flickable.VerticalFlick
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

            ColumnLayout {
                id: scaleColumn
                // Qt places the scrollbar over the viewport edge (qquickscrollbar.cpp:1139-1146).
                // Reserve its full hit area even after it fades (material/ScrollBar.qml:48-54).
                width: scaleFlick.width - scaleFlick.ScrollBar.vertical.width
                spacing: Theme.scaled(10)

                // === Scale view: one for BLE / WiFi / USB; a USB scale stays
                // switchable to other transports via Known Devices ===
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(10)

                    Tr {
                        key: "settings.bluetooth.scalesRefractometer"
                        fallback: "Scales / Refractometer"
                        color: Theme.textColor
                        font.pixelSize: Theme.bodyFont.pixelSize
                        font.bold: true
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Tr {
                            key: "settings.bluetooth.status"
                            fallback: "Status:"
                            color: Theme.textSecondaryColor
                        }

                        QtObject {
                            id: scaleStatusHelper
                            property bool isFlowScale: connectionsTab.connectionSnapshot.scale !== undefined && connectionsTab.scaleState.isFlowScale && connectionsTab.preference("connections.useFlowScale", false)
                            property bool isSimulated: connectionsTab.connectionSnapshot.scale !== undefined && connectionsTab.scaleState.isSimulated
                            // FlowScale fallback after physical disconnect — treat as disconnected
                            property bool isDisconnectedFallback: connectionsTab.connectionSnapshot.scale !== undefined && connectionsTab.scaleState.isFlowScale && !connectionsTab.preference("connections.useFlowScale", false)
                            property bool isConnected: connectionsTab.connectionSnapshot.scale !== undefined && connectionsTab.scaleState.connected && !isDisconnectedFallback
                        }

                        Tr {
                            key: "settings.bluetooth.connected"
                            fallback: "Connected"
                            visible: scaleStatusHelper.isConnected && !scaleStatusHelper.isFlowScale && !scaleStatusHelper.isSimulated
                            color: Theme.successColor
                        }

                        Tr {
                            key: "settings.bluetooth.virtualScale"
                            fallback: "Virtual Scale"
                            visible: scaleStatusHelper.isConnected && scaleStatusHelper.isFlowScale
                            color: Theme.warningColor
                        }

                        Tr {
                            key: "settings.bluetooth.simulated"
                            fallback: "Simulated"
                            visible: scaleStatusHelper.isConnected && scaleStatusHelper.isSimulated && !scaleStatusHelper.isFlowScale
                            color: Theme.warningColor
                        }

                        Tr {
                            key: "settings.bluetooth.connecting"
                            fallback: "Connecting..."
                            visible: !scaleStatusHelper.isConnected && connectionsTab.connectionSnapshot.scaleConnecting
                            color: Theme.textSecondaryColor
                        }

                        Tr {
                            key: "settings.bluetooth.notFound"
                            fallback: "Not found"
                            visible: !scaleStatusHelper.isConnected && !connectionsTab.connectionSnapshot.scaleConnecting && connectionsTab.connectionSnapshot.scaleConnectionFailed
                            color: Theme.errorColor
                        }

                        Tr {
                            key: "settings.bluetooth.disconnected"
                            fallback: "Disconnected"
                            visible: !scaleStatusHelper.isConnected && !connectionsTab.connectionSnapshot.scaleConnecting && !connectionsTab.connectionSnapshot.scaleConnectionFailed
                            color: Theme.textSecondaryColor
                        }

                        Item { Layout.fillWidth: true }

                        AccessibleButton {
                            text: connectionsTab.connectionSnapshot.scanning ? TranslationManager.translate("settings.bluetooth.scanning", "Scanning...") : TranslationManager.translate("settings.bluetooth.scanForDevices", "Scan for Devices")
                            SettingsSearch.title: TranslationManager.translate("settings.bluetooth.scanForDevices", "Scan for Devices")
                            accessibleName: connectionsTab.connectionSnapshot.scanning
                                ? TranslationManager.translate("settings.bluetooth.accessible.scanning", "Scanning for devices")
                                : TranslationManager.translate("settings.bluetooth.accessible.scan", "Scan for Bluetooth DE1, scales, and refractometers")
                            enabled: !connectionsTab.connectionSnapshot.scanning
                            onClicked: {
                                connectionsTab.portalScanTriggered = true
                                MachineControlService.scanForDevices()
                            }
                        }
                    }

                    // Connected scale name + battery
                    RowLayout {
                        Layout.fillWidth: true
                        visible: connectionsTab.connectionSnapshot.scale !== undefined && connectionsTab.scaleState.connected && !connectionsTab.scaleState.isFlowScale

                        Tr {
                            key: "settings.bluetooth.connectedScale"
                            fallback: "Connected:"
                            color: Theme.textSecondaryColor
                        }

                        Text {
                            text: connectionsTab.connectionSnapshot.scale !== undefined ? connectionsTab.scaleState.name : ""
                            color: Theme.textColor
                            font.pixelSize: Theme.bodyFont.pixelSize
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                        }

                        BatteryLevelIndicator {
                            level: connectionsTab.connectionSnapshot.scale !== undefined ? connectionsTab.scaleState.batteryLevel : -1
                            charging: connectionsTab.connectionSnapshot.scale !== undefined && connectionsTab.scaleState.charging
                        }
                    }

                    // Virtual scale notice (FlowScale active)
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: flowScaleNotice.implicitHeight + 16
                        radius: Theme.scaled(6)
                        color: Qt.rgba(Theme.primaryColor.r, Theme.primaryColor.g, Theme.primaryColor.b, 0.15)
                        border.color: Theme.primaryColor
                        border.width: 1
                        visible: connectionsTab.connectionSnapshot.scale !== undefined && connectionsTab.scaleState.isFlowScale && connectionsTab.preference("connections.useFlowScale", false)

                        Text {
                            id: flowScaleNotice
                            anchors.fill: parent
                            anchors.margins: Theme.scaled(8)
                            text: TranslationManager.translate("settings.bluetooth.flowScaleNotice",
                                  "Using Virtual Scale — estimating cup weight from flow data. Set your dose weight for best accuracy.")
                            color: Theme.primaryTextColor
                            font.pixelSize: Theme.captionFont.pixelSize
                            wrapMode: Text.Wrap
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    // Simulated scale notice
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: simScaleNotice.implicitHeight + 16
                        radius: Theme.scaled(6)
                        color: Qt.rgba(Theme.warningColor.r, Theme.warningColor.g, Theme.warningColor.b, 0.15)
                        border.color: Theme.warningColor
                        border.width: 1
                        visible: connectionsTab.connectionSnapshot.scale !== undefined && connectionsTab.scaleState.isSimulated

                        Text {
                            id: simScaleNotice
                            anchors.fill: parent
                            anchors.margins: Theme.scaled(8)
                            text: TranslationManager.translate("settings.bluetooth.simulatedScaleNotice", "Using Simulated Scale (simulator mode)")
                            color: Theme.warningColor
                            font.pixelSize: Theme.captionFont.pixelSize
                            wrapMode: Text.Wrap
                            verticalAlignment: Text.AlignVCenter
                        }
                    }

                    // Known Devices picker (scales + refractometer)
                    ColumnLayout {
                        Layout.fillWidth: true
                        visible: connectionsTab.knownScales.length > 0 || connectionsTab.savedRefractometerAddress !== ""
                        spacing: Theme.scaled(4)

                        Tr {
                            key: "settings.bluetooth.knownDevices"
                            fallback: "Known Devices"
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.labelFont.pixelSize
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.scaled(8)

                            // Primary scale picker
                            ComboBox {
                                id: scalePicker
                                Layout.fillWidth: true
                                Layout.preferredHeight: Theme.scaled(36)

                                readonly property int rowHeight: Theme.scaled(44)
                                readonly property int visibleRows: 3
                                // More entries than fit must be visible up front: a transient
                                // ScrollIndicator appears only once flicking, so four read as three.
                                readonly property bool listScrollable:
                                    connectionsTab.knownScales.length > visibleRows
                                readonly property int scrollBarWidth: Theme.scaled(6)

                                // The WiFi-to-Bluetooth fallback connects without becoming primary
                                // (isFallbackConnect, main.cpp), so it shows as a transport mismatch.
                                // Compare transports, not type ids: an Acaia is saved as "acaia" and
                                // reports "acaiapyxis" once it picks the Pyxis protocol.
                                readonly property bool primaryConnected: {
                                    const i = indexOfPrimary()
                                    return i >= 0 && scaleStatusHelper.isConnected
                                        && transportLabel(connectionsTab.scaleState.type)
                                           === transportLabel(connectionsTab.knownScales[i].type)
                                }

                                function indexOfPrimary() {
                                    var scales = connectionsTab.knownScales
                                    for (let i = 0; i < scales.length; i++) {
                                        if (scales[i].isPrimary) return i
                                    }
                                    return -1
                                }
                                function primaryLabel() {
                                    var scales = connectionsTab.knownScales
                                    for (let i = 0; i < scales.length; i++) {
                                        if (scales[i].isPrimary)
                                            return scales[i].name || scales[i].type
                                    }
                                    return TranslationManager.translate("settings.bluetooth.noScale", "No scale selected")
                                }
                                function transportLabel(typeId) {
                                    if (!typeId) return ""
                                    if (typeId === "decent-wifi") return "WiFi"
                                    if (typeId === "decent-usb") return "USB"
                                    return "BLE"
                                }

                                model: connectionsTab.knownScales
                                currentIndex: indexOfPrimary()

                                // Re-sync when the underlying list (or which one is primary) changes.
                                Connections {
                                    target: SettingsConnectionsService
                                    function onStateChanged() {
                                        scalePicker.currentIndex = scalePicker.indexOfPrimary()
                                    }
                                }

                                Accessible.role: Accessible.ComboBox
                                Accessible.name: primaryLabel()
                                SettingsSearch.title: TranslationManager.translate("settings.bluetooth.knownDevices", "Known Devices")
                                Accessible.focusable: true
                                Accessible.onPressAction: if (!scalePicker.popup.visible) scalePicker.popup.open()

                                onActivated: function(index) {
                                    var scales = connectionsTab.knownScales
                                    if (index < 0 || index >= scales.length) {
                                        // TOCTOU: a scan or forget changed the model after the tap.
                                        WebDebugLogger.warn("Scale", "SettingsConnectionsTab", ["scalePicker: stale activated index", index,
                                                     "model length", scales.length].map(String).join(" "))
                                        return
                                    }
                                    var scale = scales[index]
                                    if (scale.isPrimary) return
                                    connectionsTab.request("selectPrimaryScale", {
                                        address: scale.address,
                                        expectedRevision: connectionsTab.connectionSnapshot.knownScalesRevision
                                    })
                                }

                                background: Rectangle {
                                    radius: Theme.scaled(6)
                                    color: Qt.rgba(Theme.accentColor.r, Theme.accentColor.g, Theme.accentColor.b, 0.12)
                                    border.color: Theme.accentColor
                                    border.width: 1
                                }

                                // No style indicator: contentItem draws the only chevron.
                                indicator: Item { width: 0; height: 0 }

                                // Closed-state content
                                contentItem: RowLayout {
                                    spacing: Theme.scaled(6)

                                    Rectangle {
                                        Layout.leftMargin: Theme.scaled(10)
                                        Layout.preferredWidth: Theme.scaled(8)
                                        Layout.preferredHeight: Theme.scaled(8)
                                        radius: Theme.scaled(4)
                                        // Green only for the scale shown here (see primaryConnected).
                                        color: scalePicker.primaryConnected
                                               ? Theme.successColor
                                               : Theme.textSecondaryColor
                                        Accessible.ignored: true
                                    }

                                    Text {
                                        Layout.fillWidth: true
                                        text: scalePicker.primaryLabel()
                                        color: Theme.textColor
                                        font.pixelSize: Theme.labelFont.pixelSize
                                        font.bold: true
                                        elide: Text.ElideRight
                                        verticalAlignment: Text.AlignVCenter
                                        Accessible.ignored: true
                                    }

                                    Rectangle {
                                        property string badge: {
                                            var scales = connectionsTab.knownScales
                                            for (let i = 0; i < scales.length; i++) {
                                                if (scales[i].isPrimary)
                                                    return scalePicker.transportLabel(scales[i].type)
                                            }
                                            return ""
                                        }
                                        visible: badge.length > 0
                                        Layout.preferredWidth: badgeText.implicitWidth + Theme.scaled(10)
                                        Layout.preferredHeight: Theme.scaled(18)
                                        radius: Theme.scaled(9)
                                        color: Qt.rgba(Theme.accentColor.r, Theme.accentColor.g, Theme.accentColor.b, 0.22)
                                        Text {
                                            id: badgeText
                                            anchors.centerIn: parent
                                            text: parent.badge
                                            color: Theme.accentColor
                                            font.pixelSize: Theme.captionFont.pixelSize
                                            font.bold: true
                                        }
                                    }

                                    Text {
                                        Layout.rightMargin: Theme.scaled(10)
                                        text: "\u25BC"
                                        font.pixelSize: Theme.captionFont.pixelSize
                                        color: Theme.textSecondaryColor
                                        Accessible.ignored: true
                                    }
                                }

                                delegate: ItemDelegate {
                                    id: scaleRowDelegate
                                    required property var modelData
                                    required property int index

                                    // Leave the scrollbar's strip: it overlays the row's transport badge.
                                    width: scalePicker.width
                                           - (scalePicker.listScrollable ? scalePicker.scrollBarWidth : 0)
                                    height: scalePicker.rowHeight
                                    highlighted: scalePicker.highlightedIndex === index

                                    // Bracket form sidesteps the reserved-name lookup on `name`
                                    // (defensive, docs/CLAUDE_MD/QML_GOTCHAS.md).
                                    readonly property string _label:
                                        modelData["name"] || modelData.type ||
                                        TranslationManager.translate("settings.bluetooth.unknownScale", "Unknown scale")

                                    Accessible.role: Accessible.Button
                                    Accessible.name: _label
                                                     + " " + scalePicker.transportLabel(modelData.type)
                                                     + (modelData.isPrimary
                                                        ? ", " + TranslationManager.translate("connections.primary", "primary")
                                                        : "")
                                    Accessible.focusable: true
                                    Accessible.onPressAction: scaleRowDelegate.clicked()

                                    contentItem: RowLayout {
                                        spacing: Theme.scaled(8)

                                        Image {
                                            source: "qrc:/icons/star.svg"
                                            sourceSize.width: Theme.scaled(14)
                                            sourceSize.height: Theme.scaled(14)
                                            opacity: scaleRowDelegate.modelData.isPrimary ? 1.0 : 0.25
                                            Accessible.ignored: true
                                        }

                                        Text {
                                            Layout.fillWidth: true
                                            text: scaleRowDelegate._label
                                            color: Theme.textColor
                                            font.pixelSize: Theme.labelFont.pixelSize
                                            font.bold: scaleRowDelegate.modelData.isPrimary
                                            elide: Text.ElideRight
                                            verticalAlignment: Text.AlignVCenter
                                            Accessible.ignored: true
                                        }

                                        Rectangle {
                                            property string badge: scalePicker.transportLabel(scaleRowDelegate.modelData.type)
                                            visible: badge.length > 0
                                            Layout.preferredWidth: rowBadgeText.implicitWidth + Theme.scaled(10)
                                            Layout.preferredHeight: Theme.scaled(18)
                                            radius: Theme.scaled(9)
                                            color: Qt.rgba(Theme.accentColor.r, Theme.accentColor.g, Theme.accentColor.b, 0.2)
                                            Accessible.ignored: true
                                            Text {
                                                id: rowBadgeText
                                                anchors.centerIn: parent
                                                text: parent.badge
                                                color: Theme.accentColor
                                                font.pixelSize: Theme.captionFont.pixelSize
                                                font.bold: true
                                            }
                                        }
                                    }

                                    background: Rectangle {
                                        color: scaleRowDelegate.highlighted
                                               ? Qt.rgba(Theme.accentColor.r, Theme.accentColor.g, Theme.accentColor.b, 0.18)
                                               : "transparent"
                                    }
                                }

                                // A Dialog, not a Popup, so TalkBack can enter the list as a modal
                                // and navigate rows. See ACCESSIBILITY.md "Popup for selection lists".
                                popup: Dialog {
                                    y: scalePicker.height
                                    width: scalePicker.width
                                    modal: true
                                    header: null
                                    footer: null
                                    standardButtons: Dialog.NoButton
                                    closePolicy: Dialog.CloseOnEscape | Dialog.CloseOnPressOutside
                                    // Pin paddings so the style can't override them
                                    // and silently eat into the visible row count.
                                    leftPadding: 0
                                    rightPadding: 0
                                    topPadding: Theme.scaled(4)
                                    bottomPadding: Theme.scaled(4)
                                    // Model length, not ComboBox.count, which can lag a QVariantList
                                    // model after refresh. A half row shows there is more: a list
                                    // cut on a row boundary looks complete.
                                    height: (Math.min(connectionsTab.knownScales.length, scalePicker.visibleRows)
                                             + (scalePicker.listScrollable ? 0.5 : 0)) * scalePicker.rowHeight
                                            + topPadding + bottomPadding

                                    // Focus the list so TalkBack/VoiceOver lands on the highlighted
                                    // row, deferred until the delegates are realized.
                                    onOpened: Qt.callLater(scaleDropdownList.forceActiveFocus)

                                    contentItem: ListView {
                                        id: scaleDropdownList
                                        clip: true
                                        focus: true
                                        keyNavigationEnabled: true
                                        model: scalePicker.popup.visible ? scalePicker.delegateModel : null
                                        currentIndex: scalePicker.highlightedIndex
                                        // AlwaysOn: AsNeeded stays faded until the list is active,
                                        // which is exactly when the cue is needed.
                                        ScrollBar.vertical: ScrollBar {
                                            policy: scalePicker.listScrollable ? ScrollBar.AlwaysOn
                                                                               : ScrollBar.AlwaysOff
                                            width: scalePicker.scrollBarWidth
                                        }
                                    }

                                    background: Rectangle {
                                        radius: Theme.scaled(6)
                                        color: Theme.surfaceColor
                                        border.color: Theme.accentColor
                                        border.width: 1
                                    }
                                }
                            }

                            // Forget the primary scale
                            AccessibleButton {
                                text: TranslationManager.translate("settings.bluetooth.forget", "Forget")
                                SettingsSearch.title: TranslationManager.translate("connections.forgetScale", "Forget scale")
                                accessibleName: {
                                    var scales = connectionsTab.knownScales
                                    for (let i = 0; i < scales.length; i++) {
                                        if (scales[i].isPrimary)
                                            return TranslationManager.translate("connections.forgetScale", "Forget scale") + " " + scales[i].name
                                    }
                                    return TranslationManager.translate("settings.bluetooth.forget", "Forget")
                                }
                                onClicked: {
                                    var scales = connectionsTab.knownScales
                                    for (let i = 0; i < scales.length; i++) {
                                        if (scales[i].isPrimary) {
                                            connectionsTab.request("removeScale", {
                                                address: scales[i].address,
                                                expectedRevision: connectionsTab.connectionSnapshot.knownScalesRevision
                                            })
                                            return
                                        }
                                    }
                                }
                            }

                            AccessibleButton {
                                visible: connectionsTab.firmwareState.updateAvailable
                                text: TranslationManager.translate("connections.hdsUpdate", "Update")
                                accessibleName: TranslationManager.translate("connections.hdsUpdateScale",
                                                                             "Update Half Decent Scale")
                                primary: true
                                onClicked: hdsFirmwareUpdateDialog.open()
                            }
                        }

                        // Saved refractometer
                        RowLayout {
                            Layout.fillWidth: true
                            visible: connectionsTab.savedRefractometerAddress !== ""
                            spacing: Theme.scaled(8)

                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: Theme.scaled(36)
                                radius: Theme.scaled(6)
                                color: Qt.rgba(Theme.primaryColor.r, Theme.primaryColor.g, Theme.primaryColor.b, 0.12)
                                border.color: Theme.primaryColor
                                border.width: 1

                                // Its parts are ignored, so the row is read as one summary.
                                Accessible.role: Accessible.StaticText
                                Accessible.name: [
                                    connectionsTab.savedRefractometerName || TranslationManager.translate("connections.refractometer", "Refractometer"),
                                    connectionsTab.connectionSnapshot.refractometerConnected
                                        ? TranslationManager.translate("connections.connected", "Connected")
                                        : TranslationManager.translate("connections.notConnected", "Not connected"),
                                    refBattery.spokenText
                                ].filter(part => part !== "").join(", ")

                                RowLayout {
                                    anchors.fill: parent
                                    anchors.leftMargin: Theme.scaled(10)
                                    anchors.rightMargin: Theme.scaled(10)
                                    spacing: Theme.scaled(6)

                                    // Status dot
                                    Rectangle {
                                        Layout.preferredWidth: Theme.scaled(8)
                                        Layout.preferredHeight: Theme.scaled(8)
                                        radius: Theme.scaled(4)
                                        color: connectionsTab.connectionSnapshot.refractometerConnected ? Theme.successColor : Theme.textSecondaryColor
                                        Accessible.ignored: true
                                    }

                                    Text {
                                        text: connectionsTab.savedRefractometerName || TranslationManager.translate("connections.refractometer", "Refractometer")
                                        color: Theme.textColor
                                        font.pixelSize: Theme.labelFont.pixelSize
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                        Accessible.ignored: true
                                    }

                                    // The last level reported: the refractometer is only
                                    // connected while shot review is open.
                                    BatteryLevelIndicator {
                                        id: refBattery
                                        Layout.alignment: Qt.AlignVCenter
                                        Accessible.ignored: true
                                        level: connectionsTab.connectionSnapshot.refractometerBatteryLevel ?? -1
                                        // Charging is live state; a disconnected device keeps only its last level.
                                        charging: connectionsTab.connectionSnapshot.refractometerConnected === true
                                                  && connectionsTab.connectionSnapshot.refractometerBatteryCharging === true
                                    }

                                    // Type badge
                                    Rectangle {
                                        Layout.preferredWidth: refBadgeText.implicitWidth + Theme.scaled(8)
                                        Layout.preferredHeight: Theme.scaled(18)
                                        radius: Theme.scaled(9)
                                        color: Qt.rgba(Theme.primaryColor.r, Theme.primaryColor.g, Theme.primaryColor.b, 0.2)

                                        Text {
                                            id: refBadgeText
                                            anchors.centerIn: parent
                                            text: TranslationManager.translate("connections.refractometer", "Refractometer")
                                            color: Theme.primaryTextColor
                                            font.pixelSize: Theme.captionFont.pixelSize
                                            font.bold: true
                                            Accessible.ignored: true
                                        }
                                    }
                                }
                            }

                            // Auto Test, bound to the setting rather than the device: the R2 is
                            // connected only during shot review, and the setting is pushed on
                            // every connect (main.cpp).
                            AccessibleButton {
                                id: autoTestButton
                                readonly property bool autoTestOn: appPreferenceWrite.displayedValue("refractometerAutoTest", connectionsTab.preference("app.refractometerAutoTest", false))
                                // Only the R2 has Auto Test; an R1 or RS ignores the setting.
                                readonly property bool deviceSupports: connectionsTab.savedRefractometerModel === "r2"

                                visible: deviceSupports
                                text: autoTestOn
                                    ? TranslationManager.translate("connections.autoTestOn", "Auto Test: On")
                                    : TranslationManager.translate("connections.autoTestOff", "Auto Test: Off")
                                accessibleName: autoTestOn
                                    ? TranslationManager.translate("connections.autoTestTurnOff",
                                        "Turn off Auto Test — the refractometer will no longer measure by itself")
                                    : TranslationManager.translate("connections.autoTestTurnOn",
                                        "Turn on Auto Test — the refractometer measures by itself when a sample is loaded")
                                onClicked: appPreferenceWrite.submit("refractometerAutoTest", !autoTestOn)
                                SettingsSearch.title: TranslationManager.translate("settings.search.refractometerAutoTest", "Refractometer Auto Test")
                            }

                            AccessibleButton {
                                readonly property bool signInFirst: connectionsTab.refractometerFirmware.signInRequired === true
                                visible: signInFirst || connectionsTab.refractometerFirmware.updateAvailable === true
                                text: signInFirst
                                    ? TranslationManager.translate("connections.refractometerCheck", "Check")
                                    : TranslationManager.translate("connections.hdsUpdate", "Update")
                                accessibleName: signInFirst
                                    ? TranslationManager.translate("connections.refractometerCheckUpdatesName",
                                                                   "Check for refractometer firmware updates")
                                    : TranslationManager.translate("connections.refractometerUpdate",
                                                                   "Update refractometer firmware")
                                SettingsSearch.title: TranslationManager.translate("settings.search.refractometerFirmwareUpdate",
                                                                                   "Refractometer firmware update")
                                primary: true
                                onClicked: refractometerUpdateDialog.open()
                            }

                            AccessibleButton {
                                text: TranslationManager.translate("settings.bluetooth.forget", "Forget")
                                accessibleName: TranslationManager.translate("connections.forgetRefractometer", "Forget refractometer")
                                onClicked: {
                                    connectionsTab.request("clearRefractometer", {
                                        expectedRevision: connectionsTab.connectionSnapshot.refractometerRevision
                                    })
                                }
                            }
                        }
                    }

                    // No Read-TDS control: reading lives on the post-shot review page.

                    // Scale connection alert toggle
                    RowLayout {
                        Layout.fillWidth: true
                        visible: connectionsTab.knownScales.length > 0
                        spacing: Theme.scaled(15)

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Tr {
                                key: "settings.bluetooth.scaleDialogs"
                                fallback: "Scale connection alerts"
                                font.pixelSize: Theme.labelFont.pixelSize
                                color: Theme.textColor
                                Accessible.ignored: true
                            }
                            Tr {
                                Layout.fillWidth: true
                                key: "settings.bluetooth.scaleDialogsDesc"
                                fallback: "Show popup when scale disconnects or is not found"
                                color: Theme.textSecondaryColor
                                font.pixelSize: Theme.captionFont.pixelSize
                                wrapMode: Text.WordWrap
                                Accessible.ignored: true
                            }
                        }

                        Item { Layout.fillWidth: true }

                        StyledSwitch {
                            checked: connectionPreferenceWrite.displayedValue("showScaleDialogs", connectionsTab.preference("connections.showScaleDialogs", true))
                            accessibleName: TranslationManager.translate("connections.scaleConnectionAlerts", "Scale connection alerts")
                            onToggled: connectionPreferenceWrite.submit("showScaleDialogs", checked)
                        }
                    }

                    // Keep scale connected when DE1 sleeps
                    RowLayout {
                        Layout.fillWidth: true
                        visible: connectionsTab.knownScales.length > 0
                        spacing: Theme.scaled(15)

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Text {
                                text: TranslationManager.translate("settings.bluetooth.keepScaleOn",
                                                                   "Keep scale connected when DE1 sleeps")
                                font.pixelSize: Theme.labelFont.pixelSize
                                color: Theme.textColor
                                Accessible.ignored: true
                            }
                            Text {
                                Layout.fillWidth: true
                                text: TranslationManager.translate(
                                    "settings.bluetooth.keepScaleOnDesc",
                                    "Turn off to power down and disconnect the scale when the DE1 sleeps. Recommended for battery-only scales; reconnects automatically when the DE1 wakes.")
                                color: Theme.textSecondaryColor
                                font.pixelSize: Theme.captionFont.pixelSize
                                wrapMode: Text.WordWrap
                                Accessible.ignored: true
                            }
                        }

                        Item { Layout.fillWidth: true }

                        StyledSwitch {
                            id: keepScaleOnSwitch
                            checked: connectionPreferenceWrite.displayedValue("keepScaleOn", connectionsTab.preference("connections.keepScaleOn", true))
                            accessibleName: TranslationManager.translate(
                                "settings.bluetooth.keepScaleOn",
                                "Keep scale connected when DE1 sleeps")
                            onToggled: connectionPreferenceWrite.submit("keepScaleOn", checked)
                        }
                    }

                    // Show weight when connected
                    RowLayout {
                        Layout.fillWidth: true
                        visible: connectionsTab.connectionSnapshot.scale !== undefined && connectionsTab.scaleState.connected

                        Tr {
                            key: "settings.bluetooth.weight"
                            fallback: "Weight:"
                            color: Theme.textSecondaryColor
                        }

                        Text {
                            text: MachineState.scaleWeight.toFixed(1) + " g"
                            color: Theme.textColor
                            font: Theme.bodyFont
                        }

                        Item { Layout.fillWidth: true }

                        AccessibleButton {
                            text: TranslationManager.translate("settings.bluetooth.tare", "Tare")
                            accessibleName: TranslationManager.translate("connections.tareScaleToZero", "Tare scale to zero")
                            onClicked: {
                                connectionsTab.request("tareScale", {})
                            }
                        }
                    }

                    Loader {
                        id: portalDevicePanelLoader
                        Layout.fillWidth: true
                        SettingsSearch.title: TranslationManager.translate("settings.search.portalDevice", "PORTAL device")
                        // A Loader so a user with no PORTAL never constructs the panel's
                        // ~15 items and ~18 translated bindings.
                        active: connectionsTab.portalState.owned || connectionsTab.portalState.state !== "disconnected"
                        visible: active
                        sourceComponent: PortalDevicePanel {
                            width: portalDevicePanelLoader.width
                            requestAction: function(operation, args) { connectionsTab.request(operation, args) }
                        }
                    }

                    Tr {
                        Layout.fillWidth: true
                        key: "settings.bluetooth.availableDevices"
                        fallback: "Available Devices"
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        visible: discoveredDevicesList.visible && discoveredDevicesList.count > 0
                            && !discoveredDevicesList.needsScaleSelection
                    }

                    Tr {
                        Layout.fillWidth: true
                        key: "settings.bluetooth.selectDiscoveredScale"
                        fallback: "Scale found, select your scale:"
                        color: Theme.textColor
                        font.pixelSize: Theme.labelFont.pixelSize
                        wrapMode: Text.WordWrap
                        visible: discoveredDevicesList.visible && discoveredDevicesList.needsScaleSelection
                    }

                    // Unified discovered devices list. Height grows with the rows so none
                    // is clipped (notably the WiFi row when BLE and WiFi entries both appear).
                    ListView {
                        id: discoveredDevicesList
                        SettingsSearch.title: TranslationManager.translate("settings.bluetooth.availableDevices", "Available Devices")
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.max(Theme.scaled(80),
                                                          Math.min(count, 4) * Theme.scaled(40))
                        clip: true
                        visible: connectionsTab.connectionSnapshot.scale === undefined || !connectionsTab.scaleState.connected || connectionsTab.scaleState.isFlowScale || !connectionsTab.connectionSnapshot.refractometerConnected
                            || (connectionsTab.portalScanTriggered && connectionsTab.portalState.devices.length > 0)
                        readonly property bool needsScaleSelection: connectionsTab.primaryScaleAddress === ""
                            && combinedModel.some(function(device) { return device.deviceClass === "scale" })

                        // Rebuilt by explicit assignment from Connections, not a binding: in
                        // Qt 6.11 a binding over these QVariantList properties did not
                        // re-evaluate (scalesChanged fired, the list stayed empty).
                        function buildCombinedModel(scales, refractometers) {
                            // Saved devices are managed under Known Devices, so skip them. Keyed
                            // by address, which for WiFi is "wifi:hostname" as saved.
                            var known = {}
                            var knownScales = connectionsTab.knownScales
                            for (let k = 0; k < knownScales.length; k++) {
                                known[knownScales[k].address] = true
                            }
                            var savedRefAddr = connectionsTab.savedRefractometerAddress || ""

                            var items = []
                            var skippedScales = 0
                            for (let i = 0; i < scales.length; i++) {
                                if (known[scales[i].address]) { skippedScales++; continue }
                                items.push({ deviceName: scales[i].name, address: scales[i].address,
                                             deviceType: scales[i].type, deviceClass: "scale" })
                            }
                            var skippedRefs = 0
                            for (let j = 0; j < refractometers.length; j++) {
                                if (savedRefAddr && refractometers[j].address === savedRefAddr) {
                                    skippedRefs++; continue
                                }
                                items.push({ deviceName: refractometers[j].name, address: refractometers[j].address,
                                             deviceType: refractometers[j].type, deviceClass: "refractometer" })
                            }
                            var portals = connectionsTab.portalState.devices
                            for (let p = 0; p < portals.length; p++) {
                                if (portals[p].identifier === connectionsTab.portalState.savedAddress) continue
                                items.push({ deviceName: portals[p].label, address: portals[p].identifier,
                                             deviceType: "PORTAL", deviceClass: "portal" })
                            }
                            WebDebugLogger.debug("Scale", "SettingsConnectionsTab", ["discoveredDevicesList combinedModel rebuilt:",
                                        "scales=" + scales.length + "(-" + skippedScales + " known)",
                                        "refractometers=" + refractometers.length + "(-" + skippedRefs + " known)",
                                        "→ items=" + items.length].map(String).join(" "))
                            return items
                        }
                        property var combinedModel: []
                        model: combinedModel

                        Component.onCompleted: {
                            combinedModel = buildCombinedModel(connectionsTab.discoveredScales,
                                                               connectionsTab.discoveredRefractometers)
                        }

                        Connections {
                            target: SettingsConnectionsService
                            function onStateChanged() {
                                discoveredDevicesList.combinedModel =
                                    discoveredDevicesList.buildCombinedModel(connectionsTab.discoveredScales,
                                                                              connectionsTab.discoveredRefractometers)
                            }
                        }

                        delegate: ItemDelegate {
                            id: delegate2
                            required property var modelData
                            enabled: modelData.deviceClass !== "portal"
                                || (!connectionsTab.portalState.active && connectionsTab.portalState.state !== "disconnecting" && !connectionsTab.portalState.machineBusy)

                            width: ListView.view.width

                            Accessible.role: Accessible.Button
                            Accessible.name: modelData.deviceName + ", " + (modelData.deviceClass === "refractometer"
                                ? TranslationManager.translate("connections.refractometer", "Refractometer")
                                : modelData.deviceType)
                            Accessible.focusable: true
                            Accessible.onPressAction: delegate2.clicked()

                            contentItem: RowLayout {
                                Text {
                                    text: delegate2.modelData.deviceName
                                    color: Theme.textColor
                                    Layout.fillWidth: true
                                    Accessible.ignored: true
                                }
                                // Type badge
                                Rectangle {
                                    Layout.preferredWidth: discoveredBadgeText.implicitWidth + Theme.scaled(8)
                                    Layout.preferredHeight: Theme.scaled(18)
                                    radius: Theme.scaled(9)
                                    color: delegate2.modelData.deviceClass === "refractometer"
                                        ? Qt.rgba(Theme.primaryColor.r, Theme.primaryColor.g, Theme.primaryColor.b, 0.2)
                                        : Qt.rgba(Theme.accentColor.r, Theme.accentColor.g, Theme.accentColor.b, 0.2)

                                    Text {
                                        id: discoveredBadgeText
                                        anchors.centerIn: parent
                                        text: delegate2.modelData.deviceClass === "refractometer"
                                            ? TranslationManager.translate("connections.refractometer", "Refractometer")
                                            : delegate2.modelData.deviceType
                                        color: delegate2.modelData.deviceClass === "refractometer" ? Theme.primaryTextColor : Theme.accentColor
                                        font.pixelSize: Theme.captionFont.pixelSize
                                        font.bold: true
                                        Accessible.ignored: true
                                    }
                                }
                            }
                            background: Rectangle {
                                color: delegate2.hovered ? Theme.accentColor : "transparent"
                                radius: Theme.scaled(4)
                            }
                            onClicked: {
                                if (modelData.deviceClass === "portal")
                                    connectionsTab.request("connectPortal", { identifier: modelData.address })
                                else if (modelData.deviceClass === "refractometer")
                                    connectionsTab.request("connectRefractometer", { address: modelData.address })
                                else
                                    connectionsTab.request("connectScale", { address: modelData.address })
                            }
                        }

                        // Same contentItem-reparenting trap as the DE1 list above.
                        Tr {
                            anchors.horizontalCenter: parent.horizontalCenter
                            y: (discoveredDevicesList.height - height) / 2
                            key: "settings.bluetooth.noDevices"
                            fallback: "No devices found"
                            visible: discoveredDevicesList.count === 0
                                && connectionsTab.knownScales.length === 0
                                && connectionsTab.savedRefractometerAddress === ""
                            color: Theme.textSecondaryColor
                        }
                    }

                    // Manual WiFi-scale entry: rarely needed, so a low-emphasis link, not a button.
                    Tr {
                        Layout.fillWidth: true
                        key: "settings.bluetooth.addWifiScaleLink"
                        fallback: "Scale not found? Add a WiFi scale by IP…"
                        color: Theme.accentColor
                        font.pixelSize: Theme.captionFont.pixelSize
                        horizontalAlignment: Text.AlignHCenter
                        topPadding: Theme.scaled(8)
                        bottomPadding: Theme.scaled(4)
                        Accessible.ignored: true  // AccessibleMouseArea carries the a11y node

                        AccessibleMouseArea {
                            anchors.fill: parent
                            accessibleName: TranslationManager.translate("settings.bluetooth.addWifiScaleAccessible", "Add a WiFi scale by IP address or name")
                            onAccessibleClicked: addWifiScaleDialog.open()
                        }
                    }

                    // Scale connection log, at INFO and above. [Scale] and [Refractometer] are
                    // separate subsystems sharing this screen; [Bluetooth] because the adapter
                    // is beneath every device here; [PORTAL] because its panel sends users here.
                    SubsystemLogView {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.scaled(150)
                        markers: ["[Scale]", "[Refractometer]", "[Bluetooth]", "[PORTAL]"]
                        showShare: true
                        accessibleName: TranslationManager.translate("settings.connections.bleScaleLog", "Bluetooth scale connection log")
                        onShareRequested: shareLogDialog.open()
                    }
                }

            }
            }
        }
    }

}
