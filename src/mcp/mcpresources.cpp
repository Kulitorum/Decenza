#include "mcpserver.h"
#include "mcpresourceregistry.h"
#include "mcptoolregistry.h"
#include "../ble/de1device.h"
#include "../machine/machinestate.h"
#include "../controllers/profilemanager.h"
#include "../history/shothistorystorage.h"
#include "../history/bagid.h"
#include "../history/bagjoin.h"
#include "../ai/dialing_blocks.h"
#include "../core/logtags.h"
#include "../core/memorymonitor.h"
#include "../core/fddiagnostics.h"
#include "../core/settings.h"
#include "../core/settings_dye.h"
#include "../network/webdebuglogger.h"
#include "mcplogfilter.h"

#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QSet>
#include <algorithm>

#include <QDateTime>
#include <QJsonObject>
#include <QJsonArray>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QThread>
#include <QMetaObject>
#include <QCoreApplication>

#include "../core/dbutils.h"
#include "mcpagentdocs.h"

#include <QFile>

void registerMcpResources(McpResourceRegistry* registry, DE1Device* device,
                          MachineState* machineState, ProfileManager* profileManager,
                          ShotHistoryStorage* shotHistory, MemoryMonitor* memoryMonitor,
                          Settings* settings)
{
    // For clients that read resources rather than calling get_agent_file(topic).
    // See mcpagentdocs.h.
    for (const QString& topic : McpAgentDocs::availableTopics()) {
        registry->registerResource(
            QStringLiteral("decenza://tools/%1").arg(topic),
            topic + QStringLiteral(" documentation"),
            QStringLiteral("Long-form documentation for the %1 MCP tool").arg(topic),
            "application/json",
            [topic]() -> QJsonObject {
                QFile doc(McpAgentDocs::topicPath(topic));
                if (!doc.open(QIODevice::ReadOnly))
                    return QJsonObject{{"error", QStringLiteral("Documentation for \"%1\" could not be read").arg(topic)}};
                return QJsonObject{{"topic", topic},
                                   {"content", QString::fromUtf8(doc.readAll())}};
            });
    }

    registry->registerResource(
        "decenza://machine/state",
        "Machine State",
        "Current phase, connection status, and water level",
        "application/json",
        [device, machineState]() -> QJsonObject {
            QJsonObject result;
            if (machineState) {
                result["phase"] = machineState->phaseString();
                result["isHeating"] = machineState->isHeating();
                result["isReady"] = machineState->isReady();
                result["isFlowing"] = machineState->isFlowing();
            }
            if (device) {
                result["connected"] = device->isConnected();
                result["waterLevelMl"] = device->waterLevelMl();
                result["waterLevelMm"] = device->waterLevelMm();
            }
            return result;
        });

    registry->registerResource(
        "decenza://machine/telemetry",
        "Machine Telemetry",
        "Live pressure, flow, temperature, and weight readings",
        "application/json",
        [device, machineState]() -> QJsonObject {
            QJsonObject result;
            if (device) {
                result["pressureBar"] = device->pressure();
                result["flowMlPerSec"] = device->flow();
                result["temperatureC"] = device->temperature();
                result["goalPressureBar"] = device->goalPressure();
                result["goalFlowMlPerSec"] = device->goalFlow();
                result["goalTemperatureC"] = device->goalTemperature();
            }
            if (machineState) {
                result["scaleWeightG"] = machineState->scaleWeight();
                result["scaleFlowRateMlPerSec"] = machineState->scaleFlowRate();
                result["shotTimeSec"] = machineState->shotTime();
            }
            return result;
        });

    registry->registerResource(
        "decenza://profiles/active",
        "Active Profile",
        "Currently loaded profile name and settings",
        "application/json",
        [profileManager]() -> QJsonObject {
            QJsonObject result;
            if (profileManager) {
                result["filename"] = profileManager->baseProfileName();
                result["title"] = profileManager->currentProfileName();
                result["targetWeightG"] = profileManager->profileTargetWeight();
                result["targetTemperatureC"] = profileManager->profileTargetTemperature();
            }
            return result;
        });

    registry->registerAsyncResource(
        "decenza://shots/recent",
        "Recent Shots",
        "Last 10 shots with summary data",
        "application/json",
        [shotHistory](std::function<void(QJsonObject)> respond) {
            if (!shotHistory || !shotHistory->isReady()) {
                respond(QJsonObject{{"shots", QJsonArray()}, {"count", 0}});
                return;
            }

            const QString dbPath = shotHistory->databasePath();

            QThread* thread = QThread::create([dbPath, respond]() {
                QJsonObject result;
                QJsonArray shots;

                withTempDb(dbPath, "mcp_res_recent", [&](QSqlDatabase& db) {
                    QSqlQuery query(db);
                    if (query.exec(QStringLiteral("SELECT s.id, s.timestamp, s.profile_name, s.dose_weight, s.final_weight, "
                                                  "s.duration_seconds, s.enjoyment, %1 "
                                                  "FROM shots s %2 ORDER BY s.timestamp DESC LIMIT 10")
                                       .arg(BagJoin::selectList({BagJoin::Field::Roaster, BagJoin::Field::Coffee}),
                                            BagJoin::joins()))) {
                        while (query.next()) {
                            QJsonObject shot;
                            shot["id"] = query.value("id").toLongLong();
                            auto dt = QDateTime::fromSecsSinceEpoch(query.value("timestamp").toLongLong());
                            shot["timestamp"] = dt.toOffsetFromUtc(dt.offsetFromUtc()).toString(Qt::ISODate);
                            shot["profileName"] = query.value("profile_name").toString();
                            shot["doseG"] = query.value("dose_weight").toDouble();
                            shot["yieldG"] = query.value("final_weight").toDouble();
                            shot["durationSec"] = query.value("duration_seconds").toDouble();
                            const int enjoyment = query.value("enjoyment").toInt();
                            shot["enjoyment0to100"] = enjoyment > 0 ? QJsonValue(enjoyment) : QJsonValue(QJsonValue::Null);
                            shot["beanBrand"] = BagJoin::value(query, BagJoin::Field::Roaster);
                            shot["beanType"] = BagJoin::value(query, BagJoin::Field::Coffee);
                            shots.append(shot);
                        }
                    }
                });

                result["shots"] = shots;
                result["count"] = shots.size();

                QMetaObject::invokeMethod(qApp, [respond, result]() {
                    respond(result);
                }, Qt::QueuedConnection);
            });

            QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->start();
        });

    // Clients read this at session start and re-read it after a new shot.
    registry->registerAsyncResource(
        "decenza://dialing/current_context",
        "Current Dialing Context",
        "Live bean/grinder/profile/machine snapshot plus the last 3 shots, for AI dialing sessions",
        "application/json",
        [settings, profileManager, machineState, shotHistory](std::function<void(QJsonObject)> respond) {
            QJsonObject bean;
            QJsonObject grinder;
            if (settings) {
                // The same currentBean block every AI surface sends. The dye fields
                // are read-throughs of the active bag (bean-bag-inventory).
                const SettingsDye* dye = settings->dye();
                DialingBlocks::CurrentBeanBlockInputs in;
                in.identity.beanBrand = dye->dyeBeanBrand();
                in.identity.beanType = dye->dyeBeanType();
                in.identity.roastDate = dye->dyeRoastDate();
                in.identity.grinderBrand = dye->dyeGrinderBrand();
                in.identity.grinderModel = dye->dyeGrinderModel();
                in.identity.grinderBurrs = dye->dyeGrinderBurrs();
                in.identity.frozenDate = dye->activeBagFrozenDate();
                in.identity.defrostDate = dye->activeBagDefrostDate();
                in.identity.storageHint = dye->activeBagStorageHint();
                in.identity.openedDate = dye->activeBagOpenedDate();
                in.roastLevel = dye->dyeRoastLevel();
                in.referenceDate = QDate::currentDate().toString(Qt::ISODate);
                in.grinderSetting = dye->dyeGrinderSetting();
                in.rpm = dye->dyeGrinderRpm();
                in.doseWeightG = dye->dyeBeanWeight();
                in.beanBaseJson = dye->dyeBeanBaseData();
                bean = DialingBlocks::buildCurrentBeanBlock(in);
                if (bagIdIsSet(dye->activeBagId()))
                    bean["bagId"] = dye->activeBagId();
                grinder["brand"] = settings->dye()->dyeGrinderBrand();
                grinder["model"] = settings->dye()->dyeGrinderModel();
                grinder["setting"] = settings->dye()->dyeGrinderSetting();
                // Equipment package (add-equipment-packages): the active package
                // and its rpm dial-in. rpm is only meaningful when adjustable.
                grinder["packageId"] = settings->dye()->activeEquipmentId();
                grinder["rpmAdjustable"] = settings->dye()->grinderRpmCapable(
                    settings->dye()->dyeGrinderBrand(), settings->dye()->dyeGrinderModel());
                if (settings->dye()->dyeGrinderRpm() > 0)
                    grinder["rpm"] = settings->dye()->dyeGrinderRpm();
            }

            QJsonObject activeProfile;
            if (profileManager) {
                activeProfile["name"] = profileManager->currentProfileName();
                activeProfile["editorType"] = profileManager->currentEditorType();
            }

            QString machinePhase = machineState ? machineState->phaseString() : QString();

            if (!shotHistory || !shotHistory->isReady()) {
                QJsonObject result;
                result["bean"] = bean;
                result["grinder"] = grinder;
                result["activeProfile"] = activeProfile;
                result["machinePhase"] = machinePhase;
                result["recentShots"] = QJsonArray();
                respond(result);
                return;
            }

            const QString dbPath = shotHistory->databasePath();

            QThread* thread = QThread::create([dbPath, bean, grinder, activeProfile, machinePhase, respond]() {
                QJsonObject result;
                QJsonArray shots;

                withTempDb(dbPath, "mcp_res_dialing_ctx", [&](QSqlDatabase& db) {
                    QSqlQuery query(db);
                    if (query.exec("SELECT id, timestamp, profile_name, dose_weight, final_weight, "
                                   "duration_seconds, drink_tds, drink_ey "
                                   "FROM shots ORDER BY timestamp DESC LIMIT 3")) {
                        while (query.next()) {
                            QJsonObject shot;
                            shot["id"] = query.value("id").toLongLong();
                            auto dt = QDateTime::fromSecsSinceEpoch(query.value("timestamp").toLongLong());
                            shot["timestamp"] = dt.toOffsetFromUtc(dt.offsetFromUtc()).toString(Qt::ISODate);
                            shot["profileName"] = query.value("profile_name").toString();
                            shot["doseG"] = query.value("dose_weight").toDouble();
                            shot["yieldG"] = query.value("final_weight").toDouble();
                            shot["durationSec"] = query.value("duration_seconds").toDouble();
                            const double tds = query.value("drink_tds").toDouble();
                            const double ey = query.value("drink_ey").toDouble();
                            shot["tdsPercent"] = tds > 0.0 ? QJsonValue(tds) : QJsonValue(QJsonValue::Null);
                            shot["extractionYieldPercent"] = ey > 0.0 ? QJsonValue(ey) : QJsonValue(QJsonValue::Null);
                            shots.append(shot);
                        }
                    }
                });

                result["bean"] = bean;
                result["grinder"] = grinder;
                result["activeProfile"] = activeProfile;
                result["machinePhase"] = machinePhase;
                result["recentShots"] = shots;

                QMetaObject::invokeMethod(qApp, [respond, result]() {
                    respond(result);
                }, Qt::QueuedConnection);
            });

            QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
            thread->start();
        });

    registry->registerResource(
        "decenza://profiles/list",
        "All Profiles",
        "List of all available profiles",
        "application/json",
        [profileManager]() -> QJsonObject {
            QJsonObject result;
            if (!profileManager) {
                // An empty object would read as "no profiles".
                result["error"] = "Profile manager not available";
                return result;
            }

            QJsonArray profiles;
            for (const QVariant& v : profileManager->availableProfiles()) {
                QVariantMap pm = v.toMap();
                QJsonObject p;
                p["filename"] = pm["name"].toString();
                p["title"] = pm["title"].toString();
                profiles.append(p);
            }
            result["profiles"] = profiles;
            result["count"] = profiles.size();
            return result;
        });

    registry->registerResource(
        "decenza://debug/log",
        "Debug Log",
        "Full persisted debug log with memory snapshot (survives crashes)",
        "application/json",
        [memoryMonitor]() -> QJsonObject {
            QJsonObject result;
            auto* logger = WebDebugLogger::instance();
            QString log = logger ? logger->getPersistedLog() : QString();
            if (memoryMonitor)
                log += memoryMonitor->toSummaryString();
            result["log"] = log;
            result["path"] = logger ? logger->logFilePath() : QString();
            result["lineCount"] = log.count('\n');
            return result;
        });

    registry->registerResource(
        "decenza://debug/memory",
        "Memory Stats",
        "Current RSS, peak RSS, QObject count, and recent memory samples",
        "application/json",
        [memoryMonitor]() -> QJsonObject {
            if (!memoryMonitor) return QJsonObject();
            return memoryMonitor->toJson();
        });
}

