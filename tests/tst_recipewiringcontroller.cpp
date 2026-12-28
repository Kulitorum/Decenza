#include <QtTest>
#include <QJsonDocument>

#include <memory>

#include "controllers/recipewiringcontroller.h"
#include "controllers/recipeapplyqueue.h"
#include "controllers/recipewaterstate.h"

// The active-recipe write-through wiring (Flow-3, the echo-guard, Bug B2 — a
// re-read racing a write-through — and the 2026-07-28 three-shots-wrong
// incident), driven through synchronous fakes.
//
// The fakes drive the async round-trip deterministically: requestRecipe /
// requestUpdateRecipe record the call; the test then decides exactly when (and
// with what payload) the result re-enters the controller via onRecipeReady /
// onRecipeUpdated, so any callback ordering — including the adversarial ones —
// is reproducible.

namespace {

struct FakeDial : DialPort {
    qint64 recipeId = -1;
    qint64 bagId = -1;
    qint64 equipmentId = -1;
    QString grind;
    int rpm = 0;
    // Record every write so a test can assert "the dial was not touched".
    int grindWrites = 0;
    int rpmWrites = 0;
    int setActiveRecipeCalls = 0;
    int lastSetActiveRecipeId = 0;
    double lastSetActiveRecipeDose = -1;
    // Optional shared order log (see FakeEffects): records the grind push so an
    // ordering test can pin it relative to the brew reset.
    QStringList* seq = nullptr;
    std::function<void()> onSetActiveRecipe;

    qint64 activeRecipeId() const override { return recipeId; }
    qint64 activeBagId() const override { return bagId; }
    qint64 activeEquipmentId() const override { return equipmentId; }
    QVector<double> doses;
    void setDose(double doseG) override {
        doses.append(doseG);
        if (seq) seq->append(QStringLiteral("dose"));
    }
    void setGrinderSetting(const QString& value) override {
        grind = value; ++grindWrites;
        if (seq) seq->append(QStringLiteral("grind"));
    }
    void setGrinderRpm(int v) override { rpm = v; ++rpmWrites; }
    void setActiveRecipe(int id, double doseG) override {
        ++setActiveRecipeCalls;
        lastSetActiveRecipeId = id;
        lastSetActiveRecipeDose = doseG;
        if (onSetActiveRecipe) onSetActiveRecipe();
    }
};

struct FakeStore : RecipeStorePort {
    struct Update { qint64 id; QVariantMap fields; };
    QVector<Update> updates;
    QVector<qint64> reads;

    void requestUpdateRecipe(qint64 id, const QVariantMap& fields) override {
        updates.push_back({id, fields});
    }
    void requestRecipe(qint64 id) override { reads.push_back(id); }
};

struct FakeLiveState : LiveStatePort {
    QString title;
    bool steamDiverges = false;
    bool vesselDiverges = false;
    QString currentProfileTitle() const override { return title; }
    bool steamPitcherDiverged(const QString&) const override { return steamDiverges; }
    bool waterVesselDiverged(const QString&) const override { return vesselDiverges; }
};

struct FakeEffects : SideEffectPort {
    std::function<quint64()> onBeginRefresh;
    std::function<void(quint64)> onFinishRefresh;
    std::function<void()> onApplyOverrides;
    int activeRecipeChangedEmits = 0;
    int plainDeactivates = 0;
    int profileDivergenceDeactivates = 0;
    int ingredientDivergenceDeactivates = 0;
    bool lastIngredientPitcherGone = false;
    int steamApplies = 0;
    int brewReads = 0;  // every row it was told of
    int temperatureResets = 0;
    int yieldResets = 0;
    // Optional shared order log: records the brew reset so an ordering
    // test can prove it fires BEFORE the grind push (Flow-3 sequence).
    QStringList* seq = nullptr;

