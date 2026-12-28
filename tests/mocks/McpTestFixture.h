#pragma once

#include "mocks/MockTransport.h"
#include "ble/de1device.h"
#include "machine/machinestate.h"
#include "core/settings.h"
#include "controllers/profilemanager.h"
#include "controllers/steamheaterpolicy.h"
#include "mcp/mcptoolregistry.h"
#include "profile/profileparams.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <memory>
#include "../messagecapture.h"   // ScopedWarningFilter

// Shared test fixture for MCP tool tests.
// Wires ProfileManager with a MockTransport so BLE writes can be verified.
//
// Usage:
//   McpTestFixture f;
//   registerProfileTools(f.registry, f.profileManager);
//   auto result = f.callTool("profiles_list", {});

struct McpTestFixture {
    QTemporaryDir tempDir;   // isolated profile storage
    Settings settings;
    MockTransport transport;
    // Profile upload verification (DE1Device::finishProfileUpload) emits qWarning
    // when an upload doesn't complete cleanly. In tests, MockTransport never ACKs
    // writes, so every uploadProfile() call that's followed by fixture teardown
    // (BLE disconnect — fires from ~DE1Device), a rapid second uploadProfile()
    // (supersede), or an explicit clearCommandQueue() ends up as a "FAILED"
    // verdict. These are expected test-harness artifacts, not real failures —
    // silence them. Unexpected reasons (frame sequence mismatch, ACK timeout)
    // are intentionally NOT suppressed so they still surface if a test exposes
    // one. tst_profileupload.cpp exercises the verification path directly and
    // doesn't use this fixture, so its assertions are unaffected.
    //
    // Declared before `device` so the filter outlives ~DE1Device (members are
    // destroyed in reverse declaration order).
    // Matched on the message text, so it has to track it: the line reads
    // "[DE1][Device] Profile upload FAILED — <reason>" (src/ble/de1device.cpp).
    // Capitalisation matters — a stale lower-case "profile" here stopped matching
    // and turned every fixture user that exercises an upload red at once
    // (tst_mcptools_profiles, tst_mcptools_write, tst_profileeditorapppath,
    // tst_profilemanager), with a failure that pointed at the upload code rather
    // than at this pattern.
    ScopedWarningFilter uploadFilter{"Profile upload FAILED — (BLE disconnect during upload|superseded by a new upload|command queue cleared during upload)"};
    DE1Device device;
    MachineState machineState;
    // Suppress expected warnings during ProfileManager construction — test env has
    // no saved profile (falls back to default), no ai.qrc (knowledge base missing),
    // and may have stale favorites/currentProfile in real QSettings from the dev machine.
    // Filter must be declared before profileManager so it is constructed first and destroyed last.
    ScopedWarningFilter constructionFilter{"Profile not found|Failed to load profile knowledge|refreshProfiles: .*stale|Settings: addFavoriteProfile|Settings: removeFavoriteProfile"};
    // The steam-heater target's single derivation, handed to ProfileManager
    // explicitly so a test can drive it (grant event permission, set a recipe
    // intent) and observe what the profile upload puts on the wire. Without it
    // ProfileManager builds a private one no test can reach.
    SteamHeaterPolicy steamHeaterPolicy{&settings};
    ProfileManager profileManager;
    McpToolRegistry registry;

    McpTestFixture()
        : machineState(&device)
        , profileManager(&settings, &device, &machineState, nullptr, &steamHeaterPolicy)
    {
        device.setTransport(&transport);
        // Point profile storage at temp dir so tests don't touch real profiles
        settings.setValue("profile/path", tempDir.path());
    }

    // Helper: call a sync tool and return the result
    QJsonObject callTool(const QString& name, const QJsonObject& args, int accessLevel = 2)
    {
        QString error;
        QJsonObject result = registry.callTool(name, args, accessLevel, error);
        if (!error.isEmpty())
            qWarning() << "callTool error:" << error;
        return result;
    }

