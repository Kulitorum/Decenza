#include "core/settings_app.h"
#include "mcpserver.h"
#include "mcptoolregistry.h"
#include "mcplogging.h"
#include "../history/shothistorystorage.h"
#include "../history/shotprojection.h"
#include "../history/recipestorage.h"
#include "../history/coffeebagstorage.h"
#include "../history/equipmentstorage.h"
#include "../core/basketaliases.h"
#include "../core/puckprep.h"
#include "../core/yieldspec.h"
#include "../profile/temperatureranges.h"
#include "../history/bagid.h"

namespace {
// A setting stored as a scaled integer (hundredths of a mL/s, tenths of a degree)
// arrives here as the real-world double. static_cast TRUNCATES, and binary floating
// point puts the product just under the tick often enough to matter: 0.57 * 100 is
// 56.999999999999993, so a truncating write stored 56 and the value read back as
// 0.56. de1app fixed the same defect on its own steam-flow entry
// (skialpine/de1app@fdd091f3) by moving int() -> round().
int scaledSettingValue(double realWorldValue, double scale)
{
    return qRound(realWorldValue * scale);
}
}  // namespace
#include "../network/visualizeruploader.h"
#include "../network/shotpayloadhelpers.h"
#include "../controllers/profilemanager.h"
#include "../controllers/maincontroller.h"
#include "../ble/de1device.h"
#include "../core/brewbaseline.h"
#include "../ai/aimanager.h"
#include "../core/settings.h"
#include "../core/settings_brew.h"
#include "../core/settings_dye.h"
#include "../core/settings_network.h"
#include "../core/settings_mqtt.h"
#include "../core/settings_autowake.h"
#include "../core/settings_hardware.h"
#include "../core/settings_ai.h"
#include "../core/settings_theme.h"
#include "../core/settings_visualizer.h"
#include "../core/settings_calibration.h"
#include "../core/settings_mcp.h"
#include "../core/accessibilitymanager.h"
#include "../core/translationmanager.h"
#include "../core/batterymanager.h"
#include "../screensaver/screensavervideomanager.h"

#include <QDateTime>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <functional>
#include <limits>
#include <QDebug>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QMetaObject>
#include <QCoreApplication>

#include "../core/dbutils.h"

namespace {
// What a settings_set brew change resolved to, read back after the setters ran:
// a clamp, a gram target equal to the profile's own, or a ratio with no dose
// each leave a result different from the one requested.
QJsonObject brewStateAfterSet(ProfileManager* profileManager, Settings* settings, const QJsonObject& args)
{
    const SettingsBrew* brew = settings->brew();
    QJsonObject state{
        {"targetWeightG", profileManager->targetWeight()},
        {"brewYieldMode", brew->brewYieldMode()},
        {"brewYieldValue", brew->brewYieldOverride()},
        {"espressoTemperatureC", profileManager->getGroupTemperature()},
        {"hasTemperatureOverride", brew->hasTemperatureOverride()}};
    QStringList notes;
    const double ratio = args.value("yieldRatio").toDouble();
    if (ratio > 0 && qAbs(ratio - YieldSpec::clampRatio(ratio)) > 1e-9)
        notes << QStringLiteral("yieldRatio %1 was clamped to %2.").arg(ratio).arg(YieldSpec::clampRatio(ratio));
    const double grams = args.value("targetWeight").toDouble();
    if (grams > 0 && qAbs(grams - YieldSpec::clampAbsolute(grams)) > 1e-9)
        notes << QStringLiteral("targetWeight %1 g was clamped to %2 g.").arg(grams).arg(YieldSpec::clampAbsolute(grams));
    else if (grams > 0 && brew->brewYieldMode() == YieldSpec::modeNone())
        notes << QStringLiteral("targetWeight equals the profile's own target, so no override is needed.");
    if (brew->brewYieldMode() == YieldSpec::modeRatio() && settings->dye()->dyeBeanWeight() <= 0)
        notes << QStringLiteral("No dose is set, so the shot stops at the profile's target until one is.");
    if (args.contains("espressoTemperature") && !brew->hasTemperatureOverride())
        notes << QStringLiteral("espressoTemperature equals the profile's own temperature, so no override is needed.");
    if (profileManager->isShotLatched())
        notes << mcpShotInProgressNote();
    if (!notes.isEmpty())
        state["note"] = notes.join(QLatin1Char(' '));
    return state;
}
}  // namespace

