pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza
import "ProfileStepText.js" as ProfileStepText

// What a profile does: graph, steps, settings and notes. Shared by ProfileInfoPage and
// ProfileInfoDialog.
ScrollView {
    id: profileInfo

    property string profileFilename: ""
    property string profileName: ""
    // Read the profile in use, unsaved edits included, instead of the file.
    property bool useCurrentProfile: false
    // This shot's settings, shown in place of the profile's own.
    property double brewTemperatureC: 0  // 0 = the profile's
    property double brewWeightG: -1      // below 0 = the profile's

    property var loadedProfile: null
    property string detailRequestId: ""
    property string detailError: ""

    readonly property var profileData: {
        if (!loadedProfile) return null
        const shown = Object.assign({}, loadedProfile)
        if (brewTemperatureC > 0) {
            // Every step moves by the same amount, as ProfileManager::framesShiftedToTemperature
            // does for the machine.
            const delta = brewTemperatureC - (loadedProfile.espresso_temperature || 0)
            shown.espresso_temperature = brewTemperatureC
            shown.steps = loadedProfile.steps.map(
                step => Object.assign({}, step, { temperature: step.temperature + delta }))
        }
        if (brewWeightG >= 0)
            shown.target_weight = brewWeightG
        return shown
    }
    readonly property var steps: profileData?.steps ?? []

    component SettingRow: RowLayout {
        id: settingRow
        required property string label
        required property string value

        Layout.fillWidth: true
        spacing: Theme.scaled(8)
        Accessible.role: Accessible.StaticText
        Accessible.name: label + " " + value

        Text {
            text: settingRow.label
            font: Theme.bodyFont
            color: Theme.textSecondaryColor
            Accessible.ignored: true
        }
        Text {
            Layout.fillWidth: true
            text: settingRow.value
            font: Theme.bodyFont
            color: Theme.textColor
            wrapMode: Text.Wrap
            Accessible.ignored: true
        }
    }

    contentWidth: availableWidth

    function load() {
        loadedProfile = null
        detailError = ""
        detailRequestId = useCurrentProfile ? ProfileService.requestCurrentProfile()
            : profileFilename ? ProfileService.requestProfileDetail(profileFilename) : ""
    }

    Connections {
        target: ProfileService
        function onProfileDetailReady(requestId, filename, detail, reason) {
            if (requestId !== profileInfo.detailRequestId)
                return
            profileInfo.detailRequestId = ""
            if (reason || !detail || !detail.steps)
                profileInfo.detailError = reason || "profileNotFound"
            else
                profileInfo.loadedProfile = detail
        }
    }

    ColumnLayout {
        width: parent.width
        spacing: Theme.spacingMedium

        // Header: Title and Author
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.scaled(4)

            Text {
                text: profileInfo.profileData?.title || profileInfo.profileName || TranslationManager.translate("profileinfo.unknownProfile", "Profile")
                font: Theme.titleFont
                color: Theme.textColor
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                Layout.fillWidth: true
            }

            Text {
                visible: (profileInfo.profileData?.author?.length ?? 0) > 0
                textFormat: Text.PlainText
                text: TranslationManager.translate("profileinfo.by", "by") + " " + (profileInfo.profileData?.author ?? "")
                font: Theme.labelFont
                color: Theme.textSecondaryColor
            }
        }

        // Profile Graph Card
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.scaled(220)
            color: Theme.cardBackgroundColor
            radius: Theme.cardRadius

            ProfileGraph {
                id: profileGraph
                anchors.fill: parent
                anchors.margins: Theme.scaled(8)
                frames: profileInfo.steps
                selectedFrameIndex: -1
                targetWeight: profileInfo.profileData ? (profileInfo.profileData.target_weight || 0) : 0
                targetVolume: profileInfo.profileData ? (profileInfo.profileData.target_volume || 0) : 0
            }

            // No data message
            Text {
                anchors.centerIn: parent
                visible: !profileInfo.profileData || !profileInfo.profileData.steps || profileInfo.profileData.steps.length === 0
                text: profileInfo.detailError
                    ? TranslationManager.translate("profileinfo.loadError", "Profile details could not be loaded")
                    : profileInfo.detailRequestId
                        ? TranslationManager.translate("common.loading", "Loading…")
                        : TranslationManager.translate("profileinfo.noData", "No profile data")
                font: Theme.bodyFont
                color: Theme.textSecondaryColor
            }
        }

        StepsCard {
            id: stepsCard
            Layout.fillWidth: true
            profileSteps: profileInfo.steps
        }

        // Settings Section
        Rectangle {
            Layout.fillWidth: true
            color: Theme.cardBackgroundColor
            radius: Theme.cardRadius
            implicitHeight: settingsColumn.height + Theme.scaled(24)

            ColumnLayout {
                id: settingsColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: Theme.scaled(12)
                spacing: Theme.scaled(8)

                // Section header
                Text {
                    text: TranslationManager.translate("profileinfo.settings", "Settings")
                    font.family: Theme.titleFont.family
                    font.pixelSize: Theme.scaled(16)
                    font.bold: true
                    color: Theme.textColor
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: Theme.borderColor
                }

                SettingRow {
                    label: TranslationManager.translate("profileinfo.type", "Type:")
                    value: [ProfileStepText.typeName(profileInfo.profileData?.editorType, TranslationManager.translate),
                            ProfileStepText.beverageName(profileInfo.profileData?.beverage_type, TranslationManager.translate)]
                        .filter(part => part).join(" · ") || "-"
                }

                SettingRow {
                    label: TranslationManager.translate("profileinfo.stopAt", "Stop at:")
                    value: {
                        if (!profileInfo.profileData) return "-"
                        var parts = []
                        if (profileInfo.profileData.target_weight > 0)
                            parts.push(TranslationManager.translate("profileinfo.weight", "Weight") + " " + ProfileStepText.number(profileInfo.profileData.target_weight) + " " + TranslationManager.translate("common.unit.grams", "g"))
                        if (profileInfo.profileData.target_volume > 0)
                            parts.push(TranslationManager.translate("profileinfo.volume", "Volume") + " " + ProfileStepText.number(profileInfo.profileData.target_volume) + " " + TranslationManager.translate("common.unit.milliliters", "mL"))
                        return parts.length > 0 ? parts.join(", ") : TranslationManager.translate("profileEditor.off", "off")
                    }
                }

                SettingRow {
                    label: TranslationManager.translate("profileinfo.temperature", "Temperature:")
                    value: profileInfo.profileData ? stepsCard.temperature(profileInfo.profileData.espresso_temperature || 0) : "-"
                }

                SettingRow {
                    visible: (profileInfo.profileData?.tank_desired_water_temperature ?? 0) > 0
                    label: TranslationManager.translate("profileEditor.preheatTank", "Preheat tank") + ":"
                    value: Theme.cToDisplay(profileInfo.profileData?.tank_desired_water_temperature ?? 0).toFixed(0) + " " + Theme.tempUnitSuffix()
                }

                SettingRow {
                    label: TranslationManager.translate("profileinfo.frames", "Frames:")
                    value: profileInfo.steps.length.toString()
                }

                // The volume target counts from here.
                SettingRow {
                    visible: (profileInfo.profileData?.preinfuse_frame_count ?? 0) > 0
                    label: TranslationManager.translate("profileEditor.preinfusionEnds", "Preinfusion ends after step") + ":"
                    value: (profileInfo.profileData?.preinfuse_frame_count ?? 0).toString()
                }

                // Flow calibration
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(8)

                    Text {
                        text: TranslationManager.translate("profileinfo.flowCalibration", "Flow Calibration:")
                        font: Theme.bodyFont
                        color: Theme.textSecondaryColor
                    }
                    Text {
                        property var _flowCalibration: ProfileService.flowCalibration
                        property int _calVersion: _flowCalibration.perProfileFlowCalVersion || 0
                        property var profileCalibration: _flowCalibration.profiles
                            ? _flowCalibration.profiles[profileInfo.profileFilename]
                            : null
                        property double effectiveCal: {
                            void(_calVersion);
                            void(_flowCalibration.autoFlowCalibration);
                            void(_flowCalibration.flowCalibrationMultiplier);
                            return profileCalibration && profileCalibration.effectiveFlowCalibration !== undefined
                                ? profileCalibration.effectiveFlowCalibration
                                : (_flowCalibration.flowCalibrationMultiplier || 1.0);
                        }
                        property bool isAuto: {
                            void(_calVersion);
                            void(_flowCalibration.autoFlowCalibration);
                            void(_flowCalibration.flowCalibrationMultiplier);
                            return !!(profileCalibration && profileCalibration.hasProfileFlowCalibration);
                        }
                        // Above this was historically out of range; legitimate on newer
                        // firmware, but flagged so the user sanity-checks scale accuracy.
                        readonly property double classicCeiling: 1.8
                        property bool isUnusuallyHigh: effectiveCal > classicCeiling
                        property string calLabel: isAuto
                            ? TranslationManager.translate("profileinfo.flowCalAuto", "(auto)")
                            : TranslationManager.translate("profileinfo.flowCalGlobal", "(global)")
                        text: effectiveCal.toFixed(2) + " " + calLabel
                        font: Theme.bodyFont
                        color: isUnusuallyHigh ? Theme.warningColor : Theme.textColor
                        // The warning goes in Accessible.name, not description, so value and
                        // warning reach screen-reader users in one announcement.
                        Accessible.role: Accessible.StaticText
                        Accessible.name: isUnusuallyHigh
                            ? text + " — " + TranslationManager.translate(
                                "profileinfo.flowCalHigh",
                                "Unusually high, verify scale accuracy")
                            : text
                    }
                }
            }
        }

        // Profile Notes Section
        Rectangle {
            Layout.fillWidth: true
            color: Theme.cardBackgroundColor
            radius: Theme.cardRadius
            implicitHeight: notesColumn.height + Theme.scaled(24)

            ColumnLayout {
                id: notesColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: Theme.scaled(12)
                spacing: Theme.scaled(8)

                // Section header
                Text {
                    text: TranslationManager.translate("profileinfo.notes", "Profile Notes")
                    font.family: Theme.titleFont.family
                    font.pixelSize: Theme.scaled(16)
                    font.bold: true
                    color: Theme.textColor
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: Theme.borderColor
                }

                // Notes content
                Text {
                    Layout.fillWidth: true
                    text: {
                        if (profileInfo.profileData && profileInfo.profileData.profile_notes && profileInfo.profileData.profile_notes.length > 0) {
                            return profileInfo.profileData.profile_notes
                        }
                        return TranslationManager.translate("profileinfo.noNotes", "No notes available for this profile.")
                    }
                    font: Theme.bodyFont
                    color: profileInfo.profileData && profileInfo.profileData.profile_notes && profileInfo.profileData.profile_notes.length > 0 ?
                           Theme.textColor : Theme.textSecondaryColor
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: Theme.scaled(20)
        }
    }
}
