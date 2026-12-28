#pragma once

#include <QObject>
#include <QTcpSocket>
#include <QHash>
#include <QJsonObject>
#include <QJsonArray>
#include <QTimer>
#include <QPair>
#include <QPointer>
#include <QList>
#include <QSet>
#include <optional>

#include "core/logcollapse.h"
#include "mcpratewindow.h"

class McpSession;
class McpToolRegistry;
class McpResourceRegistry;
class DE1Device;
class MachineState;
class MainController;
class ProfileManager;
class ShotHistoryStorage;
class BLEManager;
class Settings;
class MemoryMonitor;
class AccessibilityManager;
class ScreensaverVideoManager;
class TranslationManager;
class BatteryManager;
class CupWarmer;
class VisualizerUploader;
struct McpServices;

struct PendingConfirmation {
    QPointer<QTcpSocket> socket;
    QVariant requestId;

    // Era-independent. Handed to the machine's dialog and returned through
    // confirmationResolved().
    QString confirmationId;

    // Which LEGACY session owns this, empty for a modern (stateless) caller. It
    // supplies the response's `Mcp-Session-Id` and lets the session reapers
    // abandon a confirmation whose session died.
    QString sessionId;

    // Fires when the requesting connection drops: the ONLY backstop the modern
    // era has, since no idle reaper will ever come for a sessionless caller.
    QMetaObject::Connection socketGone;
    QString toolName;
    QJsonObject arguments;
    int accessLevel;
    // Captured at request time. Defaults to the LOWEST supported revision so a
    // missed assignment under-reports rather than emitting fields the client's
    // revision does not define.
    QString protocolVersion = QStringLiteral("2025-06-18");
};

// `serverInfo.version`. BUMP IT WHENEVER THE TOOL SURFACE CHANGES: a tool added,
// removed or renamed, an action added, an argument that changes meaning, or a
// response shape. It is not the app version (2.0.2 shipped a 97-tool and a 66-tool
// server). `serverInfo.appVersion` carries the app version and `buildNumber` the
// build, which differ: v2.0.4 shipped as 3552, 3553 and 3554.
//
// Clients refresh the tool list only on reconnect (no `tools.listChanged`), so a bump
// does not invalidate a cache; it makes a stale session visible by its old version.
// scripts/check_mcp_tool_budget.py fails the PR if the registered tools moved without
// this string. It hashes registrations, so a response-shape change is on the author.
inline constexpr const char* McpSurfaceVersion = "1.35.0";
// Fingerprint of the tool surface this version was recorded against. Update it in
// the same edit as the version; the check prints the value to paste.
inline constexpr const char* McpSurfaceFingerprint = "9fdab4951d32";

class McpServer : public QObject {
    Q_OBJECT
    Q_PROPERTY(int activeSessionCount READ activeSessionCount NOTIFY activeSessionCountChanged)

public:
    explicit McpServer(QObject* parent = nullptr);
    ~McpServer();

    // Dependency injection
    void setDE1Device(DE1Device* device) { m_device = device; }
    void setMachineState(MachineState* state) { m_machineState = state; }
    void setMainController(MainController* controller) { m_mainController = controller; }
    void setProfileManager(ProfileManager* mgr) { m_profileManager = mgr; }
    void setShotHistoryStorage(ShotHistoryStorage* storage) { m_shotHistory = storage; }
    void setBLEManager(BLEManager* ble) { m_bleManager = ble; }
    void setSettings(Settings* settings) { m_settings = settings; }
    void setMemoryMonitor(MemoryMonitor* monitor) { m_memoryMonitor = monitor; }
    void setAccessibilityManager(AccessibilityManager* mgr) { m_accessibilityManager = mgr; }
    void setScreensaverVideoManager(ScreensaverVideoManager* mgr) { m_screensaverManager = mgr; }
    void setTranslationManager(TranslationManager* mgr) { m_translationManager = mgr; }
    void setBatteryManager(BatteryManager* mgr) { m_batteryManager = mgr; }
    void setCupWarmer(CupWarmer* warmer) { m_cupWarmer = warmer; }

