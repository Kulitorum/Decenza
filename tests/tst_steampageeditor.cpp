#include <QtTest>
#include <QSignalSpy>
#include <QRegularExpression>

#include "ble/de1device.h"
#include "ble/scaledevice.h"
#include "controllers/steampageeditor.h"
#include "core/appsettings.h"
#include "core/settings.h"
#include "machine/machinestate.h"
#include "mcp/mcptools.h"
#include "remote/recipecontextservicesource.h"
#include "mocks/MockScaleDevice.h"
#include "mocks/mcpcall.h"
#include "network/steameditrequest.h"

#include "rep_machinecontrolservice_source.h"
#include "rep_steamservice_source.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QUuid>

// SteamService's editing half: the real page editor and its validation.
class EditorSteamSource final : public SteamStateSimpleSource
{
public:
    EditorSteamSource(SettingsBrew* brew, SteamPageEditor& editor, const MachineState& machine)
        : m_brew(brew), m_editor(editor) { setControlContextId(machine.controlContextId()); sync(); }
    void sync()
    {
        setSteamPitcherPresets(m_brew->steamPitcherPresets());
        setSelectedSteamPitcherDisplayIndex(m_brew->selectedSteamPitcherDisplayIndex());
        setEditorRevision(m_editor.editorRevision());
    }
    QVariantMap currentGraphSnapshot() override { return {}; }
    QVariantMap execute(QString, QVariantMap request, QString revision) override
    {
        const auto validated = SteamEditRequest::validateFields(
            request.value("editorOperation").toString(), QJsonObject::fromVariantMap(request.value("fields").toMap()));
        QVariantMap reply{{"success", false}, {"message", validated.error}};
        const QString context = controlContextId() + ':';
        if (validated.valid && revision.startsWith(context)) {
            const auto connection = connect(&m_editor, &SteamPageEditor::operationCompleted, this,
                [&reply](const QString&, const QString&, bool success, const QString& message, const QVariantMap&,
                         const QString&) { reply = {{"success", success}, {"message", message}}; });
            m_editor.dispatch(validated.command, revision.mid(context.size()), QUuid::createUuid().toString(QUuid::WithoutBraces));
            disconnect(connection);
        }
        sync();
        return reply;
    }

private:
    SettingsBrew* m_brew;
    SteamPageEditor& m_editor;
};

class FakeMachineControl final : public MachineControlStateSimpleSource
{
public:
    FakeMachineControl(SettingsBrew* brew, EditorSteamSource& steam) : m_brew(brew), m_steam(steam) {}
    QStringList operations;
    void execute(QString requestId, QString operation, QVariantMap fields, QString) override
    {
        operations.append(operation);
        const int index = fields.value("index").toInt();
        if (operation == "select-water-vessel")
            m_brew->setSelectedWaterCup(index);
        else if (operation == "select-flush-preset")
            m_brew->setSelectedFlushPreset(index);
        else if (operation == "select-steam-pitcher")
            m_brew->setSelectedSteamCup(index < m_brew->steamPitcherCount() ? index : SettingsBrew::HeaterOffPitcherIndex);
        else
            qFatal("unexpected operation %s", qPrintable(operation));
        m_steam.sync();
        emit operationCompleted(requestId, operation, true, {}, {});
    }

private:
    SettingsBrew* m_brew;
    EditorSteamSource& m_steam;
};

class tst_SteamPageEditor : public QObject
{
    Q_OBJECT

    struct Fixture {
        DE1Device device;
        Settings settings;
        MockScaleDevice scale;
        MachineState machine{&device};
        SteamPageEditor editor{settings.brew(), &machine};

        Fixture()
        {
            device.setSimulationMode(true);
            device.setSimulatedState(DE1::State::Idle, DE1::SubState::Ready);
            machine.setSettings(&settings);
            machine.setScale(&scale);
            scale.mockSetConnected(true);
            scale.mockSetWeight(0.0);
            auto* brew = settings.brew();
            while (brew->steamPitcherCount() > 0)
                brew->removeSteamPitcherPreset(0);
            brew->setSelectedSteamCup(0);
            brew->tryAddSteamPitcherPreset(QStringLiteral("Test pitcher"), 30, 150, 160.0);
            brew->setSelectedSteamCup(0);
        }

