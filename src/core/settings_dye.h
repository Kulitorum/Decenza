#pragma once

#include <QObject>
#include <QHash>
#include "appsettings.h"
#include <QString>
#include <QStringList>
#include <QVariantMap>

class CoffeeBagStorage;
class EquipmentStorage;
// Forward-declared to keep settings.h's include footprint small.
namespace GrinderAliases { struct GrinderEntry; }

// DYE (Describe Your Espresso) metadata.
//
// There is deliberately no enjoyment field here, and none may be added. A rating
// belongs to one shot and only comes from a person, so it is written to that shot's
// row when the person supplies it. A sticky "default shot rating" pre-rated every
// fresh shot, so the taste intake never appeared (PR Kulitorum/Decenza#1561).
//
// dyeShotNotes and dyeDrinkTds/dyeDrinkEy are snapshotted onto the next shot too,
// tolerated only because a person types them for the shot they are about to pull. If
// anything ever feeds them automatically, they become this bug.
//
// dyeDrinkWeight already fails that test: MainController's save callback writes it
// after every shot, which once made Visualizer report the PREVIOUS shot's yield. So
// ShotMetadata carries no drink weight, and nothing on a save path may read it.
//
// Selecting a bag copies its bean identity and dose/yield defaults into the dye/*
// cache; bean-identity and dose setters write back to the bag row on a background
// thread. Grinder identity and the grind dial belong to the equipment package
// (bean-bag-inventory).
class SettingsDye : public QObject {
    Q_OBJECT

public:
    // The dose ladder, recipe → bag → profile (dose-source-precedence). Resolved HERE
    // rather than from signal arrival order, which let a profile load or a bag apply
    // silently overwrite a dose that outranked it.
    enum class DoseOwner { Recipe, Bag, Profile };
    Q_ENUM(DoseOwner)

private:
    Q_PROPERTY(QString dyeBeanBrand READ dyeBeanBrand WRITE setDyeBeanBrand NOTIFY dyeBeanBrandChanged FINAL)
    Q_PROPERTY(QString dyeBeanType READ dyeBeanType WRITE setDyeBeanType NOTIFY dyeBeanTypeChanged FINAL)
    Q_PROPERTY(QString dyeRoastDate READ dyeRoastDate WRITE setDyeRoastDate NOTIFY dyeRoastDateChanged FINAL)
    Q_PROPERTY(QString dyeRoastLevel READ dyeRoastLevel WRITE setDyeRoastLevel NOTIFY dyeRoastLevelChanged FINAL)
    Q_PROPERTY(QString dyeGrinderBrand READ dyeGrinderBrand WRITE setDyeGrinderBrand NOTIFY dyeGrinderBrandChanged FINAL)
    Q_PROPERTY(QString dyeGrinderModel READ dyeGrinderModel WRITE setDyeGrinderModel NOTIFY dyeGrinderModelChanged FINAL)
    Q_PROPERTY(QString dyeGrinderBurrs READ dyeGrinderBurrs WRITE setDyeGrinderBurrs NOTIFY dyeGrinderBurrsChanged FINAL)
    // Defaults to "{brand} {model}". The UI shows this, not the raw grinder identity.
    Q_PROPERTY(QString dyeEquipmentName READ dyeEquipmentName NOTIFY dyeEquipmentNameChanged FINAL)
    // Part of the package identity, not a per-shot dial (add-basket-equipment).
    Q_PROPERTY(QString dyeBasketBrand READ dyeBasketBrand NOTIFY dyeBasketChanged FINAL)
    Q_PROPERTY(QString dyeBasketModel READ dyeBasketModel NOTIFY dyeBasketChanged FINAL)
    // e.g. "shaker,wdt"; empty = none (add-puckprep-equipment).
    Q_PROPERTY(QString dyePuckPrepCanonical READ dyePuckPrepCanonical NOTIFY dyePuckPrepChanged FINAL)
    Q_PROPERTY(QString dyeGrinderSetting READ dyeGrinderSetting WRITE setDyeGrinderSetting NOTIFY dyeGrinderSettingChanged FINAL)
    // 0 = unset (add-equipment-packages).
    Q_PROPERTY(int dyeGrinderRpm READ dyeGrinderRpm WRITE setDyeGrinderRpm NOTIFY dyeGrinderRpmChanged FINAL)
    Q_PROPERTY(qint64 activeEquipmentId READ activeEquipmentId WRITE setActiveEquipmentId NOTIFY activeEquipmentIdChanged FINAL)
    Q_PROPERTY(double dyeBeanWeight READ dyeBeanWeight WRITE setDyeBeanWeight NOTIFY dyeBeanWeightChanged FINAL)
    Q_PROPERTY(double dyeDrinkWeight READ dyeDrinkWeight WRITE setDyeDrinkWeight NOTIFY dyeDrinkWeightChanged FINAL)
    Q_PROPERTY(double dyeDrinkTds READ dyeDrinkTds WRITE setDyeDrinkTds NOTIFY dyeDrinkTdsChanged FINAL)
    Q_PROPERTY(double dyeDrinkEy READ dyeDrinkEy WRITE setDyeDrinkEy NOTIFY dyeDrinkEyChanged FINAL)
    Q_PROPERTY(QString dyeShotNotes READ dyeShotNotes WRITE setDyeShotNotes NOTIFY dyeShotNotesChanged FINAL)
    Q_PROPERTY(QString dyeBarista READ dyeBarista WRITE setDyeBarista NOTIFY dyeBaristaChanged FINAL)

