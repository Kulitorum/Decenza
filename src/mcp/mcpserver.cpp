#include "mcpserver.h"
#include "version.h"
#include "mcpsession.h"
#include "mcptoolregistry.h"
#include "mcpresourceregistry.h"
#include "mcplogging.h"
#include "../core/settings.h"
#include "../core/settings_mcp.h"
#include "../ble/de1device.h"
#include "../machine/machinestate.h"
#include "../controllers/maincontroller.h"
#include "../controllers/profilemanager.h"
#include "../history/shothistorystorage.h"
#include "../ble/blemanager.h"

#include <QJsonDocument>
#include <QJsonArray>
#include <QDateTime>
#include <QDebug>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <QNetworkInterface>
#include <QHostAddress>
#include <QUuid>
#include <QUrl>

// Tool registration functions (implemented in mcptools_*.cpp)
void registerMachineTools(McpToolRegistry* registry, DE1Device* device,
                          MachineState* machineState, MainController* mainController,
                          ProfileManager* profileManager, CupWarmer* cupWarmer);
void registerShotTools(McpToolRegistry* registry, ShotHistoryStorage* shotHistory);
class ProfileManager;
void registerProfileTools(McpToolRegistry* registry, ProfileManager* profileManager);
void registerPresetsTools(McpToolRegistry* registry, Settings* settings, MainController* mainController);
class RecipeStorage;
void registerRecipeTools(McpToolRegistry* registry, ShotHistoryStorage* shotHistory,
                         RecipeStorage* recipeStorage, MainController* mainController,
                         Settings* settings);
class AccessibilityManager;
class ScreensaverVideoManager;
class TranslationManager;
class BatteryManager;
class CoffeeBagStorage;
class AIManager;
void registerSettingsReadTools(McpToolRegistry* registry, Settings* settings,
                               AccessibilityManager* accessibility,
                               ScreensaverVideoManager* screensaver,
                               TranslationManager* translation,
                               BatteryManager* battery,
                               AIManager* aiManager,
                               MainController* mainController);
void registerDialingTools(McpToolRegistry* registry, MainController* mainController,
                          ProfileManager* profileManager,
                          ShotHistoryStorage* shotHistory, Settings* settings);
void registerControlTools(McpToolRegistry* registry, DE1Device* device, MachineState* machineState,
                          ProfileManager* profileManager, MainController* mainController,
                          Settings* settings);
void registerWriteTools(McpToolRegistry* registry, ProfileManager* profileManager,
                        ShotHistoryStorage* shotHistory, Settings* settings,
                        CoffeeBagStorage* bagStorage,
                        AccessibilityManager* accessibility,
                        ScreensaverVideoManager* screensaver,
                        TranslationManager* translation,
                        BatteryManager* battery,
                        AIManager* aiManager,
                        BeanBaseClient* beanbase,
                        MainController* mainController);
void registerScaleTools(McpToolRegistry* registry, MachineState* machineState);
void registerDeviceTools(McpToolRegistry* registry, BLEManager* bleManager, DE1Device* device);
class MemoryMonitor;
void registerDebugTools(McpToolRegistry* registry, MemoryMonitor* memoryMonitor);
void registerAgentTools(McpToolRegistry* registry);
void registerAITools(McpToolRegistry* registry, MainController* mainController);
void registerMcpResources(McpResourceRegistry* registry, DE1Device* device,
                          MachineState* machineState, ProfileManager* profileManager,
                          ShotHistoryStorage* shotHistory, MemoryMonitor* memoryMonitor,
                          Settings* settings);

McpServer::McpServer(QObject* parent)
    : QObject(parent)
    , m_toolRegistry(new McpToolRegistry(this))
    , m_resourceRegistry(new McpResourceRegistry(this))
    , m_cleanupTimer(new QTimer(this))
    , m_rateLimitTimer(new QTimer(this))
{
    m_cleanupTimer->setInterval(60000);
    connect(m_cleanupTimer, &QTimer::timeout, this, &McpServer::cleanupExpiredSessions);
    m_cleanupTimer->start();

    m_rateLimitTimer->setInterval(60000);
    connect(m_rateLimitTimer, &QTimer::timeout, this, [this]() {
        for (auto* session : std::as_const(m_sessions))
            session->resetControlCalls();
        // The modern per-peer budget expires by window, but pruning happens on
        // record, so after the last request nothing would empty the map.
        m_modernControlCalls.pruneNow();
    });
    m_rateLimitTimer->start();

    // Loopback. Match any port on these hosts since LAN browsers often
    // pick an ephemeral dev-server port.
    m_allowedOrigins.insert(QStringLiteral("http://localhost:*"));
    m_allowedOrigins.insert(QStringLiteral("https://localhost:*"));
    m_allowedOrigins.insert(QStringLiteral("http://127.0.0.1:*"));
    m_allowedOrigins.insert(QStringLiteral("https://127.0.0.1:*"));
    m_allowedOrigins.insert(QStringLiteral("http://[::1]:*"));
    m_allowedOrigins.insert(QStringLiteral("https://[::1]:*"));

    for (const QHostAddress& addr : QNetworkInterface::allAddresses()) {
        if (addr.isLoopback() || addr.isNull()) continue;
        if (addr.protocol() == QAbstractSocket::IPv4Protocol) {
            const QString host = addr.toString();
            m_allowedOrigins.insert(QStringLiteral("http://%1:*").arg(host));
            m_allowedOrigins.insert(QStringLiteral("https://%1:*").arg(host));
        } else if (addr.protocol() == QAbstractSocket::IPv6Protocol) {
            QString host = addr.toString();
            const qsizetype pct = host.indexOf(QLatin1Char('%'));
            if (pct >= 0) host.truncate(pct);  // strip zone id
            m_allowedOrigins.insert(QStringLiteral("http://[%1]:*").arg(host));
            m_allowedOrigins.insert(QStringLiteral("https://[%1]:*").arg(host));
        }
    }
}

// 2026-07-28 removed the handshake, so it is the era boundary by definition.
bool McpServer::isModernProtocolVersion(const QString& version)
{
    return version >= QStringLiteral("2026-07-28");
}

// Deliberately NOT the full supported list: a client picks from it "for use in
// subsequent requests", which will all be modern-shaped. The same list answers
// UnsupportedProtocolVersionError, since it is what the client retries with.
const QStringList& McpServer::modernProtocolVersions()
{
    static const QStringList modern = [] {
        QStringList out;
        for (const QString& v : supportedProtocolVersions()) {
            if (isModernProtocolVersion(v))
                out << v;
        }
        return out;
    }();
    return modern;
}

const QStringList& McpServer::legacyProtocolVersions()
{
    static const QStringList legacy = [] {
        QStringList out;
        for (const QString& v : supportedProtocolVersions()) {
            if (!isModernProtocolVersion(v))
                out << v;
        }
        return out;
    }();
    return legacy;
}

const QStringList& McpServer::supportedProtocolVersions()
{
    static const QStringList versions = {
        QStringLiteral("2025-11-25"),
        QStringLiteral("2025-06-18"),
        QStringLiteral("2026-07-28"),
    };
    return versions;
}

bool McpServer::isOriginAllowed(const QString& origin) const
{
    // Empty Origin (CLI clients, mcp-remote, MCP Inspector CLI) is always allowed.
    if (origin.isEmpty()) return true;

    const QString lower = origin.toLower();
    if (m_allowedOrigins.contains(lower)) return true;

    const QUrl url(origin);
    if (!url.isValid() || url.scheme().isEmpty() || url.host().isEmpty())
        return false;

    const QString host = url.host().toLower();
    const QString scheme = url.scheme().toLower();
    const QString hostBracketed = host.contains(QLatin1Char(':'))
        ? QStringLiteral("[%1]").arg(host)  // bracket IPv6 literals
        : host;
    const QString anyPort = QStringLiteral("%1://%2:*").arg(scheme, hostBracketed);
    return m_allowedOrigins.contains(anyPort);
}

void McpServer::registerAllTools()
{
    registerMachineTools(m_toolRegistry, m_device, m_machineState, m_mainController, m_profileManager,
                         m_cupWarmer);
    registerShotTools(m_toolRegistry, m_shotHistory);
    registerProfileTools(m_toolRegistry, m_profileManager);
    registerPresetsTools(m_toolRegistry, m_settings, m_mainController);
    registerRecipeTools(m_toolRegistry, m_shotHistory,
                        m_mainController ? m_mainController->recipeStorage() : nullptr,
                        m_mainController, m_settings);
    registerSettingsReadTools(m_toolRegistry, m_settings, m_accessibilityManager,
                              m_screensaverManager, m_translationManager, m_batteryManager,
                              m_mainController ? m_mainController->aiManager() : nullptr,
                              m_mainController);
    registerDialingTools(m_toolRegistry, m_mainController, m_profileManager, m_shotHistory, m_settings);
    registerControlTools(m_toolRegistry, m_device, m_machineState, m_profileManager,
                         m_mainController, m_settings);
    registerWriteTools(m_toolRegistry, m_profileManager, m_shotHistory, m_settings,
                       m_mainController ? m_mainController->bagStorage() : nullptr,
                       m_accessibilityManager, m_screensaverManager,
                       m_translationManager, m_batteryManager,
                       m_mainController ? m_mainController->aiManager() : nullptr,
                       m_mainController ? m_mainController->beanbase() : nullptr,
                       m_mainController);
    registerScaleTools(m_toolRegistry, m_machineState);
    registerDeviceTools(m_toolRegistry, m_bleManager, m_device);
    registerDebugTools(m_toolRegistry, m_memoryMonitor);
    registerAgentTools(m_toolRegistry);
    registerAITools(m_toolRegistry, m_mainController);
    MCP_LOG_TAGGED("Server", QStringLiteral("Registered %1 tools")
                       .arg(m_toolRegistry->listTools(2, QStringLiteral("2025-11-25")).size()));
}

void McpServer::registerAllResources()
{
    registerMcpResources(m_resourceRegistry, m_device, m_machineState, m_profileManager, m_shotHistory, m_memoryMonitor, m_settings);
    MCP_LOG_TAGGED("Server", QStringLiteral("Registered %1 resources")
                       .arg(m_resourceRegistry->listResources(QStringLiteral("2025-11-25")).size()));
}

void McpServer::connectSseNotifications()
{
    if (m_machineState) {
        connect(m_machineState, &MachineState::phaseChanged, this, [this]() {
            notifyResourceChanged("decenza://machine/state");
        });
    }

    if (m_profileManager) {
        connect(m_profileManager, &ProfileManager::currentProfileChanged, this, [this]() {
            notifyResourceChanged("decenza://profiles/active");
        });
    }

    if (m_shotHistory) {
        connect(m_shotHistory, &ShotHistoryStorage::shotSaved, this, [this]() {
            notifyResourceChanged("decenza://shots/recent");
        });
    }
}

namespace {
// `_meta` keys the modern era defines. Spelled once — they appear in the
// discriminator, the version check and the response framing, and a typo in one
// copy would be a silently different protocol.
constexpr const char* kMetaKey            = "_meta";
constexpr const char* kMetaProtocolVersion = "io.modelcontextprotocol/protocolVersion";
constexpr const char* kMetaClientInfo      = "io.modelcontextprotocol/clientInfo";
constexpr const char* kMetaClientCapabilities = "io.modelcontextprotocol/clientCapabilities";
constexpr const char* kMetaServerInfo      = "io.modelcontextprotocol/serverInfo";
constexpr const char* kMetaSubscriptionId  = "io.modelcontextprotocol/subscriptionId";

// MCP-reserved error codes, renumbered into -32020..-32099 by 2026-07-28.
constexpr int kErrHeaderMismatch             = -32020;
constexpr int kErrUnsupportedProtocolVersion = -32022;
}  // namespace

