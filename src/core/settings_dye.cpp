#include "core/diagnosticlogging.h"
#include "settings_dye.h"
#include "settings.h"
#include "../history/bagid.h"
#include "../history/coffeebagstorage.h"
#include "../history/equipmentstorage.h"
#include "grinderaliases.h"
#include "yieldspec.h"
#include "basketaliases.h"

#include <QtMath>
#include <QDebug>
#include <QScopedValueRollback>

#include <utility>

SettingsDye::SettingsDye(QObject* parent)
    : QObject(parent)
{
}

void SettingsDye::setBagStorage(CoffeeBagStorage* storage)
{
    if (m_bagStorage == storage)
        return;
    m_bagStorage = storage;
    if (!m_bagStorage)
        return;

    connect(m_bagStorage, &CoffeeBagStorage::bagReady, this,
            [this](qint64 bagId, const QVariantMap& bag) {
                if (bagId == m_reviewProtectedBagId) return;
                applyBagRow(bagId, bag);
            });
    connect(m_bagStorage, &CoffeeBagStorage::bagUpdateCommitted, this,
            [this](qint64 bagId, const QVariantMap& bag) {
                // Precedes bagUpdateFinished, so a host write is visible here before
                // another client can request a fresh form snapshot.
                ++m_committedBagUpdateRows[bagId];
                if (bagId != activeBagId()) return;
                if (m_pendingSelfWrites == 0) {
                    if (bagId == m_reviewProtectedBagId) applyReviewProtectedBagUpdate(bagId, bag);
                    else applyBagRow(bagId, bag);
                    return;
                }
                // None of our own writes carries a yield, so the row's is current.
                refreshBagYield(bag);
                if (m_pendingSelfWrites == 1 && m_pendingBagFields.isEmpty()) {
                    // Our only write: the edit may have stored something else
                    // (a rename drops a borrowed Bean Base link).
                    applyBagBean(bag);
                }
            });
    connect(m_bagStorage, &CoffeeBagStorage::bagUpdateFinished, this,
            [this](qint64 bagId, bool success) {
                bool rowWasPublished = false;
                auto published = m_committedBagUpdateRows.find(bagId);
                if (published != m_committedBagUpdateRows.end()) {
                    rowWasPublished = true;
                    if (--published.value() <= 0)
                        m_committedBagUpdateRows.erase(published);
                }
                // Write-throughs only target the active bag, so another bag's update
                // must not consume a pending-self-write token.
                if (bagId != activeBagId())
                    return;
                // Our own write-through: the cache already holds those values.
                // (requestUpdateBag always emits, success or fail, so the token is
                // always consumed.)
                if (m_pendingSelfWrites > 0) {
                    m_pendingSelfWrites--;
                    // A refused edit left the bag as it was: show its row again.
                    if (!success) {
                        if (bagId == m_reviewProtectedBagId) {
                            refreshReviewProtectedBag(bagId);
                        } else {
                            flushBagWrites();  // the read must see them
                            m_bagStorage->requestBag(bagId);
                        }
                    }
                    return;
                }
                if (success && !rowWasPublished)
                    m_bagStorage->requestBag(bagId);
            });
    // An edit pulled from Visualizer is never one of our write-throughs, so it
    // consumes no token.
    connect(m_bagStorage, &CoffeeBagStorage::bagPulledFromVisualizer, this,
            [this](qint64 bagId) {
                if (bagId == activeBagId()) {
                    flushBagWrites();  // the read must see them
                    if (bagId == m_reviewProtectedBagId) refreshReviewProtectedBag(bagId);
                    else m_bagStorage->requestBag(bagId);
                }
            });

    if (bagIdIsSet(activeBagId()))
        m_bagStorage->requestBag(activeBagId());
}

QString SettingsDye::dyeEffectiveGrinder() const
{
    const QString model = dyeGrinderModel().trimmed();
    if (!model.isEmpty())
        return (dyeGrinderBrand().trimmed() + QLatin1Char(' ') + model).trimmed();
    const QString name = m_dyeEquipmentName.trimmed();
    if (!name.isEmpty())
        return name;
    return QString();
}

void SettingsDye::applyBagRow(qint64 bagId, const QVariantMap& bag)
{
    if (bagId != activeBagId())
        return;
    if (bag.isEmpty()) {
        DIAG_WARN(APP, "SettingsDye") << "active bag" << bagId << "not found - clearing selection";
        m_keepFieldsOnNextApply = false;
        setActiveBagId(-1);
        return;
    }
    if (m_keepFieldsOnNextApply) {
        m_keepFieldsOnNextApply = false;
        applyBagBean(bag);
        const QString frozen = bag.value("frozenDate").toString();
        const QString defrost = bag.value("defrostDate").toString();
        const QString storageHint = bag.value("storageHint").toString();
        const QString opened = bag.value("openedDate").toString();
        if (frozen != m_activeBagFrozenDate || defrost != m_activeBagDefrostDate
            || storageHint != m_activeBagStorageHint || opened != m_activeBagOpenedDate) {
            m_activeBagFrozenDate = frozen;
            m_activeBagDefrostDate = defrost;
            m_activeBagStorageHint = storageHint;
            m_activeBagOpenedDate = opened;
            emit activeBagChanged();
        }
        refreshBagCaches(bag);
        return;
    }
    applyActiveBag(bag);
}

