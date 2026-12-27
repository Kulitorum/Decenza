#pragma once

#include <QObject>
#include "appsettings.h"
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QTimer>
#include <algorithm>
#ifdef DECENZA_TESTING
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#endif
// The domain sub-objects are INCLUDED, not forward-declared, so the QML-facing Q_PROPERTYs carry
// their concrete types. Behind a `QObject*`:
//
//   - qmllint cannot check the property. That blinded it to 1,310 QML call sites across 281
//     distinct settings, so `Settings.brew.slectedFlushPreset` linted clean and failed silently
//     at runtime — the class of defect PR Kulitorum/Decenza#1661 fixed.
//   - qmlcachegen cannot resolve those bindings ahead of time and falls back to a runtime lookup.
//   - The QML language server cannot autocomplete or navigate them.
//
// A pointer Q_PROPERTY needs a COMPLETE type: a forward declaration fails the build ("Pointer
// Meta Types must either point to fully-defined types or be declared with
// Q_DECLARE_OPAQUE_POINTER"). Q_DECLARE_OPAQUE_POINTER is NOT a way around this — it compiles and
// satisfies qmllint, then hands QML a `QVariant(SettingsBrew*)` instead of an object, so
// everything under `Settings.<domain>` fails at runtime;
// tst_settings::qmlChainsThroughDomainSubObjects pins the working behaviour.
//
// The cost, measured: editing one domain header takes 60 s instead of 26 s on this machine
// (warm ccache, ASan+UBSan debug), +129 C++ translation units — the 218 QML cache units in the
// dirty set rebuild either way, because any moc-metadata change invalidates Decenza.qmltypes.
// 86 TUs include this header directly and 49 of them already pulled in a domain header. A narrow
// consumer taking Settings<Domain>* still rebuilds only on its own header. See
// openspec/changes/archive/2026-07-29-fix-qmllint-usability/design.md D2a for the full measurement.
#include "settings_mqtt.h"
#include "settings_autowake.h"
#include "settings_hardware.h"
#include "settings_ai.h"
#include "settings_theme.h"
#include "settings_visualizer.h"
#include "settings_decent.h"
#include "settings_upload.h"
#include "settings_mcp.h"
#include "settings_brew.h"
#include "settings_dye.h"
#include "settings_network.h"
#include "settings_app.h"
#include "settings_calibration.h"
#include "settings_graph.h"


class Settings : public QObject {
    Q_OBJECT

    // Each type must also be QML-known — QML_FOREIGN in settings_qml.h — or chained access resolves to
    // `undefined` at runtime while still compiling clean.
    //
    // FINAL is not decoration. Without it qmlcachegen refuses to compile any chained lookup
    // through these accessors — `Settings.theme.x` degrades the base to `var`, and the NEXT
    // lookup off that base fails with "Cannot use shadowable base type for further lookups"
    // (qqmljsshadowcheck.cpp:248). For a plain (non-extended) singleton, FINAL is what makes the
    // member NotShadowable — qqmljsshadowcheck.cpp:196-198 (an extended singleton takes :176).
    //
    // Measured: the project had 574 shadowable-base skips; FINAL on these accessors removed 429
    // of them (measured when there were twelve), FINAL on the remaining settings properties 73
    // more, leaving 72 on other classes. The 429 skips yielded only +394 AOT-compiled bindings,
    // because 35 then failed for a DIFFERENT reason.
    // docs/CLAUDE_MD/BUILD_PERFORMANCE.md holds the AOT numbers and whether AOT is worth it here.
    //
    // QML cannot shadow these names: Settings is QML_SINGLETON and every domain type is
    // QML_UNCREATABLE (settings_qml.h). On the C++ side nothing subclasses Settings today; do not
    // drop FINAL to make room for a subclass without re-reading that trade.
    Q_PROPERTY(SettingsMqtt* mqtt READ mqtt CONSTANT FINAL)
    Q_PROPERTY(SettingsAutoWake* autoWake READ autoWake CONSTANT FINAL)
    Q_PROPERTY(SettingsHardware* hardware READ hardware CONSTANT FINAL)
    Q_PROPERTY(SettingsAI* ai READ ai CONSTANT FINAL)
    Q_PROPERTY(SettingsTheme* theme READ theme CONSTANT FINAL)
    Q_PROPERTY(SettingsVisualizer* visualizer READ visualizer CONSTANT FINAL)
    Q_PROPERTY(SettingsDecent* decent READ decent CONSTANT FINAL)
    Q_PROPERTY(SettingsUpload* upload READ upload CONSTANT FINAL)
    Q_PROPERTY(SettingsMcp* mcp READ mcp CONSTANT FINAL)
    Q_PROPERTY(SettingsBrew* brew READ brew CONSTANT FINAL)
    Q_PROPERTY(SettingsDye* dye READ dye CONSTANT FINAL)
    Q_PROPERTY(SettingsNetwork* network READ network CONSTANT FINAL)
    Q_PROPERTY(SettingsApp* app READ app CONSTANT FINAL)
    Q_PROPERTY(SettingsCalibration* calibration READ calibration CONSTANT FINAL)
    Q_PROPERTY(SettingsGraph* graph READ graph CONSTANT FINAL)

