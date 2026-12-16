#pragma once

#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QSslServer>
#include <QSslConfiguration>
#include <QSslCertificate>
#include <QSslKey>
#include <QUdpSocket>
#include <QHash>
#include <QSet>
#include <QFile>
#include <QJsonObject>
#include <QVariantMap>

#include "../core/logcollapse.h"
#include <QTimer>
#include <QElapsedTimer>
#include <QDateTime>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QThread>
#include <memory>
#include <functional>
#include <QSharedPointer>

#include "../history/shotprojection.h"
#include "multicastlock.h"
#include "remotewebhost.h"
#include <QtQmlIntegration/qqmlintegration.h>

class ShotHistoryStorage;
struct ShotRecord;
class QSqlDatabase;
class DE1Device;
class MachineState;
class MainController;
class ScreensaverVideoManager;
class Settings;
class ProfileStorage;
class AIManager;
class FullBackupRestore;
class MqttClient;
class WidgetLibrary;
class BatteryManager;
class McpServer;
class RemoteSessionServer;
class NativeHostSessionServiceSource;
class QRemoteObjectHost;
class TranslationManager;
// A file streamed to a socket, refilled from bytesWritten so the main thread never waits on it.
struct PendingFileTransfer
{
    QFile file;
    qint64 remaining = 0;
    QTimer* stallTimer = nullptr;
    bool screensaverMedia = false;  // counted against the screensaver's concurrency cap
};

struct PendingRequest {
    QByteArray headerData;          // Headers, plus the body for small requests
    qint64 contentLength = -1;
    int headerEnd = -1;
    qint64 bodyReceived = 0;
    QFile* tempFile = nullptr;      // Large upload bodies stream here
    QString tempFilePath;
    QElapsedTimer lastActivity;
};

class ShotServer : public QObject, public RemoteWebHost {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("ShotServer is created in C++ and reached via MainController")

    Q_PROPERTY(bool running READ isRunning NOTIFY runningChanged)
    Q_PROPERTY(QString url READ url NOTIFY urlChanged)
    Q_PROPERTY(int port READ port WRITE setPort NOTIFY portChanged)
    Q_PROPERTY(bool hasTotpSecret READ hasStoredTotpSecret NOTIFY hasTotpSecretChanged)
    // A browser has the web theme editor open; only it reads the page-colour scan.
    Q_PROPERTY(QVariantMap sessionAppearance READ sessionAppearance WRITE setSessionAppearance
               NOTIFY sessionAppearanceChanged)
    Q_PROPERTY(QString sessionBackgroundImageRevision READ sessionBackgroundImageRevision
               NOTIFY sessionBackgroundImageRevisionChanged FINAL)

public:
    explicit ShotServer(ShotHistoryStorage* storage, DE1Device* device, QObject* parent = nullptr);
    ~ShotServer();

    bool isRunning() const { return m_server && m_server->isListening(); }
    QVariantMap sessionAppearance() const { return m_sessionAppearance; }
    QString sessionBackgroundImageRevision() const { return m_sessionBackgroundImageRevision; }
    QString url() const;
    int port() const { return m_port; }
    void setPort(int port);
    void setSessionAppearance(const QVariantMap& appearance);
    void setRemoteObjectHost(QRemoteObjectHost* host);
    void setHostSessionSource(NativeHostSessionServiceSource* source);
    QString sessionHostId() const { return m_sessionHostId; }

    Q_INVOKABLE bool start();
    Q_INVOKABLE void stop();

    // TOTP setup (called from QML settings dialog)
    Q_INVOKABLE QVariantMap generateTotpSetup();
    bool hasStoredTotpSecret() const;
    Q_INVOKABLE bool completeTotpSetup(const QString& secret, const QString& code);
    Q_INVOKABLE void resetTotpSecret();

    void setScreensaverVideoManager(ScreensaverVideoManager* manager) { m_screensaverManager = manager; }

    void setSettings(Settings* settings);

    void setProfileStorage(ProfileStorage* profileStorage) { m_profileStorage = profileStorage; }

    void setMachineState(MachineState* machineState) { m_machineState = machineState; }
    void setTranslationManager(TranslationManager* manager);

    // Non-owning (add-recipes).
    void setMainController(MainController* mainController);

    void setAIManager(AIManager* aiManager) { m_aiManager = aiManager; }