void SettingsDye::setEquipmentStorage(EquipmentStorage* storage)
{
    if (m_equipmentStorage == storage)
        return;
    m_equipmentStorage = storage;
    if (!m_equipmentStorage)
        return;

    connect(m_equipmentStorage, &EquipmentStorage::packageReady, this,
            [this](qint64 packageId, const QVariantMap& pkg) {
                if (packageId != activeEquipmentId())
                    return;
                applyEquipmentIdentity(pkg);  // empty (not found) clears it
            });
    connect(m_equipmentStorage, &EquipmentStorage::packagesChanged, this,
            [this]() {
                // Includes a copy-on-write that left the active id in place.
                const qint64 id = activeEquipmentId();
                if (id > 0)
                    m_equipmentStorage->requestPackage(id);
            });

    if (activeEquipmentId() > 0)
        m_equipmentStorage->requestPackage(activeEquipmentId());
}

// Display-only: never writes to the bag.
void SettingsDye::applyEquipmentIdentity(const QVariantMap& pkg)
{
    setDyeGrinderBrand(pkg.value("grinderBrand").toString());
    setDyeGrinderModel(pkg.value("grinderModel").toString());
    setDyeGrinderBurrs(pkg.value("grinderBurrs").toString());

    QString name = pkg.value("name").toString().trimmed();
    if (name.isEmpty())
        name = (dyeGrinderBrand().trimmed() + QLatin1Char(' ') + dyeGrinderModel().trimmed()).trimmed();
    if (m_dyeEquipmentName != name) {
        m_dyeEquipmentName = name;
        emit dyeEquipmentNameChanged();
    }

    applyBasketAndPuckPrep(pkg);
}

void SettingsDye::applyBasketAndPuckPrep(const QVariantMap& pkg)
{
    const QString basketBrand = pkg.value("basketBrand").toString();
    const QString basketModel = pkg.value("basketModel").toString();
    if (m_dyeBasketBrand != basketBrand || m_dyeBasketModel != basketModel) {
        m_dyeBasketBrand = basketBrand;
        m_dyeBasketModel = basketModel;
        emit dyeBasketChanged();
    }

    const QString puckCanon = pkg.value("puckPrepCanonical").toString();
    if (m_dyePuckPrepCanonical != puckCanon) {
        m_dyePuckPrepCanonical = puckCanon;
        emit dyePuckPrepChanged();
    }
}

// DYE metadata

QString SettingsDye::dyeBeanBrand() const {
    return m_settings.value("dye/beanBrand", "").toString();
}

void SettingsDye::setDyeBeanBrand(const QString& value) {
    if (dyeBeanBrand() != value) {
        m_settings.setValue("dye/beanBrand", value);
        queueBagWrite(QStringLiteral("roasterName"), value);
        emit dyeBeanBrandChanged();
    }
}

QString SettingsDye::dyeBeanType() const {
    return m_settings.value("dye/beanType", "").toString();
}

void SettingsDye::setDyeBeanType(const QString& value) {
    if (dyeBeanType() != value) {
        m_settings.setValue("dye/beanType", value);
        queueBagWrite(QStringLiteral("coffeeName"), value);
        emit dyeBeanTypeChanged();
    }
}

QString SettingsDye::dyeRoastDate() const {
    return m_settings.value("dye/roastDate", "").toString();
}

void SettingsDye::setDyeRoastDate(const QString& value) {
    if (dyeRoastDate() != value) {
        m_settings.setValue("dye/roastDate", value);
        queueBagWrite(QStringLiteral("roastDate"), value);
        emit dyeRoastDateChanged();
    }
}

QString SettingsDye::dyeRoastLevel() const {
    return m_settings.value("dye/roastLevel", "").toString();
}

void SettingsDye::setDyeRoastLevel(const QString& value) {
    if (dyeRoastLevel() != value) {
        m_settings.setValue("dye/roastLevel", value);
        queueBagWrite(QStringLiteral("roastLevel"), value);
        emit dyeRoastLevelChanged();
    }
}