    // Helper: call an async tool, block until respond() fires, return result
    QJsonObject callAsyncTool(const QString& name, const QJsonObject& args, int accessLevel = 2)
    {
        QString error;
        // Shared state, NOT captures of this frame's locals.
        //
        // The callback outlives this function on the timeout path below: it
        // returns after 5 s with queued work still in flight, and that work can
        // fire during a LATER test's processEvents. Capturing &result/&responded
        // by reference would then write into a destroyed stack frame — a
        // stack-use-after-return, which is exactly what the ASan job this
        // fixture feeds exists to catch. Pre-existing, but the window widened
        // when bag_update gained a main-thread hop (one more event-loop cycle
        // before it can respond), so it is fixed here rather than noted.
        struct AsyncState { QJsonObject result; bool responded = false; };
        auto state = std::make_shared<AsyncState>();

        registry.callAsyncTool(name, args, accessLevel, error,
            [state](const QJsonObject& r) {
                state->result = r;
                state->responded = true;
            });

        if (!error.isEmpty()) {
            qWarning() << "callAsyncTool error:" << error;
            return state->result;
        }

        // Process events until the async handler responds
        QElapsedTimer timer;
        timer.start();
        while (!state->responded && timer.elapsed() < 5000)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 50);

        if (!state->responded)
            qWarning() << "callAsyncTool timed out waiting for response";

        // A leak that lived here, and the two wrong explanations for it.
        //
        // tst_mcptools_write leaked 6,540 bytes / 70 allocations under
        // LeakSanitizer, at the QThread::create sites in mcptools_write.cpp's
        // headless static-fallback paths. RESOLVED — see the long note at
        // src/mcp/mcptools_write.cpp:2107. Kept here because both failed
        // diagnoses pointed at THIS function, and the record is what stops the
        // next person re-deriving them:
        //
        //   1. "There is no event loop, so deleteLater never runs." Wrong about
        //      this function — the loop above is one.
        //   2. "The loop returns the instant the response lands, before
        //      QThread::finished fires, so the queued deleteLater is never
        //      delivered." Tested: draining events for 250 ms here plus an
        //      explicit sendPostedEvents(DeferredDelete) changed the leak by
        //      exactly ZERO bytes. Reverted rather than kept.
        //
        // The real cause was neither: respondWithBag() ran on a QThread::create
        // WORKER, so the QThread it built inherited that worker's affinity and
        // its deleteLater was posted to a queue nothing would ever pump. #2
        // failed precisely because the pending delete was never on the main
        // thread's queue — the thing this loop drains. Fixed by hopping to the
        // main thread before creating that thread; nightly ASan now reports
        // zero (run 29707910438).
        //
        return state->result;
    }

    // Helper: find BLE writes to a specific characteristic UUID
    QList<QByteArray> writesTo(const QBluetoothUuid& uuid) const
    {
        QList<QByteArray> result;
        for (const auto& [writeUuid, data] : transport.writes) {
            if (writeUuid == uuid)
                result.append(data);
        }
        return result;
    }
};

