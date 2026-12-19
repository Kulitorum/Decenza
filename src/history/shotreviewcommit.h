#pragma once

#include "bagjoin.h"
#include "coffeebagstorage.h"
#include "recipestorage.h"
#include "equipmentstorage.h"
#include "core/dbutils.h"
#include "core/diagnosticlogging.h"
#include "core/shotreviewbaseline.h"

#include <QSqlQuery>
#include <cmath>

// The bag keys of the plan's beanKeys: what a carried bean copies to the bag.
inline QStringList shotReviewCarriedBagKeys(const QVariantMap& plan)
{
    QVariantMap shotKeys;
    for (const QString& key : plan.value(QStringLiteral("beanKeys")).toStringList()) shotKeys.insert(key, QVariant());
    return CoffeeBagStorage::bagFieldsFromShotFields(shotKeys).keys();
}

inline bool restoreShotReviewWrites(QSqlDatabase& db, const QVariantMap& plan,
                                    const QVariantMap& originalBag, const QVariantMap& originalRecipe,
                                    const QVariantMap& writtenBag, const QVariantMap& writtenRecipe)
{
    auto transaction = DbWriteTxn::begin(db, "cancel shot review apply");
    if (!transaction.ok()) return false;
    const qint64 bagId = plan.value(QStringLiteral("bagId")).toLongLong();
    const qint64 recipeId = plan.value(QStringLiteral("recipeId")).toLongLong();
    QVariantMap bagFields = plan.value(QStringLiteral("bagPatch")).toMap();
    for (const QString& key : shotReviewCarriedBagKeys(plan)) bagFields.insert(key, QVariant());
    const QVariantMap recipeFields = plan.value(QStringLiteral("recipePatch")).toMap();
    const qint64 equipmentId = plan.value(QStringLiteral("equipmentId")).toLongLong();
    const QVariantMap equipmentFields = plan.value(QStringLiteral("equipmentPatch")).toMap();
    const QVariantMap originalEquipment = plan.value(QStringLiteral("equipmentBefore")).toMap();
    const QVariantMap currentEquipment = equipmentFields.isEmpty() ? QVariantMap()
        : EquipmentStorage::loadPackageStatic(db, equipmentId).toVariantMap();
    const QVariantMap currentBag = bagFields.isEmpty() ? QVariantMap() : CoffeeBagStorage::loadBagStatic(db, bagId).toVariantMap();
    const QVariantMap currentRecipe = recipeFields.isEmpty() ? QVariantMap() : RecipeStorage::loadRecipeStatic(db, recipeId).toVariantMap();
    QVariantMap bagUndo, recipeUndo, equipmentUndo;
    // Restore only our writes. A later edit to another field, or to one of
    // these fields, belongs to that editor and must survive cancellation.
    for (auto it = bagFields.cbegin(); it != bagFields.cend(); ++it)
        if (currentBag.value(it.key()) == writtenBag.value(it.key())
            && writtenBag.value(it.key()) != originalBag.value(it.key()))
            bagUndo.insert(it.key(), originalBag.value(it.key()));
    for (auto it = recipeFields.cbegin(); it != recipeFields.cend(); ++it)
        if (currentRecipe.value(it.key()) == writtenRecipe.value(it.key())) recipeUndo.insert(it.key(), originalRecipe.value(it.key()));
    for (auto it = equipmentFields.cbegin(); it != equipmentFields.cend(); ++it)
        if (currentEquipment.value(it.key()) == it.value()) equipmentUndo.insert(it.key(), originalEquipment.value(it.key()));
    if (!equipmentUndo.isEmpty() && !EquipmentStorage::updatePackageFieldsStatic(db, equipmentId, equipmentUndo)) return false;
    if (!bagUndo.isEmpty() && !CoffeeBagStorage::updateBagFieldsInTransaction(db, bagId, bagUndo)) return false;
    if (!recipeUndo.isEmpty() && !RecipeStorage::updateRecipeFieldsStatic(db, recipeId, recipeUndo)) return false;
    return transaction.commit();
}