    // Called by ShotServer for /mcp routes, and by RemoteAccess for the
    // tokenized remote connector route. `remote` is informational only — the same
    // access-level and confirmation gates apply either way.
    //
    // `callerLabel` names the caller in logs and rate-limiter keys. The connector
    // supplies it because behind an embedded tunnel EVERY remote client arrives as
    // 127.0.0.1. Empty for a direct LAN client, whose peer address is the answer.
    void handleHttpRequest(QTcpSocket* socket, const QString& method,
                           const QString& path, const QByteArray& headers,
                           const QByteArray& body, bool remote = false,
                           const QString& callerLabel = QString());

    // Called by ShotServer to keep SSE-aware code paths in sync with raw HTTP
    // socket handling. ShotServer owns the QTcpSocket; McpServer just tracks
    // which of those sockets are upgraded to SSE.
    bool isSseClient(QTcpSocket* socket) const;
    void probeSseKeepalives();

    int activeSessionCount() const { return static_cast<int>(m_sessions.size()); }

    // Legacy notifies over its GET stream, modern over `subscriptions/listen`.
    void notifyResourceChanged(const QString& resourceUri);

    // Call after dependencies are set.
    void registerAllTools(const McpServices& services);
    void registerAllResources();
    void connectSseNotifications();

    McpToolRegistry* toolRegistry() const { return m_toolRegistry; }

    // Control/settings calls allowed per session per minute. Public for the test
    // that a read verb does NOT spend this budget and a write verb does.
    static constexpr int RateLimitPerMinute = 60;

    // Every protocol version this server can SERVE, newest legacy first.
    //
    // Not the same as "negotiable": `initialize` picks only among the legacy
    // entries (see handleInitialize), because the modern era has no handshake
    // and a client reaching that code cannot be speaking one. The modern entry
    // is reachable only through a modern request's own `_meta`.
    static const QStringList& supportedProtocolVersions();

    // Modern = handshake-less, per-request `_meta`.
    static bool isModernProtocolVersion(const QString& version);

    // Newest first. What a modern request may name and `server/discover` advertises.
    static const QStringList& modernProtocolVersions();

    // Newest first. What `initialize` may negotiate and a legacy request's
    // `MCP-Protocol-Version` header may name.
    static const QStringList& legacyProtocolVersions();

signals:
    void activeSessionCountChanged();
    // `confirmationId` is an opaque handle the UI echoes back, NOT a session id.
    void confirmationRequested(const QString& toolName, const QString& toolDescription,
                               const QString& confirmationId);

    // A pending confirmation was abandoned server-side — its connection closed,
    // its session ended, or a newer request superseded it. The UI MUST close the
    // dialog on this, because the answer can no longer go anywhere.
    void confirmationCancelled(const QString& confirmationId, const QString& reason);

public slots:
    // timedOut: the on-machine dialog closed unanswered, reported apart from a Deny tap.
    void confirmationResolved(const QString& confirmationId, bool accepted, bool timedOut = false);

private:
#ifdef DECENZA_TESTING
    friend class tst_McpServerProtocol;
#endif
    // The discriminator is `_meta["io.modelcontextprotocol/protocolVersion"]`,
    // which `RequestMetaObject` makes REQUIRED on every modern request and which
    // no legacy revision defines — so its presence is decisive on its own.
    //
    // NOT the `Mcp-Method` / `Mcp-Name` headers: a proxy may strip them. NOT
    // `MCP-Protocol-Version` either: legacy has sent that since 2025-06-18.
    static bool isModernRequest(const QJsonObject& request, bool hasLegacySession);

