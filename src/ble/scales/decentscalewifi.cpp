#include "decentscalewifi.h"
#include "scalelogging.h"
#include "../protocol/decentscaleprotocol.h"

#include <QWebSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <QUrl>
#include <QAbstractSocket>
#include <QHostAddress>
#include <QHostInfo>
#include <QThread>
#include <QPointer>
#include <algorithm>
#include <utility>

#include "../../network/mdnsresolver.h"
// kHdsResolveTimeoutMs: an HDS responder property, shared with discovery.
#include "../../network/wifiscalediscovery.h"
#include "../../network/wifiscaleresult.h"  // wifiScaleDisplayName

#define WIFI_LOG(msg)  SCALE_LOG("DecentScaleWifi", msg)
#define WIFI_INFO(msg) SCALE_INFO("DecentScaleWifi", msg)
#define WIFI_WARN(msg) SCALE_WARN("DecentScaleWifi", msg)

DecentScaleWifi::DecentScaleWifi(QObject* parent)
    : ScaleDevice(parent)
    , m_socket(nullptr)
    , m_recognitionTimer(new QTimer(this))
    , m_keepAwakeTimer(new QTimer(this))
    , m_checkInTimeout(new QTimer(this))
{
    m_recognitionTimer->setSingleShot(true);
    connect(m_recognitionTimer, &QTimer::timeout,
            this, &DecentScaleWifi::onRecognitionTimeout);
    connect(m_keepAwakeTimer, &QTimer::timeout,
            this, &DecentScaleWifi::checkInToStayAwake);
    m_checkInTimeout->setSingleShot(true);
    connect(m_checkInTimeout, &QTimer::timeout, this, [this]() {
        finishCheckIn(false, QStringLiteral("no frame within %1 ms").arg(kRecognitionTimeoutMs));
    });

    // The signal handlers rely on m_socket always being live (e.g.
    // onRecognitionTimeout calls m_socket->abort() unguarded).
    recreateSocket();
}

DecentScaleWifi::~DecentScaleWifi() {
    endSleepKeepAwake();  // a scale swap mid-sleep still logs the check-in summary
    if (!m_socket || m_socket->state() == QAbstractSocket::UnconnectedState)
        return;
    if (m_socket->state() == QAbstractSocket::ConnectedState) {
        m_socket->close();
        return;
    }
    // Mid-connect: same hazard as disconnectFromScale(), with no replacement
    // socket needed.
    m_socket->disconnect(this);
    m_socket->abort();
}

void DecentScaleWifi::connectToDevice(const QBluetoothDeviceInfo& device) {
    Q_UNUSED(device);
    connectToHost(m_hostname.isEmpty() ? QStringLiteral("hds.local") : m_hostname);
}

void DecentScaleWifi::setEndpoint(quint16 port, const QString& path) {
    if (port != 0)
        m_wsPort = port;
    if (!path.isEmpty())
        m_wsPath = path.startsWith(QLatin1Char('/')) ? path : QLatin1Char('/') + path;
}

QString DecentScaleWifi::name() const {
    // Empty before connectToHost(); the formatter then returns the generic label.
    return WifiScaleResultUtil::wifiScaleDisplayName(m_hostname);
}

void DecentScaleWifi::connectToHost(const QString& hostname, const QString& preferredIp) {
    endSleepKeepAwake();
    m_hostname = hostname;
    m_userInitiatedShutdown = false;
    m_triedHostnameFallback = false;
    m_pendingHostnameFallback = false;
    m_socketErrorThisConnect = false;
    m_wsHandshakeDone = false;
    m_lastSocketErrorString.clear();
    // A prior sleep() whose echo never arrived must not suppress this
    // connection's first real power_off (low battery, button).
    m_powerOffInitiatedByApp = false;
    ++m_resolveGeneration;

    // preferredIp is the freshest ground truth and a deliberate user action, so
    // it outranks both the cache and m_retryShouldReresolve, and consumes the
    // flag. Not persisted: only onRecognizedAsHds writes the cache, so a stale
    // preferredIp can never clobber a good value.
    if (!preferredIp.isEmpty() && preferredIp != hostname) {
        m_retryShouldReresolve = false;
        m_targetSource = QStringLiteral("caller-supplied");
        WIFI_LOG(QString("Trying freshly-resolved IP %1 for %2").arg(preferredIp, hostname));
        attemptTarget(preferredIp, /*isHostname=*/false);
        return;
    }

    // Nothing answered last time, so resolve the name rather than repeat the
    // remembered address. NOT consumed here: only onRecognizedAsHds clears it,
    // else the driver oscillates between re-resolve and the dead cache.
    if (m_retryShouldReresolve) {
        // DEBUG: this states an intent attemptHostname may not carry out. The
        // outcome line carries the address and its source (m_targetSource).
        WIFI_LOG(QString("Retry: %1 was unreachable last attempt, resolving it again")
                 .arg(hostname));
        attemptHostname();
        return;
    }

    // The recognition timer catches a cached IP DHCP has handed to another device.
    const QString cachedIp = m_ipResolver ? m_ipResolver(hostname) : QString();
    if (!cachedIp.isEmpty() && cachedIp != hostname) {
        m_targetSource = QStringLiteral("remembered from a previous connect");
        WIFI_LOG(QString("Trying cached IP %1 for %2").arg(cachedIp, hostname));
        attemptTarget(cachedIp, /*isHostname=*/false);
    } else {
        attemptHostname();
    }
}

