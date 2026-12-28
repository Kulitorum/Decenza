#include "advisornextshot.h"

#include "advisedvalue.h"
#include "conversationkey.h"
#include "../core/diagnosticlogging.h"
#include "../core/settings.h"
#include "../core/settings_ai.h"
#include "../core/settings_brew.h"
#include "../core/settings_dye.h"
#include "../core/yieldspec.h"
#include "../history/shotcomparison.h"
#include "../machine/machinestate.h"

#include <QJsonArray>
#include <QStringList>

namespace {

const QString kGrind = QStringLiteral("grind");
const QString kRpm = QStringLiteral("rpm");
const QString kDose = QStringLiteral("dose");
const QString kTarget = QStringLiteral("target");

QVariantMap change(const QString& field, const QVariant& before, const QVariant& after)
{
    return {{QStringLiteral("field"), field}, {QStringLiteral("before"), before},
            {QStringLiteral("after"), after}};
}

QVariantMap changeOf(const QVariantList& changes, const QString& field)
{
    for (const QVariant& row : changes) {
        const QVariantMap map = row.toMap();
        if (map.value(QStringLiteral("field")) == field)
            return map;
    }
    return {};
}

// Grams are shown, and so applied, to 0.1 g.
double shownGrams(double grams) { return qRound(grams * 10) / 10.0; }

// Shown the same, so not a change. Narrower than the tolerances adherence is scored with: a 0.25
// grind step is a change to make.
bool same(const QVariant& a, const QVariant& b)
{
    if (a.typeId() != QMetaType::QString)
        return qRound(a.toDouble() * 10) == qRound(b.toDouble() * 10);
    const QString left = a.toString().trimmed();
    const QString right = b.toString().trimmed();
    return left == right
        || (GrinderAliases::looksLikeSetting(left) && GrinderAliases::looksLikeSetting(right)
            && ShotComparison::sameGrinderSetting(left, right, 0.0));
}

BrewSettingsValues valuesOf(const BrewSettingsSnapshot& setup)
{
    return {setup.doseG, setup.grindSetting, setup.grindRpm, setup.yieldMode, setup.yieldValue,
            setup.hasTemperatureOverride ? setup.temperatureC : setup.profileTemperatureC};
}

double targetGrams(const BrewSettingsValues& values, const BrewSettingsSnapshot& setup)
{
    return YieldSpec::resolveGrams(values.yieldMode, values.yieldValue, values.doseG,
                                   setup.profileTargetWeightG);
}

QString setupKey(const Settings& settings, const QString& profileTitle)
{
    const auto* dye = settings.dye();
    // No equipment is -1 here and 0 on a saved shot.
    return ConversationKey::derive(dye->dyeBeanBrand(), dye->dyeBeanType(), profileTitle,
                                   qMax<qint64>(0, dye->activeEquipmentId()));
}

// No recipe is -1 here and on a saved shot, 0 in Advice.
qint64 setupRecipeId(const Settings& settings) { return qMax(0, settings.dye()->activeRecipeId()); }

bool isLoadedSetup(const ProfileManager& profiles, const Settings& settings,
                   const AdvisorNextShot::Advice& about)
{
    return about.recipeId == setupRecipeId(settings)
        && about.conversationKey == setupKey(settings, profiles.currentProfileTitle());
}

bool usesRpm(const Settings& settings)
{
    const auto* dye = settings.dye();
    return dye->grinderRpmCapable(dye->dyeGrinderBrand(), dye->dyeGrinderModel());
}

QString changeText(const QVariantList& changes)
{
    QStringList parts;
    for (const QVariant& row : changes) {
        const QVariantMap map = row.toMap();
        parts << QStringLiteral("%1 %2 -> %3").arg(map.value(QStringLiteral("field")).toString(),
            map.value(QStringLiteral("before")).toString(), map.value(QStringLiteral("after")).toString());
    }
    return parts.join(QStringLiteral(", "));
}

}  // namespace

AdvisorNextShot::AdvisorNextShot(ProfileManager& profiles, Settings& settings,
                                 const MachineState& machine, QObject* parent)
    : QObject(parent), m_profiles(profiles), m_settings(settings), m_machine(machine)
{
    const auto listen = [this](auto* sender, auto... signal) {
        (connect(sender, signal, this, &AdvisorNextShot::scheduleChanged), ...);
    };
    listen(settings.dye(), &SettingsDye::dyeBeanBrandChanged, &SettingsDye::dyeBeanTypeChanged,
           &SettingsDye::dyeBeanWeightChanged, &SettingsDye::dyeGrinderSettingChanged,
           &SettingsDye::dyeGrinderRpmChanged, &SettingsDye::dyeGrinderBrandChanged,
           &SettingsDye::dyeGrinderModelChanged, &SettingsDye::activeBagIdChanged,
           &SettingsDye::activeRecipeIdChanged, &SettingsDye::activeEquipmentIdChanged,
           &SettingsDye::activeBagYieldSpecChanged);
    listen(settings.brew(), &SettingsBrew::brewOverridesChanged, &SettingsBrew::temperatureOverrideChanged,
           &SettingsBrew::lastUsedRatioChanged);
    listen(settings.ai(), &SettingsAI::nextShotReminderChanged);
    listen(&profiles, &ProfileManager::currentProfileChanged, &ProfileManager::targetWeightChanged);
    listen(&machine, &MachineState::phaseChanged);
    // The shot the update was for: the grinder now stands where the update put it.
    connect(&machine, &MachineState::espressoCycleStarted, this, [this] { m_undo.reset(); });
}

