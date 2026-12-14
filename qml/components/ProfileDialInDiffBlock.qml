pragma ComponentBehavior: Bound

import QtQuick
import Decenza

// "Your changes from <bundled profile>" (summarize-profile-changes-from-builtin).
// Fed by ProfileManager.profileDialInDiff / profileDialInDiffForJson, which
// return raw values, a stable `kind` and a decimal count; the label is
// translated and the unit applied here.
Column {
    id: root

    // No base: render nothing. A base with no rows: "unchanged copy". A base
    // with rows: list them.
    property var diff: ({})
    // For a base that is not a bundled profile (the shot comparison).
    property string headingOverride: ""
    readonly property string heading: headingOverride.length > 0 ? headingOverride
        : unchanged ? TranslationManager.translate("profilediff.unchanged", "Unchanged copy of %1").arg(baseTitle)
        : TranslationManager.translate("profilediff.heading", "Your changes from %1").arg(baseTitle)

    readonly property bool hasBase: !!diff && diff.hasBase === true
    readonly property bool unchanged: hasBase && diff.unchanged === true
    readonly property string baseTitle: hasBase ? (diff.baseTitle || "") : ""
    readonly property var rows: hasBase ? (diff.rows || []) : []

    visible: hasBase
    spacing: Theme.spacingSmall

    // An unmapped kind shows its raw identifier rather than hiding a real difference.
    function lbl(id) {
        const e = ProfileManager.dialInLabels[id]
        return e ? TranslationManager.translate(e.key, e.label) : id
    }

    function labelFor(row) {
        var base = lbl(row.kind)
        if (row.frameIndex < 0) return base
        var step = row.frameName && row.frameName.length > 0
            ? row.frameName : lbl("step").arg(row.frameIndex + 1)
        return step + " · " + base
    }

    function formatNumber(row, value, decimals) {
        // "celsiusTank" differs from celsius only in the C++ compare tolerance.
        if (row.unit === "celsius" || row.unit === "celsiusTank")
            return Theme.formatTemperature(value, decimals)
        var suffix = ""
        if (row.unit === "bar") suffix = " " + TranslationManager.translate("espresso.unit.bar", "bar")
        else if (row.unit === "mlPerSec") suffix = " " + TranslationManager.translate("espresso.unit.flowRate", "mL/s")
        else if (row.unit === "g") suffix = " " + TranslationManager.translate("common.unit.grams", "g")
        else if (row.unit === "ml") suffix = " " + TranslationManager.translate("common.unit.ml", "mL")
        // An unmapped token appends the raw token: a bare number would look
        // finished and be wrong. C++ can mint "s" and "count", unmapped here.
        else if (row.unit && row.unit.length > 0) suffix = " " + row.unit
        return value.toFixed(decimals) + suffix
    }

    function changeText(row) {
        if (!row.numeric)
            return (row.oldText || "—") + " → " + (row.newText || "—")
        return formatNumber(row, row.oldValue, row.decimals) + " → " + formatNumber(row, row.newValue, row.decimals)
    }

    readonly property string accessibleSummary: {
        if (!root.hasBase) return ""
        if (root.unchanged)
            return TranslationManager.translate("profilediff.unchanged",
                       "Unchanged copy of %1").arg(root.baseTitle)
        var parts = []
        for (let i = 0; i < root.rows.length; i++)
            parts.push(root.labelFor(root.rows[i]) + " " + root.changeText(root.rows[i]))
        return root.heading + ": " + parts.join(", ")
    }

    Accessible.role: Accessible.Grouping
    Accessible.name: root.heading
    Accessible.description: root.accessibleSummary

    Rectangle {
        width: root.width
        height: blockContent.implicitHeight + Theme.spacingMedium * 2
        color: Theme.backgroundColor
        radius: Theme.cardRadius
        border.color: Theme.borderColor
        border.width: 1

        Column {
            id: blockContent
            x: Theme.spacingMedium
            y: Theme.spacingMedium
            width: parent.width - Theme.spacingMedium * 2
            spacing: Theme.spacingSmall

            Text {
                width: parent.width
                text: root.heading
                font: Theme.subtitleFont
                color: Theme.textColor
                wrapMode: Text.WordWrap
                Accessible.ignored: true
            }

            Repeater {
                model: root.rows

                delegate: Item {
                    id: diffRow

                    // Bound pragma: every model role read must be `required`.
                    required property var modelData

                    width: blockContent.width
                    implicitHeight: Math.max(fieldLabel.implicitHeight, changeValue.implicitHeight)

                    Text {
                        id: fieldLabel
                        anchors.left: parent.left
                        anchors.right: changeValue.left
                        anchors.rightMargin: Theme.spacingSmall
                        text: root.labelFor(diffRow.modelData)
                        font: Theme.captionFont
                        color: Theme.textSecondaryColor
                        elide: Text.ElideRight
                        Accessible.ignored: true
                    }

                    Text {
                        id: changeValue
                        anchors.right: parent.right
                        text: root.changeText(diffRow.modelData)
                        font: Theme.captionFont
                        color: Theme.textColor
                        Accessible.ignored: true
                    }
                }
            }
        }
    }
}
