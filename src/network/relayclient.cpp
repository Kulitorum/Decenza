#include "core/diagnosticlogging.h"
#include "core/logcollapse.h"
#include "core/settings_app.h"
#include "relayclient.h"
#include "network/screencaptureservice.h"
#include "../ble/de1device.h"
#include "../machine/machinestate.h"
#include "../core/settings.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSysInfo>
#include <QQuickWindow>

static constexpr int kReconnectBaseMs = 5000;
static constexpr int kReconnectMaxMs = 60000;
static constexpr int kPingIntervalMs = 5 * 60 * 1000;  // 5 minutes
static constexpr int kStatusPushIntervalMs = 5000;      // 5 seconds
// Tear down screen capture if the phone goes silent for this long. Explicit
// touches and relay commands count as activity. The phone will eventually send
// a "keepalive" relay_command at ~10s cadence once DecenzaPocket implements it;
// until then, idle viewing without touches is cut off at 30 s.
static constexpr int kRemoteActivityTimeoutMs = 30000;
static const QString kRelayUrl = QStringLiteral("wss://ws.decenza.coffee");

RelayClient::RelayClient(DE1Device* device, MachineState* machineState,
                         Settings* settings, QObject* parent)
    : QObject(parent)
    , m_device(device)
    , m_machineState(machineState)
    , m_settings(settings)
    , m_relayUrl(kRelayUrl)
{
    connect(&m_socket, &QWebSocket::connected, this, &RelayClient::onConnected);
    connect(&m_socket, &QWebSocket::disconnected, this, &RelayClient::onDisconnected);
    connect(&m_socket, &QWebSocket::textMessageReceived, this, &RelayClient::onTextMessageReceived);
    connect(&m_socket, &QWebSocket::binaryMessageReceived, this, &RelayClient::onBinaryMessageReceived);

    m_reconnectTimer.setSingleShot(true);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &RelayClient::onReconnectTimer);

    connect(&m_pingTimer, &QTimer::timeout, this, &RelayClient::onPingTimer);

    connect(&m_statusPushTimer, &QTimer::timeout, this, &RelayClient::pushStatus);

    m_remoteActivityTimer.setSingleShot(true);
    connect(&m_remoteActivityTimer, &QTimer::timeout,
            this, &RelayClient::onRemoteActivityTimeout);

    // Trigger immediate status push on state changes
    if (m_device) {
        connect(m_device, &DE1Device::stateChanged, this, &RelayClient::onStateChanged);
    }
    if (m_machineState) {
        connect(m_machineState, &MachineState::phaseChanged, this, &RelayClient::onStateChanged);
    }
}

RelayClient::~RelayClient() = default;

bool RelayClient::isConnected() const
{
    return m_socket.state() == QAbstractSocket::ConnectedState;
}

void RelayClient::setEnabled(bool enabled)
{
    if (m_enabled == enabled)
        return;

    m_enabled = enabled;
    emit enabledChanged();

    if (m_enabled) {
        QString token = m_settings ? m_settings->app()->pocketPairingToken() : QString();
        if (!token.isEmpty()) {
            connectToRelay();
        } else {
            DIAG_DEBUG(NETWORK, "RelayClient") << "Enabled but no pairing token set";
        }
    } else {
        m_reconnectTimer.stop();
        m_pingTimer.stop();
        m_statusPushTimer.stop();
        m_remoteActivityTimer.stop();
        m_reconnectAttempts = 0;
        // Ends the offline run, so after re-enabling the first failure prints again.
        m_reconnectLog.flush(QStringLiteral("reconnect"), QDateTime::currentMSecsSinceEpoch());
        // Destroy capture service synchronously BEFORE closing the socket.
        // m_socket.close() is async — onDisconnected() fires later, but by then
        // the capture timer may have already fired grabWindow() during a nested
        // event loop (e.g. the BLE drain wait in aboutToQuit), deadlocking the
        // render thread on Android.
        m_captureService.reset();
        if (m_socket.state() != QAbstractSocket::UnconnectedState) {
            m_socket.close();
        }
    }
}

void RelayClient::shutdown()
{
    // Unconditional teardown for app exit — works even if setEnabled(false) is a
    // no-op (already disabled). Destroys capture service synchronously and aborts
    // the socket immediately (no close handshake) so no async work remains that
    // could fire during BLE drain wait or stack unwinding.
    m_captureService.reset();
    m_reconnectTimer.stop();
    m_pingTimer.stop();
    m_statusPushTimer.stop();
    m_remoteActivityTimer.stop();
    m_enabled = false;
    m_socket.abort();
}

void RelayClient::connectToRelay()
{
    if (!m_enabled || !m_settings)
        return;

    QString deviceId = m_settings->app()->deviceId();
    if (deviceId.isEmpty()) {
        DIAG_WARN(NETWORK, "RelayClient") << "No device ID available";
        return;
    }

    QUrl url = m_relayUrl;
    url.setQuery(QStringLiteral("device_id=") + deviceId + QStringLiteral("&role=device"));
    m_socket.open(url);
}