        QString revision() const { return editor.editorRevision(); }

        // What SteamServiceSource does with a request: validate, then dispatch.
        bool run(const QString& operation, const QJsonObject& fields = {},
                 const QString& expectedRevision = {})
        {
            const SteamEditRequest::Result validated =
                SteamEditRequest::validateFields(operation, fields);
            if (!validated.valid)
                return false;
            return editor.dispatch(validated.command,
                                   expectedRevision.isNull() ? revision() : expectedRevision,
                                   QUuid::createUuid().toString(QUuid::WithoutBraces));
        }
    };

    // The AI's preset tool over the services the Steam, Hot Water and Flush pages use.
    struct PresetTool : Fixture {
        EditorSteamSource steam{settings.brew(), editor, machine};
        NativeRecipeContextSource context{settings, nullptr};
        FakeMachineControl control{settings.brew(), steam};
        McpToolRegistry registry;
        PresetTool()
        {
            McpServices services;
            services.steam = &steam;
            services.recipeContext = &context;
            services.machineControl = &control;
            services.machineState = &machine;
            registerPresetsTools(&registry, services);
        }
        QJsonObject call(const QString& action, const QString& kind, QJsonObject args = {})
        {
            args["action"] = action;
            args["kind"] = kind;
            return callMcpTool(registry, "preset", args);
        }
        QString error(const QString& action, const QString& kind, const QJsonObject& args = {})
        {
            return call(action, kind, args)["error"].toString();
        }
    };

private slots:
    void init()
    {
        QTest::failOnWarning();
        AppSettings store;
        store.clear();
        store.sync();
    }

    void revisionInvalidatesBeforeNotifying_data()
    {
        QTest::addColumn<int>("input");
        const QStringList names{"pitcher-presets", "selected-pitcher", "temperature", "timeout",
                                "flow", "milk-auto-capture", "seconds-per-gram"};
        for (qsizetype i = 0; i < names.size(); ++i)
            QTest::newRow(qPrintable(names[i])) << int(i);
    }

    void revisionInvalidatesBeforeNotifying()
    {
        QFETCH(int, input);
        Fixture f;
        auto* brew = f.settings.brew();
        brew->tryAddSteamPitcherPreset(QStringLiteral("Second pitcher"), 40, 160, 155);
        const QString previous = f.revision();
        QString observed;
        connect(&f.editor, &SteamPageEditor::editorRevisionChanged, &f.editor,
                [&] { observed = f.revision(); });
        switch (input) {
        case 0: brew->setSteamPitcherWeight(0, 200); break;
        case 1: brew->setSelectedSteamCup(1); break;
        case 2: brew->setSteamTemperature(brew->steamTemperature() + 1); break;
        case 3: brew->setSteamTimeout(brew->steamTimeout() + 1); break;
        case 4: brew->setSteamFlow(brew->steamFlow() + 1); break;
        case 5: brew->setMilkAutoCaptureEnabled(!brew->milkAutoCaptureEnabled()); break;
        case 6: QVERIFY(brew->trySetSteamPitcherSecondsPerGram(0, QString(), 0.21)
                        == SettingsBrew::PresetMutationResult::Applied); break;
        }
        const QString current = f.revision();
        QVERIFY(current != previous);
        QCOMPARE(observed, current);
    }

