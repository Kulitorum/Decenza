import QtQuick
import QtQuick.Layouts
import Decenza

// Ratio quick-select (composable-brew-bar). A preset arms a RATIO ANCHOR on the session
// (add-yield-ratio-anchor): the target then derives from the dose and follows it.
LayoutWidgetItem {
    id: root
    readonly property string labelText: TranslationManager.translate("idle.status.ratio", "Ratio")
    // With no dose recorded a derived ratio is unknowable, so show a dash, not a stand-in.
    readonly property double activeRatio: ProfileManager.brewByRatio > 0
        ? ProfileManager.brewByRatio
        : (ProfileManager.brewByRatioDose > 0
           ? ProfileManager.targetWeight / ProfileManager.brewByRatioDose : 0)
    readonly property string ratioText: activeRatio > 0 ? "1:" + activeRatio.toFixed(1) : "1:—"
    // Against the recipe's/bag's stored spec, not the profile.
    readonly property bool overridden: MainController.yieldIsRealOverride

    implicitWidth: col.implicitWidth
    implicitHeight: col.implicitHeight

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
            Layout.preferredWidth: ratioValue.implicitWidth + Theme.spacingMedium * 2
            Layout.preferredHeight: Theme.scaled(32)
            radius: height / 2
            // Always a visible chip: it is tappable, so it must read as a button, not a
            // plain readout like Beans/Milk.
            readonly property bool hasGlassChrome: Theme.glassChrome
            readonly property color pillFill: Theme.actionButtonFillOn(Theme.zoneChipColor(root.zoneStyle),
                                                                      root.zoneFillOverride)
            color: ratioMa.pressed ? Qt.darker(pillFill, 1.15) : pillFill

            Accessible.role: Accessible.Button
            Accessible.name: root.labelText + " " + root.ratioText + ". "
                             + TranslationManager.translate("idle.ratio.tapToChange", "Tap to change")
            Accessible.focusable: true
            Accessible.onPressAction: ratioMa.clicked(null)

            Text {
                id: ratioValue
                anchors.centerIn: parent
                text: root.ratioText
                Accessible.ignored: true   // the pill Rectangle carries Accessible.name
                color: root.overridden
                    ? Theme.highlightColor
                    : (parent.hasGlassChrome ? root.zoneTextColor : Theme.primaryColor)
                font.pixelSize: Theme.scaled(20)
                font.bold: true
            }
            MouseArea { id: ratioMa; anchors.fill: parent; onClicked: ratioDialog.open() }
        }
    }

    RatioPresetDialog { id: ratioDialog }
}
