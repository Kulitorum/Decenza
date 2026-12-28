#pragma once

#include <QObject>
#include <QHash>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

#include <QtQmlIntegration/qqmlintegration.h>
#include "core/recipeeditfields.h"
class QSqlDatabase;
class SerialDbWorker;
struct CoffeeBag;

// A recipe: a named whole-drink specification (openspec change add-recipes).
// A profile tells the machine how to push water; a recipe holds the drink —
// profile, bean link, equipment, dose/yield/temp, its own grind, and steam.
// Only name + profile are required; bean and equipment links are optional.
//
// Grind: always the recipe's own (grindPinned); a bag never supplies it (fix-recipe-grind-integrity).
//
// Steam: steamJson holds the drink's steam block, serialized as
// {hasMilk, milkWeightG, pitcherName, durationSec, flow, temperatureC, pitcherWeightG, secondsPerGram}. The
// pitcher is snapshotted BY VALUE (name + duration/flow/temperature) — never a
// preset-list reference — per the Bean Base snapshot-not-reference rule.
//
// Hot water: hotWaterJson holds the drink's added-hot-water block (for an
// Americano), serialized as {hasWater, vesselName, volume, mode, flowRate,
// temperatureC, order}. order is "after" (americano, default) or "before"
// (long black). Hot water is opt-in (hasWater). Like the steam pitcher the
// vessel is snapshotted BY VALUE; activation re-selects it by name and
// recreates it from the snapshot if the preset was deleted. A recipe-only amountMode="ratio" stores
// waterToEspressoRatio in place of volume; shared presets remain fixed.
// The count could not be taken; distinct from 0 — see countRecipesUsingProfile.
inline constexpr int kRecipeCountUnknown = -1;

struct Recipe {
    qint64 id = 0;

    QString name;          // required
    QString profileTitle;  // resolved by title at activation; may be empty ONLY
                           // for a hot-water-only recipe (hasWater in the block)
    QString profileJson;   // fallback when the titled profile is not installed

    // Drink type (add-recipe-wizard-tea), see isKnownDrinkType. Presentation
    // only: activation and machine behavior read the blocks, never this.
    // Empty (legacy rows) = derive via deriveDrinkType.
    QString drinkType;

    // The SPECIFIC bag this recipe is made with, and its only bean data
    // (recipes-link-bag-only); 0 = bean-less. Activation applies this bag
    // directly — no MRU resolution.
    qint64 bagId = 0;

    // Read-only view of the linked bag (id, roasterName, coffeeName,
    // beanBaseId, roastDate, kind, inInventory), attached by the loaders and
    // emitted by toVariantMap() as "bag". Not a column; never written.
    QVariantMap bag;

    qint64 equipmentId = 0;   // FK -> equipment_packages.id; 0 = none

    double doseG = 0;         // 0 = unset
    // Yield as a spec, not a number (add-yield-ratio-anchor): yieldValue +
    // yieldMode ("none" | "absolute" | "ratio", see src/core/yieldspec.h).
    // mode "none" = the recipe designs no yield and the ladder falls through
    // to the bag, then the profile. A ratio's gram target is derived at use
    // time (value x dose). The legacy yield_g column is left dead in place by
    // migration 34.
    double yieldValue = 0;    // 0 = unset (grams when absolute, multiplier when ratio)
    QString yieldMode = QStringLiteral("none");
    // Temperature as a SIGNED DELTA against the profile's espresso_temperature
    // (recipe-relative-temp-offset); 0 = brew at the profile's own temperature.
    // The effective brew temperature is always computed profileTemp + offset at
    // use time, so editing the profile's temperature moves the recipe with it.
    // The legacy temp_override_c column is left dead in place by migration 31.
    double tempOffsetC = 0;

    QString grindPinned;      // the recipe's own grind (empty = none recorded)
    qint64 rpmPinned = 0;     // rides with grindPinned; only applied alongside a non-empty grind (0 = unset)
    QString steamJson;        // steam block, empty = none saved
    QString hotWaterJson;     // hot-water block (opt-in water-vessel snapshot), empty = none

    bool archived = false;