void SettingsDye::ensureDyeCacheLoaded() const {
    if (!m_dyeCacheInitialized) {
        m_dyeGrinderBrandCache = m_settings.value("dye/grinderBrand", "").toString();
        m_dyeGrinderModelCache = m_settings.value("dye/grinderModel", "").toString();
        m_dyeGrinderBurrsCache = m_settings.value("dye/grinderBurrs", "").toString();
        m_dyeGrinderSettingCache = m_settings.value("dye/grinderSetting", "").toString();
        m_dyeGrinderRpmCache = m_settings.value("dye/grinderRpm", 0).toInt();
        m_dyeBeanWeightCache = m_settings.value("dye/beanWeight", 18.0).toDouble();
        m_dyeDrinkWeightCache = m_settings.value("dye/drinkWeight", 36.0).toDouble();
        m_dyeCacheInitialized = true;
    }
}

QString SettingsDye::dyeGrinderBrand() const {
    ensureDyeCacheLoaded();
    return m_dyeGrinderBrandCache;
}

// Grinder identity is RESOLVED from the active equipment package
// (add-equipment-packages). The QSettings mirror is for cold start before the
// package resolves; there is no bag write-through. To CHANGE identity, go through
// the package (switchToEquipment / equipment action=update).
void SettingsDye::setDyeGrinderBrand(const QString& value) {
    if (dyeGrinderBrand() != value) {
        m_dyeGrinderBrandCache = value;
        m_settings.setValue("dye/grinderBrand", value);
        emit dyeGrinderBrandChanged();
    }
}

QString SettingsDye::dyeGrinderModel() const {
    ensureDyeCacheLoaded();
    return m_dyeGrinderModelCache;
}

void SettingsDye::setDyeGrinderModel(const QString& value) {
    if (dyeGrinderModel() != value) {
        m_dyeGrinderModelCache = value;
        m_settings.setValue("dye/grinderModel", value);
        emit dyeGrinderModelChanged();
    }
}

QString SettingsDye::dyeGrinderBurrs() const {
    ensureDyeCacheLoaded();
    return m_dyeGrinderBurrsCache;
}

void SettingsDye::setDyeGrinderBurrs(const QString& value) {
    if (dyeGrinderBurrs() != value) {
        m_dyeGrinderBurrsCache = value;
        m_settings.setValue("dye/grinderBurrs", value);
        emit dyeGrinderBurrsChanged();
    }
}

QString SettingsDye::dyeGrinderSetting() const {
    ensureDyeCacheLoaded();
    return m_dyeGrinderSettingCache;
}

void SettingsDye::setDyeGrinderSetting(const QString& value) {
    if (dyeGrinderSetting() != value) {
        m_dyeGrinderSettingCache = value;
        m_settings.setValue("dye/grinderSetting", value);
        // Recipes are stamped independently by MainController.
        writeThroughToActivePackage("lastGrindSetting", value);
        emit dyeGrinderSettingChanged();
    }
}

int SettingsDye::dyeGrinderRpm() const {
    ensureDyeCacheLoaded();
    return m_dyeGrinderRpmCache;
}

void SettingsDye::setDyeGrinderRpm(int value) {
    if (dyeGrinderRpm() != value) {
        m_dyeGrinderRpmCache = value;
        m_settings.setValue("dye/grinderRpm", value);
        writeThroughToActivePackage("lastRpm", value > 0 ? QVariant(value) : QVariant());
        emit dyeGrinderRpmChanged();
    }
}

qint64 SettingsDye::activeEquipmentId() const {
    return m_settings.value("dye/activeEquipmentId", -1).toLongLong();
}

void SettingsDye::setActiveEquipmentId(qint64 id) {
    if (activeEquipmentId() == id)
        return;
    m_settings.setValue("dye/activeEquipmentId", id);
    emit activeEquipmentIdChanged();
    if (id > 0 && m_equipmentStorage)
        m_equipmentStorage->requestPackage(id);   // -> packageReady -> applyEquipmentIdentity
    else if (id <= 0)
        applyEquipmentIdentity({});
}

void SettingsDye::switchToEquipment(const QVariantMap& pkg) {
    const qint64 id = pkg.value("id").toLongLong();
    if (id <= 0)
        return;
    setActiveEquipmentId(id);
    setDyeGrinderBrand(pkg.value("grinderBrand").toString());
    setDyeGrinderModel(pkg.value("grinderModel").toString());
    setDyeGrinderBurrs(pkg.value("grinderBurrs").toString());
    setDyeGrinderSetting(pkg.value("lastGrindSetting").toString());
    setDyeGrinderRpm(pkg.value("lastRpm").toInt());
    // Now, rather than waiting for the async packageReady to re-confirm it.
    applyBasketAndPuckPrep(pkg);
    if (m_equipmentStorage)
        m_equipmentStorage->requestTouchLastUsed(id);
}

bool SettingsDye::grinderRpmCapable(const QString& brand, const QString& model) const {
    return EquipmentStorage::deriveRpmCapable(brand, model);
}