    // The modern era's whole envelope: version resolution, no session, and the
    // response framing. Dispatch below this is SHARED with legacy — if a fix has
    // to be made twice, the fork is in the wrong place.
    void handleModernRequest(QTcpSocket* socket, const QJsonObject& request,
                             const QString& protocolHeader, const QString& callerLabel);

    // JSON-RPC dispatch. `protocolVersion` is the version THIS message is
    // answered under, resolved once by resolveSessionForMessage — handlers must
    // use it rather than reading it back off the session, which can differ.
    QJsonObject handleJsonRpc(const QJsonObject& request, McpSession* session,
                              QTcpSocket* socket, const QVariant& requestId,
                              const QString& protocolVersion, const QString& callerLabel);
    QJsonObject handleInitialize(const QJsonObject& params, McpSession* session);
    // `server/discover` — a server MUST implement it, a client MAY call it.
    QJsonObject handleServerDiscover(const QString& protocolVersion);
    QJsonObject handleToolsList(const QJsonObject& params, const QString& protocolVersion);
    QJsonObject handleToolsCall(const QJsonObject& params, McpSession* session,
                                QTcpSocket* socket, const QVariant& requestId,
                                const QString& protocolVersion, const QString& callerLabel);
    QJsonObject handleResourcesList(const QJsonObject& params, const QString& protocolVersion);
    QJsonObject handleResourcesRead(const QJsonObject& params, McpSession* session,
                                    QTcpSocket* socket, const QVariant& requestId,
                                    const QString& protocolVersion);
    QJsonObject handleResourcesSubscribe(const QJsonObject& params, McpSession* session);
    QJsonObject handleResourcesUnsubscribe(const QJsonObject& params, McpSession* session);

    // Writes NOTHING to the socket, so the caller decides whether the outcome
    // becomes an HTTP status or a JSON-RPC error body.
    struct SessionResolution {
        McpSession* session = nullptr;
        int httpStatus = 0;        // non-zero → answer at the HTTP level, no JSON-RPC body
        QByteArray httpBody;
        int rpcErrorCode = 0;      // non-zero → this message gets a JSON-RPC error
        QString rpcErrorMessage;
        // The `MCP-Protocol-Version` header when it names a supported version,
        // else empty (the common case). NOT the version to answer under on its
        // own: combine it with the session through effectiveProtocolVersion().
        QString headerProtocolVersion;
    };

    // The header wins when it names something we support; otherwise the
    // session's negotiated version.
    //
    // A live read of the session, not a value captured at resolve time, because
    // `initialize` writes the negotiated version during dispatch. An empty
    // version reads as older than everything to every
    // `protocolVersion >= "2025-06-18"` gate in the registries.
    static QString effectiveProtocolVersion(const McpSession* session,
                                            const QString& headerProtocolVersion);
    SessionResolution resolveSessionForMessage(const QJsonObject& request,
                                               const QString& sessionHeader,
                                               const QString& protocolHeader);

    bool isTerminatedSession(const QString& sessionId) const;

    // Session management
    McpSession* findOrCreateSession(const QString& sessionHeader);
    McpSession* findSession(const QString& sessionId);
    void cleanupExpiredSessions();
    // Later requests carrying it get 404 rather than the auto-recovery path.
    void recordTerminatedSession(const QString& sessionId);
    // Only stateful (live-SSE) sessions occupy a durable slot, so the MaxSessions
    // cap is measured against this, not m_sessions.size(), to keep ephemeral per-request clients (cloud connectors) from exhausting
    // the pool. See McpSession::isStateful().
    int statefulSessionCount() const;

    // Confirmation helpers
    // Also answers the client still holding the open request.
    void abandonPendingConfirmation(const QString& reason);
    // These take the call's arguments because only they say which verb of a
    // merged tool is asked for; an unmerged tool is decided by name.
    bool needsInAppConfirmation(const QString& toolName, const QJsonObject& arguments) const;
    bool needsChatConfirmation(const QString& toolName, const QJsonObject& arguments) const;
    QString confirmationDescription(const QString& toolName, const QJsonObject& arguments) const;
    // "steam_pitcher.delete" for a merged tool, the bare name otherwise — what the
    // confirmation payload and the in-app dialog report as the pending action.
    QString confirmationActionId(const QString& toolName, const QJsonObject& arguments) const;

