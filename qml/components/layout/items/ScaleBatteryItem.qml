import QtQuick
import Decenza

BatteryWidgetItem {
    id: root

    readonly property bool scaleConnected: ScaleDevice && ScaleDevice.connected && !ScaleDevice.isFlowScale
    readonly property int level: scaleConnected ? ScaleDevice.batteryLevel : -1
    readonly property bool hasLevel: level >= 0 && level <= 100
    // While charging, the BT battery byte is a sentinel (0xFF -> 100), not a percent,
    // so show "Charging" instead. WiFi reports charging alongside a real percent and
    // gets the same treatment.
    readonly property bool charging: scaleConnected && ScaleDevice.charging

    widgetType: "scaleBattery"
    iconSource: (charging || hasLevel) ? Theme.batteryIcon(level, charging) : "qrc:/icons/battery-0.svg"
    levelColor: {
        if (root.hasColorOverride) return WidgetColor.resolve(root.colorChoice, Theme.textColor)
        if (!root.charging && !root.hasLevel) return Theme.textSecondaryColor
        return Theme.batteryColor(root.level, root.charging)
    }
    displayText: {
        if (!root.scaleConnected) return "--"
        if (root.charging) return TranslationManager.translate("scaleBattery.display.charging", "Charging")
        if (!root.hasLevel) return TranslationManager.translate("scaleBattery.display.notAvailable", "N/A")
        return root.level + "%"
    }
    label: TranslationManager.translate("idle.label.scaleBattery", "Scale Battery")
    accessibleText: {
        if (!root.scaleConnected)
            return TranslationManager.translate("scaleBattery.accessible.disconnected", "Scale battery: no scale connected")
        if (root.charging)
            return TranslationManager.translate("scaleBattery.accessible.charging", "Scale battery: charging")
        if (!root.hasLevel)
            return TranslationManager.translate("scaleBattery.accessible.notReported", "Scale battery: not reported by this scale")
        var warning = root.level <= Theme.batteryLowPercent
            ? ". " + TranslationManager.translate("scaleBattery.accessible.warning", "Warning: scale battery is low")
            : ""
        return TranslationManager.translate("scaleBattery.accessible.level", "Scale battery: %1 percent").arg(root.level) + warning
    }
}
