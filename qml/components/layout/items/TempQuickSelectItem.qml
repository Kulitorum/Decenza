import QtQuick
import QtQuick.Layouts
import Decenza

// Brew-temperature quick-select (composable-brew-bar). Outside the quick-select range
// (a tea or calibration profile) the pill is a read-out rather than a button over an empty picker.
// Values are stepped and stored in Celsius and displayed in the user's unit.
LayoutWidgetItem {
    id: root
    readonly property string labelText: TranslationManager.translate("temp.quickSelect.label", "Temp")

    readonly property double effectiveTempC: Settings.brew.hasTemperatureOverride
        ? Settings.brew.temperatureOverride
        : ProfileManager.profileTargetTemperature
    readonly property string valueText: root.effectiveTempC > 0
        ? Theme.formatTemperature(root.effectiveTempC, 1) : "—"

    // °C, with no user setting.
    readonly property real tempStepC: 0.5

    // Against the active recipe's / profile's temperature (recipe-baseline-not-override).
    readonly property bool overridden: MainController.temperatureIsRealOverride

    implicitWidth: col.implicitWidth
    implicitHeight: col.implicitHeight

    // Clamped to 70–100 °C, the override editor's window (BrewDialog.qml). An out-of-range
    // current temperature marks no row isCurrent, which canQuickSelect gates on. Each row:
    //   { value: <Celsius double>, label: <display string>, isCurrent: bool }, ascending.
    // Theme.formatTemperature reads the unit setting, so a unit change re-evaluates this.
    readonly property var rows: {
        var cur = root.effectiveTempC
        var step = root.tempStepC
        var out = []
        var seen = ({})
        for (let n = -5; n <= 5; n++) {
            let v = cur + n * step
            if (!(v >= 70 && v <= 100)) continue    // NaN-safe
            let key = v.toFixed(2)                   // fold float dirt + de-duplicate
            if (seen[key]) continue
            seen[key] = true
            out.push({ value: v, label: Theme.formatTemperature(v, 1), isCurrent: n === 0 })
        }
        return out
    }
    readonly property bool canQuickSelect: root.rows.some(function(r) { return r.isCurrent })

    function applyValueC(v) {
        // Sets or clears the override AND re-uploads the profile: a bare
        // Settings.brew.temperatureOverride write would not reach the DE1 until the next upload.
        HomePresetActions.applyTemperatureOverride(v)
    }

    ColumnLayout {
        id: col
        anchors.centerIn: parent
        width: parent.width
        spacing: Theme.scaled(2)

        Text {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: root.labelText
            color: root.zoneTextColor
            font: Theme.labelFont
        }

        Rectangle {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: tempValue.implicitWidth + Theme.spacingMedium * 2
            Layout.preferredHeight: Theme.scaled(32)
            radius: height / 2
            // Always a visible chip, so it reads as a button. Mirrors RatioQuickSelectItem.
            readonly property bool hasGlassChrome: Theme.glassChrome
            readonly property color pillFill: Theme.actionButtonFillOn(Theme.zoneChipColor(root.zoneStyle),
                                                                       root.zoneFillOverride)
            color: (tempMa.pressed && root.canQuickSelect) ? Qt.darker(pillFill, 1.15) : pillFill
            opacity: root.canQuickSelect ? 1.0 : 0.55

            Accessible.role: root.canQuickSelect ? Accessible.Button : Accessible.StaticText
            Accessible.name: root.canQuickSelect
                ? root.labelText + " " + root.valueText + ". "
                  + TranslationManager.translate("temp.quickSelect.tapToChange", "Tap to change")
                : root.labelText + " " + root.valueText
            Accessible.focusable: true
            Accessible.onPressAction: { if (root.canQuickSelect) tempMa.clicked(null) }

            Text {
                id: tempValue
                anchors.centerIn: parent
                text: root.valueText
                Accessible.ignored: true   // the pill Rectangle carries Accessible.name
                color: root.overridden
                    ? Theme.highlightColor
                    : (parent.hasGlassChrome ? root.zoneTextColor : Theme.primaryColor)
                font.pixelSize: Theme.scaled(20)
                font.bold: true
            }
            MouseArea {
                id: tempMa
                anchors.fill: parent
                enabled: root.canQuickSelect
                onClicked: tempDialog.open()
            }
        }
    }

    TempPickerDialog {
        id: tempDialog
        rows: root.rows
        onValuePicked: function(v) { root.applyValueC(v) }
    }
}