// Stage the database half of an approved proposal inside a transaction owned
// by the caller. Every failure requires that transaction to be rolled back;
// the caller must coordinate its commit with the live-state publication.
inline QString stageShotReviewWrites(QSqlDatabase& db, const DbWriteTxn& transaction, qint64 shotId,
                                     const QVariantMap& plan,
                                     const QVariantMap& approvedPatch,
                                     const QVariantMap& expectedBag,
                                     const QVariantMap& expectedRecipe)
{
    if (!transaction.ok() || shotId <= 0 || !plan.value(QStringLiteral("valid")).toBool())
        return QStringLiteral("invalid");
    QSqlQuery latest(db);
    if (!latest.exec(QStringLiteral("SELECT MAX(id) FROM shots")) || !latest.next())
        return QStringLiteral("unavailable");
    const qint64 latestId = latest.value(0).toLongLong();
    latest.finish();
    if (latestId != shotId) return QStringLiteral("staleShot");

    // The confirmation is for a saved correction, so verify the approved
    // fields against the row under the same write lock as the record updates.
    using BagJoin::Field;
    static const QMap<QString, QString> columns = [] {
        QMap<QString, QString> map;
        for (Field f : {Field::BagId, Field::Roaster, Field::Coffee, Field::RoastDate, Field::RoastLevel,
                        Field::BeanBaseId, Field::BeanBaseJson})
            map.insert(QLatin1String(BagJoin::column(f).key), BagJoin::col(f));
        map.insert(QStringLiteral("doseWeight"), QStringLiteral("s.dose_weight"));
        map.insert(QStringLiteral("grinderSetting"), QStringLiteral("s.grinder_setting"));
        map.insert(QStringLiteral("rpm"), QStringLiteral("s.rpm"));
        map.insert(QStringLiteral("equipmentId"), QStringLiteral("s.equipment_id"));
        map.insert(QStringLiteral("barista"), QStringLiteral("s.barista"));
        return map;
    }();
    if (approvedPatch.isEmpty()) return QStringLiteral("invalid");
    QStringList selectedColumns;
    for (auto it = approvedPatch.cbegin(); it != approvedPatch.cend(); ++it) {
        if (!columns.contains(it.key())) return QStringLiteral("invalid");
        selectedColumns.append(columns.value(it.key()));
    }
    QSqlQuery shot(db);
    if (!shot.prepare(QStringLiteral("SELECT %1 FROM shots s %2 WHERE s.id = ?")
                          .arg(selectedColumns.join(QLatin1Char(',')), BagJoin::joins())))
        return QStringLiteral("unavailable");
    shot.addBindValue(shotId);
    if (!shot.exec() || !shot.next()) return QStringLiteral("staleShot");
    int index = 0;
    for (auto it = approvedPatch.cbegin(); it != approvedPatch.cend(); ++it, ++index) {
        const QVariant stored = shot.value(index);
        const bool idField = it.key() == QLatin1String("bagId") || it.key() == QLatin1String("equipmentId");
        const bool numeric = idField || it.key() == QLatin1String("rpm") || it.key() == QLatin1String("doseWeight");
        bool approvedOk = false;
        const double actual = stored.toDouble(), approved = it.value().toDouble(&approvedOk);
        if ((numeric && (!approvedOk || !std::isfinite(actual) || !std::isfinite(approved)))
            || (numeric && !(idField && actual <= 0 && approved <= 0)
             && std::abs(actual - approved) >= 0.005)
            || (!numeric && stored.toString() != it.value().toString()))
            return QStringLiteral("staleShot");
    }
    shot.finish();

    const qint64 bagId = plan.value(QStringLiteral("bagId")).toLongLong();
    const qint64 recipeId = plan.value(QStringLiteral("recipeId")).toLongLong();
    if (approvedPatch.contains(QStringLiteral("bagId"))) {
        const qint64 approvedBagId = approvedPatch.value(QStringLiteral("bagId")).toLongLong();
        if ((bagId > 0 ? bagId : -1) != (approvedBagId > 0 ? approvedBagId : -1))
            return QStringLiteral("invalid");
    }
    const QVariantMap bagPatch = plan.value(QStringLiteral("bagPatch")).toMap();
    const QVariantMap recipePatch = plan.value(QStringLiteral("recipePatch")).toMap();
    const qint64 equipmentId = plan.value(QStringLiteral("equipmentId")).toLongLong();
    const QVariantMap equipmentPatch = plan.value(QStringLiteral("equipmentPatch")).toMap();
    const QMap<QString, QString> bagSource{{QStringLiteral("doseWeightG"), QStringLiteral("doseWeight")}};
    const QMap<QString, QString> recipeSource{{QStringLiteral("bagId"), QStringLiteral("bagId")},
        {QStringLiteral("doseG"), QStringLiteral("doseWeight")},
        {QStringLiteral("grindPinned"), QStringLiteral("grinderSetting")},
        {QStringLiteral("rpmPinned"), QStringLiteral("rpm")}, {QStringLiteral("equipmentId"), QStringLiteral("equipmentId")}};
    const auto followsApproval = [&approvedPatch](const QVariantMap& writes, const QMap<QString, QString>& sources) {
        for (auto it = writes.cbegin(); it != writes.cend(); ++it) {
            const QString source = sources.value(it.key());
            if (source.isEmpty() || !approvedPatch.contains(source) || approvedPatch.value(source) != it.value())
                return false;
        }
        return true;
    };
    const QMap<QString, QString> equipmentSource{{QStringLiteral("lastGrindSetting"), QStringLiteral("grinderSetting")},
        {QStringLiteral("lastRpm"), QStringLiteral("rpm")}};
    if (!followsApproval(bagPatch, bagSource) || !followsApproval(recipePatch, recipeSource)
        || !followsApproval(equipmentPatch, equipmentSource))
        return QStringLiteral("invalid");
    const QStringList carriedKeys = bagId > 0 ? shotReviewCarriedBeanKeys(approvedPatch) : QStringList();
    const bool beanFromShot = plan.value(QStringLiteral("beanFromShot")).toBool();
    if (beanFromShot != !carriedKeys.isEmpty()
        || plan.value(QStringLiteral("beanKeys")).toStringList() != carriedKeys)
        return QStringLiteral("invalid");
    if ((!bagPatch.isEmpty() && bagId <= 0) || (!recipePatch.isEmpty() && recipeId <= 0)
        || (!equipmentPatch.isEmpty() && equipmentId <= 0)
        || (approvedPatch.contains(QStringLiteral("equipmentId")) && equipmentId > 0
            && equipmentId != approvedPatch.value(QStringLiteral("equipmentId")).toLongLong()))
        return QStringLiteral("invalid");
    if (bagId > 0) {
        const CoffeeBag bag = CoffeeBagStorage::loadBagStatic(db, bagId);
        if (!bag.isValid() || bag.toVariantMap() != expectedBag) return QStringLiteral("staleBag");
    }
    if (recipeId > 0) {
        const Recipe recipe = RecipeStorage::loadRecipeStatic(db, recipeId);
        const QVariantMap expected = Recipe::editableSnapshot(expectedRecipe);
        if (!recipe.isValid() || expected.isEmpty() || recipe.editableSnapshot() != expected)
            return QStringLiteral("staleRecipe");
    }
    if (equipmentId > 0) {
        const EquipmentPackage equipment = EquipmentStorage::loadPackageStatic(db, equipmentId);
        if (!equipment.isValid() || equipment.toVariantMap()
            != EquipmentPackage::fromVariantMap(plan.value(QStringLiteral("equipmentBefore")).toMap()).toVariantMap())
            return QStringLiteral("staleEquipment");
        const QVariantMap identity = EquipmentStorage::editableSnapshotStatic(db, equipmentId);
        const QVariantMap expected = plan.value(QStringLiteral("equipmentBefore")).toMap();
        // As strings: the package view omits an empty puckPrepCanonical, and an
        // empty QString never equals an absent QVariant (qvariant.cpp:2514-2521; #2458).
        for (auto field = identity.cbegin(); field != identity.cend(); ++field)
            if (field.value().toString() != expected.value(field.key()).toString())
                return QStringLiteral("staleEquipment");
    }
    if (!equipmentPatch.isEmpty() && !EquipmentStorage::updatePackageFieldsStatic(db, equipmentId, equipmentPatch))
        return QStringLiteral("equipmentWriteFailed");
    if (!bagPatch.isEmpty() && !CoffeeBagStorage::updateBagFieldsInTransaction(db, bagId, bagPatch))
        return QStringLiteral("bagWriteFailed");
    if (beanFromShot) {
        QSqlQuery row(db);
        if (!row.prepare(QStringLiteral("SELECT bean_values_id FROM shots WHERE id = ?")))
            return QStringLiteral("unavailable");
        row.addBindValue(shotId);
        if (!row.exec() || !row.next()) return QStringLiteral("staleShot");
        const qint64 valuesId = row.value(0).toLongLong();
        row.finish();
        if (valuesId <= 0 || !CoffeeBagStorage::carryValuesInTransaction(db, bagId, valuesId,
                                                                         shotReviewCarriedBagKeys(plan)))
            return QStringLiteral("bagWriteFailed");
    }
    if (!recipePatch.isEmpty() && !RecipeStorage::updateRecipeFieldsStatic(db, recipeId, recipePatch))
        return QStringLiteral("recipeWriteFailed");
    return {};
}

