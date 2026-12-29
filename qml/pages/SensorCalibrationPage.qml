import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// Guided calibration for ONE sensor. Only the instrument's number is entered;
// the machine's half is the test profile's declared hold.
ProcedurePage {
    id: calibrationPage

    // Index into the SensorCalibration table.
    property int sensor: 0

    readonly property var sensorInfo: SensorCalibrationService.sensors[calibrationPage.sensor] ?? ({})
    readonly property string unit: sensorInfo.unitLabel ?? ""
    readonly property string instrumentText: TranslationManager.translate(
        sensorInfo.instrumentKey ?? "settings.sensorCalibration.instrument",
        sensorInfo.instrumentFallback ?? "External instrument")

    objectName: "sensorCalibrationPage"
    pageTitle: TranslationManager.translate(
        sensorInfo.labelKey ?? "settings.sensorCalibration.pressure",
        sensorInfo.labelFallback ?? "Pressure")

    // Plain state refreshed by explicit handlers, NOT bindings over a version
    // counter: that idiom left the card saying "missing" while the log and MCP
    // showed the value in hand. A handler has no dependency capture to get wrong.
    property bool testProfileActive: false
    // The profile's declared hold, compared against the gauge. NaN when this
    // sensor's test profile is not on the machine.
    property double declaredHold: NaN
    readonly property bool haveDeclaredHold: !isNaN(calibrationPage.declaredHold)

    property bool hasStored: false
    property double storedOffset: 0
    property bool lastConnected: false
    property double previousGap: NaN
    property bool wroteThisSession: false
    property bool writeFailed: false
    property string readRequestId: ""
    property string validationRequestId: ""
    property string applyRequestId: ""
    property bool validationPending: false
    property string previewRejection: ""
    property string validationError: ""
    property double validationReading: NaN
    property double validatedContextRevision: -1
    property double validationCalibrationRevision: -1
    property double validatedCalibrationRevision: -1
    property bool calibrationChangedNotice: false
    property string writeError: ""
    property string readError: ""
    property double pendingGap: NaN
    property double _lastContextRevision: -1
    property double _lastCalibrationRevision: -1

    function _refreshContext() {
        var snapshot = SensorCalibrationService.snapshot
        if (!SensorCalibrationService.ready || !snapshot.sensors || !snapshot.sensors[calibrationPage.sensor])
            return
        var state = snapshot.sensors[calibrationPage.sensor]
        calibrationPage.testProfileActive = state.testProfileActive
        calibrationPage.declaredHold = state.hasDeclaredHold ? state.declaredHoldValue : NaN
        calibrationPage.hasStored = state.hasStored
        calibrationPage.storedOffset = state.storedCalibration
        var revalidate = false
        if (snapshot.contextRevision !== calibrationPage._lastContextRevision) {
            calibrationPage._lastContextRevision = snapshot.contextRevision
            calibrationPage.validationRequestId = ""
            calibrationPage.validationPending = false
            calibrationPage.validatedContextRevision = -1
            calibrationPage.validatedCalibrationRevision = -1
            revalidate = true
        }
        if (snapshot.calibrationRevision !== calibrationPage._lastCalibrationRevision) {
            calibrationPage._lastCalibrationRevision = snapshot.calibrationRevision
            calibrationPage.validationRequestId = ""
            calibrationPage.validationPending = false
            calibrationPage.validationCalibrationRevision = -1
            calibrationPage.validatedCalibrationRevision = -1
            if (calibrationPage.entryTouched || confirmDialog.visible) {
                // A reading confirmed against the old calibration must not be
                // silently rebased: make the user re-enter it.
                calibrationPage.entryTouched = false
                calibrationPage.validatedContextRevision = -1
                calibrationPage.previewRejection = ""
                calibrationPage.validationError = ""
                calibrationPage.calibrationChangedNotice = calibrationPage.applyRequestId === ""
                confirmDialog.close()
            }
            revalidate = false
        }
        if (revalidate && calibrationPage.entryTouched)
            calibrationPage._requestValidation()
        var connectedNow = snapshot.connected === true
        if (connectedNow && !calibrationPage.lastConnected)
            calibrationPage._readCalibration()
        calibrationPage.lastConnected = connectedNow
    }

    function _readCalibration() {
        if (SensorCalibrationService.connected)
            readRequestId = SensorCalibrationService.readCalibration(calibrationPage.sensor)
    }

    function _requestValidation() {
        if (!calibrationPage.entryTouched || !calibrationPage.haveDeclaredHold
                || !calibrationPage.testProfileActive || !SensorCalibrationService.ready) {
            calibrationPage.validationRequestId = ""
            calibrationPage.validationPending = false
            calibrationPage.previewRejection = ""
            calibrationPage.validatedContextRevision = -1
            calibrationPage.validatedCalibrationRevision = -1
            calibrationPage.validationCalibrationRevision = -1
            return
        }
        calibrationPage.validationError = ""
        calibrationPage.previewRejection = ""
        calibrationPage.validationReading = calibrationPage.entryValue
        calibrationPage.validationCalibrationRevision = SensorCalibrationService.snapshot.calibrationRevision
        calibrationPage.validationPending = true
        calibrationPage.validationRequestId = SensorCalibrationService.validateCorrection(
            calibrationPage.sensor, calibrationPage.entryValue,
            SensorCalibrationService.snapshot.contextRevision)
    }

    Connections {
        target: SensorCalibrationService
        function onStateChanged() { calibrationPage._refreshContext() }
        function onOperationCompleted(requestId, operation, success, result, reason) {
            if (requestId === calibrationPage.readRequestId && operation === "readCalibration") {
                calibrationPage.readRequestId = ""
                calibrationPage.readError = success ? "" : calibrationPage.displayReason(reason)
                calibrationPage._refreshContext()
                return
            }
            if (requestId === calibrationPage.validationRequestId && operation === "validateCorrection") {
                calibrationPage.validationRequestId = ""
                calibrationPage.validationPending = false
                if (!success) {
                    calibrationPage.validationError = calibrationPage.displayReason(reason)
                    return
                }
                if (result.reading !== calibrationPage.entryValue
                        || result.contextRevision !== SensorCalibrationService.snapshot.contextRevision
                        || calibrationPage.validationCalibrationRevision
                           !== SensorCalibrationService.snapshot.calibrationRevision)
                    return
                calibrationPage.previewRejection = result.rejection ?? ""
                calibrationPage.validatedContextRevision = result.contextRevision
                calibrationPage.validatedCalibrationRevision = calibrationPage.validationCalibrationRevision
                return
            }
            if (requestId !== calibrationPage.applyRequestId || operation !== "applyCorrection")
                return
            calibrationPage.applyRequestId = ""
            if (!success) {
                calibrationPage.writeFailed = true
                calibrationPage.writeError = calibrationPage.displayReason(reason)
                if (reason === "conflict") {
                    calibrationPage.entryTouched = false
                    calibrationPage.validatedContextRevision = -1
                    calibrationPage.validatedCalibrationRevision = -1
                    SensorCalibrationService.refresh()
                }
                confirmDialog.close()
                return
            }
            calibrationPage.writeFailed = false
            calibrationPage.writeError = ""
            calibrationPage.previousGap = calibrationPage.pendingGap
            calibrationPage.wroteThisSession = true
            calibrationPage.entering = false
            calibrationPage._readCalibration()
            calibrationPage.entryValue = calibrationPage.declaredHold
            calibrationPage.entryTouched = false
            calibrationPage.calibrationChangedNotice = false
            calibrationPage.previewRejection = ""
            calibrationPage.validationError = ""
            calibrationPage.validatedContextRevision = -1
            calibrationPage.validatedCalibrationRevision = -1
            confirmDialog.close()
            calibrationPage._requestValidation()
        }
    }

    // The user has a gauge reading to enter: the test has run, or they say so.
    property bool entering: false

    StandInRun {
        id: run
        profile: calibrationPage.sensorInfo.profileFilename ?? ""
        procedure: calibrationPage
        onRunningChanged: calibrationPage.entering = !running
    }

    steps: [
        TranslationManager.translate("sensorCalibration.step.test", "Run the test"),
        TranslationManager.translate("sensorCalibration.step.enter", "Enter your gauge's reading"),
        TranslationManager.translate("sensorCalibration.step.again", "Test it again")
    ]
    step: entering ? 1 : wroteThisSession ? 2 : 0
    running: run.running
    icon: ["🔧", "📏", "✅"][step] ?? ""
    // Both test profiles name the step the gauge is read in "hold".
    heading: running
        ? run.step?.name === "hold"
            ? TranslationManager.translate("sensorCalibration.running", "Read your gauge now")
            : TranslationManager.translate("sensorCalibration.risingToHold", "Wait for the machine to hold")
        : [TranslationManager.translate("sensorCalibration.prepare.title", "Run the test"),
           TranslationManager.translate("sensorCalibration.apply.title", "What did your gauge read?"),
           TranslationManager.translate("sensorCalibration.verify.title", "Run it again")][step] ?? ""
    progress: run.progress
    readings: {
        const holds = {label: TranslationManager.translate("sensorCalibration.apply.machineHolds", "Your machine holds"),
                       value: haveDeclaredHold ? declaredHold.toFixed(2) + " " + unit : "—"}
        if (running)
            return [{label: TranslationManager.translate("sensorCalibration.machineReads", "Your machine reads"),
                     value: (sensor === 0 ? DE1Device.pressure : DE1Device.temperature).toFixed(1) + " " + unit,
                     color: sensor === 0 ? Theme.pressureColor : Theme.temperatureColor, large: true},
                    {label: TranslationManager.translate("procedure.timeLeft", "Time left"),
                     value: clock(run.secondsLeft), large: true}]
        return entering ? [holds,
            {label: TranslationManager.translate("sensorCalibration.current.stored", "Correction now stored"),
             // Unavailable, not zero: an unanswered read must not read as "no correction".
             value: hasStored ? _signed(storedOffset)
                              : TranslationManager.translate("sensorCalibration.notReadYet", "Not read yet")}] : []
    }
    instructions: {
        if (running) return ""
        const previous = isNaN(previousGap) ? "" : TranslationManager.translate("sensorCalibration.verify.previousGap",
            "Last time, machine and gauge differed by %1 %2.").arg(Math.abs(previousGap).toFixed(2)).arg(unit)
        if (entering) return previous
        const startText = MachineControlService.appCanStart
            ? TranslationManager.translate("sensorCalibration.start.app", "Start the test, and read your gauge while the machine holds.")
            : TranslationManager.translate("sensorCalibration.start.groupHead",
                "Start the test with the espresso button on the group head, and read your gauge while the machine holds.")
        if (step === 0) return instrumentText + ". " + startText
        return TranslationManager.translate("sensorCalibration.verify.repeat", "Test and compare until the two agree.") + " " + startText + " " + previous
    }
    notice: {
        if (running) return ""
        if (!entering || !haveDeclaredHold) return run.waiting
        if (calibrationChangedNotice)
            return TranslationManager.translate("sensorCalibration.apply.changedReview",
                "Calibration changed on this machine. Review the gauge reading and enter it again.")
        return hasStored ? run.waiting : TranslationManager.translate("sensorCalibration.apply.noBaseline",
            "Your machine has not reported its current calibration, so a correction cannot be applied yet.")
    }
    problem: {
        if (run.error) return run.error
        if (!entering) return ""
        if (entryTouched && rejection) return rejection
        if (writeError || writeFailed)
            return writeError || TranslationManager.translate("sensorCalibration.apply.writeFailed",
                "Your machine did not accept that — nothing was changed.")
        return readError
    }

    actions: [
        AccessibleButton {
            Layout.fillWidth: true
            visible: calibrationPage.running
            destructive: true
            text: TranslationManager.translate("common.button.stop", "Stop")
            accessibleName: text
            onClicked: run.stop()
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: !calibrationPage.running && !calibrationPage.entering
            enabled: calibrationPage.haveDeclaredHold
            text: TranslationManager.translate("sensorCalibration.enterReading", "Enter a reading")
            accessibleName: text
            onClicked: calibrationPage.entering = true
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: MachineControlService.appCanStart && !calibrationPage.running
            primary: !calibrationPage.entering
            enabled: run.canRun
            text: TranslationManager.translate("sensorCalibration.start", "Start the test")
            accessibleName: text
            onClicked: run.start()
        },
        AccessibleButton {
            Layout.fillWidth: true
            visible: !calibrationPage.running && calibrationPage.entering
            primary: true
            enabled: calibrationPage.entryValid && calibrationPage.hasStored
                     && SensorCalibrationService.connected && !SensorCalibrationService.busy
            text: TranslationManager.translate("sensorCalibration.apply.button", "Apply correction")
            accessibleName: text
            onClicked: confirmDialog.open()
        }
    ]

    Component.onCompleted: {
        calibrationPage._refreshContext()
        calibrationPage._readCalibration()
    }

    // A stepper, not a keyboard field: a locale comma reaching
    // parseFloat silently truncates "88,5" to 88. The range is the
    // largest accepted correction, clamped to the sensor's range,
    // so a value that would be refused cannot be dialled in.
    ValueInput {
        id: instrumentInput
        Layout.fillWidth: true
        visible: !calibrationPage.running && calibrationPage.entering && calibrationPage.haveDeclaredHold
        from: Math.max(calibrationPage.sensorInfo.minValue,
                       calibrationPage.declaredHold - calibrationPage._entrySwing)
        to: Math.min(calibrationPage.sensorInfo.maxValue,
                     calibrationPage.declaredHold + calibrationPage._entrySwing)
        stepSize: calibrationPage.sensorInfo.entryStep
        value: calibrationPage.entryValue
        displayText: effectiveValue.toFixed(2) + " " + calibrationPage.unit
        rangeText: from.toFixed(1) + " \u2014 " + to.toFixed(1) + " " + calibrationPage.unit
        accessibleName: TranslationManager.translate(
                            "sensorCalibration.apply.placeholder",
                            "Reading from your gauge")
        onValueModified: function(newValue) {
            calibrationPage.entryValue = newValue
            calibrationPage.entryTouched = true
            calibrationPage.calibrationChangedNotice = false
            calibrationPage.writeFailed = false
            calibrationPage.validationError = ""
            calibrationPage._requestValidation()
        }
    }

    Text {
        Layout.fillWidth: true
        visible: calibrationPage.entering && calibrationPage.entryValid
        text: TranslationManager.translate(
                  "sensorCalibration.apply.summary",
                  "Machine %1 %3, gauge %2 %3 \u2014 correction %4")
              .arg(calibrationPage.declaredHold.toFixed(2))
              .arg(calibrationPage.entryValue.toFixed(2))
              .arg(calibrationPage.unit)
              .arg(calibrationPage._signed(calibrationPage.entryValue
                                           - calibrationPage.declaredHold))
        color: Theme.textColor
        font: Theme.bodyFont
        wrapMode: Text.WordWrap
        horizontalAlignment: Text.AlignHCenter
    }

    // The machine applies a TENTH of each correction (measured on
    // hardware); unexplained, the barely-moving gap reads as broken.
    Text {
        Layout.fillWidth: true
        visible: calibrationPage.entering && calibrationPage.entryValid
        text: TranslationManager.translate(
                  "sensorCalibration.apply.gradual",
                  "Applied about a tenth at a time — expect several runs.")
        color: Theme.textSecondaryColor
        font: Theme.captionFont
        wrapMode: Text.WordWrap
        horizontalAlignment: Text.AlignHCenter
    }

    // Starts equal to the declared hold, which rejectionReason refuses ("they
    // agree"), so Apply is inert until the user moves it.
    property double entryValue: 0
    // Gates the guard message, so that initial refusal is not shown on arrival.
    property bool entryTouched: false
    // One step inside maxCorrection, because the guard refuses AT the limit.
    readonly property double _entrySwing: calibrationPage.sensorInfo.maxCorrection
                                          - calibrationPage.sensorInfo.entryStep

    onDeclaredHoldChanged: {
        if (!isNaN(calibrationPage.declaredHold)) {
            calibrationPage.entryValue = calibrationPage.declaredHold
            calibrationPage.entryTouched = false
        }
    }

    readonly property string rejection: calibrationPage.validationError !== ""
        ? calibrationPage.validationError : calibrationPage.previewRejection
    readonly property bool entryValid: calibrationPage.entryTouched
        && !calibrationPage.validationPending
        && calibrationPage.validatedContextRevision === SensorCalibrationService.snapshot.contextRevision
        && calibrationPage.validatedCalibrationRevision === SensorCalibrationService.snapshot.calibrationRevision
        && calibrationPage.validationReading === calibrationPage.entryValue
        && calibrationPage.previewRejection === ""

    function displayReason(reason) {
        if (reason === "conflict")
            return TranslationManager.translate("sensorCalibration.conflict", "The machine or test profile changed. Review the current reading and try again.")
        if (reason === "unavailable" || reason === "disconnected")
            return TranslationManager.translate("sensorCalibration.unavailable", "Sensor calibration is unavailable. Reconnect and try again.")
        if (reason === "readRefused")
            return TranslationManager.translate("sensorCalibration.readRefused", "The machine did not accept the calibration read request.")
        return reason
    }

    function _signed(v) {
        return (v >= 0 ? "+" : "") + v.toFixed(2) + " " + calibrationPage.unit
    }

    DecenzaDialog {
        id: confirmDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width * 0.85, Theme.scaled(420))
        modal: true
        dim: true
        padding: Theme.scaled(20)
        closePolicy: Dialog.CloseOnEscape

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.color: Theme.warningColor
            border.width: 1
        }

        contentItem: ColumnLayout {
            spacing: Theme.scaled(15)

            Tr {
                key: "sensorCalibration.confirm.title"
                fallback: "Write this to your machine?"
                font: Theme.subtitleFont
                color: Theme.textColor
            }

            Text {
                Layout.fillWidth: true
                text: TranslationManager.translate(
                          "sensorCalibration.confirm.body",
                          "Machine holds %1 %3, gauge read %2 %3. This changes your machine's calibration.")
                      .arg(calibrationPage.declaredHold.toFixed(2))
                      .arg(calibrationPage.entryValue.toFixed(2))
                      .arg(calibrationPage.unit)
                color: Theme.textColor
                font: Theme.bodyFont
                wrapMode: Text.WordWrap
            }

            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: Theme.scaled(10)

                AccessibleButton {
                    text: TranslationManager.translate("common.button.cancel", "Cancel")
                    accessibleName: TranslationManager.translate("common.button.cancel", "Cancel")
                    onClicked: confirmDialog.close()
                }

                AccessibleButton {
                    text: TranslationManager.translate("sensorCalibration.confirm.write", "Write")
                    accessibleName: TranslationManager.translate("sensorCalibration.confirm.write", "Write")
                    primary: true
                    enabled: calibrationPage.entryValid && SensorCalibrationService.ready
                             && SensorCalibrationService.connected && !SensorCalibrationService.busy
                    onClicked: {
                        var gap = calibrationPage.entryValue - calibrationPage.declaredHold
                        // Carries only the instrument's reading: the controller
                        // supplies the machine's half.
                        calibrationPage.pendingGap = gap
                        calibrationPage.writeError = ""
                        calibrationPage.applyRequestId = SensorCalibrationService.applyCorrection(
                            calibrationPage.sensor, calibrationPage.entryValue,
                            calibrationPage.validatedContextRevision,
                            calibrationPage.validatedCalibrationRevision)
                    }
                }
            }
        }
    }
}