bool SettingsDye::grinderIsClickIndexed(const QString& brand, const QString& model) const {
    const GrinderAliases::GrinderEntry* entry = GrinderAliases::findEntry(brand, model);
    return entry && entry->notation == GrinderAliases::SettingNotation::Compound;
}

QStringList SettingsDye::suggestedBurrs(const QString& brand, const QString& model) const {
    return GrinderAliases::suggestedBurrs(brand, model);
}

bool SettingsDye::isBurrSwappable(const QString& brand, const QString& model) const {
    return GrinderAliases::isBurrSwappable(brand, model);
}

QStringList SettingsDye::knownGrinderBrands() const {
    return GrinderAliases::allBrands();
}

QStringList SettingsDye::knownGrinderModels(const QString& brand) const {
    return GrinderAliases::modelsForBrand(brand);
}

QString SettingsDye::stepFromParsed(const GrinderAliases::GrinderEntry& entry,
                                    double linear, const QString& current,
                                    double deltaUnits, int decimals) {
    const double stepped = linear + deltaUnits;
    // Keyed on the registry notation, NOT the current value's written form ("2.5" on a
    // Mignon still skips). A stepless collar's zero is a user-set reference (Niche Zero),
    // so plain-numeric negatives pass through.
    if (stepped < 0.0 && entry.notation == GrinderAliases::SettingNotation::Compound)
        return QString();

    // Gated on the CURRENT value being compound: some Mignon users log "0.5", which must
    // not be re-notated to "0+0.5".
    if (entry.notation == GrinderAliases::SettingNotation::Compound
        && current.contains(QLatin1Char('+')))
        return GrinderAliases::formatGrinderSetting(entry, stepped);

    // The caller's step precision, not formatGrinderSetting's fixed single decimal.
    const int d = qBound(0, decimals, 3);
    QString s = QString::number(stepped, 'f', d);
    if (s.contains(QLatin1Char('.'))) {
        while (s.endsWith(QLatin1Char('0'))) s.chop(1);
        if (s.endsWith(QLatin1Char('.'))) s.chop(1);
    }
    return s;
}

// One call for a whole wheel: one call per row (801 candidates) measured 186 ms over
// 8020 calls across ten opens in the QML profiler, 63% of the picker's open, and the
// cost was the crossings themselves, not the lookup.
QStringList SettingsDye::stepGrinderSettingRange(const QString& brand, const QString& model,
                                                 const QString& current, double stepUnits,
                                                 int fromN, int toN, int decimals) const {
    QStringList out;
    if (toN < fromN)
        return out;
    out.reserve(toN - fromN + 1);

    const GrinderAliases::GrinderEntry* entry = GrinderAliases::findEntry(brand, model);
    const std::optional<double> linear =
        entry ? GrinderAliases::parseGrinderSetting(*entry, current) : std::optional<double>{};
    // Fill rather than return short: the caller indexes by n.
    if (!entry || !linear) {
        for (int n = fromN; n <= toN; ++n)
            out.append(QString());
        return out;
    }

    for (int n = fromN; n <= toN; ++n)
        out.append(stepFromParsed(*entry, *linear, current, n * stepUnits, decimals));
    return out;
}

QStringList SettingsDye::knownBasketBrands() const {
    return BasketAliases::allBrands();
}

QStringList SettingsDye::knownBasketModels(const QString& brand) const {
    return BasketAliases::modelsForBrand(brand);
}

QString SettingsDye::basketModelSummary(const QString& brand, const QString& model) const {
    if (const BasketAliases::BasketEntry* e = BasketAliases::findEntry(brand, model))
        return BasketAliases::summary(*e);
    return QString();
}

double SettingsDye::dyeBeanWeight() const {
    ensureDyeCacheLoaded();
    return m_dyeBeanWeightCache;
}

void SettingsDye::setDyeBeanWeight(double value) {
    if (!qFuzzyCompare(1.0 + dyeBeanWeight(), 1.0 + value)) {
        m_dyeBeanWeightCache = value;
        m_settings.setValue("dye/beanWeight", value);
        writeThroughToBag("doseWeightG", value);
        // The bag dose cache follows the write-through, or a later profile load would
        // overwrite it. The condition MIRRORS
        // writeThroughToBag's: the cache may only claim a dose actually persisted.
        if (!m_applyingBag && m_bagStorage && bagIdIsSet(activeBagId())) {
            m_activeBagDoseG = value > 0 ? value : 0;
            m_activeBagDoseResolved = true;
        }
        emit dyeBeanWeightChanged();
    }
}

double SettingsDye::dyeDrinkWeight() const {
    ensureDyeCacheLoaded();
    return m_dyeDrinkWeightCache;
}

