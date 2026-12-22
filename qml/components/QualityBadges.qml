// `layer.effect` declares an inline component, so ids from this file are not
// statically resolvable inside it without this pragma. No delegate here takes
// model roles.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import QtQuick.Layouts
import Decenza

// Quality chips for a shot, plus the Shot Summary button.
Item {
    id: root

    required property bool channelingDetected
    required property bool grindIssueDetected
    required property bool skipFirstFrameDetected
    // Peak pressure < PRESSURE_FLOOR_BAR. The C++ detector forces channeling and
    // grind false when this is set; skipFirstFrame can co-fire.
    required property bool pourTruncatedDetected

    // shotData.detectorResults.verdictCategory (flag-off-expert-band-in-shot-summary,
    // D12). "" means no analysis data: no tint. Any non-clean verdict gets one
    // calm tint, deliberately not severity-graded (D1).
    property string verdictCategory: ""
    readonly property bool worthOpening:
        verdictCategory !== "" && verdictCategory !== "clean"

    signal summaryRequested()

    Layout.fillWidth: true
    implicitWidth: badgeRow.implicitWidth
    implicitHeight: badgeRow.implicitHeight

    Flow {
        id: badgeRow
        spacing: Theme.spacingSmall

        // Channeling badge (red)
        Rectangle {
            visible: root.channelingDetected
            width: channelingRow.width + Theme.spacingMedium * 2
            height: Theme.chipHeight
            radius: height / 2
            color: Qt.rgba(Theme.errorColor.r, Theme.errorColor.g, Theme.errorColor.b, 0.15)
            border.color: Theme.errorColor
            border.width: Theme.scaled(1)

            Accessible.role: Accessible.StaticText
            Accessible.name: channelingText.text
            Accessible.focusable: true

            Row {
                id: channelingRow
                anchors.centerIn: parent
                spacing: Theme.scaled(4)
                Rectangle {
                    width: Theme.scaled(8); height: Theme.scaled(8); radius: Theme.scaled(4)
                    color: Theme.errorColor; anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }
                Tr {
                    id: channelingText
                    key: "badges.channeling"
                    fallback: "Channeling detected"
                    font: Theme.captionFont
                    color: Theme.errorColor
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }
            }
        }

        // Grind issue badge (orange)
        Rectangle {
            visible: root.grindIssueDetected
            width: grindRow.width + Theme.spacingMedium * 2
            height: Theme.chipHeight
            radius: height / 2
            color: Qt.rgba(Theme.warningColor.r, Theme.warningColor.g, Theme.warningColor.b, 0.15)
            border.color: Theme.warningColor
            border.width: Theme.scaled(1)

            Accessible.role: Accessible.StaticText
            Accessible.name: grindText.text
            Accessible.focusable: true

            Row {
                id: grindRow
                anchors.centerIn: parent
                spacing: Theme.scaled(4)
                Rectangle {
                    width: Theme.scaled(8); height: Theme.scaled(8); radius: Theme.scaled(4)
                    color: Theme.warningColor; anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }
                Tr {
                    id: grindText
                    key: "badges.grindIssue"
                    fallback: "Grind issue"
                    font: Theme.captionFont
                    color: Theme.warningColor
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }
            }
        }

        // Puck-failed badge (red). Before skipFirstFrame so it reads first.
        Rectangle {
            visible: root.pourTruncatedDetected
            width: puckFailedRow.width + Theme.spacingMedium * 2
            height: Theme.chipHeight
            radius: height / 2
            color: Qt.rgba(Theme.errorColor.r, Theme.errorColor.g, Theme.errorColor.b, 0.15)
            border.color: Theme.errorColor
            border.width: Theme.scaled(1)

            Accessible.role: Accessible.StaticText
            Accessible.name: puckFailedText.text
            Accessible.focusable: true

            Row {
                id: puckFailedRow
                anchors.centerIn: parent
                spacing: Theme.scaled(4)
                Rectangle {
                    width: Theme.scaled(8); height: Theme.scaled(8); radius: Theme.scaled(4)
                    color: Theme.errorColor; anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }
                Tr {
                    id: puckFailedText
                    key: "badges.puckFailed"
                    fallback: "Puck failed"
                    font: Theme.captionFont
                    color: Theme.errorColor
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }
            }
        }

        // Skip-first-frame badge (red) — DE1 firmware bug or very short first step
        Rectangle {
            visible: root.skipFirstFrameDetected
            width: skipFrameRow.width + Theme.spacingMedium * 2
            height: Theme.chipHeight
            radius: height / 2
            color: Qt.rgba(Theme.errorColor.r, Theme.errorColor.g, Theme.errorColor.b, 0.15)
            border.color: Theme.errorColor
            border.width: Theme.scaled(1)

            Accessible.role: Accessible.StaticText
            Accessible.name: skipFrameText.text
            Accessible.focusable: true

            Row {
                id: skipFrameRow
                anchors.centerIn: parent
                spacing: Theme.scaled(4)
                Rectangle {
                    width: Theme.scaled(8); height: Theme.scaled(8); radius: Theme.scaled(4)
                    color: Theme.errorColor; anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }
                Tr {
                    id: skipFrameText
                    key: "badges.skipFirstFrame"
                    fallback: "First step skipped"
                    font: Theme.captionFont
                    color: Theme.errorColor
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }
            }
        }

        // Clean extraction badge (green). analyzeShot short-circuits on
        // pressure.size() < 10 (shotanalysis.cpp:615) with every detector false
        // and verdict "insufficientData", so the booleans alone cannot tell
        // "nothing wrong" from "nothing checked". "" (legacy shot) still shows it.
        Rectangle {
            visible: !root.channelingDetected && !root.grindIssueDetected && !root.skipFirstFrameDetected && !root.pourTruncatedDetected
                     && root.verdictCategory !== "insufficientData"
            width: cleanRow.width + Theme.spacingMedium * 2
            height: Theme.chipHeight
            radius: height / 2
            color: Qt.rgba(Theme.successColor.r, Theme.successColor.g, Theme.successColor.b, 0.15)
            border.color: Theme.successColor
            border.width: Theme.scaled(1)

            Accessible.role: Accessible.StaticText
            Accessible.name: cleanText.text
            Accessible.focusable: true

            Row {
                id: cleanRow
                anchors.centerIn: parent
                spacing: Theme.scaled(4)
                Rectangle {
                    width: Theme.scaled(8); height: Theme.scaled(8); radius: Theme.scaled(4)
                    color: Theme.successColor; anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }
                Tr {
                    id: cleanText
                    key: "badges.clean"
                    fallback: "Clean extraction"
                    font: Theme.captionFont
                    color: Theme.successColor
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }
            }
        }

        // "Shot Summary" button
        Rectangle {
            width: summaryRow.width + Theme.spacingMedium * 2
            height: Theme.chipHeight
            radius: height / 2
            color: root.worthOpening
                ? Qt.rgba(Theme.primaryColor.r, Theme.primaryColor.g,
                          Theme.primaryColor.b, 0.15)
                : Theme.surfaceColor
            border.color: root.worthOpening ? Theme.primaryColor : Theme.borderColor
            border.width: Theme.scaled(1)

            Accessible.role: Accessible.Button
            Accessible.name: summaryLabel.text
            Accessible.focusable: true
            Accessible.onPressAction: summaryArea.clicked(null)

            Row {
                id: summaryRow
                anchors.centerIn: parent
                spacing: Theme.scaled(4)
                Image {
                    source: "qrc:/icons/Graph.svg"
                    sourceSize.width: Theme.scaled(12)
                    sourceSize.height: Theme.scaled(12)
                    anchors.verticalCenter: parent.verticalCenter
                    layer.enabled: true
                    layer.smooth: true
                    layer.effect: MultiEffect {
                        colorization: 1.0
                        colorizationColor: root.worthOpening
                            ? Theme.primaryTextColor : Theme.textSecondaryColor
                    }
                }
                Text {
                    id: summaryLabel
                    text: TranslationManager.translate("badges.shotSummary", "Shot Summary")
                    font: Theme.captionFont
                    color: root.worthOpening
                        ? Theme.primaryTextColor : Theme.textSecondaryColor
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }
            }

            MouseArea {
                id: summaryArea
                anchors.fill: parent
                onClicked: root.summaryRequested()
            }
        }
    }
}
