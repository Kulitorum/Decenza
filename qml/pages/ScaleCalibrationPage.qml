import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

MachineProcedurePage {
    id: calibrationPage

    objectName: "scaleCalibrationPage"
    feature: "scaleCalibration"
    pageTitle: TranslationManager.translate("scaleCalibration.title", "Built-in Scale Calibration")

    readonly property string task: machine.task ?? "zero"
    readonly property bool measures: task === "firstSensor" || task === "otherSensor"
    // Only then does leaving cancel: another client may be the one calibrating.
    property bool startedHere: false

    running: machine.running === true
    steps: [
        TranslationManager.translate("scaleCalibration.step.empty", "The empty scale"),
        TranslationManager.translate("scaleCalibration.step.first", "One sensor"),
        TranslationManager.translate("scaleCalibration.step.other", "The other sensor")
    ]
    step: ({firstSensor: 1, otherSensor: 2, saved: 3})[task] ?? 0
    icon: step === steps.length ? "✅" : "⚖"
    heading: steps[step] ?? TranslationManager.translate("scaleCalibration.saved.title", "The calibration is saved")
    instructions: {
        if (running) return ""
        switch (task) {
        case "firstSensor": return TranslationManager.translate("scaleCalibration.first.text",
            "Put a weight you know exactly on one of the two sensors, with nothing on the other. It does not matter which one. Enter the weight and press Start.")
        case "otherSensor": return TranslationManager.translate("scaleCalibration.other.text",
            "Move the weight to the other sensor and press Start.")
        case "saved": return TranslationManager.translate("scaleCalibration.saved.text",
            "Take the weight off and put the platform back.")
        default: return TranslationManager.translate("scaleCalibration.zero.text",
            "Take the platform off the scale, so that nothing rests on its two sensors. Then press Start.")
        }
    }
    status: {
        const parts = []
        switch (machine.step) {
        case undefined: return TranslationManager.translate("scaleCalibration.step.waiting", "Waiting for the machine")
        case "zeroing": parts.push(TranslationManager.translate("scaleCalibration.step.zeroing", "Reading the empty scale. Do not touch it.")); break
        case "measuring": parts.push(TranslationManager.translate("scaleCalibration.step.measuring", "Measuring. Do not touch the weight.")); break
        case "unknown": parts.push(TranslationManager.translate("scaleCalibration.step.unknown",
            "The machine is at a step this app does not know (%1).").arg(machine.stepNumber)); break
        }
        if (machine.sensor > 0)
            parts.push(TranslationManager.translate("scaleCalibration.sensor", "Weight found on sensor %1.").arg(machine.sensor))
        if (machine.secondsLeft > 0)
            parts.push(TranslationManager.translate("scaleCalibration.secondsLeft", "%1 seconds left.").arg(machine.secondsLeft))
        return parts.join(" ")
    }
    machineProblem: {
        switch (machine.problem ?? "") {
        case "": return ""
        case "refused": return TranslationManager.translate("scaleCalibration.problem.refused",
            "The machine is busy and did not start this step. Try again.")
        case "noAnswer": return TranslationManager.translate("scaleCalibration.problem.noAnswer",
            "The machine stopped answering. Check the connection and try again.")
        case "stopped": return TranslationManager.translate("scaleCalibration.problem.stopped",
            "The machine ended this step early. Try again.")
        case "weightNotTaken": return TranslationManager.translate("scaleCalibration.problem.weightNotTaken",
            "The machine did not take the weight you entered. Try again.")
        case "sameSensor":
        case "incomplete": return TranslationManager.translate("scaleCalibration.problem.sameSensor",
            "The machine found the weight on the same sensor as before. Put it on the other one and try again.")
        case "noZero": return TranslationManager.translate("scaleCalibration.problem.noZero",
            "The machine has no reading of the empty scale. Start over with nothing on the sensors.")
        case "notSettled": return TranslationManager.translate("scaleCalibration.problem.notSettled",
            "The reading did not settle. Leave the scale still and try again.")
        case "badWeight": return TranslationManager.translate("scaleCalibration.problem.badWeight",
            "The machine cannot use this weight. Check the grams you entered and try again.")
        case "badDelta": return TranslationManager.translate("scaleCalibration.problem.badDelta",
            "The reading does not fit the weight. Check that it rests on the sensor and that the grams are right, then try again.")
        case "illConditioned": return TranslationManager.translate("scaleCalibration.problem.illConditioned",
            "The machine could not tell the two sensors apart. Start over, and put the whole weight on one sensor at a time.")
        case "outOfRange": return TranslationManager.translate("scaleCalibration.problem.outOfRange",
            "The result is outside the range the machine accepts. Check the weight and start over.")
        case "notIsolated": return TranslationManager.translate("scaleCalibration.problem.notIsolated",
            "The weight rests on both sensors. Put it on one only and try again.")
        default: return TranslationManager.translate("scaleCalibration.problem.unknown",
            "The step failed for a reason this app does not know (%1). Try again, or start over.").arg(machine.problemNumber ?? "")
        }
    }
    startText: task === "saved" ? "" : TranslationManager.translate("common.button.start", "Start")
    stopText: running || task !== "zero"
        ? TranslationManager.translate("scaleCalibration.startOver", "Start over") : ""

    onStartRequested: {
        startedHere = true
        submit("start", measures ? { grams: weightInput.effectiveValue } : {})
    }
    onStopRequested: submit("cancel", {})
    StackView.onRemoved: if (startedHere) MachineFeaturesService.execute(feature, "cancel", {})

    ColumnLayout {
        Layout.fillWidth: true
        visible: calibrationPage.measures
        spacing: Theme.scaled(4)

        Text {
            Layout.fillWidth: true
            text: TranslationManager.translate("scaleCalibration.weight", "Weight used")
            color: Theme.textColor
            font: Theme.bodyFont
            Accessible.ignored: true
        }

        ValueInput {
            id: weightInput
            property real grams: calibrationPage.machine.proposedG ?? 200
            Layout.fillWidth: true
            enabled: !calibrationPage.running
            from: calibrationPage.machine.minG ?? 1
            to: calibrationPage.machine.maxG ?? 10000
            stepSize: 10
            fineStepSize: 0.1
            decimals: 1
            suffix: " g"
            value: grams
            accessibleName: TranslationManager.translate("scaleCalibration.weight", "Weight used")
            onValueModified: newValue => weightInput.grams = newValue
        }
    }
}
