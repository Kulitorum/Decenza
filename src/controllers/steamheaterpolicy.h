#pragma once

#include <QJsonObject>
#include <QObject>
#include <QVariantMap>

class Settings;

// The commanded steam-heater state: whether the heater should be warm, and the
// temperature it is aiming for. `commandedTemperatureC()` is what goes on the
// wire — the DE1 reads a TargetSteamTemp of 0 as "heater off".
struct SteamTarget {
    // Build through these, not by aggregate init. `on` and `temperatureC` are
    // read INDEPENDENTLY — steamHeaterOn reads the flag, the send paths read the
    // derived value — so {on: true, temperatureC: 0} would show warm while the
    // wire says off. The factories make that state unconstructible.
    static SteamTarget off() { return {}; }
    static SteamTarget heating(double tempC) {
        return tempC > 0.0 ? SteamTarget{true, tempC} : SteamTarget{};
    }

    bool on = false;
    double temperatureC = 0.0;

    double commandedTemperatureC() const { return on ? temperatureC : 0.0; }
};

// THE single derivation of the steam-heater target.
//
// Every path that writes ShotSettings to the machine, and every path that
// reports heater state, resolves through this class. A second derivation that
// misses an input re-sends steam = 0 on a deferred profile upload and undoes the
// heater state a recipe activation just applied.
//
// Read the current pitcher directly so activation, wake and profile uploads agree.
class SteamHeaterPolicy : public QObject {
    Q_OBJECT

public:
    explicit SteamHeaterPolicy(Settings* settings, QObject* parent = nullptr);

    SteamTarget resolve() const;

    double commandedTemperatureC() const { return resolve().commandedTemperatureC(); }

    // An empty recipe means manual selection, distinct from a recipe
    // without a pitcher. Only the latter can select Heater off.
    static QJsonObject recipeSteam(const QVariantMap& recipe);
    bool recipeRequiresHeaterOff(const QVariantMap& recipe) const;
    void setActiveRecipe(const QVariantMap& recipe);
    bool espressoStarted();
    void resetShotDelay();

    // EVENT permission — an explicit steam action is under way: the user tapped
    // Steam or pressed the GHC steam lever.
    // It is transient, revoked on the return to Idle and never restored by a
    // settings re-send, which is what separates it from the two STATE sources
    // (`keepWarmWhenIdle`, `letRecipeDecide`) that a re-send re-derives.
    //
    // It outranks both vetoes on purpose. A GHC press puts the DE1 into Steam
    // in firmware and the app cannot refuse it, so resolving "off" there would
    // make every readout a lie about a boiler that is actively heating.
    void setEventPermission(bool granted);
    bool eventPermission() const { return m_eventPermission; }

signals:
    // The resolved target may have changed. Settings-driven inputs announce
    // themselves; this covers steam sessions and delayed recipes.
    void resolvedChanged();

private:
    Settings* m_settings = nullptr;
    qint64 m_delayedRecipeId = 0;
    bool m_waitingForShot = false;
    bool m_eventPermission = false;
};