    void setWidgetLibrary(WidgetLibrary* library) { m_widgetLibrary = library; }

    void setMcpServer(McpServer* mcp) { m_mcpServer = mcp; }

    // Settings.mcp holds the persisted config; this owns the running state,
    // composed connector URL and Tailscale login URL.
    void setRemoteMcpAccess(class RemoteAccess* access) { m_remoteMcpAccess = access; }
    // Wake (true) or sleep (false) through the machine-control source, so the REST
    // power API does what the web interface does.
    void setPowerHandler(std::function<void(bool wake)> handler) { m_powerHandler = std::move(handler); }

    // RemoteWebHost, implemented in shotserver_remoteweb.cpp.
    bool remoteWebServing() const override { return isRunning(); }
    QString createRemoteWebAdmission(const QString& userAgent) override;
    bool remoteWebAdmissionValid(const QString& admissionId) const override;
    void adoptRemoteWebConnection(QTcpSocket* socket) override;
    void endRemoteWebSessions() override;

    void setRelayClient(class RelayClient* client) { m_relayClient = client; }

    void setBatteryManager(BatteryManager* manager) { m_batteryManager = manager; }

signals:
    void runningChanged();
    void urlChanged();
    void portChanged();
    void hasTotpSecretChanged();
    void sessionAppearanceChanged();
    void sessionBackgroundImageRevisionChanged();
    void clientConnected(const QString& address);
    void remoteObjectClientOpened(const QString& clientId);
    void remoteObjectClientClosed(const QString& clientId);

private slots:
    void onNewConnection();
    void onReadyRead();
    void onDisconnected();
    void onCleanupTimerTick();
    void onDiscoveryDatagram();

private:
    // Keyed by request line: each path logs once per server run, so a 5 s poller adds nothing.
    // Flushed in stop(), which reports the per-path counts.
    LogCollapse m_requestLog{LogCollapse::kChangesOnly};

    void handleRequest(QTcpSocket* socket, const QByteArray& request);
    // Wake or sleep through m_powerHandler, and the JSON reply under replyKey.
    void respondToPower(QTcpSocket* socket, bool wake, const char* replyKey);
    bool tryUpgradeSessionWebSocket(QTcpSocket* socket);
    void handleRemoteSessionConnectionClosed(QTcpSocket* socketIdentity);
    QJsonObject sessionStateSnapshot() const;
    QJsonObject sessionTelemetrySnapshot() const;
    void handleSessionBeanImage(QTcpSocket* socket, const QString& method, const QString& path);
    void handleSessionBackgroundImage(QTcpSocket* socket, const QString& method,
                                      const QString& path);
    void handleScreensaverMedia(QTcpSocket* socket, const QString& method,
                                const QString& path, const QByteArray& request);
    void startFileTransfer(QTcpSocket* socket, const QSharedPointer<PendingFileTransfer>& transfer);
    void pumpFileTransfer(QTcpSocket* socket);
    void handleWebClientAsset(QTcpSocket* socket, const QString& method,
                              const QString& path, const QByteArray& request);
    void sendResponse(QTcpSocket* socket, int statusCode, const QString& contentType,
                      const QByteArray& body, const QByteArray& extraHeaders = QByteArray());
    void sendJson(QTcpSocket* socket, const QByteArray& json);
    void sendHtml(QTcpSocket* socket, const QString& html);
    void sendFile(QTcpSocket* socket, const QString& path, const QString& contentType);

    QString getLocalIpAddress() const;
    void cleanupPendingRequest(QTcpSocket* socket);
    void resetKeepAliveTimer(QTcpSocket* socket);

    // Data migration backup API
    void handleBackupManifest(QTcpSocket* socket);
    void handleBackupSettings(QTcpSocket* socket, bool includeSensitive);
    // Extra QSettings (shot-map location, accessibility, language) not covered
    // by SettingsSerializer — served for LAN parity with the full archive.
    static QJsonObject buildExtraSettingsObject();
    void handleBackupExtraSettings(QTcpSocket* socket);
    void handleBackupProfilesList(QTcpSocket* socket);
    void handleBackupProfileFile(QTcpSocket* socket, const QString& category, const QString& filename);
    void handleBackupMediaList(QTcpSocket* socket);
    void handleBackupMediaFile(QTcpSocket* socket, const QString& filename);
    void handleBackupAIConversations(QTcpSocket* socket);
    QJsonArray serializeAIConversations() const;