    void renameChangesOnlyNameAndChecksRevision()
    {
        Fixture f;
        auto* brew = f.settings.brew();
        brew->setSteamPitcherWeight(0, 135.5);
        const auto before = brew->getSteamPitcherPreset(0);
        QSignalSpy completed(&f.editor, &SteamPageEditor::operationCompleted);

        QVERIFY(f.run("rename-preset", {{"index", 0}, {"expectedName", "Test pitcher"},
                            {"newName", "Renamed pitcher"}}));
        QCOMPARE(completed.size(), 1);
        QCOMPARE(completed.at(0).at(1).toString(), QStringLiteral("rename-preset"));
        QVERIFY(completed.at(0).at(2).toBool());
        const auto after = brew->getSteamPitcherPreset(0);
        QCOMPARE(after.value(QStringLiteral("name")).toString(), QStringLiteral("Renamed pitcher"));
        QCOMPARE(after.value(QStringLiteral("duration")), before.value(QStringLiteral("duration")));
        QCOMPARE(after.value(QStringLiteral("flow")), before.value(QStringLiteral("flow")));
        QCOMPARE(after.value(QStringLiteral("temperature")), before.value(QStringLiteral("temperature")));
        QCOMPARE(after.value(QStringLiteral("pitcherWeightG")), before.value(QStringLiteral("pitcherWeightG")));

        const QString staleRevision = f.revision();
        brew->setSteamTimeout(brew->steamTimeout() + 1);
        QVERIFY(!f.run("rename-preset", {{"index", 0}, {"expectedName", "Renamed pitcher"},
                             {"newName", "Stale rename"}}, staleRevision));
        QCOMPARE(brew->getSteamPitcherPreset(0).value(QStringLiteral("name")).toString(),
                 QStringLiteral("Renamed pitcher"));
        QCOMPARE(completed.size(), 2);
        QVERIFY(!completed.at(1).at(2).toBool());
    }

    void tuningOperationsCommitOnceAndPreserveOtherFields()
    {
        Fixture f;
        auto* brew = f.settings.brew();
        QSignalSpy flowCommit(&f.editor, &SteamPageEditor::steamFlowCommitRequested);
        QSignalSpy temperatureCommit(&f.editor, &SteamPageEditor::steamTemperatureCommitRequested);

        QVERIFY(f.run("set-preset-duration", {{"index", 0}, {"expectedName", "Test pitcher"},
                                             {"durationSec", 42}}));
        QCOMPARE(brew->steamTimeout(), 42);
        QCOMPARE(brew->getSteamPitcherPreset(0).value(QStringLiteral("duration")).toInt(), 42);

        QVERIFY(f.run("set-preset-flow", {{"index", 0}, {"expectedName", "Test pitcher"},
                                         {"flow", 175}}));
        QCOMPARE(flowCommit.size(), 1);
        QCOMPARE(flowCommit.first().first().toInt(), 175);
        QCOMPARE(brew->getSteamPitcherPreset(0).value(QStringLiteral("flow")).toInt(), 175);
        QCOMPARE(brew->steamFlow(), 175);

        QVERIFY(f.run("set-preset-temperature", {{"index", 0}, {"expectedName", "Test pitcher"},
                                                {"temperatureC", 154.0}}));
        QCOMPARE(temperatureCommit.size(), 1);
        QCOMPARE(temperatureCommit.first().first().toDouble(), 154.0);
        QCOMPARE(brew->getSteamPitcherPreset(0).value(QStringLiteral("temperature")).toDouble(), 154.0);
    }

    void rateEditChangesOnlyTheSelectedPitcher()
    {
        Fixture f;
        auto* brew = f.settings.brew();
        brew->tryAddSteamPitcherPreset(QStringLiteral("Oat"), 30, 150, 160.0);

        QVERIFY(f.run("set-preset-seconds-per-gram", {{"index", 0}, {"expectedName", "Test pitcher"},
                                                     {"value", 0.14}}));
        QCOMPARE(brew->getSteamPitcherPreset(0).value(QStringLiteral("secondsPerGram")).toDouble(), 0.14);
        QVERIFY(!brew->getSteamPitcherPreset(1).contains(QStringLiteral("secondsPerGram")));

        // Another pitcher's values are stored without touching the ones in use.
        const int timeout = brew->steamTimeout();
        QVERIFY(f.run("set-preset-seconds-per-gram", {{"index", 1}, {"expectedName", "Oat"}, {"value", 0.3}}));
        QVERIFY(f.run("set-preset-duration", {{"index", 1}, {"expectedName", "Oat"}, {"durationSec", timeout - 5}}));
        QCOMPARE(brew->getSteamPitcherPreset(1).value(QStringLiteral("duration")).toInt(), timeout - 5);
        QCOMPARE(brew->steamTimeout(), timeout);
        QCOMPARE(brew->getSteamPitcherPreset(0).value(QStringLiteral("secondsPerGram")).toDouble(), 0.14);

        // A pitcher added from the page starts with the selected pitcher's rate.
        QVERIFY(f.run("create-preset", {{"name", "Large"}}));
        QCOMPARE(brew->getSteamPitcherPreset(2).value(QStringLiteral("secondsPerGram")).toDouble(), 0.14);
    }