bool DecentScaleWifi::dialCachedIpAfterResolveFailure() {
    // A possibly stale address beats no socket: mDNS is exactly what goes deaf
    // under BLE-coexistence load. Without this, the re-resolve flag would make
    // a deaf-mDNS device dial nothing on every cycle.
    const QString cachedIp = m_ipResolver ? m_ipResolver(m_hostname) : QString();
    if (cachedIp.isEmpty() || cachedIp == m_hostname)
        return false;
    // DEBUG: the source rides on the failure line via m_targetSource.
    m_targetSource = QStringLiteral("remembered; mDNS found no responder this attempt");
    WIFI_LOG(QString("Resolution failed — falling back to cached IP %1 for %2")
             .arg(cachedIp, m_hostname));
    attemptTarget(cachedIp, /*isHostname=*/false);
    return true;
}

void DecentScaleWifi::attemptTarget(const QString& target, bool isHostname) {
    m_currentTarget = target;
    m_currentTargetIsHostname = isHostname;
    // No caller sets a source for a direct hostname dial; never leave a stale one.
    if (isHostname)
        m_targetSource = QStringLiteral("hostname dialed directly, resolved by the OS");
    m_recognized = false;
    m_socketErrorThisConnect = false;
    m_wsHandshakeDone = false;
    m_lastSocketErrorString.clear();
    if (isHostname) m_triedHostnameFallback = true;

    recreateSocket();

    // Port omitted when it's the HTTP default, so logs and the 403-diagnosis
    // paths read unchanged.
    const QString hostPort = m_wsPort == 80 ? target
                                            : QStringLiteral("%1:%2").arg(target).arg(m_wsPort);
    const QUrl url(QStringLiteral("ws://%1%2").arg(hostPort, m_wsPath));
    WIFI_LOG(QString("Connecting to %1 (%2)").arg(
        url.toString(), isHostname ? QStringLiteral("hostname") : QStringLiteral("cached IP")));
    // Arm BEFORE open(): open() can fail synchronously (EHOSTUNREACH for a
    // scale that dropped off the network emits errorOccurred inside the call).
    // Armed after, onError's stop() would miss, and the timeout would fire 5 s
    // later and evict a cached IP onError had decided to keep.
    m_recognitionTimer->start(kRecognitionTimeoutMs);
    m_socket->open(url);
}

void DecentScaleWifi::recreateSocket() {
    // Otherwise a pending onRecognitionTimeout would abort the NEW socket.
    m_recognitionTimer->stop();

    if (m_socket) {
        // A state-change event already posted for the dying socket would
        // otherwise re-emit disconnected/errorOccurred into handlers that now
        // see the NEW m_socket.
        m_socket->disconnect(this);
        // abort(), not close(): a graceful close frame could race the delete.
        if (m_socket->state() != QAbstractSocket::UnconnectedState) {
            m_socket->abort();
        }
        m_socket->deleteLater();
    }

    m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);

    connect(m_socket, &QWebSocket::connected,
            this, &DecentScaleWifi::onConnected);
    connect(m_socket, &QWebSocket::disconnected,
            this, &DecentScaleWifi::onDisconnected);
    connect(m_socket, &QWebSocket::textMessageReceived,
            this, &DecentScaleWifi::onTextMessageReceived);
    connect(m_socket, QOverload<QAbstractSocket::SocketError>::of(&QWebSocket::errorOccurred),
            this, &DecentScaleWifi::onError);
}