void registerWriteTools(McpToolRegistry* registry, ProfileManager* profileManager,
                        ShotHistoryStorage* shotHistory, Settings* settings,
                        AccessibilityManager* accessibility,
                        ScreensaverVideoManager* screensaver,
                        TranslationManager* translation,
                        BatteryManager* battery,
                        AIManager* aiManager,
                        MainController* mainController)
{
    ShotUploads* shotUploads = mainController ? mainController->shotUploads() : nullptr;

    registry->registerAsyncTool(
        "shots_update",
        "Update any metadata field on a shot: everything the app and web shot pages can change. "
        "Rating, taste, notes, dose, yield, grind, barista, TDS, EY; the beans, set only by bagId "
        "(the shot records that bag's bean, Bean Base link and storage dates; fix them on a bag "
        "with the bag tool); and the equipment package.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"shotId", QJsonObject{{"type", "integer"}, {"description", "Shot ID"}}},
                {"enjoyment", QJsonObject{{"type", "integer"}, {"description", "Enjoyment rating 0-100"}}},
                {"notes", QJsonObject{{"type", "string"}, {"description", "Tasting notes"}}},
                {"doseWeight", QJsonObject{{"type", "number"}, {"description", "Dose weight in grams"}}},
                {"drinkWeight", QJsonObject{{"type", "number"}, {"description", "Yield/drink weight in grams"}}},
                // Grinder identity is owned by the equipment package; only the
                // per-shot grind setting is a shot-level field.
                {"grinderSetting", QJsonObject{{"type", "string"}, {"description", "Grinder setting"}}},
                {"rpm", QJsonObject{{"type", "integer"}, {"description", "Grinder motor RPM (variable-RPM grinders); the second half of the dial-in alongside grinderSetting"}}},
                {"barista", QJsonObject{{"type", "string"}, {"description", "Barista name"}}},
                {"beverageType", QJsonObject{{"type", "string"}, {"description", "Beverage type, e.g. 'espresso'. Saved locally only — it does not propagate to visualizer.coffee"}}},
                {"drinkTds", QJsonObject{{"type", "number"}, {"description", "TDS measurement"}}},
                {"drinkEy", QJsonObject{{"type", "number"}, {"description", "Extraction yield percentage"}}},
                {"tasteBalance", QJsonObject{{"type", "string"},
                    {"enum", QJsonArray::fromStringList(QStringList{QString()} + ShotHistoryStorage::tasteBalanceValues())},
                    {"description", "Taste balance; empty clears"}}},
                {"tasteBody", QJsonObject{{"type", "string"},
                    {"enum", QJsonArray::fromStringList(QStringList{QString()} + ShotHistoryStorage::tasteBodyValues())},
                    {"description", "Taste body; empty clears"}}},
                {"bagId", QJsonObject{{"type", "integer"}, {"description",
                    "Bag the shot used (bag action=list): the shot records its current bean values; 0 or less clears the bean"}}},
                {"equipmentId", QJsonObject{{"type", "integer"}, {"description",
                    "Equipment package the shot used (equipment tool); 0 clears"}}},
            }},
            {"required", QJsonArray{"shotId"}}
        },
        [shotHistory, shotUploads](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!shotHistory || !shotHistory->isReady()) {
                respond(QJsonObject{{"error", "Shot history not available"}});
                return;
            }

            qint64 shotId = args["shotId"].toInteger();
            if (shotId <= 0) {
                respond(QJsonObject{{"error", "Valid shotId is required"}});
                return;
            }

            // Keys must match what updateShotMetadataStatic() reads (camelCase)
            QVariantMap metadata;
            if (args.contains("enjoyment"))
                metadata["enjoyment"] = qBound(0, args["enjoyment"].toInt(), 100);
            if (args.contains("notes"))
                metadata["espressoNotes"] = args["notes"].toString();
            if (args.contains("doseWeight"))
                metadata["doseWeight"] = args["doseWeight"].toDouble();
            if (args.contains("drinkWeight"))
                metadata["finalWeight"] = args["drinkWeight"].toDouble();
            if (args.contains("grinderSetting"))
                metadata["grinderSetting"] = args["grinderSetting"].toString();
            if (args.contains("rpm"))
                metadata["rpm"] = args["rpm"].toInt();
            if (args.contains("barista"))
                metadata["barista"] = args["barista"].toString();
            if (args.contains("beverageType"))
                metadata["beverageType"] = args["beverageType"].toString();
            if (args.contains("drinkTds"))
                metadata["drinkTds"] = args["drinkTds"].toDouble();
            if (args.contains("drinkEy"))
                metadata["drinkEy"] = args["drinkEy"].toDouble();
            // Refused rather than left to storage, which drops a bad taste value
            // and would let this report it as updated.
            for (const auto& [key, allowed] : {std::pair{QStringLiteral("tasteBalance"), &ShotHistoryStorage::tasteBalanceValues()},
                                               std::pair{QStringLiteral("tasteBody"), &ShotHistoryStorage::tasteBodyValues()}}) {
                if (!args.contains(key))
                    continue;
                const QString v = args[key].toString().trimmed().toLower();
                if (!v.isEmpty() && !allowed->contains(v)) {
                    respond(QJsonObject{{"error", QStringLiteral("%1 must be one of: %2, or empty to clear")
                        .arg(key, allowed->join(QStringLiteral(", ")))}});
                    return;
                }
                metadata[key] = v;
            }
            if (args.contains("equipmentId"))
                metadata["equipmentId"] = args["equipmentId"].toInteger();
            if (args.contains("bagId"))
                metadata["bagId"] = bagIdIsSet(args["bagId"].toInteger()) ? args["bagId"].toInteger() : qint64(-1);

            if (metadata.isEmpty()) {
                respond(QJsonObject{{"error", "Provide at least one field to update"}});
                return;
            }

            const QString dbPath = shotHistory->databasePath();

            QThread* thread = QThread::create([dbPath, shotId, metadata, respond, shotHistory, shotUploads]() {
                bool ok = false;
                // Checked, so a database that will not open is not reported as a
                // bad shot id.
                QStringList holding;
                QString refusal;
                ShotUploadChange changed = ShotUploadChange::None;
                const bool opened = withTempDb(dbPath, "mcp_update", [&](QSqlDatabase& db) {
                    // One write transaction, so the equipment package checked is
                    // the one the update lands on.
                    DbWriteTxn txn = DbWriteTxn::begin(db, "MCP shots_update");
                    if (!txn.ok()) {
                        refusal = txn.lockTimedOut()
                            ? QStringLiteral("The shot database is busy; try again")
                            : QStringLiteral("The shot database could not start a write; see the app log");
                        return;
                    }
                    const qint64 equipmentId = metadata.value(QStringLiteral("equipmentId"), 0).toLongLong();
                    if (equipmentId > 0 && EquipmentStorage::loadPackageStatic(db, equipmentId).id <= 0) {
                        refusal = QStringLiteral("No equipment package with id %1").arg(equipmentId);
                        return;
                    }
                    ok = ShotHistoryStorage::updateShotMetadataInTransaction(db, shotId, metadata, &refusal, &changed);
                    if (ok && !txn.commit()) {
                        ok = false;
                        refusal = QStringLiteral("The update could not be saved: %1").arg(txn.commitError());
                    }
                    if (ok && changed != ShotUploadChange::None && shotUploads)
                        holding = shotUploads->destinationsHolding(db, shotId, changed);
                });

                QJsonObject result;
                if (!ok && !refusal.isEmpty()) {
                    result["error"] = refusal;
                } else if (ok) {
                    result["success"] = true;
                    QStringList fields;
                    for (auto it = metadata.begin(); it != metadata.end(); ++it)
                        fields << it.key();
                    result["updated"] = QJsonArray::fromStringList(fields);
                    result["message"] = "Shot " + QString::number(shotId) + " updated";
                } else if (!opened) {
                    result["error"] = "Shot " + QString::number(shotId) + " was not updated — "
                                      "the shot database could not be opened.";
                } else {
                    // The statement ran against an open database and changed
                    // nothing, or failed outright. Only here is "check the id"
                    // useful advice.
                    result["error"] = "Shot " + QString::number(shotId) + " was not updated — "
                                      "no shot with that id, or the write failed. "
                                      "Check the id with shots_list.";
                }

                QMetaObject::invokeMethod(qApp, [respond, result, shotHistory, shotId, ok, shotUploads, holding, changed]() mutable {
                    if (ok) {
                        // Same notification the in-process edit path emits. ShotUploads
                        // takes it from here: with automatic update on, every active
                        // destination already holding the shot is updated.
                        emit shotHistory->historyDataChanged();
                        emit shotHistory->shotMetadataUpdated(shotId, true, changed);
                        if (shotUploads)
                            result["autoUpdateTo"] = QJsonArray::fromStringList(shotUploads->autoUpdateDestinations(holding));
                    }
                    respond(result);
                }, Qt::QueuedConnection);
            });

            QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->start();
        },
        "control", McpTierCore);

    // shots_upload
    registry->registerAsyncTool(
        "shots_upload",
        "Upload a shot to every upload destination that is switched on and connected "
        "(Visualizer, the Decent account). A shot already uploaded is updated there, never "
        "duplicated. A maintenance shot or one shorter than uploadMinDurationSec is refused "
        "unless a destination already holds it.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"shotId", QJsonObject{{"type", "integer"}, {"description", "Shot ID to upload"}}}
            }},
            {"required", QJsonArray{"shotId"}}
        },
        [shotHistory, settings, shotUploads](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            qint64 shotId = args["shotId"].toInteger();
            if (shotId <= 0) {
                respond(QJsonObject{{"error", "Valid shotId is required"}});
                return;
            }
            if (!shotHistory || !shotHistory->isReady()) {
                respond(QJsonObject{{"error", "Shot history not available"}});
                return;
            }
            if (!shotUploads || !settings) {
                respond(QJsonObject{{"error", "Uploads not available"}});
                return;
            }
            const QStringList destinations = shotUploads->activeDestinations();
            if (destinations.isEmpty()) {
                respond(QJsonObject{{"error", "No upload destination is switched on and connected"}});
                return;
            }

            const QString dbPath = shotHistory->databasePath();
            QThread* thread = QThread::create([dbPath, shotId, respond, settings, shotUploads, destinations]() {
                ShotProjection shot;
                QStringList holding;
                withTempDb(dbPath, "mcp_upload", [&](QSqlDatabase& db) {
                    shot = ShotHistoryStorage::convertShotRecord(
                        ShotHistoryStorage::loadShotRecordStatic(db, shotId, nullptr, Q_FUNC_INFO));
                    holding = shotUploads->destinationsHolding(db, shotId);
                });
                QMetaObject::invokeMethod(qApp, [respond, shotId, shot, settings, shotUploads, destinations, holding]() {
                    if (!shot.isValid()) {
                        respond(QJsonObject{{"error", QString("Shot %1 not found").arg(shotId)}});
                        return;
                    }
                    // The uploaders check this too; checking first lets the caller tell a
                    // policy refusal from a request that may still fail on the network. A
                    // shot a destination already holds is still sent: it updates there.
                    const double minDuration = settings->upload()->minDuration();
                    switch (holding.isEmpty() ? uploadIneligibility(shot, minDuration) : UploadIneligible::None) {
                    case UploadIneligible::Maintenance:
                        respond(QJsonObject{{"error", QString("Shot %1 uses a maintenance profile (%2); not uploaded")
                                                          .arg(shotId).arg(uploadBeverageType(shot))}});
                        return;
                    case UploadIneligible::TooShort:
                        respond(QJsonObject{{"error", QString("Shot %1 too short (%2s < %3s); not uploaded")
                                                          .arg(shotId).arg(shot.durationSec, 0, 'f', 1).arg(minDuration, 0, 'f', 0)}});
                        return;
                    case UploadIneligible::None:
                        break;
                    }
                    shotUploads->uploadNow(shotId);
                    QJsonObject result{
                        {"success", true},
                        {"destinations", QJsonArray::fromStringList(destinations)},
                        {"message", QString("Upload queued for shot %1; each destination records it when its "
                                            "answer arrives (visualizer_id, Decent upload state)").arg(shotId)}
                    };
                    // A destination waiting out a 429 sends nothing until then.
                    QJsonObject waiting;
                    for (const QString& destination : destinations) {
                        if (const qint64 left = settings->upload()->rateLimitRemainingMs(destination); left > 0) {
                            const QDateTime at = QDateTime::currentDateTime().addMSecs(left);
                            waiting[destination] = at.toOffsetFromUtc(at.offsetFromUtc()).toString(Qt::ISODate);
                        }
                    }
                    if (!waiting.isEmpty()) result["rateLimitedUntil"] = waiting;
                    respond(result);
                }, Qt::QueuedConnection);
            });
            QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->start();
        },
        "control", McpTierNiche);

    // shots_delete
    registry->registerAsyncTool(
        "shots_delete",
        "Delete a shot by ID. This is permanent and cannot be undone.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"shotId", QJsonObject{{"type", "integer"}, {"description", "Shot ID to delete"}}},
                {"confirmed", QJsonObject{{"type", "boolean"}, {"description", "Set to true after user confirms this action in chat"}}}
            }},
            {"required", QJsonArray{"shotId"}}
        },
        [shotHistory](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!shotHistory || !shotHistory->isReady()) {
                respond(QJsonObject{{"error", "Shot history not available"}});
                return;
            }

            qint64 shotId = args["shotId"].toInteger();
            if (shotId <= 0) {
                respond(QJsonObject{{"error", "Valid shotId is required"}});
                return;
            }

            // Respond on the delete's TERMINAL outcome, whichever it is:
            // `shotDeleted` fires only on success.
            auto conn = std::make_shared<QMetaObject::Connection>();
            *conn = QObject::connect(shotHistory, &ShotHistoryStorage::shotDeleteFinished,
                shotHistory, [respond, shotId, conn](qint64 finishedId, bool success,
                                                     const QString& reason) {
                    if (finishedId != shotId) return;
                    QObject::disconnect(*conn);
                    if (!success) {
                        respond(QJsonObject{{"error", "Shot " + QString::number(shotId)
                                                      + " was not deleted — " + reason}});
                        return;
                    }
                    respond(QJsonObject{{"success", true}, {"message", "Shot " + QString::number(shotId) + " deleted"}});
                });

            shotHistory->requestDeleteShot(shotId);
        },
        "settings", McpTierCore);

    // profiles_set_active
    registry->registerAsyncTool(
        "profiles_set_active",
        "Load and activate a profile on the machine by filename. "
        "IMPORTANT: Only call this when the user explicitly asks to change the active profile on the machine.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"filename", QJsonObject{{"type", "string"}, {"description", "Profile filename to activate"}}},
                {"confirmed", QJsonObject{{"type", "boolean"}, {"description", "Set to true after user confirms this action in chat"}}}
            }},
            {"required", QJsonArray{"filename"}}
        },
        [profileManager](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!profileManager) {
                respond(QJsonObject{{"error", "Controller not available"}});
                return;
            }

            QString filename = args["filename"].toString();
            if (filename.isEmpty()) {
                respond(QJsonObject{{"error", "filename is required"}});
                return;
            }

            if (!profileManager->profileExists(filename)) {
                respond(QJsonObject{{"error", "Profile not found: " + filename}});
                return;
            }

            QMetaObject::invokeMethod(profileManager, [profileManager, filename, respond]() {
                // loadProfile refuses a profile it cannot read (present but not
                // parsing, which `profileExists` cannot see).
                if (!profileManager->loadProfile(filename)) {
                    // Deliberately does NOT say which profile is active now: false
                    // covers refused-as-unreadable (keeps the previous profile) and
                    // not-found (loads the DEFAULT), indistinguishable from a bool.
                    respond(QJsonObject{{"error", "Profile not activated: " + filename
                                                  + " — it could not be loaded. Call "
                                                    "profiles_get_active to see which profile "
                                                    "is active now."}});
                    return;
                }
                QString message = "Profile activated: " + filename + ".";
                if (profileManager->isShotLatched())
                    message += QLatin1Char(' ') + mcpShotInProgressNote();
                respond(QJsonObject{{"success", true}, {"message", message}});
            }, Qt::QueuedConnection);
        },
        "settings", McpTierCore);

    QJsonObject settingsSetSchema = QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                // Brew Settings: brew overrides, applied like its OK button (never a profile edit)
                {"espressoTemperature", QJsonObject{{"type", "number"}, {"minimum", BrewTemperature::kMinC}, {"maximum", BrewTemperature::kMaxC},
                    {"description", "Brew temperature override (Celsius); the profile's own temperature clears it"}}},
                {"targetWeight", QJsonObject{{"type", "number"}, {"description", "Stop-at weight override (grams); excludes yieldRatio; 0 clears the yield override"}}},
                {"yieldRatio", QJsonObject{{"type", "number"}, {"description", "Yield as a multiple of the dose (2.5 = 1:2.5); excludes targetWeight; 0 clears"}}},
                {"clearBrewOverrides", QJsonObject{{"type", "boolean"}, {"description", "true: Brew Settings Clear. Yield back to the recipe's, else bean's; temperature to the recipe's, else profile's"}}},
                {"ratioPreset1", QJsonObject{{"type", "number"}, {"description", "Brew Settings ratio preset 1 (multiple of the dose)"}}},
                {"ratioPreset2", QJsonObject{{"type", "number"}, {"description", "Brew Settings ratio preset 2 (multiple of the dose)"}}},
                {"ratioPreset3", QJsonObject{{"type", "number"}, {"description", "Brew Settings ratio preset 3 (multiple of the dose)"}}},
                {"doseCupTareWeight", QJsonObject{{"type", "number"}, {"description", "Dose cup weight (grams), subtracted from scale dose captures"}}},
                {"doseCaptureSoundEnabled", QJsonObject{{"type", "boolean"}, {"description", "Play a sound when a dose is captured from the scale"}}},
                // Steam
                {"steamTemperature", QJsonObject{{"type", "number"}, {"minimum", SteamTemperature::kMinC}, {"maximum", SteamTemperature::kMaxC},
                    {"description", "Steam temperature in Celsius"}}},
                {"steamTimeout", QJsonObject{{"type", "integer"}, {"description", "Steam timeout in seconds"}}},
                {"steamFlowMlPerSec", QJsonObject{{"type", "number"}, {"description", "Steam flow rate in mL/s"}}},
                {"milkTargetC", QJsonObject{{"type", "number"}, {"description", "Milk temperature that ends steam, 30-85 Celsius, 0 for off. Works only with a milk probe"}}},
                {"keepWarmWhenIdle", QJsonObject{{"type", "boolean"}, {"description", "Keep the steam heater warm while the machine is idle"}}},
                {"letRecipeDecide", QJsonObject{{"type", "boolean"}, {"description", "Let the active recipe's pitcher decide the steam heater"}}},
                {"steamAutoFlushSeconds", QJsonObject{{"type", "integer"}, {"description", "Auto-flush after steam (0 to disable)"}}},
                {"steamTwoTapStop", QJsonObject{{"type", "boolean"}, {"description", "Require two taps to stop steaming"}}},
                // Hot water
                {"waterTemperature", QJsonObject{{"type", "number"}, {"minimum", HotWaterTemperature::kMinC}, {"maximum", HotWaterTemperature::kMaxC},
                    {"description", "Hot water temperature in Celsius"}}},
                {"waterVolume", QJsonObject{{"type", "integer"}, {"description", "Hot water volume in ml"}}},
                {"waterVolumeMode", QJsonObject{{"type", "string"}, {"description", "Hot water mode: 'weight' or 'volume'"}}},
                {"hotWaterFlowRateMlPerSec", QJsonObject{{"type", "number"}, {"description", "Hot water flow rate in mL/s (0.5-10.0)"}}},
                // Flush
                {"flushFlowMlPerSec", QJsonObject{{"type", "number"}, {"description", "Flush flow rate in mL/s (0-10)"}}},
                {"flushSeconds", QJsonObject{{"type", "number"}, {"description", "Flush duration in seconds"}}},
                // DYE metadata
                {"dyeBeanBrand", QJsonObject{{"type", "string"}, {"description", "Bean brand"}}},
                {"dyeBeanType", QJsonObject{{"type", "string"}, {"description", "Bean type/name"}}},
                {"dyeRoastDate", QJsonObject{{"type", "string"}, {"description", "Roast date"}}},
                {"dyeRoastLevel", QJsonObject{{"type", "string"}, {"description", "Roast level"}}},
                {"dyeGrinderSetting", QJsonObject{{"type", "string"}, {"description", "Grinder setting"}}},
                {"dyeGrinderRpm", QJsonObject{{"type", "integer"}, {"description", "Grinder motor RPM (variable-RPM grinders); the second half of the dial-in alongside dyeGrinderSetting"}}},
                {"dyeBeanWeight", QJsonObject{{"type", "number"}, {"description", "Dose weight in grams"}}},
                {"dyeDrinkWeight", QJsonObject{{"type", "number"}, {"description", "Drink weight in grams"}}},
                {"dyeDrinkTds", QJsonObject{{"type", "number"}, {"description", "TDS measurement"}}},
                {"dyeDrinkEy", QJsonObject{{"type", "number"}, {"description", "Extraction yield percentage"}}},
                {"dyeShotNotes", QJsonObject{{"type", "string"}, {"description", "Shot notes"}}},
                {"dyeBarista", QJsonObject{{"type", "string"}, {"description", "Barista name"}}},
                // Machine
                {"themeMode", QJsonObject{{"type", "string"}, {"description", "Theme mode: 'dark', 'light', or 'system'"}}},
                {"darkThemeName", QJsonObject{{"type", "string"}, {"description", "Dark mode theme name"}}},
                {"lightThemeName", QJsonObject{{"type", "string"}, {"description", "Light mode theme name"}}},
                {"autoSleepMinutes", QJsonObject{{"type", "integer"}, {"description", "Auto-sleep timeout in minutes"}}},
                {"postShotReviewTimeout", QJsonObject{{"type", "integer"}, {"description", "Post-shot review timeout in seconds"}}},
                {"refillKitOverride", QJsonObject{{"type", "integer"}, {"description", "Refill kit override: 0=off, 1=on, 2=auto"}}},
                {"waterRefillPoint", QJsonObject{{"type", "integer"}, {"description", "Water refill warning threshold in mm"}}},
                {"waterLevelDisplayUnit", QJsonObject{{"type", "string"}, {"description", "Water level display unit"}}},
                {"useFlowScale", QJsonObject{{"type", "boolean"}, {"description", "Use virtual flow scale"}}},
                {"screenBrightness", QJsonObject{{"type", "number"}, {"description", "Screen brightness 0.0-1.0"}}},
                {"launcherMode", QJsonObject{{"type", "boolean"}, {"description", "Enable kiosk/launcher mode (Android only)"}}},
                {"flowCalibrationMultiplier", QJsonObject{{"type", "number"}, {"description", "Flow calibration multiplier"}}},
                {"autoFlowCalibration", QJsonObject{{"type", "boolean"}, {"description", "Enable automatic flow calibration"}}},
                {"ignoreVolumeWithScale", QJsonObject{{"type", "boolean"}, {"description", "Ignore stop-at-volume when a BLE scale is configured"}}},
                {"autoWakeEnabled", QJsonObject{{"type", "boolean"}, {"description", "Enable auto-wake schedule"}}},
                {"autoWakeStayAwakeEnabled", QJsonObject{{"type", "boolean"}, {"description", "Stay awake after auto-wake"}}},
                {"autoWakeStayAwakeMinutes", QJsonObject{{"type", "integer"}, {"description", "Stay awake duration in minutes"}}},
                // Connections
                {"usbSerialEnabled", QJsonObject{{"type", "boolean"}, {"description", "Enable USB serial polling for DE1"}}},
                {"showScaleDialogs", QJsonObject{{"type", "boolean"}, {"description", "Show scale connection alert dialogs"}}},
                // Screensaver
                {"screensaverType", QJsonObject{{"type", "string"}, {"description", "Screensaver type"}}},
                {"dimDelayMinutes", QJsonObject{{"type", "integer"}, {"description", "Screen dim delay in minutes"}}},
                {"dimPercent", QJsonObject{{"type", "integer"}, {"description", "Screen dim percentage 0-100"}}},
                {"pipesSpeed", QJsonObject{{"type", "number"}, {"description", "Pipes screensaver speed"}}},
                {"pipesCameraSpeed", QJsonObject{{"type", "number"}, {"description", "Pipes camera speed"}}},
                {"pipesShowClock", QJsonObject{{"type", "boolean"}, {"description", "Show clock in pipes screensaver"}}},
                {"flipClockUse3D", QJsonObject{{"type", "boolean"}, {"description", "Use 3D flip clock"}}},
                {"videosShowClock", QJsonObject{{"type", "boolean"}, {"description", "Show clock in video screensaver"}}},
                {"cacheEnabled", QJsonObject{{"type", "boolean"}, {"description", "Enable screensaver video cache"}}},
                {"attractorShowClock", QJsonObject{{"type", "boolean"}, {"description", "Show clock in attractor screensaver"}}},
                {"imageDisplayDuration", QJsonObject{{"type", "integer"}, {"description", "Image display duration in seconds"}}},
                {"showDateOnPersonal", QJsonObject{{"type", "boolean"}, {"description", "Show date on personal media"}}},
                {"shotMapShape", QJsonObject{{"type", "string"}, {"description", "Shot map globe shape"}}},
                {"shotMapTexture", QJsonObject{{"type", "string"}, {"description", "Shot map globe texture"}}},
                {"shotMapShowClock", QJsonObject{{"type", "boolean"}, {"description", "Show clock in shot map"}}},
                {"shotMapShowProfiles", QJsonObject{{"type", "boolean"}, {"description", "Show profiles in shot map"}}},
                {"shotMapShowTerminator", QJsonObject{{"type", "boolean"}, {"description", "Show day/night terminator in shot map"}}},
                // Accessibility
                {"accessibilityEnabled", QJsonObject{{"type", "boolean"}, {"description", "Enable accessibility features"}}},
                {"ttsEnabled", QJsonObject{{"type", "boolean"}, {"description", "Enable text-to-speech"}}},
                {"tickEnabled", QJsonObject{{"type", "boolean"}, {"description", "Enable tick sounds"}}},
                {"tickSoundIndex", QJsonObject{{"type", "integer"}, {"description", "Tick sound index 1-4"}}},
                {"tickVolume", QJsonObject{{"type", "integer"}, {"description", "Tick volume 0-100"}}},
                {"extractionAnnouncementsEnabled", QJsonObject{{"type", "boolean"}, {"description", "Enable extraction announcements"}}},
                {"extractionAnnouncementMode", QJsonObject{{"type", "string"}, {"description", "Announcement mode: 'timed', 'milestones_only', 'both'"}}},
                {"extractionAnnouncementInterval", QJsonObject{{"type", "integer"}, {"description", "Announcement interval in seconds"}}},
                // AI
                {"aiProvider", QJsonObject{{"type", "string"}, {"description", "AI provider name"}}},
                {"aiModel", QJsonObject{{"type", "string"}, {"description", "Model id for the active provider; valid ids in settings_get 'aiAvailableModels'"}}},
                {"mcpEnabled", QJsonObject{{"type", "boolean"}, {"description", "Enable MCP server"}}},
                {"mcpAccessLevel", QJsonObject{{"type", "integer"}, {"description", "MCP access level: 0=monitor, 1=control, 2=full"}}},
                {"mcpConfirmationLevel", QJsonObject{{"type", "integer"}, {"description", "MCP confirmation: 0=none, 1=dangerous, 2=all"}}},
                {"discussShotApp", QJsonObject{{"type", "integer"}, {"description", "Discuss Shot app: 0 Claude, 1 Claude Web, 2 ChatGPT, 3 Gemini, 4 Grok, 5 Custom, 6 None, 7 Claude Desktop"}}},
                {"discussShotCustomUrl", QJsonObject{{"type", "string"}, {"description", "Custom URL for Discuss Shot"}}},
                {"ollamaEndpoint", QJsonObject{{"type", "string"}, {"description", "Ollama endpoint URL"}}},
                {"ollamaModel", QJsonObject{{"type", "string"}, {"description", "Ollama model name"}}},
                {"openaiEndpoint", QJsonObject{{"type", "string"}, {"description", "Custom OpenAI-compatible endpoint URL (empty for default)"}}},
                {"anthropicEndpoint", QJsonObject{{"type", "string"}, {"description", "Custom Anthropic-compatible endpoint URL (empty for default)"}}},
                // MQTT
                {"mqttEnabled", QJsonObject{{"type", "boolean"}, {"description", "Enable MQTT"}}},
                {"mqttBrokerHost", QJsonObject{{"type", "string"}, {"description", "MQTT broker hostname"}}},
                {"mqttBrokerPort", QJsonObject{{"type", "integer"}, {"description", "MQTT broker port"}}},
                {"mqttUsername", QJsonObject{{"type", "string"}, {"description", "MQTT username"}}},
                {"mqttBaseTopic", QJsonObject{{"type", "string"}, {"description", "MQTT base topic"}}},
                {"mqttPublishInterval", QJsonObject{{"type", "integer"}, {"description", "MQTT publish interval in milliseconds"}}},
                {"mqttRetainMessages", QJsonObject{{"type", "boolean"}, {"description", "Retain MQTT messages"}}},
                {"mqttHomeAssistantDiscovery", QJsonObject{{"type", "boolean"}, {"description", "Enable Home Assistant MQTT discovery"}}},
                {"mqttClientId", QJsonObject{{"type", "string"}, {"description", "MQTT client ID"}}},
                {"mqttUseTls", QJsonObject{{"type", "boolean"}, {"description", "Encrypt the MQTT connection (TLS); certificate is always verified"}}},
                {"mqttCaCertificate", QJsonObject{{"type", "string"}, {"description", "PEM CA certificate to trust for a self-signed broker; empty for system CAs only"}}},
                // Themes
                {"activeThemeName", QJsonObject{{"type", "string"}, {"description", "Active theme name"}}},
                {"activeShader", QJsonObject{{"type", "string"}, {"description", "Active screen shader (empty for none, 'crt' for CRT)"}}},
                // Shot Upload: a switch per destination, one set of upload settings
                {"visualizerEnabled", QJsonObject{{"type", "boolean"}, {"description", "Upload to visualizer.coffee (needs its account)"}}},
                {"decentEnabled", QJsonObject{{"type", "boolean"}, {"description", "Upload to the Decent account (needs it linked in the app)"}}},
                {"uploadAutomatically", QJsonObject{{"type", "boolean"}, {"description", "Upload each shot when it finishes, to every destination switched on"}}},
                {"updateAutomatically", QJsonObject{{"type", "boolean"}, {"description", "Send a shot's edits to every destination already holding it"}}},
                {"uploadMinDurationSec", QJsonObject{{"type", "number"}, {"description", "Shots shorter than this are not uploaded (seconds)"}}},
                {"visualizerShowAfterShot", QJsonObject{{"type", "boolean"}, {"description", "Show visualizer after shot"}}},
                {"visualizerClearNotesOnStart", QJsonObject{{"type", "boolean"}, {"description", "Clear notes when starting a shot"}}},
                // Update
                {"autoCheckUpdates", QJsonObject{{"type", "boolean"}, {"description", "Auto-check for updates"}}},
                {"betaUpdatesEnabled", QJsonObject{{"type", "boolean"}, {"description", "Enable beta update channel"}}},
                // Data
                {"webSecurityEnabled", QJsonObject{{"type", "boolean"}, {"description", "Enable web security (TOTP auth)"}}},
                {"dailyBackupHour", QJsonObject{{"type", "integer"}, {"description", "Daily backup hour (0-23)"}}},
                {"shotServerEnabled", QJsonObject{{"type", "boolean"}, {"description", "Enable web server"}}},
                {"shotServerPort", QJsonObject{{"type", "integer"}, {"description", "Web server port"}}},
                // History
                {"shotHistorySortField", QJsonObject{{"type", "string"}, {"description", "Shot history sort field"}}},
                {"shotHistorySortDirection", QJsonObject{{"type", "string"}, {"description", "Shot history sort direction"}}},
                // Language
                {"currentLanguage", QJsonObject{{"type", "string"}, {"description", "App language code (e.g., 'en', 'de', 'ja')"}}},
                // Debug
                {"simulationMode", QJsonObject{{"type", "boolean"}, {"description",
                    "Enable DE1 simulator. Rejected on builds without a simulator - check "
                    "simulatorAvailable from settings_get first."}}},
                {"simulatorSerialNumber", QJsonObject{{"type", "string"}, {"description",
                    "Serial the simulator reports until the app restarts; never saved. Empty = SIM-DE1."}}},
                // Battery
                {"chargingMode", QJsonObject{{"type", "integer"}, {"description", "Smart charging mode"}}},
                {"usbChargerEnabled", QJsonObject{{"type", "boolean"}, {"description",
                    "false keeps the DE1 USB port off (device not charged from the DE1); chargingMode then has no effect"}}},
                // Heater calibration (values in display units — same as QML sliders)
                {"heaterIdleTempC", QJsonObject{{"type", "number"}, {"description", "Heater idle temperature in Celsius (0.0-99.0)"}}},
                {"heaterWarmupFlowMlPerSec", QJsonObject{{"type", "number"}, {"description", "Heater warmup flow rate in mL/s (0.5-6.0)"}}},
                {"heaterTestFlowMlPerSec", QJsonObject{{"type", "number"}, {"description", "Heater test flow rate in mL/s (0.5-8.0)"}}},
                {"heaterWarmupTimeoutSec", QJsonObject{{"type", "number"}, {"description", "Heater warmup timeout in seconds (1.0-30.0)"}}},
                // Auto-favorites
                {"autoFavoritesGroupBy", QJsonObject{{"type", "string"}, {"description", "Auto-favorites group by field"}}},
                {"autoFavoritesMaxItems", QJsonObject{{"type", "integer"}, {"description", "Max auto-favorites items"}}},
                {"autoFavoritesOpenBrewSettings", QJsonObject{{"type", "boolean"}, {"description", "Open brew settings on favorite select"}}},
                {"autoFavoritesHideUnrated", QJsonObject{{"type", "boolean"}, {"description", "Hide unrated shots from auto-favorites"}}},
                // Confirmation
                {"confirmed", QJsonObject{{"type", "boolean"}, {"description", "Set to true after user confirms this action in chat"}}}
            }}
        };
    registry->registerAsyncTool(
        "settings_set",
        "Update any app setting on the device, across all settings tabs. Brew Settings fields apply "
        "like its OK button, without starting a shot and without editing the profile: dose "
        "(dyeBeanWeight), grind (dyeGrinderSetting, dyeGrinderRpm), stop-at (targetWeight) or ratio "
        "(yieldRatio), temperature (espressoTemperature), clearBrewOverrides. API keys and passwords "
        "are excluded. Only call this when the user explicitly asks to change something. Details: "
        "get_agent_file topic \"settings_set\".",
        settingsSetSchema,
        [profileManager, settings, accessibility, screensaver, translation, battery, aiManager, mainController](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!settings) {
                respond(QJsonObject{{"error", "Settings not available"}});
                return;
            }

            for (const char* key : {"ollamaEndpoint", "openaiEndpoint", "anthropicEndpoint"}) {
                if (args.contains(key) && !SettingsAI::isValidEndpoint(args[key].toString())) {
                    respond(QJsonObject{{"error", QString("Invalid %1: must be empty or an http(s) URL")
                                                       .arg(QLatin1StringView(key))}});
                    return;
                }
            }

            QString aiModelTargetProvider;
            if (args.contains("aiModel")) {
                const QString modelId = args["aiModel"].toString();
                aiModelTargetProvider = args.contains("aiProvider")
                    ? args["aiProvider"].toString()
                    : settings->ai()->aiProvider();
                if (!aiManager) {
                    respond(QJsonObject{{"error", "AI manager unavailable; cannot set aiModel"}});
                    return;
                }
                const QVariantList catalog = aiManager->availableModels(aiModelTargetProvider);
                if (catalog.isEmpty()) {
                    // Every cloud provider has a catalog; Ollama has its own
                    // free-text model field.
                    QString hint;
                    if (aiModelTargetProvider == QStringLiteral("ollama"))
                        hint = QStringLiteral(" Set ollamaModel instead.");
                    else
                        hint = QStringLiteral(" Unknown provider.");
                    respond(QJsonObject{{"error", QString("Provider '%1' has no selectable models via aiModel.%2").arg(aiModelTargetProvider, hint)}});
                    return;
                }
                QStringList validIds;
                for (const QVariant& m : catalog)
                    validIds << m.toMap().value("id").toString();
                if (!validIds.contains(modelId)) {
                    respond(QJsonObject{
                        {"error", QString("Invalid aiModel '%1' for provider '%2'").arg(modelId, aiModelTargetProvider)},
                        {"validModels", QJsonArray::fromStringList(validIds)}
                    });
                    return;
                }
            }

            QStringList updated;
            // Run together on the main thread once every key has validated.
            QVector<std::function<void()>> setters;
            auto addSetter = [&setters](std::function<void()> fn) { setters.append(std::move(fn)); };

            // === Brew Settings: yield and temperature overrides ===
            // Brew overrides like Brew Settings OK, never a profile edit (that is
            // profiles_edit_params). Applied by the LAST setter below, so a dose in
            // the same call lands before a ratio resolves against it.
            const bool setYieldG = args.contains("targetWeight");
            const bool setYieldRatio = args.contains("yieldRatio");
            const bool setBrewTemp = args.contains("espressoTemperature");
            const bool clearBrew = args.value("clearBrewOverrides").toBool();
            if (setYieldG && setYieldRatio) {
                respond(QJsonObject{{"error", "targetWeight and yieldRatio are mutually exclusive: the brew holds one yield anchor, a gram target or a ratio of the dose. Send exactly one."}});
                return;
            }
            if (clearBrew && (setYieldG || setYieldRatio || setBrewTemp)) {
                respond(QJsonObject{{"error", "clearBrewOverrides restores the baseline; send it without targetWeight, yieldRatio or espressoTemperature."}});
                return;
            }
            for (const char* key : {"targetWeight", "yieldRatio", "ratioPreset1",
                                    "ratioPreset2", "ratioPreset3", "doseCupTareWeight"}) {
                const QString k = QLatin1String(key);
                if (args.value(k).toDouble() < 0) {
                    respond(QJsonObject{{"error", QStringLiteral("'%1' must be a non-negative number.").arg(k)}});
                    return;
                }
            }
            // Clear restores the recipe's yield; before its row loads (startup
            // restore) there is no recipe to restore from.
            if (clearBrew && settings->dye()->activeRecipeId() >= 0
                && (!mainController || mainController->activeRecipe().isEmpty())) {
                respond(QJsonObject{{"error", "The active recipe is still loading; retry clearBrewOverrides in a moment."}});
                return;
            }
            // The web page re-asks for the MQTT password before these; settings_set cannot
            // carry it (mqttPassword is excluded), so it may not make them at all.
            if (const QStringList exposing = settings->mqtt()->passwordExposingChanges(args); !exposing.isEmpty()) {
                respond(QJsonObject{{"error", QStringLiteral("%1 would send the stored MQTT password to a different broker "
                                                             "or unencrypted. Change it in the app or the web settings page, "
                                                             "which ask for the password again.").arg(exposing.join(", "))}});
                return;
            }
            if (args.contains("mqttCaCertificate")) {
                const QString pem = args.value("mqttCaCertificate").toString().trimmed();
                if (!pem.isEmpty() && SettingsMqtt::describeCaCertificate(pem).isEmpty()) {
                    respond(QJsonObject{{"error", "'mqttCaCertificate' is not a PEM certificate."}});
                    return;
                }
            }
            const bool applyBrew = setYieldG || setYieldRatio || setBrewTemp || clearBrew;
            if (applyBrew && !profileManager) {
                respond(QJsonObject{{"error", "Profile manager not available"}});
                return;
            }
            if (setYieldG) updated << "targetWeight";
            if (setYieldRatio) updated << "yieldRatio";
            if (setBrewTemp) updated << "espressoTemperature";
            if (clearBrew) updated << "clearBrewOverrides";

            // === Steam ===
            if (args.contains("steamTemperature")) {
                double v = args["steamTemperature"].toDouble();
                addSetter([settings, v]() { settings->brew()->setSteamTemperature(v); });
                updated << "steamTemperature";
            }
            if (args.contains("steamTimeout")) {
                int v = args["steamTimeout"].toInt();
                addSetter([settings, v]() { settings->brew()->setSteamTimeout(v); });
                updated << "steamTimeout";
            }
            if (args.contains("steamFlowMlPerSec")) {
                int v = scaledSettingValue(args["steamFlowMlPerSec"].toDouble(), 100.0);
                addSetter([settings, v]() { settings->brew()->setSteamFlow(v); });
                updated << "steamFlowMlPerSec";
            }
            if (args.contains("milkTargetC")) {
                double v = args["milkTargetC"].toDouble();
                addSetter([settings, v]() { settings->brew()->setMilkTargetC(v); });
                updated << "milkTargetC";
            }
            if (args.contains("keepWarmWhenIdle")) {
                bool v = args["keepWarmWhenIdle"].toBool();
                addSetter([settings, v]() { settings->brew()->setKeepWarmWhenIdle(v); });
                updated << "keepWarmWhenIdle";
            }
            if (args.contains("letRecipeDecide")) {
                bool v = args["letRecipeDecide"].toBool();
                addSetter([settings, v]() { settings->brew()->setLetRecipeDecide(v); });
                updated << "letRecipeDecide";
            }
            if (args.contains("steamAutoFlushSeconds")) {
                int v = args["steamAutoFlushSeconds"].toInt();
                addSetter([settings, v]() { settings->brew()->setSteamAutoFlushSeconds(v); });
                updated << "steamAutoFlushSeconds";
            }
            if (args.contains("steamTwoTapStop")) {
                bool v = args["steamTwoTapStop"].toBool();
                auto* hw = settings->hardware();
                addSetter([hw, v]() { hw->setSteamTwoTapStop(v); });
                updated << "steamTwoTapStop";
            }

            // === Hot water ===
            if (args.contains("waterTemperature")) {
                double v = args["waterTemperature"].toDouble();
                addSetter([settings, v]() { settings->brew()->setWaterTemperature(v); });
                updated << "waterTemperature";
            }
            if (args.contains("waterVolume")) {
                int v = args["waterVolume"].toInt();
                addSetter([settings, v]() { settings->brew()->setWaterVolume(v); });
                updated << "waterVolume";
            }
            if (args.contains("waterVolumeMode")) {
                QString v = args["waterVolumeMode"].toString();
                addSetter([settings, v]() { settings->brew()->setWaterVolumeMode(v); });
                updated << "waterVolumeMode";
            }
            if (args.contains("hotWaterFlowRateMlPerSec")) {
                int v = scaledSettingValue(args["hotWaterFlowRateMlPerSec"].toDouble(), 10.0);
                auto* hw = settings->hardware();
                addSetter([hw, v]() { hw->setHotWaterFlowRate(v); });
                updated << "hotWaterFlowRateMlPerSec";
            }

            // === Flush ===
            if (args.contains("flushFlowMlPerSec")) {
                double v = args["flushFlowMlPerSec"].toDouble();
                addSetter([settings, v]() { settings->brew()->setFlushFlow(v); });
                updated << "flushFlowMlPerSec";
            }
            if (args.contains("flushSeconds")) {
                double v = args["flushSeconds"].toDouble();
                addSetter([settings, v]() { settings->brew()->setFlushSeconds(v); });
                updated << "flushSeconds";
            }

            // === DYE metadata ===
            if (args.contains("dyeBeanBrand")) {
                QString v = args["dyeBeanBrand"].toString();
                addSetter([settings, v]() { settings->dye()->setDyeBeanBrand(v); });
                updated << "dyeBeanBrand";
            }
            if (args.contains("dyeBeanType")) {
                QString v = args["dyeBeanType"].toString();
                addSetter([settings, v]() { settings->dye()->setDyeBeanType(v); });
                updated << "dyeBeanType";
            }
            if (args.contains("dyeRoastDate")) {
                QString v = args["dyeRoastDate"].toString();
                addSetter([settings, v]() { settings->dye()->setDyeRoastDate(v); });
                updated << "dyeRoastDate";
            }
            if (args.contains("dyeRoastLevel")) {
                QString v = args["dyeRoastLevel"].toString();
                addSetter([settings, v]() { settings->dye()->setDyeRoastLevel(v); });
                updated << "dyeRoastLevel";
            }
            if (args.contains("dyeGrinderSetting")) {
                QString v = args["dyeGrinderSetting"].toString();
                addSetter([settings, v]() { settings->dye()->setDyeGrinderSetting(v); });
                updated << "dyeGrinderSetting";
            }
            if (args.contains("dyeGrinderRpm")) {
                int v = args["dyeGrinderRpm"].toInt();
                addSetter([settings, v]() { settings->dye()->setDyeGrinderRpm(v); });
                updated << "dyeGrinderRpm";
            }
            if (args.contains("dyeBeanWeight")) {
                double v = args["dyeBeanWeight"].toDouble();
                addSetter([settings, v]() { settings->dye()->setDyeBeanWeight(v); });
                updated << "dyeBeanWeight";
            }
            if (args.contains("dyeDrinkWeight")) {
                double v = args["dyeDrinkWeight"].toDouble();
                addSetter([settings, v]() { settings->dye()->setDyeDrinkWeight(v); });
                updated << "dyeDrinkWeight";
            }
            // No dyeDrinkTds/dyeDrinkEy or enjoyment: session-scratch values get
            // snapshotted into whatever shot completes next (see settings_dye.h).
            // shots_update patches a saved shot.
            if (args.contains("dyeShotNotes")) {
                QString v = args["dyeShotNotes"].toString();
                addSetter([settings, v]() { settings->dye()->setDyeShotNotes(v); });
                updated << "dyeShotNotes";
            }
            if (args.contains("dyeBarista")) {
                QString v = args["dyeBarista"].toString();
                addSetter([settings, v]() { settings->dye()->setDyeBarista(v); });
                updated << "dyeBarista";
            }

            // === Machine ===
            if (args.contains("themeMode")) {
                QString v = args["themeMode"].toString();
                addSetter([settings, v]() { settings->theme()->setThemeMode(v); });
                updated << "themeMode";
            }
            if (args.contains("darkThemeName")) {
                QString v = args["darkThemeName"].toString();
                addSetter([settings, v]() { settings->theme()->setDarkThemeName(v); });
                updated << "darkThemeName";
            }
            if (args.contains("lightThemeName")) {
                QString v = args["lightThemeName"].toString();
                addSetter([settings, v]() { settings->theme()->setLightThemeName(v); });
                updated << "lightThemeName";
            }
            if (args.contains("autoSleepMinutes")) {
                int v = args["autoSleepMinutes"].toInt();
                addSetter([settings, v]() { settings->autoWake()->setAutoSleepMinutes(v); });
                updated << "autoSleepMinutes";
            }
            if (args.contains("postShotReviewTimeout")) {
                int v = args["postShotReviewTimeout"].toInt();
                addSetter([settings, v]() { settings->setValue("postShotReviewTimeout", v); });
                updated << "postShotReviewTimeout";
            }
            if (args.contains("refillKitOverride")) {
                int v = args["refillKitOverride"].toInt();
                addSetter([settings, v]() { settings->app()->setRefillKitOverride(v); });
                updated << "refillKitOverride";
            }
            if (args.contains("waterRefillPoint")) {
                int v = args["waterRefillPoint"].toInt();
                addSetter([settings, v]() { settings->app()->setWaterRefillPoint(v); });
                updated << "waterRefillPoint";
            }
            if (args.contains("waterLevelDisplayUnit")) {
                QString v = args["waterLevelDisplayUnit"].toString();
                addSetter([settings, v]() { settings->app()->setWaterLevelDisplayUnit(v); });
                updated << "waterLevelDisplayUnit";
            }
            if (args.contains("useFlowScale")) {
                bool v = args["useFlowScale"].toBool();
                addSetter([settings, v]() { settings->setUseFlowScale(v); });
                updated << "useFlowScale";
            }
            if (args.contains("screenBrightness")) {
                double v = args["screenBrightness"].toDouble();
                addSetter([settings, v]() { settings->theme()->setScreenBrightness(v); });
                updated << "screenBrightness";
            }
            if (args.contains("launcherMode")) {
                bool v = args["launcherMode"].toBool();
                addSetter([settings, v]() { settings->app()->setLauncherMode(v); });
                updated << "launcherMode";
            }
            if (args.contains("flowCalibrationMultiplier")) {
                double v = args["flowCalibrationMultiplier"].toDouble();
                addSetter([settings, v]() { settings->calibration()->setFlowCalibrationMultiplier(v); });
                updated << "flowCalibrationMultiplier";
            }
            if (args.contains("autoFlowCalibration")) {
                bool v = args["autoFlowCalibration"].toBool();
                addSetter([settings, v]() { settings->calibration()->setAutoFlowCalibration(v); });
                updated << "autoFlowCalibration";
            }
            if (args.contains("ignoreVolumeWithScale")) {
                bool v = args["ignoreVolumeWithScale"].toBool();
                addSetter([settings, v]() { settings->brew()->setIgnoreVolumeWithScale(v); });
                updated << "ignoreVolumeWithScale";
            }
            {
                auto* aw = settings->autoWake();
                if (args.contains("autoWakeEnabled")) {
                    bool v = args["autoWakeEnabled"].toBool();
                    addSetter([aw, v]() { aw->setAutoWakeEnabled(v); });
                    updated << "autoWakeEnabled";
                }
                if (args.contains("autoWakeStayAwakeEnabled")) {
                    bool v = args["autoWakeStayAwakeEnabled"].toBool();
                    addSetter([aw, v]() { aw->setAutoWakeStayAwakeEnabled(v); });
                    updated << "autoWakeStayAwakeEnabled";
                }
                if (args.contains("autoWakeStayAwakeMinutes")) {
                    int v = args["autoWakeStayAwakeMinutes"].toInt();
                    addSetter([aw, v]() { aw->setAutoWakeStayAwakeMinutes(v); });
                    updated << "autoWakeStayAwakeMinutes";
                }
            }

            // === Connections ===
            if (args.contains("usbSerialEnabled")) {
                bool v = args["usbSerialEnabled"].toBool();
                addSetter([settings, v]() { settings->setUsbSerialEnabled(v); });
                updated << "usbSerialEnabled";
            }
            if (args.contains("showScaleDialogs")) {
                bool v = args["showScaleDialogs"].toBool();
                addSetter([settings, v]() { settings->setShowScaleDialogs(v); });
                updated << "showScaleDialogs";
            }

            // === Screensaver ===
            if (screensaver) {
                if (args.contains("screensaverType")) {
                    QString v = args["screensaverType"].toString();
                    addSetter([screensaver, v]() { screensaver->setScreensaverType(v); });
                    updated << "screensaverType";
                }
                if (args.contains("dimDelayMinutes")) {
                    int v = args["dimDelayMinutes"].toInt();
                    addSetter([screensaver, v]() { screensaver->setDimDelayMinutes(v); });
                    updated << "dimDelayMinutes";
                }
                if (args.contains("dimPercent")) {
                    int v = args["dimPercent"].toInt();
                    addSetter([screensaver, v]() { screensaver->setDimPercent(v); });
                    updated << "dimPercent";
                }
                if (args.contains("pipesSpeed")) {
                    double v = args["pipesSpeed"].toDouble();
                    addSetter([screensaver, v]() { screensaver->setPipesSpeed(v); });
                    updated << "pipesSpeed";
                }
                if (args.contains("pipesCameraSpeed")) {
                    double v = args["pipesCameraSpeed"].toDouble();
                    addSetter([screensaver, v]() { screensaver->setPipesCameraSpeed(v); });
                    updated << "pipesCameraSpeed";
                }
                if (args.contains("pipesShowClock")) {
                    bool v = args["pipesShowClock"].toBool();
                    addSetter([screensaver, v]() { screensaver->setPipesShowClock(v); });
                    updated << "pipesShowClock";
                }
                if (args.contains("flipClockUse3D")) {
                    bool v = args["flipClockUse3D"].toBool();
                    addSetter([screensaver, v]() { screensaver->setFlipClockUse3D(v); });
                    updated << "flipClockUse3D";
                }
                if (args.contains("videosShowClock")) {
                    bool v = args["videosShowClock"].toBool();
                    addSetter([screensaver, v]() { screensaver->setVideosShowClock(v); });
                    updated << "videosShowClock";
                }
                if (args.contains("cacheEnabled")) {
                    bool v = args["cacheEnabled"].toBool();
                    addSetter([screensaver, v]() { screensaver->setCacheEnabled(v); });
                    updated << "cacheEnabled";
                }
                if (args.contains("attractorShowClock")) {
                    bool v = args["attractorShowClock"].toBool();
                    addSetter([screensaver, v]() { screensaver->setAttractorShowClock(v); });
                    updated << "attractorShowClock";
                }
                if (args.contains("imageDisplayDuration")) {
                    int v = args["imageDisplayDuration"].toInt();
                    addSetter([screensaver, v]() { screensaver->setImageDisplayDuration(v); });
                    updated << "imageDisplayDuration";
                }
                if (args.contains("showDateOnPersonal")) {
                    bool v = args["showDateOnPersonal"].toBool();
                    addSetter([screensaver, v]() { screensaver->setShowDateOnPersonal(v); });
                    updated << "showDateOnPersonal";
                }
                if (args.contains("shotMapShape")) {
                    QString v = args["shotMapShape"].toString();
                    addSetter([screensaver, v]() { screensaver->setShotMapShape(v); });
                    updated << "shotMapShape";
                }
                if (args.contains("shotMapTexture")) {
                    QString v = args["shotMapTexture"].toString();
                    addSetter([screensaver, v]() { screensaver->setShotMapTexture(v); });
                    updated << "shotMapTexture";
                }
                if (args.contains("shotMapShowClock")) {
                    bool v = args["shotMapShowClock"].toBool();
                    addSetter([screensaver, v]() { screensaver->setShotMapShowClock(v); });
                    updated << "shotMapShowClock";
                }
                if (args.contains("shotMapShowProfiles")) {
                    bool v = args["shotMapShowProfiles"].toBool();
                    addSetter([screensaver, v]() { screensaver->setShotMapShowProfiles(v); });
                    updated << "shotMapShowProfiles";
                }
                if (args.contains("shotMapShowTerminator")) {
                    bool v = args["shotMapShowTerminator"].toBool();
                    addSetter([screensaver, v]() { screensaver->setShotMapShowTerminator(v); });
                    updated << "shotMapShowTerminator";
                }
            }

            // === Accessibility ===
            if (accessibility) {
                if (args.contains("accessibilityEnabled")) {
                    bool v = args["accessibilityEnabled"].toBool();
                    addSetter([accessibility, v]() { accessibility->setEnabled(v); });
                    updated << "accessibilityEnabled";
                }
                if (args.contains("ttsEnabled")) {
                    bool v = args["ttsEnabled"].toBool();
                    addSetter([accessibility, v]() { accessibility->setTtsEnabled(v); });
                    updated << "ttsEnabled";
                }
                if (args.contains("tickEnabled")) {
                    bool v = args["tickEnabled"].toBool();
                    addSetter([accessibility, v]() { accessibility->setTickEnabled(v); });
                    updated << "tickEnabled";
                }
                if (args.contains("tickSoundIndex")) {
                    int v = args["tickSoundIndex"].toInt();
                    addSetter([accessibility, v]() { accessibility->setTickSoundIndex(v); });
                    updated << "tickSoundIndex";
                }
                if (args.contains("tickVolume")) {
                    int v = qBound(0, args["tickVolume"].toInt(), 100);
                    addSetter([accessibility, v]() { accessibility->setTickVolume(v); });
                    updated << "tickVolume";
                }
                if (args.contains("extractionAnnouncementsEnabled")) {
                    bool v = args["extractionAnnouncementsEnabled"].toBool();
                    addSetter([accessibility, v]() { accessibility->setExtractionAnnouncementsEnabled(v); });
                    updated << "extractionAnnouncementsEnabled";
                }
                if (args.contains("extractionAnnouncementMode")) {
                    QString v = args["extractionAnnouncementMode"].toString();
                    addSetter([accessibility, v]() { accessibility->setExtractionAnnouncementMode(v); });
                    updated << "extractionAnnouncementMode";
                }
                if (args.contains("extractionAnnouncementInterval")) {
                    int v = args["extractionAnnouncementInterval"].toInt();
                    addSetter([accessibility, v]() { accessibility->setExtractionAnnouncementInterval(v); });
                    updated << "extractionAnnouncementInterval";
                }
            }

            // === AI ===
            {
                auto* a = settings->ai();
                if (args.contains("aiProvider")) {
                    QString v = args["aiProvider"].toString();
                    addSetter([a, v]() { a->setAiProvider(v); });
                    updated << "aiProvider";
                }
                if (args.contains("aiModel")) {
                    // Validated above; aiModelTargetProvider is resolved there.
                    const QString v = args["aiModel"].toString();
                    const QString provider = aiModelTargetProvider;
                    addSetter([a, provider, v]() { a->setProviderModel(provider, v); });
                    updated << "aiModel";
                }
                if (args.contains("ollamaEndpoint")) {
                    QString v = args["ollamaEndpoint"].toString();
                    addSetter([a, v]() { a->setOllamaEndpoint(v); });
                    updated << "ollamaEndpoint";
                }
                if (args.contains("openaiEndpoint")) {
                    QString v = args["openaiEndpoint"].toString();
                    addSetter([a, v]() { a->setOpenaiEndpoint(v); });
                    updated << "openaiEndpoint";
                }
                if (args.contains("anthropicEndpoint")) {
                    QString v = args["anthropicEndpoint"].toString();
                    addSetter([a, v]() { a->setAnthropicEndpoint(v); });
                    updated << "anthropicEndpoint";
                }
                if (args.contains("ollamaModel")) {
                    QString v = args["ollamaModel"].toString();
                    addSetter([a, v]() { a->setOllamaModel(v); });
                    updated << "ollamaModel";
                }
            }
            if (args.contains("mcpEnabled")) {
                bool v = args["mcpEnabled"].toBool();
                addSetter([settings, v]() { settings->mcp()->setMcpEnabled(v); });
                updated << "mcpEnabled";
            }
            if (args.contains("mcpAccessLevel")) {
                int v = qBound(0, args["mcpAccessLevel"].toInt(), 2);
                addSetter([settings, v]() { settings->mcp()->setMcpAccessLevel(v); });
                updated << "mcpAccessLevel";
            }
            if (args.contains("mcpConfirmationLevel")) {
                int v = qBound(0, args["mcpConfirmationLevel"].toInt(), 2);
                addSetter([settings, v]() { settings->mcp()->setMcpConfirmationLevel(v); });
                updated << "mcpConfirmationLevel";
            }
            if (args.contains("discussShotApp")) {
                int v = qBound(0, args["discussShotApp"].toInt(), settings->network()->discussAppClaudeDesktop());
                addSetter([settings, v]() { settings->network()->setDiscussShotApp(v); });
                updated << "discussShotApp";
            }
            if (args.contains("discussShotCustomUrl")) {
                QString v = args["discussShotCustomUrl"].toString();
                addSetter([settings, v]() { settings->network()->setDiscussShotCustomUrl(v); });
                updated << "discussShotCustomUrl";
            }

            // === MQTT ===
            {
                auto* m = settings->mqtt();
                if (args.contains("mqttEnabled")) {
                    bool v = args["mqttEnabled"].toBool();
                    addSetter([m, v]() { m->setMqttEnabled(v); });
                    updated << "mqttEnabled";
                }
                if (args.contains("mqttBrokerHost")) {
                    QString v = args["mqttBrokerHost"].toString();
                    addSetter([m, v]() { m->setMqttBrokerHost(v); });
                    updated << "mqttBrokerHost";
                }
                if (args.contains("mqttBrokerPort")) {
                    int v = args["mqttBrokerPort"].toInt();
                    addSetter([m, v]() { m->setMqttBrokerPort(v); });
                    updated << "mqttBrokerPort";
                }
                if (args.contains("mqttUsername")) {
                    QString v = args["mqttUsername"].toString();
                    addSetter([m, v]() { m->setMqttUsername(v); });
                    updated << "mqttUsername";
                }
                if (args.contains("mqttBaseTopic")) {
                    QString v = args["mqttBaseTopic"].toString();
                    addSetter([m, v]() { m->setMqttBaseTopic(v); });
                    updated << "mqttBaseTopic";
                }
                if (args.contains("mqttPublishInterval")) {
                    int v = args["mqttPublishInterval"].toInt();
                    addSetter([m, v]() { m->setMqttPublishInterval(v); });
                    updated << "mqttPublishInterval";
                }
                if (args.contains("mqttRetainMessages")) {
                    bool v = args["mqttRetainMessages"].toBool();
                    addSetter([m, v]() { m->setMqttRetainMessages(v); });
                    updated << "mqttRetainMessages";
                }
                if (args.contains("mqttHomeAssistantDiscovery")) {
                    bool v = args["mqttHomeAssistantDiscovery"].toBool();
                    addSetter([m, v]() { m->setMqttHomeAssistantDiscovery(v); });
                    updated << "mqttHomeAssistantDiscovery";
                }
                if (args.contains("mqttClientId")) {
                    QString v = args["mqttClientId"].toString();
                    addSetter([m, v]() { m->setMqttClientId(v); });
                    updated << "mqttClientId";
                }
                if (args.contains("mqttUseTls")) {
                    bool v = args["mqttUseTls"].toBool();
                    addSetter([m, v]() { m->setMqttUseTls(v); });
                    updated << "mqttUseTls";
                }
                if (args.contains("mqttCaCertificate")) {
                    QString v = args["mqttCaCertificate"].toString().trimmed();
                    addSetter([m, v]() { m->setMqttCaCertificate(v); });
                    updated << "mqttCaCertificate";
                }
                // mqttPassword excluded — sensitive
            }

            // === Themes ===
            if (args.contains("activeThemeName")) {
                QString v = args["activeThemeName"].toString();
                addSetter([settings, v]() { settings->theme()->setActiveThemeName(v); });
                updated << "activeThemeName";
            }
            if (args.contains("activeShader")) {
                QString v = args["activeShader"].toString();
                addSetter([settings, v]() { settings->theme()->setActiveShader(v); });
                updated << "activeShader";
            }

            // === Shot Upload ===
            if (args.contains("visualizerEnabled")) {
                bool v = args["visualizerEnabled"].toBool();
                addSetter([settings, v]() { settings->visualizer()->setVisualizerEnabled(v); });
                updated << "visualizerEnabled";
            }
            if (args.contains("decentEnabled")) {
                bool v = args["decentEnabled"].toBool();
                addSetter([settings, v]() { settings->decent()->setEnabled(v); });
                updated << "decentEnabled";
            }
            if (args.contains("uploadAutomatically")) {
                bool v = args["uploadAutomatically"].toBool();
                addSetter([settings, v]() { settings->upload()->setAutoUpload(v); });
                updated << "uploadAutomatically";
            }
            if (args.contains("updateAutomatically")) {
                bool v = args["updateAutomatically"].toBool();
                addSetter([settings, v]() { settings->upload()->setAutoUpdate(v); });
                updated << "updateAutomatically";
            }
            if (args.contains("uploadMinDurationSec")) {
                double v = args["uploadMinDurationSec"].toDouble();
                addSetter([settings, v]() { settings->upload()->setMinDuration(v); });
                updated << "uploadMinDurationSec";
            }
            if (args.contains("visualizerShowAfterShot")) {
                bool v = args["visualizerShowAfterShot"].toBool();
                addSetter([settings, v]() { settings->visualizer()->setVisualizerShowAfterShot(v); });
                updated << "visualizerShowAfterShot";
            }
            if (args.contains("visualizerClearNotesOnStart")) {
                bool v = args["visualizerClearNotesOnStart"].toBool();
                addSetter([settings, v]() { settings->visualizer()->setVisualizerClearNotesOnStart(v); });
                updated << "visualizerClearNotesOnStart";
            }
            // visualizerUsername/Password excluded — sensitive

            // === Update ===
            if (args.contains("autoCheckUpdates")) {
                bool v = args["autoCheckUpdates"].toBool();
                addSetter([settings, v]() { settings->app()->setAutoCheckUpdates(v); });
                updated << "autoCheckUpdates";
            }
            if (args.contains("betaUpdatesEnabled")) {
                bool v = args["betaUpdatesEnabled"].toBool();
                addSetter([settings, v]() { settings->app()->setBetaUpdatesEnabled(v); });
                updated << "betaUpdatesEnabled";
            }

            // === Data ===
            if (args.contains("webSecurityEnabled")) {
                bool v = args["webSecurityEnabled"].toBool();
                addSetter([settings, v]() { settings->network()->setWebSecurityEnabled(v); });
                updated << "webSecurityEnabled";
            }
            if (args.contains("dailyBackupHour")) {
                int v = qBound(0, args["dailyBackupHour"].toInt(), 23);
                addSetter([settings, v]() { settings->app()->setDailyBackupHour(v); });
                updated << "dailyBackupHour";
            }
            if (args.contains("shotServerEnabled")) {
                bool v = args["shotServerEnabled"].toBool();
                addSetter([settings, v]() { settings->network()->setShotServerEnabled(v); });
                updated << "shotServerEnabled";
            }
            if (args.contains("shotServerPort")) {
                int v = args["shotServerPort"].toInt();
                addSetter([settings, v]() { settings->network()->setShotServerPort(v); });
                updated << "shotServerPort";
            }

            // === History ===
            if (args.contains("shotHistorySortField")) {
                QString v = args["shotHistorySortField"].toString();
                addSetter([settings, v]() { settings->network()->setShotHistorySortField(v); });
                updated << "shotHistorySortField";
            }
            if (args.contains("shotHistorySortDirection")) {
                QString v = args["shotHistorySortDirection"].toString();
                addSetter([settings, v]() { settings->network()->setShotHistorySortDirection(v); });
                updated << "shotHistorySortDirection";
            }

            // === Language ===
            if (translation && args.contains("currentLanguage")) {
                QString v = args["currentLanguage"].toString();
                addSetter([translation, v]() { translation->setCurrentLanguage(v); });
                updated << "currentLanguage";
            }

            // === Debug ===
            if (args.contains("simulationMode")) {
                bool v = args["simulationMode"].toBool();
                // Refuse rather than report a write that cannot take effect:
                // tablet release builds have no simulator, so the setter ignores
                // `true`.
                if (v && !settings->app()->simulatorAvailable()) {
                    respond(QJsonObject{{"error",
                        "simulationMode is not available in this build - the DE1 simulator "
                        "is not included in tablet release builds. No settings were changed."}});
                    return;
                }
                addSetter([settings, v]() { settings->app()->setSimulationMode(v); });
                updated << "simulationMode";
            }
            if (args.contains("simulatorSerialNumber")) {
                DE1Device* device = mainController ? mainController->de1Device() : nullptr;
                if (!device) {
                    respond(QJsonObject{{"error", "No DE1 device object - no settings were changed."}});
                    return;
                }
                const QString v = args["simulatorSerialNumber"].toString();
                addSetter([device, v]() { device->setSimulatedSerialNumber(v); });
                updated << "simulatorSerialNumber";
            }

            // === Battery ===
            if (battery && args.contains("chargingMode")) {
                int v = args["chargingMode"].toInt();
                addSetter([battery, v]() { battery->setChargingMode(v); });
                updated << "chargingMode";
            }
            if (battery && args.contains("usbChargerEnabled")) {
                const bool v = args["usbChargerEnabled"].toBool();
                addSetter([battery, v]() { battery->setUsbChargerEnabled(v); });
                updated << "usbChargerEnabled";
            }

            // === Heater calibration (display units × 10 = internal storage) ===
            {
                auto* hw = settings->hardware();
                if (args.contains("heaterIdleTempC")) {
                    int v = scaledSettingValue(args["heaterIdleTempC"].toDouble(), 10.0);
                    addSetter([hw, v]() { hw->setHeaterIdleTemp(v); });
                    updated << "heaterIdleTempC";
                }
                if (args.contains("heaterWarmupFlowMlPerSec")) {
                    int v = scaledSettingValue(args["heaterWarmupFlowMlPerSec"].toDouble(), 10.0);
                    addSetter([hw, v]() { hw->setHeaterWarmupFlow(v); });
                    updated << "heaterWarmupFlowMlPerSec";
                }
                if (args.contains("heaterTestFlowMlPerSec")) {
                    int v = scaledSettingValue(args["heaterTestFlowMlPerSec"].toDouble(), 10.0);
                    addSetter([hw, v]() { hw->setHeaterTestFlow(v); });
                    updated << "heaterTestFlowMlPerSec";
                }
                if (args.contains("heaterWarmupTimeoutSec")) {
                    int v = scaledSettingValue(args["heaterWarmupTimeoutSec"].toDouble(), 10.0);
                    addSetter([hw, v]() { hw->setHeaterWarmupTimeout(v); });
                    updated << "heaterWarmupTimeoutSec";
                }
            }

            // === Auto-favorites ===
            if (args.contains("autoFavoritesGroupBy")) {
                QString v = args["autoFavoritesGroupBy"].toString();
                addSetter([settings, v]() { settings->network()->setAutoFavoritesGroupBy(v); });
                updated << "autoFavoritesGroupBy";
            }
            if (args.contains("autoFavoritesMaxItems")) {
                int v = args["autoFavoritesMaxItems"].toInt();
                addSetter([settings, v]() { settings->network()->setAutoFavoritesMaxItems(v); });
                updated << "autoFavoritesMaxItems";
            }
            if (args.contains("autoFavoritesOpenBrewSettings")) {
                bool v = args["autoFavoritesOpenBrewSettings"].toBool();
                addSetter([settings, v]() { settings->network()->setAutoFavoritesOpenBrewSettings(v); });
                updated << "autoFavoritesOpenBrewSettings";
            }
            if (args.contains("autoFavoritesHideUnrated")) {
                bool v = args["autoFavoritesHideUnrated"].toBool();
                addSetter([settings, v]() { settings->network()->setAutoFavoritesHideUnrated(v); });
                updated << "autoFavoritesHideUnrated";
            }

            const std::pair<const char*, void (SettingsBrew::*)(double)> brewNumberSetters[] = {
                {"ratioPreset1", &SettingsBrew::setRatioPreset1},
                {"ratioPreset2", &SettingsBrew::setRatioPreset2},
                {"ratioPreset3", &SettingsBrew::setRatioPreset3},
                {"doseCupTareWeight", &SettingsBrew::setDoseCupTareWeight}};
            for (const auto& entry : brewNumberSetters) {
                const char* key = entry.first;
                const auto setter = entry.second;  // C++17 lambdas cannot capture a structured binding
                if (!args.contains(key))
                    continue;
                const double v = args[key].toDouble();
                addSetter([settings, setter, v]() { (settings->brew()->*setter)(v); });
                updated << key;
            }
            if (args.contains("doseCaptureSoundEnabled")) {
                bool v = args["doseCaptureSoundEnabled"].toBool();
                addSetter([settings, v]() { settings->brew()->setDoseCaptureSoundEnabled(v); });
                updated << "doseCaptureSoundEnabled";
            }

            // Keep this the last setter (see the Brew Settings block above).
            if (applyBrew) {
                const double yieldG = args["targetWeight"].toDouble();
                const double yieldRatio = args["yieldRatio"].toDouble();
                const double brewTempC = args["espressoTemperature"].toDouble();
                addSetter([profileManager, settings, mainController, setYieldG, setYieldRatio,
                           setBrewTemp, clearBrew, yieldG, yieldRatio, brewTempC]() {
                    SettingsBrew* brew = settings->brew();
                    SettingsDye* dye = settings->dye();
                    // Unsent fields keep the live session values, as the dialog seeds from them.
                    QString mode = brew->brewYieldMode();
                    double value = brew->brewYieldOverride();
                    double tempC = brew->hasTemperatureOverride() ? brew->temperatureOverride()
                                                                  : profileManager->profileTargetTemperature();
                    if (clearBrew) {
                        const QVariantMap recipe = mainController
                            ? BrewBaseline::brewDesign(mainController->activeRecipe()) : QVariantMap();
                        const BrewBaseline::Yield baseline = BrewBaseline::resolveYield(
                            recipe, dye->activeBagYieldMode(), dye->activeBagYieldValue(),
                            profileManager->profileTargetWeight());
                        mode = baseline.isStoreAnchor() ? baseline.mode : YieldSpec::modeNone();
                        value = baseline.isStoreAnchor() ? baseline.value : 0.0;
                        tempC = BrewBaseline::temperatureC(recipe, profileManager->profileTargetTemperature());
                    }
                    if (setYieldG) {
                        mode = yieldG > 0 ? YieldSpec::modeAbsolute() : YieldSpec::modeNone();
                        value = yieldG > 0 ? YieldSpec::clampAbsolute(yieldG) : 0.0;
                    }
                    if (setYieldRatio) {
                        mode = yieldRatio > 0 ? YieldSpec::modeRatio() : YieldSpec::modeNone();
                        value = yieldRatio > 0 ? YieldSpec::clampRatio(yieldRatio) : 0.0;
                        if (yieldRatio > 0)
                            brew->setLastUsedRatio(value);
                    }
                    if (setBrewTemp)
                        tempC = brewTempC;
                    profileManager->activateBrewWithOverrides(dye->dyeBeanWeight(), value, mode, tempC,
                                                              dye->dyeGrinderSetting(), -1);
                });
            }

            if (updated.isEmpty()) {
                respond(QJsonObject{{"error", "No valid settings provided"}});
                return;
            }

            QJsonObject result;
            result["success"] = true;
            result["updated"] = QJsonArray::fromStringList(updated);

            if (setters.isEmpty()) {
                respond(result);
            } else {
                // Steam settings need no push: MainController watches the SettingsBrew
                // signals and re-sends the resolved target for every writer.
                QMetaObject::invokeMethod(qApp, [setters, respond, result, applyBrew, profileManager,
                                                 settings, args]() mutable {
                    for (const auto& setter : setters) setter();
                    if (applyBrew) {
                        const QJsonObject brewState = brewStateAfterSet(profileManager, settings, args);
                        result["brew"] = brewState;
                        MCP_INFO_TAGGED("settings_set", QStringLiteral("brew now %1 %2 -> stop at %3 g, %4 C")
                            .arg(brewState["brewYieldMode"].toString())
                            .arg(brewState["brewYieldValue"].toDouble())
                            .arg(brewState["targetWeightG"].toDouble(), 0, 'f', 1)
                            .arg(brewState["espressoTemperatureC"].toDouble(), 0, 'f', 1));
                    }
                    respond(result);
                }, Qt::QueuedConnection);
            }
        },
        "settings", McpTierCore);

    // auto_load — one tool over both auto-loads, because they are ONE setting with two
    // faces: pinning a profile clears a pinned recipe and vice versa; `target` makes
    // that structural.
    //
    // The recipe half lives here rather than in mcptools_recipes.cpp, whose
    // MainController calls would pull MainController's whole subsystem closure into
    // the auto-load tests.
    const McpToolHandler profileGetAutoLoad =
