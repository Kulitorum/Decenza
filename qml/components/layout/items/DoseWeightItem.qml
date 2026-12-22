import QtQuick
import QtQuick.Layouts
import Decenza

// Measured dose (composable-brew-bar). While the idle page's bean auto-capture weighs a
// dose it shows the live net instead and flashes at capture, then reverts to the
// recorded dose (the espresso panel keeps ticking live).
LayoutWidgetItem {
    id: root

    // "text" | "icon" (beans icon in place of the label)
    readonly property string displayMode: (modelData && modelData.displayMode) ? modelData.displayMode : "text"
    readonly property string colorChoice: (modelData && modelData.color) ? modelData.color : "default"

    readonly property string labelText: TranslationManager.translate("idle.status.beans", "Beans")
    // Published on Theme by IdlePage's beanCapture engine; -1 = not weighing.
    readonly property real liveNetG: Theme.doseLiveNetG
    readonly property bool captureFlash: Theme.doseCaptureFlash
    readonly property bool isLive: liveNetG >= 0
    readonly property string valueText: root.isLive
                                        ? root.liveNetG.toFixed(1) + " g"
                                        : RecipeContext.preferences.dyeBeanWeight > 0
                                          ? RecipeContext.preferences.dyeBeanWeight.toFixed(1) + " g"
                                          : "—"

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
            source: "qrc:/icons/coffeebeans.svg"
            iconSize: Theme.scaled(20)
            color: WidgetColor.resolve(root.colorChoice, root.zoneTextColor)
        }
        Text {
            Accessible.ignored: true
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: root.valueText
            color: WidgetColor.resolve(root.colorChoice,
                       root.captureFlash ? Theme.primaryTextColor
                     : root.isLive ? Theme.textSecondaryColor
                     : root.zoneTextColor)
            font.pixelSize: Theme.scaled(21)
            font.bold: root.zoneValueBold
        }
    }
}