void SettingsDye::setDyeDrinkWeight(double value) {
    if (!qFuzzyCompare(1.0 + dyeDrinkWeight(), 1.0 + value)) {
        m_dyeDrinkWeightCache = value;
        m_settings.setValue("dye/drinkWeight", value);
        // Not the bag's yield spec, so no write-through: that reaches the bag only
        // through Update Bag.
        emit dyeDrinkWeightChanged();
    }
}

double SettingsDye::dyeDrinkTds() const {
    return m_dyeDrinkTds;
}

void SettingsDye::setDyeDrinkTds(double value) {
    if (!qFuzzyCompare(1.0 + m_dyeDrinkTds, 1.0 + value)) {
        m_dyeDrinkTds = value;
        emit dyeDrinkTdsChanged();
    }
}

double SettingsDye::dyeDrinkEy() const {
    return m_dyeDrinkEy;
}

void SettingsDye::setDyeDrinkEy(double value) {
    if (!qFuzzyCompare(1.0 + m_dyeDrinkEy, 1.0 + value)) {
        m_dyeDrinkEy = value;
        emit dyeDrinkEyChanged();
    }
}

QString SettingsDye::dyeShotNotes() const {
    QString notes = m_settings.value("dye/shotNotes", "").toString();
    if (notes.isEmpty()) {
        notes = m_settings.value("dye/espressoNotes", "").toString();
    }
    return notes;
}

void SettingsDye::setDyeShotNotes(const QString& value) {
    if (dyeShotNotes() != value) {
        m_settings.setValue("dye/shotNotes", value);
        // Or the getter's fallback would resurrect the old notes.
        if (value.isEmpty()) {
            m_settings.remove("dye/espressoNotes");
        }
        emit dyeShotNotesChanged();
    }
}

QString SettingsDye::dyeBarista() const {
    return m_settings.value("dye/barista", "").toString();
}

void SettingsDye::setDyeBarista(const QString& value) {
    if (dyeBarista() != value) {
        m_settings.setValue("dye/barista", value);
        emit dyeBaristaChanged();
    }
}

// Bean Base link state

QString SettingsDye::dyeBeanBaseId() const {
    return m_settings.value("dye/beanBaseId", "").toString();
}

void SettingsDye::setDyeBeanBaseId(const QString& value) {
    if (dyeBeanBaseId() != value) {
        m_settings.setValue("dye/beanBaseId", value);
        queueBagWrite(QStringLiteral("beanBaseId"), value);
        emit dyeBeanBaseIdChanged();
    }
}

QString SettingsDye::dyeBeanBaseData() const {
    return m_settings.value("dye/beanBaseData", "").toString();
}

void SettingsDye::setDyeBeanBaseData(const QString& value) {
    if (dyeBeanBaseData() != value) {
        m_settings.setValue("dye/beanBaseData", value);
        queueBagWrite(QStringLiteral("beanBaseData"), value);
        emit dyeBeanBaseDataChanged();
    }
}

// Active bag

int SettingsDye::activeRecipeId() const {
    return m_settings.value("dye/activeRecipeId", -1).toInt();
}

void SettingsDye::setActiveRecipeId(int recipeId) {
    if (activeRecipeId() == recipeId)
        return;
    m_settings.setValue("dye/activeRecipeId", recipeId);
    // Unresolved until whoever read the row calls setActiveRecipe(). "No recipe" needs
    // no row to confirm it.
    m_activeRecipeDoseG = 0;
    m_activeRecipeDoseResolved = recipeId <= 0;
    emit activeRecipeIdChanged();
}

void SettingsDye::setActiveRecipe(int recipeId, double doseG) {
    // Id first: setActiveRecipeId clears the dose on any change.
    setActiveRecipeId(recipeId);
    if (recipeId <= 0)
        return;
    m_activeRecipeDoseG = doseG > 0 ? doseG : 0;
    m_activeRecipeDoseResolved = true;
}

bool SettingsDye::doseLadderResolved() const {
    if (bagIdIsSet(activeBagId()) && !m_activeBagDoseResolved)
        return false;
    if (activeRecipeId() > 0 && !m_activeRecipeDoseResolved)
        return false;
    return true;
}

SettingsDye::DoseOwner SettingsDye::doseOwner() const {
    // A source holding no dose is SKIPPED, not read as zero. Callers that WRITE off this
    // answer must also check doseLadderResolved(): an unresolved rung reads as empty.
    if (activeRecipeId() > 0 && m_activeRecipeDoseG > 0)
        return DoseOwner::Recipe;
    if (bagIdIsSet(activeBagId()) && m_activeBagDoseG > 0)
        return DoseOwner::Bag;
    return DoseOwner::Profile;
}

// Auto-load recipe (recipe-auto-load)

int SettingsDye::autoLoadRecipeId() const {
    return m_settings.value("dye/autoLoadRecipeId", -1).toInt();
}