    // Full backup download/restore
    void handleBackupFull(QTcpSocket* socket);

    // Layout editor web UI
    void handleLayoutApi(QTcpSocket* socket, const QString& method, const QString& path);

    // Pocket app pairing
    void handlePocketPair(QTcpSocket* socket, const QByteArray& body);
    void handlePocketStatus(QTcpSocket* socket);

    // HTTPS / TLS
    bool setupTls();
    bool generateSelfSignedCert(const QString& certPath, const QString& keyPath);
    bool isSecurityEnabled() const;

    // Authentication (TOTP) - implemented in shotserver_auth.cpp
    void handleAuthRoute(QTcpSocket* socket, const QString& method, const QString& path, const QByteArray& body);
    void handleTotpLogin(QTcpSocket* socket, const QByteArray& body);
    bool checkSession(const QByteArray& request) const;
    // The sign-in rule for every route: handleRequest() applies it, and onReadyRead()
    // applies it to streamed uploads, which never reach handleRequest().
    bool requestSignedIn(const QString& routePath, const QByteArray& request) const;
    static bool isSignInRoute(const QString& routePath);
    void sendSignInRequired(QTcpSocket* socket);
    QString extractCookie(const QByteArray& request, const QString& cookieName) const;

    // TOTP rate limiting
    QHash<QString, QPair<int, QDateTime>> m_loginAttempts;  // IP -> (attempts, window start)
    bool checkRateLimit(const QString& ip);

    struct SessionInfo {
        QDateTime expiry;
        QString userAgent;
    };
    using SessionTable = QHash<QString, SessionInfo>;
    static constexpr const char* kAuthSessionsKey = "webAuth/sessions";
    static constexpr const char* kRemoteWebSessionsKey = "webAuth/remoteWebSessions";
    SessionTable m_sessions;
    SessionTable m_remoteWebSessions;
    bool sessionValid(const SessionTable& table, const QString& token) const;
    QString createSession(SessionTable& table, const char* settingsKey,
                          const QString& userAgent, int lifetimeDays);
    void loadSessions(SessionTable& table, const char* settingsKey);
    void saveSessions(SessionTable& table, const char* settingsKey);

    // Shared flag for destructor safety in background thread lambdas
    std::shared_ptr<bool> m_destroyed = std::make_shared<bool>(false);

    QTcpServer* m_server = nullptr;
    QUdpSocket* m_discoverySocket = nullptr;
    QPointer<QRemoteObjectHost> m_remoteObjectHost;
    QPointer<NativeHostSessionServiceSource> m_hostSessionSource;
    RemoteSessionServer* m_remoteSessionServer = nullptr;
    QString m_sessionHostId;
    QVariantMap m_sessionAppearance;
    QString m_sessionBackgroundImageRevision;
    int m_activeBackgroundImageJobs = 0;
    QHash<QTcpSocket*, QSharedPointer<PendingFileTransfer>> m_fileTransfers;
    int m_activeWebAssetTransfers = 0;
    QList<QPointer<QThread>> m_backgroundReadThreads;