    // Machine settings
    Q_PROPERTY(QString machineAddress READ machineAddress WRITE setMachineAddress NOTIFY machineAddressChanged FINAL)
    Q_PROPERTY(QString scaleAddress READ scaleAddress WRITE setScaleAddress NOTIFY scaleAddressChanged FINAL)
    Q_PROPERTY(QString scaleType READ scaleType WRITE setScaleType NOTIFY scaleTypeChanged FINAL)
    Q_PROPERTY(bool keepScaleOn READ keepScaleOn WRITE setKeepScaleOn NOTIFY keepScaleOnChanged FINAL)
    Q_PROPERTY(QString scaleName READ scaleName WRITE setScaleName NOTIFY scaleNameChanged FINAL)

    // Multi-scale management
    Q_PROPERTY(QVariantList knownScales READ knownScales NOTIFY knownScalesChanged FINAL)
    Q_PROPERTY(QString primaryScaleAddress READ primaryScaleAddress NOTIFY knownScalesChanged FINAL)

    // FlowScale (virtual scale from flow data)
    Q_PROPERTY(bool useFlowScale READ useFlowScale WRITE setUseFlowScale NOTIFY useFlowScaleChanged FINAL)

    Q_PROPERTY(bool showScaleDialogs READ showScaleDialogs WRITE setShowScaleDialogs NOTIFY showScaleDialogsChanged FINAL)

    // Refractometer (DiFluid R2)
    Q_PROPERTY(QString savedRefractometerAddress READ savedRefractometerAddress WRITE setSavedRefractometerAddress NOTIFY savedRefractometerChanged FINAL)
    Q_PROPERTY(QString savedRefractometerName READ savedRefractometerName WRITE setSavedRefractometerName NOTIFY savedRefractometerChanged FINAL)

    // Enable periodic USB SCANNING, for the DE1 and the scale together. Off by
    // default to save battery on devices that never attach anything over USB.
    //
    // Scanning only. It does not gate hotplug, the on-demand probe behind "Scan for
    // Devices", or an already-connected device — so on a platform with hotplug
    // (Android) a plugged-in device works with this off. The storage key
    // "usb/serialEnabled" predates the scale.
    Q_PROPERTY(bool usbSerialEnabled READ usbSerialEnabled WRITE setUsbSerialEnabled NOTIFY usbSerialEnabledChanged FINAL)

public:
    explicit Settings(QObject* parent = nullptr);

#ifdef DECENZA_TESTING
    // The isolated store location test builds use in place of the real one, so
    // a test run cannot clobber a developer's actual settings (e.g. a real API
    // key). PID-scoped, so concurrent and repeated runs don't collide.
    //
    // AppSettings resolves here under DECENZA_TESTING (see appsettings.cpp),
    // which makes the isolation impossible to bypass. Tests seeding raw
    // pre-construction state should construct an `AppSettings`.
    //
    // Inline so lean test binaries that link only a single
    // settings_<domain>.cpp still resolve the symbol.
    static QString testQSettingsPath()
    {
        // Process ids are reused, so an earlier run may have left a file at this path.
        static const QString path = [] {
            const QString p = QDir::tempPath() + QStringLiteral("/decenza_test_settings_%1.ini")
                .arg(QCoreApplication::applicationPid());
            QFile::remove(p);
            return p;
        }();
        return path;
    }
#endif