    void lastSteamCalibratesOnlyThePitcherItWasSteamedWith()
    {
        Fixture f;
        auto* brew = f.settings.brew();
        brew->tryAddSteamPitcherPreset(QStringLiteral("Oat"), 30, 150, 160.0);
        brew->setMilkAutoCaptureEnabled(false);
        brew->setLastSteamPourMilkG(250.0);
        brew->setLastSteamTimeS(35.0);
        // A recipe's planned milk, set after the pour, is not the pour.
        brew->setLastSteamMilkG(180.0);
        QSignalSpy completed(&f.editor, &SteamPageEditor::operationCompleted);

        // No pitcher recorded with the pour: nothing to calibrate.
        brew->setLastSteamPitcherName(QString());
        f.run("calibrate-from-last-steam");
        QVERIFY(!completed.last().at(2).toBool());

        // Steamed with Oat while Test pitcher is selected: refused.
        brew->setLastSteamPitcherName(QStringLiteral("Oat"));
        f.run("calibrate-from-last-steam");
        QVERIFY(!completed.last().at(2).toBool());
        QVERIFY(!brew->getSteamPitcherPreset(0).contains(QStringLiteral("secondsPerGram")));
        QVERIFY(!brew->milkAutoCaptureEnabled());

        brew->setSelectedSteamCup(1);
        QVERIFY(f.run("calibrate-from-last-steam"));
        QVERIFY(completed.last().at(2).toBool());
        QCOMPARE(brew->getSteamPitcherPreset(1).value(QStringLiteral("secondsPerGram")).toDouble(),
                 35.0 / 250.0);
        QVERIFY(!brew->getSteamPitcherPreset(0).contains(QStringLiteral("secondsPerGram")));
        QVERIFY(brew->milkAutoCaptureEnabled());
    }

    void storeCurrentWeightIsCapturedByHostAndReturned()
    {
        Fixture f;
        f.scale.mockSetWeight(182.4);
        QSignalSpy completed(&f.editor, &SteamPageEditor::operationCompleted);

        QVERIFY(f.run("store-current-pitcher-weight", {{"index", 0}, {"expectedName", "Test pitcher"}}));
        QCOMPARE(completed.size(), 1);
        QVERIFY(completed.first().at(2).toBool());
        const QVariantMap result = completed.first().at(4).toMap();
        QCOMPARE(result.value(QStringLiteral("weightG")).toDouble(), 182.4);
        QCOMPARE(f.settings.brew()->getSteamPitcherPreset(0)
                     .value(QStringLiteral("pitcherWeightG")).toDouble(), 182.4);
    }

    void createAndClearReturnMatchingOperationResults()
    {
        Fixture f;
        QSignalSpy completed(&f.editor, &SteamPageEditor::operationCompleted);

        QVERIFY(f.run("create-preset", {{"name", "Second pitcher"}}));
        QCOMPARE(completed.size(), 1);
        QVERIFY(completed.at(0).at(2).toBool());
        QCOMPARE(completed.at(0).at(4).toMap().value(QStringLiteral("index")).toInt(), 1);

        f.settings.brew()->setSteamPitcherWeight(0, 123.0);
        QVERIFY(f.run("clear-pitcher-weight", {{"index", 0}, {"expectedName", "Test pitcher"}}));
        QCOMPARE(completed.size(), 2);
        QVERIFY(completed.at(1).at(2).toBool());
        QCOMPARE(completed.at(1).at(4).toMap().value(QStringLiteral("weightG")).toDouble(), 0.0);
    }

