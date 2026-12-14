#pragma once

#include "../scaledevice.h"
#include <QUrl>
#include <QString>
#include <QTimer>
#include <QSet>
#include <QAbstractSocket>
#include <functional>

class QWebSocket;

/**
 * Half Decent Scale over WiFi (WebSocket).
 *
 * Wire protocol: ws://<host>/snapshot. A frame is a weight snapshot when it
 * carries NO "type" field — a bare JSON object { "grams": <number>,
 * "ms": <number> }. Typed frames (status / button / power / rate / error)
 * always carry "type" and opt in via "events on". NOTE: a "status" frame ALSO
 * carries a "grams" field, so snapshots must be discriminated by the absence of
 * "type", never by the presence of "grams".
 *
 * Reports type() == "decent-wifi" so main.cpp's hot-swap path tells a BLE
 * Decent reconnect from a WiFi one (#1246). ScaleFactory::resolveScaleType
 * maps "decent" and "decent-wifi" to DIFFERENT enum values, so code wanting
 * "same physical product" semantics must branch on both strings (e.g. the
 * grinder-calibration baseline in src/core/settings_calibration.cpp).
 */
class DecentScaleWifi : public ScaleDevice {
    Q_OBJECT

public:
    explicit DecentScaleWifi(QObject* parent = nullptr);
    ~DecentScaleWifi() override;

    void connectToDevice(const QBluetoothDeviceInfo& device) override;

    // Tries the cached IP first, validated via the recognition window;
    // otherwise resolves the hostname — on Android via a direct mDNS A-query,
    // since Qt's resolver can't resolve ".local". After a transient failure it
    // re-resolves instead (m_retryShouldReresolve).
    //
    // `preferredIp`: a just-completed mDNS resolution. Dialed ahead of the
    // cache and the re-resolve flag, but never written to the cache: only a
    // verified connect or an eviction touches it.
    void connectToHost(const QString& hostname, const QString& preferredIp = QString());

    // From a DNS-SD browse (TXT `path`, SRV port); call before connectToHost().
    void setEndpoint(quint16 port, const QString& path);

    // Derived from the hostname, not m_name, so "Connected:" says WHICH scale.
    // Shares one formatter with the Known Devices / pending-connect labels.
    QString name() const override;
    QString type() const override { return ScaleTypeIds::scaleTypeId(ScaleType::DecentScaleWifi); }
    QString transportType() const { return QStringLiteral("wifi"); }

    // Bare major.minor.patch (the firmware's "FW: " label stripped), matching
    // what the Bluetooth and USB paths decode and the release catalog keys on.
    QString firmwareVersion() const override { return m_firmwareVersion; }

    // Wired to SettingsNetwork::wifiScaleIp in main.cpp. Unset means no cache.
    using IpResolver = std::function<QString(const QString& hostname)>;
    using IpCacheUpdate = std::function<void(const QString& hostname, const QString& ip)>;
    void setIpResolver(IpResolver resolver) { m_ipResolver = std::move(resolver); }
    void setIpCacheUpdate(IpCacheUpdate cb) { m_ipCacheUpdate = std::move(cb); }

    // Sink for a failure that REPEATS every reconnect cycle: BLEManager's
    // per-message warn budget, injected because the budget must be ONE store
    // shared with the manager. Unset means log normally — too loud beats missing.
    using RepeatFailureSink = std::function<void(const QString& message, bool warn)>;
    void setRepeatFailureSink(RepeatFailureSink sink) { m_repeatFailureSink = std::move(sink); }

    // Keeps the scale powered while main.cpp holds the WS closed for a DE1
    // sleep (keepScaleOn=true). The HDS switches itself off after 15 min with
    // no BLE or WebSocket client unless it is on USB power (openscale v3.1.14
    // src/hds.ino:2296-2306, include/power.h:410-416), so every
    // kKeepAwakeIntervalMs this opens a separate, short-lived WS to the last
    // recognized address and closes it on the first frame. It sends no command
    // and never reports the scale connected.
    // checkInNow: the WS was already down, so the scale's 15-min countdown may
    // already be running and cannot wait for the first interval.
    void beginSleepKeepAwake(bool checkInNow);
    void endSleepKeepAwake();

signals:
    // First valid HDS frame after a connect attempt — a real HDS, not just
    // anything that accepted the WS upgrade. The manual "Add WiFi Scale" flow
    // persists the address only after this (#1281).
    void recognizedAsHds();
    // Handshake done but no HDS frame within kRecognitionTimeoutMs and no
    // fallback left; exclusive with recognizedAsHds per attempt. BLEManager's
    // outer 20 s connection timer stops at
    // WS-connect time, so a non-HDS endpoint would otherwise dead-end silently
    // (#1281).
    void recognitionFailed();

public slots:
    void tare() override;
    bool supportsTimer() const override { return true; }
    void startTimer() override;
    void stopTimer() override;
    void resetTimer() override;
    void sleep() override;
    void wake() override;
    void disableLcd() override;
    void startFirmwareUpdate(const QString& targetVersion) override;
    void sendKeepAlive() override;
    void disconnectFromScale() override;

private slots:
    void onConnected();
    void onDisconnected();
    void onTextMessageReceived(const QString& message);
    void onError();

private slots:
    void onRecognitionTimeout();

private:
#ifdef DECENZA_TESTING
    // Grants the test the classifier below, so every SocketError value is
    // covered, not just the few an OS produces on demand.
    friend class tst_DecentScaleWifi;
#endif
    // WARNs and returns false when not ConnectedState: Qt's sendTextMessage
    // silently drops then (0 bytes, no signal).
    bool send(const QString& text);

