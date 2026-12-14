#pragma once

#include <QObject>
#include <QHash>
#include <QAbstractSocket>

#include "../mcp/mcpratewindow.h"
#include "../mcp/mcptunnel_tsnet.h"
#include "remotewebhost.h"
#include <QSet>
#include <QByteArray>
#include <QDateTime>
#include <QPointer>

class QTcpServer;
class QTcpSocket;
class QTimer;
class McpServer;
class SettingsMcp;
class SettingsNetwork;
class QNetworkAccessManager;
class QNetworkReply;

// Coordinator for public-internet reachability, shared by two routes:
//  - the remote MCP connector, `POST/GET/DELETE /mcp/<token>`, forwarded
//    in-process to McpServer with the session flagged remote;
//  - Remote Web Access, `GET /web/<token>`, which admits a browser with a
//    host-only cookie and hands its connections to the RemoteWebHost.
// Each has its own capability token and switch. One dedicated TCP listener and
// one embedded Tailscale node serve both; nothing else of ShotServer is
// reachable through it. A request that fails the token check gets a bare 404
// in Mode C and NO reply at all behind an embedded tunnel (see routeRequest);
// a token holder gets the bare 404 for anything unserved.
//
// Rotation is the revocation story for each route: it closes that route's live
// connections so the old URL dies immediately.
class RemoteAccess : public QObject {
    Q_OBJECT
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    // "off"|"starting"|"publishing"|"active"|"reconnecting"|"error", so QML needs no C++ enum.
    Q_PROPERTY(QString statusString READ statusString NOTIFY statusChanged)
    Q_PROPERTY(QString statusDetail READ statusDetail NOTIFY statusChanged)
    Q_PROPERTY(QString connectorUrl READ connectorUrl NOTIFY connectorUrlChanged)
    // The Remote Web Access safe URL, https://<node>.<tailnet>.ts.net/web/<token>;
    // empty until the Funnel answers.
    Q_PROPERTY(QString webUrl READ webUrl NOTIFY webUrlChanged)
    Q_PROPERTY(int listenPort READ listenPort NOTIFY statusChanged)
    // Tailscale (Mode A) interactive login URL — non-empty only while the
    // embedded node is waiting for the user to authorize it. Surface as QR/link.
    Q_PROPERTY(QString loginUrl READ loginUrl NOTIFY loginUrlChanged)
    // Whether embedded-tunnel modes (Mode A) are compiled into this build.
    Q_PROPERTY(bool tunnelAvailable READ tunnelAvailable CONSTANT)
    // Mode A: something the one-time Funnel setup covers is missing (sign-in,
    // Funnel grant, HTTPS certificates). False once Tailscale grants Funnel.
    Q_PROPERTY(bool tailscaleSetupNeeded READ tailscaleSetupNeeded NOTIFY tailscaleSetupNeededChanged)

public:
    enum Status {
        Off,
        Starting,
        Publishing,    // Mode A: Funnel granted, public URL not answering yet
        Active,        // listener up and serving the tokenized route
        Reconnecting,  // listener dropped; retrying
        Error          // could not start (port in use, unsupported mode)
    };
    Q_ENUM(Status)

    explicit RemoteAccess(QObject* parent = nullptr);
    ~RemoteAccess() override;

    // Non-owning dependencies.
    void setMcpServer(McpServer* server) { m_mcpServer = server; }
    void setSettings(SettingsMcp* settings);
    void setNetworkSettings(SettingsNetwork* settings);
    void setWebHost(RemoteWebHost* host) { m_webHost = host; }

    Status status() const { return m_status; }
    QString statusString() const;
    QString statusDetail() const { return m_statusDetail; }
    // Full connector URL to paste into claude.ai (Mode C: <base>/mcp/<token>).
    // Empty when the URL cannot be composed (disabled, no/invalid base URL, or
    // a mode whose tunnel URL is not yet known).
    QString connectorUrl() const;
    QString webUrl() const;
    int listenPort() const;
    QString loginUrl() const;
    static bool tunnelAvailable();
    bool tailscaleSetupNeeded() const { return m_tailscaleSetupNeeded; }
    // Moves only when one of the three URLs actually changes (the *UrlChanged
    // signals also fire on unchanged re-evaluations). Carries no access material,
    // so a settings card can publish it to tell its viewers to re-fetch a URL.
    int urlRevision() const { return m_urlRevision; }

    // Safe to call repeatedly.
    Q_INVOKABLE void refresh();