    // Listen-socket health check logs only on a change of isListening/socketDescriptor (30 s tick).
    // Sentinel `-2` means "not yet observed", distinct from a valid `-1` descriptor.
    qintptr m_lastHealthFd = -2;
    bool m_lastHealthListening = false;
    // On Android, Wi-Fi drops incoming UDP broadcast/multicast unless the app holds a
    // WifiManager.MulticastLock. Held while the discovery socket is bound, so only while this
    // server runs (`shotServer/enabled` defaults to false). Not #ifdef'd: MulticastLock is a
    // no-op off Android, so start()/stop() type-check on desktop too.
    std::unique_ptr<MulticastLock::Holder> m_multicastLock;
    ShotHistoryStorage* m_storage = nullptr;
    DE1Device* m_device = nullptr;
    ScreensaverVideoManager* m_screensaverManager = nullptr;
    Settings* m_settings = nullptr;
    ProfileStorage* m_profileStorage = nullptr;
    MachineState* m_machineState = nullptr;
    QPointer<TranslationManager> m_translationManager;
    MainController* m_mainController = nullptr;
    AIManager* m_aiManager = nullptr;
    WidgetLibrary* m_widgetLibrary = nullptr;
    class RemoteAccess* m_remoteMcpAccess = nullptr;
    BatteryManager* m_batteryManager = nullptr;
    McpServer* m_mcpServer = nullptr;
    std::function<void(bool wake)> m_powerHandler;
    class RelayClient* m_relayClient = nullptr;
    // The ONE way a socket leaves this class: clears every container in this class that can
    // hold it, then closes and deletes it.
    //
    // close() is NOT guaranteed to emit disconnected(). In qabstractsocket.cpp (Qt 6.11.1):
    // close() on an UnconnectedState socket skips disconnectFromHost() (:2650-2659);
    // disconnectFromHost() returns early while write data is pending (:2718-2725); and in
    // ConnectingState/HostLookupState it sets pendingClose and returns (:2683-2689). The
    // dead-client checks select exactly those states, so trusting onDisconnected() to do the
    // bookkeeping leaves dangling pointers.
    //
    // McpServer::m_sseClients holds the same sockets, safely only because it holds QPointers.
    void retireSocket(QTcpSocket* socket);
    qsizetype lanClientCount() const;
    void noteConnectionLimitRecovery();
    // Remote Web Access connections, re-checked on every request: an admission
    // that is still valid, and a path the remote route serves.
    QSet<QTcpSocket*> m_remoteWebClients;
    enum class RemoteWebVerdict { Allow, Drop, NotFound };
    RemoteWebVerdict remoteWebVerdict(const QByteArray& headerBlock) const;
    // For a fresh request on a remote socket, before anything reads it (the
    // WebSocket upgrade included). True when the request was refused, or must
    // wait for the rest of its headers.
    bool holdRemoteWebRequest(QTcpSocket* socket);
    void refuseRemoteWebRequest(QTcpSocket* socket, RemoteWebVerdict verdict, const QByteArray& headerBlock);
    QTimer* m_cleanupTimer = nullptr;
    int m_port = 8888;
    bool m_backupFullInProgress = false;
    QHash<QTcpSocket*, PendingRequest> m_pendingRequests;
    QHash<QTcpSocket*, qint64> m_uploadProgressLog;  // last-logged byte offset
    QHash<QTcpSocket*, QTimer*> m_keepAliveTimers;
    // Every accepted socket, for its whole life — what MAX_CONNECTIONS is enforced against. The
    // containers above each hold only a subset (mid-request, SSE, idle keep-alive).
    QSet<QTcpSocket*> m_clients;
    bool m_atConnectionLimit = false;
    int m_refusedConnections = 0;       // refusals since the limit was last hit, reported on recovery

    // TLS state
    QSslCertificate m_sslCert;
    QSslKey m_sslKey;

    // Limits to prevent resource exhaustion
    static constexpr qint64 MAX_HEADER_SIZE = 64 * 1024;
    static constexpr qint64 MAX_SMALL_BODY_SIZE = 1024 * 1024;     // kept in memory
    static constexpr int CONNECTION_TIMEOUT_MS = 300000;
    // Backstop for an unauthenticated listener on QHostAddress::Any, advertised over mDNS, that
    // anything on the LAN can open a socket to without sending a byte. Counts LAN clients only
    // (lanClientCount()): Remote Web Access sockets are capped apart, so a phone holding the
    // safe URL cannot take a LAN slot. 64 is well above real use (~6 per browser plus the SSE
    // streams, times a few devices) and far below any descriptor limit.
    static constexpr int MAX_CONNECTIONS = 64;
    // A few admitted browsers at ~6 connections and a WebSocket each.
    static constexpr int MAX_REMOTE_WEB_CONNECTIONS = 32;
    static constexpr int KEEPALIVE_TIMEOUT_S = 30;
    // Deadline for a socket that has sent nothing since accept. Same as KEEPALIVE_TIMEOUT_S: a
    // pre-connected idle browser is treated as after its last request, and it reconnects.
    // CONNECTION_TIMEOUT_MS covers a request in flight.
    static constexpr int SILENT_TIMEOUT_MS = KEEPALIVE_TIMEOUT_S * 1000;
    static constexpr int DISCOVERY_PORT = 8889;                    // UDP
    static constexpr int SESSION_LIFETIME_DAYS = 90;
};