    // Response helpers
    // `protocolVersion` decides the ERA this response is framed for. Required,
    // not defaulted: a caller that forgot it shipped a modern result framed as
    // legacy.
    void sendJsonRpcResponse(QTcpSocket* socket, const QJsonObject& result,
                             const QVariant& id, const QString& sessionId,
                             const QString& protocolVersion);
    void sendJsonRpcError(QTcpSocket* socket, int code, const QString& message,
                          const QVariant& id, const QString& sessionId = QString());
    // `protocolVersion`, when given, is the version this response was actually
    // FRAMED under, and is what the `MCP-Protocol-Version` response header
    // reports. Empty falls back to the session's negotiated version.
    //
    // The two differ when a supported header is honoured for one request;
    // reporting the session's would announce fields the body withheld.
    void sendHttpResponse(QTcpSocket* socket, int statusCode,
                          const QByteArray& body, const QString& contentType,
                          const QString& sessionId = QString(),
                          const QList<QPair<QByteArray, QByteArray>>& extraHeaders = {},
                          const QString& protocolVersion = QString());

    // Tool result construction. Always emits a `content[]` text block, plus
    // `structuredContent` and `resource_link` blocks (2025-06-18, the lowest
    // revision served). A `_resourceLinks` array is stripped from
    // `structuredContent` and emitted as `resource_link` blocks.
    QJsonObject buildToolCallResponse(const QJsonObject& toolResult,
                                       const QString& protocolVersion) const;

    // Origin allowlist. Empty Origin header is always accepted; loopback and
    // the host's own LAN IPs (computed from QNetworkInterface at construction)
    // are the only browser origins that match.
    bool isOriginAllowed(const QString& origin) const;

    // Dependencies
    DE1Device* m_device = nullptr;
    MachineState* m_machineState = nullptr;
    MainController* m_mainController = nullptr;
    ProfileManager* m_profileManager = nullptr;
    ShotHistoryStorage* m_shotHistory = nullptr;
    BLEManager* m_bleManager = nullptr;
    Settings* m_settings = nullptr;
    MemoryMonitor* m_memoryMonitor = nullptr;
    AccessibilityManager* m_accessibilityManager = nullptr;
    ScreensaverVideoManager* m_screensaverManager = nullptr;
    TranslationManager* m_translationManager = nullptr;
    BatteryManager* m_batteryManager = nullptr;
    CupWarmer* m_cupWarmer = nullptr;

    // Registries
    McpToolRegistry* m_toolRegistry;
    McpResourceRegistry* m_resourceRegistry;

    // Sessions
    QHash<QString, McpSession*> m_sessions;

    void flushStaleSessionLog(const QString& sessionId);

    // "Stale session header, reusing sole session <id>", collapsed. A client that
    // cannot re-initialize (mcp-remote, anything behind the tunnel) sends a stale
    // header on EVERY request: 30 identical lines in one submitted log. Keyed by
    // SESSION ID.
    //
    // EPISODIC, so every path that destroys a session must flush it via
    // flushStaleSessionLog(): the DELETE termination in handleHttpRequest(),
    // the MaxTotalSessions eviction and the orphan reaper in
    // findOrCreateSession(), and cleanupExpiredSessions().
    LogCollapse m_staleSessionLog{LogCollapse::kChangesOnly};
    QTimer* m_cleanupTimer;

