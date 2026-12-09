// Delegates below declare their model roles with `required property`; ids from this file then
// resolve statically inside them. See PresetPillRow.qml for the full rationale.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// Brief shot quality summary dialog — no AI, computed from curve data.
// Shows only noteworthy observations + a verdict.
// Analysis logic lives in C++ (ShotAnalysis) — this is a thin display layer.
DecenzaDialog {
    id: analysisDialog

    property var shotData: ({})

    title: TranslationManager.translate("shotAnalysis.title", "Shot Summary")
    modal: true
    anchors.centerIn: Overlay.overlay
    width: Math.min(Overlay.overlay ? Overlay.overlay.width * 0.9 : Theme.scaled(450), Theme.scaled(450))
    padding: 0

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.color: Theme.borderColor
        border.width: Theme.scaled(1)
    }

    header: null
    footer: null

    // Analysis lines come from `shotData.summaryLines`, populated by
    // ShotHistoryStorage::convertShotRecord's analyzeShot() pass.
    // QML exposes QVariantList from a Q_GADGET as a QML sequence type, not a
    // native JS Array — Array.isArray() returns false for it. Use ?? instead.
    property var analysisLines: {
        if (!analysisDialog.visible) return []
        return shotData?.summaryLines ?? []
    }

    // Lines arrive in English, which the AI and MCP keep; translate them here by
    // kind. A fallback must be a literal for the string scanner, and must equal
    // the C++ text (tst_shotanalysis checks it). Kinds with no key show as sent.
    function lineText(line: var): string {
        switch (line.kind) {
        case "grind_limiter_pinned":
            return TranslationManager.translate("shotAnalysis.line.grindLimiterPinned",
                "Flow stayed under target with pressure at the step's limit — grind too fine")
        }
        return line.text
    }

    contentItem: ColumnLayout {
        spacing: Theme.spacingSmall

        Text {
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Theme.spacingMedium
            Layout.leftMargin: Theme.spacingMedium
            Layout.rightMargin: Theme.spacingMedium
            text: analysisDialog.title
            color: Theme.textColor
            font: Theme.subtitleFont
            Accessible.ignored: true
        }

        // Analysis lines
        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spacingMedium
            Layout.rightMargin: Theme.spacingMedium
            spacing: Theme.spacingSmall

            Repeater {
                model: analysisDialog.analysisLines

                delegate: RowLayout {
                    id: analysisRow

                    required property var modelData
                    required property int index
                    Layout.fillWidth: true
                    spacing: Theme.spacingSmall

                    Accessible.role: Accessible.StaticText
                    Accessible.name: analysisDialog.lineText(modelData)
                    Accessible.focusable: true

                    // Colored dot for non-verdict lines
                    Rectangle {
                        visible: analysisRow.modelData.type !== "verdict"
                        Layout.preferredWidth: Theme.scaled(6)
                        Layout.preferredHeight: Theme.scaled(6)
                        radius: Theme.scaled(3)
                        Layout.alignment: Qt.AlignTop
                        Layout.topMargin: Theme.scaled(6)
                        Accessible.ignored: true
                        color: {
                            if (analysisRow.modelData.type === "good") return Theme.successColor
                            if (analysisRow.modelData.type === "caution") return Theme.warningColor
                            if (analysisRow.modelData.type === "warning") return Theme.errorColor
                            return Theme.textSecondaryColor
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        text: analysisDialog.lineText(analysisRow.modelData)
                        font: analysisRow.modelData.type === "verdict" ? Theme.subtitleFont : Theme.bodyFont
                        color: analysisRow.modelData.type === "verdict" ? Theme.textColor : Theme.textSecondaryColor
                        wrapMode: Text.Wrap
                        topPadding: analysisRow.modelData.type === "verdict" ? Theme.spacingSmall : 0
                        Accessible.ignored: true
                    }
                }
            }
        }

        // Close button
        AccessibleButton {
            Layout.fillWidth: true
            Layout.margins: Theme.spacingMedium
            text: TranslationManager.translate("common.button.ok", "OK")
            accessibleName: TranslationManager.translate("common.accessibility.dismissDialog", "Dismiss dialog")
            onClicked: analysisDialog.close()
        }
    }
}