    // Bean Base link. Empty id = unlinked. The data is one compact-JSON blob, NOT split
    // into per-attribute properties, because every consumer reads it as a unit.
    Q_PROPERTY(QString dyeBeanBaseId READ dyeBeanBaseId WRITE setDyeBeanBaseId NOTIFY dyeBeanBaseIdChanged FINAL)
    Q_PROPERTY(QString dyeBeanBaseData READ dyeBeanBaseData WRITE setDyeBeanBaseData NOTIFY dyeBeanBaseDataChanged FINAL)

    // -1 = no bag.
    Q_PROPERTY(int activeBagId READ activeBagId WRITE setActiveBagId NOTIFY activeBagIdChanged FINAL)
    // -1 = none (add-recipes). Only the id lives here: activation and stamping are
    // MainController's, since the recipe layer sits above the settings façade (unlike
    // bags, whose fields ARE dye state).
    Q_PROPERTY(int activeRecipeId READ activeRecipeId WRITE setActiveRecipeId NOTIFY activeRecipeIdChanged FINAL)
    // -1 = none (recipe-auto-load). Mutually exclusive with
    // SettingsApp::autoLoadProfileFilename; the cross-clear is wired in Settings.
    // Shares SettingsApp::autoLoadRevertMinutes.
    Q_PROPERTY(int autoLoadRecipeId READ autoLoadRecipeId WRITE setAutoLoadRecipeId NOTIFY autoLoadRecipeIdChanged FINAL)
    // Edited via CoffeeBagStorage (bean-freshness-followup).
    Q_PROPERTY(QString activeBagFrozenDate READ activeBagFrozenDate NOTIFY activeBagChanged FINAL)
    Q_PROPERTY(QString activeBagDefrostDate READ activeBagDefrostDate NOTIFY activeBagChanged FINAL)
    Q_PROPERTY(QString activeBagStorageHint READ activeBagStorageHint NOTIFY activeBagChanged FINAL)
    Q_PROPERTY(QString activeBagOpenedDate READ activeBagOpenedDate NOTIFY activeBagChanged FINAL)
    // MUST be properties: Brew Settings gates Update Bag and Clear on them, and a plain
    // getter reads as `undefined` in QML (add-yield-ratio-anchor).
    Q_PROPERTY(double activeBagYieldValue READ activeBagYieldValue NOTIFY activeBagYieldSpecChanged FINAL)
    Q_PROPERTY(QString activeBagYieldMode READ activeBagYieldMode NOTIFY activeBagYieldSpecChanged FINAL)

public:
    explicit SettingsDye(QObject* parent = nullptr);

    // Non-owning; attached by main.cpp once ShotHistoryStorage has run the migrations.
    void setBagStorage(CoffeeBagStorage* storage);

    // Non-owning; attached by MainController after storage init.
    void setEquipmentStorage(EquipmentStorage* storage);
    // For a caller that wrote on its own connection and must notify the app
    // (notifyPackagesChangedExternally). Null until setEquipmentStorage runs.
    EquipmentStorage* equipmentStorage() const { return m_equipmentStorage; }