void DecentScaleWifi::attemptHostname() {
    // m_triedHostnameFallback is NOT set on entry — a failed resolve spends
    // nothing. It is set where a dial begins (the two resolved-IP dials below,
    // and attemptTarget for a direct dial). Setting it here would exempt
    // dialCachedIpAfterResolveFailure()'s dial from both eviction gates, so a
    // cached IP reassigned to a live host (a printer answering 403) would never
    // be evicted.

#ifdef Q_OS_ANDROID
    // Qt's resolver (getaddrinfo) doesn't speak mDNS on Android (QTBUG-97534), so
    // resolve via a direct mDNS A-query — MqttClient's MdnsResolver path — on a
    // worker thread (resolveHostname blocks), then dial the IP.
    if (m_hostname.endsWith(QStringLiteral(".local"), Qt::CaseInsensitive)) {
        const QString host = m_hostname;
        const int generation = ++m_resolveGeneration;
        WIFI_LOG(QString("Resolving %1 via mDNS (Android)...").arg(host));
        QPointer<DecentScaleWifi> guard(this);
        QThread* thread = QThread::create([this, guard, host, generation]() {
            // kHdsResolveTimeoutMs, matching the discovery path rather than
            // MdnsResolver's 2000 ms default. NOT the fix for reconnect: after
            // #1737 misses still ended at ~5002 ms with ZERO records, against a
            // scale that had served a WebSocket on its IP 16 s earlier. The
            // responder does answer a bare A-query (357 ms on a later run;
            // 362 ms with a DNS-SD browse running concurrently). Resolution is
            // PER PEER — measured 2026-08-06, a failed TCP connect to one scale
            // moved it from 0/6 to 4/6 while a second stayed at 0/6 and a
            // gateway connect moved neither. See docs/WIFI_SCALE_MDNS.md. The
            // recovery is BLEManager::startReconnectBrowseIfNeeded(); this leg
            // cheaply covers responders that do answer.
            //
            // BOUND: the worst cycle is resolve fails (5 s) → cached-IP
            // recognition (5 s) → re-resolve (5 s) → recognition (5 s) = 20 s,
            // EXACTLY BLEManager::m_scaleConnectionTimer (blemanager.cpp,
            // setInterval(20000)), with no slack. The tie is safe — either order
            // ends the attempt — but kHdsResolveTimeoutMs CANNOT BE RAISED
            // without shortening this chain or lengthening that timer. Re-count
            // the steps before changing either.
            //
            // Blocks a detached QThread::create worker (not QThreadPool, so
            // ~QCoreApplication does not wait) for up to the timeout. No cancel
            // token: the guard and generation check discard a stale result,
            // but the thread runs to completion.
            const QString ip = MdnsResolver::resolveHostname(
                host, WifiScaleDiscovery::kHdsResolveTimeoutMs);
            // `!guard` short-circuits before any member access via `this`.
            QMetaObject::invokeMethod(guard.data(), [this, guard, ip, host, generation]() {
                if (!guard || generation != m_resolveGeneration) return;
                if (!ip.isEmpty()) {
                    m_targetSource = QStringLiteral("freshly resolved via mDNS");
                    WIFI_LOG(QString("Resolved %1 to %2 via mDNS").arg(host, ip));
                    // A stale answer self-heals: the cached-IP attempt fails
                    // recognition and falls back here to re-resolve.
                    if (m_ipCacheUpdate) m_ipCacheUpdate(host, ip);
                    m_triedHostnameFallback = true;
                    attemptTarget(ip, /*isHostname=*/false);
                } else {
                    // No responder. Don't dial ws://<host> (it would fail with a
                    // misleading HostNotFound) and don't pop a modal: this is
                    // TRANSIENT (e.g. a scale still rejoining WiFi), and
                    // BLEManager's onScaleConnectionTimeout is the backstop that
                    // retries or emits the FlowScale-fallback notice (#1253).
                    if (dialCachedIpAfterResolveFailure()) return;
                    WIFI_WARN(QString("mDNS resolution failed for %1 — no responder and no "
                                      "cached IP; not dialing (transient; auto-reconnect will retry)").arg(host));
                    m_userInitiatedShutdown = true;  // mark expected; reconnect owned by main.cpp
                }
            }, Qt::QueuedConnection);
        });
        connect(thread, &QThread::finished, thread, &QThread::deleteLater);
        thread->start();
        return;
    }
#endif

    // Non-Android ".local": QHostInfo::lookupHost, as WifiScaleDiscovery uses.
    // Letting QWebSocket::open() resolve it was observed to stall ~5s and fail
    // where an explicit lookup of the same name resolves in under a second.
    if (m_hostname.endsWith(QStringLiteral(".local"), Qt::CaseInsensitive)) {
        const QString host = m_hostname;
        const int generation = ++m_resolveGeneration;
        QHostInfo::lookupHost(host, this, [this, host, generation](const QHostInfo& info) {
            // `this` is the context object, so Qt drops the callback if it died.
            if (generation != m_resolveGeneration) return;
            if (info.error() != QHostInfo::NoError || info.addresses().isEmpty()) {
                // Transient; same handling as the Android mDNS miss above.
                if (dialCachedIpAfterResolveFailure()) return;
                const QString failure = QString("QHostInfo resolution failed for %1: %2 — no cached IP; "
                                                "not dialing (transient; auto-reconnect will retry)")
                    .arg(host, info.errorString());
                if (m_repeatFailureSink)
                    m_repeatFailureSink(failure, /*warn=*/true);
                else
                    WIFI_WARN(failure);
                m_userInitiatedShutdown = true;  // mark expected; reconnect owned by main.cpp
                return;
            }
            const QString ip = info.addresses().first().toString();
            m_targetSource = QStringLiteral("freshly resolved via QHostInfo");
            WIFI_LOG(QString("Resolved %1 to %2 via QHostInfo").arg(host, ip));
            if (m_ipCacheUpdate) m_ipCacheUpdate(host, ip);
            m_triedHostnameFallback = true;
            attemptTarget(ip, /*isHostname=*/false);
        });
        return;
    }

    attemptTarget(m_hostname, /*isHostname=*/true);
}

void DecentScaleWifi::disconnectFromScale() {
    m_userInitiatedShutdown = true;
    // So no in-flight resolve, fallback or recognition deadline reopens the socket.
    ++m_resolveGeneration;
    m_recognitionTimer->stop();
    m_pendingHostnameFallback = false;
    endSleepKeepAwake();
    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
        // A peer reset while our close completes reaches onError, which would
        // evict a cached IP and dial the hostname. It says nothing about the address.
        disconnect(m_socket, QOverload<QAbstractSocket::SocketError>::of(&QWebSocket::errorOccurred),
                   this, nullptr);
        m_socket->close();  // onDisconnected reports the drop
        return;
    }
    if (m_socket && m_socket->state() != QAbstractSocket::UnconnectedState) {
        // Still connecting. close() would write a close frame onto the
        // unconnected socket (Qt warns "QNativeSocketEngine::write() was not
        // called in ConnectedState"), and the resulting error would read as "a
        // peer answered" and evict the cached IP. recreateSocket() aborts it.
        recreateSocket();
    }
    // Neither path reaches onDisconnected, and a hostname fallback in flight
    // still reads as connected (it skips setConnected(false)): report the drop.
    if (isConnected()) {
        markExpectedDisconnect();
        setConnected(false);
    }
}