    // Rotate the capability token and immediately drop every live remote
    // connection so the previous URL stops working at once.
    Q_INVOKABLE void rotateToken();
    // Same for the Remote Web Access token: also ends every web session it
    // admitted. The MCP token and its sessions are untouched.
    Q_INVOKABLE void rotateWebToken();

    // Sign out of Tailscale (Mode A): wipe the tsnet state dir, then refresh() so a still-enabled
    // node comes back with a fresh login. Recovers a nodekey from a different/deleted tailnet,
    // where login loops on "device already exists" / 403. Path-based, so it works with no live
    // node. True if the dir is gone afterwards (including already absent).
    Q_INVOKABLE bool forgetTailscale();

signals:
    void statusChanged();
    void connectorUrlChanged();
    void webUrlChanged();
    void loginUrlChanged();
    void tailscaleSetupNeededChanged();
    void urlRevisionChanged();

private slots:
    void onNewConnection();
    void onReadyRead();
    void onSocketDisconnected();
    void onReaperTick();
    void noteUrlChange();
    void onTunnelStateChanged();
    void onAcceptError(QAbstractSocket::SocketError error);

private:
    // Which routes are switched on. The node runs while either needs it.
    // On and Enable Network on, whatever the mode; Wanted adds a mode this build serves.
    bool mcpRouteRequested() const;
    bool mcpRouteWanted() const;
    bool webRouteWanted() const;
    bool tunnelWanted() const;
    // The listener needs a LAN bind only for a Custom-URL MCP connector.
    bool lanBindWanted() const;
    // A connection the web route may serve: the route is on and the peer is the
    // tunnel's loopback proxy, never a LAN client of a Custom-URL listener.
    bool webPeer(const QTcpSocket* socket) const;
    // A peer that may be the public Funnel: refused in silence, logged as public.
    bool viaFunnel(const QTcpSocket* socket) const;
    // An admitted browser's next request, still unread in the socket, goes to
    // the RemoteWebHost whole. True when the socket was handed over.
    bool tryHandOffWebConnection(QTcpSocket* socket);
    void routeWebEntry(QTcpSocket* socket, const QString& method, const QByteArray& headerBlock);
    void endWebSessions();
    void endRoutesTurnedOff();

    // bindLoopbackOnly: embedded tunnels (Mode A) proxy from 127.0.0.1, so the
    // listener binds loopback; Mode C needs a LAN-routable bind for an off-box
    // proxy. On a bind failure it sets status Error (callers check m_status).
    void startListener(bool bindLoopbackOnly);
    void startTunnel();
    void stopTunnel();
    // The tsnet node identity dir.
    QString tsnetStateDir() const;

    // Mode A: Active only once the public Funnel URL answers a fetch. The tunnel's local
    // "funnel configured" signal is not proof (needs HTTPS certs + Funnel granted server-side).
    void startReachabilityProbe();
    void stopReachabilityProbe();
    void doReachabilityProbe();

    // What a failed reachability probe means. hostNotFound is the probe's DNS
    // failure; every other failure (refused, TLS, timeout) passes false.
    enum class ProbeFailure {
        Verifying,         // inside the grace window, outcome still open
        WaitingForTailscale,  // Funnel granted; Tailscale is still bringing the URL up
        DnsNotPublished,   // granted, but the name never appeared
        FunnelNotGranted,  // the tailnet policy does not give this device Funnel
        NotAnswering,      // granted and resolvable, but nothing answers
        Unreachable,       // grant unknown and the URL does not answer
    };
    static ProbeFailure classifyProbeFailure(McpTunnelTsnet::FunnelGrant grant, bool hostNotFound,
                                             int failCount);
    // Until the node reports the grant, only a sign-in prompt or a failure says
    // setup is missing; a normal start would otherwise flash the setup button.
    static bool setupNeeded(McpTunnelTsnet::FunnelGrant grant, McpTunnelTsnet::State tunnelState,
                            Status status);
    void updateTailscaleSetupNeeded();
    static constexpr int kProbeFailuresBeforeError = 5;
    // Windows for a granted device, at the 6 s probe interval. An unpublished name:
    // 15 min. A cold start publishes within ~5 min (2026-10-01: 74 s at the
    // authoritative servers, 346 s to clear the resolver's cached NXDOMAIN); one
    // 2026-09-22 run never published in 13 min. A published name refusing the
    // connection: 2 min. After a restart that lasted 37 s and 39 s (2026-09-23) and
    // 43 s (2026-10-01) before the URL answered.
    static constexpr int kProbeFailuresBeforeDnsError = 150;
    static constexpr int kProbeFailuresBeforeNotAnsweringError = 20;
    void stopListener();
    void setStatus(Status status, const QString& detail = QString());
    void closeAllSockets();