void McpServer::notifyResourceChanged(const QString& resourceUri)
{
    // Modern subscribers first: the early return below would skip them.
    broadcastToModernSubscriptions(resourceUri);

    if (m_sseClients.isEmpty()) return;

    QJsonObject notification;
    notification["jsonrpc"] = "2.0";
    notification["method"] = "notifications/resources/updated";
    QJsonObject params;
    params["uri"] = resourceUri;
    notification["params"] = params;

    // A 2025-11-25 MAY ("Servers MAY attach an id field to their SSE events").
    // One ID per broadcast: each session sees this event at most once. See the
    // SSE-open path for the per-stream SHOULD this does not meet.
    QByteArray event;
    event.append("id: " + QByteArray::number(++m_sseEventId) + "\n");
    event.append("event: message\n");
    event.append("data: ");
    event.append(QJsonDocument(notification).toJson(QJsonDocument::Compact));
    event.append("\n\n");

    // A session with no subscriptions receives everything (backward compat).
    QList<QPointer<QTcpSocket>> dead;
    for (const QPointer<QTcpSocket>& clientPtr : std::as_const(m_sseClients)) {
        QTcpSocket* client = clientPtr.data();
        if (!client || client->state() != QAbstractSocket::ConnectedState) {
            dead.append(clientPtr);
            continue;
        }

        // Skip MODERN streams: they are in m_sseClients for the connection cap
        // and keepalive GC, but this loop's legacy rule (no subscriptions means
        // EVERYTHING) would break 2026-07-28's MUST NOT send what the client did
        // not opt into.
        bool isModernStream = false;
        for (const ModernSubscription& sub : std::as_const(m_modernSubscriptions)) {
            if (sub.socket.data() == client) { isModernStream = true; break; }
        }
        if (isModernStream)
            continue;

        bool shouldSend = true;
        for (auto* session : std::as_const(m_sessions)) {
            if (session->sseSocket() == client) {
                if (!session->subscribedResources().isEmpty())
                    shouldSend = session->subscribedResources().contains(resourceUri);
                break;
            }
        }

        if (shouldSend) {
            client->write(event);
            client->flush();
        }
    }
    for (const QPointer<QTcpSocket>& p : dead)
        m_sseClients.removeAll(p);
}

bool McpServer::isSseClient(QTcpSocket* socket) const
{
    if (!socket) return false;
    return m_sseClients.contains(QPointer<QTcpSocket>(socket));
}

void McpServer::probeSseKeepalives()
{
    QList<QPointer<QTcpSocket>> dead;
    for (const QPointer<QTcpSocket>& clientPtr : std::as_const(m_sseClients)) {
        QTcpSocket* client = clientPtr.data();
        if (!client || client->state() != QAbstractSocket::ConnectedState
                    || client->write(": keepalive\n\n") == -1) {
            dead.append(clientPtr);
            continue;
        }
        client->flush();
    }
    // ShotServer owns the QTcpSocket lifetime; we just unsubscribe and let
    // its onDisconnected drive deleteLater. close() emits disconnected
    // synchronously, which fires our own lambda and removes from m_sseClients
    // again (no-op once removed).
    for (const QPointer<QTcpSocket>& p : dead) {
        m_sseClients.removeAll(p);
        if (QTcpSocket* c = p.data())
            c->close();
    }
}

McpServer::~McpServer()
{
    qDeleteAll(m_sessions);
}

// Untrusted strings from the network — cap length and strip newlines so a
// hostile or buggy client can't forge log lines or DoS log volume.
static QString sanitizeForLog(QString s)
{
    if (s.size() > 64) s.truncate(64);
    s.replace(QChar('\n'), QChar(' '));
    s.replace(QChar('\r'), QChar(' '));
    return s;
}

QJsonObject McpServer::buildToolCallResponse(const QJsonObject& toolResult,
                                              const QString& protocolVersion) const
{
    // `structuredContent` and `resource_link` arrived in 2025-06-18, the LOWEST
    // revision this server serves, so both are emitted unconditionally.
    Q_UNUSED(protocolVersion)

    // Optional `_resourceLinks` side-channel: entries of
    // { "uri": "...", "title": "...", "mimeType": "..." (optional) }.
    QJsonObject sanitized = toolResult;
    QJsonArray resourceLinks = sanitized.take(QStringLiteral("_resourceLinks")).toArray();

    QJsonArray content;

    {
        // Resource link blocks first — they're cheap to render and let clients
        // that subscribe to resource updates correlate the result with a URI.
        for (const QJsonValue& v : std::as_const(resourceLinks)) {
            QJsonObject src = v.toObject();
            QJsonObject block;
            block["type"] = "resource_link";
            const QString uri = src.value("uri").toString();
            block["uri"] = uri;
            // MCP 2025-06-18: `name` is REQUIRED on a `resource_link`, and
            // strict clients reject the entry without it. Fall back to the uri's
            // last path segment (decenza://shots/884 → "884").
            QString name = src.value("name").toString();
            if (name.isEmpty() && !uri.isEmpty()) {
                const qsizetype slash = uri.lastIndexOf('/');
                const QString tail = slash >= 0 ? uri.mid(slash + 1) : uri;
                name = tail.isEmpty() ? uri : tail;
            }
            if (name.isEmpty()) {
                // Emitter bug; a nameless block fails strict zod validation.
                MCP_WARN_TAGGED("Server", QStringLiteral("dropping resource_link with empty name and uri"));
                continue;
            }
            block["name"] = name;
            const QString lt = src.value("title").toString();
            if (!lt.isEmpty()) block["title"] = lt;
            const QString mt = src.value("mimeType").toString();
            block["mimeType"] = mt.isEmpty() ? QStringLiteral("application/json") : mt;
            const QString ld = src.value("description").toString();
            if (!ld.isEmpty()) block["description"] = ld;
            content.append(block);
        }
    }

    // Two independent reasons, and BOTH must hold for this block to stay:
    //
    //   1. `content` is REQUIRED on a CallToolResult at every revision —
    //      2024-11-05 through 2026-07-28. `structuredContent` is optional and
    //      additive, never a replacement.
    //   2. Its CONTENT is the serialized structured payload because the tools
    //      spec says so: "For backwards compatibility, a tool that returns
    //      structured content SHOULD also return the serialized JSON in a
    //      TextContent block" (2025-06-18 server/tools, Structured Content;
    //      identical in 2025-11-25).
    //
    // Reason 2 is what pins the block to this payload.
    QJsonObject textBlock;
    textBlock["type"] = "text";
    textBlock["text"] = QString::fromUtf8(QJsonDocument(sanitized).toJson(QJsonDocument::Compact));
    content.append(textBlock);

    QJsonObject result;
    result["content"] = content;
    result["structuredContent"] = sanitized;

    // A tool reports failure by returning a top-level `error` key — ~283 sites
    // across src/mcp/mcptools_*.cpp (measure with: grep -rhoE '\["error"\] *=|\{"error"'
    // src/mcp/mcptools_*.cpp | wc -l). Wrapping buries it where
    // sendJsonRpcResponse cannot see it, so it is marked here, the only place
    // that sees both the key and the envelope. Per CallToolResult (schema
    // 2025-11-25), tool errors go inside the result with `isError` so the LLM
    // can self-correct; the error text stays in content[].
    //
    // NOT covered: `success: false` without `error`, `available: false`, an
    // empty result (see MCP_SERVER.md). Sparse-emit: unset means false.
    if (sanitized.contains(QStringLiteral("error")))
        result["isError"] = true;

    return result;
}

bool McpServer::isModernRequest(const QJsonObject& request, bool hasLegacySession)
{
    // A modern-only method is proof of era on its own: a `server/discover`
    // missing `_meta` must get the `-32602` the revision requires (the
    // conformance suite probes this), not legacy's "method not found". Unless
    // the caller holds a live legacy session, for which "method not found" is
    // the true answer.
    const QString method = request.value(QLatin1String("method")).toString();
    if (!hasLegacySession
        && (method == QLatin1String("server/discover")
            || method == QLatin1String("subscriptions/listen"))) {
        return true;
    }

    const QJsonObject params = request.value(QLatin1String("params")).toObject();
    const QJsonObject meta = params.value(QLatin1String(kMetaKey)).toObject();
    return meta.contains(QLatin1String(kMetaProtocolVersion));
}

// Methods the modern era does not have. `ping` and `logging/setLevel` were removed
// by 2026-07-28; `resources/subscribe` / `resources/unsubscribe` were replaced
// outright by `subscriptions/listen`. `initialize` is the handshake the era deleted.
static bool removedInModernEra(const QString& method)
{
    return method == QLatin1String("initialize") || method == QLatin1String("ping")
        || method == QLatin1String("logging/setLevel") || method == QLatin1String("resources/subscribe")
        || method == QLatin1String("resources/unsubscribe");
}

// HTTP status for a modern JSON-RPC error: the modern era carries the outcome
// in the HTTP status as well as the body.
static int modernHttpStatusForError(int code)
{
    switch (code) {
    case -32601: return 404;   // method not found — including one this era removed
    case -32602:               // invalid params, incl. malformed `_meta`
    case -32020:               // header/body version mismatch
    case -32021:               // missing required client capability
    case -32022: return 400;   // unsupported protocol version
    default:     return 200;   // an application-level failure is a successful exchange
    }
}