    SettingsMqtt* mqtt() const { return m_mqtt; }
    SettingsAutoWake* autoWake() const { return m_autoWake; }
    SettingsHardware* hardware() const { return m_hardware; }
    SettingsAI* ai() const { return m_ai; }
    SettingsTheme* theme() const { return m_theme; }
    SettingsVisualizer* visualizer() const { return m_visualizer; }
    SettingsDecent* decent() const { return m_decent; }
    SettingsUpload* upload() const { return m_upload; }
    SettingsMcp* mcp() const { return m_mcp; }
    SettingsBrew* brew() const { return m_brew; }
    SettingsDye* dye() const { return m_dye; }
    SettingsNetwork* network() const { return m_network; }
    SettingsApp* app() const { return m_app; }
    SettingsCalibration* calibration() const { return m_calibration; }
    SettingsGraph* graph() const { return m_graph; }



    // Machine settings
    QString machineAddress() const;
    void setMachineAddress(const QString& address);

    QString scaleAddress() const;
    void setScaleAddress(const QString& address);

    bool keepScaleOn() const;
    void setKeepScaleOn(bool keep);

    QString scaleType() const;
    void setScaleType(const QString& type);

    QString scaleName() const;
    void setScaleName(const QString& name);

    // Multi-scale management
    Q_INVOKABLE QVariantList knownScales() const;
    QStringList knownScaleAddresses() const;
    Q_INVOKABLE void addKnownScale(const QString& address, const QString& type, const QString& name);
    Q_INVOKABLE void removeKnownScale(const QString& address);
    Q_INVOKABLE void setPrimaryScale(const QString& address);
    Q_INVOKABLE QString primaryScaleAddress() const;
    Q_INVOKABLE bool isKnownScale(const QString& address) const;


    // FlowScale
    bool useFlowScale() const;
    void setUseFlowScale(bool enabled);

    // Scale connection alert dialogs
    bool showScaleDialogs() const;
    void setShowScaleDialogs(bool enabled);

    // Refractometer
    QString savedRefractometerAddress() const;
    void setSavedRefractometerAddress(const QString& address);
    QString savedRefractometerName() const;
    void setSavedRefractometerName(const QString& name);

    // USB serial polling
    bool usbSerialEnabled() const;
    void setUsbSerialEnabled(bool enabled);

    void sync() { m_settings.sync(); }

    Q_INVOKABLE void factoryReset();

    // Generic settings access (for extensibility)
    Q_INVOKABLE QVariant value(const QString& key, const QVariant& defaultValue = QVariant()) const;
    Q_INVOKABLE void setValue(const QString& key, const QVariant& value);

    // QSettings' INI backend (used on Android/Linux/iOS)
    // round-trips booleans as the strings "true"/"false", which JavaScript then
    // treats as truthy, so `Settings.value("foo", true)` is wrong once written.
    Q_INVOKABLE bool boolValue(const QString& key, bool defaultValue = false) const;

signals:
    void machineAddressChanged();
    void scaleAddressChanged();
    void scaleTypeChanged();
    void keepScaleOnChanged();
    void scaleNameChanged();
    void knownScalesChanged();
    void useFlowScaleChanged();
    void showScaleDialogsChanged();
    void savedRefractometerChanged();
    void usbSerialEnabledChanged();
    void valueChanged(const QString& key);

private:
    void writeKnownScales(const QVariantList& scales);

    mutable AppSettings m_settings;

    // Domain sub-objects (composition façade)
    SettingsMqtt* m_mqtt = nullptr;
    SettingsAutoWake* m_autoWake = nullptr;
    SettingsHardware* m_hardware = nullptr;
    SettingsAI* m_ai = nullptr;
    SettingsTheme* m_theme = nullptr;
    SettingsVisualizer* m_visualizer = nullptr;
    SettingsDecent* m_decent = nullptr;
    SettingsUpload* m_upload = nullptr;
    SettingsMcp* m_mcp = nullptr;
    SettingsBrew* m_brew = nullptr;
    SettingsDye* m_dye = nullptr;
    SettingsNetwork* m_network = nullptr;
    SettingsApp* m_app = nullptr;
    SettingsCalibration* m_calibration = nullptr;
    SettingsGraph* m_graph = nullptr;
};