    QString dyeBeanBrand() const;
    void setDyeBeanBrand(const QString& value);

    QString dyeBeanType() const;
    void setDyeBeanType(const QString& value);

    QString dyeRoastDate() const;
    void setDyeRoastDate(const QString& value);

    QString dyeRoastLevel() const;
    void setDyeRoastLevel(const QString& value);

    QString dyeGrinderBrand() const;
    void setDyeGrinderBrand(const QString& value);

    QString dyeGrinderModel() const;
    void setDyeGrinderModel(const QString& value);

    QString dyeGrinderBurrs() const;
    void setDyeGrinderBurrs(const QString& value);

    QString dyeEquipmentName() const { return m_dyeEquipmentName; }

    // "{brand} {model}" when a model is set, else the package's display name: a package
    // can carry only a name.
    QString dyeEffectiveGrinder() const;

    QString dyeBasketBrand() const { return m_dyeBasketBrand; }
    QString dyeBasketModel() const { return m_dyeBasketModel; }
    QString dyePuckPrepCanonical() const { return m_dyePuckPrepCanonical; }

    QString dyeGrinderSetting() const;
    void setDyeGrinderSetting(const QString& value);

    int dyeGrinderRpm() const;
    void setDyeGrinderRpm(int value);

    qint64 activeEquipmentId() const;
    void setActiveEquipmentId(qint64 id);

    // Adopts the package's grinder identity and last dial. `pkg` is an EquipmentStorage map.
    Q_INVOKABLE void switchToEquipment(const QVariantMap& pkg);

    // A custom grinder not in the registry counts as capable.
    Q_INVOKABLE bool grinderRpmCapable(const QString& brand, const QString& model) const;

    Q_INVOKABLE QStringList suggestedBurrs(const QString& brand, const QString& model) const;
    Q_INVOKABLE bool isBurrSwappable(const QString& brand, const QString& model) const;
    Q_INVOKABLE QStringList knownGrinderBrands() const;
    Q_INVOKABLE QStringList knownGrinderModels(const QString& brand) const;

    // Entry i is the value n * stepUnits linear units from `current`, n = fromN..toN,
    // using the same notation-aware parse as the AI dialing block. A compound "a+b"
    // input renders in its own notation; a plain-numeric one keeps `decimals` places.
    //
    // An entry is "" for an unregistered grinder, an unparseable value, or (click-indexed
    // grinders only) a candidate below 0; the caller falls back per row. Plain-numeric
    // grinders step below zero freely: a stepless collar's zero is a user-set calibration
    // reference (Niche Zero).
    Q_INVOKABLE QStringList stepGrinderSettingRange(const QString& brand, const QString& model,
                                                    const QString& current, double stepUnits,
                                                    int fromN, int toN,
                                                    int decimals = 1) const;

    // Compound notation (e.g. Eureka Mignon "a+b"). Lets a fallback stepper skip negative
    // candidates, meaningless on click-indexed hardware, without blocking stepless collars
    // (replace-grind-inputs-with-picker).
    Q_INVOKABLE bool grinderIsClickIndexed(const QString& brand, const QString& model) const;

    Q_INVOKABLE QStringList knownBasketBrands() const;
    Q_INVOKABLE QStringList knownBasketModels(const QString& brand) const;
    // e.g. "58mm, straight-wall, precision, open flow, 17-19g". Empty for a custom basket.
    Q_INVOKABLE QString basketModelSummary(const QString& brand, const QString& model) const;

    double dyeBeanWeight() const;
    void setDyeBeanWeight(double value);

    double dyeDrinkWeight() const;
    void setDyeDrinkWeight(double value);

    double dyeDrinkTds() const;
    void setDyeDrinkTds(double value);

    double dyeDrinkEy() const;
    void setDyeDrinkEy(double value);

    QString dyeShotNotes() const;
    void setDyeShotNotes(const QString& value);

    QString dyeBarista() const;
    void setDyeBarista(const QString& value);

    QString dyeBeanBaseId() const;
    void setDyeBeanBaseId(const QString& value);

    QString dyeBeanBaseData() const;
    void setDyeBeanBaseData(const QString& value);

