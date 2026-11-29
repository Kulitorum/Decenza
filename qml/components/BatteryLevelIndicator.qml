import QtQuick
import Decenza

// Battery icon and percent for a connected accessory. While charging the percent is
// unreliable (a scale reports a 0xFF sentinel as 100%), so it reads "Charging".
Row {
    id: root

    property int level: -1
    property bool charging: false
    property int textPixelSize: Theme.labelFont.pixelSize

    // What a screen reader says for it; empty while hidden. A parent that ignores this
    // item for accessibility speaks this in its own name.
    readonly property bool known: level >= 0 && level <= 100
    readonly property string spokenText: !known ? ""
        : charging ? TranslationManager.translate("batteryIndicator.accessible.charging", "Battery charging")
        : TranslationManager.translate("batteryIndicator.accessible.level", "Battery %1 percent").arg(level)
          + (level <= Theme.batteryLowPercent
             ? ". " + TranslationManager.translate("battery.accessible.warning", "Warning: battery level is low") : "")

    visible: known
    spacing: Theme.scaled(4)

    Accessible.role: Accessible.StaticText
    Accessible.name: spokenText

    Image {
        anchors.verticalCenter: parent.verticalCenter
        source: Theme.batteryIcon(root.level, root.charging)
        sourceSize.width: root.textPixelSize
        sourceSize.height: root.textPixelSize
        Accessible.ignored: true
    }

    Text {
        text: root.charging
              ? TranslationManager.translate("scaleBattery.display.charging", "Charging")
              : root.level + "%"
        color: Theme.batteryColor(root.level, root.charging)
        font.pixelSize: root.textPixelSize
        Accessible.ignored: true
    }
}