void McpServer::handleHttpRequest(QTcpSocket* socket, const QString& method,
                                   const QString& path, const QByteArray& headers,
                                   const QByteArray& body, bool remote,
                                   const QString& callerLabel)
{
    Q_UNUSED(path)

    QString sessionHeader;
    QString protocolHeader;
    QString originHeader;
    for (const QByteArray& line : headers.split('\n')) {
        const QByteArray trimmed = line.trimmed();
        const QByteArray lower = trimmed.toLower();
        if (sessionHeader.isEmpty() &&
            (lower.startsWith("mcp-session-id:") || lower.startsWith("mcp-session:"))) {
            sessionHeader = QString::fromUtf8(trimmed.mid(trimmed.indexOf(':') + 1).trimmed());
        } else if (protocolHeader.isEmpty() && lower.startsWith("mcp-protocol-version:")) {
            protocolHeader = QString::fromUtf8(trimmed.mid(trimmed.indexOf(':') + 1).trimmed());
        } else if (originHeader.isEmpty() && lower.startsWith("origin:")) {
            originHeader = QString::fromUtf8(trimmed.mid(trimmed.indexOf(':') + 1).trimmed());
        }
    }

    // DNS-rebinding protection (2025-11-25), before any JSON-RPC parsing so a
    // foreign Origin never reaches the dispatcher. sendHttpResponse echoes the
    // stashed origin as Access-Control-Allow-Origin.
    if (!isOriginAllowed(originHeader)) {
        MCP_WARN_TAGGED("Server", QStringLiteral("Rejecting request from disallowed Origin: %1")
                                      .arg(originHeader));
        sendHttpResponse(socket, 403, "Origin not allowed", "text/plain");
        return;
    }
    if (socket && !originHeader.isEmpty())
        socket->setProperty("mcpOrigin", originHeader);

    if (method == "POST") {
        // JSON-RPC request. The body must be a single message object: batching
        // is defined only by 2025-03-26, which this server no longer serves.
        // An array is refused explicitly; `doc.object()` would read it as an
        // empty request and answer "method not found".
        QJsonParseError parseError;
        QJsonDocument doc = QJsonDocument::fromJson(body, &parseError);
        if (parseError.error != QJsonParseError::NoError
            || (!doc.isObject() && !doc.isArray())) {
            // QVariant(), not QJsonValue::Null: that is an unscoped enumerator
            // with value 0, so it binds as QVariant(int) and the id serialises as
            // 0, a legal id. JSON-RPC 2.0 requires null here.
            sendJsonRpcError(socket, -32700, "Parse error", QVariant());
            return;
        }

        if (doc.isArray()) {
            // Methods named so a log can tell an `[initialize, …]` startup
            // lockout from two harmless pings.
            const QJsonArray refusedBatch = doc.array();
            QStringList refusedMethods;
            for (const QJsonValue& element : refusedBatch) {
                refusedMethods << sanitizeForLog(element.toObject().value("method")
                                                     .toString(QStringLiteral("(non-object)")));
            }
            MCP_WARN_TAGGED("Server", QStringLiteral("Refused a JSON-RPC batch of %1 (%2) — no "
                                                     "supported revision defines batching")
                                          .arg(refusedBatch.size())
                                          .arg(refusedMethods.join(QStringLiteral(", "))));
            sendJsonRpcError(socket, -32600,
                             QStringLiteral("Batched requests are not supported. Send one "
                                            "JSON-RPC message per request."),
                             QVariant(),  // null id, see the parse-error note above
                             sessionHeader);
            return;
        }

        QJsonObject request = doc.object();
        const QString rpcMethod = request["method"].toString();

        // Era selection, before any session is touched. Ambiguity resolves to
        // LEGACY: a modern client's detection is specified to fall back from the
        // legacy error, while a legacy client mis-routed to modern has no
        // recovery. A live legacy session settles the era — see isModernRequest.
        const bool hasLegacySession =
            !sessionHeader.isEmpty() && findSession(sessionHeader) != nullptr;
        if (isModernRequest(request, hasLegacySession)) {
            handleModernRequest(socket, request, protocolHeader, callerLabel);
            return;
        }

        const SessionResolution resolved =
            resolveSessionForMessage(request, sessionHeader, protocolHeader);
        if (resolved.httpStatus != 0) {
            sendHttpResponse(socket, resolved.httpStatus, resolved.httpBody, "text/plain",
                             resolved.session ? resolved.session->id() : QString());
            return;
        }
        if (resolved.rpcErrorCode != 0) {
            sendJsonRpcError(socket, resolved.rpcErrorCode, resolved.rpcErrorMessage,
                             request["id"].toVariant(),
                             resolved.session ? resolved.session->id() : sessionHeader);
            return;
        }
        McpSession* session = resolved.session;

        session->touch();
        if (remote)
            session->setRemote(true);

        // A notification gets no JSON-RPC response, but HTTP still needs one.
        if (!request.contains("id")) {
            if (rpcMethod == "notifications/initialized") {
                // Client acknowledged initialization — nothing to do
            }
            sendHttpResponse(socket, 202, "", "application/json", session->id());
            return;
        }

        QJsonObject result = handleJsonRpc(
            request, session, socket, request["id"].toVariant(),
            effectiveProtocolVersion(session, resolved.headerProtocolVersion), callerLabel);

        // Answered later on the held connection.
        if (result.contains("_deferred"))
            return;

        sendJsonRpcResponse(socket, result, request["id"].toVariant(), session->id(),
                            effectiveProtocolVersion(session, resolved.headerProtocolVersion));

    } else if (method == "GET") {
        bool wantsSse = false;
        for (const QByteArray& line : headers.split('\n')) {
            if (line.trimmed().toLower().startsWith("accept:") &&
                line.toLower().contains("text/event-stream")) {
                wantsSse = true;
                break;
            }
        }

        if (!wantsSse) {
            // GET without Accept: text/event-stream is invalid per MCP Streamable HTTP spec
            sendHttpResponse(socket, 405, "Method not allowed. Use POST for JSON-RPC.", "text/plain");
            return;
        }

        // A terminated session gets 404 here too: opening an SSE stream is the
        // FIRST thing a client does after losing one, and a stream that can never
        // carry an event would leave it waiting instead of re-initializing.
        if (isTerminatedSession(sessionHeader)) {
            sendHttpResponse(socket, 404, "Session terminated", "text/plain");
            return;
        }

        // Count only live entries: a nulled QPointer holds a slot until
        // probeSseKeepalives() GCs it on the next 30 s tick.
        int liveSseCount = 0;
        for (const QPointer<QTcpSocket>& p : std::as_const(m_sseClients))
            if (!p.isNull()) ++liveSseCount;
        if (liveSseCount >= MaxSseConnections) {
            sendHttpResponse(socket, 429, "Too many SSE connections", "text/plain");
            return;
        }

        McpSession* sseSession = findSession(sessionHeader);
        if (remote && sseSession)
            sseSession->setRemote(true);

        QByteArray response;
        response.append("HTTP/1.1 200 OK\r\n");
        response.append("Content-Type: text/event-stream\r\n");
        response.append("Cache-Control: no-cache\r\n");
        response.append("Connection: keep-alive\r\n");
        if (!originHeader.isEmpty()) {
            response.append("Access-Control-Allow-Origin: " + originHeader.toUtf8() + "\r\n");
            response.append("Access-Control-Allow-Credentials: true\r\n");
            response.append("Vary: Origin\r\n");
        } else {
            response.append("Access-Control-Allow-Origin: *\r\n");
        }
        response.append("Access-Control-Expose-Headers: Mcp-Session-Id, Mcp-Session, MCP-Protocol-Version\r\n");
        if (sseSession) {
            response.append("Mcp-Session-Id: " + sseSession->id().toUtf8() + "\r\n");
            response.append("Mcp-Session: " + sseSession->id().toUtf8() + "\r\n");
            response.append("MCP-Protocol-Version: " + sseSession->protocolVersion().toUtf8() + "\r\n");
        }
        response.append("\r\n");

        // Prime the client for reconnection before any real event.
        //
        //   - `retry` (2025-11-25 SHOULD): 3 s trades a short user-visible gap
        //     against hammering a server that is down. Not derived from the 30 s
        //     keepalive probe: a client returning at 3 s comes back while its own
        //     half-open slot still counts toward MaxSseConnections.
        //
        //   - the opening event carries an ID and NO `data` field, so the client
        //     has a Last-Event-ID immediately. Per the HTML SSE processing model
        //     `data: \n\n` would DISPATCH a `message` carrying "", which every
        //     MCP client JSON.parses and throws on.
        //
        // No `Last-Event-ID` replay (a MAY; partial replay is worse than none).
        // Deliberately unmet: the 2025-11-25 SHOULD that event IDs encode the
        // originating stream, which only buys something once replay exists.
        response.append("retry: 3000\n");
        response.append("id: " + QByteArray::number(++m_sseEventId) + "\n\n");
        socket->write(response);
        socket->flush();

        m_sseClients.append(QPointer<QTcpSocket>(socket));
        if (sseSession)
            sseSession->setSseSocket(socket);

        connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
            m_sseClients.removeAll(QPointer<QTcpSocket>(socket));
            // The client may reconnect SSE without re-initializing, so keep the
            // session alive.
            for (auto* s : std::as_const(m_sessions)) {
                if (s->sseSocket() == socket) {
                    s->setSseSocket(nullptr);
                    break;
                }
            }
            MCP_LOG_TAGGED("Server", QStringLiteral("SSE client disconnected, remaining: %1")
                                         .arg(m_sseClients.size()));
        });
        MCP_LOG_TAGGED("Server", QStringLiteral("SSE client connected, total: %1")
                                 .arg(m_sseClients.size()));

    } else if (method == "DELETE") {
        // Already terminated: 404, not a second 200.
        if (isTerminatedSession(sessionHeader)) {
            sendHttpResponse(socket, 404, "Session terminated", "text/plain");
            return;
        }

        McpSession* session = findSession(sessionHeader);
        if (session) {
            // Answer the client holding the confirmation open rather than dropping it.
            if (m_pendingConfirmation.has_value() && m_pendingConfirmation->sessionId == session->id())
                abandonPendingConfirmation(QStringLiteral("its session was terminated"));
            m_sessions.remove(session->id());
            MCP_LOG_TAGGED("Server", QStringLiteral("Client ended session %1").arg(session->id()));
            flushStaleSessionLog(session->id());
            // Recorded AFTER the pending-confirmation cleanup above, so nothing
            // can observe a tombstoned ID whose session is still half-alive.
            recordTerminatedSession(session->id());
            delete session;
            emit activeSessionCountChanged();
        }
        sendHttpResponse(socket, 200, "{}", "application/json");

    } else if (method == "OPTIONS") {
        // CORS preflight. MCP-Protocol-Version is required on every request
        // after `initialize` per 2025-06-18, so it must be in the allowlist.
        sendHttpResponse(socket, 204, "", "", QString(),
                         {{"Access-Control-Allow-Methods", "POST, GET, DELETE, OPTIONS"},
                          {"Access-Control-Allow-Headers", "Content-Type, Authorization, Mcp-Session, Mcp-Session-Id, MCP-Protocol-Version"},
                          {"Access-Control-Max-Age", "86400"}});

    } else {
        sendHttpResponse(socket, 405, "Method not allowed", "text/plain");
    }
}

static QJsonObject makeJsonRpcError(int code, const QString& message, const QVariant& id)
{
    QJsonObject error;
    error["code"] = code;
    error["message"] = message;

    QJsonObject response;
    response["jsonrpc"] = "2.0";
    response["id"] = QJsonValue::fromVariant(id);
    response["error"] = error;
    return response;
}

// A JSON-RPC error carried inside a handler's RESULT object, for the handlers
// that return one up to sendJsonRpcResponse() rather than writing it themselves.
static QJsonObject makeErrorResult(int code, const QString& message)
{
    QJsonObject errorObj;
    errorObj["code"] = code;
    errorObj["message"] = message;
    QJsonObject result;
    result["error"] = errorObj;
    return result;
}

// A `tools/call` that never reached a handler, as a JSON-RPC error result.
//
// An unregistered tool name is `-32602` Invalid params, as in the tools spec's
// own `Unknown tool: …` example. Wrong-dispatch (our wiring bug) and an
// access-level refusal stay `-32603`.
static QJsonObject registryErrorResult(const QString& message, McpRegistryFailure failure)
{
    switch (failure) {
    case McpRegistryFailure::NotFound:
        return makeErrorResult(-32602, message);
    case McpRegistryFailure::WrongDispatch:
    case McpRegistryFailure::AccessDenied:
        return makeErrorResult(-32603, message);
    case McpRegistryFailure::None:
        break;
    }
    // Unreachable. No `default`, so a new enumerator is a -Wswitch warning.
    Q_UNREACHABLE_RETURN(makeErrorResult(-32603, message));
}

// A request still carrying an ID this server ended must be answered 404 (MUST,
// 2025-03-26 onward): that tells the client to start a new session.
//
// ONE rule, consulted from every verb ("any subsequent request"): POST via
// resolveSessionForMessage, GET and DELETE from handleHttpRequest directly.
//
// The single exemption is `initialize`, applied at its own call site: re-initializing
// is the documented recovery move after a 404, so rejecting it strands the client.
bool McpServer::isTerminatedSession(const QString& sessionId) const
{
    if (sessionId.isEmpty() || !m_terminatedSessions.contains(sessionId))
        return false;
    MCP_INFO_TAGGED("Server", QStringLiteral("Request for terminated session %1 — 404")
                                  .arg(sessionId));
    return true;
}

QString McpServer::effectiveProtocolVersion(const McpSession* session,
                                            const QString& headerProtocolVersion)
{
    if (!headerProtocolVersion.isEmpty())
        return headerProtocolVersion;
    // Cannot be null: the call site already dereferenced it (session->touch()).
    // Asserted, not defaulted, so a lost session is not served a guessed version.
    Q_ASSERT(session);
    return session->protocolVersion();
}