[profileManager, settings](const QJsonObject&) -> QJsonObject {
            QJsonObject result;
            if (!settings) {
                result["error"] = "Settings not available";
                return result;
            }
            const QString filename = settings->app()->autoLoadProfileFilename();
            result["filename"] = filename;
            result["revertMinutes"] = settings->app()->autoLoadRevertMinutes();
            if (!filename.isEmpty() && profileManager) {
                QVariantMap profile = profileManager->getProfileByFilename(filename);
                if (!profile.isEmpty()) {
                    result["title"] = profile["title"].toString();
                }
            }
            return result;
        };
    const McpAsyncToolHandler profileSetAutoLoad =
[profileManager, settings](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!settings || !profileManager) {
                respond(QJsonObject{{"error", "Settings or ProfileManager not available"}});
                return;
            }
            const QString filename = args["filename"].toString();
            if (filename.isEmpty()) {
                respond(QJsonObject{{"error", "filename is required"}});
                return;
            }
            if (!profileManager->profileExists(filename)) {
                respond(QJsonObject{{"error", "Profile not found: " + filename}});
                return;
            }
            if (!settings->app()->isFavoriteProfile(filename)) {
                respond(QJsonObject{{"error", "Profile is not a favorite"}});
                return;
            }

            const bool hasRevert = args.contains("revertMinutes");
            const int revertMinutes = hasRevert ? args["revertMinutes"].toInt() : -1;

            QMetaObject::invokeMethod(qApp, [settings, profileManager, filename, hasRevert, revertMinutes, respond]() {
                settings->app()->setAutoLoadProfileFilename(filename);
                if (hasRevert) {
                    settings->app()->setAutoLoadRevertMinutes(revertMinutes);
                }
                QJsonObject result;
                result["success"] = true;
                result["filename"] = filename;
                result["revertMinutes"] = settings->app()->autoLoadRevertMinutes();
                QVariantMap profile = profileManager->getProfileByFilename(filename);
                if (!profile.isEmpty()) {
                    result["title"] = profile["title"].toString();
                }
                respond(result);
            }, Qt::QueuedConnection);
        };
    const McpAsyncToolHandler profileClearAutoLoad =