void SettingsDye::setAutoLoadRecipeId(int recipeId) {
    if (autoLoadRecipeId() == recipeId)
        return;
    m_settings.setValue("dye/autoLoadRecipeId", recipeId);
    emit autoLoadRecipeIdChanged();
}

int SettingsDye::activeBagId() const {
    return m_settings.value("dye/activeBagId", -1).toInt();
}

// Before activeBagIdChanged, so no listener reads the previous bag's dose or yield as
// this one's. A set bag stays unresolved until its row lands, or a profile load in the
// window writes its own dose straight through onto the new bag's stored doseWeightG.
void SettingsDye::clearBagDesign(bool resolved)
{
    m_activeBagYieldValue = 0;
    m_activeBagYieldMode = YieldSpec::modeNone();
    m_activeBagDoseG = 0;
    m_activeBagDoseResolved = resolved;
    m_loadedBagId = -1;
    emit activeBagYieldSpecChanged();
}

bool SettingsDye::activeBagLoaded() const
{
    return !bagIdIsSet(activeBagId()) || m_loadedBagId == activeBagId();
}

bool SettingsDye::holdsBean(const QVariantMap& bag) const
{
    const CoffeeBag other = CoffeeBag::fromVariantMap(bag);
    CoffeeBag current;
    current.kind = other.kind;  // the setup records none
    current.beanBaseId = dyeBeanBaseId();
    current.roasterName = dyeBeanBrand();
    current.coffeeName = dyeBeanType();
    return CoffeeBagStorage::sameBeanMatch(current, other) > 0;
}

void SettingsDye::announceBeanReplaced()
{
    ++m_beanReplacements;
    emit activeBeanReplaced();
}

void SettingsDye::setActiveBagId(int bagId) {
    if (activeBagId() == bagId)
        return;
    m_reviewProtectedBagId = -1;
    m_reviewProtectedBag.clear();
    m_settings.setValue("dye/activeBagId", bagId);
    clearBagDesign(!bagIdIsSet(bagId));
    emit activeBagIdChanged();

    if (!bagIdIsSet(bagId)) {
        // Grinder and dose stay: the physical grinder didn't change.
        applyBagBean({});
        m_activeBagFrozenDate.clear();
        m_activeBagDefrostDate.clear();
        m_activeBagStorageHint.clear();
        m_activeBagOpenedDate.clear();
        emit activeBagChanged();
        announceBeanReplaced();
        return;
    }

    m_keepFieldsOnNextApply = false;

    if (m_bagStorage) {
        flushBagWrites();  // the read must see them
        m_bagStorage->requestBag(bagId);
        m_bagStorage->requestTouchLastUsed(bagId);
    }
}

void SettingsDye::setActiveBagKeepFields(int bagId)
{
    if (activeBagId() == bagId)
        return;
    m_reviewProtectedBagId = -1;
    m_reviewProtectedBag.clear();
    if (!bagIdIsSet(bagId)) {
        // No identity-clearing: the caller is about to set its own values.
        m_settings.setValue("dye/activeBagId", -1);
        m_activeBagFrozenDate.clear();
        m_activeBagDefrostDate.clear();
        m_activeBagStorageHint.clear();
        m_activeBagOpenedDate.clear();
        clearBagDesign(true);
        emit activeBagIdChanged();
        emit activeBagChanged();
        return;
    }
    m_settings.setValue("dye/activeBagId", bagId);
    clearBagDesign(false);
    emit activeBagIdChanged();

    if (m_bagStorage) {
        m_keepFieldsOnNextApply = true;
        flushBagWrites();  // see setActiveBagId
        m_bagStorage->requestBag(bagId);
        m_bagStorage->requestTouchLastUsed(bagId);
    }
}

void SettingsDye::refreshReviewProtectedBag(qint64 bagId)
{
    if (!m_bagStorage || bagId != m_reviewProtectedBagId) return;
    flushBagWrites();
    m_bagStorage->requestBagWithCompletion(bagId, this,
        [this](qint64 id, bool success, const QVariantMap& bag, const QString&) {
            if (success && !bag.isEmpty() && id == m_reviewProtectedBagId && id == activeBagId())
                applyReviewProtectedBagUpdate(id, bag);
        });
}

