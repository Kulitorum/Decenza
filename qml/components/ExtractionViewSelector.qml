// Bound: the option-card delegate reads `selectorDialog`. It declares `model` required, or
// both cards silently render blank at runtime.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Effects
import Decenza

// Extraction view: Shot Chart or Cup Fill.
DecenzaDialog {
    id: selectorDialog

    PreferenceWrite {
        id: graphPreferenceWrite
        domain: "graph"
        onFailed: function(message) { preferenceError.show(message) }
    }
    StatusToast { id: preferenceError; parent: Overlay.overlay; error: true }

    property string currentMode: "chart"
    property bool showPhaseIndicator: true
    property bool showStats: true
    signal modeSelected(string mode)
    signal phaseIndicatorToggled(bool enabled)
    signal statsToggled(bool enabled)

    title: TranslationManager.translate("espresso.viewSelector.title", "Extraction View")
    modal: true
    anchors.centerIn: parent
    width: Math.min(parent.width * 0.85, Theme.scaled(360))
    height: Math.min(implicitHeight, parent.height * 0.96)
    padding: 0

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.color: Theme.borderColor
        border.width: 1
    }

    header: null
    footer: null

    contentItem: Flickable {
        id: optionsFlick
        contentWidth: width
        contentHeight: contentColumn.implicitHeight + Theme.spacingMedium
        implicitHeight: contentHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        ColumnLayout {
            id: contentColumn
            x: Theme.spacingMedium
            width: optionsFlick.width - 2 * Theme.spacingMedium
            spacing: Theme.spacingSmall

            // Title, in the content so it is part of the measured layout
            Text {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: Theme.spacingMedium
                text: selectorDialog.title
                color: Theme.textColor
                font: Theme.subtitleFont
                Accessible.ignored: true  // Dialog.title announces it
            }

            Repeater {
                model: ListModel {
                    ListElement {
                        mode: "chart"
                        icon: "qrc:/icons/Graph.svg"
                        labelKey: "espresso.viewSelector.chart"
                        labelFallback: "Shot Chart"
                        descKey: "espresso.viewSelector.chartDesc"
                        descFallback: "Real-time pressure, flow, and weight curves"
                    }
                    ListElement {
                        mode: "cupFill"
                        icon: "qrc:/icons/espresso.svg"
                        labelKey: "espresso.viewSelector.cupFill"
                        labelFallback: "Cup Fill"
                        descKey: "espresso.viewSelector.cupFillDesc"
                        descFallback: "Animated cup filling with extraction progress"
                    }
                }

                delegate: Rectangle {
                    id: optionCard
                    required property var model

                    Layout.fillWidth: true
                    implicitHeight: optionRow.implicitHeight + Theme.spacingMedium * 2
                    radius: Theme.cardRadius
                    color: Theme.backgroundColor
                    border.color: selectorDialog.currentMode === model.mode
                        ? Theme.primaryColor : Theme.borderColor
                    border.width: selectorDialog.currentMode === model.mode
                        ? Theme.scaled(2) : Theme.scaled(1)

                    Accessible.ignored: true

                    RowLayout {
                        id: optionRow
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.margins: Theme.spacingMedium
                        spacing: Theme.spacingMedium

                        Image {
                            source: optionCard.model.icon
                            sourceSize.width: Theme.scaled(28)
                            sourceSize.height: Theme.scaled(28)
                            Layout.alignment: Qt.AlignVCenter

                            layer.enabled: true
                            layer.smooth: true
                            layer.effect: MultiEffect {
                                colorization: 1.0
                                colorizationColor: Theme.textColor
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Theme.scaled(2)

                            Text {
                                text: TranslationManager.translate(optionCard.model.labelKey, optionCard.model.labelFallback)
                                color: Theme.textColor
                                font.family: Theme.bodyFont.family
                                font.pixelSize: Theme.bodyFont.pixelSize
                                font.weight: Font.Medium
                                Accessible.ignored: true
                            }

                            Text {
                                text: TranslationManager.translate(optionCard.model.descKey, optionCard.model.descFallback)
                                color: Theme.textSecondaryColor
                                font: Theme.captionFont
                                Layout.fillWidth: true
                                wrapMode: Text.WordWrap
                                Accessible.ignored: true
                            }
                        }

                        // Selection indicator
                        Rectangle {
                            Layout.preferredWidth: Theme.scaled(20)
                            Layout.preferredHeight: Theme.scaled(20)
                            radius: Theme.scaled(10)
                            border.color: selectorDialog.currentMode === optionCard.model.mode
                                ? Theme.primaryTextColor : Theme.textSecondaryColor
                            border.width: Theme.scaled(2)
                            color: "transparent"
                            Layout.alignment: Qt.AlignVCenter

                            Rectangle {
                                anchors.centerIn: parent
                                width: Theme.scaled(10)
                                height: Theme.scaled(10)
                                radius: Theme.scaled(5)
                                color: Theme.primaryTextColor
                                visible: selectorDialog.currentMode === optionCard.model.mode
                            }
                        }
                    }

                    AccessibleMouseArea {
                        anchors.fill: parent
                        accessibleName: TranslationManager.translate(optionCard.model.labelKey, optionCard.model.labelFallback) + ". " +
                                        TranslationManager.translate(optionCard.model.descKey, optionCard.model.descFallback)
                        accessibleItem: optionCard
                        onAccessibleClicked: {
                            selectorDialog.modeSelected(optionCard.model.mode)
                            selectorDialog.close()
                        }
                    }
                }
            }

            // Divider
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 1
                Layout.topMargin: Theme.spacingSmall
                color: Theme.borderColor
            }

            // Display options
            GraphOptionToggleCard {
                SettingsSearch.route: "extractionView"
                SettingsSearch.title: TranslationManager.translate("espresso.viewSelector.showPhaseIndicator", "Show Phase Indicator")
                SettingsSearch.keywords: ["espresso", "extraction", "phase", "display"]
                label: TranslationManager.translate("espresso.viewSelector.showPhaseIndicator", "Show Phase Indicator")
                checked: selectorDialog.showPhaseIndicator
                onToggled: (enabled) => selectorDialog.phaseIndicatorToggled(enabled)
            }

            GraphOptionToggleCard {
                SettingsSearch.route: "extractionView"
                SettingsSearch.title: TranslationManager.translate("espresso.viewSelector.showStats", "Show Stats")
                SettingsSearch.keywords: ["espresso", "extraction", "statistics", "display"]
                label: TranslationManager.translate("espresso.viewSelector.showStats", "Show Stats")
                checked: selectorDialog.showStats
                onToggled: (enabled) => selectorDialog.statsToggled(enabled)
            }

            // Chart-only options; the live graph behind the dialog re-renders as they change.
            GraphPreferenceToggleCard {
                visible: selectorDialog.currentMode === "chart"
                writer: graphPreferenceWrite
                preference: "advancedMode"
                label: TranslationManager.translate("espresso.viewSelector.advancedCurves", "Advanced Curves")
                description: TranslationManager.translate("espresso.viewSelector.advancedCurvesDesc",
                                                          "Resistance, Conductance, Darcy R, Mix temp")
            }

            GraphStepEndingsCard {
                visible: selectorDialog.currentMode === "chart"
                writer: graphPreferenceWrite
            }

            GraphPriorShotCard {
                visible: selectorDialog.currentMode === "chart"
                writer: graphPreferenceWrite
            }

            GraphFlowScaleCard {
                visible: selectorDialog.currentMode === "chart"
            }
        }
    }
}
