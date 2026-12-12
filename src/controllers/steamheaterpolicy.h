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
    // derived value — so {on: true, temperatureC: 0} is a split brain: the UI
    // says warm while the wire says off (the DE1 reads a target of 0 as off).
    // Unreachable today because resolve() is the only construction site; the
    // factories make it unreachable by construction instead of by inspection.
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
// reports heater state, resolves through this class. There must not be a second
// derivation anywhere: `ProfileManager::uploadCurrentProfile()` used to hand-roll
// its own copy that knew only two of the five inputs, so every profile upload
// re-sent steam = 0 for a user with `keepSteamHeaterOn` off — silently undoing
// the heater state a recipe activation had just applied, because the upload it
// triggered was deferred behind `m_uploadInFlight` and landed afterwards. The
// user-visible symptom was "picking a milk recipe does not warm the steam
// heater". Centralising is the fix; keeping it centralised is what stops it
// coming back.
//
// Read the current pitcher directly so activation, wake and profile uploads agree.
class SteamHeaterPolicy : public QObject {
    Q_OBJECT

public:
    explicit SteamHeaterPolicy(Settings* settings, QObject* parent = nullptr);

    SteamTarget resolve() const;

    // Convenience for the call sites that only need the wire value.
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