void DecentScaleWifi::beginSleepKeepAwake(bool checkInNow) {
    if (m_lastRecognizedUrl.isEmpty()) {
        // INFO, not WARN: reached nightly when the scale was simply off all session.
        WIFI_INFO(QString("%1 has not answered this session — no keep-awake check-ins while the "
                          "DE1 sleeps, so it powers itself off after 15 min unless it is on USB power")
                      .arg(m_hostname));
        return;
    }
    m_checkInsReached = 0;
    m_checkInsFailed = 0;
    m_lastCheckInFailed = false;
    m_keepAwakeTimer->start(kKeepAwakeIntervalMs);
    WIFI_INFO(QString("Checking in with %1 every %2 min while the DE1 sleeps, so the scale's "
                      "15-min auto-off does not fire")
                  .arg(m_lastRecognizedUrl.host())
                  .arg(kKeepAwakeIntervalMs / 60000));
    if (checkInNow)
        checkInToStayAwake();
}

void DecentScaleWifi::endSleepKeepAwake() {
    if (!m_keepAwakeTimer->isActive())
        return;
    m_keepAwakeTimer->stop();
    dropCheckInSocket();
    WIFI_INFO(QString("Stopped keep-awake check-ins: %1 reached the scale, %2 failed")
                  .arg(m_checkInsReached)
                  .arg(m_checkInsFailed));
}

void DecentScaleWifi::checkInToStayAwake() {
    // A previous check-in still in flight is bounded by m_checkInTimeout.
    if (m_checkInSocket)
        return;
    m_checkInSocket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    QWebSocket* socket = m_checkInSocket;
    connect(socket, &QWebSocket::textMessageReceived, this, [this]() {
        finishCheckIn(true, QString());
    });
    connect(socket, QOverload<QAbstractSocket::SocketError>::of(&QWebSocket::errorOccurred),
            this, [this, socket]() { finishCheckIn(false, socket->errorString()); });
    // Armed before open(): open() can fail synchronously (see attemptTarget).
    m_checkInTimeout->start(kRecognitionTimeoutMs);
    socket->open(m_lastRecognizedUrl);
}

void DecentScaleWifi::finishCheckIn(bool reached, const QString& failure) {
    if (!m_checkInSocket)
        return;
    dropCheckInSocket(/*graceful=*/reached);
    if (reached) {
        ++m_checkInsReached;
        if (m_lastCheckInFailed)
            WIFI_INFO(QString("Keep-awake check-in reached %1 again").arg(m_lastRecognizedUrl.host()));
    } else {
        ++m_checkInsFailed;
        // First failure of a run only; the end-of-sleep line carries the count.
        if (!m_lastCheckInFailed)
            WIFI_WARN(QString("Keep-awake check-in to %1 failed: %2 — the scale may have powered off")
                          .arg(m_lastRecognizedUrl.host(), failure));
    }
    // A run's first failure retries soon: the next interval would land past the
    // scale's 15-min auto-off. A second failure means it is off; back to the interval.
    if (m_keepAwakeTimer->isActive())
        m_keepAwakeTimer->start(!reached && !m_lastCheckInFailed ? kCheckInRetryMs
                                                                 : kKeepAwakeIntervalMs);
    m_lastCheckInFailed = !reached;
}

void DecentScaleWifi::dropCheckInSocket(bool graceful) {
    m_checkInTimeout->stop();
    if (!m_checkInSocket)
        return;
    QWebSocket* socket = std::exchange(m_checkInSocket, nullptr);
    // Detach first so a queued signal from the dying socket cannot re-enter.
    socket->disconnect(this);
    if (graceful && socket->state() == QAbstractSocket::ConnectedState) {
        // close() flushes the close frame behind any pending data and waits
        // at most 3 s for the peer's reply (qtwebsockets
        // src/websockets/qwebsocket_p.cpp, doClose), so this delete is bounded.
        connect(socket, &QWebSocket::disconnected, socket, &QObject::deleteLater);
        socket->close();
        return;
    }
    if (socket->state() != QAbstractSocket::UnconnectedState)
        socket->abort();
    socket->deleteLater();
}

void DecentScaleWifi::onConnected() {
    const QString peerIp   = m_socket ? m_socket->peerAddress().toString() : QString();
    const quint16 peerPort = m_socket ? m_socket->peerPort() : 0;
    const QString localIp  = m_socket ? m_socket->localAddress().toString() : QString();
    const quint16 localPort = m_socket ? m_socket->localPort() : 0;
    // The local address names the egress interface on a multi-homed host
    // (wired + WiFi on one subnet) — needed to diagnose a wrong-interface connect.
    m_wsHandshakeDone = true;
    WIFI_INFO(QString("WebSocket connected — peer=%1:%2 local=%3:%4")
             .arg(peerIp).arg(peerPort).arg(localIp).arg(localPort));
    setConnected(true);

    // The WS firmware never pushes status unsolicited; sendKeepAlive() polls it.
    send(QStringLiteral("rate 10k"));
    send(QStringLiteral("events on"));
    send(QStringLiteral("status"));
    m_ticksSinceBatteryPoll = 0;
    // Required after the DE1-sleep keepScaleOn=true path, which sent only
    // disableLcd() before closing — hence not a full wake().
    if (!displayHeldOff())
        send(QStringLiteral("display on"));
}