    // Provenance (0 = none): the golden shot this recipe was promoted from,
    // or the recipe it was cloned from. Clones do NOT copy the source's
    // shot link — a clone hasn't earned a golden shot yet.
    qint64 createdFromShotId = 0;
    qint64 clonedFromRecipeId = 0;

    qint64 lastUsedEpoch = 0; // bumped on activation and shot save (MRU)
    // Stamped by the created_at SQL DEFAULT at insert. Never written through the
    // generated kCols INSERT/UPDATE path (a readOnly column); the import path
    // re-stamps it directly to preserve source dates (see importRecipesStatic).
    qint64 createdEpoch = 0;

    bool isValid() const { return id > 0; }
    QVariantMap toVariantMap() const;
    // Raw fields that can be edited through an optimistic recipe update. Every
    // field is present with its native QVariant type and default value.
    QVariantMap editableSnapshot() const;
    static QVariantMap editableSnapshot(const QVariantMap& raw);
    static Recipe fromVariantMap(const QVariantMap& map);

    // True when the hot-water block JSON is present with hasWater set — the
    // condition under which a recipe may be profile-less.
    static bool hotWaterActive(const QString& hotWaterJson);

    // The drink-type vocabulary. MCP schema enums are advisory (the registry
    // doesn't enforce them) and the web API accepts free text, so write
    // surfaces MUST gate on this — a stored "Tea" looks valid everywhere but
    // misses every exact-match consumer (wizard template lookup, equipment
    // default query, the stored-tea protection in the update re-derivation).
    static bool isKnownDrinkType(const QString& drinkType) {
        static const QStringList kDrinkTypes = {
            QStringLiteral("espresso"), QStringLiteral("filter"),
            QStringLiteral("americano"), QStringLiteral("long_black"),
            QStringLiteral("latte"), QStringLiteral("latte_hotwater"),
            QStringLiteral("tea"), QStringLiteral("tea_hotwater")};
        return kDrinkTypes.contains(drinkType);
    }

    // The one save-validation rule every surface enforces: a name, and a
    // profile unless the recipe is hot-water-only.
    static bool saveValidationPasses(const QString& name, const QString& profileTitle,
                                     const QString& hotWaterJson) {
        return RecipeEditFields::saveValidationPasses(name, profileTitle, hotWaterJson);
    }

    // A profile-less recipe (tea, hot water) owns no profile choice and must
    // never be deactivated by a profile change, nor be marked as missing a
    // profile it never had. Trimmed, matching saveValidationPasses and the
    // profile-less branches in MainController.
    static bool ownsProfileChoice(const QString& profileTitle) {
        return !profileTitle.trimmed().isEmpty();
    }

    // Both this and profileDiverged gate on ownership first, so a
    // profile-less recipe answers false to BOTH. Writing the deleted-profile
    // check as !profileDiverged() instead would deactivate every tea recipe on
    // any profile deletion.
    //
    // EXACT: case-sensitive and NOT trimmed, because ProfileManager::
    // findProfileByTitle compares `info.title == title` raw, and that compare is
    // what decides whether the profile actually resolves. profile_title is not
    // normalized on write, so an MCP or web author can store "D-Flow / Q "; a
    // looser compare would report that recipe as fine while activation fails.
    static bool namesProfile(const QString& recipeProfileTitle,
                             const QString& profileTitle) {
        return ownsProfileChoice(recipeProfileTitle)
            && recipeProfileTitle == profileTitle;
    }

    // True when the recipe must be deactivated: its profile is no longer the loaded one.
    static bool profileDiverged(const QString& recipeProfileTitle,
                                const QString& loadedProfileTitle) {
        return ownsProfileChoice(recipeProfileTitle)
            && !namesProfile(recipeProfileTitle, loadedProfileTitle);
    }

    // --- Ingredient ownership for the steam pitcher and the water vessel.
    // Ownership gates divergence, so a recipe that names neither is never
    // deactivated by a change to one.

    // True when the steam block names a pitcher — including the "Heater off"
    // marker, which IS a choice (a drink saved with the boiler deliberately
    // cold) and not the absence of one. The marker carries no name.
    static bool ownsSteamPitcherChoice(const QString& steamJson);