    // Session IDs this server ended on an explicit DELETE. A later request
    // carrying one gets HTTP 404, which is what tells a client to re-initialize
    // (MUST, 2025-03-26 onward). Oldest first.
    //
    // DELETE ONLY, deliberately: the idle-expiry reaper, the orphan reaper and
    // MaxTotalSessions eviction target clients expected to come back, which the
    // auto-recovery path serves. See cleanupExpiredSessions.
    //
    // Bounded. An evicted ID becomes merely unrecognized and falls back to
    // auto-recovery — more permissive than the spec, not a new failure mode.
    QList<QString> m_terminatedSessions;
    // Clients ("name version") whose initialize this run has logged at INFO. Bounded
    // because the name is client-supplied.
    QSet<QString> m_initializedClients;
    static constexpr int MaxRememberedClients = 64;

    // Monotonic SSE event ID (a 2025-11-25 MAY), one counter per process, so
    // unique within every session. It does NOT satisfy the 2025-11-25 SHOULD
    // that IDs encode their originating stream; that only matters once
    // Last-Event-ID replay exists.
    quint64 m_sseEventId = 0;

    // Rate limiting
    QTimer* m_rateLimitTimer;

    // Modern-era rate limiting, keyed on the caller's peer address: a stateless
    // request has no session for McpSession::controlCallCount() to count.
    // Not the remote-access token: there is one for the whole app, so keying on
    // it would make a single global limiter for the entire remote route.
    McpRateWindow m_modernControlCalls;

    // SSE clients. QPointer because ShotServer may destroy the socket before we
    // see disconnected — the macOS QCFSocketNotifier shutdown crash was a
    // use-after-free of a raw socket pointer here. QList because QPointer has no
    // qHash overload; bounded by MaxSseConnections (4).
    QList<QPointer<QTcpSocket>> m_sseClients;

    // A modern client's `subscriptions/listen` stream.
    //
    // A POST that answers `text/event-stream` and never completes (2026-07-28
    // removed the GET endpoint, not SSE). The server MUST NOT send a
    // notification type the client did not opt into.
    struct ModernSubscription {
        QPointer<QTcpSocket> socket;
        QVariant requestId;              // becomes `io.modelcontextprotocol/subscriptionId`
        QSet<QString> resourceUris;      // empty = opted in to no resource updates
        bool resourcesListChanged = false;
        bool toolsListChanged = false;
        bool promptsListChanged = false;
    };
    QList<ModernSubscription> m_modernSubscriptions;

    // Returns a `_deferred` marker: the response to a listen request
    // is sent only when the server tears the stream down, so the envelope must
    // not answer it now.
    QJsonObject handleSubscriptionsListen(const QJsonObject& params, QTcpSocket* socket,
                                          const QVariant& requestId);
    void broadcastToModernSubscriptions(const QString& resourceUri);

    // Lowercase scheme://host[:port], no trailing slash; `:*` matches any port.
    QSet<QString> m_allowedOrigins;

    // In-app confirmation (the machine_start tool)
    std::optional<PendingConfirmation> m_pendingConfirmation;

    // protocolVersion is the one captured at dispatch time.
    void sendAsyncToolResponse(QPointer<QTcpSocket> socket, const QVariant& requestId,
                               const QString& sessionId, const QString& protocolVersion,
                               const QJsonObject& toolResult);

    // Limits
    static constexpr int MaxSessions = 8;         // ceiling on *stateful* (live-SSE) sessions
    // Backstop on *total* retained sessions (stateful + ephemeral), against a
    // client that POSTs `initialize` in a tight loop (not rate-limited). Far
    // above legitimate churn.
    static constexpr int MaxTotalSessions = 128;
    static constexpr int MaxSseConnections = 4;
    // Ceiling on remembered terminated session IDs: two full session pools.
    // At 36-char UUIDs that is roughly 26 KB including the QString and QList
    // overhead.
    static constexpr int MaxTerminatedSessions = 256;
    static constexpr int SessionTimeoutMinutes = 30;  // idle-session cleanup; runs every 60s on m_cleanupTimer

};