    // A fresh QWebSocket per connect attempt. Reusing one across
    // open()/abort() cycles was observed in production to complete the next
    // handshake and then immediately close with code 1000 +
    // UnknownSocketError(-1), until a brand-new socket was constructed —
    // likely stale close/error state carried over from the prior abort().
    void recreateSocket();
    void handleSnapshotFrame(const QJsonObject& obj);
    void handleStatusFrame(const QJsonObject& obj);
    void handleButtonFrame(const QJsonObject& obj);
    void handlePowerFrame(const QJsonObject& obj);
    void handleRateFrame(const QJsonObject& obj);

    // On recognition the peer IP is cached if `target` was a hostname.
    void attemptTarget(const QString& target, bool isHostname);
    // On Android a direct mDNS A-query (MdnsResolver) on a worker thread, since
    // Qt can't resolve ".local" there. Elsewhere a ".local" name goes through
    // QHostInfo::lookupHost explicitly: letting QWebSocket::open() resolve it
    // was observed to stall ~5s and fail where QHostInfo succeeds quickly.
    void attemptHostname();
    // Last resort when resolution fails: dial the cached IP, so a deaf-mDNS
    // device still dials something every cycle. True if an attempt started.
    bool dialCachedIpAfterResolveFailure();
    void onRecognizedAsHds();

    void checkInToStayAwake();
    // Any frame proves the firmware loop ran with our client counted: we send
    // no command, so the only thing it streams is the 2 Hz weight snapshot,
    // and that is sent from the same loop that resets the auto-off countdown
    // (openscale v3.1.14 src/hds.ino:2443).
    void finishCheckIn(bool reached, const QString& failure);
    void dropCheckInSocket(bool graceful = false);

    // kWifiButtonFlag keeps WiFi buttons clear of the BLE driver's 0..0xFF values.
    static int encodeButton(int buttonNumber, int pressCode);

    // By "did ANY peer answer", not "did the attempt fail": nothing answered
    // -> transient, keep the cached IP; something answered -> the address was
    // reassigned, so the caller evicts and falls back. Per-value reasoning and
    // Qt sources are in the .cpp. Only the enum is used — the string is not
    // stable across Qt versions and locales.
    static bool isTransientTransportError(QAbstractSocket::SocketError err);

    static constexpr int kRecognitionTimeoutMs = 5000;
    static constexpr int kWifiButtonFlag = 0x1000;
    // Request `status` (the firmware no longer pushes it) every 8th 30 s
    // keep-alive tick → 240 s, matching the BT driver's ~4 min battery poll
    // (240 × 1 s heartbeat).
    static constexpr int kBatteryPollKeepAliveTicks = 8;
    // Margin under the firmware's fixed 15 min (the status frame's
    // auto_sleep_minutes), so one late check-in is survivable. The first failure
    // of a run is retried after kCheckInRetryMs instead (finishCheckIn).
    static constexpr int kKeepAwakeIntervalMs = 10 * 60 * 1000;
    static constexpr int kCheckInRetryMs = 30 * 1000;