    int activeBagId() const;
    void setActiveBagId(int bagId);
    // Takes only the bean from the row (never written back) and keeps dose and yield,
    // for callers that set their own (loading a historical shot's setup).
    Q_INVOKABLE void setActiveBagKeepFields(int bagId);
    // Publish an already-approved review patch without bag/package write-through;
    // with a bag, the bean is `committedBag`'s, which the commit carried it to.
    // The owner must suppress recipe and brew-reset observers around this call.
    bool applyShotReviewPatch(const QVariantMap& patch, const QVariantMap& committedBag);
    QString activeBagFrozenDate() const { return m_activeBagFrozenDate; }
    QString activeBagDefrostDate() const { return m_activeBagDefrostDate; }
    QString activeBagStorageHint() const { return m_activeBagStorageHint; }
    QString activeBagOpenedDate() const { return m_activeBagOpenedDate; }

    int activeRecipeId() const;
    void setActiveRecipeId(int recipeId);
    // ONE call, so the ladder can never name one recipe while holding another's dose.
    // 0 = the recipe designs no dose. Cached here rather than reaching up into
    // MainController, which owns the recipe map.
    void setActiveRecipe(int recipeId, double doseG);
    double activeRecipeDose() const { return m_activeRecipeDoseG; }

    // Every STANDING-source writer of dyeBeanWeight (profile, bag) gates on this. A shot
    // replay does not consult it, but still MOVES the ladder: its write-through makes the
    // replayed dose genuinely the bag's and the stamp makes it the recipe's.
    DoseOwner doseOwner() const;

    // True once every SET rung's row has arrived from the storage worker. Before that,
    // doseOwner() would answer "profile" for a session another source owns, and the
    // profile's write is the destructive one.
    bool doseLadderResolved() const;
    // The active bag's row has arrived, or no bag is active. Not the dose flag above:
    // a dose typed while the row is on its way resolves that one early.
    bool activeBagLoaded() const;
    // `bag` holds the bean now in the setup, by the one same-bean rule.
    bool holdsBean(const QVariantMap& bag) const;
    // Counts activeBeanReplaced, for a client that compares two snapshots.
    quint64 beanReplacements() const { return m_beanReplacements; }

    int autoLoadRecipeId() const;
    void setAutoLoadRecipeId(int recipeId);

    // mode "none" | "absolute" | "ratio"; "none" = the bag designs no yield.
    double activeBagYieldValue() const { return m_activeBagYieldValue; }
    QString activeBagYieldMode() const { return m_activeBagYieldMode; }

    // Called by Settings::factoryReset(). TDS/EY are zeroed because they are not in QSettings.
    void invalidateCache() {
        m_dyeCacheInitialized = false;
        m_dyeDrinkTds = 0.0;
        m_dyeDrinkEy = 0.0;
    }

signals:
    void dyeBeanBrandChanged();
    void dyeBeanTypeChanged();
    void dyeRoastDateChanged();
    void dyeRoastLevelChanged();
    void dyeGrinderBrandChanged();
    void dyeGrinderModelChanged();
    void dyeGrinderBurrsChanged();
    void dyeEquipmentNameChanged();
    void dyeBasketChanged();
    void dyePuckPrepChanged();
    void dyeGrinderSettingChanged();
    void dyeGrinderRpmChanged();
    void activeEquipmentIdChanged();
    void dyeBeanWeightChanged();
    void dyeDrinkWeightChanged();
    void dyeDrinkTdsChanged();
    void dyeDrinkEyChanged();
    void dyeShotNotesChanged();
    void dyeBaristaChanged();
    void dyeBeanBaseIdChanged();
    void dyeBeanBaseDataChanged();
    void activeBagIdChanged();
    // A switch brought in another bean, or none. Not a new bag of the same one, so it
    // waits for the new bag's row.
    void activeBeanReplaced();
    void activeBagChanged();
    void activeRecipeIdChanged();
    void autoLoadRecipeIdChanged();
    // Every time the active bag's saved yield is cleared or read again, so the Brew
    // Settings baseline can never show a stale one. Arming it is BrewBaselineArmer's call:
    // a reload of the same bag must not undo a brewed-with override (#1960).
    void activeBagYieldSpecChanged();

private:
#ifdef DECENZA_TESTING
    // Both stage a bag yield spec through refreshBagCaches with no bag storage.
    friend class tst_ProfileManager;
    friend class tst_McpToolsWrite;
#endif
    static QString stepFromParsed(const GrinderAliases::GrinderEntry& entry,
                                  double linear, const QString& current,
                                  double deltaUnits, int decimals);


