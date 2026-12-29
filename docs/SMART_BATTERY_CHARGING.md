# Smart Battery Charging

How the Decenza tablet controls the DE1's USB port to maintain the tablet battery in a healthy range.

## Charging modes

[Settings → Machine](../qml/pages/settings/SettingsMachineTab.qml) submits charging preferences through the [settings service](../src/remote/settingspreferencesservicesource.cpp). [BatteryManager](../src/core/batterymanager.cpp) owns the mode and reads the tablet’s battery state. Disabling **USB Charger** overrides every mode.

| Smart charging | Requested port behavior when USB charging is enabled |
|---|---|
| Off | Stay on |
| On | Charge from 55% to 65% |
| Night | Charge from 90% to 95% whether the machine is awake or asleep |

Between thresholds the previous charging decision holds. The DE1 re-enables the port after ten minutes without a refresh. To keep the port off, the active, connected manager reasserts its request every minute and checks again on resume. [DE1Device::setUsbChargerOn](../src/ble/de1device.cpp) forces the register write past deduplication.

## Diagnosing a mismatch

A command records intent. The operating system reports whether the tablet is receiving power. Each sample reflects the **previous** port command. After five consecutive unexpected observations the manager raises a mismatch alert. Resume checks count too.

Check the machine’s sleep state, heater activity, cable and BLE logs. A missing power supply can also mean the BLE write silently failed. Compare the [battery widget](../qml/components/layout/items/BatteryLevelItem.qml) with the tablet’s own power status.

## Testing notes

For an [authorized hardware check](../CLAUDE.md#safety-and-authorization), power the tablet from the DE1 alone. A computer or other power source masks port behavior. With USB charging enabled and smart charging set to On, compare the reported power state after each threshold crossing with the requested state above.

## Reference: de1app implementation

- `de1plus/utils.tcl` — `check_battery_charger` proc.
- `de1plus/de1_comms.tcl` — `set_usb_charger_on` proc.
- 60 s cadence via `schedule_minute_task`.