    // `liveIsHeaterOff` is the caller's SettingsBrew::isHeaterOffPitcher
    // verdict on the live selection — the marker has no name to compare. Name
    // matching is case-insensitive, the same test activation resolves the
    // block by.
    static bool steamPitcherDiverged(const QString& steamJson,
                                     const QString& livePitcherName,
                                     bool liveIsHeaterOff);

    // RecipeEditFields::waterVesselDiverged over the stored block.
    static bool waterVesselDiverged(const QString& hotWaterJson,
                                    const QString& liveVesselName);

    // profileBeverageType: the profile's beverage_type, empty when unknown.
    // Precedence: profile-less + hot water → tea_hotwater; tea_portafilter →
    // tea; milk AND hot water → latte_hotwater (a latte with an added water
    // pour); milk alone → latte; hot water alone by order →
    // americano/long_black; filter/pourover → filter; else espresso.
    static QString deriveDrinkType(const Recipe& recipe, const QString& profileBeverageType);
};

// shotCount is a per-query aggregate (subquery on shots.recipe_id) computed
// only by the inventory listing, and drives the delete-vs-archive action
// (0 shots = mistaken creation, trashable; >0 = history, archive only).
struct InventoryRecipe {
    Recipe recipe;
    qint64 shotCount = 0;
    // The recipe has a bean and its linked bag is not in inventory (finished
    // or deleted). Display only — never stored, never a gate: stale recipes
    // list, activate, and pull shots normally.
    bool stale = false;
};

// SQLite-backed recipe storage in the shot history database (recipes table,
// created by ShotHistoryStorage::createTables()). All public request* methods are
// async: DB work runs on a serialized background worker and results are
// delivered back via signals. The
// *Static helpers are synchronous, take a caller-provided connection, and are
// shared with the migration and unit tests.
class RecipeStorage : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("RecipeStorage is created in C++ and reached via MainController")

