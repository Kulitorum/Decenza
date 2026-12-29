import QtQuick
import QtQuick.Templates as T
import QtQuick.Layouts
import Decenza

ProcedurePage {
    id: descalingPage

    objectName: "descalingPage"
    pageTitle: TranslationManager.translate("descaling.title", "Descaling")

    readonly property var host: MaintenanceService.snapshot
    // Decent requires the steam heater off and the boiler at or below 60 °C before every
    // descale (Decent Espresso Machine Manual, 2.2 The DE1 Software, 5. Maintenance &
    // Cleaning), so opening the page turns the heater off: the earliest moment of intent.
    readonly property real steamSafeTempC: host.descaleMaxSteamC
    readonly property real steamTemperatureC: host.steamTemperature ?? 0
    readonly property bool steamTooHotToDescale: steamTemperatureC > steamSafeTempC

    // The host keeps the heater off until Done or Cancel, also while this page is closed, unless the
    // user steams.
    readonly property bool held: host.descaleWorkflowActive === true
    readonly property bool stopped: host.descaleStopped === true
    readonly property bool rinsing: !running && (stopped || host.descaleNeedsFinish === true || (_closed && cycles > 0))
    // The preparation step on screen; the last one starts the descale.
    property int prepareStep: 0
    readonly property int descaleStep: 3
    readonly property bool preparing: !running && !rinsing
    readonly property bool atStart: preparing && prepareStep === descaleStep
    // Runs this page has seen, not the firmware's repeats within one.
    property int cycles: 0
    onRunningChanged: if (running) _countRun()
    function _countRun(): void {
        cycles++
        prepareStep = descaleStep
    }

    // Done and Cancel end it, here or on another screen, and the page closes with it.
    readonly property bool _open: MaintenanceService.ready && (held || stopped)
    property bool _wasOpen: false
    property bool _closed: false
    on_OpenChanged: {
        if (_open) {
            _wasOpen = true
        } else if (_wasOpen && !_closed && visible) {
            _closed = true
            AppShell.dismissRequested()
        }
    }
    // Settled once per visit. The rinse steams, so a page opened on it leaves the heater alone.
    property bool _holdSettled: false
    function _hold(): void {
        if (!MaintenanceService.ready || _holdSettled || request.operation !== "") return
        if (rinsing) _holdSettled = true
        else request.submit("beginDescaleHold", {})
    }

    function start(): void {
        if (steamTooHotToDescale) {
            if (rinsing) request.submit("beginDescaleHold", {})  // the rinse's steaming ended it
            hotSteamConfirmDialog.open()
        } else request.submit("startDescale", {allowHotSteam: false})
    }

    Component.onCompleted: {
        MaintenanceService.refresh()
        _wasOpen = _open
        if (running && cycles === 0) _countRun()
        _hold()
    }
    Connections {
        target: MaintenanceService
        function onStateChanged() { descalingPage._hold() }
    }

    MaintenanceRequest {
        id: request
        onFinished: (operation, success) => {
            if (operation === "beginDescaleHold") descalingPage._holdSettled = success
        }
    }

    steps: [
        TranslationManager.translate("descaling.stage.check", "Before you start"),
        TranslationManager.translate("descaling.stage.solution", "Mix the solution"),
        TranslationManager.translate("descaling.stage.machine", "Prepare the machine"),
        TranslationManager.translate("descaling.stage.descale", "Descale"),
        TranslationManager.translate("descaling.stage.rinse", "Rinse")
    ]
    step: running ? descaleStep : rinsing ? 4 : prepareStep
    running: host.phaseIsDescaling === true
    icon: rinsing ? (stopped ? "⚠️" : "✅") : ["⚠️", "🧪", "🔧", "🌡"][step] ?? ""
    heading: {
        if (running) return TranslationManager.translate("descaling.inprogress.title", "Descaling in Progress")
        if (rinsing)
            return stopped ? TranslationManager.translate("descaling.rinse.stoppedTitle", "Descale Stopped - Rinse Before Continuing")
                           : TranslationManager.translate("descaling.rinse.title", "Descale Complete - Now Rinse!")
        return step === 1 ? TranslationManager.translate("descaling.solution.title", "Prepare 5% Citric Acid Solution")
                          : steps[step]
    }
    // The firmware's fixed step schedule, not the substate's rank: the last step alone takes 420 s.
    progress: running ? host.descaleProgress : -1
    status: {
        switch (host.subState) {
        case 8: return TranslationManager.translate("descaling.step.init", "Initializing descale cycle...")
        case 9: return TranslationManager.translate("descaling.step.fillGroup", "Filling group head with solution...")
        case 10: return TranslationManager.translate("descaling.step.return", "Circulating through boiler...")
        case 11: return TranslationManager.translate("descaling.step.group", "Flushing group head...")
        case 12: return TranslationManager.translate("descaling.step.steam", "Descaling steam system...")
        default: return TranslationManager.translate("descaling.step.running", "Descaling in progress...")
        }
    }
    readings: {
        if (running) {
            const live = [{label: TranslationManager.translate("procedure.time", "Time"), value: clock(host.shotTime)}]
            if (host.descaleSecondsRemaining > 0)
                live.unshift({label: TranslationManager.translate("procedure.timeLeft", "Time left"),
                              value: clock(host.descaleSecondsRemaining)})
            if (host.descaleStepIndex > 0)
                live.push({label: TranslationManager.translate("descaling.reading.step", "Step"),
                           value: host.descaleStepIndex + " / " + host.descaleStepCount})
            return live
        }
        if (preparing && step === 1)
            return [{label: TranslationManager.translate("descaling.solution.waterLabel", "Water (room temperature)"),
                     value: TranslationManager.translate("descaling.solution.waterAmount", "1540 ml"), color: Theme.flowColor},
                    {label: TranslationManager.translate("descaling.solution.citricLabel", "Citric acid"),
                     value: TranslationManager.translate("descaling.solution.citricAmount", "80 g"), color: Theme.pressureColor}]
        if (atStart || (preparing && step === 0)) {
            const steam = [{label: TranslationManager.translate("descaling.steam.title", "Steam Heater"),
                            value: Theme.formatTemperature(steamTemperatureC, 0),
                            color: steamTooHotToDescale ? Theme.errorColor : Theme.successColor}]
            if (steamTooHotToDescale && host.steamCoolMinutes > 0)
                steam.push({label: TranslationManager.translate("descaling.steam.coolIn", "Cool enough in"),
                            value: TranslationManager.translate("descaling.steam.minutes", "~%1 min").arg(host.steamCoolMinutes)})
            return steam
        }
        return []
    }
    instructions: {
        if (running) return ""
        if (rinsing) return TranslationManager.translate("descaling.rinse.total", "Total water needed: approximately 7-8 liters for thorough rinsing.")
        if (step === 1) return TranslationManager.translate("descaling.solution.note", "Mix until fully dissolved. Do NOT use hot water (80-100°C) - room temperature to warm (20-40°C) is best.")
        // 12 minutes is measured: three runs on firmware 1358 took 720.1, 720.2 and 720.2 s.
        if (atStart) return TranslationManager.translate("descaling.steps.duration", "The descale cycle takes about 12 minutes. You can repeat up to 3 times until the solution is used up (empty drip tray between cycles).")
        return ""
    }
    points: {
        if (running || atStart) return []
        if (rinsing) return [
            {title: TranslationManager.translate("descaling.rinse.step1.title", "1. Drain remaining acid solution"),
             text: TranslationManager.translate("descaling.rinse.step1.desc", "Empty the water tank of any remaining acid solution. Rinse the tank thoroughly, then fill with fresh filtered water.")},
            {title: TranslationManager.translate("descaling.rinse.step2.title", "2. Rinse the group head"),
             text: TranslationManager.translate("descaling.rinse.step2.desc", "Run flush cycles until the app shows 'refill'. Refill and repeat. Taste the water - if it tastes acidic or smells like vitamin C, flush more. Citric acid smells like vitamin C capsules, so if you smell it but it's not sour, flush more anyway. Expect to use 4+ liters.")},
            {title: TranslationManager.translate("descaling.rinse.step3.title", "3. Rinse the steam line"),
             text: TranslationManager.translate("descaling.rinse.step3.desc", "Keep the steam tip removed. Run steam for 100 seconds, repeat 5 times. Taste the water after - if acidic, run more steam cycles.")},
            {title: TranslationManager.translate("descaling.rinse.residual.title", "Next-day follow-up"),
             text: TranslationManager.translate("descaling.rinse.residual.desc", "Even after thorough rinsing, residual acid may leach out overnight. Run a few flush cycles the next morning and taste the water. If it tastes acidic or appears yellow, flush more. This can continue for 2-3 days.")}]
        if (step === 0) return [
            {text: TranslationManager.translate("descaling.warning.citriconly", "\u2022 Use CITRIC ACID ONLY - other descaling products can damage seals and void warranty")},
            {text: TranslationManager.translate("descaling.warning.steamCooling", "\u2022 The steam heater stays off until you explicitly cancel or finish descaling. Steam temp must be below 60\u00B0C (can take an hour and a half from hot) - opening this page right after waking the machine saves the wait")},
            {text: TranslationManager.translate("descaling.warning.softwater", "\u2022 Use soft or distilled water (TDS < 120ppm) for the solution - hard water buffers the acid")},
            {text: TranslationManager.translate("descaling.warning.notneeded", "\u2022 If your water TDS is below 120ppm, you likely don't need to descale at all. Measure your water TDS to be sure")},
            {text: TranslationManager.translate("descaling.warning.noportafilter", "\u2022 No portafilter needed - descaling cleans the internal water path, not the group head externals")}]
        if (step === 2) return [
            {text: TranslationManager.translate("descaling.machine.pour", "1. Pour the citric acid solution into the water tank")},
            {text: TranslationManager.translate("descaling.machine.steamTip", "2. Remove the steam tip from the wand")},
            {text: TranslationManager.translate("descaling.machine.dripTray", "3. Remove the drip tray cover (keep tray in place to catch water)")},
            {text: TranslationManager.translate("descaling.machine.screen", "4. Optional: Remove portafilter screen and brass diffusers for separate cleaning")}]
        return []
    }
    caution: {
        if (running) return TranslationManager.translate("descaling.inprogress.dontstop", "Do not stop the machine during descaling")
        if (rinsing) return TranslationManager.translate("descaling.rinse.important", "IMPORTANT: Rinsing is critical! Citric acid remains in the water lines and must be flushed out completely.")
        return step === 1 ? TranslationManager.translate("descaling.solution.oldmachine", "For v1.0/v1.1 machines: Never exceed 5% concentration (can damage old pressure sensor). If you've replaced the pressure sensor or manifold assembly, higher concentrations are safe.") : ""
    }
    notice: atStart && steamTooHotToDescale
        ? TranslationManager.translate("descaling.steam.cooling", "Cooling — wait for %1").arg(Theme.formatTemperature(steamSafeTempC, 0)) : ""
    problem: request.error

    Text {
        Layout.fillWidth: true
        visible: descalingPage.rinsing && descalingPage.cycles > 0
        text: (descalingPage.stopped ? TranslationManager.translate("descaling.cycleCount.stopped", "Cycle %1 stopped")
                                     : TranslationManager.translate("descaling.cycleCount", "Cycle %1 complete")).arg(descalingPage.cycles)
        font: Theme.captionFont
        color: Theme.textSecondaryColor
        horizontalAlignment: Text.AlignHCenter
    }

    actions: [
        AccessibleButton {
            Layout.fillWidth: true
            // With a group head controller, the machine's own button stops it.
            visible: descalingPage.running && descalingPage.host.isHeadless === true
            destructive: true
            text: TranslationManager.translate("common.button.stop", "Stop")
            accessibleName: TranslationManager.translate("descaling.accessible.emergencyStop", "Emergency stop descaling")
            onClicked: request.submit("stopDescale", {})
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: descalingPage.preparing && descalingPage.held
            enabled: request.operation === ""
            text: TranslationManager.translate("descaling.button.cancel", "Cancel Descaling")
            accessibleName: text
            onClicked: request.submit("cancelDescale", {})
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: descalingPage.preparing && descalingPage.prepareStep > 0
            text: TranslationManager.translate("procedure.previous", "Previous")
            accessibleName: text
            onClicked: descalingPage.prepareStep--
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: descalingPage.preparing && !descalingPage.atStart
            primary: true
            text: TranslationManager.translate("procedure.next", "Next")
            accessibleName: text
            onClicked: descalingPage.prepareStep++
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: descalingPage.atStart
            primary: true
            enabled: descalingPage.held && request.operation !== "startDescale"
            text: TranslationManager.translate("descaling.button.start", "Start Descaling")
            accessibleName: text
            onClicked: descalingPage.start()
        },
        AccessibleButton {
            Layout.fillWidth: true
            // Stop turns the heater back on, for the rinse.
            visible: descalingPage.rinsing && descalingPage.held
            enabled: request.operation !== "startDescale"
            text: TranslationManager.translate("descaling.button.runAgain", "Run Again")
            accessibleName: TranslationManager.translate("descaling.button.runAgain.accessible", "Run descale cycle again")
            onClicked: descalingPage.start()
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: descalingPage.rinsing
            primary: true
            text: TranslationManager.translate("descaling.button.done", "Done")
            accessibleName: text
            onClicked: request.submit("finishDescale", {})
        }
    ]

    // Warns rather than blocks: a user who has just replaced the boiler water, or knows the
    // reading is stale, can still proceed.
    DecenzaDialog {
        id: hotSteamConfirmDialog
        parent: T.Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(Theme.scaled(460), descalingPage.width - Theme.scaled(40))
        padding: Theme.scaled(20)
        modal: true
        closePolicy: T.Popup.CloseOnEscape | T.Popup.CloseOnPressOutside

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.warningColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: Theme.scaled(16)

            Tr {
                Layout.fillWidth: true
                key: "descaling.hotsteam.title"
                fallback: "Steam boiler is still hot"
                font: Theme.subtitleFont
                color: Theme.warningColor
                wrapMode: Text.WordWrap
            }

            Text {
                Layout.fillWidth: true
                text: TranslationManager.translate(
                          "descaling.hotsteam.body",
                          "The steam boiler is at %1. Decent recommends descaling only below %2. Descaling now can damage the machine.")
                      .arg(Theme.formatTemperature(descalingPage.steamTemperatureC, 0))
                      .arg(Theme.formatTemperature(descalingPage.steamSafeTempC, 0))
                font: Theme.bodyFont
                color: Theme.textColor
                wrapMode: Text.WordWrap
            }

            Text {
                Layout.fillWidth: true
                text: TranslationManager.translate(
                          "descaling.hotsteam.hint",
                          "The heater is already off and keeps cooling if you leave this page. Use Cancel Descaling to restore it.")
                font: Theme.captionFont
                color: Theme.textSecondaryColor
                wrapMode: Text.WordWrap
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(12)

                AccessibleButton {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(48)
                    primary: true
                    text: TranslationManager.translate("descaling.hotsteam.wait", "Wait")
                    accessibleName: TranslationManager.translate("descaling.hotsteam.wait", "Wait")
                    onClicked: hotSteamConfirmDialog.close()
                }

                AccessibleButton {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(48)
                    destructive: true
                    text: TranslationManager.translate("descaling.hotsteam.startAnyway", "Descale anyway")
                    accessibleName: TranslationManager.translate("descaling.hotsteam.startAnyway", "Descale anyway")
                    onClicked: {
                        hotSteamConfirmDialog.close()
                        request.submit("startDescale", {allowHotSteam: true})
                    }
                }
            }
        }
    }
}
