import QtQuick
import Decenza

// The one entry point for editing a grind value anywhere in the app
// (replace-grind-inputs-with-picker): shows the value and opens GrindPickerDialog
// on tap; hosts keep no inline grind/RPM text inputs.
//
//   presentation: "pill"  — the brew bar's capsule.
//   presentation: "field" — matches StyledTextField's geometry, so it drops in
//                           where a text input sat.
//
// The host supplies the value and the grinder that OWNS it (the shot's grinder
// in post-shot review, the recipe's package in the wizard), which is not
// necessarily the active one. The control writes no Settings; the host applies
// the commit signals. An empty grindCommitted("") / rpmCommitted(0) is an
// explicit clear, and every host must apply it, the brew-bar pill included.
Item {
    id: root

    property string presentation: "field"

    property string grinderBrand: ""
    property string grinderModel: ""

    property string grindSetting: ""
    property int rpmValue: 0

    // Capability for this surface (grind-value-entry).
    readonly property bool rpmCapable: rowSource.rpmCapable

    // pill-only
    property color zoneTextColor: Theme.textColor
    property string zoneStyle: "standard"
    // See LayoutItemDelegate. Transparent = unset.
    property color zoneFillOverride: "transparent"

    // field-only
    property color fieldColor: Theme.insetBackgroundColor
    property string accessibleName: ""
    // The ValueInput family's inline size, to match the steppers beside it.
    property int valueFontPixelSize: Theme.scaled(16)

    readonly property bool _isPill: presentation === "pill"
    readonly property bool showRpm: rpmCapable && rpmValue > 0

    readonly property string valueText: {
        if (grindSetting.length > 0 && showRpm)
            return grindSetting + " · " + rpmValue
        if (grindSetting.length > 0)
            return grindSetting
        if (showRpm)
            return String(rpmValue)
        return TranslationManager.translate("grind.quickSelect.unset", "—")
    }
    readonly property string accessibleValue: {
        var parts = []
        if (grindSetting.length > 0)
            parts.push(grindSetting)
        if (showRpm)
            parts.push(rpmValue + " " + TranslationManager.translate("grind.quickSelect.rpmLabel", "RPM"))
        return parts.length > 0 ? parts.join(", ")
            : TranslationManager.translate("grind.quickSelect.unset", "—")
    }
    readonly property string _a11yName:
        (root.accessibleName.length > 0
            ? root.accessibleName
            : TranslationManager.translate("grind.quickSelect.label", "Grind"))
        + " " + root.accessibleValue + ". "
        + TranslationManager.translate("grind.quickSelect.tapToChange", "Tap to change")

    // Hugs its content, with a floor so "—" doesn't collapse to a sliver.
    implicitWidth: _isPill ? pill.implicitWidth
                           : Math.max(Theme.scaled(80),
                                      fieldText.implicitWidth + Theme.spacingMedium * 2)
    implicitHeight: _isPill ? Theme.scaled(32) : Theme.scaled(36)

    readonly property GrindRowSource rowSource: GrindRowSource {
        grinderBrand: root.grinderBrand
        grinderModel: root.grinderModel
    }

    signal grindCommitted(string value)   // "" = explicit clear
    signal rpmCommitted(int rpm)          // 0  = explicit clear
    signal dialInCommitted(var fields)     // Atomic map for revision-guarded hosts

    function openPicker() {
        picker.open()
    }

    // --- pill presentation (brew bar) ---
    Rectangle {
        id: pill
        visible: root._isPill
        anchors.centerIn: parent
        // Never narrower than a Ratio Quick-Select pill, so the two line up
        // at equal width on the brew bar.
        implicitWidth: Math.max(pillValue.implicitWidth, pillRef.implicitWidth)
                       + Theme.spacingMedium * 2
        width: implicitWidth
        height: Theme.scaled(32)
        radius: height / 2
        // Always a visible chip, since it is tappable. actionButtonFillOn also
        // lets the background chooser's preview supply a candidate fill.
        readonly property bool hasGlassChrome: Theme.glassChrome
        readonly property color pillFill: Theme.actionButtonFillOn(Theme.zoneChipColor(root.zoneStyle),
                                                                   root.zoneFillOverride)
        color: pillMa.pressed ? Qt.darker(pillFill, 1.15) : pillFill

        Accessible.role: Accessible.Button
        Accessible.name: root._a11yName
        Accessible.focusable: true
        Accessible.onPressAction: pillMa.clicked(null)

        // Width reference only: a ratio value in the Ratio pill's font.
        Text {
            id: pillRef
            visible: false
            text: "1:2.0"
            font.pixelSize: Theme.scaled(20)
            font.bold: true
        }
        Text {
            id: pillValue
            anchors.centerIn: parent
            text: root.valueText
            // Over the glass scrim, accent blue does not read; use the zone
            // text colour like the Sleep/Quit labels.
            color: pill.hasGlassChrome ? root.zoneTextColor : Theme.primaryColor
            font.pixelSize: Theme.scaled(20)
            font.bold: true
        }
        MouseArea { id: pillMa; anchors.fill: parent; onClicked: picker.open() }
    }

    // --- field presentation (form surfaces) ---
    Rectangle {
        id: field
        visible: !root._isPill
        anchors.fill: parent
        color: fieldMa.pressed ? Qt.darker(root.fieldColor, 1.1) : root.fieldColor
        // StyledTextField's geometry.
        radius: Theme.scaled(8)
        border.color: Theme.textSecondaryColor
        border.width: 1

        Accessible.role: Accessible.Button
        Accessible.name: root._a11yName
        Accessible.focusable: true
        Accessible.onPressAction: fieldMa.clicked(null)

        Text {
            id: fieldText
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            anchors.leftMargin: Theme.scaled(10)
            anchors.rightMargin: Theme.scaled(10)
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: root.valueText
            color: root.grindSetting.length > 0 || root.showRpm
                ? Theme.textColor : Theme.textSecondaryColor
            font.pixelSize: root.valueFontPixelSize
            font.bold: true
        }
        MouseArea { id: fieldMa; anchors.fill: parent; onClicked: picker.open() }
    }

    GrindPickerDialog {
        id: picker
        rowSource: root.rowSource
        currentGrind: root.grindSetting
        currentRpm: root.rpmValue
        onGrindPicked: function(v) { root.grindCommitted(v) }
        onRpmPicked: function(v) { root.rpmCommitted(parseInt(v) || 0) }
        onDialInPicked: function(fields) { root.dialInCommitted(fields) }
    }
}