[settings](const QJsonObject&, std::function<void(QJsonObject)> respond) {
            if (!settings) {
                respond(QJsonObject{{"error", "Settings not available"}});
                return;
            }
            QMetaObject::invokeMethod(qApp, [settings, respond]() {
                settings->app()->setAutoLoadProfileFilename("");
                respond(QJsonObject{{"success", true}});
            }, Qt::QueuedConnection);
        };
    const McpAsyncToolHandler recipeGetAutoLoad =
[shotHistory, settings](const QJsonObject&, std::function<void(QJsonObject)> respond) {
            if (!settings) {
                respond(QJsonObject{{"error", "Settings not available"}});
                return;
            }
            const qint64 recipeId = settings->dye()->autoLoadRecipeId();
            const int revertMinutes = settings->app()->autoLoadRevertMinutes();
            if (recipeId < 0) {
                QJsonObject result;
                result["recipeId"] = QJsonValue(QJsonValue::Null);
                result["revertMinutes"] = revertMinutes;
                respond(result);
                return;
            }
            if (!shotHistory || !shotHistory->isReady()) {
                // Configured but unverifiable: recipeId null would read as nothing pinned.
                respond(QJsonObject{{"error", "Storage not available"}});
                return;
            }
            const QString dbPath = shotHistory->databasePath();
            QThread* thread = QThread::create([dbPath, recipeId, revertMinutes, respond]() {
                QString name;
                bool found = false;
                const bool opened = withTempDb(dbPath, "mcp_recipe_get_auto_load", [&](QSqlDatabase& db) {
                    const Recipe r = RecipeStorage::loadRecipeStatic(db, recipeId);
                    if (r.isValid()) {
                        name = r.name;
                        found = true;
                    }
                });
                QMetaObject::invokeMethod(qApp, [opened, found, name, recipeId, revertMinutes, respond]() {
                    if (!opened) {
                        // Transient, not proof the row is gone. A stale id reports as
                        // unconfigured instead: the next auto-load trigger clears it.
                        respond(QJsonObject{{"error", "Could not open shot database"}});
                        return;
                    }
                    QJsonObject result;
                    result["recipeId"] = found ? QJsonValue(recipeId) : QJsonValue(QJsonValue::Null);
                    if (found)
                        result["name"] = name;
                    result["revertMinutes"] = revertMinutes;
                    respond(result);
                }, Qt::QueuedConnection);
            });
            QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->start();
        };
    const McpAsyncToolHandler recipeSetAutoLoad =