    void completionReentrancyCannotClearBusyBeforeOuterResult()
    {
        Fixture f;
        QSignalSpy completed(&f.editor, &SteamPageEditor::operationCompleted);
        bool attemptedReentrantEdit = false;
        QList<bool> busyDuringCompletion;
        connect(&f.editor, &SteamPageEditor::operationCompleted, &f.editor,
                [&](const QString&, const QString& operation, bool success,
                    const QString&, const QVariantMap&, const QString&) {
            busyDuringCompletion.append(f.editor.m_busy);
            if (!attemptedReentrantEdit && operation == QStringLiteral("rename-preset") && success) {
                attemptedReentrantEdit = true;
                QVERIFY(!f.run("set-milk-auto-capture", {{"enabled", true}}));
            }
        });

        QVERIFY(f.run("rename-preset", {{"index", 0}, {"expectedName", "Test pitcher"},
                            {"newName", "Renamed"}}));
        QCOMPARE(completed.size(), 2);
        QCOMPARE(completed.at(0).at(1).toString(), QStringLiteral("rename-preset"));
        QVERIFY(completed.at(0).at(2).toBool());
        QCOMPARE(completed.at(0).at(5).toString(), f.revision());
        QCOMPARE(completed.at(1).at(1).toString(), QStringLiteral("set-milk-auto-capture"));
        QVERIFY(!completed.at(1).at(2).toBool());
        QCOMPARE(busyDuringCompletion, QList<bool>({true, true}));
        QVERIFY(!f.editor.m_busy);
    }

    void rejectsInvalidNamesWithoutWriting()
    {
        Fixture f;
        QSignalSpy completed(&f.editor, &SteamPageEditor::operationCompleted);
        QTest::ignoreMessage(QtWarningMsg,
                             QRegularExpression("refusing a duplicate steam pitcher named Heater off"));
        QVERIFY(!f.run("create-preset", {{"name", "Heater off"}}));
        QCOMPARE(f.settings.brew()->steamPitcherCount(), 1);
        QCOMPARE(completed.size(), 1);
        QVERIFY(!completed.first().at(2).toBool());
    }

    // Each kind stores flow in its own unit, and an edit keeps the values it was not given.
    void presetToolAddsAndEdits_data()
    {
        QTest::addColumn<QString>("kind");
        QTest::addColumn<QJsonObject>("added");
        QTest::addColumn<QString>("storedFlowKey");
        QTest::addColumn<double>("storedFlow");
        QTest::addColumn<QJsonObject>("edit");
        QTest::addColumn<QJsonObject>("refused");
        QTest::newRow("pitcher") << "steam_pitcher"
            << QJsonObject{{"name", "New"}, {"durationSec", 28}, {"flowMlPerSec", 1.2}, {"temperatureC", 134}, {"secPerGramMilk", 0.14}}
            << "flow" << 120.0 << QJsonObject{{"temperatureC", 150}} << QJsonObject{{"durationSec", 40}, {"secPerGramMilk", 3}};
        QTest::newRow("vessel") << "water_vessel"
            << QJsonObject{{"name", "New"}, {"volumeMl", 150}, {"mode", "volume"}, {"flowMlPerSec", 4.5}, {"temperatureC", 79}}
            << "flowRate" << 45.0 << QJsonObject{{"temperatureC", 90}} << QJsonObject{{"volumeMl", 200}, {"temperatureC", 110}};
        QTest::newRow("flush") << "flush" << QJsonObject{{"name", "New"}, {"durationSec", 8}, {"flowMlPerSec", 7}}
            << "flow" << 7.0 << QJsonObject{{"durationSec", 9}} << QJsonObject{{"flowMlPerSec", 6}, {"durationSec", 90}};
    }

