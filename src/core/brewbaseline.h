#pragma once

#include "yieldspec.h"
#include "../profile/temperatureranges.h"

#include <QString>
#include <QVariantMap>
#include <QtGlobal>

#include <algorithm>

// The brew baseline Brew Settings measures overrides against: the active recipe,
// else the active bag, else the profile. One definition for MainController (and
// through it Brew Settings) and the MCP tools. Header-only so the MCP tool tests
// can use it without linking MainController.
namespace BrewBaseline {

inline QString sourceRecipe()  { return QStringLiteral("recipe"); }
inline QString sourceBag()     { return QStringLiteral("bag"); }
inline QString sourceProfile() { return QStringLiteral("profile"); }

struct Yield {
    double value = 0.0;
    QString mode = YieldSpec::modeNone();
    QString source;  // sourceRecipe() | sourceBag() | sourceProfile()

    // A recipe or bag designs this yield (the profile rung is not an anchor).
    bool isStoreAnchor() const { return source == sourceRecipe() || source == sourceBag(); }
};

// What the active recipe designs for the loaded profile. One that names no
// profile (hot water only) designs nothing: a yield or offset left in its row
// was meant for a profile it no longer uses.
inline QVariantMap brewDesign(const QVariantMap& activeRecipe)
{
    return activeRecipe.value(QStringLiteral("profileTitle")).toString().trimmed().isEmpty()
        ? QVariantMap() : activeRecipe;
}

// Value and mode come from ONE rung: pairing a recipe's "ratio" with a bag's
// 40 g would target 40 x the dose.
inline Yield resolveYield(const QVariantMap& design, const QString& bagMode,
                          double bagValue, double profileTargetG)
{
    if (!design.isEmpty()) {
        const QString mode = YieldSpec::normalizedMode(
            design.value(QStringLiteral("yieldMode")).toString());
        const double value = design.value(QStringLiteral("yieldValue")).toDouble();
        if (YieldSpec::isSet(mode) && value > 0.0)
            return {value, mode, sourceRecipe()};
    }
    if (YieldSpec::isSet(bagMode) && bagValue > 0.0)
        return {bagValue, bagMode, sourceBag()};
    return {profileTargetG, YieldSpec::modeAbsolute(), sourceProfile()};
}

// The recipe stores a signed offset against its profile's temperature, so their sum is
// first known, and limited, here.
inline double temperatureC(const QVariantMap& design, double profileTempC)
{
    const double offset = design.value(QStringLiteral("tempOffsetC")).toDouble();
    if (qAbs(offset) > 0.05 && profileTempC > 0)
        return std::clamp(profileTempC + offset, BrewTemperature::kMinC, BrewTemperature::kMaxC);
    return profileTempC;
}

// Whether brewing to {value, mode} departs from the baseline. Different modes always
// do: a ratio follows the dose even where the grams coincide. Ratios convert through
// the dose, so the tolerance is the one 0.1 g rule.
inline bool yieldDeparts(double value, const QString& mode, const Yield& baseline, double doseG)
{
    if (mode != baseline.mode)
        return true;
    const double delta = qAbs(value - baseline.value);
    if (mode != YieldSpec::modeRatio())
        return delta > 0.1;
    return doseG > 0 ? delta * doseG > 0.1 : delta > 0.005;
}

// Where Update Recipe / Update Bag writes: the store `shown` came from. When the
// profile answers, the bag if one is active, else an active (bean-less) recipe.
inline QString persistTarget(const Yield& shown, bool recipeActive, bool bagActive)
{
    if (shown.isStoreAnchor())
        return shown.source;
    if (bagActive)
        return sourceBag();
    return recipeActive ? sourceRecipe() : QString();
}

// The anchor BrewBaselineArmer arms: whatever the recipe or bag
// designs, except a recipe's gram yield equal to the profile's own target,
// which is not an override (the activation rule).
inline Yield anchorToRestore(const Yield& baseline, double profileTargetG)
{
    if (!baseline.isStoreAnchor())
        return {};
    if (baseline.source == sourceRecipe() && baseline.mode == YieldSpec::modeAbsolute()
        && qAbs(baseline.value - profileTargetG) <= 0.1)
        return {};
    return baseline;
}

}  // namespace BrewBaseline
