import QtQuick
import Decenza

BatteryWidgetItem {
    id: root

    readonly property int level: HostStatusService.state.batteryPercent

    widgetType: "batteryLevel"
    iconSource: Theme.batteryIcon(level, false)
    levelColor: WidgetColor.resolve(colorChoice, Theme.batteryColor(level, false))
    displayText: level + "%"
    label: TranslationManager.translate("idle.label.battery", "Battery")
    accessibleText: {
        var warning = root.level <= Theme.batteryLowPercent
            ? ". " + TranslationManager.translate("battery.accessible.warning", "Warning: battery level is low")
            : ""
        return TranslationManager.translate("battery.accessible.level", "Battery level: %1 percent").arg(root.level) + warning
    }
}