public:
    using RecipeUpdateCompletion =
        std::function<void(qint64 recipeId, bool success, const QString& failureReason,
                           const QString& currentName)>;
    using InventoryCompletion =
        std::function<void(bool success, const QVariantList& recipes, const QString& failureReason)>;
    using RecipeReadCompletion =
        std::function<void(qint64 recipeId, bool success, const QVariantMap& recipe,
                           const QString& failureReason)>;
    using RecipeCreateCompletion =
        std::function<void(qint64 recipeId, bool success, const QVariantMap& recipe,
                           const QString& failureReason)>;
    using RecipeDeleteCompletion =
        std::function<void(qint64 recipeId, bool success, const QString& failureReason)>;
    using LastEquipmentForDrinkTypeCompletion =
        std::function<void(const QString& drinkType, qint64 equipmentId, bool success,
                           const QString& failureReason)>;
    using ProfileReferenceCountCompletion =
        std::function<void(bool success, int count, const QString& failureReason)>;

    explicit RecipeStorage(QObject* parent = nullptr);
    ~RecipeStorage();

    // dbPath must be the shot history database (table lives there).
    void initialize(const QString& dbPath);
    QString databasePath() const { return m_dbPath; }
    void setProfileBrewSnapshotProvider(std::function<QHash<QString, WaterAmount::ProfileDefaults>()> provider) {
        m_profileBrewSnapshot = std::move(provider);
    }

    // Async queries — results via signals (QVariantList of toVariantMap()).
    Q_INVOKABLE bool isSaveValid(const QString& name, const QString& profileTitle,
                                 const QString& hotWaterJson) const {
        return Recipe::saveValidationPasses(name, profileTitle, hotWaterJson);
    }

    // Non-archived recipes naming this profile, for the delete warning.
    // SYNCHRONOUS on purpose: a discrete user action, once per delete.
    //
    // Measured with the sqlite3 CLI on a copy of the development database,
    // 7 runs each, so these are query cost and EXCLUDE the withTempDb open:
    //   16 recipes (the real table):  median 0.74 ms, worst 1.09 ms
    //   1024 recipes (synthetic 64x): median 1.07 ms, worst 5.20 ms
    // The worst case is a cold-cache outlier; the scan is over short text
    // columns with no blobs dragged along.
    //
    // Returns kRecipeCountUnknown (-1) when the count could NOT be taken —
    // never 0. The delete dialog hides its warning at 0, so a failed check
    // must not read as an all-clear.
    //
    // Case-sensitive like ProfileManager::findProfileByTitle, but trims both
    // sides, which that lookup does not. The LOWER() comparison in the
    // import-dedup and sibling-relink queries answers a different question —
    // is this the SAME recipe identity.
    Q_INVOKABLE int countRecipesUsingProfile(const QString& profileTitle) const;
    // On the DB worker, so the shared native/remote profile picker never opens
    // a second SQLite connection on its UI thread.
    void requestCountRecipesUsingProfileWithCompletion(
        const QString& profileTitle, QObject* context,
        ProfileReferenceCountCompletion completion);

    Q_INVOKABLE void requestInventory();                   // archived = false, MRU order
    void requestInventoryWithCompletion(QObject* context, InventoryCompletion completion,
                                         bool archived = false);

    // The wizard's per-drink-type equipment default: the package on the most
    // recently used unarchived recipe of this drink type (0 = none; caller
    // falls back to the active package).
    Q_INVOKABLE void requestLastEquipmentForDrinkType(const QString& drinkType);
    void requestLastEquipmentForDrinkTypeWithCompletion(
        const QString& drinkType, QObject* context,
        LastEquipmentForDrinkTypeCompletion completion);
    static qint64 lastEquipmentForDrinkTypeStatic(QSqlDatabase& db, const QString& drinkType,
                                                   bool* querySucceeded = nullptr);
    Q_INVOKABLE void requestRecipe(qint64 recipeId);       // recipeReady() or recipeCheckFailed()
    void requestRecipeWithCompletion(qint64 recipeId, QObject* context,
                                     RecipeReadCompletion completion);
    // Loaded in ONE background pass so activation applies a consistent
    // snapshot. The linked bag is applied whether or not it is
    // still in inventory (a stale recipe activates fully with the finished
    // bag's data). bagId is -1 (and bag empty) when the recipe has no bag
    // link or the linked bag row was deleted.
    Q_INVOKABLE void requestRecipeForActivation(qint64 recipeId);  // recipeActivationReady()

    // Relink lifecycle (recipe-bag-lifecycle): silent, event-driven, no
    // options. Both emit recipesRelinked when at least one recipe moved.
    // Roll-on-finish: relink the finished bag's recipes to the newest open
    // bag of the same bean identity (dup-guard: skip when the target bag
    // already has a recipe with the same profile title + drink type).
    // `done` runs after the signals, also when nothing could be read; never once this is destroyed.
    void relinkFinishedBag(qint64 finishedBagId, std::function<void()> done);
    // Wake-on-restock: relink stale recipes matching the new bag's bean
    // identity onto it, MRU-first, same dup-guard.
    Q_INVOKABLE void requestRelinkForRestockedBag(qint64 newBagId);
    // Manual re-point (stale card / wizard bag row): link `recipeId` to
    // `bagId`. The recipe's grind is untouched. Emits recipeUpdated + recipesChanged like any update.
    Q_INVOKABLE void requestRelinkRecipeToBag(qint64 recipeId, qint64 bagId);

    // Async writes — all emit recipesChanged() on success.
    Q_INVOKABLE void requestCreateRecipe(const QVariantMap& recipe);        // recipeCreated()
    void requestCreateRecipeWithCompletion(const QVariantMap& recipe, QObject* context,
                                           RecipeCreateCompletion completion);
    Q_INVOKABLE void requestUpdateRecipe(qint64 recipeId, const QVariantMap& fields); // recipeUpdated()
    // Request-scoped completion for correlated callers. The optional raw-name
    // guard and complete RecipeEditFields snapshot are checked inside the same
    // write transaction as the update. Suppresses recipeUpdated/recipeUpdateFailed
    // broadcasts; a successful update still emits recipeChanged/recipesChanged.
    void requestUpdateRecipeWithCompletion(qint64 recipeId, const QVariantMap& fields,
                                           QObject* context,
                                           RecipeUpdateCompletion completion,
                                           std::optional<QString> expectedName = std::nullopt,
                                           std::optional<QVariantMap> expectedEditable = std::nullopt);
    // Clone: copies every field except id, provenance (clonedFromRecipeId =
    // source id, createdFromShotId cleared) and lastUsed; the copy is named
    // by the caller. Emits recipeCreated() with the new row. requestToken
    // (optional) is echoed in the emitted map — see recipeCreated.
    Q_INVOKABLE void requestCloneRecipe(qint64 sourceId, const QString& newName,
                                        const QString& requestToken = QString());
    void requestCloneRecipeWithCompletion(qint64 sourceId, const QString& newName,
                                          const QString& requestToken, QObject* context,
                                          RecipeCreateCompletion completion);
    Q_INVOKABLE void requestArchiveRecipe(qint64 recipeId);                 // recipeUpdated()
    Q_INVOKABLE void requestUnarchiveRecipe(qint64 recipeId);               // recipeUpdated()
    Q_INVOKABLE void requestTouchLastUsed(qint64 recipeId);                 // bump MRU (no signal)
    // Deletes only when no shot references the recipe; recipeDeleted's
    // success is false when shots exist.
    Q_INVOKABLE void requestDeleteRecipe(qint64 recipeId);
    void requestDeleteRecipeWithCompletion(qint64 recipeId, QObject* context,
                                           RecipeDeleteCompletion completion);

    // --- Synchronous static helpers (caller provides the connection) ---

    static bool ensureTableStatic(QSqlDatabase& db);

    // Stores recipe.equipmentId as its live package (see liveEquipmentId in
    // the .cpp); updateRecipeFieldsStatic does the same for an equipmentId key.
    static qint64 insertRecipeStatic(QSqlDatabase& db, const Recipe& recipe, WaterAmount::ValidationContext profileContext = {}, QString* waterError = nullptr);
    // Empty when bagId <= 0 or the bag row no longer exists.
    static QVariantMap bagViewStatic(QSqlDatabase& db, qint64 bagId);
    // For a recipe from before recipes-link-bag-only (the upgrade and a
    // pre-change import source): its bag kind, "tea" or "coffee", from the
    // stored drink type, else a profile-less hot-water block, else most of
    // its shots' bags (coffee on a tie; read from `shotsDb`), else a tea-type
    // embedded profile, else coffee; empty when the shot query fails.
    // Installed profiles cannot be read here.
    static QString legacyRecipeKindStatic(QSqlDatabase& shotsDb, const Recipe& recipe);
    // Place a legacy recipe's stored bean identity into a bag in `db`: the
    // bag of the recipe's kind (legacyRecipeKindStatic over `shotsDb`)
    // holding the same bean (open first, then most recently used), else a
    // new finished bag with that identity. 0 when the identity is blank, -1
    // when a query or the insert fails.
    static qint64 placeLegacyIdentityStatic(QSqlDatabase& db, QSqlDatabase& shotsDb,
                                            const Recipe& recipe, CoffeeBag identity);
    static Recipe loadRecipeStatic(QSqlDatabase& db, qint64 recipeId,
                                   bool* querySucceeded = nullptr);
    // True when a recipeReady()-shaped map no longer qualifies as an
    // auto-load/activation target: not found (empty map) or archived.
    static bool isRecipeStale(const QVariantMap& recipe);
    static QVector<InventoryRecipe> loadInventoryStatic(QSqlDatabase& db, bool archived = false,
                                                        bool* querySucceeded = nullptr);
    // The id of a NON-ARCHIVED recipe whose name matches `name` (trimmed,
    // case-insensitive), excluding `excludeId`, or 0. Backs the active-name
    // uniqueness guard (block-duplicate-active-names). A blank name never matches.
    static qint64 findRecipeByNameStatic(QSqlDatabase& db, const QString& name, qint64 excludeId = 0);

    // See countRecipesUsingProfile above.
    static int countRecipesUsingProfileStatic(QSqlDatabase& db, const QString& profileTitle);
    // Update only the columns named in `fields` (camelCase Recipe keys).
    static bool updateRecipeFieldsStatic(QSqlDatabase& db, qint64 recipeId, const QVariantMap& fields,
                                        WaterAmount::ValidationContext profileContext = {}, QString* waterError = nullptr);

    // Migration 31 data pass (recipe-relative-temp-offset): convert the legacy
    // absolute temp_override_c into the relative temp_offset_c. Touches ONLY
    // rows whose temp_offset_c is NULL (the unconverted marker migration 31's
    // ADD COLUMN leaves behind, and the marker unconverted-source imports
    // set), so it is idempotent and safe to run every launch until no NULLs
    // remain. offset = legacy absolute − the profile's espresso_temperature,
    // resolved from profileTempsByTitle (the caller's snapshot of the profile
    // catalog) with the recipe's embedded profile_json as fallback;
    // unresolvable → 0 (logged), |offset| < 0.05 → 0. Returns false when the pass could not run
    // to completion; outConvertedCount (optional) reports how many rows were
    // converted before any failure.
    static bool convertLegacyTempOffsetsStatic(QSqlDatabase& db,
                                               const QHash<QString, double>& profileTempsByTitle,
                                               int* outConvertedCount = nullptr);

    // Called by MainController at startup (before the active-recipe restore read is queued) and again
    // after a device transfer / backup import lands unconverted rows. Emits
    // recipesChanged() when at least one row was converted — including a
    // partial pass that then failed; the remaining rows keep their NULL
    // marker and retry next launch.
    void requestLegacyTempOffsetConversion(const QHash<QString, double>& profileTempsByTitle);

    // Synchronous core of relinkFinishedBag. Returns the moved
    // recipe ids; *outTargetBagId names the successor when one was found.
    static QVector<qint64> relinkForFinishedBagStatic(QSqlDatabase& db, qint64 finishedBagId,
                                                      qint64* outTargetBagId = nullptr);

    // Synchronous core of requestRelinkForRestockedBag. The dup-guard makes
    // twin recipes wake one at a time.
    static QVector<qint64> relinkForRestockedBagStatic(QSqlDatabase& db, qint64 newBagId);

    // Copy recipes rows from srcDb into destDb (device transfer / backup
    // restore), mirroring CoffeeBagStorage::importBagsStatic. Row ids change on
    // insert — outIdMap records old->new so the caller can remap shots.recipe_id.
    // Merge mode maps a source recipe matching an existing dest recipe
    // (case-insensitive name + profile_title) to the existing row instead of
    // inserting a duplicate; replace mode clears dest recipes first. Runs
    // inside the caller's destDb transaction. packageIdMap and bagIdMap remap
    // equipment_id and bag_id to the dest ids
    // (EquipmentStorage::importEquipmentStatic and
    // CoffeeBagStorage::importBagsStatic run first); an id absent from its map
    // becomes NULL. archived state is preserved so shot provenance never
    // dangles.
    static bool importRecipesStatic(QSqlDatabase& srcDb, QSqlDatabase& destDb, bool merge,
                                    QHash<qint64, qint64>& outIdMap,
                                    const QHash<qint64, qint64>& packageIdMap,
                                    const QHash<qint64, qint64>& bagIdMap);

    // True when no background CRUD work is queued, running, or waiting to
    // deliver its result — see ShotHistoryStorage::isDbWorkIdle().
    bool isDbWorkIdle() const;

