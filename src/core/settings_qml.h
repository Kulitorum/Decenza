#pragma once

// QML registration for Settings, kept OUT of settings.h on purpose: some of its consumers do
// not link Qt::Qml — `saw_parity` compiles settings.cpp against Core/Sql/Network/Gui/Bluetooth
// only (CMakeLists.txt) — so QML_FOREIGN annotates the type here, where only the Decenza
// target compiles it.
//
// A compile-time singleton, not a context property: a context property is invisible to
// qmllint, so each of the ~1,300 `Settings.<domain>.<prop>` references in QML counts as an
// unqualified-access warning. Decenza.qmltypes is the only place qmllint learns C++ types.

#include "core/contextsingletons_qml.h"
#include <QtQmlIntegration/qqmlintegration.h>
#include <QtQml/QQmlEngine>
#include <QtQml/QJSEngine>

// Brings Settings and, through it, all the domain classes — QML_FOREIGN needs each of them
// complete.
#include "settings.h"

struct SettingsForeign
{
    Q_GADGET
    QML_FOREIGN(Settings)
    QML_SINGLETON
    QML_NAMED_ELEMENT(Settings)

public:
    // Set by main() before the engine loads. main holds it on the stack and hands it to most
    // of the app long before any QML exists, so it is published, not constructed on demand.
    inline static Settings* s_singletonInstance = nullptr;

    static Settings* create(QQmlEngine*, QJSEngine* engine)
    {
        // No only-one-engine assert, unlike Qt's example: debug builds run a second QQmlEngine
        // for the GHC simulator window, given `Settings` as a context property (which resolves
        // ahead of a type name). Both reach main's object, so the assert would fire on a
        // correct program.
        return decenzaPublishedSingleton(s_singletonInstance, engine, "Settings",
                                         "Every Settings.<domain>.<prop> binding will be "
                                         "undefined.");
    }
};

// The domain sub-objects. Each is reachable only as `Settings.<domain>`, never
// constructed from QML.
//
// A runtime registration is invisible to qmltyperegistrar, so qmllint reported every
// `Settings.<domain>.<prop>` as a missing property (measured: 1,079 of them). Registered here,
// a typo like `Settings.brew.slectedFlushPreset` is caught by the linter instead of silently
// evaluating to undefined at runtime.
// Written out one by one rather than generated from a macro: moc does not expand macros that
// declare a class containing Q_GADGET/Q_OBJECT, so a macro here compiles but registers nothing.

struct SettingsMqttForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsMqtt)
    QML_NAMED_ELEMENT(SettingsMqttType)
    QML_UNCREATABLE("SettingsMqtt is created in C++")
};

struct SettingsAutoWakeForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsAutoWake)
    QML_NAMED_ELEMENT(SettingsAutoWakeType)
    QML_UNCREATABLE("SettingsAutoWake is created in C++")
};

struct SettingsHardwareForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsHardware)
    QML_NAMED_ELEMENT(SettingsHardwareType)
    QML_UNCREATABLE("SettingsHardware is created in C++")
};

struct SettingsAIForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsAI)
    QML_NAMED_ELEMENT(SettingsAIType)
    QML_UNCREATABLE("SettingsAI is created in C++")
};

struct SettingsThemeForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsTheme)
    QML_NAMED_ELEMENT(SettingsThemeType)
    QML_UNCREATABLE("SettingsTheme is created in C++")
};

struct SettingsVisualizerForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsVisualizer)
    QML_NAMED_ELEMENT(SettingsVisualizerType)
    QML_UNCREATABLE("SettingsVisualizer is created in C++")
};

struct SettingsDecentForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsDecent)
    QML_NAMED_ELEMENT(SettingsDecentType)
    QML_UNCREATABLE("SettingsDecent is created in C++")
};

struct SettingsUploadForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsUpload)
    QML_NAMED_ELEMENT(SettingsUploadType)
    QML_UNCREATABLE("SettingsUpload is created in C++")
};

struct SettingsMcpForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsMcp)
    QML_NAMED_ELEMENT(SettingsMcpType)
    QML_UNCREATABLE("SettingsMcp is created in C++")
};

struct SettingsBrewForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsBrew)
    QML_NAMED_ELEMENT(SettingsBrewType)
    QML_UNCREATABLE("SettingsBrew is created in C++")
};

struct SettingsDyeForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsDye)
    QML_NAMED_ELEMENT(SettingsDyeType)
    QML_UNCREATABLE("SettingsDye is created in C++")
};

struct SettingsNetworkForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsNetwork)
    QML_NAMED_ELEMENT(SettingsNetworkType)
    QML_UNCREATABLE("SettingsNetwork is created in C++")
};

struct SettingsGraphForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsGraph)
    QML_NAMED_ELEMENT(SettingsGraphType)
    QML_UNCREATABLE("SettingsGraph is created in C++")
};

struct SettingsAppForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsApp)
    QML_NAMED_ELEMENT(SettingsAppType)
    QML_UNCREATABLE("SettingsApp is created in C++")
};

struct SettingsCalibrationForeign
{
    Q_GADGET
    QML_FOREIGN(SettingsCalibration)
    QML_NAMED_ELEMENT(SettingsCalibrationType)
    QML_UNCREATABLE("SettingsCalibration is created in C++")
};