McpServer::SessionResolution McpServer::resolveSessionForMessage(const QJsonObject& request,
                                                                 const QString& sessionHeader,
                                                                 const QString& protocolHeader)
{
    SessionResolution out;
    const QString rpcMethod = request["method"].toString();

    // sessionHeader lets a reconnecting client reuse its existing session.
    if (rpcMethod == "initialize") {
        // Deliberately reached WITHOUT the terminated-session check below (see
        // isTerminatedSession).
        out.session = findOrCreateSession(sessionHeader);
        if (!out.session) {
            out.rpcErrorCode = -32000;
            out.rpcErrorMessage = QStringLiteral("Too many sessions");
        }
        // headerProtocolVersion deliberately left empty: an `initialize` names
        // its version in the body, and effectiveProtocolVersion() reads what it
        // negotiated live when the response is sent.
        return out;
    }

    // Checked BEFORE the auto-recovery below, which must stay reachable for IDs
    // we never terminated. See isTerminatedSession() for the whole rule; the
    // `initialize` exemption is the early return above.
    if (isTerminatedSession(sessionHeader)) {
        out.httpStatus = 404;
        out.httpBody = "Session terminated";
        return out;
    }

    McpSession* session = findSession(sessionHeader);
    // mcp-remote doesn't always send the Mcp-Session header after initialize.
    if (!session && sessionHeader.isEmpty() && m_sessions.size() == 1) {
        session = m_sessions.begin().value();
    }
    // Auto-recover a stale or expired ID: mcp-remote can't re-initialize on its
    // own, so rejecting here leaves the client broken until restart.
    if (!session) {
        if (m_sessions.size() == 1) {
            // The client almost certainly owns the only session; reusing it
            // avoids leaking a new session on every request.
            session = m_sessions.begin().value();
            {
                const QString text =
                    QStringLiteral("Stale session header, reusing sole session %1")
                        .arg(session->id());
                LogCollapse::Collapsed collapsed;
                if (m_staleSessionLog.shouldLog(session->id(), text,
                                                QDateTime::currentMSecsSinceEpoch(),
                                                &collapsed)) {
                    MCP_INFO_TAGGED("Server", text + LogCollapse::suffix(collapsed));
                }
            }
            // Adopt the client's MCP-Protocol-Version (when present and
            // supported) so the mismatch check below doesn't 400 a
            // recovered client whose prior negotiation differed from the
            // session's. Mirrors the auto-create branch.
            if (!protocolHeader.isEmpty()
                && legacyProtocolVersions().contains(protocolHeader)
                && protocolHeader != session->protocolVersion()) {
                session->setProtocolVersion(protocolHeader);
            }
        } else {
            MCP_INFO_TAGGED("Server", QStringLiteral("Session not found (expired or stale), "
                                     "auto-creating new session"));
            session = findOrCreateSession(QString());
            if (!session) {
                out.rpcErrorCode = -32000;
                out.rpcErrorMessage = QStringLiteral("Too many sessions");
                return out;
            }
            // The client already completed initialize in a prior session.
            // Adopt its MCP-Protocol-Version only when supported, so an
            // unrecognized header cannot push the gate into an unspec'd state.
            session->setInitialized(true);
            if (!protocolHeader.isEmpty()
                && legacyProtocolVersions().contains(protocolHeader)) {
                session->setProtocolVersion(protocolHeader);
            }
        }
    }
    out.session = session;

    // The `MCP-Protocol-Version` header, in three cases that must stay distinct.
    //
    // 400 is licensed only for "an invalid or unsupported MCP-Protocol-Version"
    // (2025-06-18 basic/transports). Matching the NEGOTIATED version is a SHOULD
    // on the CLIENT, not a server gate (the conformance suite's
    // server-accepts-multiple-post-streams scenario checks this).
    //
    //   1. `2025-03-26` — the value the spec tells a SERVER to assume when no
    //      header arrives, and which clients emit for the same reason. Treated
    //      as ABSENT, so the session's version stands: a deliberate deviation
    //      from the MUST, inferred from client behaviour.
    //   2. A version we support — honoured FOR THIS MESSAGE only; the session's
    //      negotiated version is not touched.
    //   3. Anything else — 400, per the MUST.
    //
    // Cases 1 and 2 must not be collapsed: honouring the sentinel as a version
    // would claim 2025-03-26 semantics (batching among them).
    const bool headerIsCompatSentinel =
        protocolHeader == QLatin1String("2025-03-26");

    if (!protocolHeader.isEmpty() && session->initialized()) {
        if (headerIsCompatSentinel) {
            // DEBUG, not WARN: the conformance suite sends this on every
            // concurrent POST. Not silent: a client that really speaks that
            // revision is the one that then sends a batch.
            MCP_LOG_TAGGED("Server", QStringLiteral("MCP-Protocol-Version 2025-03-26 treated as "
                                                    "absent (not negotiable) — session %1 stays "
                                                    "on %2")
                                         .arg(session->id(), session->protocolVersion()));
        } else if (!legacyProtocolVersions().contains(protocolHeader)) {
            // LEGACY versions only: the era is decided by the request's shape,
            // and a modern header on a request with no modern `_meta` would
            // answer a legacy request under modern rules.
            MCP_WARN_TAGGED("Server", QStringLiteral("Unsupported protocol version — header %1, "
                                                     "session %2")
                                          .arg(protocolHeader, session->protocolVersion()));
            out.httpStatus = 400;
            out.httpBody = "Unsupported MCP-Protocol-Version: " + protocolHeader.toUtf8();
            return out;
        } else {
            if (protocolHeader != session->protocolVersion()) {
                MCP_LOG_TAGGED("Server", QStringLiteral("Answering under header version %1 rather "
                                                        "than negotiated %2")
                                             .arg(protocolHeader, session->protocolVersion()));
            }
            out.headerProtocolVersion = protocolHeader;
        }
    }

    if (!session->initialized() && rpcMethod != "notifications/initialized"
        && rpcMethod != "ping") {
        out.rpcErrorCode = -32600;
        out.rpcErrorMessage = QStringLiteral("Session not initialized");
    }
    return out;
}

// Only the ENVELOPE forks from legacy: which version applies, that no session is
// created, and how the result is framed. Everything below `handleJsonRpc` is the
// same code legacy runs.
void McpServer::handleModernRequest(QTcpSocket* socket, const QJsonObject& request,
                                    const QString& protocolHeader, const QString& callerLabel)
{
    const QVariant requestId = request.value(QLatin1String("id")).toVariant();
    const QJsonObject params = request.value(QLatin1String("params")).toObject();
    const QJsonObject meta = params.value(QLatin1String(kMetaKey)).toObject();
    const QString metaVersion = meta.value(QLatin1String(kMetaProtocolVersion)).toString();

    // One place frames a modern error, so its HTTP status and JSON-RPC code agree.
    const auto sendModernError = [this, socket, requestId, &request](int code,
                                                                   const QString& message,
                                                           const QJsonObject& data = {}) {
        QJsonObject error{{"code", code}, {"message", message}};
        if (!data.isEmpty())
            error["data"] = data;
        QJsonObject response{{"jsonrpc", "2.0"},
                             {"id", QJsonValue::fromVariant(requestId)},
                             {"error", error}};
        // Logged here so every refusal is. A method this server never had is a
        // client probing for an optional one (Claude Code asks for
        // resources/templates/list); one the era REMOVED means a misconfigured
        // client, and stays a warning.
        const QString method = request.value(QLatin1String("method")).toString();
        const QString refusal = QStringLiteral("Refusing modern %1 — %2 (%3)")
                                    .arg(sanitizeForLog(method), message)
                                    .arg(code);
        if (code == -32601 && !removedInModernEra(method))
            MCP_LOG_TAGGED("Server", refusal);
        else
            MCP_WARN_TAGGED("Server", refusal);
        sendHttpResponse(socket, modernHttpStatusForError(code),
                         QJsonDocument(response).toJson(QJsonDocument::Compact),
                         "application/json");
    };

    // `_meta` validation, before anything reads it. `protocolVersion` and
    // `clientCapabilities` are both REQUIRED by RequestMetaObject; `clientInfo`
    // is NOT — spec PR #3002 demoted it to a SHOULD, so demanding it would fail a
    // conforming client.
    if (!params.contains(QLatin1String(kMetaKey))) {
        sendModernError(-32602, QStringLiteral("Missing params._meta"));
        return;
    }
    if (metaVersion.isEmpty()) {
        sendModernError(-32602, QStringLiteral("Missing _meta "
                                               "io.modelcontextprotocol/protocolVersion"));
        return;
    }
    if (!meta.contains(QLatin1String(kMetaClientCapabilities))) {
        sendModernError(-32602, QStringLiteral("Missing _meta "
                                               "io.modelcontextprotocol/clientCapabilities"));
        return;
    }

    // "For the HTTP transport, this value MUST match the `MCP-Protocol-Version`
    // header; otherwise the server MUST return a 400 Bad Request". An absent
    // header cannot disagree.
    if (!protocolHeader.isEmpty() && protocolHeader != metaVersion) {
        sendModernError(kErrHeaderMismatch,
                        QStringLiteral("MCP-Protocol-Version header does not match the "
                                       "protocol version in _meta"));
        return;
    }

    // A MODERN version, not merely a supported one: a modern-shaped request
    // naming `2025-06-18` would invent semantics no revision defines.
    if (!modernProtocolVersions().contains(metaVersion)) {
        // Carries the list a client retries from, so it recovers without
        // calling server/discover.
        QJsonArray supported;
        for (const QString& v : modernProtocolVersions())
            supported.append(v);

        sendModernError(kErrUnsupportedProtocolVersion,
                        QStringLiteral("Unsupported protocol version"),
                        QJsonObject{{"supported", supported}, {"requested", metaVersion}});
        return;
    }

    const QJsonObject clientInfo = meta.value(QLatin1String(kMetaClientInfo)).toObject();
    const QString method = request.value(QLatin1String("method")).toString();
    // Name the TOOL for tools/call: otherwise 179 identical lines in one
    // submitted log said a call happened, not which one.
    QString detail;
    if (method == QLatin1String("tools/call")) {
        const QString toolName = request.value(QLatin1String("params")).toObject()
                                     .value(QLatin1String("name")).toString();
        // Client-supplied, so sanitized.
        detail = QStringLiteral(" tool=%1")
                     .arg(toolName.isEmpty() ? QStringLiteral("(unnamed)")
                                             : sanitizeForLog(toolName));
    }
    MCP_LOG_TAGGED("Server", QStringLiteral("modern %1%2 — client=%3 v%4 version=%5")
                                 .arg(sanitizeForLog(method),
                                      detail,
                                      sanitizeForLog(clientInfo.value(QLatin1String("name"))
                                                         .toString()),
                                      sanitizeForLog(clientInfo.value(QLatin1String("version"))
                                                         .toString()),
                                      metaVersion));

    // A notification carries no id and gets 202, exactly as in legacy.
    if (!request.contains(QLatin1String("id"))) {
        sendHttpResponse(socket, 202, "", "application/json");
        return;
    }

    // No session, and none synthesized: one keyed on transport identity would
    // reintroduce every reaper and behave like neither era.
    QJsonObject result = handleJsonRpc(request, /*session=*/nullptr, socket, requestId,
                                       metaVersion, callerLabel);

    if (result.contains(QLatin1String("_deferred")))
        return;

    if (result.contains(QLatin1String("error"))) {
        const QJsonObject error = result.value(QLatin1String("error")).toObject();
        sendModernError(error.value(QLatin1String("code")).toInt(),
                        error.value(QLatin1String("message")).toString(),
                        error.value(QLatin1String("data")).toObject());
        return;
    }

    // `resultType` is REQUIRED on every modern result. Always "complete": the
    // other value, "input_required", belongs to MRTR, which this server does not
    // implement. Stamped here, where every modern result passes, since nothing
    // below knows which era it is in.
    result["resultType"] = QStringLiteral("complete");

    // `serverInfo` in each result's `_meta` is a SHOULD: a modern caller has no
    // handshake to learn it from.
    QJsonObject resultMeta = result.value(QLatin1String(kMetaKey)).toObject();
    resultMeta[QLatin1String(kMetaServerInfo)] =
        QJsonObject{{"name", "Decenza MCP Server"},
                    {"version", QString::fromLatin1(McpSurfaceVersion)},
                    {"appVersion", QStringLiteral(VERSION_STRING)},
                    {"buildNumber", versionCode()}};
    result[QLatin1String(kMetaKey)] = resultMeta;

    QJsonObject response{{"jsonrpc", "2.0"},
                         {"id", QJsonValue::fromVariant(requestId)},
                         {"result", result}};
    sendHttpResponse(socket, 200, QJsonDocument(response).toJson(QJsonDocument::Compact),
                     "application/json");
}