void DecentScaleWifi::onDisconnected() {
    if (m_recognitionTimer) m_recognitionTimer->stop();
    m_ticksSinceBatteryPoll = 0;

    // A genuine transport error reads "(unexpected)" regardless of any shutdown
    // flag. closeCode() is no abnormality signal: Qt sets it only on a received
    // close frame, so on an abnormal drop it is stale/default (1000), never 1006.
    //
    // The handshake check comes first: a FAILED CONNECT arrives here too (see
    // m_wsHandshakeDone), before errorOccurred. It logs at DEBUG — the WARN
    // that follows carries the reason.
    //
    // Handed to the base class only right before setConnected(false): the
    // hostname-fallback branch returns without that call, so setting the flag
    // earlier would leave it armed and log the NEXT genuine drop as expected.
    bool expectedClose = false;

    QString disconnectLog;
    if (!m_wsHandshakeDone) {
        WIFI_LOG(QStringLiteral("Connect attempt ended without a WebSocket handshake"));
        // Falls through: the fallback and reconnect paths still run.
    } else if (!m_lastPowerEventReason.isEmpty()) {
        expectedClose = true;
        disconnectLog = QStringLiteral("WebSocket disconnected (expected) — scale power-off: ")
                        + m_lastPowerEventReason;
    } else if (m_socketErrorThisConnect) {
        disconnectLog = QStringLiteral("WebSocket disconnected (unexpected) — transport error: ")
                        + m_lastSocketErrorString;
    } else if (m_userInitiatedShutdown) {
        expectedClose = true;
        disconnectLog = QStringLiteral("WebSocket disconnected (expected)");
    } else {
        const int closeCode = m_socket ? static_cast<int>(m_socket->closeCode()) : -1;
        const QString closeReason = m_socket ? m_socket->closeReason() : QString();
        disconnectLog = QString("WebSocket disconnected (unexpected) — peer close (code %1").arg(closeCode);
        if (!closeReason.isEmpty())
            disconnectLog += QString(", reason=\"%1\"").arg(closeReason);
        disconnectLog += QStringLiteral(")");
    }
    // Empty only on the failed-connect branch, which logged its own line above.
    if (!disconnectLog.isEmpty())
        WIFI_INFO(disconnectLog);

    // Deferred here until the socket has fully closed.
    if (m_pendingHostnameFallback) {
        m_pendingHostnameFallback = false;
        m_userInitiatedShutdown = false;
        // setConnected(false) is skipped: the cycle is still in progress.
        // attemptHostname() rather than the bare ".local" name, which Qt can't
        // resolve on Android.
        attemptHostname();
        return;
    }

    if (expectedClose)
        markExpectedDisconnect();
    setConnected(false);

    if (!m_firmwareVersion.isEmpty()) {
        m_firmwareVersion.clear();
        emit firmwareVersionChanged();
    }
    m_loggedProtoVersion = -1;
    m_loggedFrameShapes.clear();
    m_awaitingFirmwareUpdateAck = false;
    m_lastPowerEventReason.clear();
    m_userInitiatedShutdown = false;

    // Reconnect is owned by main.cpp's scaleReconnectTimer; a second path in
    // the driver would race it.
}

void DecentScaleWifi::onTextMessageReceived(const QString& message) {
    const QByteArray bytes = message.toUtf8();
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        WIFI_LOG(QStringLiteral("dropping malformed frame: %1").arg(err.errorString()));
        return;
    }
    const QJsonObject obj = doc.object();

    // A snapshot is a frame with NO "type" (openscale WS README). Status frames
    // also carry "grams", so never key on that.
    const QString type = obj.value(QStringLiteral("type")).toString();
    if (type.isEmpty()) {
        handleSnapshotFrame(obj);
        return;
    }

    // Consumed by the next TYPED frame (see m_awaitingFirmwareUpdateAck).
    const bool awaitingFirmwareUpdateAck = m_awaitingFirmwareUpdateAck;
    m_awaitingFirmwareUpdateAck = false;

    if (!m_loggedFrameShapes.contains(type)) {
        m_loggedFrameShapes.insert(type);
        WIFI_LOG(QString("First '%1' frame this connect: %2")
                 .arg(type, QString::fromUtf8(bytes.left(200))));
    }

    if (type == QStringLiteral("status")) {
        handleStatusFrame(obj);
    } else if (type == QStringLiteral("button")) {
        handleButtonFrame(obj);
    } else if (type == QStringLiteral("power")) {
        handlePowerFrame(obj);
    } else if (type == QStringLiteral("rate")) {
        handleRateFrame(obj);
    }
    // The only machine-readable refusal: checks after an update is accepted
    // (eligibility, signature, rollback) happen after the scale closed its
    // WebSocket clients. Warn unconditionally — the sampler above logs one frame
    // per TYPE, so an earlier error frame would hide a refused update.
    else if (type == QStringLiteral("error")) {
        const QString errorCode = obj.value(QStringLiteral("code")).toString();
        const QString errorMessage = obj.value(QStringLiteral("message")).toString();
        WIFI_WARN(QString("Scale reported error '%1': %2").arg(errorCode, errorMessage));
        if (awaitingFirmwareUpdateAck) {
            emit firmwareUpdateRejected(errorMessage.isEmpty() ? errorCode : errorMessage);
        }
    }
}

void DecentScaleWifi::handleSnapshotFrame(const QJsonObject& obj) {
    const QJsonValue grams = obj.value(QStringLiteral("grams"));
    if (!grams.isDouble()) return;
    onRecognizedAsHds();
    setWeight(grams.toDouble());
}