// Runs on the storage worker. Both callbacks consult the live owner; publication
// must recheck and apply in the same owner-thread callback.
template<typename StillCurrent, typename PublishIfCurrent>
QString commitShotReviewWrites(QSqlDatabase& db, qint64 shotId, const QVariantMap& plan,
                              const QVariantMap& patch, const QVariantMap& originalBag,
                              const QVariantMap& originalRecipe, StillCurrent stillCurrent,
                              PublishIfCurrent publishIfCurrent)
{
    const QString cancelled = QStringLiteral("The next shot changed. Its settings were kept.");
    const QString failed = QStringLiteral("The changes could not be saved. The next shot was kept.");
    QVariantMap bag, recipe;
    {
        auto transaction = DbWriteTxn::begin(db, "shot review apply");
        if (!transaction.ok()) return failed;
        const QString refused = stageShotReviewWrites(db, transaction, shotId, plan, patch, originalBag, originalRecipe);
        if (!refused.isEmpty()) {
            DIAG_WARN(SHOT, "shotreviewcommit") << "next-shot update refused:" << refused << "shot" << shotId;
            return failed;
        }
        if (!stillCurrent()) return cancelled;
        const qint64 bagId = plan.value(QStringLiteral("bagId")).toLongLong();
        const qint64 recipeId = plan.value(QStringLiteral("recipeId")).toLongLong();
        if (bagId > 0) bag = CoffeeBagStorage::loadBagStatic(db, bagId).toVariantMap();
        if (recipeId > 0) recipe = RecipeStorage::loadRecipeStatic(db, recipeId).toVariantMap();
        if (!transaction.commit()) return failed;
    }
    if (publishIfCurrent(bag, recipe)) return {};
    return restoreShotReviewWrites(db, plan, originalBag, originalRecipe, bag, recipe) ? cancelled
        : QStringLiteral("The next shot changed while saving. Please review the saved changes.");
}