// Replaces the HTTP GET endpoint AND `resources/subscribe`/`unsubscribe` in one
// request that declares everything it wants. The stream answers `text/event-stream` and never completes. Its JSON-RPC
// response exists but is sent only if the server tears the subscription down
// gracefully; an abrupt transport close carries no response at all.
QJsonObject McpServer::handleSubscriptionsListen(const QJsonObject& params, QTcpSocket* socket,
                                                 const QVariant& requestId)
{
    if (!socket || socket->state() != QAbstractSocket::ConnectedState) {
        MCP_WARN_TAGGED("Server", QStringLiteral("subscriptions/listen refused — no live "
                                                 "connection to hold open"));
        return makeErrorResult(-32603, QStringLiteral("No connection to hold open"));
    }

    // The same ceiling the legacy GET stream enforces: these streams also
    // occupy m_sseClients.
    int liveStreams = 0;
    for (const QPointer<QTcpSocket>& p : std::as_const(m_sseClients))
        if (!p.isNull()) ++liveStreams;
    if (liveStreams >= MaxSseConnections) {
        MCP_WARN_TAGGED("Server", QStringLiteral("subscriptions/listen refused — %1 streams "
                                                 "already open").arg(liveStreams));
        return makeErrorResult(-32000, QStringLiteral("Too many concurrent streams"));
    }

    // Opt-in, and strictly so: "the server MUST NOT send notification types the
    // client has not explicitly requested". A filter naming nothing is legal.
    const QJsonObject filter = params.value(QLatin1String("notifications")).toObject();

    ModernSubscription sub;
    sub.socket = socket;
    sub.requestId = requestId;
    sub.resourcesListChanged = filter.value(QLatin1String("resourcesListChanged")).toBool();
    sub.toolsListChanged = filter.value(QLatin1String("toolsListChanged")).toBool();
    sub.promptsListChanged = filter.value(QLatin1String("promptsListChanged")).toBool();
    for (const QJsonValue& uri : filter.value(QLatin1String("resourceSubscriptions")).toArray())
        sub.resourceUris.insert(uri.toString());

    // The legacy stream's headers minus the session bits. No `retry` and no
    // priming event: both exist for SSE RESUMPTION, which 2026-07-28 removed
    // along with `Last-Event-ID`.
    QByteArray headers;
    headers.append("HTTP/1.1 200 OK\r\n");
    headers.append("Content-Type: text/event-stream\r\n");
    headers.append("Cache-Control: no-cache\r\n");
    headers.append("Connection: keep-alive\r\n");
    headers.append("\r\n");
    socket->write(headers);
    socket->flush();

    m_modernSubscriptions.append(sub);
    m_sseClients.append(QPointer<QTcpSocket>(socket));

    // The acknowledgment MUST be the first message on the stream, and the server
    // MUST NOT send any notification before it. It reports which of the
    // requested types were actually AGREED — "only includes notification types
    // the server actually supports; if the client requested an unsupported type
    // it is omitted".
    //
    // Only `resourceSubscriptions` is agreed. The three listChanged types are
    // not: tools and resources never change while the app runs and there are no
    // prompts, so agreeing would promise notifications that never arrive.
    QJsonObject agreed;
    if (!sub.resourceUris.isEmpty()) {
        QJsonArray uris;
        for (const QString& uri : sub.resourceUris)
            uris.append(uri);
        agreed["resourceSubscriptions"] = uris;
    }

    QJsonObject ackMeta;
    ackMeta[QLatin1String(kMetaSubscriptionId)] = QJsonValue::fromVariant(requestId);
    QJsonObject ackParams;
    ackParams["notifications"] = agreed;
    ackParams[QLatin1String(kMetaKey)] = ackMeta;
    QJsonObject ack;
    ack["jsonrpc"] = "2.0";
    ack["method"] = "notifications/subscriptions/acknowledged";
    ack["params"] = ackParams;

    QByteArray ackEvent;
    ackEvent.append("event: message\n");
    ackEvent.append("data: ");
    ackEvent.append(QJsonDocument(ack).toJson(QJsonDocument::Compact));
    ackEvent.append("\n\n");
    socket->write(ackEvent);
    socket->flush();

    connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
        for (qsizetype i = m_modernSubscriptions.size() - 1; i >= 0; --i) {
            if (m_modernSubscriptions[i].socket.data() == socket)
                m_modernSubscriptions.removeAt(i);
        }
        m_sseClients.removeAll(QPointer<QTcpSocket>(socket));
        MCP_INFO_TAGGED("Server", QStringLiteral("subscriptions/listen stream closed, "
                                                 "remaining: %1")
                                      .arg(m_modernSubscriptions.size()));
    });

    MCP_INFO_TAGGED("Server", QStringLiteral("subscriptions/listen opened — %1 resource(s), "
                                             "listChanged tools=%2 resources=%3")
                                  .arg(sub.resourceUris.size())
                                  .arg(sub.toolsListChanged)
                                  .arg(sub.resourcesListChanged));

    // Deferred: a JSON body written into the event stream would be parsed as an
    // event.
    QJsonObject deferred;
    deferred["_deferred"] = true;
    return deferred;
}

// Separate from the legacy loop because the recipients differ: legacy sends to a session with no
// subscriptions ("everything"); modern sends only what was opted into.
void McpServer::broadcastToModernSubscriptions(const QString& resourceUri)
{
    if (m_modernSubscriptions.isEmpty())
        return;

    for (qsizetype i = m_modernSubscriptions.size() - 1; i >= 0; --i) {
        const ModernSubscription& sub = m_modernSubscriptions[i];
        QTcpSocket* client = sub.socket.data();
        if (!client || client->state() != QAbstractSocket::ConnectedState) {
            m_modernSubscriptions.removeAt(i);
            continue;
        }
        if (!sub.resourceUris.contains(resourceUri))
            continue;

        // Every notification on a listen stream MUST carry the subscription id,
        // so a client holding more than one stream can tell them apart.
        QJsonObject meta;
        meta[QLatin1String(kMetaSubscriptionId)] = QJsonValue::fromVariant(sub.requestId);

        QJsonObject notificationParams;
        notificationParams["uri"] = resourceUri;
        notificationParams[QLatin1String(kMetaKey)] = meta;

        QJsonObject notification;
        notification["jsonrpc"] = "2.0";
        notification["method"] = "notifications/resources/updated";
        notification["params"] = notificationParams;

        QByteArray event;
        event.append("event: message\n");
        event.append("data: ");
        event.append(QJsonDocument(notification).toJson(QJsonDocument::Compact));
        event.append("\n\n");
        client->write(event);
        client->flush();
    }
}

QJsonObject McpServer::handleJsonRpc(const QJsonObject& request, McpSession* session,
                                     QTcpSocket* socket, const QVariant& requestId,
                                     const QString& protocolVersion, const QString& callerLabel)
{
    QString method = request["method"].toString();
    QJsonObject params = request["params"].toObject();

    // Refused here rather than by omission because the handlers below are SHARED
    // with legacy, where all of these are correct and must keep working.
    if (isModernProtocolVersion(protocolVersion) && removedInModernEra(method))
        return makeErrorResult(-32601, "Method not found in this protocol era: " + method);

    if (method == QLatin1String("subscriptions/listen")) {
        // Modern-only: legacy reaches the same notifications through its GET
        // stream and the two subscribe verbs, all of which still work there.
        if (!isModernProtocolVersion(protocolVersion))
            return makeErrorResult(-32601, "Method not found: " + method);
        return handleSubscriptionsListen(params, socket, requestId);
    }
    if (method == QLatin1String("server/discover")) {
        // Modern-only: a legacy client has `initialize` for the same job, and
        // this method does not exist in any revision it can negotiate.
        if (!isModernProtocolVersion(protocolVersion))
            return makeErrorResult(-32601, "Method not found: " + method);
        return handleServerDiscover(protocolVersion);
    }
    if (method == "initialize")
        return handleInitialize(params, session);
    if (method == "tools/list")
        return handleToolsList(params, protocolVersion);
    if (method == "tools/call")
        return handleToolsCall(params, session, socket, requestId, protocolVersion, callerLabel);
    if (method == "resources/list")
        return handleResourcesList(params, protocolVersion);
    if (method == "resources/read")
        return handleResourcesRead(params, session, socket, requestId, protocolVersion);
    if (method == "resources/subscribe")
        return handleResourcesSubscribe(params, session);
    if (method == "resources/unsubscribe")
        return handleResourcesUnsubscribe(params, session);
    if (method == "ping")
        return QJsonObject(); // empty result per spec

    return makeErrorResult(-32601, "Method not found: " + method);
}

// `ttlMs` + `cacheScope`, required on every list and read result from
// 2026-07-28 (`CacheableResult`, which ListToolsResult, ListResourcesResult,
// ReadResourceResult and DiscoverResult all extend — none of the fields is
// optional there).
//
// Emitted ONLY at 2026-07-28 and above: a strict earlier client has no schema
// for them.
//
//   - LIST results are fixed for the process lifetime; an hour is a hint, and a
//     client re-fetches on reconnect anyway.
//   - READ results are LIVE: cached `decenza://machine/state` telemetry is
//     actively wrong, so zero ("immediately stale").
//
// `cacheScope` defaults to "private": tools/list is filtered by the caller's
// access level and reads carry the user's own shot data, so a shared cache
// could leak. `server/discover` passes "public": its payload is identical for
// every caller, and the spec's own DiscoverResult example marks it public.
static void applyCacheHints(QJsonObject& result, const QString& protocolVersion,
                            int ttlMs, const char* cacheScope = "private")
{
    if (!McpServer::isModernProtocolVersion(protocolVersion))
        return;
    result["ttlMs"] = ttlMs;
    result["cacheScope"] = QString::fromLatin1(cacheScope);
}

// Registered once at startup, never changed while the app runs.
static constexpr int CacheTtlListMs = 3600000;   // 1 hour
// Live machine telemetry — a cached read is actively wrong, not merely stale.
static constexpr int CacheTtlReadMs = 0;

// The server-level `instructions` string (#1162), spelled once: carried by the
// legacy `initialize` result and by `server/discover`.
static QString shotCitationInstructions()
{
    return QStringLiteral(
        "When you refer to one of the user's espresso shots in a reply, "
        "identify it by its local date and time — the handle shown in the "
        "app's Shot History — for example \"your May 10, 9:04 AM shot\". "
        "Never cite the numeric shot `id`: it is an internal database key "
        "with no user-facing counterpart, and a user told to look at "
        "\"shot 5188\" cannot find it anywhere. Shots appear in "
        "dialing_get_context (dialInSessions, bestRecentShot) and "
        "shots_list, each carrying a local ISO `timestamp` — render it "
        "the way a person reads a clock. Use the numeric `id` only as an "
        "opaque argument to other tools.");
}

// `server/discover` — the modern era's replacement for learning what a server is
// without a handshake.
//
// A client may call this up front, or invoke a method directly and retry from
// `UnsupportedProtocolVersionError`'s `supported` list; both must work. This
// request carries `_meta` like any other, with no exemption for discovery.
QJsonObject McpServer::handleServerDiscover(const QString& protocolVersion)
{
    QJsonObject result;

    // A PROMISE: built from the accessor the request path validates against.
    QJsonArray versions;
    for (const QString& v : modernProtocolVersions())
        versions.append(v);
    result["supportedVersions"] = versions;

    // `resources.subscribe` still means "supports resource updates", now via
    // `subscriptions/listen`'s `resourceSubscriptions`. No `listChanged`: tools
    // and resources never change while the app runs.
    QJsonObject resourcesCap;
    resourcesCap["subscribe"] = true;
    result["capabilities"] = QJsonObject{{"tools", QJsonObject{}},
                                         {"resources", resourcesCap}};

    // Optional; without it a modern client never sees the shot-citation rule
    // (#1162).
    result["instructions"] = shotCitationInstructions();

    // DiscoverResult extends CacheableResult; it changes only across app
    // versions, so a list TTL.
    applyCacheHints(result, protocolVersion, CacheTtlListMs, "public");
    return result;
}