void DecentScaleWifi::handleStatusFrame(const QJsonObject& obj) {
    onRecognizedAsHds();

    const QJsonValue batt = obj.value(QStringLiteral("battery_percent"));
    if (batt.isDouble()) {
        const int pct = std::clamp(batt.toInt(), 0, 100);
        setBatteryLevel(pct);
    }
    const QJsonValue charging = obj.value(QStringLiteral("charging"));
    if (charging.isBool()) {
        setCharging(charging.toBool());
    }

    const QJsonValue fwv = obj.value(QStringLiteral("firmware_version"));
    if (fwv.isString()) {
        const QString reported = fwv.toString();
        // The discovery list's normaliser: the same string arrives on the mDNS
        // TXT `fw` key. A prerelease suffix stays; HdsFirmwareCatalog::parseVersion
        // ignores it, as the firmware's comparator does.
        const QString version = WifiScaleResultUtil::normalizeFirmwareVersion(reported);
        if (!version.isEmpty() && m_firmwareVersion != version) {
            if (m_firmwareVersion.isEmpty()) {
                WIFI_LOG(QString("Firmware version: %1 (reported '%2')").arg(version, reported));
            } else {
                WIFI_WARN(QString("Firmware version changed mid-connect: %1 -> %2")
                          .arg(m_firmwareVersion, version));
            }
            m_firmwareVersion = version;
            // Also drives supportsFirmwareUpdate and the Update action's availability.
            emit firmwareVersionChanged();
        }
    }

    const QJsonValue pv = obj.value(QStringLiteral("protocol_version"));
    if (pv.isDouble()) {
        const int v = pv.toInt();
        if (v != m_loggedProtoVersion) {
            m_loggedProtoVersion = v;
            WIFI_LOG(QString("Protocol version: %1").arg(v));
        }
    }
}

void DecentScaleWifi::handleButtonFrame(const QJsonObject& obj) {
    const int buttonNumber = obj.value(QStringLiteral("button_number")).toInt(0);
    const int pressCode    = obj.value(QStringLiteral("press_code")).toInt(0);
    if (buttonNumber == 0 || pressCode == 0) return;
    emit buttonPressed(encodeButton(buttonNumber, pressCode));
}

void DecentScaleWifi::handlePowerFrame(const QJsonObject& obj) {
    const QString event   = obj.value(QStringLiteral("event")).toString();
    const QString reason  = obj.value(QStringLiteral("reason")).toString();
    const int reasonCode  = obj.value(QStringLiteral("reason_code")).toInt(-1);
    if (event != QStringLiteral("power_off")) return;

    // With neither reason nor code, marking the disconnect "expected" could
    // hide a real failure.
    if (reason.isEmpty() && reasonCode == -1) {
        WIFI_WARN("Malformed power_off frame (no reason or reason_code) — "
                  "treating as unexpected disconnect");
        return;
    }

    m_lastPowerEventReason = reason;
    m_userInitiatedShutdown = true;
    const QString reasonText = reason.isEmpty()
        ? QString("code %1").arg(reasonCode)
        : reason;

    // No dialog either way: the "Scale Disconnected" notice after reconnect
    // gives up is the user-facing signal.
    if (m_powerOffInitiatedByApp) {
        m_powerOffInitiatedByApp = false;
        WIFI_INFO(QString("Scale shut down: %1 (code %2) — app-initiated")
                 .arg(reasonText).arg(reasonCode));
        return;
    }

    WIFI_WARN(QString("Scale shut down: %1 (code %2)").arg(reasonText).arg(reasonCode));
}

void DecentScaleWifi::handleRateFrame(const QJsonObject& obj) {
    const int hz = obj.value(QStringLiteral("hz")).toInt(0);
    const int intervalMs = obj.value(QStringLiteral("interval_ms")).toInt(0);
    WIFI_LOG(QString("Rate acknowledged: %1 Hz (interval %2 ms)").arg(hz).arg(intervalMs));
}

void DecentScaleWifi::onRecognizedAsHds() {
    if (m_recognized) return;
    m_recognized = true;
    m_recognitionTimer->stop();
    // Here, not in onConnected: a bare WS upgrade doesn't prove we reached the scale.
    m_retryShouldReresolve = false;

    if (m_socket) {
        m_lastRecognizedUrl = m_socket->requestUrl();
        m_lastRecognizedUrl.setHost(m_socket->peerAddress().toString());
    }

    // Only a direct hostname dial caches here; the resolve paths already
    // persist the IP they dial.
    if (m_currentTargetIsHostname && m_ipCacheUpdate) {
        const QString peerIp = m_socket ? m_socket->peerAddress().toString() : QString();
        if (!peerIp.isEmpty() && peerIp != m_hostname) {
            WIFI_LOG(QString("Caching peer IP %1 for %2").arg(peerIp, m_hostname));
            m_ipCacheUpdate(m_hostname, peerIp);
        }
    }

    emit recognizedAsHds();
}