    QWebSocket* m_socket = nullptr;
    QTimer* m_recognitionTimer = nullptr;
    QTimer* m_keepAwakeTimer = nullptr;
    QTimer* m_checkInTimeout = nullptr;
    QWebSocket* m_checkInSocket = nullptr;
    // Full endpoint of the last connection that was recognized as an HDS,
    // with the host replaced by the peer IP so no resolve is needed.
    QUrl m_lastRecognizedUrl;
    int m_checkInsReached = 0;
    int m_checkInsFailed = 0;
    bool m_lastCheckInFailed = false;
    quint16 m_wsPort = 80;
    QString m_wsPath = QStringLiteral("/snapshot");
    QString m_hostname;             // No "wifi:" prefix. Stable across fallback.
    QString m_currentTarget;
    bool m_currentTargetIsHostname = false;
    bool m_recognized = false;
    bool m_triedHostnameFallback = false;  // Prevents looping if hostname fallback also fails.
    bool m_pendingHostnameFallback = false;  // Set in onRecognitionTimeout; consumed by onDisconnected.
    // Set by a transient error (nothing answered); while set, connectToHost()
    // re-resolves instead of dialing the cache (a supplied preferredIp still
    // wins and consumes it). When DHCP moves the scale the old address usually
    // goes dark rather than being reassigned, which classifies as transient —
    // without this the driver would re-dial it forever (the WiFi->BLE fallback
    // scan is useless for a WiFi-only scale, and the switch-back probe tests
    // the same IP). The cached IP stays: it is still the best guess. Retry
    // timing stays with main.cpp's scaleReconnectTimer.
    bool m_retryShouldReresolve = false;
    // A resolve result whose generation no longer matches is dropped.
    int m_resolveGeneration = 0;

    QString m_name = QStringLiteral("Half Decent Scale (WiFi)");
    // From the status frame; cached per connect so repeats don't spam the log.
    QString m_firmwareVersion;
    int m_loggedProtoVersion = -1;
    // One sample of each distinct non-snapshot frame "type" is logged per
    // connect, so the firmware's actual WS surface is visible.
    QSet<QString> m_loggedFrameShapes;
    // Consumed by the next TYPED frame after a sent wifi_update. Every typed
    // frame is a synchronous reply to the command just sent
    // (handleWebsocketControlCommand, openscale include/websocket.h), so an
    // "error" there means the update was refused; untyped snapshots cannot
    // steal it.
    bool m_awaitingFirmwareUpdateAck = false;
    QString m_lastPowerEventReason;
    // Intentional shutdown, so onDisconnected logs the close as expected. The
    // resolve-failure branches set it only when no cached IP was dialed; the
    // cached-IP eviction is #1281. NOT set by onError's transient branch:
    // nothing answered, so that drop must still log as unexpected. Does not
    // gate reconnect (main.cpp's scaleReconnectTimer owns that).
    bool m_userInitiatedShutdown = false;
    // A GENUINE transport error (not from our own abort()/close()) fired this
    // connection, so onDisconnected can tell an abnormal drop from a clean
    // peer close — closeCode() can't (Qt sets it only on a received close
    // frame, and it goes stale across reconnects).
    bool m_socketErrorThisConnect = false;
    QString m_lastSocketErrorString;
    // Whether the WS handshake completed on THIS attempt, i.e. whether a later
    // `disconnected` is about a real connection. Two Qt facts need it:
    //
    // 1. QWebSocket SYNTHESIZES a `disconnected` for a connect that never
    //    established. `open()` sets ConnectingState before connectToHost
    //    (qtwebsockets/src/websockets/qwebsocket_p.cpp:498,503) and the
    //    disconnected emit is gated only on `webSocketState !=
    //    UnconnectedState` (:1288-1290) — so a failed connect reaches
    //    onDisconnected at all. QTcpSocket does NOT do this: its own emit is
    //    gated on `previousState == ConnectedState || ClosingState`
    //    (qtbase/src/network/socket/qabstractsocket.cpp:2739-2741).
    // 2. `disconnected` arrives BEFORE `errorOccurred`, so
    //    m_socketErrorThisConnect is still false when the classifier runs. The
    //    order is decided in qabstractsocket.cpp:1039-1040 (`emit
    //    stateChanged` then `emit errorOccurred`; same shape on the
    //    DNS-failure path :985-986 and the connect-timeout path :1153-1154);
    //    qwebsocket_p.cpp only forwards, via direct AutoConnections (:666,
    //    :680).
    //
    // Caveats: through a name-resolving proxy the order REVERSES
    // (qabstractsocket.cpp:926-928), and with an IP literal both signals can
    // fire synchronously inside `open()` (:1709-1712).
    //
    // Without it, an absent scale reads as a clean "peer close (code 1000)"
    // from the stale closeCode.
    bool m_wsHandshakeDone = false;
    // The scale echoes our sleep() as a `power_off` frame; this keeps it at LOG,
    // leaving WARN for firmware-initiated ones (low battery / button).
    bool m_powerOffInitiatedByApp = false;
    int m_ticksSinceBatteryPoll = 0;

    IpResolver m_ipResolver;
    IpCacheUpdate m_ipCacheUpdate;
    RepeatFailureSink m_repeatFailureSink;

    // WHERE m_currentTarget came from (supplied, remembered or resolved),
    // carried on the connect-failure line. An unreachable FRESHLY RESOLVED
    // address means the scale is off; an unreachable REMEMBERED one usually
    // means it moved and mDNS is deaf.
    QString m_targetSource;
};