QJsonObject McpServer::handleInitialize(const QJsonObject& params, McpSession* session)
{
    session->setClientCapabilities(params["capabilities"].toObject());
    session->setInitialized(true);

    QJsonObject serverCapabilities;

    QJsonObject toolsCap;
    serverCapabilities["tools"] = toolsCap;

    QJsonObject resourcesCap;
    resourcesCap["subscribe"] = true;
    serverCapabilities["resources"] = resourcesCap;

    QJsonObject serverInfo;
    serverInfo["name"] = "Decenza MCP Server";
    // The SURFACE version, not the app's — see McpSurfaceVersion.
    serverInfo["version"] = QString::fromLatin1(McpSurfaceVersion);
    serverInfo["appVersion"] = QStringLiteral(VERSION_STRING);
    serverInfo["buildNumber"] = versionCode();

    // Accept what the client requests if we support it, otherwise our preferred
    // version (the first entry). LEGACY revisions only: a client that reached
    // the handshake cannot speak a handshake-less era, so a modern revision is
    // neither a candidate nor the fallback.
    QString clientVersion = params["protocolVersion"].toString();
    const QStringList& supportedVersions = legacyProtocolVersions();
    QString negotiatedVersion = supportedVersions.contains(clientVersion)
        ? clientVersion : supportedVersions.first();

    const QJsonObject clientInfo = params["clientInfo"].toObject();
    // A client asking for something we do not serve is answered with our latest,
    // per "the server MUST respond with another protocol version it supports.
    // This SHOULD be the latest version supported by the server" (2025-06-18
    // lifecycle, Version Negotiation).
    //
    // WARN: the INFO line below looks identical to a successful negotiation, and
    // this explains a "my client stopped working after the update" report. The
    // direction is UP, unlike the header-absent default — see
    // McpSession::protocolVersion().
    if (!clientVersion.isEmpty() && !supportedVersions.contains(clientVersion)) {
        MCP_WARN_TAGGED("Server", QStringLiteral("Client requested unsupported protocol %1 — "
                                                 "answering %2. It will receive fields that "
                                                 "revision does not define.")
                                      .arg(sanitizeForLog(clientVersion), negotiatedVersion));
    }

    if (session)
        session->setProtocolVersion(negotiatedVersion);

    // INFO the first time a client connects in this run: some re-initialize every few
    // minutes (codex-mcp-client, 158 times in one day), which buried the tier.
    const QString clientName = sanitizeForLog(clientInfo["name"].toString());
    const QString clientBuild = sanitizeForLog(clientInfo["version"].toString());
    const QString initLine = QStringLiteral("initialize — client=%1 v%2 requested=%3 negotiated=%4 session=%5")
                                 .arg(clientName, clientBuild, sanitizeForLog(clientVersion), negotiatedVersion,
                                      session ? session->id() : QStringLiteral("(none)"));
    const QString clientKey = clientName + QLatin1Char(' ') + clientBuild;
    const bool firstFromClient = !m_initializedClients.contains(clientKey)
                                 && m_initializedClients.size() < MaxRememberedClients;
    if (firstFromClient)
        m_initializedClients.insert(clientKey);
    if (firstFromClient)
        MCP_INFO_TAGGED("Server", initLine);
    else
        MCP_LOG_TAGGED("Server", initLine);

    QJsonObject result;
    result["protocolVersion"] = negotiatedVersion;
    result["capabilities"] = serverCapabilities;
    result["serverInfo"] = serverInfo;

    // MCP `instructions` (#1162): for clients that never call ai_advisor_invoke
    // or request includeFullKnowledge (opt-in since #1164), this is the only
    // carrier of the shot-citation rule. Unconditional: `instructions` has been
    // optional on `InitializeResult` since `schema/2024-11-05/schema.ts`.
    result["instructions"] = shotCitationInstructions();
    return result;
}

QJsonObject McpServer::handleToolsList(const QJsonObject& params, const QString& protocolVersion)
{
    Q_UNUSED(params)

    int accessLevel = m_settings ? m_settings->mcp()->mcpAccessLevel() : 0;

    QJsonObject result;
    result["tools"] = m_toolRegistry->listTools(accessLevel, protocolVersion);
    applyCacheHints(result, protocolVersion, CacheTtlListMs);
    return result;
}

namespace {
// How a caller is named in a rate-limiter key and its refusal log. `label` comes
// from the remote connector: behind an embedded tunnel every remote client
// arrives as 127.0.0.1. A socket with no peer address (a test harness, a
// torn-down connection) is still bounded, under one key.
QString callerKeyFor(const QTcpSocket* socket, const QString& label)
{
    if (!label.isEmpty())
        return label;
    return (socket && !socket->peerAddress().isNull())
               ? socket->peerAddress().toString()
               : QStringLiteral("(unknown-peer)");
}
}  // namespace

QJsonObject McpServer::handleToolsCall(const QJsonObject& params, McpSession* session,
                                       QTcpSocket* socket, const QVariant& requestId,
                                       const QString& protocolVersion, const QString& callerLabel)
{
    QString toolName = params["name"].toString();
    QJsonObject arguments = params["arguments"].toObject();

    int accessLevel = m_settings ? m_settings->mcp()->mcpAccessLevel() : 0;
    const bool modern = isModernProtocolVersion(protocolVersion);

    if (modern) {
        // Charged to a session-independent per-caller limiter. Resolved from the
        // ARGUMENTS: a merged tool's read verb must not spend its write budget.
        const QString modernCategory = m_toolRegistry->categoryFor(toolName, arguments);
        if (modernCategory == QLatin1String("control")
            || modernCategory == QLatin1String("settings")) {
            const QString callerKey = callerKeyFor(socket, callerLabel);
            if (m_modernControlCalls.recordAndCheckOverLimit(callerKey, RateLimitPerMinute)) {
                // One line per window. The assistant is told; the user is not,
                // so this is what explains an ignored command.
                if (m_modernControlCalls.takeSuppressionLogSlot(callerKey)) {
                    MCP_WARN_TAGGED("Server",
                                    QStringLiteral("Rate limit exceeded (%1/min) for %2 — "
                                                   "refusing control calls for the rest of this "
                                                   "minute")
                                        .arg(RateLimitPerMinute).arg(callerKey));
                }
                return makeErrorResult(-32000, QStringLiteral("Rate limit exceeded"));
            }
        }
    }

    // Resolved from the ARGUMENTS as above; an unresolvable verb is charged as
    // the strictest one.
    QString category = m_toolRegistry->categoryFor(toolName, arguments);
    if (session && (category == "control" || category == "settings")) {
        if (session->controlCallCount() >= RateLimitPerMinute) {
            // The assistant is told; the user is not.
            MCP_WARN_TAGGED("Server", QStringLiteral("Rate limit exceeded (%1/min) — refusing %2 "
                                                     "for session %3")
                                          .arg(RateLimitPerMinute).arg(toolName, session->id()));
            return makeErrorResult(-32000, QStringLiteral("Rate limit exceeded"));
        }
    }

    // Before execution, so failed calls also count.
    if (session && (category == "control" || category == "settings"))
        session->incrementControlCalls();

    // Retired in surface 1.9.0. Refused before either confirmation, or the user
    // would approve a start that then does not happen.
    if (toolName == QLatin1String("machine_start")) {
        for (const char* key : {"dose", "yield", "temperature", "grind", "rpm"}) {
            if (arguments.contains(QLatin1String(key))) {
                QJsonObject refused;
                refused["error"] = QStringLiteral("machine_start no longer takes '%1'. Set dose, yield or ratio, "
                                                  "temperature, grind and RPM with settings_set, then start.")
                                       .arg(QLatin1String(key));
                return buildToolCallResponse(refused, protocolVersion);
            }
        }
    }

    // Chat-based confirmation: tool returns needs_confirmation, AI re-calls with confirmed:true
    const QString confirmed = arguments.take("confirmed").toVariant().toString();
    if (needsChatConfirmation(toolName, arguments) && confirmed.toLower() != QLatin1String("true")) {
        QJsonObject confirmPayload;
        confirmPayload["needs_confirmation"] = true;
        confirmPayload["action"] = confirmationActionId(toolName, arguments);
        confirmPayload["description"] = confirmationDescription(toolName, arguments);
        confirmPayload["parameters"] = arguments;
        return buildToolCallResponse(confirmPayload, protocolVersion);
    }

    // In-app confirmation: hold HTTP response, show QML dialog on machine screen
    if (needsInAppConfirmation(toolName, arguments)) {
        abandonPendingConfirmation(QStringLiteral("superseded by a newer request"));

        PendingConfirmation pending;
        pending.socket = socket;
        pending.requestId = requestId;
        pending.confirmationId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        pending.sessionId = session ? session->id() : QString();
        pending.toolName = toolName;
        pending.arguments = arguments;
        pending.accessLevel = accessLevel;
        pending.protocolVersion = protocolVersion;
        // Wired here rather than relying on a reaper: the modern era has none.
        if (socket) {
            pending.socketGone = connect(socket, &QTcpSocket::disconnected, this, [this]() {
                abandonPendingConfirmation(QStringLiteral("its connection closed"));
            });
        }
        m_pendingConfirmation = pending;

        QString description = confirmationDescription(toolName, arguments);
        emit confirmationRequested(confirmationActionId(toolName, arguments),
                                   description, pending.confirmationId);

        QJsonObject deferred;
        deferred["_deferred"] = true;
        return deferred;
    }

    if (m_toolRegistry->isAsyncTool(toolName)) {
        QPointer<QTcpSocket> socketPtr(socket);
        QVariant reqId = requestId;
        QString sessId = session ? session->id() : QString();
        QString protoVer = protocolVersion;

        QString error;
        McpRegistryFailure failure = McpRegistryFailure::None;
        bool dispatched = m_toolRegistry->callAsyncTool(
            toolName, arguments, accessLevel, error,
            [this, socketPtr, reqId, sessId, protoVer](QJsonObject toolResult) {
                sendAsyncToolResponse(socketPtr, reqId, sessId, protoVer, toolResult);
            }, &failure);

        if (!dispatched)
            return registryErrorResult(error, failure);

        QJsonObject deferred;
        deferred["_deferred"] = true;
        return deferred;
    }

    QString error;
    McpRegistryFailure failure = McpRegistryFailure::None;
    QJsonObject toolResult = m_toolRegistry->callTool(toolName, arguments, accessLevel, error,
                                                      &failure);

    if (!error.isEmpty())
        return registryErrorResult(error, failure);

    return buildToolCallResponse(toolResult, protocolVersion);
}

QJsonObject McpServer::handleResourcesList(const QJsonObject& params,
                                           const QString& protocolVersion)
{
    Q_UNUSED(params)

    QJsonObject result;
    result["resources"] = m_resourceRegistry->listResources(protocolVersion);
    applyCacheHints(result, protocolVersion, CacheTtlListMs);
    return result;
}

QJsonObject McpServer::handleResourcesRead(const QJsonObject& params, McpSession* session,
                                            QTcpSocket* socket, const QVariant& requestId,
                                            const QString& protocolVersion)
{
    QString uri = params["uri"].toString();

    // A `resources/read` failure carries -32002 when the URI names nothing we
    // serve — the code the resources spec assigns to "Resource not found", with
    // the requested URI in `data` as its example shows.
    //
    // A resource reached through the wrong sync/async path is -32603, matching
    // registryErrorResult: our registration bug.
    //
    // 2026-07-28 makes -32602 a MUST for resource-not-found and keeps -32002 only
    // as a compatibility accept, so the code is era-dependent.
    const bool modernErrorCodes = isModernProtocolVersion(protocolVersion);
    const auto readErrorResult = [&uri, modernErrorCodes](const QString& message,
                                                          McpRegistryFailure failure) {
        if (failure != McpRegistryFailure::NotFound)
            return makeErrorResult(-32603, message);
        QJsonObject result = makeErrorResult(modernErrorCodes ? -32602 : -32002, message);
        QJsonObject errorObj = result["error"].toObject();
        errorObj["data"] = QJsonObject{{"uri", uri}};
        result["error"] = errorObj;
        return result;
    };

    // Carries only fields the MCP `ResourceContents` schema defines — `structuredContent` exists on
    // `CallToolResult` alone.
    const auto buildContents = [protocolVersion](const QString& resourceUri,
                                                 const QJsonObject& resourceData) {
        QJsonObject content;
        content["uri"] = resourceUri;
        content["mimeType"] = "application/json";
        content["text"] = QString::fromUtf8(QJsonDocument(resourceData).toJson(QJsonDocument::Compact));
        QJsonArray contents;
        contents.append(content);
        QJsonObject result;
        result["contents"] = contents;
        applyCacheHints(result, protocolVersion, CacheTtlReadMs);
        return result;
    };

    if (m_resourceRegistry->isAsyncResource(uri)) {
        QPointer<QTcpSocket> socketPtr(socket);
        QVariant reqId = requestId;
        QString sessId = session ? session->id() : QString();
        const QString protoVer = protocolVersion;

        QString error;
        McpRegistryFailure failure = McpRegistryFailure::None;
        bool dispatched = m_resourceRegistry->readAsyncResource(uri, error,
            [this, socketPtr, reqId, sessId, protoVer, uri, buildContents](QJsonObject resourceData) {
                if (!socketPtr || socketPtr->state() != QAbstractSocket::ConnectedState) {
                    MCP_WARN_TAGGED("Server", QStringLiteral("async resource response dropped "
                                                             "(socket disconnected)"));
                    return;
                }
                sendJsonRpcResponse(socketPtr, buildContents(uri, resourceData), reqId, sessId,
                                    protoVer);
            }, &failure);

        if (!dispatched)
            return readErrorResult(error, failure);

        QJsonObject deferred;
        deferred["_deferred"] = true;
        return deferred;
    }

    QString error;
    McpRegistryFailure failure = McpRegistryFailure::None;
    QJsonObject resourceData = m_resourceRegistry->readResource(uri, error, &failure);

    if (!error.isEmpty())
        return readErrorResult(error, failure);

    return buildContents(uri, resourceData);
}