// A minimal D-Flow profile, loaded into the fixture's ProfileManager.
// withInfuse: a real D-Flow profile is ALWAYS three frames — Filling /
// Infusing / Pouring — because that is what the plugin's `prep` indexes
// (0/1/2, no pattern matching). Most ProfileManager tests only need *a* profile to
// manipulate frames on and hardcode a count of two, so the third frame is
// opt-in; any test that reads profile PARAMETERS needs it.
inline void loadDFlowProfile(McpTestFixture& f, const QString& title = "D-Flow / Test",
                             double targetWeight = 36.0, double temp = 93.0,
                             bool withInfuse = false,
                             const QString& beverageType = QStringLiteral("espresso")) {
    QJsonObject json;
    json["title"] = title;
    json["author"] = "test";
    json["notes"] = "";
    json["beverage_type"] = beverageType;
    json["version"] = "2";
    json["legacy_profile_type"] = "settings_2c";
    json["target_weight"] = targetWeight;
    json["target_volume"] = 0.0;
    json["espresso_temperature"] = temp;
    json["maximum_pressure"] = 12.0;
    json["maximum_flow"] = 6.0;
    json["minimum_pressure"] = 0.0;
    ProfileParams params;
    params.editorType = EditorType::DFlow;
    params.targetWeight = targetWeight;
    params.fillTemperature = temp;
    params.pourTemperature = temp;
    params.pourFlow = 2.0;
    json["recipe"] = QJsonObject::fromVariantMap(params.toVariantMap());

    QJsonArray steps;
    QJsonObject frame1;
    frame1["name"] = "fill";
    frame1["temperature"] = temp;
    frame1["sensor"] = "coffee";
    frame1["pump"] = "flow";
    frame1["transition"] = "fast";
    frame1["pressure"] = 6.0;
    frame1["flow"] = 4.0;
    frame1["seconds"] = 25.0;
    frame1["volume"] = 0.0;
    frame1["exit"] = QJsonObject{{"type", "pressure"}, {"condition", "over"}, {"value", 4.0}};
    frame1["limiter"] = QJsonObject{{"value", 0.0}, {"range", 0.6}};
    steps.append(frame1);

    if (withInfuse) {
        QJsonObject frameSoak;
        frameSoak["name"] = "infuse";
        frameSoak["temperature"] = temp;
        frameSoak["sensor"] = "coffee";
        frameSoak["pump"] = "pressure";
        frameSoak["transition"] = "fast";
        frameSoak["pressure"] = 3.0;
        frameSoak["flow"] = 8.0;
        frameSoak["seconds"] = 20.0;
        frameSoak["volume"] = 100.0;
        frameSoak["weight"] = 4.0;
        frameSoak["exit"] = QJsonObject{{"type", "pressure"}, {"condition", "over"}, {"value", 3.0}};
        frameSoak["limiter"] = QJsonObject{{"value", 0.0}, {"range", 0.6}};
        steps.append(frameSoak);
    }

    QJsonObject frame2;
    frame2["name"] = "pour";
    frame2["temperature"] = temp;
    frame2["sensor"] = "coffee";
    frame2["pump"] = "flow";
    frame2["transition"] = "smooth";
    frame2["pressure"] = 6.0;
    frame2["flow"] = 2.0;
    frame2["seconds"] = 60.0;
    frame2["volume"] = 0.0;
    frame2["exit"] = QJsonObject{{"type", "pressure"}, {"condition", "over"}, {"value", 11.0}};
    frame2["limiter"] = QJsonObject{{"value", 0.0}, {"range", 0.6}};
    steps.append(frame2);

    json["steps"] = steps;
    json["number_of_preinfuse_frames"] = 1;

    QString jsonStr = QJsonDocument(json).toJson(QJsonDocument::Compact);
    f.profileManager.loadProfileFromJson(jsonStr);
    // Simulate the setup upload completing so m_uploadInFlight is cleared.
    // MockTransport never ACKs writes, so tests that call uploadCurrentProfile()
    // after this helper would otherwise find the gate permanently blocked.
    emit f.device.profileUploaded(true, QString());
}

// Load a minimal advanced profile
inline void loadAdvancedProfile(McpTestFixture& f, const QString& title = "Test Advanced") {
    QJsonObject json;
    json["title"] = title;
    json["author"] = "test";
    json["notes"] = "";
    json["beverage_type"] = "espresso";
    json["version"] = "2";
    json["legacy_profile_type"] = "settings_2c";
    json["target_weight"] = 36.0;
    json["target_volume"] = 0.0;
    json["espresso_temperature"] = 93.0;
    json["maximum_pressure"] = 12.0;
    json["maximum_flow"] = 6.0;
    json["minimum_pressure"] = 0.0;
    json["number_of_preinfuse_frames"] = 1;

    QJsonObject frame;
    frame["name"] = "preinfusion";
    frame["temperature"] = 93.0;
    frame["sensor"] = "coffee";
    frame["pump"] = "flow";
    frame["transition"] = "fast";
    frame["pressure"] = 1.0;
    frame["flow"] = 4.0;
    frame["seconds"] = 20.0;
    frame["volume"] = 0.0;
    frame["exit"] = QJsonObject{{"type", "pressure"}, {"condition", "over"}, {"value", 4.0}};
    frame["limiter"] = QJsonObject{{"value", 0.0}, {"range", 0.6}};
    json["steps"] = QJsonArray{frame};

    QString jsonStr = QJsonDocument(json).toJson(QJsonDocument::Compact);
    f.profileManager.loadProfileFromJson(jsonStr);
    emit f.device.profileUploaded(true, QString());
}
