// MCP tool for the app itself: its build and device, its log, open files and updates.

#include "mcplogfilter.h"
#include "mcptoolregistry.h"
#include "mcptools.h"
#include "mcpworker.h"
#include "version.h"
#include "../core/deviceinfo.h"
#include "../core/fddiagnostics.h"
#include "../controllers/firmwareupdater.h"
#include "../core/logtags.h"
#include "../core/memorymonitor.h"
#include "../network/webdebuglogger.h"
#include "rep_hoststatusservice_source.h"
#include "rep_updateservice_source.h"

#include <QFileInfo>
#include <QGuiApplication>
#include <QScreen>
#include <QSysInfo>

namespace {

QJsonObject appInfo(const McpServices& services)
{
    QJsonObject o{{"appVersion", QString(VERSION_STRING)},
                  // One appVersion can ship several builds: v2.0.4 shipped as 3552, 3553 and 3554.
                  {"buildNumber", versionCode()},
                  {"qtVersion", QString(qVersion())},
                  {"os", QSysInfo::prettyProductName().simplified()},
                  {"osType", QSysInfo::productType()},
                  {"osVersion", QSysInfo::productVersion()},
                  {"kernelType", QSysInfo::kernelType()},
                  {"kernelVersion", QSysInfo::kernelVersion()},
                  {"architecture", QSysInfo::currentCpuArchitecture()},
                  {"deviceModel", QSysInfo::machineHostName()}};
#ifdef Q_OS_ANDROID
    const DeviceInfo::AndroidBuild build = DeviceInfo::androidBuild();
    o["androidSdkVersion"] = build.sdkInt;
    if (!build.model.isEmpty())
        o["deviceModel"] = build.model;
    if (!build.manufacturer.isEmpty())
        o["manufacturer"] = build.manufacturer;
#endif
#ifdef Q_OS_IOS
    o["osType"] = "ios";
#endif
    if (const QScreen* screen = QGuiApplication::primaryScreen()) {
        o["screenSize"] = QStringLiteral("%1x%2").arg(screen->size().width()).arg(screen->size().height());
        o["screenPhysicalSizeMm"] = QStringLiteral("%1x%2").arg(screen->physicalSize().width(), 0, 'f', 1)
                                        .arg(screen->physicalSize().height(), 0, 'f', 1);
        o["screenDpi"] = screen->physicalDotsPerInch();
        o["devicePixelRatio"] = screen->devicePixelRatio();
    }
    if (const int percent = services.hostStatus->batteryPercent(); percent >= 0) {
        o["batteryPercent"] = percent;
        o["isCharging"] = services.hostStatus->isCharging();
    }
    return o;
}

QJsonObject sessionJson(const WebDebugLogger::SessionBoundary& session, qsizetype index)
{
    QJsonObject o{{"session", qint64(index)}, {"startLine", qint64(session.startLine)},
                  {"lineCount", qint64(session.lineCount)},
                  {"startedAt", session.timestamp.isEmpty() ? QJsonValue() : QJsonValue(session.timestamp)}};
    // Said outright, or an absent time reads as a fault in this tool.
    if (session.timestamp.isEmpty())
        o["startedAtNote"] = session.startLine == 0
            ? "The log was trimmed from the front, taking this session's start marker; its lines are intact"
            : "This session's start marker is there, but its time could not be read";
    return o;
}

QJsonObject listSessions(const WebDebugLogger& log)
{
    QJsonArray sessions;
    const auto boundaries = log.sessionIndex();
    for (qsizetype i = 0; i < boundaries.size(); ++i)
        sessions.append(sessionJson(boundaries.at(i), i));
    return {{"sessions", sessions}};
}

// The log lines the arguments ask about: one session, or the whole log.
struct LogScope {
    QStringList lines;
    qsizetype startLine = 0;
    QJsonObject session;
    QString error;
};

LogScope scopeFor(const WebDebugLogger& log, const QJsonObject& args)
{
    constexpr qsizetype kWholeLog = 1000000;
    LogScope scope;
    if (!args.contains("session")) {
        scope.lines = log.getPersistedLogChunk(0, kWholeLog);
        return scope;
    }
    const auto sessions = log.sessionIndex();
    const qsizetype asked = args["session"].toInt(), index = asked < 0 ? sessions.size() + asked : asked;
    if (index < 0 || index >= sessions.size()) {
        scope.error = QStringLiteral("There is no session %1; the log holds %2").arg(asked).arg(sessions.size());
        return scope;
    }
    scope.startLine = sessions.at(index).startLine;
    scope.lines = log.getPersistedLogChunk(scope.startLine, sessions.at(index).lineCount);
    scope.session = sessionJson(sessions.at(index), index);
    return scope;
}

QJsonObject readLog(const WebDebugLogger& log, const QString& memorySummary, const QJsonObject& args)
{
    const LogScope scope = scopeFor(log, args);
    if (!scope.error.isEmpty())
        return {{"error", scope.error}};
    QJsonObject o = McpLogFilter::pageJson(scope.lines, scope.startLine, args);
    if (o.contains("error"))
        return o;
    if (!scope.session.isEmpty())
        o["session"] = scope.session;
    if (!o["hasMore"].toBool())
        o["memorySummary"] = memorySummary;
    return o;
}

// Counts the prefixes the log's lines carry, so a reader who does not know which subsystem to
// search for can see what is there.
QJsonObject logCensus(const WebDebugLogger& log, const QJsonObject& args)
{
    const LogScope scope = scopeFor(log, args);
    if (!scope.error.isEmpty())
        return {{"error", scope.error}};
    QSet<QString> registered;
    QJsonArray catalog;
    for (const DecenzaLog::Subsystem& subsystem : DecenzaLog::subsystems()) {
        registered.insert(QString::fromUtf8(subsystem.marker));
        catalog.append(QJsonObject{{"marker", DecenzaLog::markerFilter(subsystem.marker)},
                                   {"covers", QString::fromUtf8(subsystem.description)}});
    }
    using McpLogFilter::PrefixKind;
    QMap<PrefixKind, QMap<QString, int>> counts;
    int bare = 0;
    for (const QString& line : scope.lines) {
        const auto prefix = McpLogFilter::linePrefix(line, registered);
        if (prefix.kind == PrefixKind::None) ++bare;
        else ++counts[prefix.kind][prefix.token];
    }
    const auto rows = [&counts](PrefixKind kind, const QString& filter) {
        QList<std::pair<QString, int>> sorted(counts[kind].constKeyValueBegin(), counts[kind].constKeyValueEnd());
        std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
        QJsonArray out;
        for (const auto& [token, lines] : sorted)
            out.append(QJsonObject{{"filter", filter.arg(token)}, {"lines", lines}});
        return out;
    };
    QJsonObject o{{"linesScanned", qint64(scope.lines.size())},
                  {"registeredMarkerCatalog", catalog},
                  {"registeredMarkers", rows(PrefixKind::RegisteredMarker, "[%1]")},
                  {"unregisteredBracketPrefixes", rows(PrefixKind::UnregisteredBracket, "[%1]")},
                  {"classPrefixes", rows(PrefixKind::ClassPrefix, "%1:")},
                  {"linesWithNoPrefix", bare}};
    if (!scope.session.isEmpty())
        o["session"] = scope.session;
    // A log that could not be read is not a quiet one.
    if (scope.lines.isEmpty())
        o["emptyBecause"] = QFileInfo(log.logFilePath()).isReadable()
            ? QStringLiteral("there are no lines in it")
            : QStringLiteral("%1 is missing or cannot be read").arg(log.logFilePath());
    return o;
}

QJsonObject updateJson(const QVariantMap& snapshot)
{
    const auto pick = [](const QVariantMap& from, std::initializer_list<const char*> keys) {
        QJsonObject o;
        for (const char* key : keys)
            o[QLatin1String(key)] = QJsonValue::fromVariant(from.value(QLatin1String(key)));
        return o;
    };
    return {{"app", pick(snapshot.value("app").toMap(), {"updateAvailable", "currentVersion", "latestVersion",
                                                         "latestIsBeta", "releaseNotes", "releasePageUrl",
                                                         "canCheckForUpdates", "errorMessage"})},
            {"machineFirmware", pick(snapshot.value("firmware").toMap(),
                                     {"updateAvailable", "stateText", "installedVersion", "availableVersionLabel",
                                      "availableReleaseNotes", "errorMessage"})}};
}

void checkUpdates(UpdateStateSource* updates, const McpRespond& respond)
{
    const auto checking = [](const QVariantMap& snapshot) {
        return snapshot.value("app").toMap().value("checking").toBool()
            || snapshot.value("firmware").toMap().value("state").toInt() == int(FirmwareUpdater::State::Checking);
    };
    mcpCallService(updates, &UpdateStateSource::operationCompleted,
        [=](const QString& id) {
            updates->execute(id + "-firmware", "checkFirmware", {});  // checkAll leaves out the machine's
            updates->execute(id, "checkAll", {});
        },
        [=](const QString&, bool success, const QVariantMap&, const QString& reason) {
            if (!success) {
                respond({{"error", reason}});
            } else if (!checking(updates->snapshot())) {
                respond(updateJson(updates->snapshot()));
            } else {
                auto connection = std::make_shared<QMetaObject::Connection>();
                *connection = QObject::connect(updates, &UpdateStateSource::snapshotChanged, updates,
                    [=](const QVariantMap& snapshot) {
                        if (checking(snapshot))
                            return;
                        QObject::disconnect(*connection);
                        respond(updateJson(snapshot));
                    });
            }
        });
}

} // namespace