QJsonObject McpServer::handleResourcesSubscribe(const QJsonObject& params, McpSession* session)
{
    QString uri = params["uri"].toString();
    if (uri.isEmpty())
        return makeErrorResult(-32602, QStringLiteral("Missing required parameter: uri"));

    session->subscribe(uri);
    MCP_LOG_TAGGED("Server", QStringLiteral("Session %1 subscribed to %2").arg(session->id(), uri));
    return QJsonObject(); // empty result per spec
}

QJsonObject McpServer::handleResourcesUnsubscribe(const QJsonObject& params, McpSession* session)
{
    QString uri = params["uri"].toString();
    if (uri.isEmpty())
        return makeErrorResult(-32602, QStringLiteral("Missing required parameter: uri"));

    session->unsubscribe(uri);
    MCP_LOG_TAGGED("Server", QStringLiteral("Session %1 unsubscribed from %2").arg(session->id(), uri));
    return QJsonObject(); // empty result per spec
}

// Keyed by SESSION ID, so "for session %3" names the run that accumulated.
void McpServer::flushStaleSessionLog(const QString& sessionId)
{
    const LogCollapse::Collapsed collapsed =
        m_staleSessionLog.flush(sessionId, QDateTime::currentMSecsSinceEpoch());
    if (collapsed.suppressed > 0) {
        MCP_INFO_TAGGED("Server",
                        QStringLiteral("stale-session recovery ran %1 more time(s) over %2 s "
                                       "for session %3, now closed")
                            .arg(collapsed.suppressed)
                            .arg(collapsed.spanMs / 1000)
                            .arg(sessionId));
    }
}

McpSession* McpServer::findOrCreateSession(const QString& sessionHeader)
{
    // Reuse prevents a session leak when mcp-remote reconnects and re-initializes.
    if (!sessionHeader.isEmpty()) {
        McpSession* existing = m_sessions.value(sessionHeader, nullptr);
        if (existing) {
            MCP_LOG_TAGGED("Server", QStringLiteral("Reusing existing session %1").arg(sessionHeader));
            existing->touch();
            return existing;
        }
    }

    // Orphans. Two transports leak slots and need different signals:
    //
    //   1. SSE clients (mcp-remote, etc.) — their SSE stream drops and they
    //      re-initialize without sending a session header. The old session
    //      stays around with no SSE socket. Detect via hadSseSocket() so we
    //      don't kill freshly-created sessions still in the window between
    //      POST initialize and GET /mcp.
    //
    //   2. Pure-HTTP clients (Claude Code's `type: "http"` transport) — they
    //      never establish an SSE stream, so hadSseSocket() is always false
    //      and the SSE rule above never fires. Each reconnect leaks a slot
    //      until the 30-min idle timeout, wedging the pool at MaxSessions.
    //      Use idle time as the signal: an HTTP MCP client that hasn't sent
    //      a request in OrphanIdleSeconds is presumed gone.
    QDateTime now = QDateTime::currentDateTimeUtc();
    // 5 min: well above any client keep-alive cadence and the longest expected
    // tool runtime, short enough to keep the pool from wedging at MaxSessions.
    constexpr int OrphanIdleSeconds = 300;
    QStringList orphaned;
    for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
        const auto* s = it.value();
        if (s->isStateful())  // holds a live SSE stream — not an orphan
            continue;
        // Never reap a session holding a confirmation open: a pure-POST connector
        // (claude.ai) can cross OrphanIdleSeconds while the user deliberates at the
        // machine, and reaping would drop the held HTTP response.
        if (m_pendingConfirmation.has_value() && m_pendingConfirmation->sessionId == it.key())
            continue;
        if (s->hadSseSocket()) {
            orphaned.append(it.key());
        } else if (s->lastActivity().secsTo(now) > OrphanIdleSeconds) {
            orphaned.append(it.key());
        }
    }
    for (const QString& id : orphaned) {
        MCP_LOG_TAGGED("Server", QStringLiteral("Removing orphaned session %1").arg(id));
        flushStaleSessionLog(id);
        delete m_sessions.take(id);
    }
    if (!orphaned.isEmpty())
        emit activeSessionCountChanged();

    // Absolute backstop on total retained sessions: `initialize` is not
    // rate-limited, so a tight loop would otherwise accumulate (request rate ×
    // OrphanIdleSeconds) sessions, risking OOM on the tablet. Evict the
    // least-recently-active *ephemeral* session, never a stateful or confirming
    // one. Eviction, not rejection, so churn cannot deny another client; an
    // in-flight async response captures socket + session id by value.
    while (static_cast<int>(m_sessions.size()) >= MaxTotalSessions) {
        McpSession* victim = nullptr;
        for (McpSession* s : std::as_const(m_sessions)) {
            if (s->isStateful())
                continue;
            if (m_pendingConfirmation.has_value() && m_pendingConfirmation->sessionId == s->id())
                continue;
            if (!victim || s->lastActivity() < victim->lastActivity())
                victim = s;
        }
        if (!victim)
            break;  // pool is all stateful / confirming — let the stateful cap decide
        MCP_WARN_TAGGED("Server", QStringLiteral("Session pool at MaxTotalSessions (%1) — evicting "
                                                 "least-recently-active ephemeral session %2")
                                      .arg(m_sessions.size()).arg(victim->id()));
        m_sessions.remove(victim->id());
        flushStaleSessionLog(victim->id());
        // Deliberately NOT recorded as terminated: the client is expected back
        // through auto-recovery. isStateful is a right-now test, so a LAN client
        // between `initialize` and its GET, or inside our 3 s `retry`, can be the
        // victim too.
        delete victim;
        emit activeSessionCountChanged();
    }

    // Cap only *stateful* (live-SSE) sessions, so ephemeral cloud connectors can
    // never trip "Too many sessions". MaxSseConnections (4) < MaxSessions (8), so
    // this ceiling is not reachable in normal operation.
    const int stateful = statefulSessionCount();
    if (stateful >= MaxSessions) {
        MCP_WARN_TAGGED("Server", QStringLiteral("Too many stateful sessions (%1 stateful, %2 total)")
                                      .arg(stateful).arg(m_sessions.size()));
        return nullptr;
    }

    auto* session = new McpSession(this);
    m_sessions[session->id()] = session;
    emit activeSessionCountChanged();
    MCP_LOG_TAGGED("Server", QStringLiteral("Created session %1").arg(session->id()));
    return session;
}

McpSession* McpServer::findSession(const QString& sessionId)
{
    return m_sessions.value(sessionId, nullptr);
}

int McpServer::statefulSessionCount() const
{
    int n = 0;
    for (const McpSession* s : std::as_const(m_sessions))
        if (s->isStateful())
            ++n;
    return n;
}

void McpServer::cleanupExpiredSessions()
{
    QDateTime now = QDateTime::currentDateTimeUtc();
    QStringList expired;

    for (auto it = m_sessions.constBegin(); it != m_sessions.constEnd(); ++it) {
        qint64 inactiveSecs = it.value()->lastActivity().secsTo(now);
        if (inactiveSecs > SessionTimeoutMinutes * 60)
            expired.append(it.key());
    }

    for (const QString& id : expired) {
        MCP_LOG_TAGGED("Server", QStringLiteral("Expiring session %1").arg(id));
        flushStaleSessionLog(id);
        // Answer it, rather than leaving the client holding an open request.
        if (m_pendingConfirmation.has_value() && m_pendingConfirmation->sessionId == id)
            abandonPendingConfirmation(QStringLiteral("its session expired"));
        delete m_sessions.take(id);
        // Deliberately NOT recorded as terminated, a knowing shortfall against
        // the spec's MUST: `mcp-remote` cannot re-initialize, so 404ing an
        // expired id would break it until restart. Unverified against live
        // clients; revisit with a live client matrix, not from first principles.
    }

    if (!expired.isEmpty())
        emit activeSessionCountChanged();
}

void McpServer::recordTerminatedSession(const QString& sessionId)
{
    if (sessionId.isEmpty())
        return;
    m_terminatedSessions.append(sessionId);
    while (m_terminatedSessions.size() > MaxTerminatedSessions)
        m_terminatedSessions.removeFirst();
}

// A failed TOOL result, not a JSON-RPC error: a JSON-RPC error carries no
// content[], so the model would never learn why its call died.
void McpServer::abandonPendingConfirmation(const QString& reason)
{
    if (!m_pendingConfirmation.has_value())
        return;
    const auto pending = m_pendingConfirmation.value();
    m_pendingConfirmation.reset();
    // Before anything else: the lambda calls back into this function, and a live
    // connection during the socket's own teardown would re-enter it.
    QObject::disconnect(pending.socketGone);

    MCP_WARN_TAGGED("Server", QStringLiteral("Pending confirmation for %1 abandoned — %2")
                                  .arg(pending.toolName, reason));

    // Tell the UI, or a Confirm tap on the orphaned dialog silently does nothing.
    emit confirmationCancelled(pending.confirmationId, reason);
    if (!pending.socket || pending.socket->state() != QAbstractSocket::ConnectedState)
        return;

    QJsonObject payload;
    payload["error"] = "Confirmation for " + pending.toolName + " was not completed — " + reason;
    sendJsonRpcResponse(pending.socket,
                        buildToolCallResponse(payload, pending.protocolVersion),
                        pending.requestId, pending.sessionId, pending.protocolVersion);
}

void McpServer::confirmationResolved(const QString& confirmationId, bool accepted, bool timedOut)
{
    if (!m_pendingConfirmation.has_value()) {
        // Names the handle so a stale tap is traceable to its abandonment.
        MCP_WARN_TAGGED("Server", QStringLiteral("confirmationResolved for %1 but nothing is "
                                                 "pending — it was already abandoned")
                                      .arg(confirmationId));
        return;
    }

    auto pending = m_pendingConfirmation.value();

    if (pending.confirmationId != confirmationId) {
        MCP_WARN_TAGGED("Server", QStringLiteral("confirmation handle mismatch, expected %1 got %2")
                                      .arg(pending.confirmationId, confirmationId));
        // Don't reset m_pendingConfirmation — a newer valid confirmation may be pending.
        // This can happen when a stale QML callback arrives after a superseded dialog.
        return;
    }

    m_pendingConfirmation.reset();
    QObject::disconnect(pending.socketGone);

    if (!pending.socket || pending.socket->state() != QAbstractSocket::ConnectedState) {
        MCP_WARN_TAGGED("Server", QStringLiteral("confirmation socket disconnected, dropping the %1 "
                                                 "response for %2")
                                      .arg(accepted ? QStringLiteral("confirmed")
                                                    : timedOut ? QStringLiteral("timed-out")
                                                               : QStringLiteral("denied"),
                                           pending.toolName));
        return;
    }

    if (!accepted) {
        const QString outcome = timedOut
            ? QStringLiteral("%1 was not confirmed on the machine before the dialog timed out, so it did not run")
                  .arg(pending.toolName)
            : QStringLiteral("User denied confirmation for %1").arg(pending.toolName);
        MCP_INFO_TAGGED("Server", outcome);
        QJsonObject deniedPayload;
        deniedPayload["error"] = outcome;

        // `isError` is set by buildToolCallResponse off the `error` key above.
        sendJsonRpcResponse(pending.socket,
                            buildToolCallResponse(deniedPayload, pending.protocolVersion),
                            pending.requestId, pending.sessionId, pending.protocolVersion);
        return;
    }

    MCP_INFO_TAGGED("Server", QStringLiteral("User confirmed %1").arg(pending.toolName));

    if (m_toolRegistry->isAsyncTool(pending.toolName)) {
        QPointer<QTcpSocket> socketPtr(pending.socket);
        QString error;
        McpRegistryFailure failure = McpRegistryFailure::None;
        bool dispatched = m_toolRegistry->callAsyncTool(
            pending.toolName, pending.arguments, pending.accessLevel, error,
            [this, socketPtr, reqId = pending.requestId, sessId = pending.sessionId,
             protoVer = pending.protocolVersion](QJsonObject toolResult) {
                sendAsyncToolResponse(socketPtr, reqId, sessId, protoVer, toolResult);
            }, &failure);
        if (!dispatched) {
            sendJsonRpcResponse(pending.socket, registryErrorResult(error, failure),
                                pending.requestId, pending.sessionId, pending.protocolVersion);
        }
        return;
    }

    QString error;
    McpRegistryFailure failure = McpRegistryFailure::None;
    QJsonObject toolResult = m_toolRegistry->callTool(
        pending.toolName, pending.arguments, pending.accessLevel, error, &failure);

    if (!error.isEmpty()) {
        sendJsonRpcResponse(pending.socket, registryErrorResult(error, failure),
                            pending.requestId, pending.sessionId, pending.protocolVersion);
        return;
    }

    sendJsonRpcResponse(pending.socket,
                        buildToolCallResponse(toolResult, pending.protocolVersion),
                        pending.requestId, pending.sessionId, pending.protocolVersion);
}