// Activating a recipe changes most of the setup, one signal at a time.
void AdvisorNextShot::scheduleChanged()
{
    if (m_changedScheduled)
        return;
    m_changedScheduled = true;
    QMetaObject::invokeMethod(this, [this] {
        m_changedScheduled = false;
        emit changed();
    }, Qt::QueuedConnection);
}

QJsonObject AdvisorNextShot::setupFor(const ProfileManager& profiles, const Settings& settings,
                                      const Advice& about)
{
    if (!isLoadedSetup(profiles, settings, about))
        return {};
    const BrewSettingsSnapshot setup = profiles.brewSettingsSnapshot();
    QJsonObject values;
    if (!setup.grindSetting.isEmpty())
        values[QStringLiteral("grinderSetting")] = setup.grindSetting;
    if (setup.grindRpm > 0 && usesRpm(settings))
        values[QStringLiteral("rpm")] = setup.grindRpm;
    if (setup.doseG > 0)
        values[QStringLiteral("doseG")] = shownGrams(setup.doseG);
    if (const double target = targetGrams(valuesOf(setup), setup); target > 0)
        values[QStringLiteral("targetWeightG")] = shownGrams(target);
    return values;
}

AdvisorNextShot::Plan AdvisorNextShot::plan(const QJsonObject& advice) const
{
    using AdvisedValue::Kind;
    Plan plan;
    plan.setup = m_profiles.brewSettingsSnapshot();
    const BrewSettingsValues now = valuesOf(plan.setup);
    BrewSettingsValues next = now;
    const auto accept = [this, &next](auto&& set) {
        BrewSettingsValues candidate = next;
        set(candidate);
        if (m_profiles.brewSettingsError(candidate).isEmpty())
            next = candidate;
    };
    const auto alreadySet = [&plan](const QString& field, const QVariant& value, const QVariant& advised) {
        const bool set = same(value, advised);
        if (set)
            plan.alreadySet.append(change(field, {}, value));
        return set;
    };

    QString grind;
    if (AdvisedValue::grind(advice, grind) == Kind::Usable && !alreadySet(kGrind, now.grindSetting, grind))
        accept([&](BrewSettingsValues& v) { v.grindSetting = grind; });

    double number = 0.0;
    if (AdvisedValue::number(advice, "rpm", number) == Kind::Usable && usesRpm(m_settings)
        && !alreadySet(kRpm, now.grindRpm, qRound(number)))
        accept([&](BrewSettingsValues& v) { v.grindRpm = qRound(number); });

    if (AdvisedValue::number(advice, "doseG", number) == Kind::Usable && !alreadySet(kDose, now.doseG, number))
        accept([&](BrewSettingsValues& v) { v.doseG = shownGrams(number); });

    const double targetNow = targetGrams(now, plan.setup);
    // Set even when it equals the current target if the dose moves: a ratio alone would move it.
    if (AdvisedValue::number(advice, "targetWeightG", number) == Kind::Usable
        && !(next.doseG == now.doseG && alreadySet(kTarget, targetNow, number))) {
        accept([&](BrewSettingsValues& v) {
            const bool ratio = v.yieldMode == YieldSpec::modeRatio();
            v.yieldMode = ratio ? YieldSpec::modeRatio() : YieldSpec::modeAbsolute();
            v.yieldValue = ratio ? shownGrams(number) / v.doseG : shownGrams(number);
        });
    }

    const auto list = [&plan](const QString& field, const QVariant& before, const QVariant& after) {
        if (!same(before, after))
            plan.changes.append(change(field, before, after));
    };
    list(kGrind, now.grindSetting, next.grindSetting);
    list(kRpm, now.grindRpm, next.grindRpm);
    list(kDose, now.doseG, next.doseG);
    list(kTarget, targetNow, targetGrams(next, plan.setup));
    plan.values = next;
    plan.id = plan.setup.revision + changeText(plan.changes);
    return plan;
}

