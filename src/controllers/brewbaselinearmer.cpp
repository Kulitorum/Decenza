#include "brewbaselinearmer.h"

#include "profilemanager.h"
#include "../core/diagnosticlogging.h"
#include "../core/settings.h"
#include "../core/settings_brew.h"
#include "../core/settings_dye.h"

#include <QPointer>

BrewBaselineArmer::BrewBaselineArmer(Settings* settings, ProfileManager* profileManager,
                                     std::function<QVariantMap()> activeRecipe)
    : m_settings(settings)
    , m_profileManager(profileManager)
    , m_activeRecipe(std::move(activeRecipe))
    , m_temperatureDue(settings->dye()->activeRecipeId() <= 0)
    , m_yieldDue(m_temperatureDue)
{
}

void BrewBaselineArmer::reset(bool temperature, bool yield)
{
    const double uploadedTemperatureC = m_profileManager->getGroupTemperature();
    if (temperature) {
        m_settings->brew()->clearTemperatureOverride();
        m_temperatureDue = true;
    }
    if (yield) {
        m_settings->brew()->setBrewYieldOverride(0);
        m_yieldDue = true;
    }
    fill();
    m_profileManager->uploadIfTemperatureChanged(uploadedTemperatureC);
}

void BrewBaselineArmer::profileLoaded()
{
    m_temperatureDue = m_yieldDue = true;
    rowLanded();
}

void BrewBaselineArmer::activate(const QVariantMap& recipe, const QString& bagYieldMode,
                                 double bagYieldValue, const WriteLater& writeLater)
{
    const double uploadedTemperatureC = m_profileManager->getGroupTemperature();
    m_settings->brew()->clearAllBrewOverrides();
    // Activated again before its bag's row landed, there was no bag yield to pass, and
    // on a cleaning profile nothing is armed until a drink profile is loaded.
    const bool applies = m_profileManager->brewOverridesApply();
    m_temperatureDue = !applies;
    m_yieldDue = !applies || !m_settings->dye()->activeBagLoaded();
    if (applies) {
        const QVariantMap design = BrewBaseline::brewDesign(recipe);
        armTemperature(design);
        const double profileTargetG = m_profileManager->profileTargetWeight();
        const BrewBaseline::Yield anchor = BrewBaseline::anchorToRestore(
            BrewBaseline::resolveYield(design, bagYieldMode, bagYieldValue, profileTargetG), profileTargetG);
        if (YieldSpec::isSet(anchor.mode)) {
            writeLater([brew = QPointer<SettingsBrew>(m_settings->brew()), anchor] {
                if (brew) brew->setBrewYieldAnchor(anchor.value, anchor.mode);
            });
        }
    }
    m_profileManager->uploadIfTemperatureChanged(uploadedTemperatureC);
}

void BrewBaselineArmer::fill()
{
    // A cleaning run uses no overrides; loading a drink profile makes the baseline due again.
    if ((!m_temperatureDue && !m_yieldDue) || !m_profileManager->brewOverridesApply())
        return;
    const SettingsDye* dye = m_settings->dye();
    const QVariantMap recipe = m_activeRecipe();
    if (dye->activeRecipeId() > 0 && recipe.isEmpty())
        return;

    const QVariantMap design = BrewBaseline::brewDesign(recipe);
    if (m_temperatureDue && !m_settings->brew()->hasTemperatureOverride())
        armTemperature(design);
    m_temperatureDue = false;
    if (!m_yieldDue)
        return;

    const double profileTargetG = m_profileManager->profileTargetWeight();
    const BrewBaseline::Yield baseline = BrewBaseline::resolveYield(
        design, dye->activeBagYieldMode(), dye->activeBagYieldValue(), profileTargetG);
    if (baseline.source != BrewBaseline::sourceRecipe() && !dye->activeBagLoaded())
        return;
    m_yieldDue = false;

    const BrewBaseline::Yield anchor = BrewBaseline::anchorToRestore(baseline, profileTargetG);
    if (!YieldSpec::isSet(anchor.mode) || m_settings->brew()->hasBrewYieldOverride())
        return;
    m_settings->brew()->setBrewYieldAnchor(anchor.value, anchor.mode);
    DIAG_INFO(PROFILES, "BrewBaselineArmer").noquote()
        << QString("armed the %1's %2 yield %3 on '%4'")
               .arg(anchor.source, anchor.mode, QString::number(anchor.value, 'f', 1),
                    m_profileManager->currentProfile().title());
}

void BrewBaselineArmer::armTemperature(const QVariantMap& design)
{
    const double profileTempC = m_profileManager->currentProfile().espressoTemperature();
    m_profileManager->armBrewTemperature(BrewBaseline::temperatureC(design, profileTempC));
    const double offsetC = design.value(QStringLiteral("tempOffsetC")).toDouble();
    if (profileTempC <= 0 && qAbs(offsetC) > 0.05) {
        DIAG_WARN(RECIPES, "BrewBaselineArmer") << "recipe" << design.value(QStringLiteral("name")).toString()
            << "has temp offset" << offsetC << "but the loaded profile reports no espresso_temperature"
            << "- skipping the temperature override";
    }
}
