import QtQuick
import QtQuick.Layouts
import Decenza

// Layout widget: measured milk weight (composable-brew-bar).
// Shows the host's live in-session milk while steaming and falls back to the last committed session weight
// (SteamService.state.lastSteamMilkG); "—" when neither is available.
LayoutWidgetItem {
    id: root

    // Per-instance display mode ("text" default | "icon": the shared steam icon
    // in place of the label) and color override. See WidgetColor for the palette.
    readonly property string displayMode: (modelData && modelData.displayMode) ? modelData.displayMode : "text"
    readonly property string colorChoice: (modelData && modelData.color) ? modelData.color : "default"

    readonly property string labelText: TranslationManager.translate("idle.status.milk", "Milk")
    // Live in-session milk from the preparation service. Fall back to the last
    // committed session value when there is no current measurement.
    readonly property double liveMilkG:
        PreparationService.state.sessionMeasuredMilkG > 0 ? PreparationService.state.sessionMeasuredMilkG : 0
    readonly property double milkG: liveMilkG > 0 ? liveMilkG
        : SteamService.ready ? SteamService.state.lastSteamMilkG : 0
    readonly property string valueText: milkG > 0 ? milkG.toFixed(1) + " g" : "—"

    implicitWidth: col.implicitWidth
    implicitHeight: col.implicitHeight

    // Re-read the value while TalkBack sits on it (LiveAnnouncer).
    onActiveFocusChanged: LiveAnnouncer.readoutFocusChanged(root)
    Accessible.role: Accessible.StaticText
    Accessible.name: root.labelText + ": " + root.valueText
    Accessible.focusable: true

    ColumnLayout {
        id: col
        anchors.centerIn: parent
        width: parent.width
        spacing: 0
        Text {
            Accessible.ignored: true
            visible: root.displayMode !== "icon"
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: root.labelText
            color: root.zoneTextColor
            font: Theme.labelFont
        }
        ThemedIcon {
            visible: root.displayMode === "icon"
            Layout.alignment: Qt.AlignHCenter
            source: "qrc:/icons/steam.svg"
            iconSize: Theme.scaled(20)
            color: WidgetColor.resolve(root.colorChoice, root.zoneTextColor)
        }
        Text {
            Accessible.ignored: true
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: root.valueText
            color: WidgetColor.resolve(root.colorChoice, root.zoneTextColor)
            font.pixelSize: Theme.scaled(21)
            font.bold: root.zoneValueBold
        }
    }
}