    quint64 beginRecipeRefresh() override { return onBeginRefresh ? onBeginRefresh() : 0; }
    void finishRecipeRefresh(quint64 generation) override { if (onFinishRefresh) onFinishRefresh(generation); }
    void publishRefreshedRecipe(bool steamChanged) override {
        ++activeRecipeChangedEmits;
        if (steamChanged) ++steamApplies;
    }
    void deactivate() override { ++plainDeactivates; }
    void deactivateForProfileDivergence(qint64, const QString&, const QString&) override {
        ++profileDivergenceDeactivates;
    }
    void deactivateForIngredientDivergence(qint64, bool pitcherGone) override {
        ++ingredientDivergenceDeactivates;
        lastIngredientPitcherGone = pitcherGone;
    }
    void resetBrewToBaseline(bool temperature, bool yield) override {
        if (onApplyOverrides) onApplyOverrides();
        ++brewReads;
        temperatureResets += temperature;
        yieldResets += yield;
        if (seq) seq->append(QStringLiteral("brew"));
    }
};

// A coffee recipe row with a profile and a pinned grind, matching the loaded
// profile so no divergence fires unless a test asks for it.
QVariantMap coffeeRow(qint64 id, const QString& grind, qint64 rpm = 0) {
    QVariantMap r;
    r.insert("id", id);
    r.insert("drinkType", "espresso");
    r.insert("profileTitle", "D-Flow / Q");
    r.insert("doseG", 18.0);
    r.insert("grindPinned", grind);
    r.insert("rpmPinned", rpm);
    return r;
}

} // namespace

class tst_RecipeWiringController : public QObject {
    Q_OBJECT

    FakeDial dial;
    FakeStore store;
    FakeLiveState state;
    FakeEffects effects;
    // Owned here so a failing check's early return does not leak it.
    std::unique_ptr<RecipeWiringController> m_controller;

    // A fresh controller + fakes per test. The profile title matches coffeeRow
    // so profileDiverged is false by default.
    RecipeWiringController* make() {
        m_controller.reset();
        dial = FakeDial();
        store = FakeStore();
        state = FakeLiveState();
        effects = FakeEffects();
        state.title = "D-Flow / Q";
        m_controller = std::make_unique<RecipeWiringController>(dial, store, state, effects);
        return m_controller.get();
    }

    // Simulate an external edit arriving for the active recipe: recipeUpdated
    // (success) → the controller re-reads → recipeReady with the edited row.
    void deliverEdit(RecipeWiringController* c, qint64 id, const QVariantMap& row) {
        c->onRecipeUpdated(id, true);
        QVERIFY(!store.reads.isEmpty());  // the edit armed a re-read
        c->onRecipeReady(id, row);
    }

private slots:
    void init() { QTest::failOnWarning(); }

    void recipeRefreshDoesNotRetargetRunningDrink() {
        auto* c = make();
        dial.recipeId = 7;
        QObject owner;
        RecipeApplyQueue queue;
        RecipeWaterState water;
        const QJsonObject original{{"hasWater", true}, {"vesselName", "Cup"},
            {"amountMode", "ratio"}, {"waterToEspressoRatio", 2.5}};
        double configuredTarget = 42;
        water.setup(7, original, configuredTarget);
        water.bindEspresso(12);
        auto edited = original;
        edited.insert("waterToEspressoRatio", 3.0);
        const auto publishTarget = [&](double target) {
            configuredTarget = target;
            if (!queue.pending()) water.setup(7, edited, configuredTarget, true);
        };
        effects.onBeginRefresh = [&] { return queue.begin(); };
        effects.onFinishRefresh = [&](quint64 generation) {
            queue.finishLater(&owner, generation, [&](bool current) {
                if (current) water.setup(7, edited, configuredTarget);
            });
        };
        dial.onSetActiveRecipe = [&] { QVERIFY(queue.pending()); };
        effects.onApplyOverrides = [&] {
            publishTarget(36); // Clear the temporary override to the profile.
            queue.writeLater(&owner, [&] { publishTarget(40); }); // Restore the recipe anchor.
        };
        auto row = coffeeRow(7, "3.2");
        row.insert("hotWaterJson", QString::fromUtf8(QJsonDocument(edited).toJson(QJsonDocument::Compact)));
        c->onRecipeChangedWithSnapshot(7, row);
        QCOMPARE(water.effectivePlan().result.amount, 105);
        QTRY_VERIFY(!queue.pending());
        QCOMPARE(water.effectivePlan().result.amount, 105);
        QCOMPARE(water.setupPlan().result.amount, 120);
        publishTarget(44); // A deliberate live edit still affects this drink.
        QCOMPARE(water.effectivePlan().result.amount, 110);
    }