QVariantMap AdvisorNextShot::offer(const Advice& advice) const
{
    if ((advice.values.isEmpty() && !m_undo) || !isLoadedSetup(m_profiles, m_settings, advice))
        return {};
    const Plan next = plan(advice.values);
    const bool canUndo = m_undo && m_undo->revision == next.setup.revision;
    const QVariantList alreadySet = next.changes.isEmpty() && !canUndo ? next.alreadySet : QVariantList();
    if (next.changes.isEmpty() && !canUndo && alreadySet.isEmpty())
        return {};
    return {{QStringLiteral("changes"), next.changes}, {QStringLiteral("alreadySet"), alreadySet},
            {QStringLiteral("offerId"), next.id},
            {QStringLiteral("canUndo"), canUndo},
            {QStringLiteral("available"), !m_machine.isOperating()}};
}

bool AdvisorNextShot::update(const Advice& advice, const QString& offerId)
{
    if (m_machine.isOperating() || !isLoadedSetup(m_profiles, m_settings, advice))
        return false;
    const Plan next = plan(advice.values);
    if (next.changes.isEmpty() || next.id != offerId)
        return false;

    // Read before applying, while the values it lists are still the setup's.
    const QVariantList waiting = reminder();
    const QJsonObject reminderBefore = m_settings.ai()->nextShotReminder();
    if (m_profiles.applyBrewSettings(next.setup.revision, next.values).status != BrewSettingsApplyStatus::Applied)
        return false;
    DIAG_INFO(AI, "AdvisorNextShot") << "next shot updated from advice:" << changeText(next.changes);
    if (m_settings.ai()->remindNextShotChanges())
        remember(waiting, next.changes);
    m_undo = Undo{valuesOf(next.setup), m_profiles.brewSettingsSnapshot().revision, reminderBefore,
                  m_settings.ai()->nextShotReminder()};
    return true;
}

bool AdvisorNextShot::undo()
{
    if (!m_undo || m_machine.isOperating())
        return false;
    const Undo last = *m_undo;
    if (m_profiles.applyBrewSettings(last.revision, last.values).status != BrewSettingsApplyStatus::Applied)
        return false;
    DIAG_INFO(AI, "AdvisorNextShot") << "next shot update undone";
    m_undo.reset();
    // An acknowledged or discarded reminder stays gone.
    if (m_settings.ai()->nextShotReminder() == last.reminderAfter)
        m_settings.ai()->setNextShotReminder(last.reminderBefore);
    return true;
}

// `waiting` keeps its old values: the grinder still stands where it did before the first update.
void AdvisorNextShot::remember(const QVariantList& waiting, const QVariantList& changes)
{
    QVariantList rows;
    for (const QString& field : {kGrind, kRpm, kDose}) {
        const QVariantMap first = changeOf(waiting, field);
        const QVariantMap latest = changeOf(changes, field);
        const QVariant before = (first.isEmpty() ? latest : first).value(QStringLiteral("before"));
        const QVariant after = (latest.isEmpty() ? first : latest).value(QStringLiteral("after"));
        if (!same(before, after))
            rows.append(change(field, before, after));
    }
    if (rows.isEmpty() && waiting.isEmpty())
        return;  // nothing by hand; a saved reminder may be waiting for another setup
    m_settings.ai()->setNextShotReminder(rows.isEmpty() ? QJsonObject() : QJsonObject{
        {QStringLiteral("setup"), setupKey(m_settings, {})},
        {QStringLiteral("recipeId"), setupRecipeId(m_settings)},
        {QStringLiteral("changes"), QJsonArray::fromVariantList(rows)}});
}

QVariantList AdvisorNextShot::reminder() const
{
    const QJsonObject saved = m_settings.ai()->nextShotReminder();
    if (saved.isEmpty() || saved.value(QStringLiteral("setup")).toString() != setupKey(m_settings, {})
        || saved.value(QStringLiteral("recipeId")).toInteger() != setupRecipeId(m_settings))
        return {};
    const auto* dye = m_settings.dye();
    const QVariantMap loaded{{kGrind, dye->dyeGrinderSetting()}, {kRpm, dye->dyeGrinderRpm()},
                             {kDose, dye->dyeBeanWeight()}};
    QVariantList rows = saved.value(QStringLiteral("changes")).toArray().toVariantList();
    rows.removeIf([&loaded](const QVariant& row) {
        const QVariantMap map = row.toMap();
        return !same(map.value(QStringLiteral("after")),
                     loaded.value(map.value(QStringLiteral("field")).toString()));
    });
    return rows;
}

void AdvisorNextShot::acknowledge()
{
    if (m_settings.ai()->nextShotReminder().isEmpty())
        return;
    DIAG_INFO(AI, "AdvisorNextShot") << "next shot reminder acknowledged";
    m_settings.ai()->setNextShotReminder({});
}