void SettingsDye::applyReviewProtectedBagUpdate(qint64 bagId, const QVariantMap& bag)
{
    if (bagId != m_reviewProtectedBagId || bagId != activeBagId()) return;
    const QVariantMap previous = m_reviewProtectedBag;
    m_reviewProtectedBag = bag;
    const auto changed = [&previous, &bag](const char* key) {
        return previous.value(QLatin1String(key)) != bag.value(QLatin1String(key));
    };
    const QScopedValueRollback<bool> suppressWrites(m_applyingBag, true);
    applyBagBean(bag);
    refreshBagCaches(bag);
    if (changed("doseWeightG") && m_activeBagDoseG > 0 && doseOwner() != DoseOwner::Recipe)
        setDyeBeanWeight(m_activeBagDoseG);
    m_activeBagFrozenDate = bag.value(QStringLiteral("frozenDate")).toString();
    m_activeBagDefrostDate = bag.value(QStringLiteral("defrostDate")).toString();
    m_activeBagStorageHint = bag.value(QStringLiteral("storageHint")).toString();
    m_activeBagOpenedDate = bag.value(QStringLiteral("openedDate")).toString();
    emit activeBagChanged();
}

bool SettingsDye::applyShotReviewPatch(const QVariantMap& patch, const QVariantMap& committedBag)
{
    if (patch.size() == 1 && patch.contains(QStringLiteral("barista"))) {
        setDyeBarista(patch.value(QStringLiteral("barista")).toString());
        return true;
    }
    const int bagId = patch.contains(QStringLiteral("bagId"))
        ? patch.value(QStringLiteral("bagId")).toInt() : activeBagId();
    if (bagId > 0 && committedBag.value(QStringLiteral("id")).toInt() != bagId)
        return false;
    const QScopedValueRollback<bool> suppressWrites(m_applyingBag, true);
    const bool bagChanged = activeBagId() != (bagId > 0 ? bagId : -1);
    if (bagChanged) m_settings.setValue("dye/activeBagId", bagId > 0 ? bagId : -1);
    m_reviewProtectedBagId = bagId > 0 ? bagId : -1;
    m_reviewProtectedBag = bagId > 0 ? committedBag : QVariantMap();
    m_keepFieldsOnNextApply = false;
    if (bagId > 0) {
        m_activeBagFrozenDate = committedBag.value(QStringLiteral("frozenDate")).toString();
        m_activeBagDefrostDate = committedBag.value(QStringLiteral("defrostDate")).toString();
        m_activeBagStorageHint = committedBag.value(QStringLiteral("storageHint")).toString();
        m_activeBagOpenedDate = committedBag.value(QStringLiteral("openedDate")).toString();
        refreshBagCaches(committedBag);
    } else {
        m_activeBagFrozenDate.clear(); m_activeBagDefrostDate.clear();
        m_activeBagStorageHint.clear(); m_activeBagOpenedDate.clear();
        clearBagDesign(true);
    }
    if (bagId > 0) {
        applyBagBean(committedBag);
    } else {
        // No bag: a typed bean, placed when the next shot is saved.
        if (patch.contains(QStringLiteral("beanBrand"))) setDyeBeanBrand(patch.value(QStringLiteral("beanBrand")).toString());
        if (patch.contains(QStringLiteral("beanType"))) setDyeBeanType(patch.value(QStringLiteral("beanType")).toString());
        if (patch.contains(QStringLiteral("roastDate"))) setDyeRoastDate(patch.value(QStringLiteral("roastDate")).toString());
        if (patch.contains(QStringLiteral("roastLevel"))) setDyeRoastLevel(patch.value(QStringLiteral("roastLevel")).toString());
        if (patch.contains(QStringLiteral("beanBaseId"))) setDyeBeanBaseId(patch.value(QStringLiteral("beanBaseId")).toString());
        if (patch.contains(QStringLiteral("beanBaseJson"))) setDyeBeanBaseData(patch.value(QStringLiteral("beanBaseJson")).toString());
    }
    if (patch.contains(QStringLiteral("doseWeight"))) setDyeBeanWeight(patch.value(QStringLiteral("doseWeight")).toDouble());
    if (patch.contains(QStringLiteral("grinderSetting"))) setDyeGrinderSetting(patch.value(QStringLiteral("grinderSetting")).toString());
    if (patch.contains(QStringLiteral("rpm"))) setDyeGrinderRpm(patch.value(QStringLiteral("rpm")).toInt());
    if (patch.contains(QStringLiteral("equipmentId"))) setActiveEquipmentId(patch.value(QStringLiteral("equipmentId")).toLongLong());
    if (patch.contains(QStringLiteral("barista"))) setDyeBarista(patch.value(QStringLiteral("barista")).toString());
    if (bagChanged) emit activeBagIdChanged();
    emit activeBagChanged();
    return true;
}

