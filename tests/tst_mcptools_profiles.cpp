#include <QtTest>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTemporaryDir>

#include "mocks/McpTestFixture.h"
#include "messagecapture.h"
#include "ble/protocol/de1characteristics.h"
#include "profile/profileparams.h"
#include "core/settings_brew.h"

using namespace DE1::Characteristic;

// Forward declaration — implemented in mcptools_profiles.cpp
class ProfileManager;
class McpToolRegistry;
class Settings;
void registerProfileTools(McpToolRegistry* registry, ProfileManager* profileManager);

// Test MCP profile tools against ProfileManager + MockTransport.
// Critical regression: profiles_edit_params must trigger BLE upload (PR Kulitorum/Decenza#561).

class tst_McpToolsProfiles : public QObject {
    Q_OBJECT

private slots:
    // `dose` has always been an accepted edit_params field. It used to write
    // ProfileParams::dose, which lived in the recipe block and was read by nothing.
    // With that field gone it must not fall through to the unrecognised-key path —
    // reporting IGNORED is the one outcome the redirect exists to prevent.
    void editParamsDoseWritesTheRecommendedDose() {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadDFlowProfile(f, "D-Flow / Dose", 36.0, 93.0, /*withInfuse=*/true);

        const QJsonObject r = f.callTool("profiles_edit_params",
                                         QJsonObject{{"dose", 20.5}, {"confirmed", true}});
        QVERIFY2(!r.contains("ignoredFields"),
                 qPrintable(QStringLiteral("dose was reported ignored: ")
                            + QJsonDocument(r).toJson(QJsonDocument::Compact)));
        QVERIFY(r.value("success").toBool());
        QCOMPARE(f.profileManager.profileRecommendedDose(), 20.5);
        QVERIFY2(f.profileManager.profileHasRecommendedDose(),
                 "a dose was stored without enabling it, so nothing would read it");
    }

    // `dose` is the one spelling on EVERY editor type (dose-source-precedence).
    // The advanced branch used to accept `recommended_dose` too, straight
    // through the profile map, which is where the two-spelling collision came
    // from. Removing the second spelling retires the collision; adjudicating it
    // was the previous attempt, and it stored a dose with the recommendation
    // left DISABLED — `dose` is set-and-enable, `recommended_dose` set-only.
    void doseAppliesOnAnAdvancedProfile() {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadAdvancedProfile(f, "Advanced Dose");
        QCOMPARE(f.profileManager.currentEditorType(), QString("advanced"));

        const QJsonObject r = f.callTool("profiles_edit_params",
                                         QJsonObject{{"dose", 20.5}, {"confirmed", true}});

        QVERIFY(r.value("success").toBool());
        QVERIFY2(!r.contains("retiredFields"), "nothing retired was sent");
        QCOMPARE(f.profileManager.profileRecommendedDose(), 20.5);
        QVERIFY2(f.profileManager.profileHasRecommendedDose(),
                 "a dose was stored on an advanced profile without enabling it");
    }

    void aRetiredDoseSpellingIsReportedNotApplied() {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadAdvancedProfile(f, "Advanced Retired");
        // Not pre-set through setCurrentProfileRecommendedDose: that marks the
        // profile modified, which would make the "did the rejected edit dirty
        // it?" assertion below vacuous.
        const double doseBefore = f.profileManager.profileRecommendedDose();
        QVERIFY2(!qFuzzyCompare(1.0 + doseBefore, 1.0 + 22.0),
                 "the value under test matches the loaded one — the assertion proves nothing");
        QVERIFY2(!f.profileManager.isProfileModified(),
                 "a freshly loaded profile is already modified — fix the fixture, not the check");

        const QJsonObject r = f.callTool(
            "profiles_edit_params",
            QJsonObject{{"recommended_dose", 22.0}, {"has_recommended_dose", true},
                        {"confirmed", true}});

        // Silently applying them is what this replaces — on the advanced branch
        // the map loop would otherwise still push both straight onto the profile.
        QCOMPARE(f.profileManager.profileRecommendedDose(), doseBefore);
        const QJsonArray retired = r.value("retiredFields").toArray();
        QCOMPARE(retired.size(), 2);
        QVERIFY(retired.contains(QJsonValue(QStringLiteral("recommended_dose"))));
        QVERIFY(retired.contains(QJsonValue(QStringLiteral("has_recommended_dose"))));

        // Every key in the call was retired, so NOTHING was applied. Reporting
        // success here — with a message telling the caller to profiles_save —
        // would be a lie that also dirties the loaded profile, because the
        // upload runs on the way out.
        QVERIFY2(!r.value("success").toBool(),
                 "a call that changed nothing reported success");
        QVERIFY2(r.value("error").toString().contains(QStringLiteral("'dose'")),
                 "the caller was told a field was retired without being told what replaced it");
        QVERIFY2(!f.profileManager.isProfileModified(),
                 "a fully rejected edit dirtied the loaded profile");
    }

