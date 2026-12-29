# Settings

## Adding or changing a setting

1. Locate the owning domain in [Settings](../../src/core/settings.h).
   Extend the narrowest existing domain. The parent coordinates cross-domain
   behavior. Consumers that only need one domain can take its typed pointer.
2. Follow [SettingsApp](../../src/core/settings_app.h) for the typed property,
   `FINAL`, getter, setter and notification. Define the default and validation
   in one place. Emit changes only when the effective value changes.
3. Find the key in the owning domain. Preserve it across moves or migrate it
   explicitly. Use [AppSettings](../../src/core/appsettings.cpp) even to seed
   tests. Bare `QSettings` bypasses test isolation and can touch real preferences.
   Check [serialization](../../src/core/settingsserializer.cpp)
   for import, export, sensitive data and device-local exclusions.
4. Check [native settings tests](../../tests/tst_settings.cpp),
   [storage tests](../../tests/tst_appsettings.cpp) and any affected
   [remote settings tests](../../tests/tst_remotesettings.cpp). Exercise fresh
   defaults, stored values, changes and reload.

## QML access pattern

Native Settings exposes more domains than [RemoteSettings](../../src/webclient/remotesettings.h).
Check both before binding shared QML. Use [the domain service](SHARED_UI.md)
for host edits. Target the actual emitter in `Connections`. A remote property
can share a notification with other properties.

Use [Theme](../../qml/Theme.qml) for colors and background state. For visible
settings follow [settings search](QML_GOTCHAS.md#settings-search).
MCP exposure is a separate [allowlist decision](MCP_SERVER.md#tools).

## New domains

- Declare the QObject in `src/core/settings_<domain>.h` and put implementation
  in the matching source. Include the concrete type in `settings.h`. The typed
  constant, final property and accessor let qmllint check the domain’s members.
  Erasing the pointer to `QObject*` loses that validation.
- Parent and construct the domain in [Settings](../../src/core/settings.cpp).
  Follow [settings_qml.h](../../src/core/settings_qml.h) for registration.
  Check [application](../../CMakeLists.txt) and [test](../../tests/CMakeLists.txt)
  source lists and the applicable remote service inputs.
- Connect cross-domain effects in the parent. A method can emit a request
  signal when no property notification captures the event. For example, the
  calibration reset needs to clear related offsets.
- [SettingsCalibration](../../src/core/settings_calibration.cpp) reads scale
  and basket context through a non-owning owner pointer. Preserve standalone
  construction and null handling. Check the pointer actually being dereferenced.