    void presetToolAddsAndEdits()
    {
        QFETCH(QString, kind);
        QFETCH(QJsonObject, added);
        QFETCH(QString, storedFlowKey);
        QFETCH(double, storedFlow);
        QFETCH(QJsonObject, edit);
        QFETCH(QJsonObject, refused);
        PresetTool f;
        const QJsonObject reply = f.call("add", kind, added);
        QCOMPARE(reply["error"].toString(), QString());
        const int index = reply["selectedIndex"].toInt();
        QCOMPARE(f.call("list", kind)["selectedIndex"].toInt(), index);
        const auto listed = [&] { return f.call("list", kind)["presets"][index].toObject(); };
        const auto expected = [&](QJsonObject values) {
            for (auto it = edit.begin(); it != edit.end(); ++it)
                values[it.key()] = it.value();
            return values;
        };
        for (auto it = added.begin(); it != added.end(); ++it)
            QCOMPARE(listed()[it.key()], it.value());
        auto* brew = f.settings.brew();
        const QVariantMap stored = kind == "flush" ? brew->getFlushPreset(index)
            : kind == "water_vessel" ? brew->getWaterVesselPreset(index) : brew->getSteamPitcherPreset(index);
        QCOMPARE(stored.value(storedFlowKey).toDouble(), storedFlow);

        edit["index"] = refused["index"] = index;
        QCOMPARE(f.error("update", kind, edit), QString());
        edit.remove("index");
        // One bad value leaves the good one beside it unwritten too.
        QVERIFY(f.error("update", kind, refused).contains("It takes"));
        const QJsonObject wanted = expected(added);
        for (auto it = wanted.begin(); it != wanted.end(); ++it)
            QCOMPARE(listed()[it.key()], it.value());

        QCOMPARE(f.error("select", kind, {{"index", 0}}), QString());
        QCOMPARE(f.call("list", kind)["selectedIndex"].toInt(), 0);
        const QString selected = f.call("list", kind)["presets"][0]["name"].toString();
        QCOMPARE(f.error("move", kind, {{"index", index}, {"toIndex", 0}}), QString());
        QCOMPARE(f.call("list", kind)["presets"][0]["name"].toString(), QString("New"));
        const int count = f.call("list", kind)["count"].toInt();
        QCOMPARE(f.error("delete", kind, {{"index", 0}}), QString());
        const QJsonObject left = f.call("list", kind);
        QCOMPARE(left["count"].toInt(), count - 1);
        QCOMPARE(left["presets"][left["selectedIndex"].toInt()]["name"].toString(), selected);
        QCOMPARE(f.error("delete", kind, {{"index", 99}}), QString("index out of range"));
        QVERIFY(f.error("delete", kind).contains("index"));
    }

    void presetToolHeaterOffCanOnlyBeSelected()
    {
        PresetTool f;
        const int heaterOff = f.settings.brew()->steamPitcherCount();
        const QJsonObject row = f.call("list", "steam_pitcher")["presets"][heaterOff].toObject();
        QVERIFY(row["builtin"].toBool());
        QCOMPARE(f.error("select", "steam_pitcher", {{"index", heaterOff}}), QString());
        QCOMPARE(f.call("list", "steam_pitcher")["selectedIndex"].toInt(), heaterOff);
        QVERIFY(f.error("update", "steam_pitcher", {{"index", heaterOff}, {"temperatureC", 140}}).contains("only be selected"));
        QVERIFY(f.error("delete", "steam_pitcher", {{"index", heaterOff}}).contains("only be selected"));
        QVERIFY(f.error("add", "steam_pitcher", {{"name", "Jug"}, {"volumeMl", 100}}).contains("volumeMl"));
        QCOMPARE(f.settings.brew()->steamPitcherCount(), heaterOff);
    }
};

QTEST_MAIN(tst_SteamPageEditor)
#include "tst_steampageeditor.moc"