    // A rejected spelling must not silence the rest of the call, and the caveat
    // has to reach `message` — a client that reads only success + message would
    // otherwise be told a clean "Profile updated" for a call that dropped an
    // argument.
    void aRetiredSpellingIsReportedOnParamsEditorsToo() {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadDFlowProfile(f, "D-Flow / Retired Reported", 36.0, 93.0, /*withInfuse=*/true);

        const QJsonObject r = f.callTool(
            "profiles_edit_params",
            QJsonObject{{"dose", 20.5}, {"recommended_dose", 22.0}, {"confirmed", true}});

        QVERIFY(r.value("success").toBool());
        QCOMPARE(r.value("retiredFields").toArray().size(), 1);
        QVERIFY2(r.value("message").toString().contains(QStringLiteral("recommended_dose")),
                 "the retired spelling was reported only in a sibling key");
    }

    // Read as 0, it would clear the recommendation and report success.
    void aNonNumericDoseIsRejectedRatherThanClearingTheRecommendation() {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadDFlowProfile(f, "D-Flow / String Dose", 36.0, 93.0, /*withInfuse=*/true);
        f.profileManager.setCurrentProfileRecommendedDose(19.0);

        const QJsonObject r = f.callTool(
            "profiles_edit_params",
            QJsonObject{{"dose", QStringLiteral("heavy")}, {"confirmed", true}});

        QVERIFY2(!r.value("success").toBool(), "an unparseable dose was accepted");
        QCOMPARE(f.profileManager.profileRecommendedDose(), 19.0);
        QVERIFY(f.profileManager.profileHasRecommendedDose());

        const QJsonObject ok = f.callTool(
            "profiles_edit_params",
            QJsonObject{{"dose", QStringLiteral("18")}, {"confirmed", true}});
        QVERIFY(ok.value("success").toBool());
        QCOMPARE(f.profileManager.profileRecommendedDose(), 18.0);
    }

    // Out of range is legal input handled by clamping, but the caller has to be
    // told — echoing success with no note reads as "stored 150".
    void anOutOfRangeDoseIsClampedAndSaidSo() {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadDFlowProfile(f, "D-Flow / Clamped Dose", 36.0, 93.0, /*withInfuse=*/true);

        const QJsonObject r = f.callTool(
            "profiles_edit_params", QJsonObject{{"dose", 150.0}, {"confirmed", true}});

        QVERIFY(r.value("success").toBool());
        QCOMPARE(f.profileManager.profileRecommendedDose(), 100.0);
        QCOMPARE(r.value("adjustedFields").toArray().size(), 1);
        QVERIFY(r.value("adjustedNote").toString().contains(QStringLiteral("100")));
    }

    // The retired names losing does not cost `dose` its effect in the same call.
    void doseStillAppliesAlongsideARetiredSpelling() {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadDFlowProfile(f, "D-Flow / One Spelling", 36.0, 93.0, /*withInfuse=*/true);

        const QJsonObject r = f.callTool(
            "profiles_edit_params",
            QJsonObject{{"dose", 20.5}, {"recommended_dose", 22.0}, {"confirmed", true}});

        QCOMPARE(f.profileManager.profileRecommendedDose(), 20.5);
        QVERIFY(f.profileManager.profileHasRecommendedDose());
        QVERIFY2(!r.contains("ignoredFields"),
                 "the retired spelling leaked into the unrecognised-field path");
    }

