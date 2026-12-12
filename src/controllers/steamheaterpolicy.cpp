#include "steamheaterpolicy.h"

#include "../core/settings.h"
#include "../core/settings_brew.h"

#include <QJsonDocument>
#include <QJsonObject>

SteamHeaterPolicy::SteamHeaterPolicy(Settings* settings, QObject* parent)
    : QObject(parent)
    , m_settings(settings)
{
}

QJsonObject SteamHeaterPolicy::recipeSteam(const QVariantMap& recipe)
{
    return QJsonDocument::fromJson(recipe.value("steamJson").toString().toUtf8()).object();
}

static bool hasPitcher(const QVariantMap& recipe, const QJsonObject& steam)
{
    return !steam.value("heaterOff").toBool()
        && !steam.value("pitcherName").toString().trimmed().isEmpty()
        && !recipe.value("profileTitle").toString().trimmed().isEmpty();
}

bool SteamHeaterPolicy::recipeRequiresHeaterOff(const QVariantMap& recipe) const
{
    if (recipe.isEmpty())
        return false;
    const auto steam = recipeSteam(recipe);
    return steam.value("heaterOff").toBool()
        || (m_settings->brew()->letRecipeDecide() && !hasPitcher(recipe, steam));
}

void SteamHeaterPolicy::setActiveRecipe(const QVariantMap& recipe)
{
    const auto steam = recipeSteam(recipe);
    const bool delay = steam.value("waitForShot").toBool() && hasPitcher(recipe, steam);
    const qint64 id = delay ? recipe.value("id").toLongLong() : 0;
    // An unrelated edit or dose stamp must not cool a pitcher between drinks.
    if (id == m_delayedRecipeId)
        return;
    m_delayedRecipeId = id;
    resetShotDelay();
}

void SteamHeaterPolicy::resetShotDelay()
{
    const bool waiting = m_delayedRecipeId > 0;
    if (waiting == m_waitingForShot)
        return;
    m_waitingForShot = waiting;
    emit resolvedChanged();
}

bool SteamHeaterPolicy::espressoStarted()
{
    if (!m_waitingForShot)
        return false;
    m_waitingForShot = false;
    emit resolvedChanged();
    return true;
}

void SteamHeaterPolicy::setEventPermission(bool granted)
{
    if (m_eventPermission == granted)
        return;
    m_eventPermission = granted;
    emit resolvedChanged();
}

SteamTarget SteamHeaterPolicy::resolve() const
{
    if (!m_settings)
        return SteamTarget::off();

    auto* brew = m_settings->brew();
    if (!brew)
        return SteamTarget::off();

    const QVariantMap pitcher = brew->getSteamPitcherPreset(brew->selectedSteamPitcher());
    const bool heaterOffPitcher = SettingsBrew::isHeaterOffPitcher(pitcher);

    // Event permission short-circuits every veto — see setEventPermission().
    if (!eventPermission()) {
        // Recipe activation selects the pitcher. Its heat persists across
        // shots and steam sessions, even after the recipe is deselected.
        if (pitcher.isEmpty() || heaterOffPitcher || brew->steamDisabled())
            return SteamTarget::off();
        if (brew->letRecipeDecide() ? m_waitingForShot : !brew->keepWarmWhenIdle())
            return SteamTarget::off();
    }

    // The effective pitcher's own temperature when it carries one, else the
    // global. A pitcher preset is the steam spec, so a recipe or a pill that
    // selects one must heat to ITS temperature, not the last global value.
    //
    // The built-in "Heater off" entry deliberately carries no values, so steaming
    // with it selected falls through to the live settings — which hold the last
    // real pitcher's duration, flow and temperature. That is the pre-existing
    // behaviour, kept on purpose: a GHC press cannot be refused, and inventing
    // parameters for it would be worse than reusing the ones the user last used.
    const double pitcherTemp = heaterOffPitcher
        ? 0.0
        : pitcher.value(QStringLiteral("temperature")).toDouble();
    return SteamTarget::heating(pitcherTemp > 0.0 ? pitcherTemp : brew->steamTemperature());
}