void DecentScaleWifi::onRecognitionTimeout() {
    // WARN only when a peer answered and was not an HDS. Silence is DEBUG: the
    // fallback below follows, and the attempt's own outcome is the line to read.
    const QString noFrame = QString("No recognizable HDS frame within %1 ms from %2")
                                .arg(kRecognitionTimeoutMs).arg(m_currentTarget);
    if (m_wsHandshakeDone)
        WIFI_WARN(noFrame);
    else
        WIFI_LOG(noFrame + QStringLiteral(" (nothing answered)"));

    // Cached IP failed validation → fall back to the hostname. EVICT only if a
    // peer answered (completed handshake) and was not an HDS — DHCP reassigned
    // it, or it was typed wrong. Silence says nothing about the address: it is
    // what a rebooting or asleep scale looks like, and mDNS silence is common
    // (a single query goes unanswered 25-60% of the time on an ordinary LAN,
    // for every host — docs/WIFI_SCALE_MDNS.md). Do not re-derive a mechanism
    // here; the doc records the refuted ones.
    const bool peerAnswered = m_wsHandshakeDone;
    if (!m_currentTargetIsHostname && !m_triedHostnameFallback) {
        if (peerAnswered) {
            WIFI_LOG(QString("Cached IP %1 answered but did not validate as HDS — evicting cache "
                             "and falling back to hostname %2")
                     .arg(m_currentTarget, m_hostname));
            if (m_ipCacheUpdate) m_ipCacheUpdate(m_hostname, QString());
        } else {
            WIFI_LOG(QString("Cached IP %1 did not answer — keeping it and falling back to "
                             "hostname %2")
                     .arg(m_currentTarget, m_hostname));
        }
        // onDisconnected runs the fallback once the close completes.
        m_pendingHostnameFallback = true;
        m_userInitiatedShutdown = true;
        // abort(), not close(): queued handshake writes would flush against a
        // half-open socket ("QNativeSocketEngine::write() was not called in
        // ConnectedState").
        m_socket->abort();
        return;
    }

    // Give up THIS attempt, without a modal: BLEManager's onScaleConnectionTimeout
    // is the saved-scale backstop (#1253). For a MANUAL entry that timer already
    // stopped at WS-connect, so recognitionFailed routes the failure to the
    // dialog (#1281).
    WIFI_WARN(QStringLiteral("WiFi scale did not respond as HDS — giving up this attempt"));
    // State first: the slot (main.cpp) synchronously reaches
    // physicalScale.reset(), destroying `this` inside the emit.
    m_userInitiatedShutdown = true;  // mark expected; reconnect owned by main.cpp
    m_socket->abort();
    emit recognitionFailed();  // MUST be last
}

int DecentScaleWifi::encodeButton(int buttonNumber, int pressCode) {
    return kWifiButtonFlag | ((buttonNumber & 0xF) << 8) | (pressCode & 0xFF);
}

bool DecentScaleWifi::isTransientTransportError(QAbstractSocket::SocketError err) {
    // Mapping verified against Qt 6.11.1 (qtbase/src/network/socket/
    // qnativesocketengine_unix.cpp, nativeConnect's errno switch). Re-check on a
    // Qt upgrade — this classification is only as good as that switch, and the
    // enum names do NOT tell you which errno values land where.
    switch (err) {
    // nativeConnect maps EHOSTUNREACH, ENETUNREACH and ETIMEDOUT all here, so
    // "nothing answered" arrives as NetworkError in every shape — including the
    // sub-millisecond failure from a cached negative route. Do not name a cause
    // here (see docs/WIFI_SCALE_MDNS.md); the handling depends on none.
    //
    // EHOSTDOWN is NOT in that switch: it becomes UnknownSocketError and so is
    // non-transient. A Qt gap — revisit if a platform produces it for a
    // sleeping scale.
    case QAbstractSocket::NetworkError:
    // Not from nativeConnect, but reachable from the waitFor* paths.
    case QAbstractSocket::SocketTimeoutError:
        return true;
    default:
        // HostNotFoundError is NOT transient: it only reaches onError from a
        // bare-hostname dial (".local" is resolved out-of-band), which the
        // eviction branch already excludes. Marking it transient would only
        // suppress the manual "Add WiFi Scale" failure dialog for a typo.
        //
        // ConnectionRefusedError USUALLY means a host refused the port — DHCP
        // reassignment. Not airtight (a firewall REJECT, Qt's EINVAL mapping, a
        // rebooting ESP32 before its server binds), but eviction self-heals via
        // the hostname fallback at the cost of one extra resolve.
        return false;
    }
}

bool DecentScaleWifi::send(const QString& text) {
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState) {
        // Qt would drop it silently (0 bytes, no signal). Most seen at app exit
        // after the DE1-sleep handler began a graceful close.
        WIFI_WARN(QStringLiteral("send() dropped — socket not connected: %1")
                  .arg(text.left(80)));
        return false;
    }
    m_socket->sendTextMessage(text);
    return true;
}

void DecentScaleWifi::tare()       { send(QStringLiteral("tare")); }
void DecentScaleWifi::startTimer() { send(QStringLiteral("timer start")); }
void DecentScaleWifi::stopTimer()  { send(QStringLiteral("timer stop")); }
void DecentScaleWifi::resetTimer() { send(QStringLiteral("timer reset")); }
void DecentScaleWifi::disableLcd() { send(QStringLiteral("display off")); }

void DecentScaleWifi::startFirmwareUpdate(const QString& targetVersion) {
    if (!supportsFirmwareUpdate()) {
        WIFI_WARN(DecentScaleProtocol::firmwareUpdateUnknownVersionMessage());
        return;
    }
    // A bare "wifi_update" starts the scale's own picker (openscale
    // include/websocket.h). Canonical form: the scale's parser requires three
    // numeric components and nothing after them.
    const auto components = HdsFirmwareCatalog::parseVersion(targetVersion);
    if (!components) {
        WIFI_WARN(DecentScaleProtocol::firmwareUpdateBadTargetMessage(targetVersion));
        return;
    }
    WIFI_INFO(DecentScaleProtocol::firmwareUpdateStartingMessage(targetVersion));
    if (send(QStringLiteral("wifi_update %1").arg(HdsFirmwareCatalog::canonicalVersion(*components)))) {
        m_awaitingFirmwareUpdateAck = true;
    } else {
        // Otherwise the controller would flip to "update requested" falsely.
        emit firmwareUpdateRejected(QStringLiteral("not connected — nothing was sent"));
    }
}