[shotHistory, settings](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            if (!settings) {
                respond(QJsonObject{{"error", "Settings not available"}});
                return;
            }
            if (!args.contains("recipeId")) {
                respond(QJsonObject{{"error", "recipeId is required"}});
                return;
            }
            const qint64 recipeId = args["recipeId"].toInteger();
            if (recipeId <= 0) {
                respond(QJsonObject{{"error", "recipeId must be a positive integer"}});
                return;
            }
            if (recipeId > std::numeric_limits<int>::max()) {
                respond(QJsonObject{{"error", "recipeId is out of range"}});
                return;
            }
            if (!shotHistory || !shotHistory->isReady()) {
                respond(QJsonObject{{"error", "Storage not available"}});
                return;
            }
            const bool hasRevert = args.contains("revertMinutes");
            const int revertMinutes = hasRevert ? args["revertMinutes"].toInt() : -1;
            const QString dbPath = shotHistory->databasePath();
            QThread* thread = QThread::create([dbPath, recipeId, hasRevert, revertMinutes, settings, respond]() {
                QString name;
                bool found = false;
                bool archived = false;
                const bool opened = withTempDb(dbPath, "mcp_recipe_set_auto_load", [&](QSqlDatabase& db) {
                    const Recipe r = RecipeStorage::loadRecipeStatic(db, recipeId);
                    if (r.isValid()) {
                        found = true;
                        name = r.name;
                        archived = r.archived;
                    }
                });
                QMetaObject::invokeMethod(qApp, [opened, found, archived, name, recipeId, hasRevert, revertMinutes, settings, respond]() {
                    if (!opened) {
                        respond(QJsonObject{{"error", "Could not open shot database"}});
                        return;
                    }
                    if (!found) {
                        respond(QJsonObject{{"error", QString("Recipe not found: %1").arg(recipeId)}});
                        return;
                    }
                    if (archived) {
                        respond(QJsonObject{{"error", "Recipe is archived"}});
                        return;
                    }
                    settings->dye()->setAutoLoadRecipeId(static_cast<int>(recipeId));
                    if (hasRevert)
                        settings->app()->setAutoLoadRevertMinutes(revertMinutes);
                    QJsonObject result;
                    result["success"] = true;
                    result["recipeId"] = recipeId;
                    result["name"] = name;
                    result["revertMinutes"] = settings->app()->autoLoadRevertMinutes();
                    respond(result);
                }, Qt::QueuedConnection);
            });
            QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->start();
        };
    const McpAsyncToolHandler recipeClearAutoLoad =