void RelayClient::onConnected()
{
    const LogCollapse::Collapsed failed =
        m_reconnectLog.flush(QStringLiteral("reconnect"), QDateTime::currentMSecsSinceEpoch());
    if (failed.suppressed > 0)
        DIAG_DEBUG(NETWORK, "RelayClient").noquote()
            << QStringLiteral("WebSocket connected after %1 more failed attempt(s) over %2 s")
                   .arg(failed.suppressed).arg(failed.spanMs / 1000);
    else
        DIAG_DEBUG(NETWORK, "RelayClient") << "WebSocket connected";
    m_reconnectAttempts = 0;
    m_controllerCount = -1;

    // Send register message
    QJsonObject msg;
    msg["action"] = QStringLiteral("register");
    msg["device_id"] = m_settings ? m_settings->app()->deviceId() : QString();
    msg["role"] = QStringLiteral("device");
    msg["pairing_token"] = m_settings ? m_settings->app()->pocketPairingToken() : QString();
    m_socket.sendTextMessage(QString::fromUtf8(QJsonDocument(msg).toJson(QJsonDocument::Compact)));

    // Start ping timer
    m_pingTimer.start(kPingIntervalMs);

    // Start status push timer
    m_statusPushTimer.start(kStatusPushIntervalMs);

    // Push initial status
    m_lastStatusJson.clear();
    pushStatus();

    emit connectedChanged();
}

void RelayClient::onDisconnected()
{
    const QString captureNote = m_captureService ? QStringLiteral(" (screen capture ended)") : QString();
    m_pingTimer.stop();
    m_statusPushTimer.stop();
    m_remoteActivityTimer.stop();
    m_captureService.reset();
    emit connectedChanged();

    if (m_enabled) {
        // Exponential backoff: 5s, 10s, 20s, 40s, max 60s. The shift is capped
        // because the attempt count keeps growing while offline, and an
        // unbounded one overflowed into negative delays (#1965).
        const int delayMs = qMin(kReconnectBaseMs << qMin(m_reconnectAttempts, 4), kReconnectMaxMs);
        m_reconnectAttempts++;
        // Changes-only: offline, this repeats unchanged every minute.
        const QString text = QStringLiteral("WebSocket disconnected%1 — reconnecting in %2 ms")
                                 .arg(captureNote).arg(delayMs);
        LogCollapse::Collapsed collapsed;
        if (m_reconnectLog.shouldLog(QStringLiteral("reconnect"), text,
                                     QDateTime::currentMSecsSinceEpoch(), &collapsed))
            DIAG_DEBUG(NETWORK, "RelayClient").noquote() << text + LogCollapse::suffix(collapsed);
        m_reconnectTimer.start(delayMs);
    } else {
        DIAG_DEBUG(NETWORK, "RelayClient").noquote() << "WebSocket disconnected" + captureNote;
    }
}

void RelayClient::onTextMessageReceived(const QString& message)
{
    QJsonDocument doc = QJsonDocument::fromJson(message.toUtf8());
    if (!doc.isObject())
        return;

    QJsonObject obj = doc.object();
    QString type = obj["type"].toString();

    if (type == "relay_command") {
        QString commandId = obj["command_id"].toString();
        QString command = obj["command"].toString();
        DIAG_DEBUG(NETWORK, "RelayClient") << "relay_command received:" << command
                 << "id:" << commandId;
        // Treat any phone-originated command as activity. Reset BEFORE running
        // the handler so that handlers which start the timer (start_remote)
        // overwrite this value with a fresh full-window restart.
        noteRemoteActivity();
        handleCommand(commandId, command);
    } else if (type == "controllers") {
        onControllerCount(obj["count"].toInt(-1));
    } else if (type == "registered") {
        DIAG_DEBUG(NETWORK, "RelayClient") << "Successfully registered with relay";
    } else if (type == "binary_relay") {
        // Decode base64 data and handle as binary. noteRemoteActivity() runs
        // inside onBinaryMessageReceived only for type 0x02 when capture is active.
        QByteArray binaryData = QByteArray::fromBase64(obj["data"].toString().toLatin1());
        onBinaryMessageReceived(binaryData);
    } else if (type != QLatin1String("pong")) {  // pong answers onPingTimer: nothing to report
        DIAG_DEBUG(NETWORK, "RelayClient") << "Received message type:" << type;
    }
}

void RelayClient::onControllerCount(int count)
{
    if (count < 0)
        return;
    if (count != m_controllerCount)
        DIAG_DEBUG(NETWORK, "RelayClient") << "Phones watching:" << count;
    const bool wasWatched = m_controllerCount != 0;
    m_controllerCount = count;
    if (count == 0) {
        // Nobody to forward to; pushStatus() now sends only isAwake changes.
        m_statusPushTimer.stop();
    } else {
        if (!m_statusPushTimer.isActive())
            m_statusPushTimer.start(kStatusPushIntervalMs);
        if (!wasWatched) {
            m_lastStatusJson.clear();
            pushStatus();
        }
    }
}

void RelayClient::onStateChanged()
{
    // Trigger an immediate status push on state change
    if (isConnected()) {
        pushStatus();
    }
}

void RelayClient::onReconnectTimer()
{
    if (m_enabled) {
        connectToRelay();
    }
}