signals:
    void inventoryReady(const QVariantList& recipes);
    void lastEquipmentForDrinkTypeReady(const QString& drinkType, qint64 equipmentId);
    void recipeReady(qint64 recipeId, const QVariantMap& recipe); // map empty if not found
    // Terminal failure signal for requestRecipe(), emitted instead of
    // recipeReady when the DB failed to open or the storage isn't initialized
    // (not-found is recipeReady's empty map). Only requestRecipe() emits this:
    // list refreshes can retry next cycle, but a caller waiting on one id
    // (recipe-auto-load) needs a terminal signal so it never hangs.
    void recipeCheckFailed(qint64 recipeId);
    // recipe empty when the id was not found (activation must fail cleanly).
    void recipeActivationReady(qint64 recipeId, const QVariantMap& recipe,
                               qint64 linkedBagId, const QVariantMap& linkedBag);
    // recipeId -1 on failure. recipeCreated is a BROADCAST — creates arrive
    // from four surfaces concurrently, so one-shot listeners MUST correlate:
    // pass a unique "requestToken" in the create map (or clone arg) and
    // filter on recipe["requestToken"]; the token is echoed on failure too
    // (transient — never stored on the row).
    void recipeCreated(qint64 recipeId, const QVariantMap& recipe);
    void recipeUpdated(qint64 recipeId, bool success);
    // Successful request-scoped HTTP updates also notify native state consumers
    // without reusing recipeUpdated as a cross-request completion broadcast.
    void recipeChanged(qint64 recipeId);
    // Successful request-scoped updates also carry the committed row so native
    // caches can reconcile before the request completion is delivered.
    void recipeChangedWithSnapshot(qint64 recipeId, const QVariantMap& recipe);
    // Actionable failure before recipeUpdated(id, false): a cause code or
    // WaterAmount::validationFailure containing the validation message.
    void recipeUpdateFailed(qint64 recipeId, const QString& reason);
    void recipeDeleted(qint64 recipeId, bool success);
    // Domain event emitted after every committed deletion, including requests
    // completed through request-scoped callbacks that suppress recipeDeleted.
    void recipeRemoved(qint64 recipeId);
    // Roll-on-finish or wake-on-restock; only emitted when at least one recipe moved.
    void recipesRelinked(const QVariantList& movedRecipeIds, qint64 targetBagId,
                         const QString& targetBagName);
    // A roll-on-finish ran: emitted whenever its database work ran, after the
    // recipes moved, with the successor bag (-1 when none) — so the active bag
    // can follow in the same step.
    void finishedBagRolled(qint64 finishedBagId, qint64 successorBagId,
                           const QVariantList& movedRecipeIds);
    void recipesChanged();

