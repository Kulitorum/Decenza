import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Templates as T
import QtQuick.Window
import Decenza
import "components/OperationNavigationPolicy.js" as OperationNavigationPolicy
import "components/TapFocus.js" as TapFocus

// Rooted at QtQuick.Templates: a Controls root resolves to the style's composite, whose base
// chain qmlcachegen cannot walk, so every `root.<prop>` lost AOT compilation (583 skips).
// Material's ApplicationWindow only sets `color`, overridden below.
T.ApplicationWindow {
    id: root
    visible: true
    visibility: Qt.platform.os === "android" ? Window.FullScreen : Window.AutomaticVisibility
    // Device reference size on desktop
    width: 960
    height: 600
    title: "Decenza"
    color: Theme.backgroundColor

    // Override Qt 6.9+ automatic safe-area padding: Qt offsets contentItem by the
    // Android system-bar insets even in fullscreen immersive mode, leaving a gap on
    // some tablets (Lenovo Tab One #582).
    topPadding: 0
    bottomPadding: 0
    leftPadding: 0
    rightPadding: 0

    // Lives at the root, not in IdlePage, so the status bar (outside the StackView)
    // can open it too.
    function openBrewSettings() {
        globalBrewDialog.open()
    }
    BrewDialog {
        id: globalBrewDialog
    }

    // Global accessibility: find the closest Text within radius of a tap
    property real accessibilitySearchRadius: Screen.pixelDensity * 10  // 10 mm

    function collectTexts(item, offsetX, offsetY, results) {
        if (!item || !item.visible) return

        if (item.accessibilityCustomHandler) return

        // ScrollView/Flickable: offset by scroll position
        var scrollOffsetX = 0
        var scrollOffsetY = 0
        if (item.contentItem && item.contentX !== undefined) {
            scrollOffsetX = -item.contentX
            scrollOffsetY = -item.contentY
        }

        if (item instanceof Text && item.text && item.text.length > 0) {
            let centerX = offsetX + item.width / 2
            let centerY = offsetY + item.height / 2
            results.push({ text: item, x: centerX, y: centerY })
        }

        if (item.contentItem && item.contentX !== undefined) {
            collectTexts(item.contentItem, offsetX + scrollOffsetX, offsetY + scrollOffsetY, results)
        }

        var childList = item.children || item.contentChildren || []
        for (let i = 0; i < childList.length; i++) {
            let child = childList[i]
            if (!child || !child.visible || child.width === undefined) continue
            collectTexts(child, offsetX + child.x + scrollOffsetX, offsetY + child.y + scrollOffsetY, results)
        }
    }

    function findTextAt(item, tapX, tapY) {
        var results = []
        collectTexts(item, 0, 0, results)

        var closest = null
        var closestDist = accessibilitySearchRadius

        for (let i = 0; i < results.length; i++) {
            let dx = results[i].x - tapX
            let dy = results[i].y - tapY
            let dist = Math.sqrt(dx * dx + dy * dy)
            if (dist < closestDist) {
                closestDist = dist
                closest = results[i].text
            }
        }

        return closest
    }

    onClosing: function(close) {
        // Quitting mid-flash can brick the DE1, so ask. Confirming quits directly,
        // skipping the sleep sequence (the DE1 is in its bootloader).
        if (MainController.firmwareUpdater && MainController.firmwareUpdater.isFlashing) {
            close.accepted = false
            firmwareFlashExitDialog.open()
            return
        }

        // Position only: size stays at the device default
        if (Qt.platform.os !== "android" && Qt.platform.os !== "ios") {
            Settings.setValue("mainWindow/x", root.x)
            Settings.setValue("mainWindow/y", root.y)
        }

        // Suppresses the screensaver the DE1's sleep response would trigger
        root.shuttingDown = true

        // Scale first. "Keep scale on" covers closing the app too: display off,
        // scale stays on (#1981).
        if (ScaleDevice && ScaleDevice.connected) {
            if (Settings.keepScaleOn) {
                WebDebugLogger.debug("Scale", "main", "Turning the scale display off on app close (keep scale on)")
                ScaleDevice.disableLcd()
            } else {
                WebDebugLogger.debug("Scale", "main", "Sending scale to sleep on app close")
                ScaleDevice.sleep()
            }
        }

        // Small delay before sending DE1 sleep to let scale command go through
        close.accepted = false
        scaleSleepTimer.start()
    }

    DecenzaDialog {
        id: firmwareFlashExitDialog
        logName: "Firmware flash exit"
        onClosed: root.showNextPendingPopup()  // anyModalDialogVisible() lists this dialog
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        closePolicy: Dialog.NoAutoClose
        padding: Theme.dialogPadding

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.errorColor
        }

        Tr { id: trFwExitTitle; key: "main.dialog.firmwareFlashExit.title"; fallback: "Firmware update in progress"; visible: false }
        Tr { id: trFwExitMessage; key: "main.dialog.firmwareFlashExit.message"; fallback: "Quitting now can leave the DE1 in a partially flashed state and may require manual bootloader recovery. Wait for the update to finish before closing the app."; visible: false }
        Tr { id: trFwExitKeepOpen; key: "main.dialog.firmwareFlashExit.keepOpen"; fallback: "Keep app open"; visible: false }
        Tr { id: trFwExitQuitAnyway; key: "main.dialog.firmwareFlashExit.quitAnyway"; fallback: "Quit anyway"; visible: false }

        onOpened: {
            // Safe default, so a stray screen-reader tap can't trigger "Quit anyway"
            fwExitKeepOpenButton.forceActiveFocus()
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trFwExitTitle.text + ". " + trFwExitMessage.text, true)
            }
        }

        contentItem: Column {
            spacing: Theme.spacingLarge

            Text {
                text: trFwExitTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
                wrapMode: Text.Wrap
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                // Announced in onOpened; ignored so screen readers don't re-read it on swipe
                Accessible.ignored: true
            }

            Text {
                text: trFwExitMessage.text
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
                color: Theme.textColor
                Accessible.ignored: true
            }

            Row {
                spacing: Theme.spacingMedium
                anchors.horizontalCenter: parent.horizontalCenter

                AccessibleButton {
                    id: fwExitKeepOpenButton
                    text: trFwExitKeepOpen.text
                    accessibleName: trFwExitKeepOpen.text
                    onClicked: firmwareFlashExitDialog.close()
                }

                AccessibleButton {
                    text: trFwExitQuitAnyway.text
                    accessibleName: trFwExitQuitAnyway.text
                    onClicked: {
                        firmwareFlashExitDialog.close()
                        // No sleep sequence: sleep is blocked in C++ mid-flash, and no
                        // further BLE traffic is wanted.
                        root.shuttingDown = true
                        Qt.quit()
                    }
                }
            }
        }
    }

    // Firmware power-cycle prompt: global, opens once the flash verifies or when the
    // DE1 reconnects still on the old firmware after a flash.
    Connections {
        target: MainController.firmwareUpdater
        function onNeedsManualRebootChanged() {
            if (MainController.firmwareUpdater.needsManualReboot) {
                firmwareRebootRequiredDialog.open()
            } else {
                firmwareRebootRequiredDialog.close()
            }
        }
    }

    DecenzaDialog {
        id: firmwareRebootRequiredDialog
        inhibitScreensaver: true
        logName: "Firmware reboot required"
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        closePolicy: Dialog.NoAutoClose
        padding: Theme.dialogPadding

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.warningColor
        }

        Tr { id: trFwRebootTitle; key: "main.dialog.firmwareRebootRequired.title"; fallback: "Power-cycle the DE1"; visible: false }
        Tr { id: trFwRebootMessage; key: "main.dialog.firmwareRebootRequired.message"; fallback: "The new firmware is flashed and verified. Switch the DE1 off (back-panel switch or unplug), wait a few seconds, then switch it back on to load the new firmware. Decenza will finish the update automatically once the DE1 reconnects."; visible: false }
        Tr { id: trFwRebootAck; key: "main.dialog.firmwareRebootRequired.ack"; fallback: "OK, I'll do it"; visible: false }

        onOpened: {
            fwRebootAckButton.forceActiveFocus()
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trFwRebootTitle.text + ". " + trFwRebootMessage.text, true)
            }
        }

        contentItem: Column {
            spacing: Theme.spacingLarge

            Text {
                // Larger than other dialogs' titles: the power-cycle instruction must be unmissable
                text: trFwRebootTitle.text
                font: Theme.titleFont
                color: Theme.warningColor
                anchors.horizontalCenter: parent.horizontalCenter
                wrapMode: Text.Wrap
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                Accessible.ignored: true  // announced in onOpened
            }

            Text {
                text: trFwRebootMessage.text
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.subtitleFont
                color: Theme.textColor
                horizontalAlignment: Text.AlignHCenter
                Accessible.ignored: true
            }

            Row {
                spacing: Theme.spacingMedium
                anchors.horizontalCenter: parent.horizontalCenter

                AccessibleButton {
                    id: fwRebootAckButton
                    text: trFwRebootAck.text
                    accessibleName: trFwRebootAck.text
                    onClicked: firmwareRebootRequiredDialog.close()
                }
            }
        }
    }

    Timer {
        id: scaleSleepTimer
        interval: 150  // lets the scale command go out before the DE1's sleep
        onTriggered: {
            if (DE1Device && DE1Device.connected) {
                WebDebugLogger.debug("DE1", "main", ["Sending DE1 to sleep on app close"].map(String).join(" "))
                DE1Device.goToSleep()
            }
            closeTimer.start()
        }
    }

    Timer {
        id: closeTimer
        interval: 300  // lets BLE commands complete
        onTriggered: Qt.quit()
    }

    readonly property int autoSleepMinutes: Settings.autoWake.autoSleepMinutes

    // Sleep when sleepCountdownNormal (reset on user activity) has expired AND we are
    // not inside a scheduled stay-awake window. The window is evaluated from the
    // schedule and wall clock, so it survives restarts, manual wakes and suspension (#1203).
    onAutoSleepMinutesChanged: {
        if (autoSleepMinutes > 0 && (sleepCountdownNormal < 0 || !screensaverActive)) {
            sleepCountdownNormal = autoSleepMinutes
            stayAwakeSuppressionLogged = false
            WebDebugLogger.debug("AutoSleep", "main", ["Setting changed: normal=" + sleepCountdownNormal].map(String).join(" "))
        }
    }
    property int sleepCountdownNormal: -1      // Minutes remaining (-1 = not started)
    // Logs the "staying awake" line once per window, on the edge into it. Cleared
    // wherever the countdown restarts, so a later window reports itself.
    property bool stayAwakeSuppressionLogged: false

    property bool operationActive: {
        if (AppShell.screensaverInhibited) return true
        // A flash in progress counts, so auto-sleep can't cut BLE mid-upload
        var fw = MainController.firmwareUpdater
        if (fw && fw.isFlashing) return true
        return MachineState.isOperating
    }

    Timer {
        id: sleepCountdownTimer
        interval: 60 * 1000
        running: !root.screensaverActive && !root.operationActive && root.autoSleepMinutes > 0
        repeat: true
        onTriggered: {
            if (root.sleepCountdownNormal > 0) root.sleepCountdownNormal--

            // The schedule beats auto-off: never sleep inside a stay-awake window
            if (root.sleepCountdownNormal <= 0) {
                if (AutoWakeManager.isWithinStayAwakeWindow()) {
                    // Once per window, not per tick: this branch re-enters every minute
                    // while the window lasts, and per-tick logging produced 489 lines
                    // (~8 hours) in one submitted log.
                    if (!root.stayAwakeSuppressionLogged) {
                        root.stayAwakeSuppressionLogged = true
                        WebDebugLogger.info("AutoSleep", "main", ["Inactivity elapsed but inside scheduled stay-awake window — staying awake until it ends"].map(String).join(" "))
                    }
                } else {
                    root.stayAwakeSuppressionLogged = false
                    WebDebugLogger.info("AutoSleep", "main", ["Inactivity elapsed, no stay-awake window — triggering sleep"].map(String).join(" "))
                    root.triggerAutoSleep()
                }
            }
        }
    }

    // Minutes left on the Idle page before reverting to the pinned profile; -1 = not running
    property int autoLoadIdleCountdown: -1

    // Own timer, not the sleep countdown's, which stops when auto-sleep is "Never"
    Timer {
        id: autoLoadCountdownTimer
        interval: 60 * 1000
        running: root.autoLoadIdleCountdown > 0 && !root.screensaverActive && !root.operationActive
        repeat: true
        onTriggered: {
            if (root.autoLoadIdleCountdown <= 0) return
            root.autoLoadIdleCountdown--
            if (root.autoLoadIdleCountdown <= 0) {
                let pageName = pageStack.currentItem ? pageStack.currentItem.objectName : ""
                if (pageName === "idlePage") {
                    ProfileManager.loadAutoLoadProfileIfNeeded()
                    MainController.loadAutoLoadRecipeIfNeeded()
                }
                root.autoLoadIdleCountdown = root.autoLoadCountdownReload()
            }
        }
    }

    function autoLoadCountdownReload() {
        var pageName = pageStack.currentItem ? pageStack.currentItem.objectName : ""
        // 0 disables only the idle revert; startup and wake still fire. Profile and
        // recipe auto-load are mutually exclusive (recipe-auto-load).
        if ((Settings.app.autoLoadProfileFilename === "" && Settings.dye.autoLoadRecipeId === -1)
            || Settings.app.autoLoadRevertMinutes <= 0
            || pageName !== "idlePage") {
            return -1
        }
        return Settings.app.autoLoadRevertMinutes
    }

    function autoLoadResetCountdown() {
        root.autoLoadIdleCountdown = autoLoadCountdownReload()
    }

    Connections {
        target: Settings.app
        function onAutoLoadProfileFilenameChanged() { root.autoLoadResetCountdown() }
        function onAutoLoadRevertMinutesChanged() { root.autoLoadResetCountdown() }
    }

    Connections {
        target: Settings.dye
        function onAutoLoadRecipeIdChanged() { root.autoLoadResetCountdown() }
    }

    // Trigger: DE1 wake from Sleep → Idle. DE1Device does not expose the previous
    // state; values from DE1::State (src/ble/protocol/de1characteristics.h).
    // A reconnect can replay Sleep → Idle, so the tracker resets on every connected
    // change: the first notification after a (re)connect is the initial state.
    property int autoLoadPreviousDe1State: -1
    readonly property int de1StateSleep: 0x00
    readonly property int de1StateIdle: 0x02
    Connections {
        target: DE1Device
        function onConnectedChanged() {
            root.autoLoadPreviousDe1State = -1
        }
        function onStateChanged() {
            var prev = root.autoLoadPreviousDe1State
            var curr = DE1Device.state
            root.autoLoadPreviousDe1State = curr
            if (prev === root.de1StateSleep && curr === root.de1StateIdle) {
                ProfileManager.loadAutoLoadProfileIfNeeded()
                MainController.loadAutoLoadRecipeIfNeeded()
            }
        }
    }

    // Stale auto-load target: ProfileManager has cleared the setting because the
    // pinned filename left the Selected list.
    Connections {
        target: ProfileManager
        function onAutoLoadStaleCleared() {
            autoLoadStaleToast.show(trAutoLoadStaleToast.text)
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trAutoLoadStaleToast.text, true)
            }
        }
    }

    // recipe-auto-load stale target: MainController has cleared autoLoadRecipeId
    // because the pinned recipe was deleted or archived.
    Connections {
        target: MainController
        function onHomeFlushStopRequested() { AppShell.userExitedFlush = true }
        function onAutoLoadRecipeStaleCleared() {
            autoLoadStaleToast.show(trAutoLoadRecipeStaleToast.text)
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trAutoLoadRecipeStaleToast.text, true)
            }
        }
    }

    // A phase change counts as user activity
    Connections {
        target: MachineState
        function onPhaseChanged() {
            if (!root.screensaverActive && root.autoSleepMinutes > 0) {
                root.sleepCountdownNormal = root.autoSleepMinutes
                root.stayAwakeSuppressionLogged = false
            }
            root.autoLoadResetCountdown()
        }
    }

    // Detect Steam entry even during the heating substates: clears steamDisabled
    // BEFORE applySteamSettings runs, so GHC steaming works with keepWarmWhenIdle off
    Connections {
        target: DE1Device
        function onStateChanged() {
            // DE1::State::Steam = 5
            if (DE1Device.state === 5 && !DE1Device.isSteamPurgeActive()) {
                // A GHC press enters Steam in firmware and the app cannot refuse it, so
                // it outranks "Heater off". The live settings (the last real pitcher's)
                // are used, so say so.
                WebDebugLogger.debug("Steam", "main", ["DE1 entered Steam state - starting heater, navigating to SteamPage"].map(String).join(" "))
                MainController.startSteamHeating("de1-state-steam")
                if (Settings.brew.isHeaterOffPitcher(Settings.brew.selectedSteamPitcher)) {
                    steamHeaterOffToast.show(trSteamHeaterOffSteaming.text)
                    if (AccessibilityManager.enabled)
                        AccessibilityManager.announce(trSteamHeaterOffSteaming.text)
                }
                // Immediately, so the user sees heating progress
                if (!pageStack.busy)
                    navigation.showOperationPage(navigation.steamPage, "steamPage")
            }
        }
        function onSubStateChanged() {
            // DE1::SubState::Puffing = 20
            if (DE1Device.state === 5 && DE1Device.subState === 20) {
                WebDebugLogger.debug("DE1", "main", ["DE1 entered Puffing substate"].map(String).join(" "))
            }
        }
    }

    Connections {
        target: Settings
        function onValueChanged(key) {
            if (key === "ui/configurePageScale") {
                let val = Settings.value("ui/configurePageScale", false)
                WebDebugLogger.debug("App", "main", ["configurePageScale changed:", val, "type:", typeof val].map(String).join(" "))
                Theme.configurePageScaleEnabled = (val === true || val === "true")
                WebDebugLogger.debug("App", "main", ["configurePageScaleEnabled set to:", Theme.configurePageScaleEnabled].map(String).join(" "))
            }
        }
    }

    function triggerAutoSleep() {
        WebDebugLogger.debug("AutoSleep", "main", ["triggerAutoSleep called — DE1 connected=" +
                   (DE1Device ? DE1Device.connected : "null") +
                   ", scale connected=" + (ScaleDevice ? ScaleDevice.connected : "null")].map(String).join(" "))
        if (ScaleDevice && ScaleDevice.connected) {
            ScaleDevice.disableLcd()  // LCD off only, stay connected for wake
        }
        if (DE1Device && DE1Device.connected) {
            DE1Device.goToSleep()
        }
        goToScreensaver()
    }

    // Prevents premature UI display
    property bool appInitialized: false

    // Suppress screensaver until DE1 has been awake at least once since connecting
    // (on connect, MachineState sees default Sleep state before real state arrives)
    property bool startupGracePeriod: true

    // Suppress screensaver during shutdown, whose DE1 sleep triggers the Sleep phase
    property bool shuttingDown: false

    // A mid-session scale drop (set on scaleDisconnected, cleared on scaleConnected).
    // Defers the "Scale Disconnected" notice until a reconnect actually FAILS
    // (flowScaleFallback), so a drop that auto-reconnects never nags.
    property bool scaleDropPending: false

    Tr { id: trCommonOk; key: "common.button.ok"; fallback: "OK"; visible: false }
    Tr { id: trCommonDismissDialog; key: "common.accessibility.dismissDialog"; fallback: "Dismiss dialog"; visible: false }

    // Popups that arrived during screensaver, shown after wake
    property var pendingPopups: []

    function queuePopup(popupId, params) {
        for (let i = 0; i < pendingPopups.length; i++) {
            if (pendingPopups[i].id === popupId) return
        }
        pendingPopups = pendingPopups.concat([{id: popupId, params: params || {}}])
    }

    // Used to QUEUE a popup rather than open it over one being read. Enumerated
    // because QML has no "any Popup open" query and a heuristic over children would
    // catch inline popups and pickers. Excludes globalBrewDialog (a working surface)
    // and mcpConfirmDialog (an approval prompt that must not wait behind advice).
    // A dialog added here needs a queue case in showNextPendingPopup, or it can block
    // a popup that never reappears.
    function anyModalDialogVisible() {
        return flowScaleDialog.visible || scaleDisconnectedDialog.visible
            || updateDialog.visible || chargingMismatchDialog.visible
            || bleErrorDialog.visible || refillDialog.visible
            || globalSupportDialogs.profileRefusedDialog.visible
            || globalSupportDialogs.de1CommunicationErrorDialog.visible
            || firmwareFlashExitDialog.visible || firmwareRebootRequiredDialog.visible
            || noScaleAbortDialog.visible || globalSupportDialogs.crashReportDialog.visible
            || recipeActivationFailedDialog.visible || standbySwitchDialog.visible
            || pistonPurgeDialog.visible
            || localNetworkDeniedDialog.visible || decentMachineDialog.visible
            || quitConfirmDialog.visible || bagGrindNoticeDialog.visible
    }

    function showNextPendingPopup() {
        if (screensaverActive) return
        if (pendingPopups.length === 0) return

        // While scale dialogs are deferred, skip scale popups and show others
        var queue = pendingPopups.slice()
        var next
        if (AppShell.scaleDialogDeferred) {
            let idx = -1
            for (let i = 0; i < queue.length; i++) {
                if (queue[i].id !== "flowScale" && queue[i].id !== "scaleDisconnected") {
                    idx = i
                    break
                }
            }
            if (idx < 0) return  // Only scale popups remain — wait for deferral to clear
            next = queue.splice(idx, 1)[0]
            pendingPopups = queue
        } else {
            next = queue.shift()
            pendingPopups = queue
        }

        switch (next.id) {
            case "flowScale": flowScaleDialog.open(); break
            case "scaleDisconnected": scaleDisconnectedDialog.open(); break

            case "update": updateDialog.open(); break
            case "chargingMismatch": chargingMismatchDialog.open(); break
            case "localNetworkDenied": localNetworkDeniedDialog.open(); break
            case "bagGrindNotice": bagGrindNoticeDialog.open(); break
            case "bleError":
                // Skip a stale connection error if the DE1 has since reconnected (an
                // overnight drop that self-healed behind the screensaver, #1423).
                // Permission and refractometer errors are not about the DE1.
                if (!next.params.isLocationError && !next.params.isBluetoothError
                        && !next.params.isRefractometerError && DE1Device && DE1Device.connected) {
                    showNextPendingPopup()
                    break
                }
                bleErrorDialog.errorMessage = next.params.errorMessage || ""
                bleErrorDialog.isLocationError = next.params.isLocationError || false
                bleErrorDialog.isBluetoothError = next.params.isBluetoothError || false
                bleErrorDialog.isRefractometerError = next.params.isRefractometerError || false
                bleErrorDialog.open()
                break
            case "refill":
                if (MachineState.phase === MachineState.Phase.Refill)
                    refillDialog.open()
                else
                    showNextPendingPopup()
                break
            case "standbySwitch":
                if (MachineState.standbySwitchOpen)
                    standbySwitchDialog.open()
                else
                    showNextPendingPopup()
                break
            case "pistonPurge":
                if (pistonPurgeDialog.wanted())
                    pistonPurgeDialog.open()
                else
                    showNextPendingPopup()
                break
            case "recipeActivationFailed":
                recipeActivationFailedDialog.missingProfileTitle =
                    next.params.missingProfileTitle || ""
                recipeActivationFailedDialog.open()
                break
            case "decentMachine":
                openDecentMachineDialog(next.params.serials, next.params.labels)
                break
        }
    }

    function removeQueuedScalePopups() {
        pendingPopups = pendingPopups.filter(function(p) {
            return p.id !== "flowScale" && p.id !== "scaleDisconnected"
        })
    }

    // Linux CAP_NET_ADMIN warning; not in simulator mode (BLE disabled)
    function maybeShowLinuxBleCapabilityDialog() {
        if (!BLEManager.disabled && BLEManager.linuxBleCapabilityMissing) {
            Qt.callLater(function() { linuxBleCapabilityDialog.open() })
        }
    }

    ThemeViewport {
        viewportWidth: root.width
        viewportHeight: root.height
    }
    // GHCSimulator is unusable in two independent, live ways, so both tests are required:
    //   1. TYPE absent: registration is inside `#ifdef DECENZA_SIMULATOR`
    //      (src/core/contextsingletons_qml.h), so a production Android/iOS build throws
    //      ReferenceError on a member read. Only `typeof` survives
    //      (qtdeclarative/src/qml/jsruntime/qv4runtime.cpp:1750-1758, Runtime::TypeofName::call).
    //   2. INSTANCE null (Linux any config, Windows/macOS Release, Android/iOS Debug): the
    //      name is a TRUTHY wrapper, so `typeof` passes and the call throws a TypeError.
    //      See decenzaOptionalSingleton() in src/core/contextsingletons_qml.h.
    // A member-only guard shipped in 2.0.1 and threw case 1 on every tablet launch.
    readonly property bool ghcSimulatorLive: typeof GHCSimulator !== "undefined"
                                             && GHCSimulator.mainWindowActivated !== undefined

    // Raise all application windows together when this window is activated.
    onActiveChanged: {
        if (active && root.ghcSimulatorLive) {
            GHCSimulator.mainWindowActivated()
        }
    }

    Connections {
        target: root.ghcSimulatorLive ? GHCSimulator : null
        function onRaiseMainWindow() {
            root.raise()
        }
    }

    Component.onCompleted: {
        if (Qt.platform.os !== "android" && Qt.platform.os !== "ios") {
            let savedX = Settings.value("mainWindow/x", -1)
            let savedY = Settings.value("mainWindow/y", -1)
            if (savedX >= 0 && savedY >= 0) {
                root.x = savedX
                root.y = savedY
            }
        }

        var configVal = Settings.value("ui/configurePageScale", false)
        // QSettings may hand back a boolean or a string
        Theme.configurePageScaleEnabled = (configVal === true || configVal === "true")

        // The app has its own screensaver. Without this, iOS auto-locks during it,
        // suspending the app and breaking BLE and smart charging.
        ScreensaverManager.setKeepScreenOn(true)

        var firstRunComplete = Settings.value("firstRunComplete", false)
        if (!firstRunComplete) {
            firstRunDialog.open()
        } else {
            // e.g. after a reinstall that restored QSettings but not the storage permission
            checkStorageSetup()

            // If the crash prompt is about to open, defer the capability warning
            // so the two modals don't stack.
            if (!(CrashReporter.previousCrashLog && CrashReporter.previousCrashLog.length > 0)) {
                maybeShowLinuxBleCapabilityDialog()
            }

            // One-time prompt after a self-update where BAL blocked the auto-relaunch
            maybeShowAutoRelaunchPrompt()
        }

        // The stay-awake window is derived live, so there is nothing to arm here
        if (root.autoSleepMinutes > 0) {
            root.sleepCountdownNormal = root.autoSleepMinutes
            root.stayAwakeSuppressionLogged = false
        }

        root.appInitialized = true
        if (MainController.shotHistory.bagGrindNoticePending()) {
            root.queuePopup("bagGrindNotice")
            Qt.callLater(root.showNextPendingPopup)
        }

        // startupGracePeriod is cleared by the phaseChanged handler on the first
        // non-Sleep state

        // Trigger: app startup. callLater defers past the initialItem mount so the
        // load sees the full profile catalog.
        Qt.callLater(function() {
            ProfileManager.loadAutoLoadProfileIfNeeded()
            MainController.loadAutoLoadRecipeIfNeeded()
            root.autoLoadResetCountdown()
        })
    }

    // Accessibility: announces a tapped Text unless it sits inside an interactive
    // element (those announce themselves)
    MouseArea {
        id: accessibilityTapOverlay
        anchors.fill: parent
        z: 10000
        enabled: typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled
        propagateComposedEvents: true
        Accessible.ignored: true

        function isInsideInteractive(item) {
            var current = item
            while (current) {
                if (current.Accessible && current.Accessible.focusable) return true
                if (current.activeFocusOnTab) return true
                if (current.toString().indexOf("Button") !== -1) return true
                if (current.toString().indexOf("AccessibleMouseArea") !== -1) return true
                current = current.parent
            }
            return false
        }

        onPressed: function(mouse) {
            var textItem = root.findTextAt(parent, mouse.x, mouse.y)
            if (textItem && textItem.text && !isInsideInteractive(textItem)) {
                AccessibilityManager.announceLabel(AccessibilityManager.cleanForSpeech(textItem.text))
            }
            mouse.accepted = false
        }

        onClicked: function(mouse) { mouse.accepted = false }
        onReleased: function(mouse) { mouse.accepted = false }
    }

    Rectangle {
        id: doneEditingButton
        visible: typeof TranslationManager !== "undefined" && TranslationManager !== null && TranslationManager.editModeEnabled
        z: 10002  // Above the translation overlay

        anchors.top: parent.top
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.topMargin: Theme.scaled(10)

        width: doneEditingRow.width + Theme.scaled(24)
        height: Theme.scaled(40)
        radius: height / 2
        color: Theme.primaryColor

        Accessible.role: Accessible.Button
        Accessible.name: TranslationManager.translate("main.doneediting", "Done Editing")
        Accessible.focusable: true
        Accessible.onPressAction: doneEditingArea.clicked(null)

        RowLayout {
            id: doneEditingRow
            anchors.centerIn: parent
            spacing: Theme.spacingSmall

            ThemedIcon {
                source: "qrc:/icons/tick.svg"
                iconSize: Theme.scaled(14)
                color: Theme.primaryContentColor
                Accessible.ignored: true
            }

            Tr {
                key: "main.doneediting"
                fallback: "Done Editing"
                font: Theme.bodyFont
                color: Theme.primaryContentColor
                Accessible.ignored: true
            }

            // Untranslated-string count
            Rectangle {
                visible: TranslationManager.untranslatedCount > 0
                Layout.preferredWidth: untranslatedText.width + Theme.scaled(12)
                Layout.preferredHeight: Theme.scaled(22)
                radius: height / 2
                color: Theme.warningColor

                Text {
                    id: untranslatedText
                    anchors.centerIn: parent
                    text: TranslationManager.untranslatedCount
                    font.pixelSize: Theme.scaled(12)
                    font.bold: true
                    color: Theme.textOnFill(Theme.warningColor)
                    Accessible.ignored: true
                }
            }
        }

        MouseArea {
            id: doneEditingArea
            anchors.fill: parent
            onClicked: TranslationManager.editModeEnabled = false
        }
    }

    property bool pendingDisconnectNavigation: false
    // Retry a disconnect deferred while the shared stack was transitioning (#575)
    Connections {
        target: pageStack
        function onBusyChanged() {
            if (!pageStack.busy) {
                if (root.pendingDisconnectNavigation) {
                    root.pendingDisconnectNavigation = false
                    WebDebugLogger.debug("App", "main", ["Retrying deferred disconnect navigation off the operation page"].map(String).join(" "))
                    navigation.leaveOperationPage()
                }
            }
        }
    }

    property alias pageStack: navigation.stackView
    SharedAppNavigation {
        id: navigation
        anchors.fill: parent
        screensaverActive: root.screensaverActive
        onWakeRequested: root.goToIdleFromScreensaver()
        onBrewSettingsRequested: root.openBrewSettings()
        onBrewSettingRequested: title => globalBrewDialog.openSearchResult(title)
        onCompletionSuspendRequested: root.suspendCompletionForDialog()
        onCompletionFinishRequested: root.finishCompletion()
        onPageScalePersistenceRequested: (pageName, scale) => Settings.setValue("pageScale/" + pageName, scale)
    }

    Connections {
        target: pageStack
        function onCurrentItemChanged() {
            root.updateCurrentPageScale()
            root.announceCurrentPage()
            if (root.themeColorsObserved)
                pageColorTimer.restart()  // Detect colors after page settles
            // Clears off Idle, refills on Idle
            root.autoLoadResetCountdown()
            // Every route off the screensaver ends here, not only goToIdleFromScreensaver():
            // navigation.goToIdle() and the phase handlers leave it directly, and a flag left
            // set keeps auto-sleep stopped and the scale reconnect paused.
            if (root.screensaverActive && pageStack.currentItem
                    && pageStack.currentItem.objectName !== "screensaverPage")
                root.leaveScreensaverState("page changed to " + (pageStack.currentItem.objectName || "unnamed page"))
            root.recordPageStackForCrashReports()
        }
    }

    readonly property bool themeColorsObserved: ThemeManagementService.editorObserved
    onThemeColorsObservedChanged: if (themeColorsObserved) pageColorTimer.restart()

    // Delayed so page content has loaded. The scan walks the whole page tree (~9 ms per
    // page change on a Galaxy Tab A9+), so it runs only while a theme editor is open.
    Timer {
        id: pageColorTimer
        interval: 300
        onTriggered: root.updatePageColors()
    }

    // A page under the current one is still alive, so the whole stack is what a crash
    // report needs. DontLoad: a lazily-unloaded page must not be instantiated to name it.
    function recordPageStackForCrashReports() {
        const pages = []
        for (let i = 0; i < pageStack.depth; ++i) {
            const page = pageStack.get(i, StackView.DontLoad)
            pages.push(page ? (page.objectName || "unnamed") : "unloaded")
        }
        CrashReporter.setPageStack(pages)
    }

    function announceCurrentPage() {
        if (typeof AccessibilityManager === "undefined" || AccessibilityManager === null || !AccessibilityManager.enabled) return
        var pageName = pageStack.currentItem ? (pageStack.currentItem.objectName || "") : ""
        if (!pageName) return

        // "screen" / "settings" suffixes distinguish pages from button names
        var pageNames = {
            "idlePage": TranslationManager.translate("main.pageHomeScreen", "Home screen"),
            "espressoPage": TranslationManager.translate("main.pageEspressoScreen", "Espresso screen"),
            "steamPage": TranslationManager.translate("main.pageSteamSettings", "Steam settings"),
            "hotWaterPage": TranslationManager.translate("main.pageHotWaterSettings", "Hot water settings"),
            "flushPage": TranslationManager.translate("main.pageFlushSettings", "Flush settings"),
            "settingsPage": TranslationManager.translate("main.pageSettings", "Settings"),
            "profileSelectorPage": TranslationManager.translate("main.pageProfileSelector", "Profile selector"),
            "profileEditorPage": TranslationManager.translate("main.pageProfileEditor", "Profile editor"),
            "dflowEditorPage": TranslationManager.translate("main.pageDFlowEditor", "D-Flow profile editor"),
            "pressureEditorPage": TranslationManager.translate("main.pagePressureEditor", "Pressure profile editor"),
            "flowEditorPage": TranslationManager.translate("main.pageFlowEditor", "Flow profile editor"),
            "shotHistoryPage": TranslationManager.translate("main.pageShotHistory", "Shot history"),
            "descalingPage": TranslationManager.translate("main.pageDescalingScreen", "Descaling screen"),
            "transportPage": TranslationManager.translate("main.pageTransportScreen", "Transport mode screen"),
            "backflushPage": TranslationManager.translate("backflush.title", "Backflush"),
            "pistonPurgePage": TranslationManager.translate("pistonPurge.title", "Piston Purge"),
            "scaleCalibrationPage": TranslationManager.translate("scaleCalibration.title", "Built-in Scale Calibration"),
            "sensorCalibrationPage": TranslationManager.translate("main.pageSensorCalibration", "Sensor calibration screen"),
            "visualizerBrowserPage": TranslationManager.translate("main.pageVisualizerBrowser", "Visualizer browser"),
            "profileImportPage": TranslationManager.translate("main.pageImportProfiles", "Import profiles"),
            "postShotReviewPage": TranslationManager.translate("main.pageShotReview", "Shot review"),
            "beanInfoPage": TranslationManager.translate("main.pageBeanInfo", "Bean info"),
            "equipmentPage": TranslationManager.translate("main.pageEquipment", "Equipment"),
            "shotComparisonPage": TranslationManager.translate("main.pageShotComparison", "Shot comparison")
        }
        var displayName = pageNames[pageName] || pageName
        AccessibilityManager.announce(displayName)
    }

    function updateCurrentPageScale() {
        var pageName = pageStack.currentItem ? (pageStack.currentItem.objectName || "") : ""
        if (pageName) {
            Theme.pageScaleMultiplier = parseFloat(Settings.value("pageScale/" + pageName, 1.0)) || 1.0
        } else {
            Theme.pageScaleMultiplier = 1.0
        }
    }

    // Theme colors used on the current page: matches resolved item colors against Theme
    function updatePageColors() {
        var page = pageStack.currentItem
        if (!page) {
            Settings.theme.currentPageColors = []
            return
        }

        var foundColors = {}
        function walkItem(item) {
            if (!item || !item.visible) return
            if (item.color !== undefined) {
                let c = ("" + item.color).substring(0, 7).toLowerCase()
                if (c.charAt(0) === "#") foundColors[c] = true
            }
            for (let i = 0; i < item.children.length; i++) {
                walkItem(item.children[i])
            }
        }
        walkItem(page)

        const themeColorNames = Object.keys(ThemeManagementService.activeColors)

        var matched = []
        for (let j = 0; j < themeColorNames.length; j++) {
            let name = themeColorNames[j]
            let themeVal = ("" + Theme[name]).substring(0, 7).toLowerCase()
            if (foundColors[themeVal]) {
                matched.push(name)
            }
        }
        Settings.theme.currentPageColors = matched
    }

    // Initialize page scale after pageStack is ready
    Timer {
        id: initPageScaleTimer
        interval: 100
        onTriggered: {
            root.updateCurrentPageScale()
        }
        Component.onCompleted: start()
    }

    DecenzaDialog {
        id: bleErrorDialog
        logName: "Bluetooth error"
        modal: true
        dim: true
        anchors.centerIn: parent
        closePolicy: Dialog.CloseOnEscape
        width: Theme.dialogWidth + 2 * padding
        padding: Theme.dialogPadding
        onClosed: root.showNextPendingPopup()

        property string errorMessage: ""
        property bool isLocationError: false
        property bool isBluetoothError: false
        property bool isRefractometerError: false

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }

        // BLEManager identifies the denied permission, including on Android.
        Tr { id: trEnableLocation;     key: "main.dialog.enableLocation.title";  fallback: "Enable Location";    visible: false }
        Tr { id: trEnableBluetooth;    key: "main.dialog.enableBluetooth.title"; fallback: "Enable Bluetooth";   visible: false }
        Tr { id: trBleErrorGeneric;    key: "main.dialog.bleError.title";        fallback: "Connection Error";   visible: false }
        Tr { id: trRefractometerError; key: "main.dialog.refractometerError.title"; fallback: "Refractometer";    visible: false }
        Tr { id: trErrorPrefix;        key: "common.accessibility.errorPrefix";  fallback: "Error:";             visible: false }

        onOpened: {
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trErrorPrefix.text + " " + errorMessage, true)
            }
        }

        contentItem: Column {
            spacing: Theme.spacingMedium

            Text {
                text: {
                    if (bleErrorDialog.isRefractometerError) return trRefractometerError.text
                    if (bleErrorDialog.isLocationError) return trEnableLocation.text
                    if (bleErrorDialog.isBluetoothError) return trEnableBluetooth.text
                    return trBleErrorGeneric.text
                }
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Text {
                text: bleErrorDialog.errorMessage
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
                color: Theme.textColor
            }

            AccessibleButton {
                Tr { id: trOpenLocationSettings; key: "main.button.openLocationSettings"; fallback: "Open Location Settings"; visible: false }
                text: trOpenLocationSettings.text
                accessibleName: trOpenLocationSettings.text
                visible: bleErrorDialog.isLocationError
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: {
                    BLEManager.openLocationSettings()
                    bleErrorDialog.close()
                }
            }

            AccessibleButton {
                Tr { id: trOpenBluetoothSettings; key: "main.button.openBluetoothSettings"; fallback: "Open Bluetooth Settings"; visible: false }
                text: trOpenBluetoothSettings.text
                accessibleName: trOpenBluetoothSettings.text
                visible: bleErrorDialog.isBluetoothError
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: {
                    BLEManager.openBluetoothSettings()
                    bleErrorDialog.close()
                }
            }

            AccessibleButton {
                text: trCommonOk.text
                accessibleName: trCommonDismissDialog.text
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: bleErrorDialog.close()
            }
        }
    }

    // Android 17: a LAN feature started without the local network permission. The features
    // keep running and connect once the user allows it, so this only explains and links there.
    property var localNetworkDeniedFeatures: []

    DecenzaDialog {
        id: localNetworkDeniedDialog
        logName: "Local network denied"
        modal: true
        dim: true
        anchors.centerIn: parent
        closePolicy: Dialog.CloseOnEscape
        width: Theme.dialogWidth + 2 * padding
        padding: Theme.dialogPadding
        onClosed: {
            // The screensaver closes and re-queues this dialog; keep the list for the re-show.
            if (!root.screensaverActive)
                root.localNetworkDeniedFeatures = []
            root.showNextPendingPopup()
        }

        Tr { id: trLocalNetworkTitle; key: "main.dialog.localNetwork.title"; fallback: "Allow Local Network Access"; visible: false }
        Tr { id: trLocalNetworkBody; key: "main.dialog.localNetwork.body"; fallback: "These features cannot reach devices on your network until you allow \"Nearby devices\" for Decenza in Android Settings:"; visible: false }
        Tr { id: trLocalNetworkWebServer; key: "main.dialog.localNetwork.feature.webServer"; fallback: "Remote access web server"; visible: false }
        Tr { id: trLocalNetworkMqtt; key: "main.dialog.localNetwork.feature.mqtt"; fallback: "MQTT (home automation)"; visible: false }
        Tr { id: trLocalNetworkWifiScale; key: "main.dialog.localNetwork.feature.wifiScale"; fallback: "WiFi scale"; visible: false }
        Tr { id: trLocalNetworkMigration; key: "main.dialog.localNetwork.feature.deviceMigration"; fallback: "Device-to-device transfer"; visible: false }
        Tr { id: trOpenAppSettings; key: "main.button.openAppSettings"; fallback: "Open App Settings"; visible: false }

        function featureLabel(feature) {
            switch (feature) {
            case LocalNetworkAccess.WebServer: return trLocalNetworkWebServer.text
            case LocalNetworkAccess.Mqtt: return trLocalNetworkMqtt.text
            case LocalNetworkAccess.WifiScale: return trLocalNetworkWifiScale.text
            case LocalNetworkAccess.DeviceMigration: return trLocalNetworkMigration.text
            }
            return ""
        }
        readonly property string featureList: root.localNetworkDeniedFeatures
            .map(f => "• " + featureLabel(f)).join("\n")

        onOpened: {
            if (AccessibilityManager.enabled)
                AccessibilityManager.announce(trLocalNetworkTitle.text + ". " + trLocalNetworkBody.text + " " + featureList, true)
        }

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }

        contentItem: Column {
            spacing: Theme.spacingMedium

            Text {
                text: trLocalNetworkTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Text {
                text: trLocalNetworkBody.text + "\n" + localNetworkDeniedDialog.featureList
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
                color: Theme.textColor
            }

            AccessibleButton {
                text: trOpenAppSettings.text
                accessibleName: trOpenAppSettings.text
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: {
                    LocalNetworkAccess.openAppSettings()
                    localNetworkDeniedDialog.close()
                }
            }

            AccessibleButton {
                text: trCommonOk.text
                accessibleName: trCommonDismissDialog.text
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: localNetworkDeniedDialog.close()
            }
        }
    }

    Connections {
        target: LocalNetworkAccess
        function onDenied(feature) {
            if (root.localNetworkDeniedFeatures.indexOf(feature) === -1)
                root.localNetworkDeniedFeatures = root.localNetworkDeniedFeatures.concat([feature])
            if (localNetworkDeniedDialog.visible)
                return
            if (root.screensaverActive || root.anyModalDialogVisible()) {
                root.queuePopup("localNetworkDenied")
                return
            }
            localNetworkDeniedDialog.open()
        }
    }

    function showBleError(message, isLocation, isBluetooth, isRefractometer) {
        if (root.screensaverActive) {
            root.queuePopup("bleError", {errorMessage: message, isLocationError: isLocation,
                                         isBluetoothError: isBluetooth, isRefractometerError: isRefractometer})
            return
        }
        bleErrorDialog.isLocationError = isLocation
        bleErrorDialog.isBluetoothError = isBluetooth
        bleErrorDialog.isRefractometerError = isRefractometer
        bleErrorDialog.errorMessage = message
        bleErrorDialog.open()
    }

    Connections {
        target: BLEManager
        function onErrorOccurred(error) {
            root.showBleError(error, false, false, false)
        }
        function onRefractometerErrorOccurred(error) {
            root.showBleError(error, false, false, true)
        }
        function onPermissionDenied(location, message) {
            root.showBleError(message, location, !location, false)
        }
        function onFlowScaleFallback() {
            // Users without a saved scale expect FlowScale
            if (Settings.primaryScaleAddress === "") return
            if (!Settings.showScaleDialogs) return
            // Another scale (USB, built-in) serves meanwhile
            if (ScaleDevice.realScaleConnected) return
            // Fires only after a (re)connect has given up. A mid-session drop shows
            // "Scale Disconnected"; a never-connected startup "No scale detected".
            var popupId = root.scaleDropPending ? "scaleDisconnected" : "flowScale"
            var dialog = root.scaleDropPending ? scaleDisconnectedDialog : flowScaleDialog
            if (root.screensaverActive) { root.queuePopup(popupId); return }
            if (AppShell.scaleDialogDeferred) { root.queuePopup(popupId); return }
            dialog.open()
        }
        function onScaleDisconnected() {
            // No notice on the drop itself: a transient one (the WiFi WebSocket on
            // screensaver wake) reconnects within seconds. onFlowScaleFallback()
            // surfaces it only if the reconnect gives up.
            root.scaleDropPending = true
        }
        function onScaleConnected() {
            // A recovered drop leaves no trace. Queued popups are purged by the
            // ScaleDevice reconnect handler below, not here.
            root.scaleDropPending = false
            if (scaleDisconnectedDialog.opened) scaleDisconnectedDialog.close()
            if (flowScaleDialog.opened) flowScaleDialog.close()
        }
        function onDisconnectScaleRequested() {
            // A deliberate switch/forget (connectToScale / clearSavedScale / setDisabled)
            // ends the drop context, so a never-connected new scale isn't labelled
            // "Scale Disconnected".
            root.scaleDropPending = false
        }
    }

    DecenzaDialog {
        id: bagGrindNoticeDialog
        logName: "Bean grind change"
        modal: true
        dim: true
        anchors.centerIn: parent
        closePolicy: Dialog.NoAutoClose
        width: Theme.dialogWidth + 2 * padding
        padding: Theme.dialogPadding
        onClosed: root.showNextPendingPopup()
        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }
        contentItem: Column {
            spacing: Theme.spacingMedium
            Tr {
                key: "main.dialog.bagGrindNotice.title"
                fallback: "Grind settings have moved"
                font: Theme.subtitleFont
                anchors.horizontalCenter: parent.horizontalCenter
            }
            Tr {
                key: "main.dialog.bagGrindNotice.messageNoEquipment"
                fallback: "Changing bags no longer recalls a grind setting. Your current grind is unchanged. Use recipes to save different grinds, or add your grinder under Equipment to recall its last-used grind."
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
            }
            AccessibleButton {
                text: trCommonOk.text
                accessibleName: trCommonOk.text
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: {
                    MainController.shotHistory.acknowledgeBagGrindNotice()
                    bagGrindNoticeDialog.close()
                }
            }
        }
    }

    DecenzaDialog {
        id: flowScaleDialog
        logName: "Using FlowScale"
        modal: true
        dim: true
        anchors.centerIn: parent
        closePolicy: Dialog.CloseOnEscape
        width: Theme.dialogWidth + 2 * padding
        padding: Theme.dialogPadding
        onClosed: root.showNextPendingPopup()

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }

        Tr { id: trNoScaleFoundTitle; key: "main.dialog.noScaleFound.title"; fallback: "No Scale Found"; visible: false }
        Tr { id: trNoScaleFoundAnnounce; key: "main.dialog.noScaleFound.announce"; fallback: "No scale detected. Using estimated weight from flow measurement."; visible: false }

        onOpened: {
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trNoScaleFoundAnnounce.text, true)
            }
        }

        contentItem: Column {
            spacing: Theme.spacingMedium

            Text {
                text: trNoScaleFoundTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Tr {
                key: "main.dialog.noScaleFound.message"
                fallback: "No scale was detected.\n\nUsing estimated weight from DE1 flow measurement instead.\n\nYou can search for your scale in Settings → Connections."
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
            }

            AccessibleButton {
                text: trCommonOk.text
                accessibleName: trCommonDismissDialog.text
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: {
                    flowScaleDialog.close()
                }
            }
        }
    }

    DecenzaDialog {
        id: scaleDisconnectedDialog
        logName: "Scale disconnected"
        modal: true
        dim: true
        anchors.centerIn: parent
        closePolicy: Dialog.CloseOnEscape
        width: Theme.dialogWidth + 2 * padding
        padding: Theme.dialogPadding
        onClosed: root.showNextPendingPopup()

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }

        Tr { id: trScaleDisconnectedTitle; key: "main.dialog.scaleDisconnected.title"; fallback: "Scale Disconnected"; visible: false }
        Tr { id: trScaleDisconnectedAnnounce; key: "main.dialog.scaleDisconnected.announce"; fallback: "Warning: Scale disconnected"; visible: false }

        onOpened: {
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trScaleDisconnectedAnnounce.text, true)
            }
        }

        contentItem: Column {
            spacing: Theme.spacingMedium

            Text {
                text: trScaleDisconnectedTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Tr {
                key: "main.dialog.scaleDisconnected.message"
                fallback: "Your scale has disconnected.\n\nUsing estimated weight from DE1 flow measurement until the scale reconnects.\n\nCheck that your scale is powered on and in range."
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
            }

            AccessibleButton {
                text: trCommonOk.text
                accessibleName: trCommonDismissDialog.text
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: {
                    scaleDisconnectedDialog.close()
                }
            }
        }
    }

    // Opt-in confirmation for Sleep's long-press quit (its "Ask before quitting" option).
    DecenzaDialog {
        id: quitConfirmDialog
        logName: "Quit confirmation"
        // anyModalDialogVisible() lists this dialog. If Quit handed over to the flash warning,
        // that warning drains the queue when it closes instead.
        onClosed: if (!firmwareFlashExitDialog.visible) root.showNextPendingPopup()
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        padding: Theme.dialogPadding
        closePolicy: Dialog.CloseOnEscape

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }

        Tr { id: trQuitConfirmTitle; key: "main.dialog.quitConfirm.title"; fallback: "Quit Decenza?"; visible: false }

        onOpened: {
            // Cancel is the safe default, for a stray tap and for a screen reader alike.
            quitConfirmCancelButton.forceActiveFocus()
            if (AccessibilityManager.enabled)
                AccessibilityManager.announce(trQuitConfirmTitle.text, true)
        }

        contentItem: Column {
            spacing: Theme.spacingMedium

            Text {
                text: trQuitConfirmTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
            }

            FocusScope {
                anchors.horizontalCenter: parent.horizontalCenter
                width: quitConfirmButtons.width
                height: quitConfirmButtons.height

                Row {
                    id: quitConfirmButtons
                    spacing: Theme.spacingMedium

                    AccessibleButton {
                        id: quitConfirmCancelButton
                        text: TranslationManager.translate("common.button.cancel", "Cancel")
                        accessibleName: TranslationManager.translate("main.dialog.quitConfirm.cancelAccessible", "Keep Decenza open")
                        activeFocusOnTab: true
                        KeyNavigation.tab: quitConfirmQuitButton
                        KeyNavigation.backtab: quitConfirmQuitButton
                        onClicked: quitConfirmDialog.close()
                    }

                    AccessibleButton {
                        id: quitConfirmQuitButton
                        text: TranslationManager.translate("main.dialog.quitConfirm.quit", "Quit")
                        accessibleName: TranslationManager.translate("main.dialog.quitConfirm.quitAccessible", "Quit Decenza")
                        destructive: true
                        activeFocusOnTab: true
                        KeyNavigation.tab: quitConfirmCancelButton
                        KeyNavigation.backtab: quitConfirmCancelButton
                        onClicked: {
                            quitConfirmDialog.close()
                            if (MainController.firmwareUpdater && MainController.firmwareUpdater.isFlashing)
                                firmwareFlashExitDialog.open()
                            else
                                Qt.quit()
                        }
                    }
                }
            }
        }
    }

    Connections {
        target: MainController
        function onShotAbortedNoScale() {
            noScaleAbortDialog.open()
        }
    }

    DecenzaDialog {
        id: noScaleAbortDialog
        logName: "No scale, shot aborted"
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        padding: Theme.dialogPadding
        closePolicy: Dialog.CloseOnEscape
        onClosed: root.showNextPendingPopup()

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.errorColor
        }

        Tr { id: trNoScaleTitle; key: "main.dialog.noScale.title"; fallback: "Shot Stopped"; visible: false }
        Tr { id: trNoScaleAnnounce; key: "main.dialog.noScale.announce"; fallback: "Shot stopped. Scale is not connected."; visible: false }

        onOpened: {
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trNoScaleAnnounce.text, true)
            }
        }

        contentItem: Column {
            spacing: Theme.spacingMedium

            Text {
                text: trNoScaleTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Tr {
                // A new key, so translations naming the old, renamed path stop rendering
                key: "main.dialog.noScale.messageConnections"
                fallback: "Your saved scale is not connected.\n\nPlease turn on your scale and wait for it to connect before starting a shot.\n\nTo use the app without a scale, go to Settings \u2192 Connections and tap \u0022Forget\u0022 next to the scale."
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
            }

            AccessibleButton {
                text: trCommonOk.text
                accessibleName: trCommonDismissDialog.text
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: noScaleAbortDialog.close()
            }
        }
    }

    // Smart charging commanded the DE1 USB port ON but Android still reports DISCHARGING
    DecenzaDialog {
        id: chargingMismatchDialog
        logName: "Charging mismatch"
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        padding: Theme.dialogPadding
        closePolicy: Dialog.CloseOnEscape
        onClosed: root.showNextPendingPopup()

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }

        Tr { id: trChargingMismatchTitle; key: "main.dialog.chargingMismatch.title"; fallback: "Charging Not Detected"; visible: false }
        Tr { id: trChargingMismatchAnnounce; key: "main.dialog.chargingMismatch.announce"; fallback: "Warning: Charging not detected"; visible: false }

        onOpened: {
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trChargingMismatchAnnounce.text, true)
            }
        }

        contentItem: Column {
            spacing: Theme.spacingMedium

            Text {
                text: trChargingMismatchTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Tr {
                key: "main.dialog.chargingMismatch.message"
                fallback: "Smart charging is set to ON but the tablet is not receiving power from the DE1.\n\nPossible causes:\n\u2022 DE1 went to sleep and cut its USB port\n\u2022 BLE command failed \u2014 retrying automatically\n\u2022 USB cable is disconnected"
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
            }

            AccessibleButton {
                text: trCommonOk.text
                accessibleName: trCommonDismissDialog.text
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: chargingMismatchDialog.close()
            }
        }
    }

    Connections {
        target: BatteryManager

        function onChargingMismatchDetected() {
            if (root.screensaverActive) {
                root.queuePopup("chargingMismatch")
                return
            }
            chargingMismatchDialog.open()
        }

        function onChargingMismatchResolved() {
            chargingMismatchDialog.close()
            // Drop a queued instance, or it appears after wake for a cleared condition
            root.pendingPopups = root.pendingPopups.filter(function(p) { return p.id !== "chargingMismatch" })
        }
    }

    DecenzaDialog {
        id: refillDialog
        logName: "Refill water tank"
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        closePolicy: Dialog.NoAutoClose
        padding: Theme.dialogPadding
        onClosed: root.showNextPendingPopup()

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }

        Tr { id: trRefillTitle; key: "main.dialog.refillWater.title"; fallback: "Refill Water Tank"; visible: false }
        Tr { id: trRefillAnnounce; key: "main.dialog.refillWater.announce"; fallback: "Warning: Water tank needs refill"; visible: false }

        onOpened: {
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trRefillAnnounce.text, true)
            }
        }

        contentItem: Column {
            spacing: Theme.spacingMedium

            Text {
                text: trRefillTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Tr {
                key: "main.dialog.refillWater.message"
                fallback: "The water tank is empty.\n\nPlease refill the water tank and press OK to continue."
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
            }

            AccessibleButton {
                Tr { id: trDismissRefill; key: "main.accessibility.dismissRefillWarning"; fallback: "Dismiss refill warning"; visible: false }
                text: trCommonOk.text
                accessibleName: trDismissRefill.text
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: refillDialog.close()
            }
        }
    }

    Connections {
        target: MachineState
        function onPhaseChanged() {
            if (MachineState.phase === MachineState.Phase.Refill) {
                if (root.screensaverActive) { root.queuePopup("refill"); return }
                refillDialog.open()
            } else if (refillDialog.opened) {
                refillDialog.close()
            }
        }
    }

    // Standby switch (front AC) warning, full-screen like de1app's "Push the switch on"
    // page: the machine has no AC power. standbySwitchOpen is already false when
    // disconnected or on old firmware (machinestate.cpp).
    DecenzaDialog {
        id: standbySwitchDialog
        logName: "Standby switch"
        modal: true
        dim: true
        x: 0
        y: 0
        width: Overlay.overlay ? Overlay.overlay.width : Theme.scaled(800)
        height: Overlay.overlay ? Overlay.overlay.height : Theme.scaled(480)
        padding: 0
        closePolicy: Dialog.NoAutoClose
        onClosed: root.showNextPendingPopup()

        background: Rectangle {
            color: Theme.surfaceColor
        }

        Tr { id: trStandbySwitchAnnounce; key: "main.dialog.standbySwitch.announce"; fallback: "Warning: push the switch on"; visible: false }

        onOpened: {
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trStandbySwitchAnnounce.text, true)
            }
        }

        contentItem: AccessibleMouseArea {
            id: standbySwitchTapArea

            Tr { id: trStandbySwitchMessage; key: "main.dialog.standbySwitch.message"; fallback: "Push the switch on"; visible: false }
            Tr { id: trDismissStandbySwitch; key: "main.accessibility.dismissStandbySwitchWarning"; fallback: "Dismiss standby switch warning"; visible: false }

            accessibleName: trDismissStandbySwitch.text
            onAccessibleClicked: standbySwitchDialog.close()

            Text {
                anchors.centerIn: parent
                text: trStandbySwitchMessage.text
                font: Theme.titleFont
                color: Theme.textColor
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                width: parent.width * 0.8
            }
        }
    }

    // Reacts only to the CHANGE, so a tap-dismiss is not reopened by the same still-true
    // condition; a fresh false->true transition opens it again.
    Connections {
        target: MachineState
        function onStandbySwitchOpenChanged() {
            if (MachineState.standbySwitchOpen) {
                if (root.screensaverActive) { root.queuePopup("standbySwitch"); return }
                standbySwitchDialog.open()
            } else if (standbySwitchDialog.opened) {
                standbySwitchDialog.close()
            }
        }
    }

    // The machine refuses drinks until then. Dismissed, it stays on Settings -> Machine.
    DecenzaDialog {
        id: pistonPurgeDialog
        logName: "Piston purge required"
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        closePolicy: Dialog.CloseOnEscape
        padding: Theme.dialogPadding
        onClosed: root.showNextPendingPopup()

        // The page says it itself.
        function wanted(): bool {
            return PistonPurgeStatus.required
                && (!pageStack.currentItem || pageStack.currentItem.objectName !== "pistonPurgePage")
        }

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }

        onOpened: AccessibilityManager.announce(PistonPurgeStatus.requiredText, true)

        contentItem: Column {
            spacing: Theme.spacingMedium

            Tr {
                key: "pistonPurge.required.title"
                fallback: "A piston purge is needed"
                font: Theme.subtitleFont
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Text {
                text: PistonPurgeStatus.requiredText
                color: Theme.textColor
                font: Theme.bodyFont
                wrapMode: Text.Wrap
                width: parent.width
                Accessible.role: Accessible.StaticText
                Accessible.name: text
            }

            Row {
                spacing: Theme.spacingMedium
                anchors.horizontalCenter: parent.horizontalCenter

                AccessibleButton {
                    text: TranslationManager.translate("common.button.notnow", "Not now")
                    accessibleName: text
                    onClicked: pistonPurgeDialog.close()
                }

                AccessibleButton {
                    primary: true
                    text: TranslationManager.translate("pistonPurge.title", "Piston Purge")
                    accessibleName: TranslationManager.translate("settings.maintenance.pistonPurge.accessible", "Open piston purge")
                    onClicked: {
                        pistonPurgeDialog.close()
                        AppShell.pistonPurgeRequested()
                    }
                }
            }
        }
    }

    Connections {
        target: PistonPurgeStatus
        function onRequiredChanged() {
            if (!pistonPurgeDialog.wanted())
                pistonPurgeDialog.close()
            else if (root.screensaverActive || root.anyModalDialogVisible())
                root.queuePopup("pistonPurge")
            else
                pistonPurgeDialog.open()
        }
    }

    DecenzaDialog {
        id: updateDialog
        logName: "App update"
        modal: true
        dim: true
        anchors.centerIn: parent
        closePolicy: Dialog.CloseOnEscape
        width: Theme.dialogWidth + 2 * padding
        padding: Theme.dialogPadding
        onClosed: root.showNextPendingPopup()

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryColor
        }

        contentItem: Column {
            spacing: Theme.spacingMedium

            Row {
                spacing: 10
                anchors.horizontalCenter: parent.horizontalCenter

                Rectangle {
                    width: 12
                    height: 12
                    radius: 6
                    color: Theme.primaryTextColor
                    anchors.verticalCenter: parent.verticalCenter
                }

                Tr {
                    key: "update.available"
                    fallback: "Update Available"
                    font: Theme.subtitleFont
                    color: Theme.textColor
                }
            }

            Text {
                text: TranslationManager.translate("update.version", "Version") + " " + (MainController.updateChecker ? MainController.updateChecker.latestVersion : "") + " " + TranslationManager.translate("update.isavailable", "is available.") + "\n\n" + TranslationManager.translate("update.downloadprompt", "Would you like to download and install it now?")
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
                color: Theme.textColor
            }

            Row {
                spacing: Theme.spacingMedium
                anchors.horizontalCenter: parent.horizontalCenter

                AccessibleButton {
                    text: TranslationManager.translate("update.later", "Later")
                    accessibleName: TranslationManager.translate("main.dismissUpdate", "Dismiss update and remind me later")
                    onClicked: {
                        if (MainController.updateChecker) {
                            MainController.updateChecker.dismissUpdate()
                        }
                        updateDialog.close()
                    }
                }

                AccessibleButton {
                    text: TranslationManager.translate("update.updatenow", "Update Now")
                    primary: true
                    accessibleName: TranslationManager.translate("main.downloadAndInstallUpdate", "Download and install the update now")
                    onClicked: {
                        if (MainController.updateChecker) {
                            MainController.updateChecker.downloadAndInstall()
                        }
                        updateDialog.close()
                        navigation.goToSettings("about")  // About tab has the update controls

                    }
                }
            }
        }
    }

    Connections {
        target: MainController.updateChecker
        enabled: MainController.updateChecker !== null

        function onUpdatePromptRequested() {
            if (root.screensaverActive) { root.queuePopup("update"); return }
            updateDialog.open()
        }
    }

    // Completion presentation is shared with the Wasm shell; navigation after it
    // belongs to this shell's StackView.
    readonly property bool completionPending: completionOverlay.pending

    Tr { id: trSteamComplete; key: "main.completion.steam"; fallback: "Steam Complete"; visible: false }
    Tr { id: trHotWaterComplete; key: "main.completion.hotwater"; fallback: "Hot Water Complete"; visible: false }
    Tr { id: trFlushComplete; key: "main.completion.flush"; fallback: "Flush Complete"; visible: false }

    OperationCompletionOverlay {
        id: completionOverlay
        onFinished: navigation.leaveOperationPage()
    }

    function showCompletion(message, type) {
        completionOverlay.showCompletion(message, type)
    }

    // For a post-session dialog (e.g. SteamHealthTracker scaleBuildupWarning) that holds
    // the user on the operation page. The page calls finishCompletion() from the dialog's
    // onClosed; a new operation cancels the held completion.
    function suspendCompletionForDialog() {
        completionOverlay.suspend()
    }

    function finishCompletion() {
        completionOverlay.finish()
    }

    // Untared cup detected during extraction
    property bool sawBypassedVisible: false

    Rectangle {
        id: sawBypassedOverlay
        anchors.top: parent.top
        anchors.topMargin: Theme.scaled(80)
        anchors.horizontalCenter: parent.horizontalCenter
        z: 500

        width: sawBypassedText.width + Theme.spacingLarge * 2
        height: Theme.scaled(44)
        radius: Theme.scaled(22)
        color: Theme.errorColor

        visible: root.sawBypassedVisible || sawBypassedFadeOut.running
        opacity: root.sawBypassedVisible ? 1 : 0
        scale: 1.0

        SequentialAnimation {
            id: sawBypassedPopIn
            NumberAnimation {
                target: sawBypassedOverlay; property: "scale"
                from: 1.0; to: 1.10; duration: 150
                easing.type: Easing.OutBack; easing.overshoot: 1.5
            }
            NumberAnimation {
                target: sawBypassedOverlay; property: "scale"
                from: 1.10; to: 1.0; duration: 350
                easing.type: Easing.OutBack; easing.overshoot: 1.5
            }
        }

        Behavior on opacity {
            enabled: root.sawBypassedVisible
            NumberAnimation { id: sawBypassedFadeOut; duration: 2000 }
        }

        Text {
            id: sawBypassedText
            anchors.centerIn: parent
            text: TranslationManager.translate("espresso.sawBypassed", "Scale not tared — auto-stop disabled")
            color: Theme.textOnFill(Theme.errorColor)
            font: Theme.bodyFont
            Accessible.ignored: true
        }

        Accessible.role: Accessible.AlertMessage
        Accessible.name: sawBypassedText.text
        Accessible.focusable: true
    }

    Timer {
        id: sawBypassedTimer
        interval: 5000
        onTriggered: root.sawBypassedVisible = false
    }

    EspressoCompletionCoordinator {
        id: espressoCompletion
        postShotReviewTimeout: Number(Settings.value("postShotReviewTimeout", 31))
        onLeaveOperationPageRequested: navigation.leaveOperationPage()
        onReviewRequested: shotId => navigation.goToShotMetadata(shotId)
        onShotStarted: {
            root.sawBypassedVisible = false
            sawBypassedTimer.stop()
        }
    }

    Connections {
        target: MachineState
        function onSawBypassed() {
            root.sawBypassedVisible = true
            sawBypassedPopIn.start()
            sawBypassedTimer.start()
            if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null) {
                AccessibilityManager.announce(sawBypassedText.text, true)
            }
        }
    }

    GlobalSupportDialogs {
        id: globalSupportDialogs
        onBlockingDialogClosed: {
            // Let the coordinator finish reconciling all shared dialogs before
            // deciding whether the native advisory queue can resume.
            Qt.callLater(function() {
                if (!root.anyModalDialogVisible())
                    root.showNextPendingPopup()
            })
        }
        onCrashPromptFinished: {
            root.maybeShowLinuxBleCapabilityDialog()
            root.maybeShowAutoRelaunchPrompt()
        }
    }
    // Activation is reached from the recipe pills, MCP recipe action=activate, the web route
    // and auto-load, so the failure has to show whichever surface asked.
    Tr {
        id: trRecipeActivationFailedTitle
        key: "recipes.activationFailed.title"
        fallback: "Can't use this recipe"
        visible: false
    }
    Tr {
        id: trRecipeActivationFailedProfile
        key: "recipes.activationFailed.missingProfile"
        fallback: "Its profile \"%1\" isn't installed. Edit the recipe and pick another profile, or import that one again."
        visible: false
    }
    Tr {
        id: trRecipeActivationFailedOther
        key: "recipes.activationFailed.other"
        fallback: "The recipe could not be loaded."
        visible: false
    }
    Tr {
        id: trRecipeActivationFailedOk
        key: "common.button.ok"
        fallback: "OK"
        visible: false
    }
    DecenzaDialog {
        id: recipeActivationFailedDialog
        logName: "Recipe activation failed"
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        padding: Theme.dialogPadding
        onClosed: root.showNextPendingPopup()

        property string missingProfileTitle: ""
        readonly property string bodyText:
            missingProfileTitle !== ""
            ? trRecipeActivationFailedProfile.text.arg(missingProfileTitle)
            : trRecipeActivationFailedOther.text

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.warningColor
        }

        onOpened: {
            recipeActivationFailedOkButton.forceActiveFocus()
            if (AccessibilityManager.enabled)
                AccessibilityManager.announce(
                    trRecipeActivationFailedTitle.text + ". "
                    + recipeActivationFailedDialog.bodyText, true)
        }

        contentItem: Column {
            spacing: Theme.spacingLarge

            Text {
                text: trRecipeActivationFailedTitle.text
                font: Theme.subtitleFont
                color: Theme.warningColor
                width: parent.width
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                Accessible.ignored: true  // announced in onOpened
            }

            Text {
                text: recipeActivationFailedDialog.bodyText
                font: Theme.bodyFont
                color: Theme.textColor
                width: parent.width
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                Accessible.ignored: true
            }

            AccessibleButton {
                id: recipeActivationFailedOkButton
                text: trRecipeActivationFailedOk.text
                accessibleName: trCommonDismissDialog.text
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: recipeActivationFailedDialog.close()
            }
        }
    }
    Connections {
        target: MainController
        function onRecipeActivationFailed(recipeId, recipeName, missingProfileTitle) {
            // Not queued for after the screensaver: it reports one attempt, and minutes
            // later it would be noise. With the screensaver up the caller is remote (MCP
            // or web), which reports the failure in its own response.
            if (root.screensaverActive)
                return
            if (root.anyModalDialogVisible()) {
                root.queuePopup("recipeActivationFailed",
                                {missingProfileTitle: missingProfileTitle})
                return
            }
            recipeActivationFailedDialog.missingProfileTitle = missingProfileTitle
            if (!recipeActivationFailedDialog.visible)
                recipeActivationFailedDialog.open()
        }
    }

    // A DE1 that reports no serial number, in an account with several DE1s: which
    // one its shots are filed under. DecentAccount asks once per app run and sign-in.
    DecentMachineChooser {
        id: decentMachineDialog
        logName: "Decent account machine"
        onSerialChosen: function(serial) { ShotUploadService.execute("chooseDecentMachine", { serial: serial }) }
        onClosed: root.showNextPendingPopup()
    }
    function openDecentMachineDialog(serials, labels) {
        decentMachineDialog.openWith(serials, labels)
    }
    Connections {
        target: MainController.decentAccount
        function onMachineChoiceNeeded(serials, labels) {
            if (root.screensaverActive || root.anyModalDialogVisible()) {
                root.queuePopup("decentMachine", {serials: serials, labels: labels})
                return
            }
            root.openDecentMachineDialog(serials, labels)
        }
    }

    // Without CAP_NET_ADMIN, BlueZ can't tell a random BLE address from a public one and
    // rejects the DE1 (random static address) with UnknownRemoteDeviceError. OS updates
    // often clear the setcap grant.
    DecenzaDialog {
        id: linuxBleCapabilityDialog
        logName: "Linux Bluetooth capability"
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        closePolicy: Dialog.NoAutoClose
        padding: Theme.dialogPadding

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.errorColor
        }

        Tr { id: trLinuxBleCapTitle; key: "main.dialog.linuxBleCapability.title"; fallback: "Bluetooth permission missing"; visible: false }
        Tr { id: trLinuxBleCapMessage; key: "main.dialog.linuxBleCapability.message"; fallback: "Decenza needs the CAP_NET_ADMIN Linux capability to connect to the DE1 over Bluetooth. Without it, the DE1 is discovered by scans but connections fail with \"Remote device not found\".\n\nThis often happens after a system update clears file capabilities.\n\nRun this command in a terminal, then restart Decenza:"; visible: false }
        Tr { id: trLinuxBleCapCopy; key: "main.dialog.linuxBleCapability.copy"; fallback: "Copy command"; visible: false }
        Tr { id: trLinuxBleCapCommandField; key: "main.dialog.linuxBleCapability.commandField"; fallback: "Setcap command"; visible: false }

        contentItem: Column {
            spacing: Theme.spacingLarge

            Text {
                text: trLinuxBleCapTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Text {
                text: trLinuxBleCapMessage.text
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
                color: Theme.textColor
            }

            Rectangle {
                width: parent.width
                color: Theme.backgroundColor
                radius: Theme.cardRadius / 2
                border.width: 1
                border.color: Theme.primaryContrastColor
                height: cmdText.implicitHeight + 2 * Theme.spacingMedium

                TextEdit {
                    id: cmdText
                    anchors.fill: parent
                    anchors.margins: Theme.spacingMedium
                    text: BLEManager.linuxBleSetcapCommand
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    font.family: Theme.monoFontFamily
                    font.pixelSize: Theme.bodyFont.pixelSize
                    color: Theme.textColor

                    Accessible.role: Accessible.EditableText
                    Accessible.name: trLinuxBleCapCommandField.text
                    Accessible.readOnly: true
                    Accessible.focusable: true
                }
            }

            Row {
                spacing: Theme.spacingMedium
                anchors.horizontalCenter: parent.horizontalCenter

                AccessibleButton {
                    text: trLinuxBleCapCopy.text
                    accessibleName: trLinuxBleCapCopy.text
                    onClicked: {
                        cmdText.selectAll()
                        cmdText.copy()
                        cmdText.deselect()
                    }
                }

                AccessibleButton {
                    text: trCommonOk.text
                    accessibleName: trCommonDismissDialog.text
                    onClicked: linuxBleCapabilityDialog.close()
                }
            }
        }
    }

    // UnknownRemoteDeviceError while CAP_NET_ADMIN is effective almost always means stale
    // BlueZ state (cached address type, expired pairing) after an OS upgrade.
    Connections {
        target: BLEManager
        function onLinuxBlueZCacheHintNeeded() {
            if (BLEManager.disabled) return
            if (BLEManager.linuxBleCapabilityMissing) return  // setcap dialog takes precedence
            Qt.callLater(function() { linuxBleBluezCacheDialog.open() })
        }
    }

    DecenzaDialog {
        id: linuxBleBluezCacheDialog
        logName: "Linux BlueZ cache"
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        closePolicy: Dialog.NoAutoClose
        padding: Theme.dialogPadding

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.errorColor
        }

        Tr { id: trBluezCacheTitle; key: "main.dialog.linuxBleBluezCache.title"; fallback: "Can't connect to DE1 — try clearing the Bluetooth cache"; visible: false }
        Tr { id: trBluezCacheMessage; key: "main.dialog.linuxBleBluezCache.message"; fallback: "The DE1 was discovered but the Bluetooth stack rejected the connection (\"Remote device not found\"). This usually means BlueZ cached stale pairing or address information after an OS update.\n\nIn a terminal, remove the cached entry and restart the Bluetooth service, then power-cycle the DE1 and try again:"; visible: false }
        Tr { id: trBluezCacheCopy; key: "main.dialog.linuxBleBluezCache.copy"; fallback: "Copy commands"; visible: false }
        Tr { id: trBluezCacheCommandField; key: "main.dialog.linuxBleBluezCache.commandField"; fallback: "BlueZ recovery commands"; visible: false }

        contentItem: Column {
            spacing: Theme.spacingLarge

            Text {
                text: trBluezCacheTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
                wrapMode: Text.Wrap
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
            }

            Text {
                text: trBluezCacheMessage.text
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
                color: Theme.textColor
            }

            Rectangle {
                width: parent.width
                color: Theme.backgroundColor
                radius: Theme.cardRadius / 2
                border.width: 1
                border.color: Theme.primaryContrastColor
                height: bluezCmdText.implicitHeight + 2 * Theme.spacingMedium

                TextEdit {
                    id: bluezCmdText
                    anchors.fill: parent
                    anchors.margins: Theme.spacingMedium
                    text: "MAC=$(bluetoothctl devices | awk '/DE1/ {print $2; exit}')\nbluetoothctl remove \"$MAC\"\nsudo systemctl restart bluetooth"
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    font.family: Theme.monoFontFamily
                    font.pixelSize: Theme.bodyFont.pixelSize
                    color: Theme.textColor

                    Accessible.role: Accessible.EditableText
                    Accessible.name: trBluezCacheCommandField.text
                    Accessible.readOnly: true
                    Accessible.focusable: true
                }
            }

            Row {
                spacing: Theme.spacingMedium
                anchors.horizontalCenter: parent.horizontalCenter

                AccessibleButton {
                    text: trBluezCacheCopy.text
                    accessibleName: trBluezCacheCopy.text
                    onClicked: {
                        bluezCmdText.selectAll()
                        bluezCmdText.copy()
                        bluezCmdText.deselect()
                    }
                }

                AccessibleButton {
                    text: trCommonOk.text
                    accessibleName: trCommonDismissDialog.text
                    onClicked: linuxBleBluezCacheDialog.close()
                }
            }
        }
    }

    DecenzaDialog {
        id: firstRunDialog
        logName: "First run"
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        closePolicy: Dialog.NoAutoClose
        padding: Theme.dialogPadding

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }

        Tr { id: trWelcomeTitle; key: "main.dialog.welcome.title"; fallback: "Welcome to Decenza"; visible: false }

        contentItem: Column {
            spacing: Theme.spacingLarge

            Text {
                text: trWelcomeTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Tr {
                key: "main.dialog.welcome.message"
                fallback: "Before we begin:\n\n• Turn on your DE1 by holding the middle stop button for a few seconds\n• Power on your Bluetooth scale\n\nThe app will search for your DE1 espresso machine and compatible scales."
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
            }

            AccessibleButton {
                Tr { id: trContinue; key: "common.button.continue"; fallback: "Continue"; visible: false }
                Tr { id: trContinueToApp; key: "main.accessibility.continueToApp"; fallback: "Continue to app"; visible: false }
                text: trContinue.text
                accessibleName: trContinueToApp.text
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: {
                    Settings.setValue("firstRunComplete", true)
                    firstRunDialog.close()
                    root.checkStorageSetup()
                    root.maybeShowLinuxBleCapabilityDialog()
                }
            }
        }
    }

    // Android 11+: requests MANAGE_EXTERNAL_STORAGE
    DecenzaDialog {
        id: storageSetupDialog
        logName: "Storage setup"
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        closePolicy: Dialog.NoAutoClose
        padding: Theme.dialogPadding

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }

        Tr { id: trStorageTitle; key: "main.dialog.storage.title"; fallback: "Save profiles to Documents?"; visible: false }

        contentItem: Column {
            spacing: Theme.spacingLarge

            Text {
                text: trStorageTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Tr {
                key: "main.dialog.storage.message"
                fallback: "Allow Decenza to save profiles to Documents/Decenza so they survive if you reinstall the app."
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
            }

            Tr {
                key: "main.dialog.storage.warning"
                fallback: "If you skip this, profiles may be lost on reinstall (updates should be fine)."
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.labelFont
                color: Theme.warningColor
            }

            Row {
                spacing: Theme.spacingLarge
                anchors.horizontalCenter: parent.horizontalCenter

                AccessibleButton {
                    Tr { id: trSkip; key: "common.button.skip"; fallback: "Skip"; visible: false }
                    Tr { id: trSkipStorage; key: "main.accessibility.skipStorageSetup"; fallback: "Skip storage setup"; visible: false }
                    text: trSkip.text
                    accessibleName: trSkipStorage.text
                    onClicked: {
                        ProfileStorage.skipSetup()
                        storageSetupDialog.close()
                        root.startBluetoothScan()
                        root.maybeShowAutoRelaunchPrompt()
                    }
                }

                AccessibleButton {
                    Tr { id: trAllow; key: "common.button.allow"; fallback: "Allow"; visible: false }
                    Tr { id: trAllowStorage; key: "main.accessibility.allowStorageAccess"; fallback: "Allow storage access"; visible: false }
                    text: trAllow.text
                    accessibleName: trAllowStorage.text
                    onClicked: {
                        ProfileStorage.selectFolder()
                        // Stays open; closes when the app resumes with permission granted
                    }
                }
            }
        }
    }

    // Re-check permissions when the user returns from Android Settings
    Connections {
        target: Qt.application
        function onStateChanged(state) {
            if (state !== Qt.ApplicationActive) return
            if (storageSetupDialog.opened) {
                ProfileStorage.checkPermissionAndNotify()
            }
            if (MainController.updateChecker.autoRelaunchSupported) {
                // SAW may have just been granted or revoked
                MainController.updateChecker.refreshAutoRelaunchPermission()
            }
        }
    }

    // One-time post-update prompt: SAW wasn't granted, so BAL blocked the auto-relaunch.
    // Dismissed permanently after either button.
    DecenzaDialog {
        id: autoRelaunchPromptDialog
        logName: "Auto relaunch prompt"
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        closePolicy: Dialog.NoAutoClose
        padding: Theme.dialogPadding

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }

        Tr { id: trAutoRelaunchTitle; key: "main.dialog.autorelaunch.title"; fallback: "Reopen Decenza automatically after updates?"; visible: false }
        Tr { id: trAutoRelaunchMessage; key: "main.dialog.autorelaunch.message"; fallback: "Decenza was updated, but Android didn’t bring the app back to the foreground. Grant the \"Display over other apps\" permission (Samsung calls this \"Appear on top\") and future updates will reopen Decenza automatically."; visible: false }

        onOpened: {
            // Safe default. Not in Component.onCompleted, which fires before the
            // dialog opens (ACCESSIBILITY.md Rule 3).
            autoRelaunchNotNowButton.forceActiveFocus()
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(
                    trAutoRelaunchTitle.text + ". " + trAutoRelaunchMessage.text, true)
            }
        }

        contentItem: Column {
            spacing: Theme.spacingLarge

            Text {
                text: trAutoRelaunchTitle.text
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
                wrapMode: Text.Wrap
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
            }

            Text {
                text: trAutoRelaunchMessage.text
                wrapMode: Text.Wrap
                width: parent.width
                font: Theme.bodyFont
                color: Theme.textColor
            }

            Row {
                spacing: Theme.spacingLarge
                anchors.horizontalCenter: parent.horizontalCenter

                AccessibleButton {
                    id: autoRelaunchNotNowButton
                    Tr { id: trAutoRelaunchNotNow; key: "common.button.notnow"; fallback: "Not now"; visible: false }
                    Tr { id: trAutoRelaunchDismiss; key: "main.accessibility.dismissAutoRelaunch"; fallback: "Dismiss auto-reopen prompt"; visible: false }
                    text: trAutoRelaunchNotNow.text
                    accessibleName: trAutoRelaunchDismiss.text
                    onClicked: {
                        MainController.updateChecker.dismissAutoRelaunchPrompt()
                        autoRelaunchPromptDialog.close()
                    }
                }

                AccessibleButton {
                    Tr { id: trAutoRelaunchOpen; key: "main.dialog.autorelaunch.openSettings"; fallback: "Open Settings"; visible: false }
                    Tr { id: trAutoRelaunchOpenA11y; key: "main.accessibility.openAndroidSettings"; fallback: "Open Android Settings"; visible: false }
                    text: trAutoRelaunchOpen.text
                    accessibleName: trAutoRelaunchOpenA11y.text
                    primary: true
                    onClicked: {
                        MainController.updateChecker.dismissAutoRelaunchPrompt()
                        MainController.updateChecker.requestAutoRelaunchPermission()
                        autoRelaunchPromptDialog.close()
                    }
                }
            }
        }
    }

    // Steam entered with "Heater off" selected (see the DE1 Steam handler above)
    Tr {
        id: trSteamHeaterOffSteaming
        key: "steam.toast.heaterOffSteaming"
        fallback: "Heater off is selected — steaming with the last used pitcher settings"
        visible: false
    }
    StatusToast { id: steamHeaterOffToast }

    // Auto flow calibration changed the multiplier. The DE1 servos its CALIBRATED flow,
    // so this shifts shot times at the same grind. A toast, not a dialog: it is a
    // correction working as designed.
    Tr {
        id: trFlowCalUpdated
        key: "calibration.toast.flowCalUpdated"
        fallback: "Flow calibration for %1 updated: %2 → %3"
        visible: false
    }
    StatusToast { id: flowCalUpdatedToast }
    Connections {
        target: MainController
        function onFlowCalibrationAutoUpdated(profileTitle, oldValue, newValue) {
            flowCalUpdatedToast.show(trFlowCalUpdated.text
                .replace("%1", profileTitle)
                .replace("%2", oldValue.toFixed(3))
                .replace("%3", newValue.toFixed(3)))
            if (AccessibilityManager.enabled)
                AccessibilityManager.announce(flowCalUpdatedToast.message)
        }
    }

    // recipe-bag-lifecycle: automatic recipe moves (roll-on-finish, wake-on-restock)
    // have no dialog or setting, only this toast.
    Connections {
        target: MainController.recipeStorage
        function onRecipesRelinked(movedRecipeIds, targetBagId, targetBagName) {
            // A bag with no roaster/coffee text would leave a dangling "moved to "
            var bagName = targetBagName !== "" ? targetBagName : trRecipesRelinkBagFallback.text
            var relinkMessage = movedRecipeIds.length === 1
                ? trRecipesRelinkOne.text.arg(bagName)
                : trRecipesRelinkMany.text.arg(movedRecipeIds.length).arg(bagName)
            recipesRelinkToast.show(relinkMessage)
            if (AccessibilityManager.enabled)
                AccessibilityManager.announce(relinkMessage)
        }
    }
    Tr {
        id: trRecipesRelinkOne
        key: "main.toast.recipeRelinkedOne"
        fallback: "1 recipe moved to %1"
        visible: false
    }
    Tr {
        id: trRecipesRelinkMany
        key: "main.toast.recipeRelinkedMany"
        fallback: "%1 recipes moved to %2"
        visible: false
    }
    Tr {
        id: trRecipesRelinkBagFallback
        key: "main.toast.recipeRelinkedBagFallback"
        fallback: "another bag"
        visible: false
    }
    StatusToast { id: recipesRelinkToast }

    function maybeShowAutoRelaunchPrompt() {
        if (!MainController.updateChecker.shouldShowAutoRelaunchPrompt) return
        // Don't stack on the crash report or storage setup dialog; each calls
        // maybeShowAutoRelaunchPrompt() when it closes.
        if (CrashReporter.previousCrashLog && CrashReporter.previousCrashLog.length > 0) return
        if (storageSetupDialog.opened) return
        autoRelaunchPromptDialog.open()
    }

    Connections {
        target: ProfileStorage
        function onFolderSelected(success) {
            if (storageSetupDialog.opened) {
                storageSetupDialog.close()
                root.checkFirstRunRestore()
                root.maybeShowAutoRelaunchPrompt()
            }
        }
    }

    // needsSetup is only ever true on Android
    function checkStorageSetup() {
        if (ProfileStorage.needsSetup) {
            storageSetupDialog.open()
        } else {
            checkFirstRunRestore()
        }
    }

    // Database empty but backups exist (e.g. after reinstall)?
    function checkFirstRunRestore() {
        if (MainController.backupManager) {
            MainController.backupManager.checkFirstRunRestore();
        } else {
            startBluetoothScan();
        }
    }

    Connections {
        target: MainController.backupManager
        function onFirstRunRestoreResult(shouldOffer) {
            if (shouldOffer) {
                emptyDatabaseDialog.open();
            } else {
                root.startBluetoothScan();
            }
        }
    }

    function startBluetoothScan() {
        // Direct connects also start scanning
        if (BLEManager.hasSavedDE1) {
            BLEManager.tryDirectConnectToDE1()
        }

        if (Settings.primaryScaleAddress !== "") {
            BLEManager.tryDirectConnectToScale()
        } else {
            // Scan so the user can pair a scale
            BLEManager.scanForDevices()
        }
        // Always scan after a delay (startScan is safe to call repeatedly)
        scanDelayTimer.start()
    }

    Timer {
        id: scanDelayTimer
        interval: 1000  // gives direct connect a head start
        onTriggered: BLEManager.startScan()
    }

    property int previousPhase: MachineState.Phase.Disconnected

    // Phase-driven navigation
    Connections {
        target: MachineState

        function onPhaseChanged() {
            let phase = MachineState.phase
            let currentPage = pageStack.currentItem ? pageStack.currentItem.objectName : ""
            const wasHotWater = root.previousPhase === MachineState.Phase.HotWater
            let wasIdle = (root.previousPhase === MachineState.Phase.Idle ||
                          root.previousPhase === MachineState.Phase.Ready ||
                          root.previousPhase === MachineState.Phase.Heating)

            // startupGracePeriod resets on disconnect so reconnections are protected too
            if (phase === MachineState.Phase.Disconnected) {
                root.startupGracePeriod = true
                // An operation page cannot run without the machine (#575)
                if (OperationNavigationPolicy.isOperationPage(currentPage)) {
                    WebDebugLogger.debug("App", "main", ["Disconnected while on operation page (" + currentPage + ") - leaving it"].map(String).join(" "))
                    if (!pageStack.busy) {
                        navigation.leaveOperationPage()
                    } else {
                        root.pendingDisconnectNavigation = true
                    }
                }
            } else {
                // Machine is back: don't navigate away from the page the user is on now
                if (root.pendingDisconnectNavigation) root.pendingDisconnectNavigation = false
                if (root.startupGracePeriod &&
                       phase !== MachineState.Phase.Sleep) {
                    root.startupGracePeriod = false
                }
            }

            // Apply settings when entering operations (to handle GHC-initiated starts)
            if (phase === MachineState.Phase.Steaming && wasIdle) {
                // Nothing: the DE1 Steam-state handler above already called
                // startSteamHeating, and Steam always precedes Steaming.
            } else if (phase === MachineState.Phase.HotWater && wasIdle) {
                MainController.applyHotWaterSettings()
                WebDebugLogger.debug("DE1", "main", ["Applied hot water settings on phase change"].map(String).join(" "))
            } else if (phase === MachineState.Phase.Flushing && wasIdle) {
                MainController.applyFlushSettings()
                WebDebugLogger.debug("DE1", "main", ["Applied flush settings on phase change"].map(String).join(" "))
            }

            root.previousPhase = phase

            // A new operation also resets a completion suspension: a post-session dialog
            // may have hidden the overlay before the phase delivered its completion.
            if (phase === MachineState.Phase.Flushing ||
                phase === MachineState.Phase.Steaming ||
                phase === MachineState.Phase.HotWater ||
                phase === MachineState.Phase.EspressoPreheating ||
                phase === MachineState.Phase.Preinfusion ||
                phase === MachineState.Phase.Pouring) {
                if (root.completionPending) {
                    WebDebugLogger.debug("App", "main", ["Cancelling pending completion - new operation started (phase=" + phase + ")"].map(String).join(" "))
                }
                completionOverlay.cancel()
            }

            if (AppShell.scaleDialogDeferred) {
                if (phase === MachineState.Phase.Idle ||
                    phase === MachineState.Phase.Ready ||
                    phase === MachineState.Phase.EspressoPreheating ||
                    phase === MachineState.Phase.Steaming ||
                    phase === MachineState.Phase.HotWater ||
                    phase === MachineState.Phase.Flushing) {
                    AppShell.scaleDialogDeferred = false
                    // A real scale connected during warmup: discard queued scale popups
                    // (FlowScale is always "connected", so it must not suppress them)
                    if (ScaleDevice.realScaleConnected) {
                        root.removeQueuedScalePopups()
                    } else if (Settings.primaryScaleAddress !== "") {
                        root.showNextPendingPopup()
                    }
                } else if (phase === MachineState.Phase.Sleep) {
                    AppShell.scaleDialogDeferred = false
                }
            }

            const operationPage = OperationNavigationPolicy.machineOperationPage(
                phase, MachineState.Phase, AppShell.drinkInCupView)
            if (operationPage !== "") {
                if (!pageStack.busy) navigation.showMachineOperation(phase)
            } else if (phase === MachineState.Phase.Sleep) {
                // e.g. a GHC stop-button hold. startupGracePeriod skips the Sleep an initial
                // connect reports before the wake command takes effect.
                if (root.wakePending) {
                    // Woken before the machine got there: this is the sleep request finishing,
                    // and the wake already queued behind it brings it back to Idle.
                    WebDebugLogger.debug("Screensaver", "main", ["Machine entered Sleep after the screensaver was woken - not showing it"].map(String).join(" "))
                } else if (!root.screensaverActive && !root.startupGracePeriod && !root.shuttingDown) {
                    WebDebugLogger.debug("Screensaver", "main", ["Machine entered Sleep - showing screensaver"].map(String).join(" "))
                    // Scale LCD disable is handled by C++ phaseChanged handler in main.cpp
                    root.goToScreensaver()
                }
            } else if (phase === MachineState.Phase.Idle || phase === MachineState.Phase.Ready) {
                root.wakePending = false
                // No pageStack.busy check: completion must be handled, except when the
                // user explicitly exited a flush.
                WebDebugLogger.debug("App", "main", ["Phase Idle/Ready: currentPage=" + currentPage + " completionOverlay.opacity=" + completionOverlay.opacity].map(String).join(" "))

                if (currentPage === "steamPage") {
                    root.showCompletion(trSteamComplete.text, "steam")
                } else if (currentPage === "hotWaterPage"
                           || (currentPage === "espressoPage" && wasHotWater)) {
                    // A long black's water may have run on the espresso page (cup
                    // view). An americano's water ends its drink, and the shot's
                    // review takes the page instead.
                    if (!espressoCompletion.heldForDrink)
                        root.showCompletion(trHotWaterComplete.text, "hotwater")
                } else if (currentPage === "flushPage") {
                    if (AppShell.userExitedFlush) {
                        WebDebugLogger.debug("DE1", "main", ["Phase Idle/Ready: flush exited by user, skipping completion overlay"].map(String).join(" "))
                    } else {
                        root.showCompletion(trFlushComplete.text, "flush")
                    }
                }

                // Always cleared: the back handler usually changes the page before this
                // async signal arrives, and a stranded flag would suppress a later completion.
                AppShell.userExitedFlush = false
            }
        }
    }

    // Application exit belongs to the native window/device lifecycle.
    Connections {
        target: AppShell
        function onImmediateQuitRequested() { Qt.quit() }
        function onScreensaverInhibitedChanged() {
            if (AppShell.screensaverInhibited)
                ScreensaverManager.screensaverActive = false
        }
        function onQuitRequested() {
            if (MainController.firmwareUpdater && MainController.firmwareUpdater.isFlashing)
                firmwareFlashExitDialog.open()
            else
                quitConfirmDialog.open()
        }
    }

    property bool screensaverActive: false

    Connections {
        target: ScreensaverManager
        function onScreensaverActiveChanged() {
            if (ScreensaverManager.screensaverActive && !root.screensaverActive)
                root.goToScreensaver()
            else if (!ScreensaverManager.screensaverActive && root.screensaverActive)
                root.goToIdleFromScreensaver()
        }
    }

    function goToScreensaver() {
        if (AppShell.screensaverInhibited) {
            ScreensaverManager.screensaverActive = false
            return
        }
        // Already showing (the P shortcut is unguarded): replacing the page would only
        // restart the video. A flag left clear under a showing page let auto-sleep
        // re-sleep the machine every minute (four hours in one log).
        if (pageStack.currentItem && pageStack.currentItem.objectName === "screensaverPage") {
            if (!screensaverActive) {
                WebDebugLogger.warn("Screensaver", "main", "Screensaver showing with its flag clear - raising it")
                raiseScreensaverFlag()
            }
            return
        }
        WebDebugLogger.debug("Screensaver", "main", ["goToScreensaver called, type:", ScreensaverManager.screensaverType].map(String).join(" "))
        // A new sleep supersedes an earlier wake the machine has not finished answering.
        root.wakePending = false
        // Before raising the flag: onCurrentItemChanged treats any other page under a
        // raised flag as having left the screensaver.
        navigation.showHome()
        raiseScreensaverFlag()

        // Popups render on the overlay layer above the StackView, so close them against
        // burn-in and re-queue for after wake. screensaverActive is already true, so the
        // onClosed showNextPendingPopup() is a no-op.
        var popups = [
            { dialog: bagGrindNoticeDialog,      id: "bagGrindNotice" },
            { dialog: updateDialog,            id: "update" },
            { dialog: flowScaleDialog,         id: "flowScale" },
            { dialog: scaleDisconnectedDialog, id: "scaleDisconnected" },
            { dialog: refillDialog,            id: "refill" },
            { dialog: standbySwitchDialog,     id: "standbySwitch" },
            { dialog: pistonPurgeDialog,       id: "pistonPurge" },
            { dialog: bleErrorDialog,          id: "bleError" },
            { dialog: chargingMismatchDialog,  id: "chargingMismatch" },
            { dialog: localNetworkDeniedDialog, id: "localNetworkDenied" },
            { dialog: noScaleAbortDialog,      id: null },
            { dialog: globalSupportDialogs.crashReportDialog, id: null },
            { dialog: emptyDatabaseDialog,     id: null },
            { dialog: quitConfirmDialog,       id: null },
        ]
        for (let i = 0; i < popups.length; i++) {
            if (popups[i].dialog.visible) {
                if (popups[i].id) {
                    if (popups[i].id === "bleError") {
                        queuePopup("bleError", {
                            errorMessage: bleErrorDialog.errorMessage,
                            isLocationError: bleErrorDialog.isLocationError,
                            isBluetoothError: bleErrorDialog.isBluetoothError,
                            isRefractometerError: bleErrorDialog.isRefractometerError
                        })
                    } else {
                        queuePopup(popups[i].id)
                    }
                }
                popups[i].dialog.close()
            }
        }

        // All modes, "disabled" included: there ScreensaverPage dims the backlight and
        // shows black. Pushed over home, not replacing the stack, so waking is a pop
        // rather than a rebuild (~190 ms per wake on a Galaxy Tab A9+, #1976). Home's own
        // popups would stay above the screensaver, so they are closed too.
        PopupCloser.closeAllUnder(pageStack.currentItem)
        pageStack.push(navigation.screensaverPage)
        // Seen cleared between the raise above and here (an Oct 2026 log: 20 ms
        // after this function started, before the page finished loading).
        if (!screensaverActive && pageStack.currentItem
                && pageStack.currentItem.objectName === "screensaverPage") {
            WebDebugLogger.warn("Screensaver", "main", "Screensaver flag cleared while it opened - raising it again")
            raiseScreensaverFlag()
        }
    }

    function raiseScreensaverFlag() {
        screensaverActive = true
        // Mirrored to C++ so BLE scan-reconnect loops can pause.
        // See ScreensaverVideoManager::screensaverActive.
        ScreensaverManager.screensaverActive = true
        root.sleepCountdownNormal = 0
    }

    // Resets both screensaver flags, the auto-sleep countdown and queued popups together.
    // Brightness is restored in ScreensaverPage.StackView.onRemoved. `reason` names the
    // route out, for the log.
    function leaveScreensaverState(reason) {
        screensaverActive = false
        ScreensaverManager.screensaverActive = false
        root.sleepCountdownNormal = root.autoSleepMinutes
        root.stayAwakeSuppressionLogged = false
        WebDebugLogger.debug("Screensaver", "main", "Waking from screensaver (" + reason + "): normal countdown="
                    + root.sleepCountdownNormal + " pendingPopups=" + pendingPopups.length)
        if (pendingPopups.length > 0) {
            Qt.callLater(root.showNextPendingPopup)
        }
    }

    // Set when the screensaver is woken, cleared when the machine reports Idle or a new
    // sleep is requested. See the Sleep phase handler.
    property bool wakePending: false

    function goToIdleFromScreensaver() {
        root.wakePending = true
        AppShell.scaleDialogDeferred = true
        leaveScreensaverState("wake requested")
        navigation.showHome()
    }

    // Touch capture to reset the sleep countdown (doesn't block input)
    MouseArea {
        anchors.fill: parent
        z: 1000
        propagateComposedEvents: true
        onPressed: function(mouse) {
            if (root.autoSleepMinutes > 0 && !root.screensaverActive) {
                let prev = root.sleepCountdownNormal
                root.sleepCountdownNormal = root.autoSleepMinutes
                root.stayAwakeSuppressionLogged = false
                if (prev <= 5) WebDebugLogger.debug("AutoSleep", "main", ["Reset by touch: " + prev + " -> " + root.sleepCountdownNormal].map(String).join(" "))
            }
            // So reading on the Idle page doesn't silently swap the active profile
            root.autoLoadResetCountdown()
            mouse.accepted = false
        }
        onReleased: function(mouse) { mouse.accepted = false }
        onClicked: function(mouse) { mouse.accepted = false }
    }

    // Simulation mode. Inert without a simulator compiled in, which would strand the
    // user in a mode with no engine and no Settings card to switch it off.
    Shortcut {
        sequence: "Ctrl+D"
        enabled: Settings.app.simulatorAvailable
        onActivated: {
            var newState = !DE1Device.simulationMode
            WebDebugLogger.debug("App", "main", ["Toggling simulation mode:", newState ? "ON" : "OFF"].map(String).join(" "))
            DE1Device.simulationMode = newState
            if (ScaleDevice) {
                ScaleDevice.simulationMode = newState
            }
        }
    }

    // Keyboard shortcuts for machine control (like original DE1 app)
    Shortcut {
        sequence: "E"
        onActivated: {
            if (MachineState.isReady && MachineControlService.appCanStart) {
                WebDebugLogger.info("Keyboard", "main", ["Starting espresso via 'E' key"].map(String).join(" "))
                DE1Device.startEspresso()
            } else {
                WebDebugLogger.info("Keyboard", "main", ["Cannot start espresso - machine not ready or GHC active, phase:", MachineState.phase].map(String).join(" "))
            }
        }
    }

    Shortcut {
        sequence: "S"
        onActivated: {
            if (MachineState.isReady && MachineControlService.appCanStart) {
                WebDebugLogger.info("Keyboard", "main", ["Starting steam via 'S' key"].map(String).join(" "))
                DE1Device.startSteam()
            } else {
                WebDebugLogger.info("Keyboard", "main", ["Cannot start steam - machine not ready or GHC active, phase:", MachineState.phase].map(String).join(" "))
            }
        }
    }

    Shortcut {
        sequence: "W"
        onActivated: {
            if (MachineState.isReady && MachineControlService.appCanStart) {
                WebDebugLogger.info("Keyboard", "main", ["Starting hot water via 'W' key"].map(String).join(" "))
                DE1Device.startHotWater()
            } else {
                WebDebugLogger.info("Keyboard", "main", ["Cannot start hot water - machine not ready or GHC active, phase:", MachineState.phase].map(String).join(" "))
            }
        }
    }

    Shortcut {
        sequence: "F"
        onActivated: {
            if (MachineState.isReady && MachineControlService.appCanStart) {
                WebDebugLogger.info("Keyboard", "main", ["Starting flush via 'F' key"].map(String).join(" "))
                DE1Device.startFlush()
            } else {
                WebDebugLogger.info("Keyboard", "main", ["Cannot start flush - machine not ready or GHC active, phase:", MachineState.phase].map(String).join(" "))
            }
        }
    }

    // Space = Stop: stays on a procedure's page and leaves an operation page, as their Stop
    // does, else goes home. The window-level shortcut takes the key before any page's own Keys handler.
    Shortcut {
        sequence: "Space"
        onActivated: {
            WebDebugLogger.info("Keyboard", "main", ["Stop/Idle via Space key, phase:", MachineState.phase].map(String).join(" "))
            DE1Device.stopOperation()
            if (pageStack.currentItem as ProcedurePage) return
            if (OperationNavigationPolicy.isOperationPage(
                        pageStack.currentItem ? pageStack.currentItem.objectName : ""))
                navigation.leaveOperationPage()
            else
                navigation.goToIdle()
        }
    }

    Shortcut {
        sequence: "P"
        onActivated: {
            WebDebugLogger.info("Keyboard", "main", ["Going to sleep via 'P' key"].map(String).join(" "))
            if (ScaleDevice && ScaleDevice.connected) {
                ScaleDevice.disableLcd()
            }
            DE1Device.goToSleep()
            root.goToScreensaver()
        }
    }

    // 2-finger swipe detection for back gesture (accessibility)
    MultiPointTouchArea {
        anchors.fill: parent
        z: -1  // Behind all controls
        minimumTouchPoints: 2
        maximumTouchPoints: 2
        enabled: typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled

        property var startPoints: []

        onPressed: function(touchPoints) {
            if (touchPoints.length === 2) {
                startPoints = [{x: touchPoints[0].x, y: touchPoints[0].y},
                               {x: touchPoints[1].x, y: touchPoints[1].y}]
            }
        }

        onReleased: function(touchPoints) {
            if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled &&
                startPoints.length === 2 && touchPoints.length === 2) {
                let deltaX1 = touchPoints[0].x - startPoints[0].x
                let deltaX2 = touchPoints[1].x - startPoints[1].x
                let avgDeltaX = (deltaX1 + deltaX2) / 2

                if (avgDeltaX < -100) {
                    AccessibilityManager.announce(trAnnounceGoingBack.text)
                    // At depth 1 goBack() would do nothing after the announcement said it went back
                    if (pageStack.depth > 1)
                        navigation.goBack()
                    else
                        navigation.goToIdle()
                }
            }
            startPoints = []
        }
    }

    // ============ ACCESSIBILITY: Frame Change Ticks ============
    Connections {
        target: MainController
        enabled: AccessibilityManager.enabled

        function onFrameChanged(frameIndex, frameName, transitionReason) {
            AccessibilityManager.playTick()
        }
    }

    // Auto-wake: Exit screensaver when scheduled wake time is reached
    Connections {
        target: MainController

        function onAutoWakeTriggered() {
            WebDebugLogger.info("AutoSleep", "main", ["Auto-wake triggered"].map(String).join(" "))
            if (root.screensaverActive) {
                root.goToIdleFromScreensaver()
            }
        }

        function onShotDiscarded(durationSec, finalWeightG) {
            // The aborted-shot classifier dropped the shot; it is gone for good
            discardedShotToast.show(trDiscardedShotToast.text)
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trDiscardedShotToast.text, true)
            }
        }
    }

    // ============ PROFILE UPLOAD RETRY TOAST ============
    // While ProfileManager retries a failed profile upload, until the
    // communication-failure dialog takes over
    Tr { id: trReconnectingToast; key: "main.toast.reconnecting"; fallback: "Reconnecting…"; visible: false }
    Tr { id: trShotStoppedReloading; key: "main.toast.shotStoppedReloading"; fallback: "Shot stopped while profile reloads…"; visible: false }

    // Latched when ProfileManager aborts a shot during the retry window, so the toast
    // says why the shot stopped
    property bool shotStoppedForProfileRetry: false

    StatusToast {
        id: reconnectingToast
        message: root.shotStoppedForProfileRetry
                 ? trShotStoppedReloading.text
                 : trReconnectingToast.text
        opacity: (ProfileManager.profileUploadRetrying
                  && !ProfileManager.de1CommunicationFailure) ? 1 : 0
    }

    Connections {
        target: ProfileManager
        function onProfileUploadRetryingChanged() {
            if (ProfileManager.profileUploadRetrying) {
                if (AccessibilityManager.enabled) {
                    AccessibilityManager.announce(reconnectingToast.message)
                }
            } else {
                root.shotStoppedForProfileRetry = false
            }
        }
        function onShotAbortedProfileUploadRetrying() {
            root.shotStoppedForProfileRetry = true
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(trShotStoppedReloading.text, true)
            }
        }
    }

    // ============ SHOT EXPORT BULK COMPLETION TOAST ============
    // After the initial "export all shots" pass that enabling exportShotsToFile
    // triggers. Silent until done, so the toggle behaves like a plain preference.

    StatusToast { id: shotExportToast }

    // ============ BAG PUSH REJECTED TOAST ============
    // A bag edit's Visualizer sync failed validation (HTTP 422, e.g. a rename colliding
    // with an existing roaster+name+roast_date). Not retried; the local edit stays
    // (add-bag-detail-editing).
    Tr { id: trBagPushRejected; key: "main.toast.bagPushRejected"; fallback: "Visualizer did not accept the update for %1: %2"; visible: false }

    Connections {
        target: MainController.visualizer

        function onBagPushRejected(localBagId, bagName, message) {
            // Name the bag: a 422 can arrive from the retry drain long after
            // the edit, when a bare "the bag update" identifies nothing.
            bagPushToast.show(trBagPushRejected.text.arg(bagName).arg(message))
            if (AccessibilityManager.enabled) {
                // Assertive: this is the only trace that the local and remote
                // bags have permanently diverged.
                AccessibilityManager.announce(bagPushToast.message, true)
            }
        }
    }

    StatusToast { id: bagPushToast; durationMs: 5000 }

    // ============ DISCARDED ABORTED SHOT TOAST ============
    // A shot that did not start (rule in src/controllers/abortedshotclassifier.h);
    // intentionally not recorded.
    Tr { id: trDiscardedShotToast; key: "main.toast.shotDiscarded"; fallback: "Shot did not start — not recorded"; visible: false }

    StatusToast { id: discardedShotToast }

    // ============ AUTO-LOAD STALE TOAST ============
    // The pinned profile or recipe (recipe-auto-load) no longer resolves; the setting
    // is already cleared. One toast, its `message` set per trigger.
    Tr { id: trAutoLoadStaleToast; key: "profileselector.toast.auto_load_stale"; fallback: "Auto-load profile is no longer available"; visible: false }
    Tr { id: trAutoLoadRecipeStaleToast; key: "recipes.toast.auto_load_stale"; fallback: "Auto-load recipe is no longer available"; visible: false }

    StatusToast { id: autoLoadStaleToast }

    StatusToast { id: homeActionError; error: true; durationMs: 5000 }
    Connections {
        target: HomePresetActions
        function onFailed(message) { homeActionError.show(message) }
    }

    // Every ShotHistoryStorage and CoffeeBagStorage error, so a failed save is never silent
    StatusToast { id: storageErrorToast; error: true; durationMs: 5000 }
    function showStorageError(message) {
        storageErrorToast.show(message)
        if (AccessibilityManager.enabled)
            AccessibilityManager.announce(message, true)
    }

    Connections {
        target: MainController.shotHistory
        function onErrorOccurred(message) {
            // An advisor metadata write emits this ("please try again") and THEN
            // shotMetadataCaptureFailed. Both announce assertively, and "try again"
            // cannot fix a shot that does not exist, so the advisor handler below owns it.
            if (MainController.aiManager && MainController.aiManager.hasPendingShotMetadataWrite())
                return
            root.showStorageError(message)
        }
    }

    Connections {
        target: MainController.bagStorage
        function onErrorOccurred(message) {
            root.showStorageError(message)
        }
    }

    // The advisor's metadata writes. The usual cause is a turn naming a shot not on this
    // device, which retrying cannot fix, so say what was lost.
    Tr {
        id: trAdvisorMetadataLost
        key: "ai.error.shotMetadataNotSaved"
        fallback: "What you told the advisor wasn't saved to that shot"
        visible: false
    }
    Connections {
        target: MainController.aiManager
        function onShotMetadataCaptureFailed(shotId) {
            root.showStorageError(trAdvisorMetadataLost.text)
        }
    }

    Connections {
        target: ShotHistoryExporter
        function onBulkExportFinished(written, skipped, failed) {
            // The common case: a warm startup with every file already current
            if (written === 0 && failed === 0) {
                return
            }
            if (failed > 0) {
                shotExportToast.show(TranslationManager.translate(
                    "main.toast.exportShotsPartial",
                    "Exported %1 shots; %2 failed").arg(written).arg(failed))
            } else {
                shotExportToast.show(TranslationManager.translate(
                    "main.toast.exportShotsDone",
                    "Exported %1 shots").arg(written))
            }
            if (AccessibilityManager.enabled) {
                AccessibilityManager.announce(shotExportToast.message)
            }
        }
    }

    // ============ ACCESSIBILITY: Machine State Announcements ============
    Tr { id: trAnnounceDisconnected; key: "main.accessibility.machineDisconnected"; fallback: "Machine disconnected"; visible: false }
    Tr { id: trAnnounceSleeping; key: "main.accessibility.machineSleeping"; fallback: "Machine sleeping"; visible: false }
    Tr { id: trAnnounceIdle; key: "main.accessibility.machineIdle"; fallback: "Machine idle"; visible: false }
    Tr { id: trAnnounceHeating; key: "main.accessibility.heating"; fallback: "Heating"; visible: false }
    Tr { id: trAnnounceReady; key: "main.accessibility.ready"; fallback: "Ready"; visible: false }
    Tr { id: trAnnouncePreheating; key: "main.accessibility.preheatingEspresso"; fallback: "Preheating for espresso"; visible: false }
    Tr { id: trAnnouncePreinfusion; key: "main.accessibility.preinfusionStarted"; fallback: "Preinfusion started"; visible: false }
    Tr { id: trAnnouncePouring; key: "main.accessibility.pouring"; fallback: "Pouring"; visible: false }
    Tr { id: trAnnounceShotComplete; key: "main.accessibility.shotComplete"; fallback: "Shot complete"; visible: false }
    Tr { id: trAnnounceSteaming; key: "main.accessibility.steaming"; fallback: "Steaming"; visible: false }
    Tr { id: trAnnounceHotWater; key: "main.accessibility.dispensingHotWater"; fallback: "Dispensing hot water"; visible: false }
    Tr { id: trAnnounceSteamPurge; key: "main.accessibility.purgingSteamWand"; fallback: "Purging the steam wand"; visible: false }
    Tr { id: trAnnounceFlushing; key: "main.accessibility.flushing"; fallback: "Flushing"; visible: false }
    Tr { id: trAnnounceDescaling; key: "main.accessibility.descaling"; fallback: "Descaling in progress"; visible: false }
    Tr { id: trAnnounceCleaning; key: "main.accessibility.cleaning"; fallback: "Cleaning in progress"; visible: false }
    Tr { id: trAnnounceTransport; key: "main.accessibility.transport"; fallback: "Draining water for transport"; visible: false }
    Tr { id: trAnnouncePistonPurge; key: "pistonPurge.running.title"; fallback: "The purge is running"; visible: false }

    Connections {
        target: MachineState
        enabled: AccessibilityManager.enabled

        function onPhaseChanged() {
            var phase = MachineState.phase
            var announcement = ""

            switch (phase) {
                case MachineState.Phase.Disconnected:
                    announcement = trAnnounceDisconnected.text
                    break
                case MachineState.Phase.Sleep:
                    announcement = trAnnounceSleeping.text
                    break
                case MachineState.Phase.Idle:
                    announcement = trAnnounceIdle.text
                    break
                case MachineState.Phase.Heating:
                    announcement = trAnnounceHeating.text
                    break
                case MachineState.Phase.Ready:
                    announcement = trAnnounceReady.text
                    break
                case MachineState.Phase.EspressoPreheating:
                    announcement = trAnnouncePreheating.text
                    break
                case MachineState.Phase.Preinfusion:
                    announcement = trAnnouncePreinfusion.text
                    break
                case MachineState.Phase.Pouring:
                    announcement = trAnnouncePouring.text
                    break
                case MachineState.Phase.Ending:
                    announcement = trAnnounceShotComplete.text
                    break
                case MachineState.Phase.Steaming:
                    announcement = trAnnounceSteaming.text
                    break
                case MachineState.Phase.HotWater:
                    announcement = trAnnounceHotWater.text
                    break
                case MachineState.Phase.Flushing:
                    announcement = trAnnounceFlushing.text
                    break
                case MachineState.Phase.Descaling:
                    announcement = trAnnounceDescaling.text
                    break
                case MachineState.Phase.Cleaning:
                    announcement = trAnnounceCleaning.text
                    break
                case MachineState.Phase.Transport:
                    announcement = trAnnounceTransport.text
                    break
                case MachineState.Phase.SteamPurge:
                    announcement = trAnnounceSteamPurge.text
                    break
                case MachineState.Phase.PistonPurge:
                    announcement = trAnnouncePistonPurge.text
                    break
            }

            if (announcement.length > 0) {
                AccessibilityManager.announce(announcement, true)
            }
        }
    }

    // ============ ACCESSIBILITY: Connection Status Announcements ============
    Tr { id: trAnnounceMachineConnected; key: "main.accessibility.machineConnected"; fallback: "Machine connected"; visible: false }
    Tr { id: trAnnounceScaleConnected; key: "main.accessibility.scaleConnected"; fallback: "Scale connected:"; visible: false }
    Tr { id: trAnnounceGoingBack; key: "main.accessibility.goingBack"; fallback: "Going back"; visible: false }

    Connections {
        target: DE1Device
        enabled: AccessibilityManager.enabled

        function onConnectedChanged() {
            if (DE1Device.connected) {
                AccessibilityManager.announce(trAnnounceMachineConnected.text)
            } else {
                AccessibilityManager.announce(trAnnounceDisconnected.text, true)
            }
        }
    }

    Connections {
        target: ScaleDevice
        // Not `ScaleDevice !== null`: the singleton proxy always exists, so gate on state
        enabled: AccessibilityManager.enabled

        function onConnectedChanged() {
            // The flow estimate is always connected
            if (ScaleDevice.realScaleConnected) {
                AccessibilityManager.announce(trAnnounceScaleConnected.text + " " + ScaleDevice.name)
            }
            // Disconnection is handled by scaleDisconnectedDialog
        }
    }

    // Discard stale scale popups when scale reconnects
    Connections {
        target: ScaleDevice

        function onConnectedChanged() {
            if (ScaleDevice.realScaleConnected) {
                root.removeQueuedScalePopups()
            }
        }
    }

    // ============ PER-PAGE SCALE CONFIGURATION OVERLAY ============
    // scaledBase() keeps its size independent of the page scale it adjusts
    Rectangle {
        id: pageScaleOverlay
        visible: root.appInitialized && Theme.configurePageScaleEnabled && !root.screensaverActive && Theme.currentPageObjectName !== ""
        z: 800  // Above most content, below dialogs

        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.bottomBarHeight + Theme.scaledBase(8)

        width: scaleRow.width + Theme.scaledBase(24) * 2
        height: Theme.scaledBase(40)
        radius: height / 2
        color: Theme.surfaceColor
        border.width: 1
        border.color: Theme.primaryColor

        RowLayout {
            id: scaleRow
            anchors.centerIn: parent
            spacing: Theme.scaledBase(8)

            Text {
                text: TranslationManager.translate("settings.scale.label", "Scale:")
                color: Theme.textSecondaryColor
                font.pixelSize: Theme.scaledBase(12)
            }

            ValueInput {
                id: pageScaleInput
                value: Theme.pageScaleMultiplier
                from: 0.3
                to: 2.0
                stepSize: 0.05
                decimals: 2
                suffix: "x"
                valueColor: Theme.primaryTextColor
                useBaseScale: true
                accessibleName: TranslationManager.translate("main.pageScale", "Page scale")

                onValueModified: function(newValue) {
                    Theme.pageScaleMultiplier = newValue
                    Settings.setValue("pageScale/" + Theme.currentPageObjectName, newValue)
                }
            }
        }
    }

    // ============ GLOBAL HIDE KEYBOARD BUTTON ============
    // Shown while a text input has focus. Keyboard.visible is unreliable on Android
    // (goes false after 1s), so test for cursorPosition (TextInput/TextArea only).
    property bool _textInputFocused: {
        var item = root.activeFocusItem
        if (!item) return false
        if (!("cursorPosition" in item)) return false
        // Not inside a popup: the button sits behind the modal overlay, so dialogs
        // bring their own (HideKeyboardButton.qml). Popup content is parented
        // through the Overlay item; page content is not.
        var overlay = root.Overlay.overlay
        for (let p = item; p; p = p.parent) {
            if (p === overlay)
                return false
        }
        return true
    }
    Rectangle {
        id: globalHideKeyboardButton
        visible: root._textInputFocused && (Qt.platform.os === "android" || Qt.platform.os === "ios")
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.rightMargin: Theme.standardMargin
        anchors.topMargin: Theme.pageTopMargin + 4
        width: Theme.scaled(36)
        height: Theme.scaled(36)
        radius: Theme.scaled(18)
        color: Theme.primaryColor
        z: 9999

        Accessible.role: Accessible.Button
        Accessible.name: TranslationManager.translate("main.hidekeyboard", "Hide keyboard")
        Accessible.focusable: true
        Accessible.onPressAction: hideKeyboardArea.clicked(null)

        ThemedIcon {
            anchors.centerIn: parent
            source: "qrc:/icons/hide-keyboard.svg"
            iconSize: Theme.scaled(20)
            color: Theme.primaryContentColor
            Accessible.ignored: true
        }

        MouseArea {
            id: hideKeyboardArea
            anchors.fill: parent
            onClicked: {
                // Clear focus BEFORE hiding, or KeyboardAwareContainer sees focus with
                // no keyboard and reopens it
                TapFocus.leaveField(function() {
                    var window = globalHideKeyboardButton.Window.window
                    if (window && window.activeFocusItem)
                        window.activeFocusItem.focus = false
                    Keyboard.hide()
                })
            }
        }
    }

    // ── Library thumbnail capture (always available, even when LibraryPanel is not loaded) ──
    // Off-screen renderer: uses layer.enabled to force FBO rendering (Android GPU skips off-screen items)
    Item {
        id: libThumbContainer
        visible: false
        width: Theme.scaled(280)
        height: Math.max(libThumbFull.height, libThumbCompact.height)
        layer.enabled: visible

        LibraryItemCard {
            id: libThumbFull
            width: parent.width
            displayMode: 0
            entryData: ({})
            isSelected: false
            showBadge: false
            livePreview: true
        }

        LibraryItemCard {
            id: libThumbCompact
            y: libThumbFull.height + Theme.scaled(4)
            width: parent.width
            displayMode: 1
            entryData: ({})
            isSelected: false
            showBadge: false
            livePreview: true
        }
    }

    Timer {
        id: libCaptureTimer
        interval: 200
        repeat: false
        property string captureEntryId: ""
        onTriggered: {
            libThumbFull.grabToImage(function(fullResult) {
                WidgetLibrary.saveThumbnail(captureEntryId, fullResult.image)
                libThumbCompact.grabToImage(function(compactResult) {
                    WidgetLibrary.saveThumbnailCompact(captureEntryId, compactResult.image)
                    libThumbContainer.visible = false
                }, Qt.size(Theme.scaled(280), libThumbCompact.height))
            }, Qt.size(Theme.scaled(280), libThumbFull.height))
        }
    }

    Connections {
        target: WidgetLibrary
        function onEntryAdded(entryId) {
            root.triggerLibraryThumbnailCapture(entryId)
        }
    }

    function triggerLibraryThumbnailCapture(entryId) {
        var data = WidgetLibrary.getEntryData(entryId)
        if (!data || !data.type) return

        // Theme entries get a C++ color-grid thumbnail, which a capture would overwrite
        if (data.type === "theme") return

        libThumbFull.entryData = data
        libThumbCompact.entryData = data
        libThumbContainer.z = -1
        libThumbContainer.visible = true

        libCaptureTimer.captureEntryId = entryId
        libCaptureTimer.start()
    }

    DecenzaDialog {
        id: emptyDatabaseDialog
        logName: "Empty database"
        modal: true
        dim: true
        anchors.centerIn: parent
        width: Theme.dialogWidth + 2 * padding
        padding: Theme.dialogPadding
        closePolicy: Dialog.NoAutoClose

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 2
            border.color: Theme.primaryContrastColor
        }

        contentItem: Column {
            spacing: Theme.spacingMedium

            Text {
                text: TranslationManager.translate("main.emptydb.title", "Restore Backup?")
                font: Theme.subtitleFont
                color: Theme.textColor
                anchors.horizontalCenter: parent.horizontalCenter
            }

            Text {
                text: TranslationManager.translate("main.emptydb.message",
                    "We found backups from a previous installation. Would you like to restore your data?")
                color: Theme.textColor
                font: Theme.bodyFont
                wrapMode: Text.Wrap
                width: parent.width
            }

            Row {
                spacing: Theme.spacingMedium
                anchors.horizontalCenter: parent.horizontalCenter

                AccessibleButton {
                    text: TranslationManager.translate("main.emptydb.skip", "Skip")
                    accessibleName: TranslationManager.translate("main.emptydb.skipAccessible", "Skip restore and start fresh")
                    onClicked: {
                        emptyDatabaseDialog.close();
                        root.startBluetoothScan();
                    }
                }

                AccessibleButton {
                    text: TranslationManager.translate("main.emptydb.restore", "Restore")
                    primary: true
                    accessibleName: TranslationManager.translate("main.emptydb.restoreAccessible", "Open restore settings")
                    onClicked: {
                        emptyDatabaseDialog.close();
                        root.startBluetoothScan();
                        navigation.goToSettings("historyData");  // History & Data tab has restore
                    }
                }
            }
        }
    }

    SessionAppearancePublisher { }
}
