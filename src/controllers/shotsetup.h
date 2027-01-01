#pragma once

#include "brewbaselinearmer.h"
#include "profilemanager.h"
#include "core/settings.h"
#include "core/settings_brew.h"
#include "core/settings_dye.h"
#include "history/equipmentlogging.h"
#include "history/shothistory_types.h"

// Apply only the requested record. Profile resolution must succeed before any
// shot fields are changed. The queued dose follows the profile's recommendation.
inline bool restoreShotSetup(ProfileManager& profiles, Settings* settings, BrewBaselineArmer& baseline,
                             qint64 shotId, const ShotRecord& shotRecord, qint64 matchedBagId,
                             qint64 equipmentId, bool sameGrinder)
{
    if (shotRecord.summary.id != shotId || shotId <= 0
        || !profiles.loadShotProfile(shotRecord.summary.profileName, shotRecord.profileJson))
        return false;

    if (!settings) return true;
    // Select the bag before writes that update its dial-in.
    if (matchedBagId > 0) {
        settings->dye()->setActiveBagKeepFields(static_cast<int>(matchedBagId));
    } else {
        settings->dye()->setActiveBagId(-1);
        // Already bag-less: setActiveBagId(-1) returns early, and a typed
        // bean would survive. No bag is active, so nothing writes through.
        settings->dye()->setDyeBeanBrand(QString());
        settings->dye()->setDyeBeanType(QString());
        settings->dye()->setDyeRoastDate(QString());
        settings->dye()->setDyeRoastLevel(QString());
        settings->dye()->setDyeBeanBaseId(QString());
        settings->dye()->setDyeBeanBaseData(QString());
    }
    // Legacy shots have no package. Never copy a dial across grinders.
    if (equipmentId > 0)
        settings->dye()->setActiveEquipmentId(equipmentId);
    if (sameGrinder || shotRecord.equipmentId <= 0) {
        settings->dye()->setDyeGrinderSetting(shotRecord.grinderSetting);
        if (shotRecord.rpm > 0)
            settings->dye()->setDyeGrinderRpm(static_cast<int>(shotRecord.rpm));
    } else {
        // One multi-arg call: the grind is free text, and chained .arg()
        // would substitute into a "%n" the user typed.
        const QString where = equipmentId > 0
            ? QStringLiteral("now package %1, a different grinder").arg(equipmentId)
            : QStringLiteral("no longer in inventory, so the equipment was not switched");
        EQUIP_INFO_STDERR("Load", QStringLiteral("shot %1: grind \"%2\" was dialed on package %3, %4 - dial left unchanged")
                              .arg(QString::number(shotId), shotRecord.grinderSetting,
                                   QString::number(shotRecord.equipmentId), where));
    }
    settings->dye()->setDyeBarista(shotRecord.barista);

    const double dose = shotRecord.summary.doseWeight;
    if (dose > 0) {
        QMetaObject::invokeMethod(settings, [settings, dose]() {
            settings->dye()->setDyeBeanWeight(dose);
        }, Qt::QueuedConnection);
    }

    // Clearing a temperature armed by the recipe also needs an upload.
    const bool hadTemperature = settings->brew()->hasTemperatureOverride();
    bool hasOverrides = profiles.armBrewTemperature(shotRecord.temperatureOverride)
        || hadTemperature;

    // A ratio follows dose. Legacy absolute anchors use the actual target.
    if (shotRecord.yieldMode == QLatin1String("ratio")
        && shotRecord.yieldAnchorValue > 0) {
        settings->brew()->setBrewRatioAnchor(shotRecord.yieldAnchorValue);
        hasOverrides = true;
    } else if (shotRecord.targetWeight > 0
        && qAbs(shotRecord.targetWeight
                - profiles.currentProfile().targetWeight()) > 0.1) {
        settings->brew()->setBrewYieldOverride(shotRecord.targetWeight);
        hasOverrides = true;
    } else if (shotRecord.summary.finalWeight > 0 && profiles.currentProfile().targetWeight() <= 0) {
        // Old shots from volume/timer-based profiles were saved with targetWeight=0.
        // Use the actual yield so the user gets a meaningful weight target.
        settings->brew()->setBrewYieldOverride(shotRecord.summary.finalWeight);
        hasOverrides = true;
    } else {
        // The shot had no yield override: clear what the profile load re-armed
        // from the recipe or bean, so the replay brews what it was pulled with.
        settings->brew()->setBrewYieldOverride(0);
    }
    baseline.settle();

    // The profile load uploaded its own values; send what replaced them.
    if (hasOverrides) {
        profiles.uploadCurrentProfile();
    }
    return true;
}