    void doseOfZeroClearsTheRecommendation() {
        // Tests the rule where it lives rather than through the MCP round-trip: an
        // earlier version drove this via profiles_edit_params and did not
        // discriminate — it passed with the zero-clearing removed, so it was
        // asserting nothing. The MCP path for `dose` is covered by
        // editParamsDoseWritesTheRecommendedDose above.
        //
        // Storing 0 with the flag on would be a recommendation of zero grams, which
        // reaches dialing_get_context and the AI advisor and contradicts the .tcl
        // importer's reading of de1app's 0 as "not set".
        McpTestFixture f;
        loadDFlowProfile(f, "D-Flow / Zero Dose", 36.0, 93.0, /*withInfuse=*/true);

        f.profileManager.setCurrentProfileRecommendedDose(19.0);
        QVERIFY(f.profileManager.profileHasRecommendedDose());
        QCOMPARE(f.profileManager.profileRecommendedDose(), 19.0);

        f.profileManager.setCurrentProfileRecommendedDose(0.0);
        QVERIFY2(!f.profileManager.profileHasRecommendedDose(),
                 "a dose of 0 was stored as a recommendation of zero grams");
    }

    void getParamsReportsTheDoseWithItsFlag() {
        // Every profile holds 18 g whether one was set or not, so a bare figure
        // would tell an AI there is a recommendation when there is not.
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadDFlowProfile(f, "D-Flow / Dose Read", 36.0, 93.0, /*withInfuse=*/true);

        QJsonObject r = f.callTool("profiles_get_params", QJsonObject{});
        QVERIFY(r.contains("recommendedDoseG"));
        QVERIFY2(r.contains("hasRecommendedDose"),
                 "the dose was reported without the flag saying whether it is real");
        QCOMPARE(r.value("hasRecommendedDose").toBool(), false);

        f.callTool("profiles_edit_params", QJsonObject{{"dose", 21.0}, {"confirmed", true}});
        r = f.callTool("profiles_get_params", QJsonObject{});
        QCOMPARE(r.value("hasRecommendedDose").toBool(), true);
        QCOMPARE(r.value("recommendedDoseG").toDouble(), 21.0);
    }

    // The pair is reported on the ADVANCED branch too. It used to be skipped
    // there, on the grounds that the profile-JSON spread already carried
    // `recommended_dose` / `has_recommended_dose` and those were the spellings
    // its edit path accepted. No editor type accepts either raw name now, so
    // the reason is gone and the asymmetry with it.
    void getParamsReportsTheDoseOnAdvancedToo() {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadAdvancedProfile(f, "Advanced Dose Read");
        f.profileManager.setCurrentProfileRecommendedDose(20.0);

        const QJsonObject r = f.callTool("profiles_get_params", QJsonObject{});
        QCOMPARE(r.value("editorType").toString(), QString("advanced"));
        QCOMPARE(r.value("hasRecommendedDose").toBool(), true);
        QCOMPARE(r.value("recommendedDoseG").toDouble(), 20.0);
    }

    void init() { QTest::failOnWarning(); }

    // ===== profiles_list =====

