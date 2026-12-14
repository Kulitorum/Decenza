pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

/**
 * SimpleProfileEditorPage - Shared simple profile editor for flow (settings_2b) and pressure (settings_2a)
 *
 * Matches de1app's settings_2a/2b editor layout:
 * Profile Temp → 1: Preinfuse → 2: Hold/Rise and Hold → 3: Decline → 4: Stop at Weight
 *
 * Set profileType to "flow" or "pressure" to switch behavior.
 */
ParamsProfileEditorPage {
    id: editorPage

    required property string profileType
    readonly property bool isFlow: profileType === "flow"

    objectName: isFlow ? "flowEditorPage" : "pressureEditorPage"
    editorTitle: isFlow ? tr("title", "Flow Profile Editor") : tr("title", "Pressure Profile Editor")
    defaultEditorType: isFlow ? "flow" : "pressure"
    saveAsDefaultTitle: editorPage.profile ? editorPage.profile.title
        : editorPage.isFlow ? TranslationManager.translate("simpleProfileEditor.newFlowProfile", "New Flow Profile")
        : TranslationManager.translate("simpleProfileEditor.newPressureProfile", "New Pressure Profile")
    doneAccessibleName: isFlow ? tr("finishEditing", "Finish editing flow profile") : tr("finishEditing", "Finish editing pressure profile")
    sectionSpacing: Theme.scaled(14)
    sections: [
        { name: "preinfusion", item: preinfusionSection },
        { name: "hold", item: holdSection },
        { name: "decline", item: declineSection }
    ]
    defaultSection: "hold"
    frameSection: frameIndex => editorPage.frameToSection(frameIndex)

    // Translation helper to avoid repeating ternaries
    function tr(key, fallback) {
        var prefix = isFlow ? "flowEditor" : "pressureEditor"
        return TranslationManager.translate(prefix + "." + key, fallback)
    }

    // Helper: get display temp for a step
    function stepTemp(stepKey) {
        return val(params[stepKey], val(params.pourTemperature, 90))
    }

    function frameToSection(frameIndex) {
        if (!profile || !profile.steps || frameIndex < 0 || frameIndex >= profile.steps.length)
            return "preinfusion"
        var name = (profile.steps[frameIndex].name || "").toLowerCase()
        if (name.indexOf("preinfusion") !== -1 || name.indexOf("temp boost") !== -1) return "preinfusion"
        if (isFlow) {
            if (name.indexOf("hold") !== -1) return "hold"
        } else {
            if (name.indexOf("forced rise") !== -1) return "hold"
            if (name.indexOf("rise and hold") !== -1) return "hold"
        }
        if (name.indexOf("decline") !== -1) return "decline"
        // Position-based fallback for profiles with non-standard frame names
        var totalFrames = profile.steps.length
        if (frameIndex === 0) return "preinfusion"
        if (frameIndex >= totalFrames - 1) return "decline"
        return "hold"
    }

    // Profile temp sets all four step temperatures at once.
    function updateProfileTemp(newTemp) {
        var newParams = Object.assign({}, params)
        newParams.pourTemperature = newTemp
        newParams.tempStart = newTemp
        newParams.tempPreinfuse = newTemp
        newParams.tempHold = newTemp
        newParams.tempDecline = newTemp
        setParams(newParams)
    }

    // === Profile Temperature ===
    ColumnLayout {
        Layout.fillWidth: true
        spacing: Theme.scaled(4)

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.scaled(8)

            Text {
                text: editorPage.tr("profileTemp", "Profile temp")
                font.family: Theme.captionFont.family
                font.pixelSize: Theme.captionFont.pixelSize
                font.bold: true
                color: Theme.textColor
            }

            Item { Layout.fillWidth: true }

            Text {
                text: Theme.formatTemperature(editorPage.val(editorPage.params.pourTemperature, 90), 1)
                font.family: Theme.bodyFont.family
                font.pixelSize: Theme.bodyFont.pixelSize
                font.bold: true
                color: Theme.temperatureColor
            }

            // Temp Steps button
            Rectangle {
                Layout.preferredWidth: tempStepsText.implicitWidth + Theme.scaled(16)
                Layout.preferredHeight: Theme.scaled(28)
                radius: Theme.scaled(6)
                color: Theme.backgroundColor
                border.color: Theme.temperatureColor
                border.width: 1
                Accessible.role: Accessible.Button
                Accessible.name: TranslationManager.translate("simpleProfileEditor.editTemperatureSteps", "Edit temperature steps")
                Accessible.focusable: true
                Accessible.onPressAction: tempStepsArea.clicked(null)

                Text {
                    id: tempStepsText
                    anchors.centerIn: parent
                    text: editorPage.tr("tempSteps", "Steps")
                    font.family: Theme.captionFont.family
                    font.pixelSize: Theme.captionFont.pixelSize
                    color: Theme.temperatureColor
                    Accessible.ignored: true
                }

                MouseArea {
                    id: tempStepsArea
                    anchors.fill: parent
                    onClicked: tempStepsDialog.open()
                }
            }
        }

        ValueInput {
            id: profileTempSlider
            Layout.fillWidth: true; valueColor: Theme.temperatureColor
            accessibleName: TranslationManager.translate("simpleProfileEditor.profileTemperature", "Profile temperature")
            from: Theme.cToDisplay(70); to: Theme.cToDisplay(100); stepSize: 0.1; suffix: Theme.tempUnitSuffix()
            // Stored in Celsius; shown and entered in the user's unit.
            value: Theme.cToDisplay(editorPage.val(editorPage.params.pourTemperature, 90))
            onValueModified: function(newValue) { editorPage.updateProfileTemp(Math.round(Theme.displayToC(newValue) * 10) / 10) }
        }

        // Dose
        Text { text: TranslationManager.translate("simpleProfile.dose", "Dose"); font: Theme.captionFont; color: Theme.weightColor }
        ValueInput { Layout.fillWidth: true; valueColor: Theme.weightColor; accessibleName: TranslationManager.translate("simpleProfileEditor.dose", "Dose"); from: 3; to: 40; stepSize: 0.1; suffix: " g"; value: (editorPage.profile ? (editorPage.profile.recommended_dose || 0) : 0); onValueModified: function(newValue) { if (editorPage.profile) { editorPage.profile.recommended_dose = Math.round(newValue * 10) / 10; editorPage.profile.has_recommended_dose = true; editorPage.session.uploadProfile() } } }
    }

    // Separator
    Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: 1
        color: Theme.borderColor
    }

    // === 1: Preinfuse ===
    Item {
        id: preinfusionSection
        Layout.fillWidth: true
        implicitHeight: preinfuseCol.implicitHeight

        ColumnLayout {
            id: preinfuseCol
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: Theme.scaled(4)

            // Step header with temp badge
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(6)
                Text { text: "1:"; font.family: Theme.bodyFont.family; font.pixelSize: Theme.bodyFont.pixelSize; font.bold: true; color: Theme.primaryColor }
                Text { text: editorPage.tr("preinfuse", "Preinfuse"); font.family: Theme.bodyFont.family; font.pixelSize: Theme.bodyFont.pixelSize; font.bold: true; color: Theme.textColor }
                Item { Layout.fillWidth: true }
                Rectangle {
                    Layout.preferredWidth: tempPreinfuseLabel.implicitWidth + Theme.scaled(12); Layout.preferredHeight: Theme.scaled(32)
                    radius: Theme.scaled(12); color: Qt.rgba(Theme.temperatureColor.r, Theme.temperatureColor.g, Theme.temperatureColor.b, 0.15)
                    Accessible.role: Accessible.Button; Accessible.name: TranslationManager.translate("simpleProfileEditor.editPreinfuseTemperature", "Edit preinfuse temperature"); Accessible.focusable: true
                    Accessible.onPressAction: tempPreinfuseArea.clicked(null)
                    Text { id: tempPreinfuseLabel; anchors.centerIn: parent; text: Theme.cToDisplay(editorPage.stepTemp("tempStart")).toFixed(1) + "/" + Theme.formatTemperature(editorPage.stepTemp("tempPreinfuse"), 1); font.family: Theme.captionFont.family; font.pixelSize: Theme.captionFont.pixelSize; color: Theme.temperatureColor; Accessible.ignored: true }
                    MouseArea { id: tempPreinfuseArea; anchors.fill: parent; onClicked: tempStepsDialog.open() }
                }
            }

            // Max duration
            Text { text: TranslationManager.translate("simpleProfile.maxDuration", "Max duration"); font: Theme.captionFont; color: Theme.textSecondaryColor }
            ValueInput { Layout.fillWidth: true; accessibleName: TranslationManager.translate("simpleProfileEditor.preinfusionMaxDuration", "Preinfusion max duration"); from: 0; to: 60; stepSize: 1; suffix: " s"; displayText: editorPage.val(editorPage.params.preinfusionTime, 20) === 0 ? TranslationManager.translate("profileEditor.off", "off") : ""; value: editorPage.val(editorPage.params.preinfusionTime, 20); onValueModified: function(newValue) { editorPage.updateParam("preinfusionTime", Math.round(newValue)) } }

            // Flow rate (hidden when preinfusion is off)
            Text { text: TranslationManager.translate("simpleProfile.flowRate", "Flow rate"); font: Theme.captionFont; color: Theme.flowColor; visible: editorPage.val(editorPage.params.preinfusionTime, 20) > 0 }
            ValueInput { Layout.fillWidth: true; valueColor: Theme.flowColor; accessibleName: TranslationManager.translate("simpleProfileEditor.preinfusionFlowRate", "Preinfusion flow rate"); from: 1; to: editorPage.draft.maxSettableFlow; stepSize: 0.01; suffix: " mL/s"; value: editorPage.val(editorPage.params.preinfusionFlowRate, 8.0); onValueModified: function(newValue) { editorPage.updateParam("preinfusionFlowRate", Math.round(newValue * 100) / 100) }; visible: editorPage.val(editorPage.params.preinfusionTime, 20) > 0 }

            // Exit pressure (hidden when preinfusion is off)
            Text { text: TranslationManager.translate("simpleProfile.exitPressure", "Exit pressure"); font: Theme.captionFont; color: Theme.pressureColor; visible: editorPage.val(editorPage.params.preinfusionTime, 20) > 0 }
            ValueInput { Layout.fillWidth: true; valueColor: Theme.pressureColor; accessibleName: TranslationManager.translate("simpleProfileEditor.preinfusionExitPressure", "Preinfusion exit pressure"); from: 0.5; to: 8; stepSize: 0.01; suffix: " bar"; value: editorPage.val(editorPage.params.preinfusionStopPressure, 4.0); onValueModified: function(newValue) { editorPage.updateParam("preinfusionStopPressure", Math.round(newValue * 100) / 100) }; visible: editorPage.val(editorPage.params.preinfusionTime, 20) > 0 }
        }
    }

    // Separator
    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.borderColor }

    // === 2: Hold (flow) / Rise and Hold (pressure) ===
    Item {
        id: holdSection
        Layout.fillWidth: true
        implicitHeight: holdCol.implicitHeight

        ColumnLayout {
            id: holdCol
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: Theme.scaled(4)

            // Step header with temp badge
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(6)
                Text { text: "2:"; font.family: Theme.bodyFont.family; font.pixelSize: Theme.bodyFont.pixelSize; font.bold: true; color: Theme.primaryColor }
                Text { text: editorPage.isFlow ? editorPage.tr("hold", "Hold") : editorPage.tr("riseAndHold", "Rise and Hold"); font.family: Theme.bodyFont.family; font.pixelSize: Theme.bodyFont.pixelSize; font.bold: true; color: Theme.textColor }
                Item { Layout.fillWidth: true }
                Rectangle {
                    Layout.preferredWidth: tempHoldLabel.implicitWidth + Theme.scaled(12); Layout.preferredHeight: Theme.scaled(32)
                    radius: Theme.scaled(12); color: Qt.rgba(Theme.temperatureColor.r, Theme.temperatureColor.g, Theme.temperatureColor.b, 0.15)
                    Accessible.role: Accessible.Button; Accessible.name: TranslationManager.translate("simpleProfileEditor.editHoldTemperature", "Edit hold temperature"); Accessible.focusable: true
                    Accessible.onPressAction: tempHoldArea.clicked(null)
                    Text { id: tempHoldLabel; anchors.centerIn: parent; text: Theme.formatTemperature(editorPage.stepTemp("tempHold"), 1); font.family: Theme.captionFont.family; font.pixelSize: Theme.captionFont.pixelSize; color: Theme.temperatureColor; Accessible.ignored: true }
                    MouseArea { id: tempHoldArea; anchors.fill: parent; onClicked: tempStepsDialog.open() }
                }
            }

            // Time
            Text { text: TranslationManager.translate("simpleProfile.holdTime", "Time"); font: Theme.captionFont; color: Theme.textSecondaryColor }
            ValueInput { Layout.fillWidth: true; accessibleName: TranslationManager.translate("simpleProfileEditor.holdTime", "Hold time"); from: 0; to: 60; stepSize: 1; suffix: " s"; displayText: editorPage.val(editorPage.params.holdTime, 10) === 0 ? TranslationManager.translate("profileEditor.off", "off") : ""; value: editorPage.val(editorPage.params.holdTime, 10); onValueModified: function(newValue) { editorPage.updateParam("holdTime", Math.round(newValue)) } }

            // Flow: holdFlow + pressure limit
            // Pressure: flow limit + espressoPressure
            // First slider: flow has holdFlow (primary, hide when off), pressure has limiterValue (limiter, always show)
            Text { text: editorPage.isFlow ? TranslationManager.translate("simpleProfile.flow", "Flow") : TranslationManager.translate("simpleProfile.flowLimit", "Flow limit"); font: Theme.captionFont; color: Theme.flowColor; visible: editorPage.isFlow ? editorPage.val(editorPage.params.holdTime, 10) > 0 : true }
            ValueInput {
                Layout.fillWidth: true; valueColor: Theme.flowColor
                visible: editorPage.isFlow ? editorPage.val(editorPage.params.holdTime, 10) > 0 : true
                accessibleName: editorPage.isFlow ? TranslationManager.translate("simpleProfileEditor.holdFlow", "Hold flow") : TranslationManager.translate("simpleProfileEditor.flowLimit", "Flow limit")
                // Pressure profile: the flow LIMIT, which can no longer be
                // off. Flow profile: still the flow goal (its ceiling rises
                // with maxSettableFlow).
                from: 0.1; to: editorPage.draft.maxSettableFlow; stepSize: 0.01; suffix: " mL/s"
                snapZeroTo: editorPage.isFlow ? 0 : editorPage.draft.defaultPressureFlowLimit
                value: editorPage.isFlow ? editorPage.val(editorPage.params.holdFlow, 2.2) : editorPage.val(editorPage.params.limiterValue, 3.5)
                onValueModified: function(newValue) { editorPage.isFlow
                    ? editorPage.updateParam("holdFlow", Math.round(newValue * 100) / 100)
                    : editorPage.updateParam("limiterValue", Math.round(newValue * 100) / 100) }
            }

            // Second slider: flow has limiterValue (pressure limit, always show), pressure has espressoPressure (primary, hide when off)
            Text { text: editorPage.isFlow ? TranslationManager.translate("simpleProfile.pressureLimit", "Pressure limit") : TranslationManager.translate("simpleProfile.pressure2", "Pressure"); font: Theme.captionFont; color: Theme.pressureColor; visible: editorPage.isFlow ? true : editorPage.val(editorPage.params.holdTime, 10) > 0 }
            ValueInput {
                Layout.fillWidth: true; valueColor: Theme.pressureColor
                visible: editorPage.isFlow ? true : editorPage.val(editorPage.params.holdTime, 10) > 0
                accessibleName: editorPage.isFlow ? TranslationManager.translate("simpleProfileEditor.pressureLimit", "Pressure limit") : TranslationManager.translate("simpleProfileEditor.holdPressure", "Hold pressure")
                from: editorPage.isFlow ? 0 : 1; to: 12; stepSize: 0.01; suffix: " bar"
                displayText: editorPage.isFlow && editorPage.val(editorPage.params.limiterValue, 3.5) === 0 ? TranslationManager.translate("profileEditor.off", "off") : ""
                value: editorPage.isFlow ? editorPage.val(editorPage.params.limiterValue, 3.5) : editorPage.val(editorPage.params.espressoPressure, 8.4)
                onValueModified: function(newValue) { editorPage.isFlow
                    ? editorPage.updateParam("limiterValue", Math.round(newValue * 100) / 100)
                    : editorPage.updateParam("espressoPressure", Math.round(newValue * 100) / 100) }
            }
        }
    }

    // Separator
    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.borderColor }

    // === 3: Decline ===
    Item {
        id: declineSection
        Layout.fillWidth: true
        implicitHeight: declineCol.implicitHeight

        ColumnLayout {
            id: declineCol
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: Theme.scaled(4)

            // Step header with temp badge
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(6)
                Text { text: "3:"; font.family: Theme.bodyFont.family; font.pixelSize: Theme.bodyFont.pixelSize; font.bold: true; color: Theme.primaryColor }
                Text { text: editorPage.tr("decline", "Decline"); font.family: Theme.bodyFont.family; font.pixelSize: Theme.bodyFont.pixelSize; font.bold: true; color: Theme.textColor }
                Item { Layout.fillWidth: true }
                Rectangle {
                    Layout.preferredWidth: tempDeclineLabel.implicitWidth + Theme.scaled(12); Layout.preferredHeight: Theme.scaled(32)
                    radius: Theme.scaled(12); color: Qt.rgba(Theme.temperatureColor.r, Theme.temperatureColor.g, Theme.temperatureColor.b, 0.15)
                    Accessible.role: Accessible.Button; Accessible.name: TranslationManager.translate("simpleProfileEditor.editDeclineTemperature", "Edit decline temperature"); Accessible.focusable: true
                    Accessible.onPressAction: tempDeclineArea.clicked(null)
                    Text { id: tempDeclineLabel; anchors.centerIn: parent; text: Theme.formatTemperature(editorPage.stepTemp("tempDecline"), 1); font.family: Theme.captionFont.family; font.pixelSize: Theme.captionFont.pixelSize; color: Theme.temperatureColor; Accessible.ignored: true }
                    MouseArea { id: tempDeclineArea; anchors.fill: parent; onClicked: tempStepsDialog.open() }
                }
            }

            // Time
            Text { text: TranslationManager.translate("simpleProfile.declineTime", "Time"); font: Theme.captionFont; color: Theme.textSecondaryColor }
            ValueInput { Layout.fillWidth: true; accessibleName: TranslationManager.translate("simpleProfileEditor.declineTime", "Decline time"); from: 0; to: 60; stepSize: 1; suffix: " s"; displayText: editorPage.val(editorPage.params.simpleDeclineTime, 30) === 0 ? TranslationManager.translate("profileEditor.off", "off") : ""; value: editorPage.val(editorPage.params.simpleDeclineTime, 30); onValueModified: function(newValue) { editorPage.updateParam("simpleDeclineTime", Math.round(newValue)) } }

            // End value: flow has flowEnd (mL/s), pressure has pressureEnd (bar)
            // Hidden when decline is off
            Text { text: editorPage.isFlow ? TranslationManager.translate("simpleProfile.endFlow", "Flow") : TranslationManager.translate("simpleProfile.endPressure", "Pressure"); font: Theme.captionFont; color: editorPage.isFlow ? Theme.flowColor : Theme.pressureColor; visible: editorPage.val(editorPage.params.simpleDeclineTime, 30) > 0 }
            ValueInput {
                Layout.fillWidth: true; valueColor: editorPage.isFlow ? Theme.flowColor : Theme.pressureColor
                visible: editorPage.val(editorPage.params.simpleDeclineTime, 30) > 0
                accessibleName: editorPage.isFlow ? TranslationManager.translate("simpleProfileEditor.declineEndFlow", "Decline end flow") : TranslationManager.translate("simpleProfileEditor.declinePressure", "Decline pressure")
                from: 0; to: editorPage.isFlow ? editorPage.draft.maxSettableFlow : 12; stepSize: 0.01; suffix: editorPage.isFlow ? " mL/s" : " bar"
                value: editorPage.isFlow ? editorPage.val(editorPage.params.flowEnd, 1.8) : editorPage.val(editorPage.params.pressureEnd, 6.0)
                onValueModified: function(newValue) { editorPage.isFlow
                    ? editorPage.updateParam("flowEnd", Math.round(newValue * 100) / 100)
                    : editorPage.updateParam("pressureEnd", Math.round(newValue * 100) / 100) }
            }
        }
    }

    // Separator
    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.borderColor }

    // === 4: Stop at Weight ===
    Item {
        Layout.fillWidth: true
        implicitHeight: stopCol.implicitHeight

        ColumnLayout {
            id: stopCol
            anchors.left: parent.left
            anchors.right: parent.right
            spacing: Theme.scaled(4)

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(6)
                Text { text: "4:"; font.family: Theme.bodyFont.family; font.pixelSize: Theme.bodyFont.pixelSize; font.bold: true; color: Theme.primaryColor }
                Text { text: editorPage.tr("stopAtWeight", "Stop at Weight"); font.family: Theme.bodyFont.family; font.pixelSize: Theme.bodyFont.pixelSize; font.bold: true; color: Theme.textColor }
            }

            // Weight
            Text { text: TranslationManager.translate("simpleProfile.weight", "Weight"); font: Theme.captionFont; color: Theme.weightColor }
            ValueInput { Layout.fillWidth: true; valueColor: Theme.weightColor; accessibleName: TranslationManager.translate("simpleProfileEditor.targetWeight", "Target weight"); from: 0; to: 500; stepSize: 0.1; suffix: " g"; displayText: editorPage.val(editorPage.params.targetWeight, 36) <= 0 ? TranslationManager.translate("profileEditor.off", "off") : ""; value: editorPage.val(editorPage.params.targetWeight, 36); onValueModified: function(newValue) { editorPage.updateParam("targetWeight", Math.round(newValue * 10) / 10) } }

            Text {
                Layout.fillWidth: true
                text: { var d = (editorPage.profile ? (editorPage.profile.recommended_dose || 0) : 0); return editorPage.tr("ratio", "Ratio: 1:") + (d > 0 ? (editorPage.val(editorPage.params.targetWeight, 36) / d).toFixed(1) : "--") }
                font: Theme.captionFont
                color: Theme.textSecondaryColor
                horizontalAlignment: Text.AlignRight
            }
        }
    }

    Item { Layout.fillHeight: true }

    // === Temperature Steps Dialog ===
    DecenzaDialog {
        id: tempStepsDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - Theme.scaled(40), Theme.scaled(400))
        modal: true
        padding: 0

        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 1
            border.color: Theme.primaryContrastColor
        }

        contentItem: ColumnLayout {
            spacing: 0

            // Header
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(50)
                Layout.topMargin: Theme.scaled(10)

                Text {
                    anchors.left: parent.left
                    anchors.leftMargin: Theme.scaled(20)
                    anchors.verticalCenter: parent.verticalCenter
                    text: editorPage.tr("tempStepsTitle", "Temperature Steps")
                    font: Theme.titleFont
                    color: Theme.textColor
                }

                Rectangle {
                    anchors.right: parent.right
                    anchors.rightMargin: Theme.scaled(12)
                    anchors.verticalCenter: parent.verticalCenter
                    width: Theme.scaled(32); height: Theme.scaled(32)
                    radius: Theme.scaled(16)
                    color: tempCloseArea.pressed ? Qt.darker(Theme.surfaceColor, 1.3) : "transparent"

                    Accessible.role: Accessible.Button
                    Accessible.name: TranslationManager.translate("simpleProfileEditor.closeTemperatureSteps", "Close temperature steps")
                    Accessible.focusable: true
                    Accessible.onPressAction: tempCloseArea.clicked(null)

                    ColoredIcon {
                        anchors.centerIn: parent
                        source: "qrc:/icons/cross.svg"
                        iconWidth: Theme.scaled(14)
                        iconHeight: Theme.scaled(14)
                        iconColor: Theme.textSecondaryColor
                    }
                    MouseArea {
                        id: tempCloseArea
                        anchors.fill: parent
                        onClicked: tempStepsDialog.close()
                    }
                }

                Rectangle {
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 1
                    color: Theme.borderColor
                }
            }

            // Content
            ColumnLayout {
                Layout.fillWidth: true
                Layout.margins: Theme.scaled(20)
                spacing: Theme.scaled(14)

                // Start
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(2)
                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: editorPage.tr("start", "Start"); font: Theme.bodyFont; color: Theme.textColor }
                        Item { Layout.fillWidth: true }
                        Text { text: Theme.formatTemperature(editorPage.val(editorPage.params.tempStart, 90), 1); font.family: Theme.bodyFont.family; font.pixelSize: Theme.bodyFont.pixelSize; font.bold: true; color: Theme.temperatureColor }
                    }
                    ValueInput { Layout.fillWidth: true; valueColor: Theme.temperatureColor; accessibleName: TranslationManager.translate("simpleProfileEditor.startTemperature", "Start temperature"); from: Theme.cToDisplay(70); to: Theme.cToDisplay(100); stepSize: 0.1; suffix: Theme.tempUnitSuffix(); value: Theme.cToDisplay(editorPage.val(editorPage.params.tempStart, 90)); onValueModified: function(newValue) { editorPage.updateParam("tempStart", Math.round(Theme.displayToC(newValue) * 10) / 10) } }
                }

                // 1: Preinfuse
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(2)
                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: "1: " + editorPage.tr("preinfuse", "Preinfuse"); font: Theme.bodyFont; color: Theme.textColor }
                        Item { Layout.fillWidth: true }
                        Text { text: Theme.formatTemperature(editorPage.val(editorPage.params.tempPreinfuse, 90), 1); font.family: Theme.bodyFont.family; font.pixelSize: Theme.bodyFont.pixelSize; font.bold: true; color: Theme.temperatureColor }
                    }
                    ValueInput { Layout.fillWidth: true; valueColor: Theme.temperatureColor; accessibleName: TranslationManager.translate("simpleProfileEditor.preinfuseTemperature", "Preinfuse temperature"); from: Theme.cToDisplay(70); to: Theme.cToDisplay(100); stepSize: 0.1; suffix: Theme.tempUnitSuffix(); value: Theme.cToDisplay(editorPage.val(editorPage.params.tempPreinfuse, 90)); onValueModified: function(newValue) { editorPage.updateParam("tempPreinfuse", Math.round(Theme.displayToC(newValue) * 10) / 10) } }
                }

                // 2: Hold / Rise and Hold
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(2)
                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: editorPage.isFlow ? ("2: " + editorPage.tr("hold", "Hold")) : ("2: " + editorPage.tr("riseAndHold", "Rise and Hold")); font: Theme.bodyFont; color: Theme.textColor }
                        Item { Layout.fillWidth: true }
                        Text { text: Theme.formatTemperature(editorPage.val(editorPage.params.tempHold, 90), 1); font.family: Theme.bodyFont.family; font.pixelSize: Theme.bodyFont.pixelSize; font.bold: true; color: Theme.temperatureColor }
                    }
                    ValueInput { Layout.fillWidth: true; valueColor: Theme.temperatureColor; accessibleName: editorPage.isFlow ? TranslationManager.translate("simpleProfileEditor.holdTemperature", "Hold temperature") : TranslationManager.translate("simpleProfileEditor.riseAndHoldTemperature", "Rise and hold temperature"); from: Theme.cToDisplay(70); to: Theme.cToDisplay(100); stepSize: 0.1; suffix: Theme.tempUnitSuffix(); value: Theme.cToDisplay(editorPage.val(editorPage.params.tempHold, 90)); onValueModified: function(newValue) { editorPage.updateParam("tempHold", Math.round(Theme.displayToC(newValue) * 10) / 10) } }
                }

                // 3: Decline
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(2)
                    RowLayout {
                        Layout.fillWidth: true
                        Text { text: "3: " + editorPage.tr("decline", "Decline"); font: Theme.bodyFont; color: Theme.textColor }
                        Item { Layout.fillWidth: true }
                        Text { text: Theme.formatTemperature(editorPage.val(editorPage.params.tempDecline, 90), 1); font.family: Theme.bodyFont.family; font.pixelSize: Theme.bodyFont.pixelSize; font.bold: true; color: Theme.temperatureColor }
                    }
                    ValueInput { Layout.fillWidth: true; valueColor: Theme.temperatureColor; accessibleName: TranslationManager.translate("simpleProfileEditor.declineTemperature", "Decline temperature"); from: Theme.cToDisplay(70); to: Theme.cToDisplay(100); stepSize: 0.1; suffix: Theme.tempUnitSuffix(); value: Theme.cToDisplay(editorPage.val(editorPage.params.tempDecline, 90)); onValueModified: function(newValue) { editorPage.updateParam("tempDecline", Math.round(Theme.displayToC(newValue) * 10) / 10) } }
                }

                AccessibleButton {
                    id: doneButton
                    Layout.fillWidth: true
                    Layout.topMargin: Theme.scaled(6)
                    text: TranslationManager.translate("common.done", "Done")
                    accessibleName: TranslationManager.translate("common.done", "Done")
                    onClicked: tempStepsDialog.close()
                    background: Rectangle {
                        implicitHeight: Theme.scaled(44)
                        radius: Theme.buttonRadius
                        color: doneButton.down || doneButton.isPressed ? Qt.darker(Theme.primaryColor, 1.2) : Theme.primaryColor
                    }
                    contentItem: Text {
                        text: doneButton.text
                        font: Theme.bodyFont
                        color: Theme.primaryContrastColor
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }
}