void McpServer::sendAsyncToolResponse(QPointer<QTcpSocket> socket, const QVariant& requestId,
                                       const QString& sessionId, const QString& protocolVersion,
                                       const QJsonObject& toolResult)
{
    if (!socket || socket->state() != QAbstractSocket::ConnectedState) {
        MCP_WARN_TAGGED("Server", QStringLiteral("async tool response dropped (socket disconnected)"));
        return;
    }

    sendJsonRpcResponse(socket, buildToolCallResponse(toolResult, protocolVersion),
                        requestId, sessionId, protocolVersion);
}

bool McpServer::needsInAppConfirmation(const QString& toolName, const QJsonObject&) const
{
    if (!m_settings) return false;
    int level = m_settings->mcp()->mcpConfirmationLevel();
    if (level == 0) return false;
    // Every operation machine_start can start, so the arguments (even a missing
    // `action`) do not enter into it.
    return toolName == QLatin1String("machine_start");
}

bool McpServer::needsChatConfirmation(const QString& toolName, const QJsonObject& arguments) const
{
    if (!m_settings) return false;
    int level = m_settings->mcp()->mcpConfirmationLevel();
    if (level == 0) return false;

    // All non-zero levels: confirm tools that cause IRREVERSIBLE data loss or
    // change PERSISTENT device/startup state. (Reversible/routine ops —
    // tare, timers, scan, connect, theme, backup, mqtt — are deliberately
    // NOT here: prompt fatigue would erode the safety net's value.) The MCP
    // server is network-exposed, so an ungated destructive tool is remotely
    // invocable with no operator prompt — that is the threat model here.
    //
    // Confirmation is enforced HERE (server-side); handlers must NEVER check
    // `confirmed` themselves — McpServer strips it before the handler runs.
    // A handler-side check is unreachable-true and was the bug shipped in PR Kulitorum/Decenza#1219.
    //
    // Tools that raise the on-machine dialog are not ALSO confirmed in chat: a
    // merged tool's own confirmation wording would otherwise prompt twice.
    if (needsInAppConfirmation(toolName, arguments))
        return false;

    // Level 2 (All Control): also machine control that starts no operation.
    if (level >= 2
        && (toolName == "machine_wake" || toolName == "machine_sleep" || toolName == "machine_stop"
            || toolName == "machine_skip_frame" || toolName == "cup_warmer"))
        return true;

    // A merged tool answers per verb; an unresolvable `action` fails closed.
    if (m_toolRegistry->confirmationFor(toolName, arguments).required)
        return true;
    if (!m_toolRegistry->actionNames(toolName).isEmpty())
        return false;  // merged tool, and this verb declared no confirmation

    if (toolName == "profiles_set_active" || toolName == "profiles_edit_params" ||
        toolName == "profiles_save" || toolName == "profiles_delete" ||
        toolName == "profiles_create" || toolName == "shots_delete" ||
        toolName == "settings_set" ||
        toolName == "devices_set_scale_priority_mode" ||
        toolName == "devices_reset_scale_priority" ||
        // Forget-the-scale (same class as the PR Kulitorum/Decenza#1219 bug above).
        toolName == "devices_disconnect_scale")
        return true;

    return false;
}

QString McpServer::confirmationActionId(const QString& toolName,
                                        const QJsonObject& arguments) const
{
    const McpConfirmationRequirement req = m_toolRegistry->confirmationFor(toolName, arguments);
    return req.actionId.isEmpty() ? toolName : req.actionId;
}

QString McpServer::confirmationDescription(const QString& toolName,
                                           const QJsonObject& arguments) const
{
    // A merged tool carries its wording per verb, at the registration site, so the
    // dialog says "Delete a steam pitcher" rather than naming the whole family.
    const McpConfirmationRequirement req = m_toolRegistry->confirmationFor(toolName, arguments);
    if (!req.description.isEmpty()) return req.description;

    static const QHash<QString, QString> descriptions = {
        {"machine_wake", "Wake the machine from sleep"},
        {"machine_sleep", "Put the machine to sleep"},
        {"machine_stop", "Stop the current operation"},
        {"machine_skip_frame", "Skip to next profile frame"},
        {"cup_warmer", "Change the cup warmer"},
        {"profiles_set_active", "Activate a different profile"},
        {"profiles_edit_params", "Edit profile parameters"},
        {"profiles_save", "Save profile to disk"},
        {"profiles_delete", "Delete a profile"},
        {"profiles_create", "Create a new profile"},
        {"shots_delete", "Delete a shot permanently"},
        {"settings_set", "Change machine settings"},
        {"devices_set_scale_priority_mode",
         "Change the scale connection-priority backoff policy (enforce/observe)"},
        {"devices_reset_scale_priority",
         "Clear the scale connection-priority backoff latch"},
        {"devices_disconnect_scale",
         "Disconnect and forget the saved scale (must be re-paired)"},
    };
    return descriptions.value(toolName, toolName);
}

void McpServer::sendJsonRpcResponse(QTcpSocket* socket, const QJsonObject& result,
                                     const QVariant& id, const QString& sessionId,
                                     const QString& protocolVersion)
{
    QJsonObject response;
    response["jsonrpc"] = "2.0";
    response["id"] = QJsonValue::fromVariant(id);

    // A top-level `error` means a JSON-RPC error response. Two kinds of caller
    // hand back a raw {error: {code, message}} and land here:
    //   - plain methods — handleJsonRpc's unknown-method fallback, and the
    //     resources/read|subscribe|unsubscribe handlers;
    //   - tools/call faults that happen BEFORE dispatch — rate limit, async
    //     dispatch failure, tool-registry error (both in handleToolsCall and in
    //     confirmationResolved's confirmed-tool continuation).
    // The second group is what MCP means by "errors in _finding_ the tool … or
    // any other exceptional conditions" (schema 2025-11-25, CallToolResult.isError):
    // no tool ran, so there is no tool result to carry a failure.
    //
    // A WRAPPED tool payload's `error` is one level down, inside
    // `structuredContent`. Do not unwrap it here: a tool that ran and failed must
    // stay a `result` with `isError: true`, or content[] and the error text the
    // model needs to self-correct are lost.
    if (result.contains("error")) {
        response["error"] = result["error"];
    } else {
        // Modern framing, applied HERE because every response passes through,
        // including the deferred ones handleModernRequest never sees.
    QJsonObject framed = result;
    if (isModernProtocolVersion(protocolVersion) && !framed.contains(QLatin1String("error"))) {
        framed["resultType"] = QStringLiteral("complete");
        QJsonObject fmeta = framed.value(QLatin1String("_meta")).toObject();
        fmeta[QLatin1String(kMetaServerInfo)] =
            QJsonObject{{"name", "Decenza MCP Server"},
                        {"version", QString::fromLatin1(McpSurfaceVersion)},
                        {"appVersion", QStringLiteral(VERSION_STRING)}};
        framed[QLatin1String("_meta")] = fmeta;
    }
    response["result"] = framed;
    }

    QByteArray body = QJsonDocument(response).toJson(QJsonDocument::Compact);
    sendHttpResponse(socket, 200, body, "application/json", sessionId, {}, protocolVersion);
}

void McpServer::sendJsonRpcError(QTcpSocket* socket, int code, const QString& message,
                                  const QVariant& id, const QString& sessionId)
{
    const QByteArray body =
        QJsonDocument(makeJsonRpcError(code, message, id)).toJson(QJsonDocument::Compact);
    sendHttpResponse(socket, 200, body, "application/json", sessionId);
}

static const char* httpStatusText(int code)
{
    switch (code) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 204: return "No Content";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 429: return "Too Many Requests";
    default:  return "Unknown";
    }
}

void McpServer::sendHttpResponse(QTcpSocket* socket, int statusCode,
                                  const QByteArray& body, const QString& contentType,
                                  const QString& sessionId,
                                  const QList<QPair<QByteArray, QByteArray>>& extraHeaders,
                                  const QString& protocolVersion)
{
    // Every response leaves through here, so a drop must not be silent.
    if (!socket || socket->state() != QAbstractSocket::ConnectedState) {
        MCP_WARN_TAGGED("Server", QStringLiteral("response dropped, socket not connected "
                                                 "(status %1, %2 bytes)")
                                      .arg(statusCode).arg(body.size()));
        return;
    }

    QByteArray response;
    response.append("HTTP/1.1 ");
    response.append(QByteArray::number(statusCode));
    response.append(" ");
    response.append(httpStatusText(statusCode));
    response.append("\r\n");

    // RFC 7231: 204 must NOT include Content-Type or Content-Length
    if (statusCode != 204) {
        response.append("Content-Type: " + contentType.toUtf8() + "\r\n");
        response.append("Content-Length: " + QByteArray::number(body.size()) + "\r\n");
    }

    // Send both session header names for maximum client compatibility
    if (!sessionId.isEmpty()) {
        response.append("Mcp-Session-Id: " + sessionId.toUtf8() + "\r\n");
        response.append("Mcp-Session: " + sessionId.toUtf8() + "\r\n");
        // The version this response was FRAMED under, not necessarily the
        // session's (see the header comment).
        QString reported = protocolVersion;
        if (reported.isEmpty()) {
            if (auto* s = m_sessions.value(sessionId, nullptr))
                reported = s->protocolVersion();
        }
        if (!reported.isEmpty())
            response.append("MCP-Protocol-Version: " + reported.toUtf8() + "\r\n");
    }

    // Echo the validated request Origin back if one was supplied; otherwise
    // fall back to `*` for non-browser clients (mcp-remote, curl, MCP Inspector
    // CLI). Echo-back lets browsers send credentials with `Allow-Credentials`.
    const QString reqOrigin = socket ? socket->property("mcpOrigin").toString() : QString();
    if (!reqOrigin.isEmpty()) {
        response.append("Access-Control-Allow-Origin: " + reqOrigin.toUtf8() + "\r\n");
        response.append("Access-Control-Allow-Credentials: true\r\n");
        response.append("Vary: Origin\r\n");
    } else {
        response.append("Access-Control-Allow-Origin: *\r\n");
    }
    response.append("Access-Control-Expose-Headers: Mcp-Session-Id, Mcp-Session, MCP-Protocol-Version\r\n");

    for (const auto& header : extraHeaders)
        response.append(header.first + ": " + header.second + "\r\n");

    response.append("\r\n");
    if (statusCode != 204)
        response.append(body);

    // QIODevice::write is not [[nodiscard]]. A short write ships a truncated body
    // the client reports as a parse error.
    const qint64 written = socket->write(response);
    if (written != response.size()) {
        MCP_WARN_TAGGED("Server", QStringLiteral("short write: %1 of %2 bytes (status %3)")
                                      .arg(written).arg(response.size()).arg(statusCode));
    }
    socket->flush();
}