void SettingsDye::applyActiveBag(const QVariantMap& bag)
{
    const bool beanReplaced = !activeBagLoaded() && !holdsBean(bag);
    m_applyingBag = true;

    // Including empties: an absent roast date must not show the previous bean's.
    applyBagBean(bag);

    // Caches first: doseOwner() below reads the dose rung.
    refreshBagCaches(bag);
    // Otherwise an external bag edit writes the bag's dose over the recipe's, and since
    // dyeBeanWeightChanged stamps the recipe (m_applyingBag does not suppress that), over
    // its stored doseG too.
    if (m_activeBagDoseG > 0 && doseOwner() != DoseOwner::Recipe)
        setDyeBeanWeight(m_activeBagDoseG);

    m_applyingBag = false;

    const QString frozen = bag.value("frozenDate").toString();
    const QString defrost = bag.value("defrostDate").toString();
    const QString storageHint = bag.value("storageHint").toString();
    const QString opened = bag.value("openedDate").toString();
    if (frozen != m_activeBagFrozenDate || defrost != m_activeBagDefrostDate
        || storageHint != m_activeBagStorageHint || opened != m_activeBagOpenedDate) {
        m_activeBagFrozenDate = frozen;
        m_activeBagDefrostDate = defrost;
        m_activeBagStorageHint = storageHint;
        m_activeBagOpenedDate = opened;
        emit activeBagChanged();
    }
    if (beanReplaced)
        announceBeanReplaced();
}

// Whether or not the row is APPLIED: a keep-fields load or same-bag reload must still
// not leave these describing the previous row.
void SettingsDye::refreshBagCaches(const QVariantMap& bag)
{
    m_loadedBagId = activeBagId();
    refreshBagYield(bag);
    const double dose = bag.value("doseWeightG", 0.0).toDouble();
    m_activeBagDoseG = dose > 0 ? dose : 0;
    m_activeBagDoseResolved = true;
}

void SettingsDye::refreshBagYield(const QVariantMap& bag)
{
    m_activeBagYieldValue = bag.value("yieldValue", 0.0).toDouble();
    m_activeBagYieldMode = YieldSpec::normalizedMode(bag.value("yieldMode").toString());
    if (m_activeBagYieldValue <= 0)
        m_activeBagYieldMode = YieldSpec::modeNone();
    emit activeBagYieldSpecChanged();
}

// `bag` is the active bag's row, or empty when there is none.
void SettingsDye::applyBagBean(const QVariantMap& bag)
{
    struct BeanField { const char* setting; const char* bagKey; void (SettingsDye::*changed)(); };
    static constexpr BeanField kFields[] = {
        {"dye/beanBrand", "roasterName", &SettingsDye::dyeBeanBrandChanged},
        {"dye/beanType", "coffeeName", &SettingsDye::dyeBeanTypeChanged},
        {"dye/roastDate", "roastDate", &SettingsDye::dyeRoastDateChanged},
        {"dye/roastLevel", "roastLevel", &SettingsDye::dyeRoastLevelChanged},
        {"dye/beanBaseId", "beanBaseId", &SettingsDye::dyeBeanBaseIdChanged},
        {"dye/beanBaseData", "beanBaseData", &SettingsDye::dyeBeanBaseDataChanged},
    };
    for (const BeanField& f : kFields) {
        const QString value = bag.value(QLatin1String(f.bagKey)).toString();
        if (m_settings.value(QLatin1String(f.setting), QString()).toString() == value)
            continue;
        m_settings.setValue(QLatin1String(f.setting), value);
        emit (this->*f.changed)();
    }
}

void SettingsDye::writeThroughToBag(const QString& field, const QVariant& value)
{
    if (m_applyingBag)
        return;
    queueBagWrite(field, value);
}

void SettingsDye::queueBagWrite(const QString& field, const QVariant& value)
{
    if (!m_bagStorage)
        return;
    const int bagId = activeBagId();
    if (!bagIdIsSet(bagId))
        return;
    if (!m_pendingBagFields.isEmpty() && bagId != m_pendingBagId)
        flushBagWrites();
    if (m_pendingBagFields.isEmpty()) {
        m_pendingBagId = bagId;
        // Counted now, not at the flush, so an earlier echo of another writer's edit is
        // skipped instead of re-applying the row without these fields.
        m_pendingSelfWrites++;
    }
    m_pendingBagFields.insert(field, value);
    if (!m_bagFlushPosted) {
        m_bagFlushPosted = true;
        QMetaObject::invokeMethod(this, [this] {
            m_bagFlushPosted = false;
            flushBagWrites();
        }, Qt::QueuedConnection);
    }
}

void SettingsDye::flushBagWrites()
{
    if (m_pendingBagFields.isEmpty() || !m_bagStorage)
        return;
    m_bagStorage->requestUpdateBag(m_pendingBagId, std::exchange(m_pendingBagFields, {}));
}

void SettingsDye::writeThroughToActivePackage(const QString& field, const QVariant& value)
{
    if (m_applyingBag || !m_equipmentStorage)
        return;
    const qint64 eqId = activeEquipmentId();
    if (eqId <= 0)
        return;
    m_equipmentStorage->requestUpdatePackage(eqId, {{field, value}});
}