void registerAppTools(McpToolRegistry* registry, const McpServices& services)
{
    using McpRegistryHelpers::asyncAction;
    using McpRegistryHelpers::syncAction;
    QJsonObject properties = McpLogFilter::pageProperties();
    properties["session"] = QJsonObject{{"type", "integer"},
        {"description", "log, log_census: one run of the app: -1 the current one, 0 the oldest kept. Default: the whole log"}};
    properties["minLevel"] = QJsonObject{{"type", "string"}, {"enum", QJsonArray{"DEBUG", "INFO", "WARN", "ERROR", "FATAL"}},
        {"description", "log: only lines at or above this severity"}};

    const WebDebugLogger* log = WebDebugLogger::instance();
    const QVector<McpToolAction> appActions{
        syncAction("info", "read", [services](const QJsonObject&) { return appInfo(services); }),
        // The log can be 2 MB, so a thread reads it.
        asyncAction("log", "read", [=](const QJsonObject& args, McpRespond respond) {
            const QString memory = services.memoryMonitor->toSummaryString();
            mcpRespondFromWorker([=] { return readLog(*log, memory, args); }, respond);
        }),
        asyncAction("log_sessions", "read", [=](const QJsonObject&, McpRespond respond) {
            mcpRespondFromWorker([=] { return listSessions(*log); }, respond);
        }),
        asyncAction("log_census", "read", [=](const QJsonObject& args, McpRespond respond) {
            mcpRespondFromWorker([=] { return logCensus(*log, args); }, respond);
        }),
        syncAction("open_files", "read", [](const QJsonObject&) { return FdDiagnostics::snapshot(); }),
        asyncAction("check_updates", "read", [services](const QJsonObject&, McpRespond respond) {
            checkUpdates(services.updates, respond);
        }),
    };
    registry->registerActionTool(
        "app",
        "The app and the device it runs on. info gives the version, build number, system, screen and battery. log reads "
        "the saved log, which survives a crash; log_sessions lists the runs in it, and log_census counts its lines by "
        "subsystem and names each subsystem's marker, so start there when unsure what to search for. open_files lists "
        "open files and sockets. check_updates looks for a new app or machine firmware without installing it. Reading "
        "the log: get_agent_file topic \"app\".",
        QJsonObject{{"type", "object"}, {"properties", properties}},
        appActions);
}