    void ensureDyeCacheLoaded() const;
    void applyActiveBag(const QVariantMap& bag);
    void applyBagRow(qint64 bagId, const QVariantMap& bag);
    void refreshBagCaches(const QVariantMap& bag);
    void refreshBagYield(const QVariantMap& bag);
    // The only bean write that is not a bag edit: the bean setters always write through.
    void applyBagBean(const QVariantMap& bag);
    // Fields written in one event-loop turn reach the bag as one edit.
    void queueBagWrite(const QString& field, const QVariant& value);
    void writeThroughToBag(const QString& field, const QVariant& value);
    // A bag read served after this sees them: the worker runs requests in order.
    void flushBagWrites();
    // No-op while applyActiveBag is running.
    void writeThroughToActivePackage(const QString& field, const QVariant& value);
    void applyEquipmentIdentity(const QVariantMap& pkg);
    void applyBasketAndPuckPrep(const QVariantMap& pkg);

    mutable AppSettings m_settings;
    CoffeeBagStorage* m_bagStorage = nullptr;
    EquipmentStorage* m_equipmentStorage = nullptr;

    bool m_applyingBag = false;  // Suppress dose/yield write-through while applying a row; never the bean
    bool m_keepFieldsOnNextApply = false;  // setActiveBagKeepFields: next bagReady applies only the bean and lifecycle
    int m_reviewProtectedBagId = -1; // Ignore pre-publication bag reads for a review selection.
    QVariantMap m_reviewProtectedBag;
    void refreshReviewProtectedBag(qint64 bagId);
    void applyReviewProtectedBagUpdate(qint64 bagId, const QVariantMap& bag);
    int m_pendingSelfWrites = 0; // Outstanding write-throughs whose bagUpdated echo to skip
    int m_pendingBagId = -1;
    QVariantMap m_pendingBagFields;
    bool m_bagFlushPosted = false;
    QHash<qint64, int> m_committedBagUpdateRows; // Matches committed-row events to bagUpdateFinished
    int m_loadedBagId = -1;  // whose row the caches below describe; -1 while a switch waits
    void clearBagDesign(bool resolved);
    quint64 m_beanReplacements = 0;
    void announceBeanReplaced();
    QString m_activeBagFrozenDate;
    QString m_activeBagDefrostDate;
    QString m_activeBagStorageHint;
    QString m_activeBagOpenedDate;
    double m_activeBagYieldValue = 0;      // 0 = unset
    QString m_activeBagYieldMode = QStringLiteral("none");
    // 0 = that source designs no dose. Not persisted; the ids are. Each `Resolved` flag
    // is false from the moment an id is set until its row arrives, and is consulted only
    // for a set id, so ids restored at construction read as unresolved with no wiring.
    double m_activeBagDoseG = 0;
    bool m_activeBagDoseResolved = false;
    double m_activeRecipeDoseG = 0;
    bool m_activeRecipeDoseResolved = false;

    // Avoids QSettings::value() → CFPreferences on every QML binding read.
    mutable QString m_dyeGrinderBrandCache;
    mutable QString m_dyeGrinderModelCache;
    mutable QString m_dyeGrinderBurrsCache;
    QString m_dyeEquipmentName;  // resolved from the package, not persisted
    QString m_dyeBasketBrand;
    QString m_dyeBasketModel;
    QString m_dyePuckPrepCanonical;
    mutable QString m_dyeGrinderSettingCache;
    mutable int m_dyeGrinderRpmCache = 0;
    mutable double m_dyeBeanWeightCache = 18.0;
    mutable double m_dyeDrinkWeightCache = 36.0;
    mutable bool m_dyeCacheInitialized = false;

    // Never persisted: a stale TDS from a previous session must not reach the next shot.
    double m_dyeDrinkTds = 0.0;
    double m_dyeDrinkEy = 0.0;
};
