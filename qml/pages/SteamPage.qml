// The pitcher Repeaters declare their model roles as `required property`, so the
// file's ids resolve statically inside them (as in PresetPillRow.qml). The root is
// named so bindings do not depend on the StackView creation context.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtQuick.Layouts
import QtQuick.Effects
import QtQuick.Window
import Decenza

T.Page {
    id: steamPage
    objectName: "steamPage"
    // This page draws its own graph; the last-shot chart would add a second set of curves.
    background: ThemedPageBackground { suppressShotChart: true }

    property string pageTitle: steamPageTitle.text
    property bool openedFromSettingsSearch: false
    Tr { id: steamPageTitle; key: "steam.title"; fallback: "Steam"; visible: false }

    function showSearchResult(title) {
        Qt.callLater(function() {
            const row = SettingsSearchLocator.findRow(editorColumn, title)
            if (!row) return
            const pos = row.mapToItem(editorFlick.contentItem, 0, 0)
            editorFlick.contentY = Math.max(0, Math.min(pos.y - Theme.scaled(10),
                editorFlick.contentHeight - editorFlick.height))
        })
    }

    // onActivated, not Component.onCompleted, so side effects run when shown (and
    // again on pop-back). Gated on !isSteaming so a mid-session re-activation does
    // not clobber in-progress settings or re-issue a BLE write.
    StackView.onActivated: {
        steamPage.syncActiveSafetyWarnings()
        if (openedFromSettingsSearch)
            return
        if (!isSteaming) {
            const heaterOff = steamPage.currentPitcherDisabled
            if (steamPage.requestPageAction("steam-prepare", {}) !== "" && !heaterOff)
                durationSlider.forceActiveFocus()
        }
    }
    StackView.onDeactivating: {
        // A late acknowledgement may still update machine state, but it must not
        // dismiss whatever page the user navigated to in the meantime.
        steamPage.pendingNavigationAction = ""
        steamPage.pendingNavigationRequestId = ""
    }

    Connections {
        target: SteamService
        function onCompleted(requestId, operation, success, message, result, newRevision) {
            if (requestId === steamPage.pendingNavigationRequestId) {
                const navigationAction = steamPage.pendingNavigationAction
                steamPage.pendingNavigationRequestId = ""
                steamPage.pendingNavigationAction = ""
                if (!success) {
                    if (navigationAction === "steam-back")
                        AppShell.browserBackCancelled()
                    if (steamPage.StackView.status === StackView.Active)
                        steamPage.showPitcherToast(steamPage.actionFailureText(message), true)
                } else if (result.dismissPage === true) {
                    AppShell.dismissRequested()
                }
                return
            }

            if (requestId === steamPage.pendingEditorRequestId) {
                steamPage.finishEditorRequest(success, message, result)
                return
            }

            const pageAction = operation === "steam-prepare"
                    || operation === "steam-select-pitcher"
                    || operation === "steam-adjust-time"
            const settingAction = operation === "set-steam-view-mode"
                    || operation === "set-milk-target"
                    || operation === "step-milk-target"
                    || operation === "set-steam-coach-visual"
                    || operation === "set-steam-coach-audio"
                    || operation === "set-steam-graph-trace"
                    || operation === "tare"
            if (!success && (pageAction || settingAction)
                    && steamPage.StackView.status === StackView.Active)
                steamPage.showPitcherToast(steamPage.actionFailureText(message), true)
        }
    }

    property bool isSteaming: SteamService.state.isSteaming || AppShell.debugLiveView
    property int editingPitcherIndex: -1
    // Weight timing sets the steam time from weighed milk, so a preset Duration is only the fallback.
    readonly property bool weightTimingActive: SteamService.state.milkAutoCaptureEnabled
                                              && currentPitcherRate > 0
    property string pendingNavigationAction: ""
    property string pendingNavigationRequestId: ""
    property string pendingEditorRequestId: ""
    property string pendingEditorOperation: ""
    property string pendingEditorPresetName: ""
    readonly property bool saving: SteamService.busy || pendingEditorRequestId.length > 0
    readonly property bool editorReady: SteamService.ready && !saving
    property bool debugSteamSoftStopped: false
    readonly property bool debugStopPreview: AppShell.debugLiveView && SteamService.state.deviceState !== 5
    readonly property bool steamSoftStopped: debugStopPreview
                                                ? debugSteamSoftStopped
                                                : SteamService.state.steamSoftStopped

    function stopSteamFromPage() {
        if (pendingNavigationAction !== "")
            return
        if (debugStopPreview) {
            if (SteamService.state.steamTwoTapStop && !debugSteamSoftStopped) {
                debugSteamSoftStopped = true
            } else {
                debugSteamSoftStopped = false
                AppShell.dismissRequested()
            }
            return
        }
        // Completion is queued by the service so local navigation state exists
        // before either native or browser acknowledgements arrive.
        pendingNavigationAction = "steam-stop"
        pendingNavigationRequestId = requestPageAction("steam-stop",
                                                       { expectedSoftStopped: steamSoftStopped })
        if (pendingNavigationRequestId === "")
            pendingNavigationAction = ""
    }

    // Back stops a running steam the way Stop does, as Back stops a shot on the
    // espresso page; otherwise it leaves the page.
    function backFromPage() {
        if (isSteaming || steamSoftStopped || isSteamHeating || isPuffing)
            stopSteamFromPage()
        else
            leaveSteamFromPage()
    }

    function leaveSteamFromPage() {
        if (pendingNavigationAction !== "")
            return
        pendingNavigationAction = "steam-back"
        pendingNavigationRequestId = requestPageAction("steam-back", {})
        if (pendingNavigationRequestId === "")
            pendingNavigationAction = ""
    }

    function requestPageAction(operation, fields) {
        return SteamService.request(operation, fields, SteamService.state.controlContextId)
    }

    function actionFailureText(message) {
        return message || SteamService.errorMessage
                || TranslationManager.translate("steam.action.failed", "The Steam action could not be completed.")
    }

    function beginEditorRequest(operation, fields, presetName) {
        if (!editorReady) {
            steamPage.showPitcherToast(TranslationManager.translate(
                "steam.editor.notReady", "The steam setting was not saved. Wait for the current request to finish or reconnect, then try again."), true)
            return ""
        }
        pendingEditorOperation = operation
        pendingEditorPresetName = presetName ?? ""
        pendingEditorRequestId = SteamService.request("steam-editor",
            { editorOperation: operation, fields: fields }, SteamService.editorRevision)
        if (pendingEditorRequestId === "") {
            pendingEditorOperation = ""
            pendingEditorPresetName = ""
        }
        return pendingEditorRequestId
    }

    function finishEditorRequest(success, message, result) {
        const pendingOperation = pendingEditorOperation
        const presetName = pendingEditorPresetName
        pendingEditorRequestId = ""
        pendingEditorOperation = ""
        pendingEditorPresetName = ""
        if (!success) {
            if (steamPage.StackView.status === StackView.Active)
                steamPage.showPitcherToast(steamPage.actionFailureText(message), true)
            return
        }
        if (pendingOperation === "rename-preset" || pendingOperation === "delete-preset")
            editPitcherPopup.close()
        else if (pendingOperation === "create-preset") {
            newPitcherName.text = ""
            addPitcherDialog.close()
        } else if (pendingOperation === "store-current-pitcher-weight") {
            const weight = result.weightG
            steamPage.showPitcherToast(TranslationManager.translate(
                "steam.toast.pitcherWeightStored",
                "%1 g stored as empty %2 pitcher weight")
                .arg(Number(weight).toFixed(1)).arg(presetName))
        } else if (pendingOperation === "clear-pitcher-weight") {
            steamPage.showPitcherToast(TranslationManager.translate(
                "steam.toast.pitcherWeightCleared",
                "Empty %1 pitcher weight cleared").arg(presetName))
        }
    }

    function requestCurrentPresetDuration(value) {
        const index = SteamService.state.selectedSteamPitcher
        const preset = SteamService.getSteamPitcherPreset(index)
        beginEditorRequest("set-preset-duration",
                           { index: index, expectedName: preset ? preset.name : "",
                             durationSec: Math.round(value) }, preset ? preset.name : "")
    }

    function requestCurrentPresetFlow(value) {
        const index = SteamService.state.selectedSteamPitcher
        const preset = SteamService.getSteamPitcherPreset(index)
        beginEditorRequest("set-preset-flow",
                           { index: index, expectedName: preset ? preset.name : "",
                             flow: Math.round(value) }, preset ? preset.name : "")
    }

    function requestCurrentPresetTemperature(valueC) {
        const index = SteamService.state.selectedSteamPitcher
        const preset = SteamService.getSteamPitcherPreset(index)
        beginEditorRequest("set-preset-temperature",
                           { index: index, expectedName: preset ? preset.name : "",
                             temperatureC: valueC }, preset ? preset.name : "")
    }

    function requestCurrentPitcherWeight(value) {
        const index = SteamService.state.selectedSteamPitcher
        const preset = SteamService.getSteamPitcherPreset(index)
        beginEditorRequest("set-pitcher-weight",
                           { index: index, expectedName: preset ? preset.name : "",
                             weightG: value }, preset ? preset.name : "")
    }

    // A weighing scale is present. One definition so every scale-dependent widget agrees.
    readonly property bool realScaleConnected: SteamService.state.scaleConnected && !SteamService.state.scaleIsFlowScale

    // Repeater.itemAt() is typed QQuickItem, so reaching `focusTarget` needs the cast.
    function pitcherFocusTarget(i: int): Item {
        // Repeater.count is the MODEL size and is emitted before the delegates exist
        // (regenerate() returns early until componentComplete(), qquickrepeater.cpp:434-438),
        // so `count > 0` with a null itemAt() is normal during creation.
        if (i < 0 || i >= pitcherRepeater.count) return null
        var it = pitcherRepeater.itemAt(i) as RepeaterDelegateItem
        return it ? it.focusTarget : null
    }

    function focusPitcherAt(i: int): void {
        var target = steamPage.pitcherFocusTarget(i)
        if (target)
            target.forceActiveFocus()
    }

    readonly property real currentSteamTemp: SteamService.state.steamTemperatureActual
    // Resolved state, not the measured temperature — a boiler that was switched
    // off minutes ago still reads hot on its way down.
    readonly property bool steamHeaterOff: !SteamService.state.steamHeaterOn
    readonly property string heaterOffLabel: SteamLabels.offReadout
    readonly property string currentSteamTempText:
        SteamLabels.temperatureText(steamPage.steamHeaterOff, steamPage.currentSteamTemp)
    readonly property string steamTempPairText:
        SteamLabels.temperaturePairText(steamPage.steamHeaterOff,
                                        steamPage.currentSteamTemp, steamPage.targetSteamTemp)
    readonly property real targetSteamTemp: SteamService.state.steamTemperature
    // A cold boiler nobody asked to heat is not "heating up": without steamHeaterOff
    // the banner climbs towards a target that was never commanded.
    readonly property bool isHeatingUp: !isSteaming && !steamHeaterOff
                                        && currentSteamTemp < (targetSteamTemp - 5)  // 5°C tolerance

    // DE1::State::Steam = 5, still in a heating substate
    readonly property bool isSteamHeating: SteamService.state.deviceState === 5 && !isSteaming

    // DE1::SubState::Puffing = 20: waiting for STOP or auto-flush
    readonly property bool isPuffing: SteamService.state.deviceState === 5 && SteamService.state.deviceSubState === 20

    // True while a milk probe reads. Nothing here asks which machine it is.
    readonly property bool milkProbePresent: SteamService.state.milkProbePresent
    // The milk temperature ends the steam, not the time.
    readonly property bool milkStopActive: SteamService.state.milkStopActive
    // SettingsBrew::MinMilkTargetC and MaxMilkTargetC.
    readonly property real minMilkTargetC: 30
    readonly property real maxMilkTargetC: 85

    function milkText(celsius) {
        return TranslationManager.translate("steam.milk.temperature", "Milk %1")
            .arg(Theme.formatTemperature(celsius, 0))
    }

    function requestMilkTarget(celsius) {
        SteamService.request("set-milk-target",
            { value: celsius, expectedValue: SteamService.state.milkTargetC }, "")
    }

    // The live view's -/+ buttons move whatever will end the steam.
    function adjustSteamEnd(direction) {
        // A debug live preview must not dispatch a machine operation.
        if (AppShell.debugLiveView && !SteamService.state.isSteaming)
            return
        // Both send a step: quick taps in the web client outrun the value it shows.
        if (milkStopActive)
            SteamService.request("step-milk-target", { delta: Theme.displayToCDelta(direction) }, "")
        else
            requestPageAction("steam-adjust-time", { delta: 5 * direction })
    }

    // Shared by the timer and chart views.
    readonly property bool flushCountdownShown: isPuffing && SteamService.state.steamAutoFlushCountdown > 0
    readonly property string elapsedText: SteamService.state.shotTime.toFixed(1) + "s"
    readonly property string liveProgressText: {
        if (isSteamHeating)
            return steamTempPairText
        if (flushCountdownShown)
            return SteamService.state.steamAutoFlushCountdown.toFixed(1) + "s / " + SteamService.state.steamAutoFlushSeconds + "s"
        if (milkStopActive)
            return SteamLabels.temperaturePairText(false, SteamService.state.milkTemperatureC,
                                                   SteamService.state.milkTargetC)
        return elapsedText + " / " + SteamService.state.steamTimeout + "s"
    }
    // Shown only with a probe: whichever of time and milk temperature the line above leaves out.
    readonly property string liveMilkDetailText:
        milkStopActive && !isSteamHeating && !flushCountdownShown
            ? elapsedText : milkText(SteamService.state.milkTemperatureC)

    // Reads steamPitcherPresets so the binding re-evaluates when the list is edited.
    readonly property var currentPitcher: {
        var _list = SteamService.state.steamPitcherPresets
        return SteamService.getSteamPitcherPreset(SteamService.state.selectedSteamPitcher) || ({})
    }
    // Heater off has no duration/flow/temperature/rate, so those rows hide.
    readonly property bool currentPitcherDisabled: currentPitcher.disabled === true
    readonly property real currentPitcherRate: currentPitcher.secondsPerGram ?? 0
    // SteamCalculations::kMaxSecondsPerGram: the most a rate may be SET to. A
    // rate measured from a pour can be higher and is shown as stored.
    readonly property real maxEnteredRate: 2.0
    readonly property string currentPitcherName: currentPitcherDisabled ? "" : (currentPitcher.name ?? "")

    // PreparationController applies steam timing and preset reset per phase
    // transition; this page owns only transient warnings and presentation state.
    onIsSteamingChanged: {
        if (isSteaming) {
            debugSteamSoftStopped = false
            // A new session closes the post-session warning; its onClosed checks
            // isSteaming and skips the navigation back to idle.
            if (steamWarningDialog.opened) {
                steamWarningDialog.close()
            }
        }
    }

    // Steam flow is stored in 0.01 ml/s units (150 = 1.5 ml/s)
    function flowToDisplay(flow) {
        if (flow === undefined || flow === null || isNaN(flow)) {
            return "1.50"
        }
        return (flow / 100).toFixed(2)
    }

    // "Off" presets carry no duration/flow; fall back to the global values so the
    // sliders don't jump when the user switches to one.
    function getCurrentPitcherDuration() {
        var preset = SteamService.getSteamPitcherPreset(SteamService.state.selectedSteamPitcher)
        if (!preset || preset.disabled) return SteamService.state.steamTimeout ?? 30
        return preset.duration
    }

    function getCurrentPitcherFlow() {
        var preset = SteamService.getSteamPitcherPreset(SteamService.state.selectedSteamPitcher)
        if (!preset || preset.disabled) return SteamService.state.steamFlow ?? 150
        return (preset.flow !== undefined) ? preset.flow : 150
    }

    function getCurrentPitcherName() {
        return SteamLabels.pitcherName(
            SteamService.getSteamPitcherPreset(SteamService.state.selectedSteamPitcher))
    }

    // --- Live-view action row focus targets ----------------------------------
    // The row holds only the headless Stop button (empty on GHC machines, which stop
    // from the physical button). Both return null when the row is empty.
    function firstLiveActionButton() {
        if (steamStopButton.visible) return steamStopButton
        return null
    }

    function lastLiveActionButton() {
        if (steamStopButton.visible) return steamStopButton
        return null
    }

    // An "Off" pill is hidden while steaming, and KeyNavigation silently refuses an
    // invisible target, so Tab would do nothing. Never target a pill by raw index.
    function firstVisiblePresetPill() {
        for (let i = 0; i < livePresetRepeater.count; i++) {
            let pill = livePresetRepeater.itemAt(i)
            if (pill && pill.visible) return pill
        }
        return null
    }

    function lastVisiblePresetPill() {
        for (let i = livePresetRepeater.count - 1; i >= 0; i--) {
            let pill = livePresetRepeater.itemAt(i)
            if (pill && pill.visible) return pill
        }
        return null
    }



    // What follows the preset pills going forward. The timer view leads into the
    // -5s/+5s pair (hidden during heating and puffing, leaving the flow slider);
    // the chart view has neither, so focus goes to the action row.
    function firstLiveControlAfterPresets() {
        if (steamViewMode === "timer")
            return decreaseTimeBtn.visible ? decreaseTimeBtn : steamingFlowSlider
        return firstLiveActionButton()
    }

    function showPitcherToast(message, isError) {
        pitcherToast.show(message, isError === true)
        if (AccessibilityManager.enabled)
            AccessibilityManager.announce(message, true)
    }
    StatusToast { id: pitcherToast; parent: Overlay.overlay; durationMs: 2500 }

    // "timer" or "chart"
    readonly property string steamViewMode: SteamService.state.steamViewMode

    function toggleSteamView() {
        const next = steamViewMode === "timer" ? "chart" : "timer"
        SteamService.request("set-steam-view-mode", { value: next, expectedValue: steamViewMode }, "")
    }

    // Live safety warning banner, restored from the tracker's active state on
    // activation and snapshot changes. Each warning latches once per steam session,
    // so dismissal is session-scoped.
    property string warningText: ""
    property bool warningVisible: false
    property string warningSessionId: ""
    property bool pressureWarningDismissed: false
    property bool temperatureWarningDismissed: false
    property bool visiblePressureWarning: false
    property bool visibleTemperatureWarning: false

    function syncActiveSafetyWarnings() {
        const sessionId = SteamService.state.activeWarningSessionId
        if (sessionId !== "") {
            if (sessionId !== warningSessionId) {
                warningSessionId = sessionId
                pressureWarningDismissed = false
                temperatureWarningDismissed = false
            }
        }

        if (sessionId === "") {
            visiblePressureWarning = false
            visibleTemperatureWarning = false
            warningText = ""
            warningVisible = false
            return
        }

        const kinds = SteamService.state.activeWarningKinds
        const messages = []
        visiblePressureWarning = !pressureWarningDismissed
                && kinds.indexOf("pressure-too-high") !== -1
        visibleTemperatureWarning = !temperatureWarningDismissed
                && kinds.indexOf("temperature-too-high") !== -1
        if (visiblePressureWarning) {
            messages.push(TranslationManager.translate("steam.warning.pressureHigh",
                "Warning: steam pressure is too high"))
        }
        if (visibleTemperatureWarning) {
            messages.push(TranslationManager.translate("steam.warning.temperatureHigh",
                "Warning: steam temperature is too high"))
        }
        warningText = messages.join("\n")
        warningVisible = warningText !== ""
    }

    function dismissSafetyWarning() {
        if (warningSessionId !== "") {
            if (visiblePressureWarning)
                pressureWarningDismissed = true
            if (visibleTemperatureWarning)
                temperatureWarningDismissed = true
        }
        warningVisible = false
    }

    // A Switch sets its own checked value on activation; toggling a refresh flag
    // re-evaluates these bindings so a browser toggle stays at the confirmed value
    // until the next snapshot arrives.
    property bool coachVisualBindingRefresh: false
    property bool coachAudioBindingRefresh: false
    readonly property bool coachVisualChecked: {
        if (coachVisualBindingRefresh)
            return SteamService.state.steamCoachVisualEnabled
        return SteamService.state.steamCoachVisualEnabled
    }
    readonly property bool coachAudioChecked: {
        if (coachAudioBindingRefresh)
            return SteamService.state.steamCoachAudioEnabled
        return SteamService.state.steamCoachAudioEnabled
    }

    Connections {
        target: SteamService

        function onPressureTooHigh() {
            steamPage.syncActiveSafetyWarnings()
        }
        function onTemperatureTooHigh() {
            steamPage.syncActiveSafetyWarnings()
        }
        function onWarningEventsMissed(count) {
            if (steamPage.StackView.status === StackView.Active)
                steamPage.showPitcherToast(TranslationManager.translate("steam.warning.eventsMissed",
                    "%1 earlier Steam warnings could not be recovered after reconnecting.").arg(count), true)
        }
        function onDescaleWarning() {
            steamPage.openPostSessionWarning(TranslationManager.translate("steam.warning.descale",
                "Your machine may need descaling. Steam pressure was consistently too high."))
        }
        function onTemperatureWarning(message) {
            steamPage.openPostSessionWarning(message)
        }
        function onScaleBuildupWarning(message) {
            steamPage.openPostSessionWarning(message)
        }
    }

    Connections {
        target: SteamService.state
        function onActiveWarningKindsChanged() { steamPage.syncActiveSafetyWarnings() }
        function onActiveWarningSessionIdChanged() { steamPage.syncActiveSafetyWarnings() }
    }

    // The post-session signals fire while main.qml's completion overlay counts down
    // to idle, which would destroy the dialog with this page (#1302); suspend it and
    // let Dialog.onClosed navigate.
    //
    // checkTrend() can emit two warnings in one call, and open() on an open Dialog is
    // a no-op, so concatenate rather than drop the second.
    function openPostSessionWarning(msg) {
        if (steamWarningDialog.opened) {
            if (steamWarningDialog.warningMessage.indexOf(msg) < 0) {
                steamWarningDialog.warningMessage += "\n\n" + msg
            }
            return
        }
        steamWarningDialog.warningMessage = msg
        AppShell.completionSuspendRequested()
        steamWarningDialog.open()
    }

    DecenzaDialog {
        id: steamWarningDialog
        property string warningMessage: ""
        title: TranslationManager.translate("steam.warning.title", "Steam Warning")
        modal: true
        focus: true
        anchors.centerIn: parent
        width: Math.min(parent.width * 0.85, Theme.scaled(360))
        padding: Theme.spacingMedium
        onOpened: warningOkButton.forceActiveFocus()
        onClosed: {
            // A new session (GHC button) started while the dialog was up.
            if (steamPage.isSteaming) return
            AppShell.completionFinishRequested()
        }

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.borderColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: Theme.spacingMedium

            Text {
                text: steamWarningDialog.warningMessage
                color: Theme.textColor
                font: Theme.bodyFont
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
                Accessible.ignored: true
            }

            AccessibleButton {
                id: warningOkButton
                text: TranslationManager.translate("common.button.ok", "OK")
                accessibleName: TranslationManager.translate("common.button.ok", "OK")
                Layout.alignment: Qt.AlignRight
                onClicked: steamWarningDialog.close()
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: Theme.standardMargin
        anchors.topMargin: Theme.pageTopMargin
        anchors.bottomMargin: Theme.pageTopMargin
        spacing: Theme.scaled(15)

        // === STEAMING VIEW === (also heating, soft-stop and puffing)
        ColumnLayout {
            visible: steamPage.isSteaming || steamPage.steamSoftStopped || steamPage.isSteamHeating || steamPage.isPuffing
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: Theme.scaled(20)

            // Top row: preset pills + view toggle button
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(8)

                Item { Layout.fillWidth: true }

                // Preset pills
                Row {
                    spacing: Theme.scaled(8)

                    Repeater {
                        id: livePresetRepeater
                        model: SteamService.state.steamPitcherPresets

                        Rectangle {
                            id: livePitcherPill

                            required property int index
                            required property var modelData

                            readonly property bool pitcherDisabled: livePitcherPill.modelData.disabled === true
                            readonly property bool pitcherSelected: SteamLabels.pitcherIsSelected(livePitcherPill.index)

                            // An "Off" pill has no meaningful action mid-steam.
                            visible: !(steamPage.isSteaming && livePitcherPill.pitcherDisabled)

                            width: livePitcherText.implicitWidth + 24
                            height: Theme.scaled(36)
                            radius: Theme.scaled(18)
                            color: livePitcherPill.pitcherSelected
                                ? (livePitcherPill.pitcherDisabled ? Theme.textSecondaryColor : Theme.primaryColor)
                                : Theme.surfaceColor
                            border.color: livePitcherPill.pitcherSelected && !livePitcherPill.pitcherDisabled ? Theme.primaryColor : Theme.textSecondaryColor
                            border.width: 1

                            activeFocusOnTab: true
                            Accessible.role: Accessible.Button
                            Accessible.name: {
                                var label = SteamLabels.pitcherName(livePitcherPill.modelData) + " " + TranslationManager.translate("steam.accessibility.preset", "preset")
                                if (livePitcherPill.pitcherDisabled)
                                    label += ", " + TranslationManager.translate("steam.accessibility.presetOff", "turns steam heater off")
                                var pitcherWt = livePitcherPill.modelData.pitcherWeightG ?? 0
                                if (pitcherWt > 0 && !livePitcherPill.pitcherDisabled)
                                    label += ", " + TranslationManager.translate("steam.accessibility.pitcherWeight", "pitcher") + " " + pitcherWt.toFixed(0) + "g"
                                if (livePitcherPill.pitcherSelected)
                                    label += ", " + TranslationManager.translate("accessibility.selected", "selected")
                                return label
                            }
                            Accessible.focusable: true
                            Accessible.onPressAction: livePitcherMa.clicked(null)

                            Keys.onReturnPressed: function(event) { livePitcherMa.clicked(null); event.accepted = true }
                            Keys.onSpacePressed:  function(event) { livePitcherMa.clicked(null); event.accepted = true }
                            // Step over hidden ("Off") pills, as Tab does.
                            Keys.onLeftPressed: function(event) {
                                for (let i = livePitcherPill.index - 1; i >= 0; i--) {
                                    let prior = livePresetRepeater.itemAt(i)
                                    if (prior && prior.visible) { prior.forceActiveFocus(Qt.TabFocusReason); break }
                                }
                                event.accepted = true
                            }
                            Keys.onRightPressed: function(event) {
                                for (let j = livePitcherPill.index + 1; j < livePresetRepeater.count; j++) {
                                    let candidate = livePresetRepeater.itemAt(j)
                                    if (candidate && candidate.visible) { candidate.forceActiveFocus(Qt.TabFocusReason); break }
                                }
                                event.accepted = true
                            }
                            Keys.onTabPressed: function(event) {
                                var nextPill = null
                                for (let i = livePitcherPill.index + 1; i < livePresetRepeater.count && !nextPill; i++) {
                                    let candidate = livePresetRepeater.itemAt(i)
                                    if (candidate && candidate.visible) nextPill = candidate
                                }
                                var target = nextPill
                                             ?? steamPage.firstLiveControlAfterPresets()
                                             ?? steamPage.firstVisiblePresetPill()
                                if (target) {
                                    target.forceActiveFocus(Qt.TabFocusReason)
                                    event.accepted = true
                                }
                            }
                            Keys.onBacktabPressed: function(event) {
                                var prevPill = null
                                for (let j = livePitcherPill.index - 1; j >= 0 && !prevPill; j--) {
                                    let prior = livePresetRepeater.itemAt(j)
                                    if (prior && prior.visible) prevPill = prior
                                }
                                var back = prevPill
                                           ?? steamPage.lastLiveActionButton()
                                           ?? steamPage.lastVisiblePresetPill()
                                if (back) {
                                    back.forceActiveFocus(Qt.TabFocusReason)
                                    event.accepted = true
                                }
                            }

                            Text {
                                id: livePitcherText
                                anchors.centerIn: parent
                                text: SteamLabels.pitcherName(livePitcherPill.modelData)
                                color: livePitcherPill.pitcherSelected
                                    ? Theme.textOnFill(livePitcherPill.color)
                                    : (livePitcherPill.pitcherDisabled ? Theme.textSecondaryColor : Theme.textColor)
                                font: Theme.bodyFont
                                Accessible.ignored: true
                            }

                            MouseArea {
                                id: livePitcherMa
                                anchors.fill: parent
                                onClicked: {
                                    if (steamPage.isSteaming && livePitcherPill.pitcherDisabled) return
                                    // A debug live preview must not dispatch a machine operation.
                                    if (AppShell.debugLiveView
                                            && !SteamService.state.isSteaming)
                                        return
                                    steamPage.requestPageAction("steam-select-pitcher", { index: livePitcherPill.index })
                                    steamingFlowSlider.value = Qt.binding(function() { return SteamService.state.steamFlow })
                                }
                            }
                        }
                    }
                }

                Item { Layout.fillWidth: true }

                Rectangle {
                    id: viewToggleBtn
                    Layout.preferredWidth: Theme.scaled(44)
                    Layout.preferredHeight: Theme.scaled(44)
                    radius: Theme.cardRadius
                    color: viewToggleMa.containsMouse ? Qt.darker(Theme.surfaceColor, 1.2) : Theme.surfaceColor

                    activeFocusOnTab: true
                    Accessible.ignored: true
                    Keys.onReturnPressed: function(event) { viewToggleMa.accessibleClicked(); event.accepted = true }
                    Keys.onSpacePressed:  function(event) { viewToggleMa.accessibleClicked(); event.accepted = true }
                    Keys.onTabPressed: function(event) {
                        var next = steamPage.firstVisiblePresetPill()
                                   ?? steamPage.firstLiveControlAfterPresets()
                        if (next) {
                            next.forceActiveFocus(Qt.TabFocusReason)
                            event.accepted = true
                        }
                    }
                    Keys.onBacktabPressed: function(event) {
                        var prev = steamPage.lastVisiblePresetPill()
                                   ?? steamPage.lastLiveActionButton()
                        if (prev) {
                            prev.forceActiveFocus(Qt.TabFocusReason)
                            event.accepted = true
                        }
                    }

                    Image {
                        anchors.centerIn: parent
                        source: "qrc:/icons/Graph.svg"
                        sourceSize.width: Theme.scaled(24)
                        sourceSize.height: Theme.scaled(24)

                        layer.enabled: true
                        layer.effect: MultiEffect {
                            colorization: 1.0
                            colorizationColor: Theme.textColor
                        }
                    }

                    AccessibleMouseArea {
                        id: viewToggleMa
                        anchors.fill: parent
                        hoverEnabled: true
                        accessibleName: TranslationManager.translate("steam.viewToggle.accessibility",
                            "Switch between timer and chart view")
                        accessibleItem: parent
                        onAccessibleClicked: {
                            steamPage.toggleSteamView()
                        }
                    }
                }
            }

            Rectangle {
                id: warningBanner
                Layout.fillWidth: true
                Layout.preferredHeight: warningBannerText.implicitHeight + Theme.spacingSmall * 2
                visible: steamPage.warningVisible
                radius: Theme.cardRadius
                color: Theme.errorColor

                // One template so translators control word order.
                readonly property string composedText: TranslationManager.translate(
                    "steam.warning.withTapHint", "%1  (tap to dismiss)").arg(steamPage.warningText)

                Text {
                    id: warningBannerText
                    anchors.centerIn: parent
                    width: parent.width - Theme.spacingMedium * 2
                    text: warningBanner.composedText
                    color: Theme.textOnFill(Theme.errorColor)
                    font: Theme.bodyFont
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    Accessible.ignored: true
                }

                AccessibleMouseArea {
                    anchors.fill: parent
                    accessibleItem: warningBanner
                    accessibleName: warningBanner.composedText
                    onAccessibleClicked: steamPage.dismissSafetyWarning()
                }
            }

            // Coaching cues (stretch -> roll -> almost -> done), in-layout so they never
            // overlap; self-hides when no cue is active. Visual only: voice is the coach
            // service's, under steamCoachAudioEnabled.
            LiveCoachingBanner {
                Layout.fillWidth: true
                Layout.preferredHeight: implicitHeight
                coach: SteamService.state
                coachEnabled: SteamService.state.steamCoachVisualEnabled
            }

            // === TIMER VIEW (default) ===
            ColumnLayout {
                visible: steamPage.steamViewMode === "timer"
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: Theme.scaled(20)

            Item { Layout.fillHeight: true }

            // Timer with adjustment buttons
            Column {
                Layout.alignment: Qt.AlignHCenter
                spacing: Theme.scaled(8)

                RowLayout {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: Theme.spacingMedium

                    LiveAdjustButton {
                        id: decreaseTimeBtn
                        visible: !steamPage.isSteamHeating && !steamPage.isPuffing
                        text: steamPage.milkStopActive
                            ? TranslationManager.translate("steam.button.subtractDegree", "-1°")
                            : TranslationManager.translate("steam.button.subtract5", "-5 s")
                        accessibleName: steamPage.milkStopActive
                            ? TranslationManager.translate("steam.decreaseMilkTarget", "Decrease milk temperature target by 1 degree")
                            : TranslationManager.translate("steam.decreaseTime", "Decrease steam time by 5 seconds")
                        KeyNavigation.tab: increaseTimeBtn
                        KeyNavigation.backtab: steamPage.lastVisiblePresetPill() ?? steamingFlowSlider
                        onClicked: steamPage.adjustSteamEnd(-1)
                    }

                    Text {
                        id: steamProgressText
                        text: steamPage.liveProgressText
                        color: Theme.textColor
                        font: Theme.timerFont
                    }

                    LiveAdjustButton {
                        id: increaseTimeBtn
                        visible: !steamPage.isSteamHeating && !steamPage.isPuffing
                        text: steamPage.milkStopActive
                            ? TranslationManager.translate("steam.button.addDegree", "+1°")
                            : TranslationManager.translate("steam.button.add5", "+5 s")
                        accessibleName: steamPage.milkStopActive
                            ? TranslationManager.translate("steam.increaseMilkTarget", "Increase milk temperature target by 1 degree")
                            : TranslationManager.translate("steam.increaseTime", "Increase steam time by 5 seconds")
                        KeyNavigation.tab: steamingFlowSlider
                        KeyNavigation.backtab: decreaseTimeBtn
                        onClicked: steamPage.adjustSteamEnd(1)
                    }
                }

                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    visible: steamPage.milkProbePresent
                    text: steamPage.liveMilkDetailText
                    color: Theme.textSecondaryColor
                    font: Theme.subtitleFont
                }

                // Progress bar
                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: steamProgressText.width + decreaseTimeBtn.width + increaseTimeBtn.width + Theme.spacingMedium * 2
                    height: Theme.scaled(8)
                    radius: Theme.scaled(4)
                    color: Theme.surfaceColor

                    Rectangle {
                        width: {
                            if (steamPage.isSteamHeating) {
                                return parent.width * Math.min(1, steamPage.currentSteamTemp / steamPage.targetSteamTemp)
                            } else if (steamPage.isPuffing && SteamService.state.steamAutoFlushSeconds > 0) {
                                return parent.width * Math.min(1, SteamService.state.steamAutoFlushCountdown / SteamService.state.steamAutoFlushSeconds)
                            } else if (steamPage.milkStopActive) {
                                return parent.width * Math.min(1, SteamService.state.milkTemperatureC / SteamService.state.milkTargetC)
                            } else {
                                return parent.width * Math.min(1, SteamService.state.shotTime / SteamService.state.steamTimeout)
                            }
                        }
                        height: parent.height
                        radius: Theme.scaled(4)
                        color: steamPage.isSteamHeating ? Theme.warningColor : (steamPage.isPuffing ? Theme.secondaryColor : Theme.primaryColor)
                    }
                }

            }

            Item { Layout.fillHeight: true }

            // Full-width Steam Flow control
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.scaled(40)
                Layout.rightMargin: Theme.scaled(40)
                spacing: Theme.scaled(12)

                Tr {
                    Layout.alignment: Qt.AlignHCenter
                    key: "steam.label.steamFlow"
                    fallback: "Steam Flow"
                    color: Theme.textSecondaryColor
                    font: Theme.bodyFont
                }

                ValueInput {
                    id: steamingFlowSlider
                    enabled: SteamService.ready
                    saving: steamPage.saving
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(80)
                    from: 40
                    to: 250
                    stepSize: 5
                    decimals: 0
                    value: SteamService.state.steamFlow
                    displayText: steamPage.flowToDisplay(effectiveValue)
                    accessibleName: TranslationManager.translate("steam.label.steamFlow", "Steam Flow")
                    KeyNavigation.tab: steamPage.firstLiveActionButton()
                                       ?? steamPage.firstVisiblePresetPill()
                                       ?? steamingFlowSlider
                    // KeyNavigation refuses an invisible target, and +5s hides during
                    // heating and puffing.
                    KeyNavigation.backtab: increaseTimeBtn.visible
                                           ? increaseTimeBtn
                                           : (steamPage.lastVisiblePresetPill() ?? steamingFlowSlider)
                    // BLE write deferred to commit (PR Kulitorum/Decenza#782 pattern); only the
                    // commit writes MMR, unverified (neither de1app nor decaid verifies one).
                    // On-device testing across many slider drags needed zero retries, and an
                    // abandoned write drops its dedup-cache entry (DE1Device::onWriteAbandoned),
                    // so the next commit re-sends: a lost write costs one more commit.
                    onValueCommitted: function(newValue) { steamPage.requestCurrentPresetFlow(newValue) }
                }

                Tr {
                    Layout.alignment: Qt.AlignHCenter
                    key: "steam.hint.flowHint"
                    fallback: "Low = flat, High = foamy"
                    color: Theme.textSecondaryColor
                    font: Theme.labelFont
                }
            }

            } // end timer view ColumnLayout

            // === CHART VIEW ===
            ColumnLayout {
                visible: steamPage.steamViewMode === "chart"
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: Theme.scaled(8)

                SteamGraph {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                }

                // Condensed info row
                RowLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignHCenter
                    spacing: Theme.spacingLarge

                    Text {
                        text: steamPage.liveProgressText
                        color: Theme.textColor
                        font: Theme.subtitleFont
                        Accessible.ignored: true
                    }

                    Text {
                        visible: steamPage.milkProbePresent
                        text: steamPage.liveMilkDetailText
                        color: Theme.textSecondaryColor
                        font: Theme.subtitleFont
                        Accessible.ignored: true
                    }

                    Text {
                        text: steamPage.flowToDisplay(SteamService.state.steamFlow) + " mL/s"
                        color: Theme.flowColor
                        font: Theme.subtitleFont
                        Accessible.ignored: true
                    }

                    Text {
                        text: steamPage.currentSteamTempText
                        color: Theme.temperatureColor
                        font: Theme.subtitleFont
                        Accessible.ignored: true
                    }
                }
            }

            // This view has no Flickable (the page's only one wraps the settings editor),
            // so content past the bottom edge clips. The row sits outside the timer/chart
            // switch so Stop is in both views.
            RowLayout {
                id: liveActionRow
                Layout.alignment: Qt.AlignHCenter
                // Mirrors the child's condition rather than reading its `.visible`: an
                // EFFECTIVE-visibility read would latch the row off permanently the first
                // time it existed while hidden.
                visible: SteamService.state.isHeadless
                spacing: Theme.spacingMedium

                readonly property int buttonWidth: Theme.scaled(200)
                readonly property int buttonHeight: Theme.scaled(60)

            // With steamTwoTapStop on, the first tap soft-stops and the second purges;
            // otherwise one tap stops and purges.
            Rectangle {
                id: steamStopButton
                Layout.preferredWidth: liveActionRow.buttonWidth
                Layout.preferredHeight: liveActionRow.buttonHeight
                visible: SteamService.state.isHeadless
                radius: Theme.cardRadius
                readonly property bool isPurge: steamPage.steamSoftStopped && SteamService.state.steamTwoTapStop
                readonly property color baseFill: isPurge ? Theme.primaryColor : Theme.errorColor
                color: stopTapHandler.isPressed ? Qt.darker(baseFill, 1.2) : baseFill
                border.color: Theme.primaryContrastColor
                border.width: Theme.scaled(2)

                activeFocusOnTab: true
                // stopTapHandler carries role/name/focusable.
                Accessible.ignored: true
                Keys.onReturnPressed: function(event) { stopTapHandler.accessibleClicked(); event.accepted = true }
                Keys.onSpacePressed:  function(event) { stopTapHandler.accessibleClicked(); event.accepted = true }
                // Accepting unconditionally would trap focus here when no pill exists.
                Keys.onTabPressed: function(event) {
                    var next = steamPage.firstVisiblePresetPill()
                    if (next) {
                        next.forceActiveFocus(Qt.TabFocusReason)
                        event.accepted = true
                    }
                }
                Keys.onBacktabPressed: function(event) {
                    // Mirrors the forward path: the flow slider precedes Stop in timer view.
                    var back = steamPage.steamViewMode === "timer"
                               ? steamingFlowSlider
                               : steamPage.lastVisiblePresetPill()
                    if (back) {
                        back.forceActiveFocus(Qt.TabFocusReason)
                        event.accepted = true
                    }
                }

                Text {
                    id: stopButtonText
                    anchors.centerIn: parent
                    // DO NOT use steam.button.purge: its shipped translations say Stop
                    // (de "Stopp", ar "إيقاف"). Only steam.label.purge is translated as a purge.
                    text: steamStopButton.isPurge
                          ? TranslationManager.translate("steam.label.purge", "Purge")
                          : TranslationManager.translate("steam.button.stop", "STOP")
                    color: Theme.textOnFill(steamStopButton.baseFill)
                    font.pixelSize: Theme.scaled(24)
                    font.weight: Font.Bold
                    // Uppercased here so the sentence-case purge key can be shouted.
                    font.capitalization: Font.AllUppercase
                    Accessible.ignored: true
                }

                // TapHandler for touch responsiveness
                AccessibleTapHandler {
                    id: stopTapHandler
                    anchors.fill: parent
                    enabled: steamPage.pendingNavigationAction === ""
                    accessibleName: steamPage.steamSoftStopped ? TranslationManager.translate("steam.accessible.purge", "Purge the steam wand") : TranslationManager.translate("steam.accessible.stop", "Stop steaming")
                    accessibleItem: steamStopButton
                    onAccessibleClicked: steamPage.stopSteamFromPage()
                }
            }

            } // end Stop action row

            Item { Layout.preferredHeight: Theme.scaled(20) }
        }

        // === SETTINGS VIEW ===
        ColumnLayout {
            visible: !steamPage.isSteaming && !steamPage.steamSoftStopped && !steamPage.isSteamHeating && !steamPage.isPuffing
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: Theme.scaled(12)

            // Steam heater heating indicator
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(60)
                color: Theme.cardBackgroundColor
                radius: Theme.cardRadius
                visible: steamPage.isHeatingUp

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: Theme.scaled(12)
                    spacing: Theme.scaled(15)

                    // Heating icon
                    ThemedIcon {
                        source: "qrc:/icons/temperature.svg"
                        iconSize: Theme.scaled(28)
                        color: Theme.warningColor

                        SequentialAnimation on opacity {
                            running: steamPage.isHeatingUp
                            loops: Animation.Infinite
                            NumberAnimation { from: 0.4; to: 1.0; duration: 600 }
                            NumberAnimation { from: 1.0; to: 0.4; duration: 600 }
                        }
                    }

                    Column {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(4)

                        Tr {
                            key: "steam.label.heatingUp"
                            fallback: "Heating steam..."
                            color: Theme.textColor
                            font.pixelSize: Theme.scaled(14)
                            font.bold: true
                        }

                        // Progress bar
                        Rectangle {
                            width: parent.width
                            height: Theme.scaled(6)
                            radius: Theme.scaled(3)
                            color: Theme.backgroundColor

                            Rectangle {
                                width: parent.width * Math.min(1, Math.max(0, steamPage.currentSteamTemp / steamPage.targetSteamTemp))
                                height: parent.height
                                radius: parent.radius
                                color: Theme.warningColor
                            }
                        }
                    }

                    Text {
                        text: steamPage.steamTempPairText
                        color: Theme.textSecondaryColor
                        font.pixelSize: Theme.scaled(14)
                    }
                }
            }

            // Pitcher Presets Section
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(90)
                color: Theme.cardBackgroundColor
                radius: Theme.cardRadius

                RowLayout {
                    anchors.fill: parent
                    anchors.margins: Theme.scaled(12)
                    spacing: Theme.scaled(20)

                    Tr {
                        key: "steam.label.presets"
                        fallback: "Presets"
                        color: Theme.textColor
                        font.pixelSize: Theme.scaled(24)
                    }

                    // Pitcher preset buttons with drag-and-drop
                    Row {
                        id: pitcherPresetsRow
                        spacing: Theme.scaled(8)

                        property int draggedIndex: -1

                        Repeater {
                            id: pitcherRepeater
                            model: SteamService.state.steamPitcherPresets

                            RepeaterDelegateItem {
                                id: pitcherDelegate

                                required property int index
                                required property var modelData

                                width: pitcherPill.width
                                height: Theme.scaled(36)

                                itemIndex: pitcherDelegate.index
                                focusTarget: pitcherPill

                                Rectangle {
                                    id: pitcherPill
                                    readonly property bool pitcherDisabled: pitcherDelegate.modelData.disabled === true
                                    readonly property bool pitcherSelected: SteamLabels.pitcherIsSelected(pitcherDelegate.itemIndex)

                                    width: pitcherText.implicitWidth + 24
                                    height: Theme.scaled(36)
                                    radius: Theme.scaled(18)
                                    color: pitcherPill.pitcherSelected
                                        ? (pitcherPill.pitcherDisabled ? Theme.textSecondaryColor : Theme.primaryColor)
                                        : Theme.insetBackgroundColor
                                    border.color: pitcherPill.pitcherSelected && !pitcherPill.pitcherDisabled ? Theme.primaryColor : Theme.textSecondaryColor
                                    border.width: 1
                                    opacity: dragArea.drag.active ? 0.8 : 1.0

                                    function applyPitcher() {
                                        if (AppShell.debugLiveView
                                                && !SteamService.state.isSteaming)
                                            return
                                        steamPage.requestPageAction("steam-select-pitcher", { index: pitcherDelegate.itemIndex })
                                    }

                                    activeFocusOnTab: true
                                    Accessible.role: Accessible.Button
                                    Accessible.name: {
                                        var label = SteamLabels.pitcherName(pitcherDelegate.modelData) + " " + TranslationManager.translate("steam.accessibility.preset", "preset")
                                        if (pitcherDisabled)
                                            label += ", " + TranslationManager.translate("steam.accessibility.presetOff", "turns steam heater off")
                                        var pitcherWt = pitcherDelegate.modelData.pitcherWeightG ?? 0
                                        if (pitcherWt > 0 && !pitcherDisabled)
                                            label += ", " + TranslationManager.translate("steam.accessibility.pitcherWeight", "pitcher") + " " + pitcherWt.toFixed(0) + "g"
                                        if (pitcherSelected)
                                            label += ", " + TranslationManager.translate("accessibility.selected", "selected")
                                        return label
                                    }
                                    // The built-in "Heater off" entry cannot be edited.
                                    Accessible.description: pitcherPill.pitcherDisabled
                                        ? ""
                                        : TranslationManager.translate("steam.accessibility.pitcherEditHint", "Double-tap or long-press to edit preset.")
                                    Accessible.focusable: true
                                    Accessible.onPressAction: pitcherPill.applyPitcher()

                                    Keys.onReturnPressed: function(event) {
                                        pitcherPill.applyPitcher()
                                        event.accepted = true
                                    }
                                    Keys.onSpacePressed: function(event) {
                                        pitcherPill.applyPitcher()
                                        event.accepted = true
                                    }
                                    Keys.onLeftPressed: function(event) {
                                        if (pitcherDelegate.index > 0) steamPage.focusPitcherAt(pitcherDelegate.index - 1)
                                        event.accepted = true
                                    }
                                    Keys.onRightPressed: function(event) {
                                        if (pitcherDelegate.index < pitcherRepeater.count - 1) steamPage.focusPitcherAt(pitcherDelegate.index + 1)
                                        event.accepted = true
                                    }
                                    Keys.onTabPressed: function(event) {
                                        if (pitcherDelegate.index < pitcherRepeater.count - 1)
                                            steamPage.focusPitcherAt(pitcherDelegate.index + 1)
                                        else
                                            addPitcherButton.forceActiveFocus(Qt.TabFocusReason)
                                        event.accepted = true
                                    }
                                    Keys.onBacktabPressed: function(event) {
                                        if (pitcherDelegate.index > 0)
                                            steamPage.focusPitcherAt(pitcherDelegate.index - 1)
                                        else if (steamPage.realScaleConnected)
                                            savePitcherWeightBtn.forceActiveFocus(Qt.TabFocusReason)
                                        else
                                            steamTempSlider.forceActiveFocus(Qt.TabFocusReason)
                                        event.accepted = true
                                    }

                                    Drag.active: dragArea.drag.active
                                    Drag.source: pitcherDelegate
                                    Drag.hotSpot.x: width / 2
                                    Drag.hotSpot.y: height / 2

                                    states: State {
                                        when: dragArea.drag.active
                                        ParentChange { target: pitcherPill; parent: pitcherPresetsRow }
                                        AnchorChanges { target: pitcherPill; anchors.verticalCenter: undefined }
                                    }

                                    Text {
                                        id: pitcherText
                                        anchors.centerIn: parent
                                        text: SteamLabels.pitcherName(pitcherDelegate.modelData)
                                        color: pitcherPill.pitcherSelected
                                            ? Theme.textOnFill(pitcherPill.color)
                                            : (pitcherPill.pitcherDisabled ? Theme.textSecondaryColor : Theme.textColor)
                                        font: Theme.bodyFont
                                        Accessible.ignored: true
                                    }

                                    MouseArea {
                                        id: dragArea
                                        anchors.fill: parent
                                        drag.target: pitcherPill
                                        drag.axis: Drag.XAxis

                                        property bool held: false
                                        property bool moved: false

                                        onPressed: {
                                            dragArea.held = false
                                            dragArea.moved = false
                                            holdTimer.start()
                                        }

                                        onReleased: {
                                            holdTimer.stop()
                                            if (!dragArea.moved && !dragArea.held) {
                                                pitcherPill.applyPitcher()
                                            }
                                            pitcherPill.Drag.drop()
                                            pitcherPresetsRow.draggedIndex = -1
                                        }

                                        onPositionChanged: {
                                            if (dragArea.drag.active) {
                                                dragArea.moved = true
                                                pitcherPresetsRow.draggedIndex = pitcherDelegate.itemIndex
                                            }
                                        }

                                        // The built-in "Heater off" entry is not in the stored
                                        // array, and SettingsBrew's refusal to edit it is invisible
                                        // here, so refuse at the gesture.
                                        onDoubleClicked: {
                                            holdTimer.stop()
                                            if (pitcherPill.pitcherDisabled)
                                                return
                                            dragArea.held = true  // suppresses selection on release
                                            steamPage.editingPitcherIndex = pitcherDelegate.itemIndex
                                            editPitcherNameInput.text = pitcherDelegate.modelData.name
                                            editPitcherPopup.open()
                                        }

                                        Timer {
                                            id: holdTimer
                                            interval: 500
                                            onTriggered: {
                                                if (!dragArea.moved && !pitcherPill.pitcherDisabled) {
                                                    dragArea.held = true
                                                    steamPage.editingPitcherIndex = pitcherDelegate.itemIndex
                                                    editPitcherNameInput.text = pitcherDelegate.modelData.name
                                                    editPitcherPopup.open()
                                                }
                                            }
                                        }
                                    }
                                }

                                DropArea {
                                    anchors.fill: parent
                                    onEntered: function(drag) {
                                        // The pitcher pills are this page's only drag source; the cast
                                        // drops anything else.
                                        var src = drag.source as RepeaterDelegateItem
                                        if (!src || src === pitcherDelegate) return
                                        var fromIndex = src.itemIndex
                                        var toIndex = pitcherDelegate.itemIndex
                                        if (fromIndex !== toIndex) {
                                            const presets = SteamService.state.steamPitcherPresets
                                            steamPage.beginEditorRequest("move-preset",
                                                { fromIndex: fromIndex,
                                                  expectedFromName: presets[fromIndex].name,
                                                  toIndex: toIndex,
                                                  expectedToName: presets[toIndex].name }, "")
                                        }
                                    }
                                }
                            }
                        }

                        Rectangle {
                            id: addPitcherButton
                            width: Theme.scaled(36)
                            height: Theme.scaled(36)
                            radius: Theme.scaled(18)
                            color: Theme.backgroundColor
                            border.color: Theme.textSecondaryColor
                            border.width: 1

                            activeFocusOnTab: true
                            // Its AccessibleTapHandler carries role/name/focusable.
                            Accessible.ignored: true
                            KeyNavigation.tab: milkTargetInput.visible ? milkTargetInput : durationSlider
                            KeyNavigation.backtab: pitcherRepeater.count > 0
                                ? steamPage.pitcherFocusTarget(pitcherRepeater.count - 1)
                                : durationSlider
                            Keys.onReturnPressed: function(event) { addPitcherDialog.open(); event.accepted = true }
                            Keys.onSpacePressed:  function(event) { addPitcherDialog.open(); event.accepted = true }

                            Text {
                                anchors.centerIn: parent
                                text: "+"
                                color: Theme.textColor
                                font.pixelSize: Theme.scaled(20)
                                Accessible.ignored: true
                            }

                            // TapHandler for touch responsiveness
                            AccessibleTapHandler {
                                anchors.fill: parent
                                accessibleName: TranslationManager.translate("steam.accessible.addPreset", "Add new steam preset")
                                accessibleItem: addPitcherButton
                                onAccessibleClicked: addPitcherDialog.open()
                            }
                        }
                    }

                    Item { Layout.fillWidth: true }

                    Tr {
                        key: "steam.hint.presetReorder"
                        fallback: "Drag to reorder, hold or double-click to edit"
                        color: Theme.textSecondaryColor
                        font: Theme.labelFont
                    }
                }
            }

            // Settings frame
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: Theme.cardBackgroundColor
                radius: Theme.cardRadius

                Flickable {
                    id: editorFlick
                    anchors.fill: parent
                    anchors.margins: Theme.scaled(16)
                    contentWidth: width
                    contentHeight: editorColumn.implicitHeight
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    flickableDirection: Flickable.VerticalFlick
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                ColumnLayout {
                    id: editorColumn
                    // Not editorReady: the number boxes take taps during a save.
                    enabled: SteamService.ready
                    // The attached scrollbar sits over the Flickable's right edge (qtquicktemplates
                    // qquickscrollbar.cpp:1139-1146); reserved even while hidden so controls never shift.
                    width: editorFlick.width - editorFlick.ScrollBar.vertical.width - Theme.scaled(8)
                    spacing: Theme.scaled(8)

                    // Placeholder for an "Off" preset, whose rows below are hidden
                    Item {
                        visible: steamPage.currentPitcherDisabled
                        Layout.fillWidth: true
                        Layout.preferredHeight: Theme.scaled(160)

                        Tr {
                            anchors.centerIn: parent
                            key: "steam.offPresetNotice"
                            fallback: "Steam heater off for this preset."
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.scaled(20)
                            horizontalAlignment: Text.AlignHCenter
                        }
                    }

                    // Milk temperature that ends the steam, one for every pitcher
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(16)
                        visible: steamPage.milkProbePresent

                        Column {
                            Layout.fillWidth: true
                            spacing: Theme.scaled(4)
                            Tr {
                                width: parent.width
                                elide: Text.ElideRight
                                key: "steam.label.milkTarget"
                                fallback: "Stop at milk temperature"
                                color: Theme.textColor
                                font.pixelSize: Theme.scaled(24)
                                Accessible.ignored: true
                            }
                            Text {
                                width: parent.width
                                elide: Text.ElideRight
                                text: steamPage.milkText(SteamService.state.milkTemperatureC)
                                color: Theme.textSecondaryColor
                                font: Theme.labelFont
                            }
                        }

                        ValueInput {
                            id: milkTargetInput
                            Layout.preferredWidth: Theme.scaled(180)
                            // One step below the lowest target is Off, which is how the host reads it.
                            from: Theme.cToDisplay(steamPage.minMilkTargetC) - 1
                            to: Theme.cToDisplay(steamPage.maxMilkTargetC)
                            stepSize: 1
                            decimals: 0
                            suffix: Theme.tempUnitSuffix()
                            readonly property bool off: effectiveValue <= from
                            saving: steamPage.saving
                            value: SteamService.state.milkTargetC > 0
                                ? Theme.cToDisplay(SteamService.state.milkTargetC) : from
                            displayText: off ? TranslationManager.translate("common.off", "Off") : ""
                            rangeText: TranslationManager.translate("common.off", "Off") + " \u2014 "
                                       + Theme.formatTemperature(steamPage.maxMilkTargetC, 0)
                            valueColor: off ? Theme.textSecondaryColor : Theme.temperatureColor
                            accessibleName: TranslationManager.translate("steam.label.milkTarget", "Stop at milk temperature")
                            KeyNavigation.tab: durationSlider
                            KeyNavigation.backtab: addPitcherButton
                            onValueCommitted: function(newValue) {
                                steamPage.requestMilkTarget(Theme.displayToC(newValue))
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.textSecondaryColor; opacity: 0.3; visible: steamPage.milkProbePresent }

                    // Duration (per-pitcher, auto-saves)
                    RowLayout {
                        id: durationRow
                        Layout.fillWidth: true
                        spacing: Theme.scaled(16)
                        visible: !steamPage.currentPitcherDisabled

                        Tr { id: durationFallbackHint; key: "steam.hint.durationFallback"; fallback: "Used when milk isn't weighed"; visible: false }
                        Tr { id: durationMilkStopHint; key: "steam.hint.durationMilkStop"; fallback: "Not used: milk temperature stops the steam"; visible: false }
                        readonly property string durationHint: steamPage.milkStopActive ? durationMilkStopHint.text
                            : steamPage.weightTimingActive ? durationFallbackHint.text : ""

                        Column {
                            // Fills the row up to the value box, so the hint line elides instead of running under it.
                            Layout.fillWidth: true
                            spacing: Theme.scaled(4)
                            Tr {
                                key: "steam.label.duration"
                                fallback: "Duration"
                                color: Theme.textColor
                                font.pixelSize: Theme.scaled(24)
                                Accessible.ignored: true
                            }
                            Text {
                                // Opacity, not visible: the line stays reserved so toggling never shifts the layout.
                                opacity: durationRow.durationHint !== "" ? 1 : 0
                                width: parent.width
                                elide: Text.ElideRight
                                text: durationRow.durationHint || durationFallbackHint.text
                                color: Theme.textSecondaryColor
                                font: Theme.labelFont
                                Accessible.ignored: true
                            }
                        }

                        ValueInput {
                            id: durationSlider
                            SettingsSearch.route: "steam"
                            SettingsSearch.title: TranslationManager.translate("settings.search.steamDuration", "Steam duration")
                            SettingsSearch.keywords: ["steam", "time", "pitcher"]
                            Layout.preferredWidth: Theme.scaled(180)
                            from: 1
                            to: 120
                            stepSize: 1
                            decimals: 0
                            suffix: " s"
                            saving: steamPage.saving
                            value: steamPage.getCurrentPitcherDuration()
                            valueColor: Theme.primaryTextColor
                            accessibleName: TranslationManager.translate("steam.label.duration", "Duration")
                                + (durationRow.durationHint !== "" ? ", " + durationRow.durationHint : "")
                            KeyNavigation.tab: flowSlider
                            KeyNavigation.backtab: milkTargetInput.visible ? milkTargetInput : addPitcherButton
                            onValueCommitted: function(newValue) {
                                steamPage.requestCurrentPresetDuration(newValue)
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.textSecondaryColor; opacity: 0.3; visible: !steamPage.currentPitcherDisabled }

                    // Steam Flow (per-pitcher, auto-saves)
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(16)
                        visible: !steamPage.currentPitcherDisabled

                        Column {
                            Tr {
                                key: "steam.label.steamFlow"
                                fallback: "Steam Flow"
                                color: Theme.textColor
                                font.pixelSize: Theme.scaled(24)
                            }
                            Tr {
                                key: "steam.hint.flowHint"
                                fallback: "Low = flat, High = foamy"
                                color: Theme.textSecondaryColor
                                font: Theme.labelFont
                            }
                        }

                        Item { Layout.fillWidth: true }

                        ValueInput {
                            id: flowSlider
                            SettingsSearch.route: "steam"
                            SettingsSearch.title: TranslationManager.translate("steam.label.steamFlow", "Steam Flow")
                            SettingsSearch.keywords: ["steam", "flow", "pitcher"]
                            Layout.preferredWidth: Theme.scaled(180)
                            from: 40
                            to: 250
                            stepSize: 5
                            decimals: 0
                            saving: steamPage.saving
                            value: steamPage.getCurrentPitcherFlow()
                            displayText: steamPage.flowToDisplay(effectiveValue)
                            valueColor: Theme.primaryTextColor
                            accessibleName: TranslationManager.translate("steam.label.steamFlow", "Steam Flow")
                            KeyNavigation.tab: steamTempSlider
                            KeyNavigation.backtab: durationSlider
                            onValueCommitted: function(newValue) {
                                steamPage.requestCurrentPresetFlow(newValue)
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.textSecondaryColor; opacity: 0.3; visible: !steamPage.currentPitcherDisabled }

                    // Temperature (per-pitcher, auto-saves)
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(16)
                        visible: !steamPage.currentPitcherDisabled

                        Column {
                            Tr {
                                key: "steam.label.temperature"
                                fallback: "Temperature"
                                color: Theme.textColor
                                font.pixelSize: Theme.scaled(24)
                            }
                            Tr {
                                key: "steam.hint.temperatureHint"
                                fallback: "Higher = drier steam"
                                color: Theme.textSecondaryColor
                                font: Theme.labelFont
                            }
                        }

                        Item { Layout.fillWidth: true }

                        ValueInput {
                            id: steamTempSlider
                            SettingsSearch.route: "steam"
                            SettingsSearch.title: TranslationManager.translate("steam.label.temperature.accessible", "Steam Temperature")
                            SettingsSearch.keywords: ["steam", "temperature", "pitcher"]
                            Layout.preferredWidth: Theme.scaled(180)
                            from: Theme.cToDisplay(120)
                            to: Theme.cToDisplay(170)
                            stepSize: 1
                            decimals: 0
                            suffix: Theme.tempUnitSuffix()
                            saving: steamPage.saving
                            // Stored in Celsius; shown and entered in the user's unit.
                            value: Theme.cToDisplay(SteamService.state.steamTemperature)
                            valueColor: Theme.temperatureColor
                            accessibleName: TranslationManager.translate("steam.label.temperature.accessible", "Steam Temperature")
                            KeyNavigation.tab: pitcherWeightInput
                            KeyNavigation.backtab: flowSlider
                            onValueCommitted: function(newValue) {
                                steamPage.requestCurrentPresetTemperature(Theme.displayToC(newValue))
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.textSecondaryColor; opacity: 0.3; visible: !steamPage.currentPitcherDisabled }

                    // Milk pitcher (per-pitcher): empty weight, for net milk (scale − pitcher)
                    // and weight-timed steaming.
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(16)
                        visible: !steamPage.currentPitcherDisabled

                        Column {
                            spacing: Theme.scaled(4)
                            Tr {
                                key: "steam.label.pitcherWeight"
                                fallback: "Milk pitcher"
                                color: Theme.textColor
                                font.pixelSize: Theme.scaled(24)
                                Accessible.ignored: true
                            }
                            Tr {
                                key: "steam.hint.pitcherWeight"
                                fallback: "Empty pitcher weight"
                                color: Theme.textSecondaryColor
                                font: Theme.labelFont
                            }
                            Text {
                                color: Theme.textSecondaryColor
                                font: Theme.labelFont
                                // Fixed height so the line is the same size whichever font draws its text.
                                lineHeightMode: Text.FixedHeight
                                lineHeight: Math.ceil(Theme.labelFont.pixelSize * 1.5)
                                text: {
                                    // Gated on weightTimingActive: effectiveSteamDurationSec returns the
                                    // preset's fixed duration otherwise.
                                    var milk = SteamService.state.lastSteamMilkG
                                    var duration = SteamService.state.lastSteamEffectiveDurationSec
                                    if (steamPage.weightTimingActive && milk > 0 && duration > 0)
                                        return TranslationManager.translate("steam.hint.weightTimed", "Weight-timed") + ": " + milk.toFixed(0) + "g → " + duration + "s"
                                    // Not "": "" collapsed this line in the Wasm client (rows below moved up
                                    // 22px), although qquicktext.cpp:457-470 gives an empty Text an implicit
                                    // height. Cause unknown.
                                    return "\u00a0"
                                }
                                Accessible.ignored: true
                            }
                        }

                        Item { Layout.fillWidth: true }

                        // Same per-preset storage as the Weigh button below.
                        ValueInput {
                            id: pitcherWeightInput
                            SettingsSearch.route: "steam"
                            SettingsSearch.title: TranslationManager.translate("steam.label.pitcherWeight.accessible", "Milk pitcher weight")
                            SettingsSearch.keywords: ["steam", "empty", "jug", "tare"]
                            Layout.preferredWidth: Theme.scaled(150)
                            from: 0
                            to: 1000
                            stepSize: 0.1
                            decimals: 1
                            suffix: " g"
                            saving: steamPage.saving
                            value: steamPage.currentPitcher.pitcherWeightG ?? 0
                            valueColor: Theme.weightColor
                            accessibleName: TranslationManager.translate("steam.label.pitcherWeight.accessible", "Milk pitcher weight")
                            // tareBtn is hidden without a scale.
                            KeyNavigation.tab: (steamPage.realScaleConnected) ? tareBtn : steamRateInput
                            KeyNavigation.backtab: steamTempSlider
                            onValueCommitted: function(newValue) {
                                steamPage.requestCurrentPitcherWeight(newValue)
                            }
                        }

                        // Scale controls: live reading + Tare + Weigh/Clear
                        RowLayout {
                            spacing: Theme.scaled(8)
                            visible: steamPage.realScaleConnected
                            enabled: steamPage.editorReady

                            Text {
                                text: SteamService.state.scaleWeight.toFixed(0) + "g"
                                color: Theme.textSecondaryColor
                                font: Theme.bodyFont
                                Accessible.ignored: true
                            }

                            Rectangle {
                                id: tareBtn
                                Layout.preferredWidth: Theme.scaled(80)
                                Layout.preferredHeight: Theme.scaled(44)
                                radius: Theme.cardRadius
                                color: tareBtnMa.pressed ? Qt.darker(Theme.surfaceColor, 1.2) : Theme.surfaceColor
                                border.color: Theme.borderColor
                                border.width: 1

                                activeFocusOnTab: true
                                Accessible.role: Accessible.Button
                                Accessible.name: TranslationManager.translate("steam.accessible.tare", "Tare scale")
                                Accessible.focusable: true
                                Accessible.onPressAction: tareBtnMa.clicked(null)
                                Keys.onReturnPressed: function(event) { tareBtnMa.clicked(null); event.accepted = true }
                                Keys.onSpacePressed:  function(event) { tareBtnMa.clicked(null); event.accepted = true }
                                KeyNavigation.tab: savePitcherWeightBtn
                                KeyNavigation.backtab: pitcherWeightInput

                                Tr {
                                    anchors.centerIn: parent
                                    key: "steam.label.tare"
                                    fallback: "Tare"
                                    color: Theme.textColor
                                    font: Theme.bodyFont
                                    Accessible.ignored: true
                                }

                                MouseArea { id: tareBtnMa; anchors.fill: parent; onClicked: SteamService.request("tare", {}, SteamService.state.controlContextId) }
                            }

                            // Stores the reading straight away and confirms with a toast. With the
                            // scale at ~0 it becomes "Clear" (storing 0 disables the feature).
                            Rectangle {
                                id: savePitcherWeightBtn
                                readonly property bool isClear: SteamService.state.scaleWeight < 5.0
                                Layout.preferredWidth: Theme.scaled(80)
                                Layout.preferredHeight: Theme.scaled(44)
                                radius: Theme.cardRadius
                                color: {
                                    var base = isClear ? Theme.surfaceColor : Theme.primaryColor
                                    return savePitcherWtMa.pressed ? Qt.darker(base, 1.2) : base
                                }
                                border.color: isClear ? Theme.borderColor : "transparent"
                                border.width: isClear ? 1 : 0

                                activeFocusOnTab: true
                                Accessible.role: Accessible.Button
                                Accessible.name: isClear
                                    ? TranslationManager.translate("steam.label.clearPitcherWeight", "Clear pitcher weight")
                                    : TranslationManager.translate("steam.accessible.weighPitcher", "Weigh empty pitcher from the scale")
                                Accessible.focusable: true
                                Accessible.onPressAction: savePitcherWtMa.clicked(null)
                                Keys.onReturnPressed: function(event) { savePitcherWtMa.clicked(null); event.accepted = true }
                                Keys.onSpacePressed:  function(event) { savePitcherWtMa.clicked(null); event.accepted = true }
                                KeyNavigation.tab: steamRateInput
                                KeyNavigation.backtab: tareBtn

                                Text {
                                    anchors.centerIn: parent
                                    text: savePitcherWeightBtn.isClear
                                        ? TranslationManager.translate("steam.label.clear", "Clear")
                                        : TranslationManager.translate("steam.label.weigh", "Weigh")
                                    color: savePitcherWeightBtn.isClear ? Theme.textColor : Theme.primaryContentColor
                                    font: Theme.bodyFont
                                    Accessible.ignored: true
                                }

                                MouseArea {
                                    id: savePitcherWtMa
                                    anchors.fill: parent
                                    onClicked: {
                                        var idx = SteamService.state.selectedSteamPitcher
                                        var preset = SteamService.getSteamPitcherPreset(idx)
                                        var pName = SteamLabels.pitcherName(preset)
                                        if (steamPage.pendingEditorRequestId !== "") return
                                        const operation = savePitcherWeightBtn.isClear
                                            ? "clear-pitcher-weight" : "store-current-pitcher-weight"
                                        steamPage.beginEditorRequest(operation,
                                            { index: idx, expectedName: preset ? preset.name : "" }, pName)
                                    }
                                }
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.textSecondaryColor; opacity: 0.3; visible: !steamPage.currentPitcherDisabled }

                    // ── Weight-timed steaming: header, explanation, master on/off ──
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(4)
                        visible: !steamPage.currentPitcherDisabled

                        Tr {
                            Layout.fillWidth: true
                            key: "steam.weightTimed.title"
                            fallback: "Weight-timed steaming"
                            color: Theme.textColor
                            font.pixelSize: Theme.scaled(26)
                            font.bold: true
                            Accessible.ignored: true
                        }
                        Tr {
                            Layout.fillWidth: true
                            key: "steam.weightTimed.summaryPerPitcher"
                            fallback: "Weigh the milk before steaming. The app uses that weight to set the steam time; hold and move the pitcher while steaming. Calibrate each pitcher using a weighed steam or enter its steam rate by hand."
                            wrapMode: Text.WordWrap
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.labelFont.pixelSize
                        }
                    }

                    // Off by default; calibrating turns it on. Off keeps the calibration.
                    StyledSwitch {
                        SettingsSearch.route: "steam"
                        SettingsSearch.title: TranslationManager.translate("steam.weightTimed.enable", "Enable weight-timed steaming")
                        SettingsSearch.keywords: ["steam", "milk", "weight", "timed", "jug"]
                        Layout.fillWidth: true
                        text: TranslationManager.translate("steam.weightTimed.enable", "Enable weight-timed steaming")
                        accessibleName: text
                        enabled: steamPage.editorReady
                        checked: SteamService.state.milkAutoCaptureEnabled
                        onToggled: {
                            steamPage.beginEditorRequest("set-milk-auto-capture",
                                { enabled: checked }, "")
                        }
                    }

                    // The Brew dialog's bell: one preference for the dose and the milk ding.
                    StyledSwitch {
                        id: captureSoundSwitch
                        SettingsSearch.route: "steam"
                        SettingsSearch.title: TranslationManager.translate("steam.weightTimed.captureSound", "Play a sound when a weight is captured")
                        SettingsSearch.keywords: ["steam", "milk", "sound", "bell", "beep", "ding"]
                        Layout.fillWidth: true
                        text: TranslationManager.translate("steam.weightTimed.captureSound", "Play a sound when a weight is captured")
                        accessibleName: text
                        // One write at a time: a second sent on the same revision is refused as stale.
                        property string pendingId: ""
                        enabled: RecipeContext.ready && pendingId === ""
                        checked: RecipeContext.preferences.doseCaptureSoundEnabled === true
                        Connections {
                            target: RecipeContext
                            function onPreferenceCompleted(requestId, name, success, preferences, reason) {
                                if (requestId !== captureSoundSwitch.pendingId)
                                    return
                                captureSoundSwitch.pendingId = ""
                                if (!success)
                                    steamPage.showPitcherToast(TranslationManager.translate(
                                        "steam.weightTimed.captureSoundFailed", "The capture sound setting was not saved."), true)
                            }
                        }
                        onToggled: {
                            pendingId = RecipeContext.newRequestId()
                            RecipeContext.setPreference(pendingId, "doseCaptureSoundEnabled",
                                                        checked, RecipeContext.revision)
                            // The toggle replaced the binding; the host's answer sets the value.
                            checked = Qt.binding(function() {
                                return RecipeContext.preferences.doseCaptureSoundEnabled === true
                            })
                        }
                    }

                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.textSecondaryColor; opacity: 0.3; visible: !steamPage.currentPitcherDisabled }

                    // ── Steam rate. "Use last steam" is offered only for the pitcher
                    // that steam was with. ──
                    ColumnLayout {
                        id: steamRateSection
                        Layout.fillWidth: true
                        spacing: Theme.scaled(8)
                        visible: !steamPage.currentPitcherDisabled
                        readonly property bool calibrated: steamPage.currentPitcherRate > 0
                        readonly property bool hasLast: SteamService.state.lastSteamPourMilkG > 0 && SteamService.state.lastSteamTimeS > 0
                        readonly property string lastPitcherName: hasLast ? SteamService.state.lastSteamPitcherName : ""
                        readonly property bool lastIsThisPitcher: lastPitcherName !== ""
                                                                  && lastPitcherName === steamPage.currentPitcherName

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.scaled(16)

                            Column {
                                Tr {
                                    key: "steam.rate.title"
                                    fallback: "Steam rate"
                                    color: Theme.textColor
                                    font.pixelSize: Theme.scaled(24)
                                }
                                Text {
                                    text: steamRateSection.calibrated
                                          ? TranslationManager.translate("steam.rate.valueFor", "%1: %2 sec per gram of milk")
                                                .arg(steamPage.currentPitcherName).arg(steamPage.currentPitcherRate.toFixed(2))
                                          : TranslationManager.translate("steam.rate.uncalibratedFor", "%1 is not calibrated yet. It steams for its set duration until you calibrate it.")
                                                .arg(steamPage.currentPitcherName)
                                    color: Theme.textSecondaryColor
                                    font: Theme.labelFont
                                }
                            }

                            Item { Layout.fillWidth: true }

                            ValueInput {
                                id: steamRateInput
                                SettingsSearch.route: "steam"
                                SettingsSearch.title: TranslationManager.translate("steam.rate.title.accessible", "Steam rate seconds per gram")
                                SettingsSearch.keywords: ["steam", "calibration", "milk", "weight", "time"]
                                Layout.preferredWidth: Theme.scaled(170)
                                from: 0
                                to: Math.max(steamPage.maxEnteredRate, steamPage.currentPitcherRate)
                                stepSize: 0.01
                                decimals: 2
                                suffix: TranslationManager.translate("steam.rate.suffix", " s/g")
                                saving: steamPage.saving
                                value: steamPage.currentPitcherRate
                                valueColor: Theme.primaryTextColor
                                accessibleName: TranslationManager.translate("steam.rate.title.accessible", "Steam rate seconds per gram")
                                KeyNavigation.tab: pitcherRepeater.count > 0 ? steamPage.pitcherFocusTarget(0) : addPitcherButton
                                KeyNavigation.backtab: (steamPage.realScaleConnected) ? savePitcherWeightBtn : pitcherWeightInput
                                onValueCommitted: function(newValue) {
                                    // A measured rate above the entry limit can only be
                                    // lowered, and lowering it lands on the limit.
                                    if (newValue > steamPage.maxEnteredRate) {
                                        if (newValue >= steamPage.currentPitcherRate)
                                            return
                                        newValue = steamPage.maxEnteredRate
                                    }
                                    steamPage.beginEditorRequest("set-preset-seconds-per-gram",
                                        { index: SteamService.state.selectedSteamPitcher,
                                          expectedName: steamPage.currentPitcherName,
                                          value: newValue }, "")
                                }
                            }
                        }

                        // Calibrate from the last steam session; also turns weight-timing on.
                        RowLayout {
                            id: useLastSteamRow
                            Layout.fillWidth: true
                            spacing: Theme.scaled(12)

                            Text {
                                Layout.fillWidth: true
                                text: steamRateSection.lastIsThisPitcher
                                      ? TranslationManager.translate("steam.lastSteam.valuesGlobal", "Last steam: %1 g milk → %2 s")
                                            .arg(SteamService.state.lastSteamPourMilkG.toFixed(0)).arg(Math.round(SteamService.state.lastSteamTimeS))
                                      : steamRateSection.lastPitcherName !== ""
                                        ? TranslationManager.translate("steam.lastSteam.otherPitcher", "The last steam was with %1. Select it to calibrate from that steam.")
                                              .arg(steamRateSection.lastPitcherName)
                                        : TranslationManager.translate("steam.lastSteam.none", "Steam a weighed pitcher to your liking first, then come back here.")
                                color: Theme.textSecondaryColor
                                font: Theme.labelFont
                                wrapMode: Text.WordWrap
                            }

                            AccessibleButton {
                                Layout.preferredHeight: Theme.scaled(44)
                                text: TranslationManager.translate("steam.lastSteam.use", "Use last steam")
                                accessibleName: TranslationManager.translate("steam.lastSteam.useAccessiblePitcher", "Calibrate this pitcher's steam rate from your last steam session")
                                primary: true
                                enabled: steamRateSection.lastIsThisPitcher && steamPage.editorReady
                                onClicked: {
                                    steamPage.beginEditorRequest("calibrate-from-last-steam", {}, "")
                                }
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.textSecondaryColor; opacity: 0.3; visible: !steamPage.currentPitcherDisabled }

                    // ── Global, not per-pitcher: these stay put when presets switch. ──
                    AccessibleButton {
                        Layout.fillWidth: true
                        SettingsSearch.route: "steam"
                        SettingsSearch.title: TranslationManager.translate("settings.search.steamView", "Steam timer or chart view")
                        SettingsSearch.keywords: ["steam", "timer", "chart", "graph", "view"]
                        text: steamPage.steamViewMode === "timer"
                            ? TranslationManager.translate("steam.view.timer", "Steam view: Timer")
                            : TranslationManager.translate("steam.view.chart", "Steam view: Chart")
                        accessibleName: text
                        enabled: steamPage.editorReady
                        onClicked: steamPage.toggleSteamView()
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(4)
                        visible: !steamPage.currentPitcherDisabled

                        Tr {
                            Layout.fillWidth: true
                            key: "steam.coaching.title"
                            fallback: "Coaching"
                            color: Theme.textColor
                            font.pixelSize: Theme.scaled(26)
                            font.bold: true
                            Accessible.ignored: true
                        }
                        Tr {
                            Layout.fillWidth: true
                            key: "steam.coaching.summary"
                            fallback: "Short cues while steaming — stretch, roll, almost there, done. Coaching needs the milk weight: enable weight-timed steaming and rest the pitcher on the scale before steaming, or no cues are given. Applies to every pitcher. The banner and the voice are separate switches; the voice speaks even when accessibility is off."
                            wrapMode: Text.WordWrap
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.labelFont.pixelSize
                        }
                    }

                    StyledSwitch {
                        SettingsSearch.route: "steam"
                        SettingsSearch.title: TranslationManager.translate("steam.coaching.banner", "Show coaching banner")
                        SettingsSearch.keywords: ["steam", "coaching", "milk"]
                        Layout.fillWidth: true
                        visible: !steamPage.currentPitcherDisabled
                        text: TranslationManager.translate("steam.coaching.banner", "Show coaching banner")
                        accessibleName: text
                        enabled: steamPage.editorReady
                        checked: steamPage.coachVisualChecked
                        onToggled: {
                            SteamService.request("set-steam-coach-visual",
                                { value: checked,
                                  expectedValue: SteamService.state.steamCoachVisualEnabled }, "")
                            steamPage.coachVisualBindingRefresh = !steamPage.coachVisualBindingRefresh
                        }
                    }

                    StyledSwitch {
                        SettingsSearch.route: "steam"
                        SettingsSearch.title: TranslationManager.translate("steam.coaching.voice", "Speak coaching cues")
                        SettingsSearch.keywords: ["steam", "coaching", "milk", "voice"]
                        Layout.fillWidth: true
                        visible: !steamPage.currentPitcherDisabled
                        text: TranslationManager.translate("steam.coaching.voice", "Speak coaching cues")
                        accessibleName: text
                        enabled: steamPage.editorReady
                        checked: steamPage.coachAudioChecked
                        onToggled: {
                            SteamService.request("set-steam-coach-audio",
                                { value: checked,
                                  expectedValue: SteamService.state.steamCoachAudioEnabled }, "")
                            steamPage.coachAudioBindingRefresh = !steamPage.coachAudioBindingRefresh
                        }
                    }

                }
                }
            }
        }

        Item { Layout.fillHeight: true; visible: steamPage.isSteaming || steamPage.steamSoftStopped }
    }

    // Present confirmation for a milk capture reported by the host. Capture,
    // locking, and steam-time updates are owned by the preparation service.
    MilkCapture {
        id: milkCapture
        onMilkCaptured: function(milk, t) {
            if (steamPage.StackView.status !== StackView.Active
                    || !SteamService.state.milkAutoCaptureEnabled)
                return
            steamPage.captureBannerText = t > 0 && !steamPage.milkStopActive
                ? TranslationManager.translate("steam.capture.locked", "Steam time set: %1s for %2g milk").arg(t).arg(milk.toFixed(0))
                : TranslationManager.translate("scale.milkCaptured", "Milk captured: %1 g").arg(milk.toFixed(0))
            steamPage.captureBannerVisible = true
            captureBannerTimer.restart()
            if (AccessibilityManager.enabled)
                AccessibilityManager.announce(steamPage.captureBannerText)
        }
    }

    // Milk-capture confirmation banner
    property string captureBannerText: ""
    property bool   captureBannerVisible: false
    Timer { id: captureBannerTimer; interval: 3500; onTriggered: steamPage.captureBannerVisible = false }

    Rectangle {
        visible: steamPage.captureBannerVisible
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: Theme.scaled(12)
        z: 1000
        width: bannerLabel.implicitWidth + Theme.scaled(32)
        height: bannerLabel.implicitHeight + Theme.scaled(20)
        radius: Theme.cardRadius
        color: Theme.primaryColor
        opacity: steamPage.captureBannerVisible ? 1.0 : 0.0
        Behavior on opacity { NumberAnimation { duration: 180 } }
        Text {
            id: bannerLabel
            anchors.centerIn: parent
            text: steamPage.captureBannerText
            color: Theme.primaryContentColor
            font: Theme.bodyFont
        }
    }

    // Explain the settling wait without depending on the optional capture sound.
    Text {
        id: steamWaitForBellHint
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: Theme.scaled(70)
        z: 1000
        width: Math.min(parent.width - Theme.scaled(32), implicitWidth)
        leftPadding: Theme.scaled(12)
        rightPadding: Theme.scaled(12)
        topPadding: Theme.scaled(8)
        bottomPadding: Theme.scaled(8)
        wrapMode: Text.WordWrap
        horizontalAlignment: Text.AlignHCenter
        readonly property string milkHint: SteamLabels.captureHint(milkCapture)
        visible: milkHint !== "" || (milkCapture.active && !milkCapture.isCaptured
                 && milkCapture.cupWeight > 0
                 && milkCapture.loadPresent
                 && milkCapture.netWeight >= milkCapture.minNet
                 && milkCapture.netWeight <= milkCapture.maxNet)
        text: milkHint !== "" ? milkHint
            : TranslationManager.translate("scale.waitForStableCapture", "Keep on the scale until the weight is captured")
        color: Theme.textColor
        font: Theme.bodyFont
        Rectangle { anchors.fill: parent; z: -1; color: Theme.cardBackgroundColor; radius: Theme.cardRadius }
    }

    // Extraction announcements while weighing milk (settings view, not steaming):
    // the weight every interval and every 10 g.
    LiveOperation {
        active: !steamPage.isSteaming && !steamPage.steamSoftStopped && steamPage.realScaleConnected
        weight: SteamService.state.scaleWeight
        summary: SteamService.state.scaleWeight < 1.0 ? ""
            : TranslationManager.translate("espresso.accessibility.weight", "weight") + " "
              + SteamService.state.scaleWeight.toFixed(0) + " "
              + TranslationManager.translate("espresso.accessibility.grams", "grams")
    }

    Tr { id: noPitcherText; key: "steam.label.noPitcher"; fallback: "No pitcher"; visible: false }

    BottomBar {
        id: steamBottomBar
        title: steamPage.getCurrentPitcherName() || noPitcherText.text
        backAccessibleName: steamPage.isSteaming || steamPage.steamSoftStopped
                            || steamPage.isSteamHeating || steamPage.isPuffing
            ? TranslationManager.translate("steam.accessible.stopAndGoBack", "Stop steaming and go back")
            : TranslationManager.translate("bottombar.button.back.accessible",
                                           "Back. Return to previous screen")
        onBackClicked: steamPage.backFromPage()

        // "Heater off" has no duration, flow or temperature, but the hidden sliders keep
        // the previous pitcher's values. Keyed on the PRESET, not the heater state: an
        // idle-cold boiler with a real pitcher still steams with these values.
        Text {
            text: steamPage.heaterOffLabel
            visible: steamPage.currentPitcherDisabled
            color: steamBottomBar.contentColor
            font: Theme.bodyFont
        }
        Text {
            text: steamPage.milkStopActive ? steamPage.milkText(SteamService.state.milkTargetC)
                                           : (steamPage.isSteaming ? SteamService.state.steamTimeout
                                                                   : durationSlider.effectiveValue).toFixed(0) + "s"
            visible: !steamPage.currentPitcherDisabled
            color: steamBottomBar.contentColor
            font: Theme.bodyFont
        }
        Rectangle {
            width: 1; height: Theme.scaled(30); color: steamBottomBar.contentColor; opacity: 0.3
            visible: !steamPage.currentPitcherDisabled
        }
        Tr {
            id: flowLabelText
            key: "steam.label.flow"
            fallback: "Flow"
            visible: false
        }
        Text {
            text: flowLabelText.text + " " + steamPage.flowToDisplay(flowSlider.effectiveValue)
            visible: !steamPage.currentPitcherDisabled
            color: steamBottomBar.contentColor
            font: Theme.bodyFont
        }
        Rectangle {
            width: 1; height: Theme.scaled(30); color: steamBottomBar.contentColor; opacity: 0.3
            visible: !steamPage.currentPitcherDisabled
        }
        Text {
            text: steamTempSlider.effectiveValue.toFixed(0) + Theme.tempUnitSuffix()
            visible: !steamPage.currentPitcherDisabled
            color: steamBottomBar.contentColor
            font: Theme.bodyFont
        }
    }


    DecenzaDialog {
        id: editPitcherPopup
        closePolicy: steamPage.pendingEditorRequestId.length > 0
            ? Dialog.NoAutoClose : Dialog.CloseOnEscape | Dialog.CloseOnPressOutside
        x: (parent.width - width) / 2
        y: editPitcherPopupAtTop ? Theme.scaled(40) : (parent.height - height) / 2
        padding: 20
        modal: true
        focus: true

        property bool editPitcherPopupAtTop: false
        onOpened: {
            editPitcherPopupAtTop = false
            editPitcherNameInput.forceActiveFocus()
        }
        onClosed: editPitcherPopupAtTop = false

        Connections {
            target: Keyboard
            function onVisibleChanged() {
                if (Keyboard.visible && editPitcherPopup.opened) {
                    editPitcherPopup.editPitcherPopupAtTop = true
                }
            }
        }

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.scaled(10)
            border.color: Theme.textSecondaryColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: Theme.scaled(15)

            Tr {
                id: editPresetTitle
                key: "steam.popup.editPreset"
                fallback: "Edit Preset"
                color: Theme.textColor
                font: Theme.subtitleFont
            }

            Tr { id: presetNamePlaceholder; key: "steam.placeholder.presetName"; fallback: "Preset name"; visible: false }

            Rectangle {
                Layout.preferredWidth: Theme.scaled(280)
                Layout.preferredHeight: Theme.scaled(44)
                color: Theme.backgroundColor
                border.color: Theme.textSecondaryColor
                border.width: 1
                radius: Theme.scaled(4)

                TextInput {
                    id: editPitcherNameInput
                    enabled: steamPage.editorReady
                    anchors.fill: parent
                    anchors.margins: Theme.scaled(10)
                    color: Theme.textColor
                    font: Theme.bodyFont
                    verticalAlignment: TextInput.AlignVCenter
                    inputMethodHints: Qt.ImhNoPredictiveText
                    activeFocusOnTab: true
                    Accessible.role: Accessible.EditableText
                    Accessible.name: editPresetTitle.text + ", " + presetNamePlaceholder.text
                    Accessible.description: text
                    Accessible.focusable: true
                    KeyNavigation.tab: editDeleteButton
                    KeyNavigation.backtab: editSaveButton

                    Text {
                        anchors.fill: parent
                        verticalAlignment: Text.AlignVCenter
                        text: presetNamePlaceholder.text
                        color: Theme.textSecondaryColor
                        font: parent.font
                        visible: !parent.text && !parent.activeFocus
                        Accessible.ignored: true
                    }
                }
            }

            RowLayout {
                spacing: Theme.scaled(10)

                AccessibleButton {
                    id: editDeleteButton
                    enabled: steamPage.editorReady
                    text: TranslationManager.translate("common.button.delete", "Delete")
                    accessibleName: TranslationManager.translate("steam.deletePreset", "Delete this preset")
                    destructive: true
                    KeyNavigation.tab: editCancelButton
                    KeyNavigation.backtab: editPitcherNameInput
                    onClicked: {
                        const preset = SteamService.getSteamPitcherPreset(
                            steamPage.editingPitcherIndex)
                        steamPage.beginEditorRequest("delete-preset",
                            { index: steamPage.editingPitcherIndex,
                              expectedName: preset ? preset.name : "" },
                            preset ? preset.name : "")
                    }
                }

                Item { Layout.fillWidth: true }

                AccessibleButton {
                    id: editCancelButton
                    enabled: steamPage.pendingEditorRequestId.length === 0
                    text: TranslationManager.translate("common.button.cancel", "Cancel")
                    accessibleName: text
                    KeyNavigation.tab: editSaveButton
                    KeyNavigation.backtab: editDeleteButton
                    onClicked: editPitcherPopup.close()
                }

                AccessibleButton {
                    id: editSaveButton
                    primary: true
                    text: TranslationManager.translate("common.button.save", "Save")
                    accessibleName: text
                    // Recipes snapshot the pitcher BY NAME, so blank and duplicate
                    // names are refused; keeping this preset's own name is not a clash.
                    enabled: steamPage.editorReady && editPitcherNameInput.text.trim().length > 0
                        && !SteamService.steamPitcherNameTaken(editPitcherNameInput.text, steamPage.editingPitcherIndex)
                    KeyNavigation.tab: editPitcherNameInput
                    KeyNavigation.backtab: editCancelButton
                    onClicked: {
                        Keyboard.commit()
                        if (editPitcherNameInput.text.trim().length === 0
                                || SteamService.steamPitcherNameTaken(editPitcherNameInput.text, steamPage.editingPitcherIndex))
                            return
                        const preset = SteamService.getSteamPitcherPreset(
                            steamPage.editingPitcherIndex)
                        const newName = editPitcherNameInput.text.trim()
                        steamPage.beginEditorRequest("rename-preset",
                            { index: steamPage.editingPitcherIndex,
                              expectedName: preset ? preset.name : "", newName: newName },
                            preset ? preset.name : "")
                    }
                }
            }
        }
    }

    DecenzaDialog {
        id: addPitcherDialog
        closePolicy: steamPage.pendingEditorRequestId.length > 0
            ? Dialog.NoAutoClose : Dialog.CloseOnEscape | Dialog.CloseOnPressOutside
        x: (parent.width - width) / 2
        y: addPitcherDialogAtTop ? Theme.scaled(40) : (parent.height - height) / 2
        padding: 20
        modal: true
        focus: true

        property bool addPitcherDialogAtTop: false
        onOpened: {
            addPitcherDialogAtTop = false
            newPitcherName.text = ""
            newPitcherName.forceActiveFocus()
        }
        onClosed: addPitcherDialogAtTop = false

        Connections {
            target: Keyboard
            function onVisibleChanged() {
                if (Keyboard.visible && addPitcherDialog.opened) {
                    addPitcherDialog.addPitcherDialogAtTop = true
                }
            }
        }

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.scaled(10)
            border.color: Theme.textSecondaryColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: Theme.scaled(15)

            Tr {
                id: addPresetTitle
                key: "steam.popup.addPreset"
                fallback: "Add Preset"
                color: Theme.textColor
                font: Theme.subtitleFont
            }

            Tr { id: addPresetNamePlaceholder; key: "steam.placeholder.presetName"; fallback: "Preset name"; visible: false }

            Rectangle {
                Layout.preferredWidth: Theme.scaled(280)
                Layout.preferredHeight: Theme.scaled(44)
                color: Theme.backgroundColor
                border.color: Theme.textSecondaryColor
                border.width: 1
                radius: Theme.scaled(4)

                TextInput {
                    id: newPitcherName
                    enabled: steamPage.editorReady
                    anchors.fill: parent
                    anchors.margins: Theme.scaled(10)
                    color: Theme.textColor
                    font: Theme.bodyFont
                    verticalAlignment: TextInput.AlignVCenter
                    inputMethodHints: Qt.ImhNoPredictiveText
                    activeFocusOnTab: true
                    Accessible.role: Accessible.EditableText
                    Accessible.name: addPresetTitle.text + ", " + addPresetNamePlaceholder.text
                    Accessible.description: text
                    Accessible.focusable: true
                    KeyNavigation.tab: addCancelPitcherButton
                    KeyNavigation.backtab: addPitcherConfirmButton

                    Text {
                        anchors.fill: parent
                        verticalAlignment: Text.AlignVCenter
                        text: addPresetNamePlaceholder.text
                        color: Theme.textSecondaryColor
                        font: parent.font
                        visible: !parent.text && !parent.activeFocus
                        Accessible.ignored: true
                    }
                }
            }

            RowLayout {
                spacing: Theme.scaled(10)

                Item { Layout.fillWidth: true }

                // No "Off" option: every machine has the built-in "Heater off" entry.
                AccessibleButton {
                    id: addCancelPitcherButton
                    enabled: steamPage.pendingEditorRequestId.length === 0
                    text: TranslationManager.translate("common.button.cancel", "Cancel")
                    accessibleName: text
                    KeyNavigation.tab: addPitcherConfirmButton
                    KeyNavigation.backtab: newPitcherName
                    onClicked: addPitcherDialog.close()
                }

                AccessibleButton {
                    id: addPitcherConfirmButton
                    primary: true
                    text: TranslationManager.translate("common.button.add", "Add")
                    accessibleName: addPresetTitle.text
                    enabled: steamPage.editorReady && newPitcherName.text.trim().length > 0
                        && !SteamService.steamPitcherNameTaken(newPitcherName.text, -1)
                    KeyNavigation.tab: newPitcherName
                    KeyNavigation.backtab: addCancelPitcherButton
                    onClicked: {
                        Keyboard.commit()
                        if (newPitcherName.text.trim() !== "") {
                            steamPage.beginEditorRequest("create-preset",
                                { name: newPitcherName.text.trim() }, "")
                        }
                    }
                }
            }
        }
    }

    // SettingsBrew owns the temperature synchronization, so it is not repeated here.
    Connections {
        target: SteamService.state
        function onSelectedSteamPitcherChanged() {
            durationSlider.value = steamPage.getCurrentPitcherDuration()
            flowSlider.value = steamPage.getCurrentPitcherFlow()
        }
        function onSteamPitcherPresetsChanged() {
            durationSlider.value = steamPage.getCurrentPitcherDuration()
            flowSlider.value = steamPage.getCurrentPitcherFlow()
        }
        function onSteamTimeoutChanged() {
            durationSlider.value = SteamService.state.steamTimeout
        }
    }
}