    void readFromSocket(QTcpSocket* socket);
    void processBuffer(QTcpSocket* socket);
    void routeRequest(QTcpSocket* socket, const QString& method, const QString& path,
                      const QByteArray& headerBlock, const QByteArray& body);
    // A request's origin, both as logged and as keyed in the failed-token limiter.
    QString describeSource(const QTcpSocket* socket) const;
    // Reply to a refused request (bad framing, oversized, wrong or missing token). Behind an
    // embedded tunnel a non-token-holder gets no reply and the socket closes; everyone else,
    // and every caller in Mode C, gets the bare 404 with keep-alive intact. Framing checks run
    // before the token is parsed, so they pass the flag: a valid client that trips the body cap
    // must not be left retrying a silent drop.
    void refuseRequest(QTcpSocket* socket, bool callerHoldsToken);
    // Whether a path names the current token on an exact `/mcp/<token>` route,
    // or the web token on `/web/<token>` (each only on its own route).
    bool pathCarriesToken(const QString& path) const;
    bool pathCarriesMcpToken(const QString& path) const;
    bool pathCarriesWebToken(const QString& path) const;
    // The same, from a partially-read request's first line, so even the unterminated-header
    // refusal can tell a token holder from a stranger. No complete first line, no token.
    bool bufferedRequestCarriesToken(const QByteArray& buffer) const;
    // Per-source failed-token limiter. Returns true when the source is over
    // budget for the current window; the caller then drops the connection
    // (forcing a reconnect) and suppresses further per-request log lines.
    bool failedTokenOverLimit(const QString& source);
    void sendBare404(QTcpSocket* socket);

    McpServer* m_mcpServer = nullptr;
    SettingsMcp* m_settings = nullptr;
    SettingsNetwork* m_networkSettings = nullptr;
    RemoteWebHost* m_webHost = nullptr;
    QTcpServer* m_listener = nullptr;
    McpTunnelTsnet* m_tunnel = nullptr;   // embedded Tailscale node (Mode A)
    QNetworkAccessManager* m_reachProbe = nullptr;  // Mode A reachability probe
    QTimer* m_reachTimer = nullptr;
    bool m_funnelReachable = false;
    bool m_probeInFlight = false;
    // Bumped whenever probing (re)starts/stops; a probe reply carrying a stale
    // generation is ignored so it can't flip status after disable/mode switch.
    quint64 m_probeGeneration = 0;
    int m_probeFailCount = 0;             // consecutive
    QTimer* m_reaper = nullptr;
    // True while the listener is the loopback one an embedded tunnel proxies
    // into (Mode A). Set by startListener() from the same bind decision, so it
    // cannot describe a different listener than the one that is up.
    bool m_tunnelProxiedListener = false;
    // Each route's sessions end on the transition to off, not on every refresh while off.
    bool m_mcpWasWanted = false;
    bool m_webWasWanted = false;
    int m_urlRevision = 0;
    QString m_lastUrls;

    Status m_status = Off;
    QString m_statusDetail;
    bool m_tailscaleSetupNeeded = false;

    struct PendingRequest {
        QByteArray buffer;
        int headerEnd = -1;
        qint64 contentLength = -1;
        QDateTime lastActivity;
    };
    QHash<QTcpSocket*, PendingRequest> m_pending;
    QSet<QTcpSocket*> m_sockets;

    // Per-source failed-token budget, on the same window as the MCP control-call limiter.
    McpRateWindow m_failedAttempts;

    static constexpr int MaxHeaderSize = 64 * 1024;
    static constexpr int MaxBodySize = 1 * 1024 * 1024;   // MCP JSON is tiny
    static constexpr int MaxConnections = 8;
    // Failed token attempts per source per minute before the socket is dropped instead of 404ed.
    // Small on purpose: a valid client never fails, and a truncated pasted URL is retried once
    // or twice; more only buys a scanner free guesses and log lines.
    static constexpr int MaxFailedPerMinute = 3;
    static constexpr int IdleTimeoutSeconds = 60;
    static constexpr int ReaperIntervalMs = 30000;

#ifdef DECENZA_TESTING
    friend class tst_RemoteAccess;
#endif
};