    // --- Active-edit → dial refresh (Flow-3) --------------------------------
    void activeEditRefreshesDial() {
        auto* c = make();
        dial.recipeId = 7;
        deliverEdit(c, 7, coffeeRow(7, "3.2"));
        QCOMPARE(dial.grind, QString("3.2"));
        QCOMPARE(dial.grindWrites, 1);
    }

    void activeEditPushesRpmWhenPositive() {
        auto* c = make();
        dial.recipeId = 7;
        deliverEdit(c, 7, coffeeRow(7, "3.2", 950));
        QCOMPARE(dial.grind, QString("3.2"));
        QCOMPARE(dial.rpm, 950);
    }

    // --- Inactive recipe: no dial push --------------------------------------
    void inactiveRecipeUpdateDoesNotTouchDial() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeUpdated(99, true);         // not the active recipe
        QVERIFY(store.reads.isEmpty());       // no re-read armed
        c->onRecipeReady(99, coffeeRow(99, "9.9"));  // and if a stray read lands
        QCOMPARE(dial.grindWrites, 0);
    }

    // --- Non-edit reads (startup/relink/prefill): no dial push --------------
    void onlyRestoreAndSteamEditsReapplyThePitcher() {
        auto* c = make();
        dial.recipeId = 7;
        auto row = coffeeRow(7, "3.2");
        row["steamJson"] = R"({"pitcherName":"Large","waitForShot":true})";
        c->onRecipeReady(7, row);
        QCOMPARE(effects.steamApplies, 1);
        row["steamJson"] = QString();
        deliverEdit(c, 7, row);
        QCOMPARE(effects.steamApplies, 2);
        row["name"] = "Weekend";
        deliverEdit(c, 7, row);
        QCOMPARE(effects.steamApplies, 2);
        QCOMPARE(effects.activeRecipeChangedEmits, 3);
    }

    void nonEditReadDoesNotRefreshDial() {
        auto* c = make();
        dial.recipeId = 7;
        // A plain recipeReady with NO preceding recipeUpdated (startup restore,
        // relink refresh) must not arm the Flow-3 refresh.
        c->onRecipeReady(7, coffeeRow(7, "5.0"));
        QCOMPARE(dial.grindWrites, 0);
        // The cache + dose rung + emit still happen (that is the restore).
        QCOMPARE(dial.setActiveRecipeCalls, 1);
        QCOMPARE(effects.activeRecipeChangedEmits, 1);
    }

    // --- Grind-less drink type / empty grind: no dial push ------------------
    void teaRecipeEditLeavesDialUntouched() {
        auto* c = make();
        dial.recipeId = 7;
        QVariantMap tea = coffeeRow(7, "3.2");
        tea.insert("drinkType", "tea");          // grind-less
        tea.insert("profileTitle", QString());   // tea is profile-less
        deliverEdit(c, 7, tea);
        QCOMPARE(dial.grindWrites, 0);
        QCOMPARE(effects.temperatureResets + effects.yieldResets, 0);  // nor the espresso setup it never designed
    }

    // Changed to hot water only: the yield and temperature it had armed are no longer
    // its to set, so the setup goes back to the bag and the profile.
    void losingItsProfileHandsTheBrewBack() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeReady(7, coffeeRow(7, "3.2"));
        QCOMPARE(effects.temperatureResets + effects.yieldResets, 0);
        QVariantMap hotWater = coffeeRow(7, "3.2");
        hotWater.insert("drinkType", "tea");
        hotWater.insert("profileTitle", QString());
        deliverEdit(c, 7, hotWater);
        QCOMPARE(effects.temperatureResets, 1);
        QCOMPARE(effects.yieldResets, 1);
    }

    void emptyGrindEditLeavesDialUntouched() {
        auto* c = make();
        dial.recipeId = 7;
        deliverEdit(c, 7, coffeeRow(7, QString()));  // empty grind
        QCOMPARE(dial.grindWrites, 0);
    }

    // --- The edit-refresh flag is cleared on switch/deactivate --------------
    void refreshFlagClearedOnSwitch() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeUpdated(7, true);     // arms the refresh flag + a re-read
        c->onActivationStarting();       // a switch arrives before the re-read
        // The now-stale re-read lands: it must NOT push a grind onto the dial.
        c->onRecipeReady(7, coffeeRow(7, "8.8"));
        QCOMPARE(dial.grindWrites, 0);
    }

    void refreshFlagClearedOnDeactivate() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeUpdated(7, true);      // arms the flag
        c->clearSelfWriteState();         // deactivate's first step
        c->onRecipeReady(7, coffeeRow(7, "8.8"));
        QCOMPARE(dial.grindWrites, 0);
    }

    // --- Echo-guard: no loop, no drift (even on a failed stamp) -------------
    void stampIncrementsCounterAndEchoIsSwallowed() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeReady(7, coffeeRow(7, "3.0"));  // seed the cache
        const qsizetype readsBefore = store.reads.size();
        // A dial edit stamps the recipe (counter -> 1).
        c->stampActiveRecipe(/*applying=*/false, "grindPinned", QString("4.0"));
        QCOMPARE(store.updates.size(), 1);
        // Its recipeUpdated echo must be swallowed: no re-read, no refresh.
        c->onRecipeUpdated(7, true);
        QCOMPARE(store.reads.size(), readsBefore);   // no new read armed
    }

    void failedStampEchoStillDecrements() {
        // The echo-guard must decrement even on a FAILED stamp, or the leaked
        // count swallows the NEXT external edit's refresh (see
        // RecipeWiringController::onRecipeUpdated).
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeReady(7, coffeeRow(7, "3.0"));
        c->stampActiveRecipe(false, "grindPinned", QString("4.0"));  // counter -> 1
        c->onRecipeUpdated(7, /*success=*/false);                    // failed stamp echo
        // Now a genuine external edit must still refresh.
        const qsizetype readsBefore = store.reads.size();
        c->onRecipeUpdated(7, true);
        QCOMPARE(store.reads.size(), readsBefore + 1);  // refresh armed, not swallowed
    }

    void equalValueStampDoesNotWrite() {
        // The equality guard: a dial-refresh re-entering as a dial-changed event
        // (the cache already holds the value) issues no further store update.
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeReady(7, coffeeRow(7, "3.0"));
        c->stampActiveRecipe(false, "grindPinned", QString("3.0"));  // same as cache
        QCOMPARE(store.updates.size(), 0);  // no loop
    }

    void stampNoOpWhileApplying() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeReady(7, coffeeRow(7, "3.0"));
        c->stampActiveRecipe(/*applying=*/true, "grindPinned", QString("4.0"));
        QCOMPARE(store.updates.size(), 0);
    }

    // --- Deactivate-if-empty / archived / diverged on re-read ---------------
    void emptyRowDeactivates() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeReady(7, QVariantMap());
        QCOMPARE(effects.plainDeactivates, 1);
        QCOMPARE(dial.setActiveRecipeCalls, 0);  // never got to the cache
    }

    void archivedRowDeactivates() {
        auto* c = make();
        dial.recipeId = 7;
        QVariantMap row = coffeeRow(7, "3.0");
        row.insert("archived", true);
        c->onRecipeReady(7, row);
        QCOMPARE(effects.plainDeactivates, 1);
    }

    void profileDivergenceDeactivates() {
        auto* c = make();
        dial.recipeId = 7;
        state.title = "Some Other Profile";   // loaded profile != recipe's
        c->onRecipeReady(7, coffeeRow(7, "3.0"));
        QCOMPARE(effects.profileDivergenceDeactivates, 1);
        QCOMPARE(dial.setActiveRecipeCalls, 0);  // before the cache assignment
    }

    void pitcherDivergenceDeactivates() {
        auto* c = make();
        dial.recipeId = 7;
        state.steamDiverges = true;
        c->onRecipeReady(7, coffeeRow(7, "3.0"));
        QCOMPARE(effects.ingredientDivergenceDeactivates, 1);
        QVERIFY(effects.lastIngredientPitcherGone);  // pitcher, not vessel
    }

    void vesselDivergenceDeactivates() {
        auto* c = make();
        dial.recipeId = 7;
        state.vesselDiverges = true;   // pitcher ok, vessel gone
        c->onRecipeReady(7, coffeeRow(7, "3.0"));
        QCOMPARE(effects.ingredientDivergenceDeactivates, 1);
        QVERIFY(!effects.lastIngredientPitcherGone);  // vessel wording
    }

    // --- Deactivate-on-ingredient-swap decisions ----------------------------
    void bagSwapDeactivates() {
        auto* c = make();
        dial.recipeId = 7;
        QVariantMap row = coffeeRow(7, "3.0");
        row.insert("bagId", 5);
        c->onRecipeReady(7, row);         // resolvedBagId defaults from dial.bagId (-1)
        dial.bagId = 99;                  // user switched to a different bag
        QVERIFY(c->shouldDeactivateOnBagChange(/*applying=*/false));
    }

    void bagSwapToOwnBagDoesNotDeactivate() {
        auto* c = make();
        dial.recipeId = 7;
        dial.bagId = 5;
        QVariantMap row = coffeeRow(7, "3.0");
        row.insert("bagId", 5);
        c->onRecipeReady(7, row);  // resolvedBagId = 5
        // Dial still on bag 5 (the recipe's own bag) — no deactivate.
        QVERIFY(!c->shouldDeactivateOnBagChange(false));
    }

    void bagSwapWhileApplyingDoesNotDeactivate() {
        auto* c = make();
        dial.recipeId = 7;
        QVariantMap row = coffeeRow(7, "3.0");
        row.insert("bagId", 5);
        c->onRecipeReady(7, row);
        dial.bagId = 99;
        QVERIFY(!c->shouldDeactivateOnBagChange(/*applying=*/true));
    }

    void bagSwapWithNoBeanLinkDoesNotDeactivate() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeReady(7, coffeeRow(7, "3.0"));  // no bagId / bean fields
        dial.bagId = 99;
        QVERIFY(!c->shouldDeactivateOnBagChange(false));
    }

    void equipmentSwapDeactivates() {
        auto* c = make();
        dial.recipeId = 7;
        QVariantMap row = coffeeRow(7, "3.0");
        row.insert("equipmentId", 3);
        c->onRecipeReady(7, row);
        dial.equipmentId = 8;  // different grinder package
        QVERIFY(c->shouldDeactivateOnEquipmentChange(false));
    }

    void equipmentSwapToOwnDoesNotDeactivate() {
        auto* c = make();
        dial.recipeId = 7;
        dial.equipmentId = 3;
        QVariantMap row = coffeeRow(7, "3.0");
        row.insert("equipmentId", 3);
        c->onRecipeReady(7, row);
        QVERIFY(!c->shouldDeactivateOnEquipmentChange(false));
    }

    void profileSwapDeactivates() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeReady(7, coffeeRow(7, "3.0"));  // profile "D-Flow / Q"
        QVERIFY(c->shouldDeactivateOnProfileChange("Different Profile"));
        QVERIFY(!c->shouldDeactivateOnProfileChange("D-Flow / Q"));
    }

    // The live pitcher check is tested in tst_recipestorage; this pins that the
    // pitcher watcher consults it, and not while activation is applying the
    // recipe's values.
    void pitcherSwapFollowsItsCheck() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeReady(7, coffeeRow(7, "3.0"));
        QVERIFY(!c->shouldDeactivateOnPitcherChange(false));
        state.vesselDiverges = true;
        QVERIFY(!c->shouldDeactivateOnPitcherChange(false));
        state.steamDiverges = true;
        QVERIFY(c->shouldDeactivateOnPitcherChange(false));
        QVERIFY(!c->shouldDeactivateOnPitcherChange(/*applying=*/true));
    }

    // Only deleting the profile the recipe names deactivates it. A profile-less
    // (tea) recipe names no profile, so no deletion touches it — the case
    // !profileDiverged would get wrong.
    void profileDeletionDeactivatesOnlyTheNamedProfile() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeReady(7, coffeeRow(7, "3.0"));  // names "D-Flow / Q"
        QVERIFY(c->shouldDeactivateOnProfileDeleted(false, "D-Flow / Q"));
        QVERIFY(!c->shouldDeactivateOnProfileDeleted(false, "Some Other Profile"));
        QVERIFY(!c->shouldDeactivateOnProfileDeleted(/*applying=*/true, "D-Flow / Q"));

        QVariantMap tea = coffeeRow(8, "");
        tea.insert("drinkType", "tea");
        tea.insert("profileTitle", "");
        dial.recipeId = 8;
        c->onRecipeReady(8, tea);
        QVERIFY(!c->shouldDeactivateOnProfileDeleted(false, "D-Flow / Q"));
    }

    // --- rpm-clear parity limitation (recorded, pinned) ---------------------
    void zeroingRpmDoesNotClearDialRpm() {
        // Documented parity with activation: editing rpm to 0 does NOT push 0
        // onto the dial (the `rpm > 0` guard). The test pins current behavior so
        // a future fix is deliberate (spec scenario).
        auto* c = make();
        dial.recipeId = 7;
        dial.rpm = 850;                      // a prior rpm on the dial
        deliverEdit(c, 7, coffeeRow(7, "3.2", /*rpm=*/0));
        QCOMPARE(dial.rpm, 850);             // retained, not cleared to 0
        QCOMPARE(dial.rpmWrites, 0);
    }

    // --- Ordering: dose, then the brew reset, then the grind push -----------
    // The reset arms a ratio over the dose and reads the recipe, so both are the edit's.
    void editAppliesDoseThenBrewThenGrind() {
        auto* c = make();
        dial.recipeId = 7;
        QStringList seq;
        dial.seq = &seq;
        effects.seq = &seq;
        QString recipeAtReset;
        effects.onApplyOverrides = [&] { recipeAtReset = c->activeRecipe().value("name").toString(); };
        auto row = coffeeRow(7, "3.2");
        row.insert("name", "Edited");
        deliverEdit(c, 7, row);
        QCOMPARE(recipeAtReset, QStringLiteral("Edited"));
        QCOMPARE(effects.temperatureResets, 1);
        QCOMPARE(effects.yieldResets, 1);
        QCOMPARE(dial.grindWrites, 1);
        QCOMPARE(effects.steamApplies, 1);
        QCOMPARE(seq, (QStringList{QStringLiteral("dose"), QStringLiteral("brew"), QStringLiteral("grind")}));
    }

    // A rename must not undo a dose or yield the user dialed.
    void anEditReachesTheSetupOnlyWithWhatItChanged() {
        auto* c = make();
        dial.recipeId = 7;
        auto row = coffeeRow(7, "3.2");
        c->onRecipeReady(7, row);
        QVERIFY(dial.doses.isEmpty());       // a restore keeps the persisted dose
        row["name"] = "Weekend";
        deliverEdit(c, 7, row);
        QVERIFY(dial.doses.isEmpty());
        QCOMPARE(effects.brewReads, 2);
        QCOMPARE(effects.temperatureResets + effects.yieldResets, 0);

        row["doseG"] = 19.5;
        deliverEdit(c, 7, row);
        QCOMPARE(dial.doses, QVector<double>{19.5});
        QCOMPARE(effects.temperatureResets + effects.yieldResets, 0);

        row["yieldMode"] = "absolute";
        row["yieldValue"] = 44.0;
        deliverEdit(c, 7, row);
        QCOMPARE(effects.yieldResets, 1);
        QCOMPARE(effects.temperatureResets, 0);

        row["tempOffsetC"] = 2.0;
        deliverEdit(c, 7, row);
        QCOMPARE(dial.doses.size(), 1);
        QCOMPARE(effects.temperatureResets, 1);
        QCOMPARE(effects.yieldResets, 1);
    }

    // --- Bug B2: the re-read's dose rung uses the freshly-read row -----------
    void reReadArmsDoseRungFromEditedRow() {
        auto* c = make();
        dial.recipeId = 7;
        QVariantMap row = coffeeRow(7, "3.2");
        row.insert("doseG", 19.5);           // the edit changed the dose
        deliverEdit(c, 7, row);
        QCOMPARE(dial.setActiveRecipeCalls, 1);
        QCOMPARE(dial.lastSetActiveRecipeId, 7);
        QCOMPARE(dial.lastSetActiveRecipeDose, 19.5);  // from the edited row
    }

    // --- A plain re-read reports the row; only an edit resets the brew -------
    void reReadReportsTheRowWithoutResettingTheBrew() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeReady(7, coffeeRow(7, "3.0"));
        QCOMPARE(effects.brewReads, 1);
        QCOMPARE(effects.temperatureResets + effects.yieldResets, 0);
    }

    // --- Request-scoped (web) edits: snapshot, then recipeChanged ------------
    void snapshotEditRefreshesWithoutReRead() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeChangedWithSnapshot(7, coffeeRow(7, "3.4"));
        c->onRecipeChanged(7);
        QCOMPARE(dial.grind, QString("3.4"));
        QCOMPARE(dial.grindWrites, 1);
        QVERIFY(store.reads.isEmpty());
    }

    // A snapshot suppresses only the notice that follows it. If it suppressed
    // more, every later web edit of this recipe would leave the dial stale.
    void snapshotSuppressesOnlyItsOwnNotice() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeChangedWithSnapshot(7, coffeeRow(7, "3.4"));
        c->onRecipeChanged(7);
        c->onRecipeChanged(7);
        QCOMPARE(store.reads, QVector<qint64>{7});
        c->onRecipeReady(7, coffeeRow(7, "3.6"));
        QCOMPARE(dial.grind, QString("3.6"));
    }

    // An edit's re-read still in flight when a snapshot lands must not push
    // the dial a second time: the snapshot consumed the refresh.
    void snapshotConsumesPendingEditRefresh() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeUpdated(7, true);
        c->onRecipeChangedWithSnapshot(7, coffeeRow(7, "3.4"));
        c->onRecipeChanged(7);
        c->onRecipeReady(7, coffeeRow(7, "3.4"));
        QCOMPARE(dial.grindWrites, 1);
    }

    void snapshotForInactiveRecipeIsIgnored() {
        auto* c = make();
        dial.recipeId = 7;
        c->onRecipeChangedWithSnapshot(99, coffeeRow(99, "9.9"));
        c->onRecipeChanged(99);
        QCOMPARE(dial.grindWrites, 0);
        QCOMPARE(dial.setActiveRecipeCalls, 0);
        QVERIFY(store.reads.isEmpty());
    }

    // --- External bag/equipment mutators (relink / package fork) ------------
    void bagLinkMutatorFollowsSuccessor() {
        auto* c = make();
        dial.recipeId = 7;
        QVariantMap row = coffeeRow(7, "3.0");
        row.insert("bagId", 5);
        c->onRecipeReady(7, row);
        c->updateActiveRecipeBagLink(42);
        QCOMPARE(c->activeRecipe().value("bagId").toLongLong(), qint64(42));
        QCOMPARE(c->activeRecipe().value("resolvedBagId").toLongLong(), qint64(42));
    }

    // Deleting the active recipe's bag unlinks it: the dial dropping that bag
    // must not then read as a bag swap that deactivates the recipe.
    void bagDeleteClearsTheLinkWithoutDeactivating() {
        auto* c = make();
        dial.recipeId = 7;
        dial.bagId = 5;
        QVariantMap row = coffeeRow(7, "3.0");
        row.insert("bagId", 5);
        c->onRecipeReady(7, row);
        QVERIFY(!c->clearActiveRecipeBagLink(6));
        QVERIFY(c->clearActiveRecipeBagLink(5));
        QCOMPARE(c->activeRecipe().value("bagId").toLongLong(), qint64(0));
        dial.bagId = -1;
        QVERIFY(!c->shouldDeactivateOnBagChange(false));
    }

    void equipmentMutatorFollowsFork() {
        auto* c = make();
        dial.recipeId = 7;
        QVariantMap row = coffeeRow(7, "3.0");
        row.insert("equipmentId", 3);
        c->onRecipeReady(7, row);
        c->updateActiveRecipeEquipmentId(8);
        QCOMPARE(c->activeRecipe().value("equipmentId").toLongLong(), qint64(8));
    }
};

QTEST_MAIN(tst_RecipeWiringController)
#include "tst_recipewiringcontroller.moc"