private:
    // The insert alone, with no validation: for copying rows that are already stored.
    static qint64 insertRecipeRowStatic(QSqlDatabase& db, const Recipe& recipe);
    std::function<QHash<QString, WaterAmount::ProfileDefaults>()> m_profileBrewSnapshot;
    void requestUpdateRecipeImpl(qint64 recipeId, const QVariantMap& fields,
                                 QObject* completionContext,
                                 RecipeUpdateCompletion completion,
                                 std::optional<QString> expectedName,
                                 std::optional<QVariantMap> expectedEditable,
                                 bool emitLegacyCompletionSignals);
    void requestInventoryImpl(bool archived, QObject* completionContext,
                              InventoryCompletion completion, bool emitLegacyCompletionSignals);
    void requestRecipeImpl(qint64 recipeId, QObject* completionContext,
                           RecipeReadCompletion completion, bool emitLegacyCompletionSignals);
    void requestCreateRecipeImpl(const QVariantMap& recipe, QObject* completionContext,
                                 RecipeCreateCompletion completion, bool emitLegacyCompletionSignals);
    void requestCloneRecipeImpl(qint64 sourceId, const QString& newName,
                                const QString& requestToken, QObject* completionContext,
                                RecipeCreateCompletion completion, bool emitLegacyCompletionSignals);
    void requestDeleteRecipeImpl(qint64 recipeId, QObject* completionContext,
                                 RecipeDeleteCompletion completion, bool emitLegacyCompletionSignals);

    // Run `work(db)` on a background thread, then `done(dbOpened)` on the main
    // thread. Read callers must skip their "Ready" emission when dbOpened is
    // false (open failure → empty result that must not be read as not-found).
    void runAsync(const QString& connPrefix,
                  std::function<void(QSqlDatabase&)> work,
                  std::function<void(bool dbOpened)> done);

    static Recipe recipeFromQueryRow(const class QSqlQuery& query);

    QString m_dbPath;
    std::shared_ptr<std::atomic<bool>> m_destroyed = std::make_shared<std::atomic<bool>>(false);
    std::unique_ptr<SerialDbWorker> m_dbWorker;
};