// Shared by every debug_get_log mode. `lines` lets a caller follow up a hit
// with a precise offset request.
static void appendLogFields(QJsonObject& result, const QList<McpLogFilter::LineMatch>& matches,
                            bool deduped = false)
{
    QStringList texts;
    QJsonArray lineArray;
    texts.reserve(matches.size());
    for (const auto& m : matches) {
        QJsonObject entry{{"line", static_cast<qint64>(m.line)}, {"text", m.text}};
        if (deduped) {
            texts.append(m.count > 1 ? m.text + QStringLiteral(" (x%1)").arg(m.count) : m.text);
            entry["count"] = static_cast<qint64>(m.count);
            entry["lastLine"] = static_cast<qint64>(m.lastLine);
        } else {
            texts.append(m.text);
        }
        lineArray.append(entry);
    }
    result["log"] = texts.join('\n');
    result["lines"] = lineArray;
}

void registerDebugTools(McpToolRegistry* registry, MemoryMonitor* memoryMonitor)
{
    registry->registerTool(
        "debug_get_fds",
        "Read a live, in-process file-descriptor and socket census. Each descriptor includes its "
        "target; sockets also include their inode and any procfs-visible family, protocol, state "
        "and endpoints. Use this to diagnose descriptor growth. Read-only. get_agent_file topic "
        "\"debug_get_fds\".",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{}}},
        [](const QJsonObject&) -> QJsonObject {
            return FdDiagnostics::snapshot();
        },
        "read", McpTierNiche);

    // The registered-marker CATALOG is returned by `families=true`, derived from
    // DecenzaLog::subsystems() (core/logtags.h), NOT written into this tool's
    // description: inline it was 6.5 KB on every tools/list, 21% of all tool
    // descriptions. Its guidance is in resources/ai/tools/debug_get_log.md.

    registry->registerTool(
        "debug_get_log",
        "Read the persisted debug log. `families=true` censuses this log's prefixes and returns "
        "the registered-marker catalog — start there when you do not know the subsystem. "
        "`sessions=true` lists sessions; `session=N` addresses one (-1 current run, 0 "
        "oldest kept); default is the whole log. `filter`/`regex`, `minLevel`, `dedupe`, `tail` "
        "and `offset` narrow the latter two. A marker like [Scale] is a SUBSTRING; under "
        "`regex: true` it matches almost everything. get_agent_file topic \"debug_get_log\".",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"offset", QJsonObject{
                    {"type", "integer"},
                    {"description", "Line number to start from (0-based, or relative within session). Default: 0. Ignored when tail is set."}
                }},
                {"limit", QJsonObject{
                    {"type", "integer"},
                    {"description", "Maximum lines to return (1-2000). Default: 500"}
                }},
                {"sessions", QJsonObject{
                    {"type", "boolean"},
                    {"description", "If true, return a list of sessions instead of log lines"}
                }},
                {"families", QJsonObject{
                    {"type", "boolean"},
                    {"description",
                     "If true, return a census of this log's line prefixes instead of log lines: "
                     "how many lines carry each REGISTERED marker, each unregistered bracketed "
                     "prefix, and each bare \"ClassName:\" prefix, plus how many carry no prefix "
                     "at all. Start here when you do not already know which subsystem you need. "
                     "Older runs may contain unregistered messages; current framework or unattributed "
                     "messages use Runtime. Read the unfiltered window before ruling out problems. "
                     "Combine with `session` to census ONE "
                     "run — unscoped it sums every app version that ever wrote to the ring "
                     "buffer, which cannot show whether a subsystem got quieter."}
                }},
                {"session", QJsonObject{
                    {"type", "integer"},
                    {"description", "Return lines from this session only. Negative indexes count from end (-1=most recent)"}
                }},
                {"filter", QJsonObject{
                    {"type", "string"},
                    {"description", "Only return lines containing this text (case-insensitive substring, or regex when `regex` is true)"}
                }},
                {"regex", QJsonObject{
                    {"type", "boolean"},
                    {"description", "Treat `filter` as a case-insensitive regular expression instead of a literal substring"}
                }},
                {"minLevel", QJsonObject{
                    {"type", "string"},
                    {"enum", QJsonArray{"DEBUG", "INFO", "WARN", "ERROR", "FATAL"}},
                    {"description", "Only return lines at or above this severity"}
                }},
                {"tail", QJsonObject{
                    {"type", "integer"},
                    {"description", "Return the last N qualifying lines. Takes precedence over offset when both are set"}
                }},
                {"dedupe", QJsonObject{
                    {"type", "boolean"},
                    {"description", "Collapse CONSECUTIVE identical lines (ignoring timestamps) into one carrying count/lastLine"}
                }}
            }}
        },
        [memoryMonitor](const QJsonObject& args) -> QJsonObject {
            auto* logger = WebDebugLogger::instance();
            if (!logger) {
                return QJsonObject{{"error", "Debug logger not available"}};
            }

            const QString filter = args["filter"].toString();
            const bool regexMode = args["regex"].toBool(false);
            const QString minLevel = args["minLevel"].toString();
            if (!minLevel.isEmpty() && McpLogFilter::levelRank(minLevel) < 0) {
                return QJsonObject{{"error", "Invalid minLevel: " + minLevel + " (must be DEBUG, INFO, WARN, ERROR, or FATAL)"}};
            }
            // tail <= 0 means "no tail"; treating it as one would force hasMore false.
            const qsizetype tail = args.contains("tail")
                ? qMax(qsizetype(0), static_cast<qsizetype>(args["tail"].toInt(0))) : 0;
            const bool tailActive = tail > 0;
            const bool dedupe = args["dedupe"].toBool(false);
            const qsizetype offset = qMax(qsizetype(0), static_cast<qsizetype>(args["offset"].toInt(0)));
            const qsizetype limit = qBound(qsizetype(1), static_cast<qsizetype>(args["limit"].toInt(500)), qsizetype(2000));
            const bool narrowed = !filter.isEmpty() || !minLevel.isEmpty() || tailActive || dedupe;

            // Mode 0: families=true — a census of this log's prefixes, computed from
            // the log in hand so it describes the file, not the build.
            if (args["families"].toBool()) {
                QSet<QString> registered;
                for (const auto& s : DecenzaLog::subsystems())
                    registered.insert(QString::fromUtf8(s.marker));

                // Honours `session`: the log is a ring buffer spanning app versions,
                // so "did that subsystem get quieter" needs ONE session at a time.
                QJsonObject scopeFields;
                qsizetype scanFrom = 0;
                qsizetype scanCount = 1000000;
                if (args.contains("session")) {
                    qsizetype total = 0;
                    const QList<WebDebugLogger::SessionBoundary> sessions =
                        logger->sessionIndex(&total);
                    qsizetype idx = static_cast<qsizetype>(args["session"].toInt(0));
                    if (idx < 0)
                        idx = sessions.size() + idx;
                    if (idx < 0 || idx >= sessions.size()) {
                        return QJsonObject{{"error", "Session index out of range"},
                                           {"sessionCount", static_cast<int>(sessions.size())}};
                    }
                    scanFrom = sessions[idx].startLine;
                    scanCount = sessions[idx].lineCount;
                    scopeFields["session"] = static_cast<int>(idx);
                    scopeFields["sessionLines"] = static_cast<int>(scanCount);
                    if (!sessions[idx].timestamp.isEmpty())
                        scopeFields["sessionTimestamp"] = sessions[idx].timestamp;
                }

                qsizetype scanned = 0;
                const QStringList all =
                    logger->getPersistedLogChunk(scanFrom, scanCount, &scanned);
                QMap<QString, int> reg, unreg, cls;
                int none = 0;
                for (const QString& l : all) {
                    const auto p = McpLogFilter::linePrefix(l, registered);
                    switch (p.kind) {
                    case McpLogFilter::PrefixKind::RegisteredMarker:     reg[p.token]++;   break;
                    case McpLogFilter::PrefixKind::UnregisteredBracket:  unreg[p.token]++; break;
                    case McpLogFilter::PrefixKind::ClassPrefix:          cls[p.token]++;   break;
                    case McpLogFilter::PrefixKind::None:                 ++none;           break;
                    }
                }
                // Carried into every `searchWith` so a scoped census's filters
                // address the same session as its counts.
                const QString scopeSuffix = scopeFields.contains("session")
                    ? QStringLiteral(", session=%1").arg(scopeFields["session"].toInt())
                    : QString();

                const auto toArray = [&scopeSuffix](const QMap<QString, int>& m, const QString& how) {
                    // Descending by line count: volume is what matters.
                    QList<QPair<int, QString>> rows;
                    for (auto it = m.constBegin(); it != m.constEnd(); ++it)
                        rows.append({it.value(), it.key()});
                    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
                        return a.first != b.first ? a.first > b.first : a.second < b.second;
                    });
                    QJsonArray out;
                    for (const auto& r : rows)
                        out.append(QJsonObject{{"prefix", r.second}, {"lines", r.first},
                                               {"searchWith", how.arg(r.second) + scopeSuffix}});
                    return out;
                };

                // An empty census must say why: a missing or unreadable file is
                // not a quiet log.
                QString emptyReason;
                if (all.isEmpty() && scopeFields.contains("session")) {
                    // The file is readable (the session index came out of it), so
                    // the file probe would wrongly report "holds no lines".
                    emptyReason = QStringLiteral("session %1 contains no lines")
                                      .arg(scopeFields["session"].toInt());
                } else if (all.isEmpty()) {
                    const QString path = logger->logFilePath();
                    QFile probe(path);
                    if (!QFileInfo::exists(path))
                        emptyReason = QStringLiteral("no log file exists at %1 — nothing was "
                                                     "examined").arg(path);
                    else if (!probe.open(QIODevice::ReadOnly))
                        emptyReason = QStringLiteral("log file %1 could not be opened (%2) — "
                                                     "nothing was examined")
                                          .arg(path, probe.errorString());
                    else
                        emptyReason = QStringLiteral("log file %1 exists and is readable, and "
                                                     "genuinely holds no lines").arg(path);
                }

                // Derived from the subsystem registry so it cannot drift.
                QJsonArray markerCatalog;
                for (const DecenzaLog::Subsystem& sub : DecenzaLog::subsystems()) {
                    markerCatalog.append(QJsonObject{
                        {"marker", DecenzaLog::markerFilter(sub.marker)},
                        {"covers", QString::fromUtf8(sub.description)}});
                }

                QJsonObject census{
                    {"linesScanned", static_cast<double>(all.size())},
                    {"registeredMarkerCatalog", markerCatalog},
                    {"registeredMarkers", toArray(reg, QStringLiteral("filter=\"[%1]\""))},
                    {"unregisteredBracketPrefixes",
                     toArray(unreg, QStringLiteral("filter=\"[%1]\""))},
                    {"classPrefixes", toArray(cls, QStringLiteral("filter=\"%1:\""))},
                    {"linesWithNoPrefix", none},
                    {"note",
                     "Only `registeredMarkers` are named in this tool's description and guaranteed "
                     "to return a subsystem's WHOLE story from one search. The other two lists are "
                     "searchable with the `searchWith` filter shown, but that filter is a plain "
                     "substring over one hand-written prefix, so it may be incomplete where the "
                     "same subsystem logs under more than one spelling. `linesWithNoPrefix` are "
                     "attributable to nothing and can only be found by content. "
                     "IMPORTANT: a census describes LINES, not the current build. The log is a "
                     "ring buffer spanning many runs and possibly several app versions, so an "
                     "unregistered prefix here may be one that has since been converted and no "
                     "longer occurs — it is evidence about the lines in front of you, not about "
                     "what the code still does. Pass `session` (e.g. -1) to scope the census to "
                     "ONE run: an unscoped census sums every build that ever wrote to the file, "
                     "which cannot answer whether a subsystem got quieter."},
                };
                for (auto it = scopeFields.constBegin(); it != scopeFields.constEnd(); ++it)
                    census[it.key()] = it.value();
                census["scope"] = scopeFields.contains("session")
                    ? QStringLiteral("one session")
                    : QStringLiteral("whole log — pass `session` to scope to a single run");
                if (!emptyReason.isEmpty())
                    census["emptyBecause"] = emptyReason;
                return census;
            }

            // Mode 1/2: sessions=true or session=N.
            if (args.contains("sessions") || args.contains("session")) {
                qsizetype totalLines = 0;
                const QList<WebDebugLogger::SessionBoundary> sessions = logger->sessionIndex(&totalLines);

                // An unknown start is JSON null plus a flag
                // and reason, never "" (which reads as a tool parse failure).
                // An empty timestamp has two sources, and only the first is a trim:
                //
                //   startLine == 0  the leading fragment, whose marker the trim
                //                   took. Oldest in the file, by construction.
                //   startLine  > 0  a marker whose timestamp did not read — a line
                //                   truncated by a killed process, say. NOT the
                //                   oldest session.
                const auto describeStart = [](const WebDebugLogger::SessionBoundary& b,
                                              QJsonObject& into) {
                    if (b.timestamp.isEmpty()) {
                        into["timestamp"] = QJsonValue();  // null
                        into["startTimeKnown"] = false;
                        into["startTimeNote"] = b.startLine == 0
                            ? "This session's start marker was removed when the log file was "
                              "trimmed from the front. Its lines are intact; only its start "
                              "time is unrecoverable. It is the oldest session in the file."
                            : "This session's start marker is present but its timestamp did "
                              "not parse — most likely a line truncated when the previous run "
                              "ended abruptly. Its lines are intact; only its start time is "
                              "unreadable.";
                    } else {
                        into["timestamp"] = b.timestamp;
                        into["startTimeKnown"] = true;
                    }
                };

                if (args["sessions"].toBool()) {
                    QJsonArray sessionList;
                    for (qsizetype i = 0; i < sessions.size(); ++i) {
                        QJsonObject s;
                        s["index"] = static_cast<int>(i);
                        s["negativeIndex"] = static_cast<int>(i - sessions.size());
                        s["startLine"] = static_cast<int>(sessions[i].startLine);
                        s["lineCount"] = static_cast<int>(sessions[i].lineCount);
                        describeStart(sessions[i], s);
                        sessionList.append(s);
                    }
                    return QJsonObject{
                        {"sessions", sessionList},
                        {"sessionCount", static_cast<int>(sessions.size())},
                        {"totalLines", static_cast<int>(totalLines)}
                    };
                }

                qsizetype sessionIdx = static_cast<qsizetype>(args["session"].toInt(0));
                if (sessionIdx < 0)
                    sessionIdx = sessions.size() + sessionIdx;
                if (sessionIdx < 0 || sessionIdx >= sessions.size()) {
                    return QJsonObject{{"error", "Session index out of range"},
                                       {"sessionCount", static_cast<int>(sessions.size())}};
                }

                const qsizetype sessStart = sessions[sessionIdx].startLine;
                const qsizetype sessLines = sessions[sessionIdx].lineCount;
                const QStringList rawLines = logger->getPersistedLogChunk(sessStart, sessLines);

                QString filterError;
                QList<McpLogFilter::LineMatch> qualifying =
                    McpLogFilter::filterLines(rawLines, sessStart, filter, regexMode, minLevel, &filterError);
                if (!filterError.isEmpty())
                    return QJsonObject{{"error", filterError}};
                if (dedupe)
                    qualifying = McpLogFilter::dedupeConsecutive(qualifying);

                const QList<McpLogFilter::LineMatch> page = McpLogFilter::paginate(qualifying, offset, limit, tail);

                QJsonObject result;
                result["session"] = static_cast<int>(sessionIdx);
                {
                    // Named sessionTimestamp here for backward compatibility.
                    QJsonObject start;
                    describeStart(sessions[sessionIdx], start);
                    result["sessionTimestamp"] = start["timestamp"];
                    result["sessionStartTimeKnown"] = start["startTimeKnown"];
                    if (start.contains("startTimeNote"))
                        result["sessionStartTimeNote"] = start["startTimeNote"];
                }
                result["offsetLines"] = static_cast<int>(offset);
                result["limitLines"] = static_cast<int>(limit);
                result["sessionLines"] = static_cast<int>(sessLines);
                result["qualifyingLines"] = static_cast<int>(qualifying.size());
                result["returnedLines"] = static_cast<int>(page.size());
                result["hasMore"] = tailActive ? false : ((offset + page.size()) < qualifying.size());
                appendLogFields(result, page, dedupe);

                if (!result["hasMore"].toBool() && memoryMonitor)
                    result["memorySummary"] = memoryMonitor->toSummaryString();

                return result;
            }

            // Mode 3: whole-log addressing.
            if (!narrowed) {
                // Unfiltered, untailed: raw pagination.
                qsizetype totalLines = 0;
                QStringList lines = logger->getPersistedLogChunk(offset, limit, &totalLines);

                QJsonObject result;
                result["offsetLines"] = static_cast<int>(offset);
                result["limitLines"] = static_cast<int>(limit);
                result["totalLines"] = static_cast<int>(totalLines);
                result["returnedLines"] = static_cast<int>(lines.size());
                result["hasMore"] = (offset + lines.size()) < totalLines;
                result["log"] = lines.join('\n');

                if (!result["hasMore"].toBool() && memoryMonitor)
                    result["memorySummary"] = memoryMonitor->toSummaryString();

                return result;
            }

            // Filtered/tailed whole-log search: same bounded scan the session
            // index already uses, since there's no persistent search index.
            qsizetype totalLines = 0;
            const QStringList rawLines = logger->getPersistedLogChunk(0, 100000, &totalLines);

            QString filterError;
            QList<McpLogFilter::LineMatch> qualifying =
                McpLogFilter::filterLines(rawLines, 0, filter, regexMode, minLevel, &filterError);
            if (!filterError.isEmpty())
                return QJsonObject{{"error", filterError}};
            if (dedupe)
                qualifying = McpLogFilter::dedupeConsecutive(qualifying);

            const QList<McpLogFilter::LineMatch> page = McpLogFilter::paginate(qualifying, offset, limit, tail);

            QJsonObject result;
            result["offsetLines"] = static_cast<int>(offset);
            result["limitLines"] = static_cast<int>(limit);
            result["totalLines"] = static_cast<int>(totalLines);
            result["qualifyingLines"] = static_cast<int>(qualifying.size());
            result["returnedLines"] = static_cast<int>(page.size());
            result["hasMore"] = tailActive ? false : ((offset + page.size()) < qualifying.size());
            appendLogFields(result, page, dedupe);

            if (!result["hasMore"].toBool() && memoryMonitor)
                result["memorySummary"] = memoryMonitor->toSummaryString();

            return result;
        },
        "read");
}