    void profilesListReturnsArray()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);

        QJsonObject result = f.callTool("profiles_list", {});
        QVERIFY(result.contains("profiles"));
        QVERIFY(result["profiles"].isArray());
        QVERIFY(result.contains("count"));

        bool builtInReadOnly = false;
        for (const QJsonValue& profile : result["profiles"].toArray())
            if (profile["filename"].toString() == "default")
                builtInReadOnly = profile["readOnly"].toBool();
        QVERIFY(builtInReadOnly);
    }

    // The schema's own spelling takes effect, and a field the editor drops is not success.
    void editAdvancedReadsItsSchemaAndReportsTheRest()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadAdvancedProfile(f, "Advanced Edit");

        QJsonObject result = f.callTool("profiles_edit_params", {{"targetWeight", 41.0}, {"pourFlow", 2.0}});
        QVERIFY(result["success"].toBool());
        QCOMPARE(f.profileManager.profileTargetWeight(), 41.0);
        QCOMPARE(result["ignoredFields"].toArray(), QJsonArray{"pourFlow"});

        result = f.callTool("profiles_edit_params", {{"targetVolume", 55.0}});
        QVERIFY(result["success"].toBool());
        QCOMPARE(f.profileManager.currentProfile().targetVolume(), 55.0);

        // The machine brews the frames, so they move with the profile's temperature.
        const double frameC = f.profileManager.currentProfile().steps().first().temperature;
        const double profileC = f.profileManager.currentProfile().espressoTemperature();
        result = f.callTool("profiles_edit_params", {{"espresso_temperature", profileC + 2.0}});
        QVERIFY(result["success"].toBool());
        QCOMPARE(f.profileManager.currentProfile().espressoTemperature(), profileC + 2.0);
        QCOMPARE(f.profileManager.currentProfile().steps().first().temperature, frameC + 2.0);
        QVERIFY(f.callTool("profiles_edit_params", {{"espresso_temperature", 300.0}}).contains("error"));
        const QJsonValue steps = f.callTool("profiles_get_params", {})["steps"];
        // Steps sent back unchanged move with it too.
        result = f.callTool("profiles_edit_params", {{"espresso_temperature", profileC}, {"steps", steps}});
        QVERIFY(result["success"].toBool());
        QCOMPARE(f.profileManager.currentProfile().steps().first().temperature, frameC);
        f.callTool("profiles_edit_params", {{"espresso_temperature", profileC + 2.0}});
        QVERIFY(f.callTool("profiles_edit_params", {{"espresso_temperature", 300.0}, {"steps", steps}})["error"]
                    .toString().contains("espresso_temperature"));
        QCOMPARE(f.profileManager.currentProfile().espressoTemperature(), profileC + 2.0);

        result = f.callTool("profiles_edit_params", {{"pourFlow", 2.0}});
        QVERIFY(!result["success"].toBool());
        QVERIFY(result["error"].toString().contains("pourFlow"));

        // Every editor's parameters share one struct, so the field exists there too.
        loadDFlowProfile(f, "D-Flow / Test", 36.0, 93.0, /*withInfuse=*/true);
        result = f.callTool("profiles_edit_params", {{"pourFlow", 2.5}, {"holdFlow", 1.0}, {"editorType", "flow"}});
        QVERIFY(result["success"].toBool());
        QCOMPARE(result["ignoredFields"].toArray(), (QJsonArray{"editorType", "holdFlow"}));
        QCOMPARE(f.profileManager.currentEditorType(), QStringLiteral("dflow"));
    }

    // ===== profiles_get_active =====

    void profilesGetActiveReturnsFilename()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadDFlowProfile(f, "D-Flow / Test", 36.0, 93.0, /*withInfuse=*/true);

        QJsonObject result = f.callTool("profiles_get_active", {});
        QVERIFY(!result.contains("error"));
        QVERIFY(result.contains("filename"));
        QVERIFY(result.contains("targetWeightG"));
        QCOMPARE(result["targetWeightG"].toDouble(), 36.0);
    }

    // ===== profiles_get_params =====

    void profilesGetParamsReturnsDFlowFields()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadDFlowProfile(f, "D-Flow / Test", 36.0, 93.0, /*withInfuse=*/true);

        QJsonObject result = f.callTool("profiles_get_params", {});
        QCOMPARE(result["editorType"].toString(), QString("dflow"));
        QVERIFY(result.contains("fillTemperature"));
        QVERIFY(result.contains("pourFlow"));
        QVERIFY(result.contains("targetWeight"));
    }

    void profilesGetParamsReturnsAdvancedFields()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadAdvancedProfile(f);

        QJsonObject result = f.callTool("profiles_get_params", {});
        QCOMPARE(result["editorType"].toString(), QString("advanced"));
        QVERIFY(result.contains("steps"));
    }

    // ===== profiles_edit_params — PR Kulitorum/Decenza#561 regression test =====

    void editParamsDFlowTriggersBleUpload()
    {
        // The critical test: editing profile params must write frames to BLE.
        // PR Kulitorum/Decenza#561 was a regression where this path silently stopped uploading.
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadDFlowProfile(f, "D-Flow / Test", 36.0, 93.0, /*withInfuse=*/true);
        f.transport.clearWrites();

        QJsonObject args;
        args["targetWeight"] = 40.0;
        args["pourFlow"] = 2.5;
        // The edit clears the overrides, so a currentProfileChanged listener must see
        // the new generation to re-seed the active recipe's.
        const quint64 generation = f.profileManager.brewLoadGeneration();
        quint64 seen = generation;
        connect(&f.profileManager, &ProfileManager::currentProfileChanged, this,
                [&] { seen = f.profileManager.brewLoadGeneration(); });
        QJsonObject result = f.callTool("profiles_edit_params", args);
        QVERIFY(seen != generation);

        QVERIFY(result["success"].toBool());
        QCOMPARE(result["editorType"].toString(), QString("dflow"));

        // Verify BLE writes occurred (HEADER_WRITE + FRAME_WRITE)
        auto headerWrites = f.writesTo(HEADER_WRITE);
        auto frameWrites = f.writesTo(FRAME_WRITE);
        QVERIFY2(!headerWrites.isEmpty(), "profiles_edit_params must write shot header to BLE");
        QVERIFY2(!frameWrites.isEmpty(), "profiles_edit_params must write shot frames to BLE");
    }

    void advancedStepsAreValidatedBeforeAnyEdit()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadAdvancedProfile(f);
        const auto before = f.callTool("profiles_get_params", {});
        const auto steps = before["steps"].toArray();
        QCOMPARE(steps.size(), 1);
        f.transport.clearWrites();

        const auto edit = [&](const QJsonArray& frames) {
            return f.callTool("profiles_edit_params", QJsonObject{
                {"confirmed", true}, {"dose", 18.0}, {"steps", frames}});
        };
        QVERIFY(edit({QJsonObject{{"seconds", 15.0}}}).contains("error"));
        auto frame = steps.first().toObject();
        frame.remove("name");
        QVERIFY(edit({frame}).value("error").toString().contains("steps[0].name"));
        frame["name"] = 42;
        QVERIFY(edit({frame}).value("error").toString().contains("steps[0].name"));
        frame["name"] = "";
        frame.remove("temperature");
        QVERIFY(edit({frame}).value("error").toString().contains("temperature"));
        frame = steps.first().toObject();
        frame["flow"] = "fast";
        QVERIFY(edit({steps.first(), frame}).value("error").toString().contains("steps[1].flow"));
        frame["flow"] = 0.0;
        frame.remove("exit_pressure_over");
        QVERIFY(edit({frame}).contains("error"));
        QCOMPARE(f.callTool("profiles_get_params", {}), before);
        QVERIFY(f.writesTo(HEADER_WRITE).isEmpty());
        QVERIFY(f.writesTo(FRAME_WRITE).isEmpty());

        frame["exit_pressure_over"] = 4.0;
        frame.remove("exit_weight");
        frame["name"] = "";
        // Unnamed frames are editable in Decenza but can trigger a Decaid portability warning.
        ScopedWarningFilter unnamedFrame("Decaid.*step\\[0\\] missing 'name' \\| profile:");
        QVERIFY(edit({frame}).value("success").toBool());
        const auto updated = f.callTool("profiles_get_params", {})["steps"].toArray();
        QCOMPARE(updated.size(), 1);
        QCOMPARE(updated.first().toObject().value("name"), QJsonValue(QStringLiteral("")));
        QVERIFY(!f.writesTo(FRAME_WRITE).isEmpty());
    }

    void editParamsAdvancedTriggersBleUpload()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadAdvancedProfile(f);
        f.transport.clearWrites();

        QJsonObject args;
        args["espresso_temperature"] = 95.0;
        const quint64 generation = f.profileManager.brewLoadGeneration();
        quint64 seen = generation;
        connect(&f.profileManager, &ProfileManager::currentProfileChanged, this,
                [&] { seen = f.profileManager.brewLoadGeneration(); });
        QJsonObject result = f.callTool("profiles_edit_params", args);
        QVERIFY(seen != generation);

        QVERIFY(result["success"].toBool());
        QCOMPARE(result["editorType"].toString(), QString("advanced"));

        auto headerWrites = f.writesTo(HEADER_WRITE);
        QVERIFY2(!headerWrites.isEmpty(), "profiles_edit_params (advanced) must write to BLE");
    }

    void editParamsUpdatesProfileState()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadDFlowProfile(f, "D-Flow / Test", 36.0, 93.0, /*withInfuse=*/true);

        QJsonObject args;
        args["targetWeight"] = 42.0;
        f.callTool("profiles_edit_params", args);

        // Verify the profile object was updated
        QCOMPARE(f.profileManager.profileTargetWeight(), 42.0);
        QVERIFY(f.profileManager.isProfileModified());
    }

    // ===== profiles_get_detail =====

    void profilesGetDetailRequiresFilename()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);

        QJsonObject result = f.callTool("profiles_get_detail", {{"filename", ""}});
        QVERIFY(result.contains("error"));
    }

    // ===== profiles_rename =====

    void renameRequiresFilename()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);

        QJsonObject result = f.callTool("profiles_rename", {{"filename", ""}, {"title", "New Name"}});
        QVERIFY(result.contains("error"));
        QVERIFY(!result.contains("success"));
    }

    void renameRequiresTitle()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);

        // Whitespace-only title trims to empty and must be rejected.
        QJsonObject result = f.callTool("profiles_rename", {{"filename", "some_profile"}, {"title", "   "}});
        QVERIFY(result.contains("error"));
        QVERIFY(!result.contains("success"));
    }

    void renameUnknownProfileReturnsError()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);

        QJsonObject result = f.callTool("profiles_rename",
                                        {{"filename", "definitely_not_a_real_profile"}, {"title", "New Name"}});
        QVERIFY(result.contains("error"));
        QVERIFY(result["error"].toString().contains("not found", Qt::CaseInsensitive));
    }

    // Four profile reads returned a bare `{}` when ProfileManager was null, while
    // every other guard in the same file set `error`. An empty object is not an
    // answer: the model cannot tell "no profiles" from "this app cannot answer",
    // and — since PR Kulitorum/Decenza#1754 marks failure off the `error` key — an empty result ships
    // as a SUCCESSFUL call.
    void profileReadsReportAnUnavailableManagerAsAnError_data() {
        QTest::addColumn<QString>("tool");
        QTest::newRow("profiles_list")       << "profiles_list";
        QTest::newRow("profiles_get_active") << "profiles_get_active";
        QTest::newRow("profiles_get_detail") << "profiles_get_detail";
        QTest::newRow("profiles_get_params") << "profiles_get_params";
    }

    void profileReadsReportAnUnavailableManagerAsAnError() {
        QFETCH(QString, tool);

        McpToolRegistry registry;
        registerProfileTools(&registry, nullptr);

        QString error;
        const QJsonObject r = registry.callTool(tool, QJsonObject{}, 2, error);

        QVERIFY2(error.isEmpty(), "the tool must run and report, not fail at the registry");
        QVERIFY2(r.contains("error"),
                 qPrintable(tool + " returned no error with a null ProfileManager: "
                            + QString::fromUtf8(QJsonDocument(r).toJson(QJsonDocument::Compact))));
    }

    // Brew Settings' Update Profile over MCP. The frame shift itself is asserted
    // in tst_profilemanager (applyTemperatureUsesEspressoTemperatureAnchor); this
    // pins the routing and that `saved` reports the save, not the attempt.
    void editParamsEspressoTemperatureSavesAndClearsOverride()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadDFlowProfile(f, "Mcp Temperature Save", 36.0, 93.0, /*withInfuse=*/true);  // a title that is a valid filename
        f.settings.brew()->setTemperatureOverride(90.0);
        const double profileTemp = f.profileManager.profileTargetTemperature();

        // With other keys the params rebuild would undo the shift: refused whole.
        QJsonObject mixed;
        mixed["espressoTemperature"] = profileTemp - 1.0;
        mixed["pourFlow"] = 2.5;
        QVERIFY(f.callTool("profiles_edit_params", mixed).contains("error"));
        QCOMPARE(f.profileManager.profileTargetTemperature(), profileTemp);

        QJsonObject args;
        args["espressoTemperature"] = profileTemp - 1.0;
        const quint64 generation = f.profileManager.brewLoadGeneration();
        const QJsonObject result = f.callTool("profiles_edit_params", args);

        QVERIFY2(result["success"].toBool(), qPrintable(QJsonDocument(result).toJson()));
        QVERIFY(result["saved"].toBool());
        QCOMPARE(f.profileManager.profileTargetTemperature(), profileTemp - 1.0);
        QVERIFY(!f.settings.brew()->hasTemperatureOverride());
        // The saved temperature is the user's choice: nothing re-seeds over it.
        QCOMPARE(f.profileManager.brewLoadGeneration(), generation);
    }

    // A filename already in use, or a title alone, once wrote over a profile and reported success.
    void saveAsNeverReplacesAProfile()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        const QString folder = f.profileManager.userProfilesPath();
        const auto removeFiles = qScopeGuard([&] {
            for (const char* name : {"mcp_save_first", "mcp_save_second"})
                QFile::remove(folder + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".json"));
        });
        const auto save = [&](const char* filename, const char* title) {
            QJsonObject args;
            if (filename) args["filename"] = filename;
            if (title) args["title"] = title;
            return f.callTool("profiles_save", args);
        };
        loadDFlowProfile(f, "D-Flow / Mcp Save", 36.0, 93.0, /*withInfuse=*/true);
        QVERIFY(save("mcp_save_first", "D-Flow / First")["success"].toBool());
        QVERIFY(save("mcp_save_second", "D-Flow / Second")["success"].toBool());

        QVERIFY(save("mcp_save_first", "D-Flow / Third")["error"].toString().contains("mcp_save_first"));
        QVERIFY(save(nullptr, "D-Flow / Third")["error"].toString().contains("filename is required"));
        QCOMPARE(Profile::loadFromFile(folder + "/mcp_save_first.json").title(), QStringLiteral("D-Flow / First"));
        QCOMPARE(Profile::loadFromFile(folder + "/mcp_save_second.json").title(), QStringLiteral("D-Flow / Second"));

        // The loaded profile's own file is not another profile.
        QVERIFY(save("mcp_save_second", "D-Flow / Third")["success"].toBool());
    }

    void temperatureStepsAreReadAndTurnedOff()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        f.profileManager.loadProfileFromJson(QJsonDocument(QJsonObject{
            {"title", "Mcp Steps"}, {"legacy_profile_type", "settings_2a"}, {"espresso_temperature", 90.0},
            {"target_weight", 36.0}, {"temp_steps_enabled", true},
            {"temperature_presets", QJsonArray{90.0, 88.0, 88.0, 88.0}}}).toJson());
        QCOMPARE(f.callTool("profiles_get_params", {})["tempStepsEnabled"], QJsonValue(true));

        QVERIFY(f.callTool("profiles_edit_params", {{"tempStepsEnabled", false}})["success"].toBool());
        QJsonObject params = f.callTool("profiles_get_params", {});
        QCOMPARE(params["tempStepsEnabled"], QJsonValue(false));
        QCOMPARE(params["tempDecline"].toDouble(), 90.0);

        // Off stays off with a new start temperature; a later step's own turns them on.
        QVERIFY(f.callTool("profiles_edit_params", {{"tempStepsEnabled", false}, {"tempStart", 92.0}})["success"].toBool());
        params = f.callTool("profiles_get_params", {});
        QCOMPARE(params["tempStepsEnabled"], QJsonValue(false));
        QCOMPARE(params["tempDecline"].toDouble(), 92.0);
        QVERIFY(f.callTool("profiles_edit_params", {{"tempHold", 89.0}})["success"].toBool());
        params = f.callTool("profiles_get_params", {});
        QCOMPARE(params["tempStepsEnabled"], QJsonValue(true));
        QCOMPARE(params["tempHold"].toDouble(), 89.0);
        QCOMPARE(params["tempDecline"].toDouble(), 92.0);
    }

    // Nothing is uploaded mid-shot, so the reply must not say it was.
    void editDuringAShotSaysItWaits()
    {
        McpTestFixture f;
        registerProfileTools(&f.registry, &f.profileManager);
        loadDFlowProfile(f, "Mcp Edit During Shot", 36.0, 93.0, /*withInfuse=*/true);
        const QJsonObject weight{{"targetWeight", 20.0}};
        const QJsonObject temperature{{"espressoTemperature", 91.0}};
        const auto edited = [&](const QJsonObject& args) {
            return f.callTool("profiles_edit_params", args)["message"].toString();
        };
        QVERIFY(edited(weight).contains("Uploaded to machine"));

        f.transport.setConnectedSim(false);
        QVERIFY(edited(weight).contains("not connected"));
        f.transport.setConnectedSim(true);

        f.profileManager.latchForShot();
        for (const QJsonObject& args : {weight, temperature}) {
            const QString message = f.callTool("profiles_edit_params", args)["message"].toString();
            QVERIFY2(message.contains("applies to the next shot"), qPrintable(message));
            QVERIFY2(!message.contains("ploaded to machine"), qPrintable(message));
        }
        f.profileManager.releaseShotLatch();
    }
};

QTEST_MAIN(tst_McpToolsProfiles)
#include "tst_mcptools_profiles.moc"
