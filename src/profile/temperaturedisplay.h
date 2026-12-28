#pragma once

#include "temperatureranges.h"

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVector>
#include <QtQmlIntegration/qqmlintegration.h>

// Adaptive rendering of a profile's temperature(s) for the shot-plan widget and
// the Brew Settings dialog. A brew temperature override shifts EVERY frame by a
// uniform delta (preserving the curve shape), so a single number misrepresents a
// multi-temperature profile. These pure functions show the profile's own
// temperature(s) plus the OFFSET that will be applied to every step (e.g. "+1°"),
// keyed on the count of distinct frame temperatures (N):
//   N = 1  → single value          "90°C"
//   N = 2  → spaced mid-dot list   "90 · 88°C"
//   N ≥ 3  → first…last ellipsis    "84…52°C"   (trajectory order, not sorted)
// An active override appends a signed delta tag ("90 · 88°C +1°").
// The output carries no translatable words, so callers compose any labels.
namespace TemperatureDisplay {

// --- Unit-conversion primitives (display/entry only; storage stays Celsius) ---
// An absolute temperature shifts origin (×9/5 +32); a DELTA/offset scales only
// (+4°C = +7.2°F). The QML Theme helpers delegate here via TemperatureDisplayBridge.
double cToDisplay(double celsius, bool fahrenheit);
double displayToC(double display, bool fahrenheit);
double cDeltaToDisplay(double deltaCelsius, bool fahrenheit);
double displayToCDelta(double deltaDisplay, bool fahrenheit);
QString unitSuffix(bool fahrenheit);

//   anchorTemp  – the profile's espressoTemperature; the override delta is
//                 (overrideTemp - anchorTemp), and it is the fallback value when
//                 stepTemps is empty
//   fahrenheit  – display in °F; inputs stay Celsius
//   baselineShiftC – added to every displayed frame temperature, to show a recipe's
//                 OWN temps ("81 · 91°C") rather than "profile + delta". Pass the
//                 recipe temp as anchorTemp too so the tag measures deviation FROM
//                 the recipe.
QString format(const QVector<double>& stepTemps, double anchorTemp,
               bool hasOverride, double overrideTemp, bool fahrenheit = false,
               double baselineShiftC = 0.0);

// Invalid, zero and negative entries are ignored, matching profile frame filtering.
QString formatForSteps(const QVariantList& stepTemps, double anchorTemp,
                       bool hasOverride, double overrideTemp, bool fahrenheit = false,
                       double baselineShiftC = 0.0);

} // namespace TemperatureDisplay

// `fahrenheit` is an argument, not read from Settings here, because the QML binding
// engine cannot track property reads inside C++ methods — the Theme wrappers read
// Settings.app.temperatureUnit in JS so bindings re-evaluate on unit toggle.
class TemperatureDisplayBridge : public QObject {
    Q_OBJECT

    // NAMED: the QML name is TemperatureDisplay; the "Bridge" suffix distinguishes the class
    // from the free functions above, which QML cannot call.
    //
    // Engine-constructed, like EmojiAssets: stateless and default-constructible, so there is no
    // instance for main() to publish, and the GHC simulator's second engine gets its own.
    QML_NAMED_ELEMENT(TemperatureDisplay)
    QML_SINGLETON

    Q_PROPERTY(double minBrewC READ minBrewC CONSTANT FINAL)
    Q_PROPERTY(double maxBrewC READ maxBrewC CONSTANT FINAL)
    Q_PROPERTY(double minSteamC READ minSteamC CONSTANT FINAL)
    Q_PROPERTY(double maxSteamC READ maxSteamC CONSTANT FINAL)
    Q_PROPERTY(double minHotWaterC READ minHotWaterC CONSTANT FINAL)
    Q_PROPERTY(double maxHotWaterC READ maxHotWaterC CONSTANT FINAL)

public:
    explicit TemperatureDisplayBridge(QObject* parent = nullptr) : QObject(parent) {}

    double minBrewC() const { return BrewTemperature::kMinC; }
    double maxBrewC() const { return BrewTemperature::kMaxC; }
    double minSteamC() const { return SteamTemperature::kMinC; }
    double maxSteamC() const { return SteamTemperature::kMaxC; }
    double minHotWaterC() const { return HotWaterTemperature::kMinC; }
    double maxHotWaterC() const { return HotWaterTemperature::kMaxC; }

    Q_INVOKABLE double cToDisplay(double celsius, bool fahrenheit) const;
    Q_INVOKABLE double displayToC(double display, bool fahrenheit) const;
    Q_INVOKABLE double cDeltaToDisplay(double deltaCelsius, bool fahrenheit) const;
    Q_INVOKABLE double displayToCDelta(double deltaDisplay, bool fahrenheit) const;
    Q_INVOKABLE QString unitSuffix(bool fahrenheit) const;
    Q_INVOKABLE QString formatForSteps(const QVariantList& stepTemps, double anchorTemp,
        bool hasOverride, double overrideTemp, bool fahrenheit, double baselineShiftC = 0) const;
};
