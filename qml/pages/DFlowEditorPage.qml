import QtQuick
import QtQuick.Layouts
import Decenza

/**
 * DFlowEditorPage - Simplified D-Flow style profile editor
 *
 * Users edit intuitive "coffee concept" parameters like infuse pressure
 * and pour flow, and the app automatically generates DE1 frames.
 */
ParamsProfileEditorPage {
    id: dflowEditorPage

    objectName: "dflowEditorPage"
    editorTitle: (params.editorType === "aflow")
        ? TranslationManager.translate("dflowEditor.aFlowEditorTitle", "A-Flow Editor")
        : TranslationManager.translate("dflowEditor.dFlowEditorTitle", "D-Flow Editor")
    defaultEditorType: "dflow"
    titlePrefix: dflowEditorPage.editorPrefix()
    saveAsDefaultTitle: dflowEditorPage.stripPrefix(dflowEditorPage.profile ? dflowEditorPage.profile.title
        : TranslationManager.translate("profileselector.newProfile.title", "New Profile"))
    sectionSpacing: Theme.scaled(18)
    sections: [
        { name: "core", item: coreSection },
        { name: "infuse", item: infuseSection },
        { name: "aflowToggles", item: aflowTogglesSection },
        { name: "pour", item: pourSection }
    ]
    defaultSection: "infuse"
    frameSection: frameIndex => dflowEditorPage.frameToSection(frameIndex)

    // Map frame index to section name based on enabled phases
    function frameToSection(frameIndex) {
        if (!profile || !profile.steps || frameIndex < 0 || frameIndex >= profile.steps.length)
            return "core"

        var frame = profile.steps[frameIndex]
        var name = (frame.name || "").toLowerCase()

        // Match frame name to section
        if (name === "pre fill") return "infuse"  // Pre Fill workaround frame
        if (name.indexOf("fill") !== -1 && name.indexOf("2nd") === -1) return "infuse"  // Fill maps to infuse section
        if (name.indexOf("infuse") !== -1 || name.indexOf("preinfuse") !== -1) return "infuse"
        if (name.indexOf("2nd fill") !== -1) return "aflowToggles"
        if (name.indexOf("pause") !== -1) return "aflowToggles"
        if (name.indexOf("ramp") !== -1 || name.indexOf("transition") !== -1) return "pour"
        if (name.indexOf("pressure up") !== -1) return "pour"
        if (name.indexOf("pressure decline") !== -1) return "pour"
        if (name.indexOf("flow start") !== -1) return "pour"
        if (name.indexOf("flow extraction") !== -1) return "pour"
        if (name.indexOf("pour") !== -1 || name.indexOf("extraction") !== -1) return "pour"

        // Fallback: use frame position heuristic
        var totalFrames = profile.steps.length
        if (frameIndex === 0) return "infuse"
        if (frameIndex >= totalFrames - 2) return "pour"

        return "infuse"  // Default middle frames to infuse
    }

    // Helper: get the prefix for the current editor type
    function editorPrefix() {
        return (params.editorType === "aflow") ? "A-Flow / " : "D-Flow / "
    }

    // Helper: strip known prefix from a title
    // Handles leading * (modified indicator from imports, e.g. "*D-Flow / myprofile")
    function stripPrefix(title) {
        var t = title.startsWith("*") ? title.substring(1) : title
        if (t.indexOf("D-Flow / ") === 0) return t.substring(9)
        if (t.indexOf("A-Flow / ") === 0) return t.substring(9)
        if (t.indexOf("D-Flow /") === 0) return t.substring(8).trim()
        if (t.indexOf("A-Flow /") === 0) return t.substring(8).trim()
        return t
    }

    // === Core Settings ===
    ProfileEditorSection {
        id: coreSection
        Layout.fillWidth: true

        // Dose
        Text { text: TranslationManager.translate("dflowEditor.dose", "Dose"); font: Theme.captionFont; color: Theme.weightColor }
        ValueInput { Layout.fillWidth: true; valueColor: Theme.weightColor; accessibleName: TranslationManager.translate("dflowEditor.dose", "Dose"); from: 3; to: 40; stepSize: 0.1; suffix: " g"; value: (dflowEditorPage.profile ? (dflowEditorPage.profile.recommended_dose || 0) : 0); onValueModified: function(newValue) { if (dflowEditorPage.profile) { dflowEditorPage.profile.recommended_dose = Math.round(newValue * 10) / 10; dflowEditorPage.profile.has_recommended_dose = true; dflowEditorPage.session.uploadProfile() } } }

        // Display ratio (weight is set in Pour section)
        Text {
            Layout.fillWidth: true
            text: { var d = (dflowEditorPage.profile ? (dflowEditorPage.profile.recommended_dose || 0) : 0); return TranslationManager.translate("dflowEditor.ratio", "Ratio: 1:") + (d > 0 ? (dflowEditorPage.val(dflowEditorPage.params.targetWeight, 36) / d).toFixed(1) : "--") }
            font: Theme.captionFont
            color: Theme.textSecondaryColor
            horizontalAlignment: Text.AlignRight
        }
    }

    // === A-Flow Options ===
    ProfileEditorSection {
        id: aflowTogglesSection
        title: TranslationManager.translate("dflowEditor.aflowTogglesTitle", "A-Flow Options")
        visible: dflowEditorPage.params.editorType === "aflow"
        Layout.fillWidth: true

        // Ramp Down
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.scaled(8)
            Text {
                text: TranslationManager.translate("dflowEditor.rampDown", "Ramp Down")
                font: Theme.captionFont
                color: Theme.textSecondaryColor
                Layout.fillWidth: true
                Accessible.ignored: true
            }
            StyledSwitch {
                checked: dflowEditorPage.val(dflowEditorPage.params.rampDownEnabled, false)
                accessibleName: TranslationManager.translate("dflowEditor.rampDown", "Ramp Down")
                onClicked: {
                    var newParams = Object.assign({}, dflowEditorPage.params)
                    if (!dflowEditorPage.params.rampDownEnabled) {
                        newParams.rampTime = Math.round(dflowEditorPage.params.rampTime * 2)
                        newParams.rampDownEnabled = true
                    } else {
                        newParams.rampTime = Math.round(dflowEditorPage.params.rampTime / 2)
                        newParams.rampDownEnabled = false
                    }
                    dflowEditorPage.setParams(newParams)
                }
            }
        }

        // Flow Up
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.scaled(8)
            Text {
                text: TranslationManager.translate("dflowEditor.flowUp", "Flow Up")
                font: Theme.captionFont
                color: Theme.textSecondaryColor
                Layout.fillWidth: true
                Accessible.ignored: true
            }
            StyledSwitch {
                checked: dflowEditorPage.val(dflowEditorPage.params.flowExtractionUp, true)
                accessibleName: TranslationManager.translate("dflowEditor.flowUp", "Flow Up")
                onClicked: dflowEditorPage.updateParam("flowExtractionUp", !dflowEditorPage.params.flowExtractionUp)
            }
        }

        // 2nd Fill
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.scaled(8)
            Text {
                text: TranslationManager.translate("dflowEditor.secondFill", "2nd Fill")
                font: Theme.captionFont
                color: Theme.textSecondaryColor
                Layout.fillWidth: true
                Accessible.ignored: true
            }
            StyledSwitch {
                checked: dflowEditorPage.val(dflowEditorPage.params.secondFillEnabled, false)
                accessibleName: TranslationManager.translate("dflowEditor.secondFill", "2nd Fill")
                onClicked: dflowEditorPage.updateParam("secondFillEnabled", !dflowEditorPage.params.secondFillEnabled)
            }
        }
    }

    // === Infuse Phase ===
    ProfileEditorSection {
        id: infuseSection
        title: TranslationManager.translate("dflowEditor.infuseTitle", "Infuse")
        Layout.fillWidth: true

        // Temp
        Text { text: TranslationManager.translate("dflowEditor.infuseTemp", "Temp"); font: Theme.captionFont; color: Theme.temperatureColor }
        ValueInput { Layout.fillWidth: true; valueColor: Theme.temperatureColor; accessibleName: TranslationManager.translate("dflowEditor.infuseTemperature", "Infuse temperature"); from: Theme.cToDisplay(80); to: Theme.cToDisplay(100); stepSize: 0.1; suffix: Theme.tempUnitSuffix(); value: Theme.cToDisplay(dflowEditorPage.val(dflowEditorPage.params.fillTemperature, 88)); onValueModified: function(newValue) { dflowEditorPage.updateParam("fillTemperature", Math.round(Theme.displayToC(newValue) * 10) / 10) } }

        // Pressure
        Text { text: TranslationManager.translate("dflowEditor.infusePressureLabel", "Pressure"); font: Theme.captionFont; color: Theme.pressureColor }
        ValueInput { Layout.fillWidth: true; valueColor: Theme.pressureColor; accessibleName: TranslationManager.translate("dflowEditor.infusePressure", "Infuse pressure"); from: 0; to: 6; stepSize: 0.01; suffix: " bar"; value: dflowEditorPage.params.infusePressure !== undefined ? dflowEditorPage.params.infusePressure : 3.0; onValueModified: function(newValue) { dflowEditorPage.updateParam("infusePressure", Math.round(newValue * 100) / 100) } }

        // Grouped: move to next step on first reached
        Item {
            Layout.fillWidth: true
            implicitHeight: infuseExitGroup.implicitHeight

            // Left accent bar
            Rectangle {
                id: infuseAccent
                width: Theme.scaled(3)
                height: parent.height
                radius: Theme.scaled(1.5)
                color: Theme.textSecondaryColor
                opacity: 0.4
            }

            ColumnLayout {
                id: infuseExitGroup
                anchors.left: infuseAccent.right
                anchors.leftMargin: Theme.scaled(8)
                anchors.right: parent.right
                spacing: Theme.scaled(8)

                Text {
                    text: TranslationManager.translate("dflowEditor.infuseExitLabel", "Move to next step on first reached")
                    font.family: Theme.captionFont.family
                    font.pixelSize: Theme.captionFont.pixelSize
                    font.italic: true
                    color: Theme.textSecondaryColor
                    opacity: 0.8
                }

                // Time
                Text { text: TranslationManager.translate("dflowEditor.infuseTimeLabel", "Time"); font: Theme.captionFont; color: Theme.textSecondaryColor }
                ValueInput { Layout.fillWidth: true; accessibleName: TranslationManager.translate("dflowEditor.infuseTime", "Infuse time"); from: 0; to: 60; stepSize: 1; suffix: " s"; displayText: dflowEditorPage.val(dflowEditorPage.params.infuseTime, 20) === 0 ? TranslationManager.translate("profileEditor.off", "off") : ""; value: dflowEditorPage.val(dflowEditorPage.params.infuseTime, 20); onValueModified: function(newValue) { dflowEditorPage.updateParam("infuseTime", Math.round(newValue)) } }

                // Volume
                Text { text: TranslationManager.translate("dflowEditor.infuseVolumeLabel", "Volume"); font: Theme.captionFont; color: Theme.textSecondaryColor }
                ValueInput { Layout.fillWidth: true; accessibleName: TranslationManager.translate("dflowEditor.infuseVolume", "Infuse volume"); from: 10; to: 200; stepSize: 1; suffix: " mL"; value: dflowEditorPage.val(dflowEditorPage.params.infuseVolume, 100); onValueModified: function(newValue) { dflowEditorPage.updateParam("infuseVolume", Math.round(newValue)) } }

                // Weight
                Text { text: TranslationManager.translate("dflowEditor.infuseWeightLabel", "Weight"); font: Theme.captionFont; color: Theme.weightColor }
                ValueInput { Layout.fillWidth: true; valueColor: Theme.weightColor; accessibleName: TranslationManager.translate("dflowEditor.infuseWeight", "Infuse weight"); from: 0; to: 20; stepSize: 0.1; suffix: " g"; value: dflowEditorPage.val(dflowEditorPage.params.infuseWeight, 4.0); onValueModified: function(newValue) { dflowEditorPage.updateParam("infuseWeight", Math.round(newValue * 10) / 10) } }
            }
        }
    }

    // === Pour Phase ===
    ProfileEditorSection {
        id: pourSection
        title: TranslationManager.translate("dflowEditor.pourTitle", "Pour")
        Layout.fillWidth: true

        // Temp
        Text { text: TranslationManager.translate("dflowEditor.pourTemp", "Temp"); font: Theme.captionFont; color: Theme.temperatureColor }
        ValueInput { Layout.fillWidth: true; valueColor: Theme.temperatureColor; accessibleName: TranslationManager.translate("dflowEditor.pourTemperature", "Pour temperature"); from: Theme.cToDisplay(80); to: Theme.cToDisplay(100); stepSize: 0.1; suffix: Theme.tempUnitSuffix(); value: Theme.cToDisplay(dflowEditorPage.val(dflowEditorPage.params.pourTemperature, 93)); onValueModified: function(newValue) { dflowEditorPage.updateParam("pourTemperature", Math.round(Theme.displayToC(newValue) * 10) / 10) } }

        // Grouped: flow, pressure, and time (ramp time for A-Flow)
        Item {
            Layout.fillWidth: true
            implicitHeight: pourExtractionGroup.implicitHeight

            Rectangle {
                id: pourExtractionAccent
                width: Theme.scaled(3)
                height: parent.height
                radius: Theme.scaled(1.5)
                color: Theme.flowColor
                opacity: 0.5
            }

            ColumnLayout {
                id: pourExtractionGroup
                anchors.left: pourExtractionAccent.right
                anchors.leftMargin: Theme.scaled(8)
                anchors.right: parent.right
                spacing: Theme.scaled(8)

                Text {
                    text: TranslationManager.translate("dflowEditor.pourExtractionLabel", "Flow control with pressure limit")
                    font.family: Theme.captionFont.family
                    font.pixelSize: Theme.captionFont.pixelSize
                    font.italic: true
                    color: Theme.textSecondaryColor
                    opacity: 0.8
                }

                // Flow
                Text { text: TranslationManager.translate("dflowEditor.pourFlowLabel", "Flow"); font: Theme.captionFont; color: Theme.flowColor }
                ValueInput { Layout.fillWidth: true; valueColor: Theme.flowColor; accessibleName: TranslationManager.translate("dflowEditor.pourFlow", "Pour flow"); from: 0.1; to: dflowEditorPage.draft.maxSettableFlow; stepSize: 0.01; suffix: " mL/s"; value: dflowEditorPage.val(dflowEditorPage.params.pourFlow, 2.0); onValueModified: function(newValue) { dflowEditorPage.updateParam("pourFlow", Math.round(newValue * 100) / 100) } }

                // Pressure limit
                Text { text: TranslationManager.translate("dflowEditor.pourPressureLabel", "Pressure"); font: Theme.captionFont; color: Theme.pressureColor }
                ValueInput { Layout.fillWidth: true; valueColor: Theme.pressureColor; accessibleName: TranslationManager.translate("dflowEditor.pourPressureLimit", "Pour pressure limit"); from: 1; to: 12; stepSize: 0.01; suffix: " bar"; value: dflowEditorPage.val(dflowEditorPage.params.pourPressure, 9.0); onValueModified: function(newValue) { dflowEditorPage.updateParam("pourPressure", Math.round(newValue * 100) / 100) } }

                // Ramp time (A-Flow only — pressure ramp up duration)
                Text { text: TranslationManager.translate("dflowEditor.pourTimeLabel", "Time"); font: Theme.captionFont; color: Theme.textSecondaryColor; visible: dflowEditorPage.params.editorType === "aflow" }
                ValueInput { Layout.fillWidth: true; accessibleName: TranslationManager.translate("dflowEditor.rampTime", "Ramp time"); visible: dflowEditorPage.params.editorType === "aflow"; from: 0; to: 30; stepSize: 1; suffix: " s"; value: dflowEditorPage.val(dflowEditorPage.params.rampTime, 5); onValueModified: function(newValue) { dflowEditorPage.updateParam("rampTime", Math.round(newValue)) } }
            }
        }

        // Weight stop condition
        Text { text: TranslationManager.translate("dflowEditor.pourWeightLabel", "Stop at weight"); font: Theme.captionFont; color: Theme.weightColor }
        ValueInput { Layout.fillWidth: true; valueColor: Theme.weightColor; accessibleName: TranslationManager.translate("dflowEditor.targetWeight", "Target weight"); from: 0; to: 500; stepSize: 0.1; suffix: " g"; displayText: dflowEditorPage.val(dflowEditorPage.params.targetWeight, 36) <= 0 ? TranslationManager.translate("profileEditor.off", "off") : ""; value: dflowEditorPage.val(dflowEditorPage.params.targetWeight, 36); onValueModified: function(newValue) { dflowEditorPage.updateParam("targetWeight", Math.round(newValue * 10) / 10) } }

        // Volume stop condition (D-Flow only)
        Text { text: TranslationManager.translate("dflowEditor.pourVolumeLabel", "Stop at volume"); font: Theme.captionFont; color: Theme.textSecondaryColor; visible: dflowEditorPage.params.editorType !== "aflow" }
        ValueInput { Layout.fillWidth: true; valueColor: Theme.flowColor; accessibleName: TranslationManager.translate("dflowEditor.targetVolume", "Target volume"); visible: dflowEditorPage.params.editorType !== "aflow"; from: 0; to: 500; stepSize: 1; suffix: " mL"; displayText: dflowEditorPage.val(dflowEditorPage.params.targetVolume, 0) <= 0 ? TranslationManager.translate("profileEditor.off", "off") : ""; value: dflowEditorPage.val(dflowEditorPage.params.targetVolume, 0); onValueModified: function(newValue) { dflowEditorPage.updateParam("targetVolume", Math.round(newValue)) } }
    }

    // Spacer
    Item { Layout.fillHeight: true }
}