void DecentScaleWifi::wake() {
    // Order: restore sensors/loop first, then OLED.
    send(QStringLiteral("soft_sleep off"));
    send(QStringLiteral("display on"));
}

void DecentScaleWifi::sleep() {
    // Firmware power off — the WS analog of BT's `0A 02 00`; the button wakes
    // it. Not `soft_sleep on`: the ESP32 radio left active drains a
    // battery-only HDS. Flag set BEFORE the send, in case the echo is ever
    // delivered synchronously.
    m_powerOffInitiatedByApp = true;
    const bool sent = send(QStringLiteral("{\"command\":\"power\",\"action\":\"off\"}"));
    if (!sent) {
        // sleepCompleted is still emitted below (the app-exit waitLoop and
        // DE1-sleep handler wait on it); warn so the drop isn't masked. No echo
        // will come, so clear the latch lest it hide a real power_off.
        m_powerOffInitiatedByApp = false;
        WIFI_WARN("sleep(): power-off command not delivered (socket not connected)");
    }
    // The WS analog of BT's characteristicWritten ack is send() returning.
    emit sleepCompleted();
}

void DecentScaleWifi::sendKeepAlive() {
    // Liveness is TCP keepalive's job; the base-class 30 s tick only drives
    // the ~4 min `status` battery poll.
    if (++m_ticksSinceBatteryPoll >= kBatteryPollKeepAliveTicks) {
        m_ticksSinceBatteryPoll = 0;
        send(QStringLiteral("status"));
    }
}

void DecentScaleWifi::onError() {
    const QAbstractSocket::SocketError err = m_socket
        ? m_socket->error() : QAbstractSocket::UnknownSocketError;
    const QString errStr = m_socket ? m_socket->errorString() : QStringLiteral("<no socket>");
    // The local address (set even on a failed connect) exposes a wrong-interface
    // egress on a multi-homed host.
    const QString localIp = m_socket ? m_socket->localAddress().toString() : QString();
    // The source decides the diagnosis (see m_targetSource).
    const QString errorLine =
        QString("WebSocket error: %1 (code %2) — target=%3 (%4) local=%5")
            .arg(errStr).arg(static_cast<int>(err))
            .arg(m_currentTarget,
                 m_targetSource.isEmpty() ? QStringLiteral("source unrecorded") : m_targetSource,
                 localIp.isEmpty() ? QStringLiteral("<unbound>") : localIp);
    // THE line a dead reconnect ladder repeats every cycle, so it is budgeted.
    if (m_repeatFailureSink)
        m_repeatFailureSink(errorLine, /*warn=*/true);
    else
        WIFI_WARN(errorLine);

    // 503: the client cap is briefly saturated. An expected refusal, not a
    // transport error, and the cache is good; no modal.
    if (errStr.contains(QStringLiteral("503"))) {
        m_userInitiatedShutdown = true;
        return;
    }

    // Our own abort()/close() can surface here too; that is not a transport failure.
    if (!m_userInitiatedShutdown) {
        m_socketErrorThisConnect = true;
        m_lastSocketErrorString = errStr;
    }

    // NOTHING answered: no evidence against the address. Keep the cache, leave
    // the hostname fallback unspent, and end the attempt for main.cpp's
    // scaleReconnectTimer. An immediate re-dial (~45 ms later) lands in the
    // same unreachability window; only the backoff loop outlasts it.
    if (isTransientTransportError(err)) {
        WIFI_LOG(QString("Transient transport error on %1 (%2) — cached IP retained, "
                         "retry deferred to the app-level reconnect loop")
                 .arg(m_currentTarget, errStr));
        m_retryShouldReresolve = true;
        m_recognitionTimer->stop();
        // Not m_userInitiatedShutdown: this must still log as an abnormal drop.
        return;
    }

    // A peer DID answer but isn't an HDS (403, RST, protocol error): evict and
    // fall back to the hostname. A poisoned IP typically fails at the
    // handshake — a home router answers ws://192.168.1.1/snapshot with HTTP
    // 403 — and onDisconnected stops the recognition timer, so without this
    // the attempt dead-ends. A drop after recognition (a reset, a dead
    // battery) proves nothing against an address the scale answered on.
    const bool cachedIpAttempt = !m_currentTargetIsHostname
                              && !m_triedHostnameFallback
                              && !m_pendingHostnameFallback
                              && !m_recognized;
    if (cachedIpAttempt) {
        WIFI_LOG(QString("Cached IP %1 answered but is not an HDS (%2) — evicting cache "
                         "and falling back to hostname %3")
                 .arg(m_currentTarget, errStr, m_hostname));
        if (m_ipCacheUpdate) m_ipCacheUpdate(m_hostname, QString());
        m_userInitiatedShutdown = true;
        m_recognitionTimer->stop();

        if (m_socket && m_socket->state() != QAbstractSocket::UnconnectedState) {
            // onDisconnected runs the fallback once the abort completes.
            m_pendingHostnameFallback = true;
            m_socket->abort();
        } else {
            // onDisconnected already ran without the flag; dial the fallback
            // ourselves, queued so signal handlers stay re-entrant-safe.
            QMetaObject::invokeMethod(this,
                [this, generation = m_resolveGeneration]() {
                    if (generation == m_resolveGeneration)  // not superseded by a connect or disconnect
                        attemptHostname();
                },
                Qt::QueuedConnection);
        }
    }
}