[settings](const QJsonObject&, std::function<void(QJsonObject)> respond) {
            if (!settings) {
                respond(QJsonObject{{"error", "Settings not available"}});
                return;
            }
            QMetaObject::invokeMethod(qApp, [settings, respond]() {
                settings->dye()->setAutoLoadRecipeId(-1);
                respond(QJsonObject{{"success", true}});
            }, Qt::QueuedConnection);
        };

    // `target` is required for the same reason `action` is: defaulting it would make
    // "clear the auto-load" clear whichever one the default happened to name, and the
    // other would stay pinned while the caller believed it had cleared everything.
    auto autoLoadTarget = [](const QJsonObject& args, bool& ok) -> QString {
        const QString target = args.value("target").toString();
        ok = (target == QLatin1String("profile") || target == QLatin1String("recipe"));
        return target;
    };
    auto autoLoadTargetError = [](const QString& target) {
        return QJsonObject{{"error", target.isEmpty()
            ? QStringLiteral("auto_load requires a `target`: \"profile\" or \"recipe\"")
            : QStringLiteral("Unknown target \"%1\" — valid targets: profile, recipe").arg(target)}};
    };

    const QVector<McpToolAction> autoLoadActions{
        McpRegistryHelpers::asyncAction("get", "read",
        [profileGetAutoLoad, recipeGetAutoLoad, autoLoadTarget, autoLoadTargetError]
        (const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            bool ok = false;
            const QString target = autoLoadTarget(args, ok);
            if (!ok) { respond(autoLoadTargetError(target)); return; }
            if (target == QLatin1String("profile")) { respond(profileGetAutoLoad(args)); return; }
            recipeGetAutoLoad(args, std::move(respond));
        }),
        McpRegistryHelpers::asyncAction("set", "settings",
        [profileSetAutoLoad, recipeSetAutoLoad, autoLoadTarget, autoLoadTargetError]
        (const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            bool ok = false;
            const QString target = autoLoadTarget(args, ok);
            if (!ok) { respond(autoLoadTargetError(target)); return; }
            if (target == QLatin1String("profile")) { profileSetAutoLoad(args, std::move(respond)); return; }
            recipeSetAutoLoad(args, std::move(respond));
        }),
        McpRegistryHelpers::asyncAction("clear", "settings",
        [profileClearAutoLoad, recipeClearAutoLoad, autoLoadTarget, autoLoadTargetError]
        (const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            bool ok = false;
            const QString target = autoLoadTarget(args, ok);
            if (!ok) { respond(autoLoadTargetError(target)); return; }
            if (target == QLatin1String("profile")) { profileClearAutoLoad(args, std::move(respond)); return; }
            recipeClearAutoLoad(args, std::move(respond));
        }),
    };

    registry->registerActionTool(
        "auto_load",
        "The auto-load pin: what is reloaded on app start, DE1 wake-from-sleep, and after "
        "revertMinutes idle on the Idle page. target=profile or recipe, action=get, set or clear. "
        "A profile and a recipe auto-load are mutually exclusive — setting one clears the other. "
        "clear leaves revertMinutes untouched. Validation rules and what a stale pin reports: "
        "get_agent_file topic \"auto_load\".",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"target", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"profile", "recipe"}},
                    {"description", "Which auto-load to act on. Required"}}},
                {"filename", QJsonObject{{"type", "string"}, {"description", "set + target=profile: profile filename without .json, must be a favorite"}}},
                {"recipeId", QJsonObject{{"type", "integer"}, {"description", "set + target=recipe: recipe id from recipe_list"}}},
                {"revertMinutes", QJsonObject{{"type", "integer"}, {"description", "set: idle minutes before reverting, 0-60. Shared by both targets"}}},
                {"confirmed", QJsonObject{{"type", "boolean"}, {"description", "Set to true after user confirms this action in chat"}}}
            }}
        },
        autoLoadActions);
}