void RelayClient::onPingTimer()
{
    if (isConnected()) {
        QJsonObject msg;
        msg["action"] = QStringLiteral("ping");
        m_socket.sendTextMessage(QString::fromUtf8(QJsonDocument(msg).toJson(QJsonDocument::Compact)));
    }
}

void RelayClient::handleCommand(const QString& commandId, const QString& command)
{
    if (command == "wake") {
        if (m_device) m_device->wakeUp();
    } else if (command == "sleep") {
        if (m_device) m_device->goToSleep();
    } else if (command == "status") {
        // Controller just connected and needs current state — clear dedup
        // cache so the next pushStatus() actually sends.
        m_lastStatusJson.clear();
        pushStatus();
    } else if (command == "start_remote") {
        if (!m_window) {
            DIAG_WARN(NETWORK, "RelayClient") << "start_remote ignored — window not yet wired";
        } else if (m_captureService) {
            DIAG_DEBUG(NETWORK, "RelayClient") << "start_remote ignored — capture already active";
            m_remoteActivityTimer.start(kRemoteActivityTimeoutMs);
        } else {
            DIAG_DEBUG(NETWORK, "RelayClient") << "start_remote — creating ScreenCaptureService";
            double scale = 0.5;
            m_captureService = std::make_unique<ScreenCaptureService>(m_window, &m_socket, scale);
            m_remoteActivityTimer.start(kRemoteActivityTimeoutMs);
        }
    } else if (command == "stop_remote") {
        const bool wasActive = static_cast<bool>(m_captureService);
        DIAG_DEBUG(NETWORK, "RelayClient") << "stop_remote — wasActive=" << wasActive;
        m_captureService.reset();
        m_remoteActivityTimer.stop();
    } else if (command == "keepalive") {
        // No-op. The activity bump already happened in onTextMessageReceived.
        // Skip the command_response below to keep the channel quiet.
        return;
    } else {
        DIAG_DEBUG(NETWORK, "RelayClient") << "Unknown command:" << command;
    }

    // Send response
    QJsonObject msg;
    msg["action"] = QStringLiteral("command_response");
    msg["command_id"] = commandId;
    msg["success"] = true;
    msg["data"] = buildStatusJson();
    m_socket.sendTextMessage(QString::fromUtf8(QJsonDocument(msg).toJson(QJsonDocument::Compact)));
}

void RelayClient::pushStatus()
{
    if (!isConnected())
        return;

    QJsonObject status = buildStatusJson();
    // With no phone watching, the relay still needs isAwake changes: it caches
    // them for GET /v1/device-state and sends the wake/sleep push notification
    // (decenza-shotmap wsMessage.ts, case 'status_push').
    if (m_controllerCount == 0 && status.value("isAwake") == m_lastPushedAwake)
        return;
    QString statusJson = QString::fromUtf8(QJsonDocument(status).toJson(QJsonDocument::Compact));

    // Deduplicate: only send if changed
    if (statusJson == m_lastStatusJson)
        return;

    m_lastStatusJson = statusJson;
    m_lastPushedAwake = status.value("isAwake");

    QJsonObject msg;
    msg["action"] = QStringLiteral("status_push");
    // Flatten status fields into the message
    for (auto it = status.begin(); it != status.end(); ++it) {
        msg[it.key()] = it.value();
    }
    m_socket.sendTextMessage(QString::fromUtf8(QJsonDocument(msg).toJson(QJsonDocument::Compact)));
}

QJsonObject RelayClient::buildStatusJson() const
{
    QJsonObject status;
    if (m_device) {
        status["connected"] = m_device->isConnected();
        status["state"] = m_device->stateString();
        status["temperature"] = m_device->temperature();
        status["goalTemperature"] = m_device->goalTemperature();
        status["waterLevelMl"] = m_device->waterLevelMl();
        bool isAwake = m_device->isConnected() &&
                      (m_device->state() != DE1::State::Sleep &&
                       m_device->state() != DE1::State::GoingToSleep);
        status["isAwake"] = isAwake;
    }
    if (m_machineState) {
        status["phase"] = m_machineState->phaseString();
        status["isHeating"] = m_machineState->isHeating();
        status["isReady"] = m_machineState->isReady();
    }
    return status;
}

void RelayClient::setWindow(QQuickWindow* window) { m_window = window; }

void RelayClient::onBinaryMessageReceived(const QByteArray& data)
{
    if (data.isEmpty()) return;
    quint8 type = static_cast<quint8>(data[0]);
    if (type == 0x02 && m_captureService) {
        noteRemoteActivity();
        m_captureService->handleTouchEvent(data);
    }
}

void RelayClient::noteRemoteActivity()
{
    if (m_captureService) {
        // Restarts the single-shot timer if already running.
        m_remoteActivityTimer.start(kRemoteActivityTimeoutMs);
    }
}

void RelayClient::onRemoteActivityTimeout()
{
    DIAG_WARN(NETWORK, "RelayClient") << "no remote activity for" << kRemoteActivityTimeoutMs
               << "ms — tearing down ScreenCaptureService";
    m_captureService.reset();
}
