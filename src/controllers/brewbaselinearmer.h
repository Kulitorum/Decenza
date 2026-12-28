#pragma once

#include "../core/brewbaseline.h"

#include <QVariantMap>
#include <functional>

class ProfileManager;
class Settings;

// The one place that puts the session's temperature and yield back to the baseline
// (recipe, else bag, else profile: BrewBaseline). Something clears them, the baseline
// becomes due, and it is armed as soon as the recipe and bag rows it reads have landed.
// It only fills what stands empty, so an override made meanwhile wins.
class BrewBaselineArmer {
public:
    using WriteLater = std::function<void(std::function<void()>)>;

    // `activeRecipe` answers with the active recipe's row, empty until it has loaded.
    BrewBaselineArmer(Settings* settings, ProfileManager* profileManager,
                      std::function<QVariantMap()> activeRecipe);

    // Drops the named overrides and arms their baseline. The other one stays as dialed.
    void reset(bool temperature, bool yield);
    // A runtime profile load already dropped what the outgoing profile owned.
    void profileLoaded();
    // A recipe or bag row arrived: arms whatever was waiting for it.
    void rowLanded() { reset(false, false); }
    // reset() of both for a recipe being activated, which is neither the active one nor on its
    // bag's live row yet. The yield goes through `writeLater`, after the recipe's dose,
    // so a ratio never multiplies the outgoing dose.
    void activate(const QVariantMap& recipe, const QString& bagYieldMode, double bagYieldValue,
                  const WriteLater& writeLater);
    // The caller armed its own values (a shot replay): nothing is due.
    void settle() { m_temperatureDue = m_yieldDue = false; }

private:
    void fill();
    void armTemperature(const QVariantMap& design);

    Settings* m_settings;
    ProfileManager* m_profileManager;
    std::function<QVariantMap()> m_activeRecipe;
    // At launch nothing was cleared: overrides persist, and a missing one under a recipe
    // is the user's choice. With no recipe, the bag's yield fills an empty session.
    bool m_temperatureDue;
    bool m_yieldDue;
};
