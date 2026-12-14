#include "de1device.h"
#include "bledeviceid.h"
#include "de1logging.h"
#include "machine/sawlogging.h"
#include "../controllers/calibrationlogging.h"
#include "de1transport.h"
#include "bletransport.h"
#include "protocol/binarycodec.h"
#include "protocol/firmwarepackets.h"
#include "profile/profile.h"
#include "../core/settings_hardware.h"

#ifdef DECENZA_SIMULATOR
#include "../simulator/de1simulator.h"
#endif
#include <QBluetoothAddress>
#include <QDateTime>
#include <cmath>
#include <iterator>
#include <QDebug>

// Alias the shared DE1 helpers (src/ble/de1logging.h) — never copy a body.
// Tags sit inside the [DE1] marker, so one [DE1] search returns the whole machine.
#define DEVICE_LOG(msg)         DE1_LOG_TAGGED("Device", msg)
#define DEVICE_INFO(msg)        DE1_INFO_TAGGED("Device", msg)
#define DEVICE_WARN(msg)        DE1_WARN_TAGGED("Device", msg)
#define MMR_LOG(msg)            DE1_LOG_TAGGED("MMR", msg)
#define MMR_WARN(msg)           DE1_WARN_TAGGED("MMR", msg)
#define FW_LOG(msg)             DE1_LOG_TAGGED("Firmware", msg)
#define FW_WARN(msg)            DE1_WARN_TAGGED("Firmware", msg)
#define PHASE_LOG(msg)          DE1_LOG_TAGGED("Phase", msg)
#define WATER_LOG(msg)          DE1_LOG_TAGGED("WaterLevel", msg)
#define DESCALE_LOG(msg)        DE1_LOG_TAGGED("Descale", msg)
#define SHOTSETTINGS_LOG(msg)   DE1_LOG_TAGGED("ShotSettings", msg)
#include <QStringList>
#include <chrono>
#include <memory>
#include <utility>

namespace {
bool isSteamPurgeWrite(const QBluetoothUuid& uuid, const QByteArray& data)
{
    return uuid == DE1::Characteristic::REQUESTED_STATE && data.size() == 1
        && static_cast<uint8_t>(data[0]) == static_cast<uint8_t>(DE1::State::SteamRinse);
}

qint64 monotonicMsNow()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
}

DE1Device::DE1Device(QObject* parent)
    : QObject(parent)
{
    // A full upload is header + ~5–10 writes-with-response; past 10 s the link
    // is wedged, so fail rather than hang.
    m_uploadTimeoutTimer.setSingleShot(true);
    m_uploadTimeoutTimer.setInterval(10000);
    connect(&m_uploadTimeoutTimer, &QTimer::timeout, this, [this]() {
        finishProfileUpload(false, QStringLiteral("timeout waiting for write ACKs"));
    });

    m_mmrReadRetryTimer.setInterval(250);
    connect(&m_mmrReadRetryTimer, &QTimer::timeout, this, &DE1Device::checkMMRReadTimeouts);

    // A disconnect stops this, or the shot would fire on a reconnect the user
    // never asked to start a shot on.
    m_espressoSettleTimer.setSingleShot(true);
    connect(&m_espressoSettleTimer, &QTimer::timeout, this, [this]() {
        m_espressoStartDeferred = false;
        startEspresso();
    });
}

DE1Device::~DE1Device() {
    disconnect();
}

// -- Transport abstraction --

void DE1Device::setTransport(DE1Transport* transport) {
    if (m_transport != transport)
        m_steamPurgeRequest = SteamPurgeRequest::None;
    if (m_transport) {
        QObject::disconnect(m_transport, nullptr, this, nullptr);
    }

    bool wasConnected = isConnected();
    m_transport = transport;
    m_linkWasUp = m_transport && m_transport->isConnected();

    if (m_transport) {
        connect(m_transport, &DE1Transport::connected,
                this, &DE1Device::onTransportConnected);
        connect(m_transport, &DE1Transport::disconnected,
                this, &DE1Device::onTransportDisconnected);
        connect(m_transport, &DE1Transport::dataReceived,
                this, &DE1Device::onTransportDataReceived);
        connect(m_transport, &DE1Transport::writeAbandoned,
                this, &DE1Device::onWriteAbandoned);
        connect(m_transport, &DE1Transport::writeComplete,
                this, &DE1Device::onTransportWriteComplete);
        connect(m_transport, &DE1Transport::errorOccurred,
                this, &DE1Device::errorOccurred);
        connect(m_transport, &DE1Transport::de1LinkFault,
                this, &DE1Device::de1LinkFault);
    }

    if (wasConnected != isConnected()) {
        emit connectedChanged();
        emit guiEnabledChanged();
    }
}

QString DE1Device::serialNumber() const {
    if (m_simulationMode)
        return m_simulatedSerial.isEmpty() ? QString::fromLatin1(kSimulatedSerial) : m_simulatedSerial;
    if (m_serialNumber == 0) return QString();
    return QString::number(m_serialNumber);
}

void DE1Device::setSimulatedSerialNumber(const QString& serial) {
    const QString trimmed = serial.trimmed();
    if (trimmed == m_simulatedSerial) return;
    m_simulatedSerial = trimmed;
    DEVICE_INFO(QStringLiteral("Simulator serial for this run: %1")
                    .arg(trimmed.isEmpty() ? QString::fromLatin1(kSimulatedSerial) : trimmed));
    emit serialNumberChanged();
}

QString DE1Device::connectionType() const {
    if (m_simulationMode) return QStringLiteral("Simulation");
    if (!m_transport) return QString();
    return m_transport->transportName();
}

// -- Transport signal handlers --

void DE1Device::onTransportConnected() {
    // The one "machine usable" line; transports log only their own link terms.
    DEVICE_INFO(QStringLiteral("DE1 CONNECTED (%1)").arg(connectionType()));
    m_linkWasUp = true;
    m_connecting = false;
    emit connectingChanged();
    emit connectedChanged();
    emit guiEnabledChanged();

    // Wake the machine (Idle, as de1app does on connect) only when the app is
    // awake or a wake was asked for while the link was down; a reconnect alone
    // never wakes it (#1976). A sleep asked for while connecting wins. One still
    // Owed goes through goToSleep() so its urgent write jumps the initial reads
    // and the machine is asleep before its state is read; otherwise the
    // screensaver sees the pre-sleep state and bounces to the idle page.
    const ConnectSleep pendingSleep = m_connectSleep;
    m_connectSleep = ConnectSleep::None;
    const bool wakeOwed = m_wakeOwed;
    m_wakeOwed = false;
    switch (pendingSleep) {
    case ConnectSleep::None:
        if (m_appAsleep && !wakeOwed) {
            DEVICE_INFO(QStringLiteral("Connected while the app is asleep; leaving the machine asleep"));
            break;
        }
        if (wakeOwed)
            DEVICE_INFO(QStringLiteral("Connected; sending the wake requested while disconnected"));
        requestState(DE1::State::Idle);
        break;
    case ConnectSleep::Owed:
        DEVICE_INFO(QStringLiteral("Connected; sending the sleep requested while connecting"));
        goToSleep();
        break;
    case ConnectSleep::Sent:
        DEVICE_LOG(QStringLiteral("Connected; the sleep requested while connecting already "
                                  "went out on the ready link — not waking"));
        break;
    }

    // Not from parseVersion(): on Linux/BlueZ VERSION can be readable while the
    // service is still RemoteServiceDiscovering, and MMR writes then silently
    // fail. Here Qt has reached RemoteServiceDiscovered. Verified on Linux only.
    // The VERSION read is still queued behind subscribeAll().
    sendInitialSettings();
}

void DE1Device::onTransportDisconnected() {
    // The keepalive run ends here, or the first keepalive after a reconnect
    // would print the PREVIOUS session's count.
    for (const auto& [addressKey, collapsed] :
         m_keepaliveLog.flushAll(QDateTime::currentMSecsSinceEpoch())) {
        // The collapse key is the address in hex (see writeMMR).
        bool keyIsAddress = false;
        const uint32_t address = addressKey.toUInt(&keyIsAddress, 16);
        MMR_LOG(QStringLiteral("keepalive %1%2")
                    .arg(keyIsAddress ? DE1::MMR::describeAddress(address) : addressKey,
                         LogCollapse::suffix(collapsed)));
    }

    // Re-seed the water-level filter and clear the log endpoints, so the next
    // session neither ramps from the old average nor logs a delta against it.
    m_waterLevelSeeded = false;
    m_lastLoggedWaterLevelMm = -1000.0;
    m_lastLoggedWaterLevelMl = -1;

    // Elided-write runs end here as well; the key IS the line to print.
    const qint64 skipFlushMs = QDateTime::currentMSecsSinceEpoch();
    for (const auto& [text, collapsed] : m_mmrSkipLog.flushAll(skipFlushMs))
        MMR_LOG(text + LogCollapse::suffix(collapsed));
    for (const auto& [text, collapsed] : m_shotSettingsSkipLog.flushAll(skipFlushMs))
        SHOTSETTINGS_LOG(text + LogCollapse::suffix(collapsed));

    // Tier by whether the machine was BUSY: that separates a fault from a
    // shutdown. No other warning covers a mid-shot drop: de1LinkFault never
    // fires on plain device-absence (a machine switched off at the wall), the
    // write-abandoned WARN needs a write in flight, and on Apple platforms
    // qlowenergycontroller_darwin.mm's _q_disconnected() emits disconnected()
    // without setError() (RemoteHostClosedError appears only in the bluez and
    // winrt backends).
    // Listed as the QUIET states, so a firmware state added later defaults to
    // being reported. Init and NoRequest are transient/unknown at startup.
    const bool wasResting = (m_state == DE1::State::Sleep
                             || m_state == DE1::State::GoingToSleep
                             || m_state == DE1::State::Idle
                             || m_state == DE1::State::SchedIdle
                             || m_state == DE1::State::Init
                             || m_state == DE1::State::NoRequest);
    // A failed attempt reaches here too (BleTransport synthesizes disconnected()),
    // with m_state left from the LAST session.
    if (!std::exchange(m_linkWasUp, false)) {
        DEVICE_INFO(QStringLiteral("Connect attempt failed before the DE1 was ready"));
    } else if (!wasResting) {
        DEVICE_WARN(QStringLiteral("DE1 DISCONNECTED while %1 — unrequested drop")
                        .arg(DE1::stateToString(m_state)));
    } else {
        DEVICE_INFO(QStringLiteral("DE1 DISCONNECTED (was %1)")
                        .arg(DE1::stateToString(m_state)));
    }
    m_sawStopWritePending = false;
    m_lastSawTriggerMs = 0;
    m_lastSawWriteMs = 0;
    // A deferred maintenance request belongs to this connection. A late/new
    // state notification must not start it after the link has been lost.
    m_pendingMaintenanceState = DE1::State::NoRequest;
    m_steamPurgeRequest = SteamPurgeRequest::None;

    // Restore the permissive default so a GHC machine's "false" doesn't block
    // the next connection's start buttons until its GHC read returns.
    setIsHeadless(true);
    m_ghcStatusKnown = false;

    // So a reconnect's indication isn't compared against the previous
    // session's commanded values (a spurious drift).
    m_commandedSteamTargetC = -1.0;
    m_commandedSteamDurationSec = -1;
    m_commandedHotWaterTempC = -1.0;
    m_commandedHotWaterVolMl = -1;
    m_commandedGroupTargetC = -1.0;
    m_lastShotSettingsPayload.clear();
    m_shotSettingsNeedRetry = false;
    m_pendingShotSettings.clear();
    m_expectedShotSettings = {};
    // The DE1 may have power-cycled between sessions.
    m_lastMMRValues.clear();
    // Calibration offsets are facts about ONE machine, and the wizard's Apply
    // gate is "has this machine answered".
    clearCalibrationCache();
    // Same for the serial: a first Decent upload is filed under it.
    if (m_serialNumber != 0 || m_serialNumberRead) {
        m_serialNumber = 0;
        m_serialNumberRead = false;
        emit serialNumberChanged();
    }
    // A reconnect re-issues these via sendInitialSettings().
    m_pendingMMRReads.clear();
    m_mmrReadRetryTimer.stop();
    // The settle window belongs to the dead connection's upload; stopping the
    // timer cancels an armed deferred start.
    m_lastProfileUploadCompleteMs = 0;
    m_espressoStartDeferred = false;
    m_espressoSettleTimer.stop();
    m_deviceSteamTargetC = -1.0;
    m_deviceSteamDurationSec = -1;
    m_deviceHotWaterTempC = -1.0;
    m_deviceHotWaterVolMl = -1;
    m_deviceGroupTargetC = -1.0;
    // So QML bindings see the reset rather than the previous session's values.
    emit shotSettingsReported(-1.0, -1, -1.0, -1, -1.0);

    // Fail an in-flight upload now as non-retryable, rather than let the 10 s
    // timeout fire as a retryable one and bump ProfileManager's retry counter
    // after the disconnect reset it. The reconnect path
    // (initialSettingsComplete -> applyAllSettings -> uploadCurrentProfile)
    // re-uploads on its own.
    if (m_profileUploadInProgress) {
        finishProfileUpload(false, QStringLiteral("BLE disconnect during upload"));
    }

    // Reset substate so a stale value (in particular Error_NoAC) cannot outlive the
    // connection it was reported on; nothing else would arrive to clear it. m_state
    // is left alone: callers read connectedChanged()/guiEnabled to learn the link is down.
    if (m_subState != DE1::SubState::Ready) {
        m_subState = DE1::SubState::Ready;
        emit subStateChanged();
    }

    // Cleared here as well as in disconnect(): a failed attempt reaches here
    // without it, and a held sleep would suppress the NEXT connect's wake.
    // m_wakeOwed survives: it is owed to whichever attempt finally connects.
    m_connectSleep = ConnectSleep::None;

    m_connecting = false;
    emit connectingChanged();
    emit connectedChanged();
    emit guiEnabledChanged();
}

void DE1Device::oweWakeToConnect() {
    m_connectSleep = ConnectSleep::None;
    m_wakeOwed = true;
}

void DE1Device::onTransportDataReceived(const QBluetoothUuid& uuid, const QByteArray& data) {
    if (uuid == DE1::Characteristic::STATE_INFO) {
        parseStateInfo(data);
    } else if (uuid == DE1::Characteristic::SHOT_SAMPLE) {
        parseShotSample(data);
    } else if (uuid == DE1::Characteristic::SHOT_SETTINGS) {
        parseShotSettings(data);
    } else if (uuid == DE1::Characteristic::WATER_LEVELS) {
        parseWaterLevel(data);
    } else if (uuid == DE1::Characteristic::VERSION) {
        parseVersion(data);
    } else if (uuid == DE1::Characteristic::READ_FROM_MMR) {
        parseMMRResponse(data);
    } else if (uuid == DE1::Characteristic::CALIBRATION) {
        parseCalibration(data);
    } else if (uuid == DE1::Characteristic::FW_MAP_REQUEST) {
        FW_LOG(QStringLiteral("A009 notify: %1").arg(QString::fromLatin1(data.toHex(' '))));
        auto parsed = DE1::Firmware::parseFWMapNotification(data);
        if (parsed) {
            FW_LOG(QStringLiteral("A009 parsed: windowIncrement=%1 erase=%2 map=%3 firstError=%4")
                       .arg(parsed->windowIncrement)
                       .arg(parsed->fwToErase)
                       .arg(parsed->fwToMap)
                       .arg(QString::fromLatin1(
                           QByteArray(reinterpret_cast<const char*>(parsed->firstError.data()), 3)
                               .toHex(' '))));
            emit fwMapResponse(parsed->windowIncrement, parsed->fwToErase, parsed->fwToMap,
                               QByteArray(reinterpret_cast<const char*>(parsed->firstError.data()), 3));
        } else {
            FW_WARN(QStringLiteral("A009 notify too short to parse: %1 bytes").arg(data.size()));
        }
    }
}

void DE1Device::onTransportWriteComplete(const QBluetoothUuid& uuid, const QByteArray& data) {
    if (m_steamPurgeRequest == SteamPurgeRequest::Pending && isSteamPurgeWrite(uuid, data))
        m_steamPurgeRequest = SteamPurgeRequest::Acknowledged;

    // Logged as [SAW], not [DE1]: stop-at-weight is shot logic.
    if (m_sawStopWritePending
        && uuid == DE1::Characteristic::REQUESTED_STATE
        && data.size() == 1
        && static_cast<uint8_t>(data[0]) == static_cast<uint8_t>(DE1::State::Idle)) {
        qint64 ackMs = monotonicMsNow();
        qint64 dispatchMs = m_lastSawWriteMs - m_lastSawTriggerMs;
        qint64 bleAckMs = ackMs - m_lastSawWriteMs;
        qint64 totalMs = ackMs - m_lastSawTriggerMs;
        // A normal stop is DEBUG detail; a slow one is the most consequential
        // line for that shot. bleAckMs spans the shared GATT queue, including
        // any wait behind another device, which the queue's FOREIGN_WAIT_WARN
        // line names.
        if (bleAckMs >= SAW_SLOW_ACK_WARN_MS) {
            SAW_WARN_STDERR("Latency", QStringLiteral(
                "the stop-at-weight command took %1 ms to reach the machine "
                "(dispatch=%2 ms, total=%3 ms). Bluetooth was busy; the shot may "
                "have run past its target weight. A [Bluetooth][GattQueue] line "
                "just before this names the device that held the radio.")
                    .arg(bleAckMs).arg(dispatchMs).arg(totalMs));
        } else {
            SAW_LOG_STDERR("Latency", QStringLiteral("dispatch=%1 ms, bleAck=%2 ms, total=%3 ms")
                                          .arg(dispatchMs).arg(bleAckMs).arg(totalMs));
        }
        m_sawStopWritePending = false;
        m_lastSawTriggerMs = 0;
        m_lastSawWriteMs = 0;
    }
}

// -- Connection state --

bool DE1Device::isConnected() const {
    if (m_simulationMode) return true;
    return m_transport && m_transport->isConnected();
}

bool DE1Device::isGuiEnabled() const {
    return isConnected() || m_simulationMode;
}

bool DE1Device::isConnecting() const {
    return m_connecting;
}

// -- Simulation mode --

void DE1Device::setSimulationMode(bool enabled) {
    if (m_simulationMode == enabled) {
        return;
    }
    if (m_firmwareFlashInProgress) {
        DEVICE_WARN(QStringLiteral("Simulation mode change blocked during firmware flash"));
        return;
    }
    m_simulationMode = enabled;
    m_steamPurgeRequest = SteamPurgeRequest::None;

    if (enabled) {
        m_firmwareBuildBeforeSimulation = m_firmwareBuildNumber;
        m_firmwareVersionBeforeSimulation = m_firmwareVersion;
        m_state = DE1::State::Idle;
        m_subState = DE1::SubState::Ready;
        m_pressure = 0.0;
        m_flow = 0.0;
        m_goalPressure = 0.0;
        m_goalFlow = 0.0;
        m_goalTemperature = 0.0;
        m_headTemp = 93.0;
        m_mixTemp = 92.5;
        m_waterLevel = 75.0;
        m_waterLevelMm = 31.25;
        m_waterLevelMl = 872;
        m_firmwareBuildNumber = 1342;
        m_firmwareVersion = QStringLiteral("BLE v4.0.0, API v4\nFW v10.5.0, API v250\npcb=1.3, model=DE1PRO, firmware=v1342");
        // A simulated machine reports a heater voltage like a real one, or the
        // Heater Calibration popup waits forever off hardware. 120 rather than
        // 1120: it MEASURED it (see bucketHeaterVoltage for the >1000 forms).
        m_heaterVoltage = 120;
        emit heaterVoltageChanged();
        emit stateChanged();
        emit subStateChanged();
        emit waterLevelChanged();
        emit firmwareVersionChanged();
    } else {
        m_firmwareBuildNumber = m_firmwareBuildBeforeSimulation;
        m_firmwareVersion = m_firmwareVersionBeforeSimulation;
        emit firmwareVersionChanged();
    }

    emit simulationModeChanged();
    emit serialNumberChanged();
    emit connectedChanged();
    emit guiEnabledChanged();
}

void DE1Device::setSettings(SettingsHardware* settings) {
    m_settings = settings;
}

void DE1Device::setIsHeadless(bool headless) {
    m_ghcStatusKnown = true; // An explicit debug override also resolves hardware status.
    if (m_isHeadless != headless) {
        m_isHeadless = headless;
        emit isHeadlessChanged();
    }
}

void DE1Device::setSimulatedState(DE1::State state, DE1::SubState subState) {
    if (!m_simulationMode) return;

    const DE1::State previousState = m_state;
    const DE1::SubState previousSubState = m_subState;
    bool stateChanged = (m_state != state);
    bool subStateChanged = (m_subState != subState);

    m_state = state;
    m_subState = subState;

    updateSteamPurgeRequest();
    updateDescaleProgressState(previousState, previousSubState);

    if (stateChanged) {
        emit this->stateChanged();
    }
    if (subStateChanged) {
        emit this->subStateChanged();
    }
}

void DE1Device::setSimulatedIdleSteamTemp(double steamTempC) {
    if (!m_simulationMode) return;
    if (qFuzzyCompare(m_steamTemp, steamTempC)) return;
    m_steamTemp = steamTempC;
    // steamTemperature's NOTIFY is shotSampleReceived. The temperatures come
    // from our cached members; other fields are zero, which is safe because
    // DE1Simulator::setTargetSteamTemp calls this only when idle.
    ShotSample sample;
    sample.timestamp = QDateTime::currentMSecsSinceEpoch();
    sample.steamTemp = m_steamTemp;
    sample.headTemp = m_headTemp;
    sample.mixTemp = m_mixTemp;
    emit shotSampleReceived(sample);
}

void DE1Device::emitSimulatedShotSample(const ShotSample& sample) {
    if (!m_simulationMode) return;

    m_pressure = sample.groupPressure;
    m_flow = sample.groupFlow;
    m_headTemp = sample.headTemp;
    m_mixTemp = sample.mixTemp;
    m_steamTemp = sample.steamTemp;
    m_goalPressure = sample.setPressureGoal;
    m_goalFlow = sample.setFlowGoal;
    m_goalTemperature = sample.setTempGoal;

    emit shotSampleReceived(sample);
}

// -- Connection management --

void DE1Device::connectToDevice(const QString& address) {
    QBluetoothDeviceInfo info(QBluetoothAddress(address), QString(), 0);
    connectToDevice(info);
}

void DE1Device::connectToDevice(const QBluetoothDeviceInfo& device) {
    if (isConnected()) {
        DEVICE_LOG(QStringLiteral("connectToDevice skipped — already connected"));
        return;
    }
    if (m_connecting) {
        DEVICE_LOG(QStringLiteral("connectToDevice skipped — already connecting"));
        return;
    }

    if (m_transport) {
        disconnect();
    }

    m_connecting = true;
    emit connectingChanged();

    // The one INFO for "an attempt started", at the layer EVERY caller passes
    // through (the `devices_connect_de1` MCP tool and the connections-page list
    // announce nothing themselves).
    DEVICE_INFO(QStringLiteral("Connect attempt starting for %1")
                    .arg(getDeviceIdentifier(device)));

    auto* bleTransport = new BleTransport(this);
    setTransport(bleTransport);
    m_ownsTransport = true;
    bleTransport->connectToDevice(device);
}

void DE1Device::disconnect() {
    if (m_profileUploadInProgress) {
        finishProfileUpload(false, QStringLiteral("BLE disconnect during upload"));
    }
    m_sleepPendingAfterUpload = false;
    m_connectSleep = ConnectSleep::None;
    m_sawStopWritePending = false;
    m_lastSawTriggerMs = 0;
    m_lastSawWriteMs = 0;
    // Also cleared in onTransportDisconnected(), which this function prevents
    // from running. This path is the BLE<->USB transport switch (main.cpp's
    // USBManager::de1Discovered handler) and the Android dead-binder BLE
    // recovery, possibly onto a different machine.
    clearCalibrationCache();

    if (m_transport) {
        // Disconnect signals FIRST: BleTransport::disconnect() emits
        // disconnected(), which would double-emit our signals.
        QObject::disconnect(m_transport, nullptr, this, nullptr);
        m_transport->disconnect();
        // External transports (USB via setTransport) are owned by their creator.
        if (m_ownsTransport) {
            m_transport->deleteLater();
        }
        m_transport = nullptr;
        m_ownsTransport = false;
    }

    m_connecting = false;
    emit connectingChanged();
    emit connectedChanged();
    emit guiEnabledChanged();
}

namespace {

// The DE1 runs each descale step for a FIXED time. Measured on firmware 1358 over
// two full descales, which agreed to the tenth of a second (720.1 s and 720.2 s
// total), with each step landing on a round number:
//
//     DescaleInit       30 s     DescaleGroup   120 s
//     DescaleFillGroup  30 s     DescaleSteam   420 s
//     DescaleReturn    120 s     ------------------------
//                               total          720 s
//
// So progress is a schedule, resynced at each substate boundary. The two runs were
// on different days from different starting levels. The boundaries are logged
// ([DE1][Descale]) on every run, so a machine that disagrees shows in its log.
struct DescaleStep {
    DE1::SubState subState;
    int seconds;
};
constexpr DescaleStep kDescaleSchedule[] = {
    {DE1::SubState::DescaleInit,      30},
    {DE1::SubState::DescaleFillGroup, 30},
    {DE1::SubState::DescaleReturn,   120},
    {DE1::SubState::DescaleGroup,    120},
    {DE1::SubState::DescaleSteam,    420},
};
constexpr int kDescaleStepCount = static_cast<int>(std::size(kDescaleSchedule));

constexpr int descaleSecondsBefore(int index) {
    int total = 0;
    for (int i = 0; i < index && i < kDescaleStepCount; ++i) {
        total += kDescaleSchedule[i].seconds;
    }
    return total;
}
constexpr int kDescaleTotalSeconds = descaleSecondsBefore(kDescaleStepCount);

int descaleStepPosition(DE1::SubState subState) {
    for (int i = 0; i < kDescaleStepCount; ++i) {
        if (kDescaleSchedule[i].subState == subState) return i;
    }
    return -1;
}

// First firmware build that honours a cold maintenance request (descale / clean /
// air purge) on a machine with a GHC. Below it the firmware silently DROPS the
// request while the machine is still heating, so the button appears to do nothing.
// Matches Decaid's _kColdMaintenancePromotionMinFwBuild and de1app's onestep_cold
// workaround (machine.tcl:702-706, "the first (cold) Descale request is sometimes
// refused").
constexpr int kColdMaintenanceMinFirmwareBuild = 1356;

}  // namespace

// -- Parse methods --

void DE1Device::parseStateInfo(const QByteArray& data) {
    if (data.size() < 2) return;

    DE1::State newState = static_cast<DE1::State>(static_cast<uint8_t>(data[0]));
    DE1::SubState newSubState = static_cast<DE1::SubState>(static_cast<uint8_t>(data[1]));
    const DE1::State previousState = m_state;
    const DE1::SubState previousSubState = m_subState;

    bool stateChanged = (newState != m_state);
    bool subStateChanged = (newSubState != m_subState);

    if (stateChanged) {
        // Water carried here so a phase change is self-contained. Before this
        // connection's first reading the fields hold 0 or the last session's level.
        const QString water = m_waterLevelSeeded
            ? QStringLiteral("water %1 mm, %2 ml").arg(m_waterLevelMm, 0, 'f', 1).arg(m_waterLevelMl)
            : QStringLiteral("water not yet read");
        PHASE_LOG(QStringLiteral("%1 → %2 (%3)")
                      .arg(DE1::stateToString(m_state), DE1::stateToString(newState), water));
    }

    m_state = newState;
    m_subState = newSubState;
    updateSteamPurgeRequest();
    updateDescaleProgressState(previousState, previousSubState);

    if (m_pendingMaintenanceState != DE1::State::NoRequest && (stateChanged || subStateChanged)) {
        flushPendingMaintenanceState();
    }

    if (stateChanged) {
        emit this->stateChanged();
    }
    if (subStateChanged) {
        emit this->subStateChanged();
    }
}

void DE1Device::updateSteamPurgeRequest()
{
    // Firmware v1359 reports Steam for a requested SteamRinse. Retain the
    // request through its preliminary Idle reply, then clear it on exit.
    if (m_steamPurgeRequest == SteamPurgeRequest::None)
        return;
    if (m_state == DE1::State::Steam || m_state == DE1::State::SteamRinse) {
        if (m_steamPurgeRequest != SteamPurgeRequest::Cancelling)
            m_steamPurgeRequest = SteamPurgeRequest::Running;
    } else if (m_state != DE1::State::Idle || m_steamPurgeRequest == SteamPurgeRequest::Running
               || m_steamPurgeRequest == SteamPurgeRequest::Cancelling)
        m_steamPurgeRequest = SteamPurgeRequest::None;
}

void DE1Device::trackSteamPurgeRequest(DE1::State requestedState)
{
    if (requestedState == DE1::State::SteamRinse)
        m_steamPurgeRequest = SteamPurgeRequest::Pending;
    else if (requestedState == DE1::State::Idle && m_steamPurgeRequest != SteamPurgeRequest::None)
        m_steamPurgeRequest = SteamPurgeRequest::Cancelling;
    else
        m_steamPurgeRequest = SteamPurgeRequest::None;
}

void DE1Device::updateDescaleProgressState(DE1::State previousState,
                                          DE1::SubState previousSubState)
{
    const bool stateChanged = previousState != m_state;
    const bool subStateChanged = previousSubState != m_subState;
    if (!stateChanged && !subStateChanged) return;

    if (m_state == DE1::State::Descale) {
        if (stateChanged) {
            m_descaleTimer.start();
            m_descaleStepStartMs = 0;
            m_descaleCycle = 1;
            if (!m_descaleTicker) {
                m_descaleTicker = new QTimer(this);
                m_descaleTicker->setInterval(1000);
                connect(m_descaleTicker, &QTimer::timeout, this, &DE1Device::updateDescaleProgress);
            }
            m_descaleTicker->start();
            DESCALE_LOG(QStringLiteral("start: cycle 1 %1 (water %2 ml)")
                            .arg(DE1::subStateToString(m_subState))
                            .arg(m_waterLevelMl));
        } else if (subStateChanged && m_descaleTimer.isValid()) {
            const qint64 nowMs = m_descaleTimer.elapsed();
            // A step number that does not increase means the firmware went back to an
            // earlier step, i.e. started another cycle. DescaleInit is not re-entered,
            // so the wrap is typically DescaleSteam back to DescaleFillGroup.
            const uint8_t from = static_cast<uint8_t>(previousSubState);
            const uint8_t to = static_cast<uint8_t>(m_subState);
            const bool bothDescaleSteps = from >= static_cast<uint8_t>(DE1::SubState::DescaleInit)
                                          && from <= static_cast<uint8_t>(DE1::SubState::DescaleSteam)
                                          && to >= static_cast<uint8_t>(DE1::SubState::DescaleInit)
                                          && to <= static_cast<uint8_t>(DE1::SubState::DescaleSteam);
            const bool wrapped = bothDescaleSteps && to <= from;
            if (wrapped) ++m_descaleCycle;
            DESCALE_LOG(QStringLiteral("cycle %1 %2 → %3 after %4 s (t=%5 s, water %6 ml)%7")
                            .arg(m_descaleCycle)
                            .arg(DE1::subStateToString(previousSubState))
                            .arg(DE1::subStateToString(m_subState))
                            .arg((nowMs - m_descaleStepStartMs) / 1000.0, 0, 'f', 1)
                            .arg(nowMs / 1000.0, 0, 'f', 1)
                            .arg(m_waterLevelMl)
                            .arg(wrapped ? QStringLiteral(" [new cycle]") : QString()));
            m_descaleStepStartMs = nowMs;
        }
    } else if (stateChanged && previousState == DE1::State::Descale && m_descaleTimer.isValid()) {
        if (m_descaleTicker) m_descaleTicker->stop();
        DESCALE_LOG(QStringLiteral("end: %1 cycles, last step %2 after %3 s, total %4 s (water %5 ml)")
                        .arg(m_descaleCycle)
                        .arg(DE1::subStateToString(previousSubState))
                        .arg((m_descaleTimer.elapsed() - m_descaleStepStartMs) / 1000.0, 0, 'f', 1)
                        .arg(m_descaleTimer.elapsed() / 1000.0, 0, 'f', 1)
                        .arg(m_waterLevelMl));
        m_descaleTimer.invalidate();
    }

    updateDescaleProgress();
}

int DE1Device::descaleStepCount() const {
    return kDescaleStepCount;
}

void DE1Device::updateDescaleProgress() {
    const double oldProgress = m_descaleProgress;
    const int oldStep = m_descaleStepIndex;
    const int oldRemaining = m_descaleSecondsRemaining;

    const int position = (m_state == DE1::State::Descale) ? descaleStepPosition(m_subState) : -1;
    if (position < 0 || !m_descaleTimer.isValid()) {
        // Includes Descale/Ready at the very start and end of a descale.
        m_descaleProgress = 0.0;
        m_descaleStepIndex = 0;
        m_descaleSecondsRemaining = 0;
    } else {
#ifdef DECENZA_SIMULATOR
        const bool simulatedRun = m_simulationMode && m_simulator;
        const int stepDuration = simulatedRun
            ? DE1Simulator::DESCALE_STEP_DURATION_SECONDS
            : kDescaleSchedule[position].seconds;
        const int totalDuration = simulatedRun
            ? DE1Simulator::DESCALE_STEP_DURATION_SECONDS * kDescaleStepCount
            : kDescaleTotalSeconds;
        const int secondsBeforeStep = simulatedRun
            ? position * DE1Simulator::DESCALE_STEP_DURATION_SECONDS
            : descaleSecondsBefore(position);
#else
        const int stepDuration = kDescaleSchedule[position].seconds;
        const int totalDuration = kDescaleTotalSeconds;
        const int secondsBeforeStep = descaleSecondsBefore(position);
#endif
        const double stepElapsed =
            qBound(0.0,
                   (m_descaleTimer.elapsed() - m_descaleStepStartMs) / 1000.0,
                   static_cast<double>(stepDuration));
        const double done = secondsBeforeStep + stepElapsed;
        // Never reaches 1.0 from the schedule alone: the bar reads 100% only when
        // the machine actually leaves Descale.
        m_descaleProgress = qBound(0.0, done / totalDuration, 0.999);
        m_descaleStepIndex = position + 1;
        m_descaleSecondsRemaining = qMax(0, qRound(totalDuration - done));
    }

    if (!qFuzzyCompare(oldProgress + 1.0, m_descaleProgress + 1.0)
        || oldStep != m_descaleStepIndex
        || oldRemaining != m_descaleSecondsRemaining) {
        emit descaleProgressChanged();
    }
}

void DE1Device::parseShotSample(const QByteArray& data) {
    // DE1 has two BLE specs with different packet formats:
    // Old spec (< 1.0): 17 bytes, pressure/flow are 1 byte each (U8P4)
    // New spec (>= 1.0): 19 bytes, pressure/flow are 2 bytes each (U16P12), temp is 3 bytes

    const uint8_t* d = reinterpret_cast<const uint8_t*>(data.constData());
    ShotSample sample;
    sample.timestamp = QDateTime::currentMSecsSinceEpoch();

    bool newSpec = (data.size() >= 19);

    if (newSpec) {
        sample.timer = BinaryCodec::decodeShortBE(data, 0) / 100.0;
        sample.groupPressure = BinaryCodec::decodeShortBE(data, 2) / 4096.0;
        sample.groupFlow = BinaryCodec::decodeShortBE(data, 4) / 4096.0;
        sample.mixTemp = BinaryCodec::decodeShortBE(data, 6) / 256.0;
        sample.headTemp = BinaryCodec::decode3CharToU24P16(d[8], d[9], d[10]);
        sample.setMixTempGoal = BinaryCodec::decodeShortBE(data, 11) / 256.0;  // SetMixTemp
        sample.setTempGoal = BinaryCodec::decodeShortBE(data, 13) / 256.0;  // SetHeadTemp
        sample.setPressureGoal = d[15] / 16.0;
        sample.setFlowGoal = d[16] / 16.0;
        sample.frameNumber = d[17];
        sample.steamTemp = d[18];
    } else if (data.size() >= 17) {
        sample.timer = BinaryCodec::decodeShortBE(data, 0) / 100.0;
        sample.groupPressure = d[2] / 16.0;
        sample.groupFlow = d[3] / 16.0;
        sample.mixTemp = BinaryCodec::decodeShortBE(data, 4) / 256.0;
        sample.headTemp = BinaryCodec::decodeShortBE(data, 6) / 256.0;
        sample.setMixTempGoal = BinaryCodec::decodeShortBE(data, 8) / 256.0;  // SetMixTemp
        sample.setTempGoal = BinaryCodec::decodeShortBE(data, 10) / 256.0;  // SetHeadTemp
        sample.setPressureGoal = d[12] / 16.0;
        sample.setFlowGoal = d[13] / 16.0;
        sample.frameNumber = d[14];
        sample.steamTemp = BinaryCodec::decodeShortBE(data, 15) / 256.0;
    } else {
        return;
    }

    m_pressure = sample.groupPressure;
    m_flow = sample.groupFlow;
    m_mixTemp = sample.mixTemp;
    m_headTemp = sample.headTemp;
    m_steamTemp = sample.steamTemp;
    m_goalPressure = sample.setPressureGoal;
    m_goalFlow = sample.setFlowGoal;
    m_goalTemperature = sample.setTempGoal;

    emit shotSampleReceived(sample);
}

void DE1Device::parseWaterLevel(const QByteArray& data) {
    if (data.size() < 2) return;

    double rawMm = BinaryCodec::decodeU16P8(BinaryCodec::decodeShortBE(data, 0));

    // The sensor is mounted 5 mm above the water intake.
    constexpr double SENSOR_OFFSET = 5.0;
    const double sampleMm = rawMm + SENSOR_OFFSET;

    if (!m_waterLevelSeeded) {
        m_waterLevelMm = sampleMm;
        m_waterLevelSeeded = true;
    } else {
        m_waterLevelMm += WATER_LEVEL_SMOOTHING_ALPHA * (sampleMm - m_waterLevelMm);
    }

    // Lookup table from de1app CAD data (mm index → ml volume)
    static const int mmToMl[] = {
        0, 16, 43, 70, 97, 124, 151, 179, 206, 233,      // 0-9mm
        261, 288, 316, 343, 371, 398, 426, 453, 481, 509, // 10-19mm
        537, 564, 592, 620, 648, 676, 704, 732, 760, 788, // 20-29mm
        816, 844, 872, 900, 929, 957, 985, 1013, 1042, 1070, // 30-39mm
        1104, 1138, 1172, 1207, 1242, 1277, 1312, 1347, 1382, 1417, // 40-49mm
        1453, 1488, 1523, 1559, 1594, 1630, 1665, 1701, 1736, 1772, // 50-59mm
        1808, 1843, 1879, 1915, 1951, 1986  // 60-65mm
    };
    constexpr int tableSize = sizeof(mmToMl) / sizeof(mmToMl[0]);

    int index = static_cast<int>(m_waterLevelMm);
    if (index < 0) {
        m_waterLevelMl = 0;
    } else if (index >= tableSize) {
        m_waterLevelMl = mmToMl[tableSize - 1];
    } else {
        m_waterLevelMl = mmToMl[index];
    }

    // By volume, not height, so it reflects tank fullness and is independent of
    // the refill warning threshold.
    constexpr int FULL_ML = 1104;  // mmToMl[40], matching de1app water_level_full_point
    m_waterLevel = qBound(0.0, (static_cast<double>(m_waterLevelMl) / FULL_ML) * 100.0, 100.0);

    if (qAbs(m_waterLevel - m_lastEmittedWaterLevel) >= 0.5
        || m_waterLevelMl != m_lastEmittedWaterLevelMl) {
        // Log on a coarser gate than the emit. 2 mm is above the smoothed signal's residual
        // dither and below a refill, a shot's worth of draw, or the tank running down.
        if (qAbs(m_waterLevelMm - m_lastLoggedWaterLevelMm) >= WATER_LEVEL_LOG_HYSTERESIS_MM) {
            // The move and the machine's state, not a classification: a reader given
            // "+616 ml [Idle]" can conclude "refill" from evidence.
            if (m_lastLoggedWaterLevelMl < 0) {
                WATER_LOG(QStringLiteral("%1 ml (%2 mm) first reading [%3]")
                              .arg(m_waterLevelMl)
                              .arg(m_waterLevelMm, 0, 'f', 1)
                              .arg(DE1::stateToString(m_state)));
            } else {
                const int deltaMl = m_waterLevelMl - m_lastLoggedWaterLevelMl;
                WATER_LOG(QStringLiteral("%1 -> %2 ml (%3%4 ml, %5 -> %6 mm) [%7]")
                              .arg(m_lastLoggedWaterLevelMl)
                              .arg(m_waterLevelMl)
                              .arg(deltaMl >= 0 ? QStringLiteral("+") : QString())
                              .arg(deltaMl)
                              .arg(m_lastLoggedWaterLevelMm, 0, 'f', 1)
                              .arg(m_waterLevelMm, 0, 'f', 1)
                              .arg(DE1::stateToString(m_state)));
            }
            m_lastLoggedWaterLevelMm = m_waterLevelMm;
            m_lastLoggedWaterLevelMl = m_waterLevelMl;
        }
        m_lastEmittedWaterLevel = m_waterLevel;
        m_lastEmittedWaterLevelMl = m_waterLevelMl;
        emit waterLevelChanged();
    }
}

void DE1Device::parseVersion(const QByteArray& data) {
    if (data.size() < 10) return;

    const uint8_t* d = reinterpret_cast<const uint8_t*>(data.constData());

    // BLE: APIVersion(1), Release(1), Commits(2), Changes(1), Sha(4)
    int bleApi = d[0];
    double bleRelease = BinaryCodec::decodeF8_1_7(d[1]);
    uint16_t bleCommits = (static_cast<uint16_t>(d[2]) << 8) | d[3];
    int bleChanges = d[4];
    // FW: APIVersion(1), Release(1), Commits(2), Changes(1), Sha(4)
    int fwApi = d[5];
    double fwRelease = BinaryCodec::decodeF8_1_7(d[6]);
    uint16_t fwCommits = (static_cast<uint16_t>(d[7]) << 8) | d[8];
    int fwChanges = d[9];

    // de1app's format.
    m_firmwareVersion = QString("BLE v%1.%2.%3, API v%4")
        .arg(bleRelease, 0, 'f', 1).arg(bleChanges).arg(bleCommits).arg(bleApi);
    m_firmwareVersion += QString("\nFW v%1.%2.%3, API v%4")
        .arg(fwRelease, 0, 'f', 1).arg(fwChanges).arg(fwCommits).arg(fwApi);
    emit firmwareVersionChanged();
}

void DE1Device::rebuildVersionLine3() {
    if (m_firmwareBuildNumber == 0) return;

    // Strip any existing third line
    int nlCount = 0;
    int cutPos = -1;
    for (int i = 0; i < m_firmwareVersion.size(); ++i) {
        if (m_firmwareVersion[i] == QLatin1Char('\n')) {
            nlCount++;
            if (nlCount == 2) { cutPos = i; break; }
        }
    }
    if (cutPos >= 0)
        m_firmwareVersion = m_firmwareVersion.left(cutPos);

    static const QStringList modelNames = {
        QStringLiteral("unknown"),  // 0
        QStringLiteral("DE1"),      // 1
        QStringLiteral("DE1+"),     // 2
        QStringLiteral("DE1PRO"),   // 3
        QStringLiteral("DE1XL"),    // 4
        QStringLiteral("DE1CAFE"),  // 5
        QStringLiteral("DE1XXL"),   // 6
        QStringLiteral("DE1XXXL")   // 7
    };

    QStringList parts;
    if (m_cpuBoardModel > 0) {
        parts << QString("pcb=%1").arg(m_cpuBoardModel / 1000.0, 0, 'f', 1);
    }
    if (m_machineModel > 0 && m_machineModel < modelNames.size()) {
        parts << QString("model=%1").arg(modelNames[m_machineModel]);
    }
    parts << QString("firmware=v%1").arg(m_firmwareBuildNumber);

    m_firmwareVersion += QStringLiteral("\n") + parts.join(QStringLiteral(", "));
    emit firmwareVersionChanged();

    // INFO: firmware version, serial and model are the first thing anyone asks
    // for when triaging a machine report.
    DEVICE_INFO(QStringLiteral("Machine info: %1").arg(parts.join(QStringLiteral(", "))));
}

void DE1Device::sendMMRReadRequest(uint32_t address) const {
    if (!m_transport) return;
    QByteArray req(20, 0);
    req[0] = 0x00;  // Len = 0 means "read 4 bytes"
    req[1] = static_cast<char>((address >> 16) & 0xFF);
    req[2] = static_cast<char>((address >> 8) & 0xFF);
    req[3] = static_cast<char>(address & 0xFF);
    m_transport->write(DE1::Characteristic::READ_FROM_MMR, req);
}

void DE1Device::issueMMRReadWithRetry(uint32_t address, const QString& reason) {
    if (!m_transport) return;
    sendMMRReadRequest(address);
    m_pendingMMRReads.insert(address, PendingMMRRead{
        MMR_READ_MAX_RETRIES, monotonicMsNow() + MMR_READ_TIMEOUT_MS, reason});
    if (!m_mmrReadRetryTimer.isActive()) {
        m_mmrReadRetryTimer.start();
    }
}

void DE1Device::checkMMRReadTimeouts() {
    const qint64 now = monotonicMsNow();

    // Collect first — retrying/expiring while iterating the hash would
    // invalidate the iterator.
    QList<uint32_t> toRetry;
    QList<uint32_t> toExpire;
    for (auto it = m_pendingMMRReads.constBegin(); it != m_pendingMMRReads.constEnd(); ++it) {
        if (now < it.value().deadlineMs) continue;
        if (it.value().attemptsRemaining > 0) toRetry << it.key();
        else toExpire << it.key();
    }

    for (uint32_t address : toRetry) {
        auto it = m_pendingMMRReads.find(address);
        it.value().attemptsRemaining--;
        // DEBUG: a retry usually succeeds, and exhaustion below is the WARN.
        MMR_LOG(QStringLiteral("read timeout, retrying (%1 left): %2 [%3]")
                     .arg(QString::number(it.value().attemptsRemaining),
                          DE1::MMR::describeAddress(address),
                          it.value().reason));
        sendMMRReadRequest(address);
        it.value().deadlineMs = now + MMR_READ_TIMEOUT_MS;
    }

    for (uint32_t address : toExpire) {
        const QString reason = m_pendingMMRReads.value(address).reason;
        MMR_WARN(QStringLiteral("read FAILED after retries: %1 [%2] — leaving "
                                "existing/default value")
                     .arg(DE1::MMR::describeAddress(address), reason));

        // GHC_INFO is the one exhausted read with a behavioral consequence:
        // isHeadless stays at its permissive default. The others only affect
        // display.
        if (address == DE1::MMR::GHC_INFO) {
            MMR_WARN(QStringLiteral(
                "GHC status unconfirmed after retries — in-app start availability reflects "
                "the permissive default (isHeadless=true), not a confirmed machine state"));
        }

        m_pendingMMRReads.remove(address);
    }

    if (m_pendingMMRReads.isEmpty()) {
        m_mmrReadRetryTimer.stop();
    }
}

void DE1Device::parseMMRResponse(const QByteArray& data) {
    if (data.size() < 5) return;

    const uint8_t* d = reinterpret_cast<const uint8_t*>(data.constData());

    uint32_t address = (static_cast<uint32_t>(d[1]) << 16) |
                       (static_cast<uint32_t>(d[2]) << 8) |
                       static_cast<uint32_t>(d[3]);

    if (address == DE1::MMR::GHC_INFO) {
        m_ghcStatusKnown = true;
        uint8_t ghcStatus = d[4];

        // de1app does not enumerate ghc_is_installed values either; only its
        // ghc_required() allowlist {0,1,2,4} is authoritative. Value 7 is the
        // common "GHC active" code on modern DE1+ hardware (and the default in
        // de1app's simulation files). Treat it the same as 3 here.
        QString statusName;
        switch (ghcStatus) {
            case 0: statusName = "not installed"; break;
            case 1: statusName = "unused"; break;
            case 2: statusName = "inactive"; break;
            case 3: statusName = "active"; break;
            case 4: statusName = "debug"; break;
            case 7: statusName = "active"; break;
            default: statusName = QString("unknown (%1)").arg(ghcStatus); break;
        }

        bool canStartFromApp = (ghcStatus == 0 || ghcStatus == 1 || ghcStatus == 2 || ghcStatus == 4);
        // INFO: whether the app may start operations at all is the single most
        // consequential thing this device reports about itself.
        const QString logMsg = QStringLiteral("GHC status: %1 → app %2 start operations")
                                   .arg(statusName)
                                   .arg(canStartFromApp ? "CAN" : "CANNOT");

        DEVICE_INFO(logMsg);

        if (m_isHeadless != canStartFromApp) {
            m_isHeadless = canStartFromApp;
            emit isHeadlessChanged();
        }
    }
    // 1300 = pcb 1.3
    else if (address == DE1::MMR::CPU_BOARD_MODEL) {
        if (data.size() >= 8) {
            uint32_t val = (static_cast<uint32_t>(static_cast<uint8_t>(d[7])) << 24) |
                           (static_cast<uint32_t>(static_cast<uint8_t>(d[6])) << 16) |
                           (static_cast<uint32_t>(static_cast<uint8_t>(d[5])) << 8) |
                           static_cast<uint32_t>(static_cast<uint8_t>(d[4]));
            m_cpuBoardModel = val;
            rebuildVersionLine3();
        }
    }
    else if (address == DE1::MMR::MACHINE_MODEL) {
        if (data.size() >= 8) {
            uint32_t val = (static_cast<uint32_t>(static_cast<uint8_t>(d[7])) << 24) |
                           (static_cast<uint32_t>(static_cast<uint8_t>(d[6])) << 16) |
                           (static_cast<uint32_t>(static_cast<uint8_t>(d[5])) << 8) |
                           static_cast<uint32_t>(static_cast<uint8_t>(d[4]));
            m_machineModel = static_cast<int>(val);
            rebuildVersionLine3();
        }
    }
    else if (address == DE1::MMR::FIRMWARE_VERSION) {
        if (data.size() >= 8) {
            uint32_t val = (static_cast<uint32_t>(static_cast<uint8_t>(d[7])) << 24) |
                           (static_cast<uint32_t>(static_cast<uint8_t>(d[6])) << 16) |
                           (static_cast<uint32_t>(static_cast<uint8_t>(d[5])) << 8) |
                           static_cast<uint32_t>(static_cast<uint8_t>(d[4]));
            m_firmwareBuildNumber = static_cast<int>(val);
            rebuildVersionLine3();
        }
    }
    else if (address == DE1::MMR::HEATER_VOLTAGE) {
        if (data.size() >= 8) {
            uint32_t val = (static_cast<uint32_t>(static_cast<uint8_t>(d[7])) << 24) |
                           (static_cast<uint32_t>(static_cast<uint8_t>(d[6])) << 16) |
                           (static_cast<uint32_t>(static_cast<uint8_t>(d[5])) << 8) |
                           static_cast<uint32_t>(static_cast<uint8_t>(d[4]));
            int voltage = static_cast<int>(val);
            if (voltage != m_heaterVoltage) {
                m_heaterVoltage = voltage;
                DEVICE_INFO(QStringLiteral("Heater voltage: %1 V").arg(m_heaterVoltage));
                emit heaterVoltageChanged();
            }
        }
    }
    // de1app's get_sn reads the same register.
    else if (address == DE1::MMR::SERIAL_NUMBER) {
        if (data.size() >= 8) {
            uint32_t val = (static_cast<uint32_t>(static_cast<uint8_t>(d[7])) << 24) |
                           (static_cast<uint32_t>(static_cast<uint8_t>(d[6])) << 16) |
                           (static_cast<uint32_t>(static_cast<uint8_t>(d[5])) << 8) |
                           static_cast<uint32_t>(static_cast<uint8_t>(d[4]));
            DEVICE_INFO(QStringLiteral("Serial number read: %1%2")
                            .arg(val)
                            .arg(val == 0 ? QStringLiteral(" (the DE1 reports no serial)") : QString()));
            if (val != m_serialNumber || !m_serialNumberRead) {
                m_serialNumber = val;
                m_serialNumberRead = true;
                emit serialNumberChanged();
            }
        }
    }
    else if (address == DE1::MMR::REFILL_KIT) {
        uint8_t kitStatus = d[4];

        int detected = (kitStatus > 0) ? 1 : 0;
        QString statusName = detected ? "detected" : "not detected";

        DEVICE_INFO(QStringLiteral("Refill kit: %1").arg(statusName));

        if (m_refillKitDetected != detected) {
            m_refillKitDetected = detected;
            emit refillKitDetectedChanged();
        }
    }

    // Below every handler so they see the response first. Handlers above must not
    // return early, or the read stays pending and is retried after it was answered.
    auto pendingReadIt = m_pendingMMRReads.find(address);
    if (pendingReadIt != m_pendingMMRReads.end()) {
        m_pendingMMRReads.erase(pendingReadIt);
        if (m_pendingMMRReads.isEmpty()) {
            m_mmrReadRetryTimer.stop();
        }
    }
}

// -- Machine control methods (delegate through transport) --

void DE1Device::requestState(DE1::State state) {
    if (state == DE1::State::Idle)
        m_connectSleep = ConnectSleep::None;
    if (!m_simulationMode) {
        if (!m_transport) return;
        if (dropDeviceWriteIfFirmwareFlash("requestState")) return;
    }
#ifdef DECENZA_SIMULATOR
    if (m_simulationMode && m_simulator) {
        trackSteamPurgeRequest(state);
        switch (state) {
        case DE1::State::Espresso:
            m_simulator->startEspresso();
            break;
        case DE1::State::Steam:
            m_simulator->startSteam();
            break;
        case DE1::State::HotWater:
            m_simulator->startHotWater();
            break;
        case DE1::State::HotWaterRinse:
            m_simulator->startFlush();
            break;
        case DE1::State::SteamRinse:
            m_simulator->startSteamPurge();
            break;
        case DE1::State::Idle:
            if (m_simulator->state() == DE1::State::Sleep) {
                m_simulator->wakeUp();
            } else {
                m_simulator->stop();
            }
            break;
        case DE1::State::Sleep:
            m_simulator->goToSleep();
            break;
        case DE1::State::Descale:
            m_simulator->startDescale();
            break;
        case DE1::State::Clean:
            m_simulator->startClean();
            break;
        case DE1::State::AirPurge:
            m_simulator->startAirPurge();
            break;
        case DE1::State::SkipToNext:
            m_simulator->skipFrame();
            break;
        default:
            break;
        }
        return;
    }
#endif

    if (!m_transport) return;
    writeRequestedState(state, StateWrite::Normal);
}

void DE1Device::writeRequestedState(DE1::State state, StateWrite urgency) {
    trackSteamPurgeRequest(state);
    // Separates a wake that never reached the machine from one the app never
    // sent (SM-X210, 2026-09-19).
    DEVICE_LOG(QStringLiteral("Requesting state: %1%2")
                   .arg(DE1::stateToString(state),
                        urgency == StateWrite::Urgent ? QStringLiteral(" (urgent)") : QString()));
    const QByteArray data(1, static_cast<char>(state));
    if (urgency == StateWrite::Urgent)
        m_transport->writeUrgent(DE1::Characteristic::REQUESTED_STATE, data);
    else
        m_transport->write(DE1::Characteristic::REQUESTED_STATE, data);
}

void DE1Device::startEspresso() {
    // One log for every start surface (profile/recipe pills, MCP, GHC sim). The
    // gate that can block BEFORE this point (isHeadless / machine-ready) is
    // logged QML-side.
    DEVICE_LOG(QStringLiteral("startEspresso: state=%1 headless=%2 sim=%3")
                   .arg(DE1::stateToString(m_state))
                   .arg(m_isHeadless ? "yes" : "no")
                   .arg(m_simulationMode ? "yes" : "no"));

    // Settle window after a profile upload. The firmware writes the shot
    // descriptor to flash on the final frame write and clears its "download in
    // progress" flag only when that returns; an Espresso request arriving first
    // aborts to HeaterDown right after preinfusion (as Decaid's
    // profileDownloadGuard and its cited firmware bug report). The flash write
    // is not observable over BLE, so a fixed window is a deliberate exception
    // to the "no timers as guards" rule (harden-de1-ble-reliability design,
    // Decision 5). Recipe activation hits this on every start.
    if (!m_simulationMode && !m_espressoStartDeferred && m_lastProfileUploadCompleteMs > 0) {
        const qint64 sinceUploadMs = monotonicMsNow() - m_lastProfileUploadCompleteMs;
        if (sinceUploadMs < PROFILE_UPLOAD_SETTLE_MS) {
            const int remainingMs =
                static_cast<int>(PROFILE_UPLOAD_SETTLE_MS - sinceUploadMs);
            DEVICE_LOG(QStringLiteral("startEspresso: deferring %1 ms for profile-upload settle")
                           .arg(remainingMs));
            // The flag stops a double-tap slipping an immediate start past the
            // settle. The handler clears it and re-runs (re-deferring if a newer
            // upload landed); a disconnect cancels it.
            m_espressoStartDeferred = true;
            m_espressoSettleTimer.start(remainingMs);
            return;
        }
    }

    if (m_espressoStartDeferred) return;

    writeMMR(DE1::MMR::GHC_MODE, 1, QStringLiteral("startEspresso"));

    if (m_state != DE1::State::Idle) {
        requestState(DE1::State::Idle);
    }
    requestState(DE1::State::Espresso);
}

void DE1Device::startSteam() {
    writeMMR(DE1::MMR::GHC_MODE, 1, QStringLiteral("startSteam"));

    if (m_state != DE1::State::Idle) {
        requestState(DE1::State::Idle);
    }
    requestState(DE1::State::Steam);
}

bool DE1Device::startHotWater() {
    const QString error = hotWaterStartError();
    if (!error.isEmpty()) {
        emit errorOccurred(error);
        return false;
    }
    writeMMR(DE1::MMR::GHC_MODE, 1, QStringLiteral("startHotWater"));

    if (m_state != DE1::State::Idle) {
        requestState(DE1::State::Idle);
    }
    requestState(DE1::State::HotWater);
    return true;
}

bool DE1Device::startUnattended(DE1::State state) {
#ifdef DECENZA_SIMULATOR
    if (m_simulationMode && m_simulator && !m_isHeadless
        && !m_simulator->acceptsUnattendedStart(state)) {
        DEVICE_WARN(QStringLiteral("Simulated GHC refused %1: it needs a tap on the machine")
                        .arg(DE1::stateToString(state)));
        return false;
    }
#endif
    if (state == DE1::State::HotWater)
        return startHotWater();
    if (state == DE1::State::Espresso) {
        startEspresso();
        return true;
    }
    DEVICE_WARN(QStringLiteral("startUnattended has no start for %1; nothing requested")
                    .arg(DE1::stateToString(state)));
    return false;
}

void DE1Device::startSteamPurge() {
    DEVICE_INFO(QStringLiteral("Starting steam purge"));
    if (m_state != DE1::State::Idle)
        requestState(DE1::State::Idle);
    requestState(DE1::State::SteamRinse);
}

void DE1Device::startFlush() {
    writeMMR(DE1::MMR::GHC_MODE, 1, QStringLiteral("startFlush"));

    if (m_state != DE1::State::Idle) {
        requestState(DE1::State::Idle);
    }
    requestState(DE1::State::HotWaterRinse);
}

void DE1Device::startDescale() {
    requestMaintenanceState(DE1::State::Descale);
}

bool DE1Device::cancelPendingDescale() {
    if (m_pendingMaintenanceState != DE1::State::Descale) {
        return false;
    }
    m_pendingMaintenanceState = DE1::State::NoRequest;
    DEVICE_INFO(QStringLiteral("Cancelled deferred Descale request"));
    return true;
}

void DE1Device::startClean() {
    requestMaintenanceState(DE1::State::Clean);
}

void DE1Device::requestMaintenanceState(DE1::State state) {
    if (applyColdMaintenanceWorkaround(state)) {
        return;
    }
    requestState(state);
}

// The window in which old firmware discards a maintenance request. The
// Espresso-preheat substate is included because the machine reports it from Idle too.
bool DE1Device::isMachineHeating() const {
    return m_state == DE1::State::Busy
           || m_subState == DE1::SubState::Heating
           || m_subState == DE1::SubState::FinalHeating
           || m_subState == DE1::SubState::Stabilising;
}

// Returns true when the request was DEFERRED. Mirrors de1app's onestep_cold
// (machine.tcl:702-706) and Decaid's _prepareColdMaintenanceWorkaround: load a
// profile whose group target is 1°C and whose tank target is 0, which makes the
// machine stop preheating, then send the state once it has.
//
// de1app and Decaid both then wait a fixed second; we wait for the machine to SAY it
// left preheat, so a slow machine is not raced.
bool DE1Device::applyColdMaintenanceWorkaround(DE1::State state) {
    // firmwareBuildNumber() is 0 until the MMR identity read returns (MMR::FIRMWARE_VERSION
    // in parseMMRResponse), or never on a machine whose MMR reads fail. Unknown counts as
    // OLD, matching Decaid and de1app: a machine new enough to honour the request is new
    // enough to report its build. Wrongly assuming old only uploads a throwaway 1C profile
    // and waits for preheat; DescalingPage re-uploads the real profile on exit.
    const int build = firmwareBuildNumber();
    const bool firmwareDropsColdRequests = build < kColdMaintenanceMinFirmwareBuild;
    const bool ghcPresent = !m_ghcStatusKnown || !isHeadless();
    if (!firmwareDropsColdRequests || !ghcPresent || !isMachineHeating()) {
        return false;
    }

    DEVICE_INFO(QStringLiteral("Cold maintenance (%1) on GHC machine, firmware build %2 < %3: "
                               "loading 1C profile and deferring the request until preheat ends")
                    .arg(DE1::stateToString(state))
                    .arg(build == 0 ? QStringLiteral("unknown") : QString::number(build))
                    .arg(kColdMaintenanceMinFirmwareBuild));

    Profile coldProfile;
    coldProfile.setTitle(QStringLiteral("Decenza cold maintenance"));
    coldProfile.setEspressoTemperature(1.0);
    coldProfile.setTankDesiredWaterTemperature(0.0);
    ProfileFrame frame;
    frame.name = QStringLiteral("cold");
    frame.temperature = 1.0;
    frame.pump = QStringLiteral("flow");
    frame.flow = 0.0;
    frame.seconds = 1.0;
    coldProfile.setSteps({frame});
    uploadProfile(coldProfile);

    m_pendingMaintenanceState = state;
    return true;
}

void DE1Device::flushPendingMaintenanceState() {
    // A group-head operation supersedes the deferred drain before stateChanged
    // can navigate away from Transport. Heating substates can belong to that
    // operation too, so cancel before considering the heating wait.
    if (m_pendingMaintenanceState == DE1::State::AirPurge &&
        m_state != DE1::State::Idle && m_state != DE1::State::SchedIdle &&
        m_state != DE1::State::Busy) {
        cancelPendingAirPurge();
        return;
    }
    if (m_pendingMaintenanceState == DE1::State::NoRequest || isMachineHeating()) {
        return;
    }
    const DE1::State pending = m_pendingMaintenanceState;
    m_pendingMaintenanceState = DE1::State::NoRequest;
    DEVICE_INFO(QStringLiteral("Machine left preheat — sending deferred %1 request")
                    .arg(DE1::stateToString(pending)));
    requestState(pending);
}

void DE1Device::startAirPurge() {
    requestMaintenanceState(DE1::State::AirPurge);
}

bool DE1Device::cancelPendingAirPurge() {
    if (m_pendingMaintenanceState != DE1::State::AirPurge) {
        return false;
    }
    m_pendingMaintenanceState = DE1::State::NoRequest;
    DEVICE_INFO(QStringLiteral("Cancelled deferred AirPurge request"));
    return true;
}

void DE1Device::stopOperation() {
    requestState(DE1::State::Idle);
}

void DE1Device::stopOperationUrgent() {
    stopOperationUrgent(0);
}

void DE1Device::customEvent(QEvent* event) {
    if (event->type() == SawStopEvent::eventType()) {
        auto* e = static_cast<SawStopEvent*>(event);
        stopOperationUrgent(e->sawTriggerMs());
    }
}

void DE1Device::stopOperationUrgent(qint64 sawTriggerMs) {
#ifdef DECENZA_SIMULATOR
    if (m_simulationMode && m_simulator) {
        m_simulator->stop();
        return;
    }
#endif
    if (!m_transport) return;
    if (dropDeviceWriteIfFirmwareFlash("stopOperationUrgent")) return;
    clearCommandQueue();
    if (sawTriggerMs > 0) {
        m_lastSawTriggerMs = sawTriggerMs;
        m_lastSawWriteMs = monotonicMsNow();
        m_sawStopWritePending = true;
    } else {
        m_sawStopWritePending = false;
        m_lastSawTriggerMs = 0;
        m_lastSawWriteMs = 0;
    }
    writeRequestedState(DE1::State::Idle, StateWrite::Urgent);
}

void DE1Device::requestIdle() {
    requestState(DE1::State::Idle);
}

void DE1Device::skipToNextFrame() {
    requestState(DE1::State::SkipToNext);
}

bool DE1Device::goToSleep() {
#ifdef DECENZA_SIMULATOR
    if (m_simulationMode && m_simulator) {
        m_simulator->goToSleep();
        return true;
    }
#endif

    // Never send sleep during a firmware flash: writing to REQUESTED_STATE
    // mid-flash can disrupt the bootloader and risk bricking.
    if (m_firmwareFlashInProgress) {
        DEVICE_WARN(QStringLiteral("Sleep requested during firmware flash, dropping"));
        return false;
    }

    m_wakeOwed = false;  // a later sleep supersedes a wake still owed to the connect

    if (m_profileUploadInProgress) {
        DEVICE_LOG(QStringLiteral("Sleep requested during profile upload, deferring until "
                                  "upload completes"));
        m_sleepPendingAfterUpload = true;
        return false;
    }

    // While connecting, the connect sends this sleep instead of its wake.
    if (m_connecting) {
        if (!isConnected()) {
            // Before the characteristics are ready a write can only fail, and
            // its failure is reported as a DE1 link fault (it latched the scale
            // to BALANCED on an SM-X210, 2026-09-19), so hold it for the connect.
            m_connectSleep = ConnectSleep::Owed;
            DEVICE_INFO(QStringLiteral("Sleep requested while the DE1 is still connecting; "
                                       "it will be sent once the connection is ready"));
            return false;
        }
        // Ready enough to carry it; the connect must still not follow it with a
        // wake. Sent counts the write, not its delivery: writeUrgent() is queue
        // POSITION (bletransport.cpp:151-155), so an abandoned write loses this
        // sleep. Accepted.
        m_connectSleep = ConnectSleep::Sent;
    }

    if (!m_transport) return false;
    clearTransportQueue();

    writeRequestedState(DE1::State::Sleep, StateWrite::Urgent);
    return true;
}

void DE1Device::wakeUp() {
    // Mirror of goToSleep(): before the characteristics are ready, the wake is
    // owed to the connect, which sends the Idle even if the app is asleep.
    if (m_connecting && !isConnected()) {
        if (m_connectSleep == ConnectSleep::Owed) {
            // Resolves goToSleep()'s INFO "it will be sent once the connection
            // is ready". Only for Owed: one already Sent cannot be unsent.
            DEVICE_INFO(QStringLiteral("Wake requested while still connecting; the sleep "
                                       "requested earlier will not be sent"));
        }
        oweWakeToConnect();
        return;
    }
    // No link at all: a write could only be dropped, so the next connect owes
    // the wake (auto-wake, MQTT, REST and a screensaver tap all land here).
    if (!m_connecting && !isConnected()) {
        DEVICE_INFO(QStringLiteral("Wake requested while the DE1 is disconnected; it will be "
                                   "sent once connected"));
        oweWakeToConnect();
        return;
    }
    requestState(DE1::State::Idle);
}

void DE1Device::clearCommandQueue() {
    if (m_profileUploadInProgress) {
        finishProfileUpload(false, QStringLiteral("command queue cleared during upload"));
    }
    m_sleepPendingAfterUpload = false;
    m_sawStopWritePending = false;
    m_lastSawTriggerMs = 0;
    m_lastSawWriteMs = 0;
    clearTransportQueue();
}

void DE1Device::clearTransportQueue() {
    if (!m_transport || m_transport->clearQueue() == 0)
        return;

    // Acknowledged purges have already left the queue.
    if (m_steamPurgeRequest == SteamPurgeRequest::Pending)
        m_steamPurgeRequest = SteamPurgeRequest::None;
    m_lastMMRValues.clear();
    if (!m_pendingShotSettings.isEmpty()) {
        // A discarded write and its read-back never reach the machine.
        // An identical request (including GHC Steam) must be able to retry.
        m_shotSettingsNeedRetry = true;
        m_pendingShotSettings.clear();
    }
}

void DE1Device::uploadProfile(const Profile& profile) {
#ifdef DECENZA_SIMULATOR
    if (m_simulationMode && m_simulator) {
        m_simulator->setProfile(profile);
    }
#endif

    if (!m_transport) return;
    if (dropDeviceWriteIfFirmwareFlash("uploadProfile")) {
        // Emit so ProfileManager's m_uploadInFlight gate is always released.
        emit profileUploaded(false, QStringLiteral("firmware flash in progress"));
        return;
    }

    // Attach the ACK listener BEFORE queuing writes so we observe every
    // writeComplete for this upload.
    QList<QByteArray> frames = profile.toFrameBytes();
    startProfileUploadTracking(profile.title(), frames);

    m_transport->write(DE1::Characteristic::HEADER_WRITE, profile.toHeaderBytes());
    for (const QByteArray& frame : frames) {
        m_transport->write(DE1::Characteristic::FRAME_WRITE, frame);
    }
    writeTankPreheatForProfile(profile);
}

// de1app's de1_send_shot_frames writes this MMR with every shot-frame send:
// tank_desired_water_temperature for advanced (settings_2c) profiles, 0 for
// all others, an artifact of its UI. We honor the parsed field on every
// profile type. 0 disables preheat; 45 is de1app's range-check ceiling.
void DE1Device::writeTankPreheatForProfile(const Profile& profile) {
    const uint32_t tankTemp = static_cast<uint32_t>(
        qBound(0, qRound(profile.tankDesiredWaterTemperature()), 45));
    writeMMR(DE1::MMR::TANK_TEMP_THRESHOLD, tankTemp,
             QStringLiteral("profile tank preheat"));
}

// -- Profile upload frame-ACK verification --
//
// The FRAME_WRITE ACK echoes the leading byte (FrameToWrite) of the accepted
// frame. Like confirm_de1_send_shot_frames_worked in de1app's de1_comms.tcl,
// we compare those echoes with the queued frames to catch drops or reorders.

void DE1Device::onWriteAbandoned(const QBluetoothUuid& uuid, const QByteArray& data) {
    if (m_steamPurgeRequest == SteamPurgeRequest::Pending && isSteamPurgeWrite(uuid, data))
        m_steamPurgeRequest = SteamPurgeRequest::None;

    if (uuid != DE1::Characteristic::WRITE_TO_MMR || data.size() < 4) return;

    // m_lastMMRValues is recorded at DISPATCH, so after an abandoned write it is
    // a false claim: the next write of that value would be elided as unchanged
    // and the setting unreachable for the connection. Dropping the entry turns
    // a permanent loss back into a transient one.
    const uint32_t address = (static_cast<uint32_t>(static_cast<uint8_t>(data[1])) << 16)
                           | (static_cast<uint32_t>(static_cast<uint8_t>(data[2])) << 8)
                           |  static_cast<uint32_t>(static_cast<uint8_t>(data[3]));

    m_lastMMRValues.remove(address);

    // The transport's own line can only say "20 bytes to a005"; this is the
    // only record of which setting did not land.
    MMR_WARN(QStringLiteral("write ABANDONED for %1 — the setting did not reach "
                            "the machine. Cached value dropped so a later write of "
                            "the same value is not skipped as unchanged.")
                 .arg(DE1::MMR::describeAddress(address)));
}

qsizetype DE1Device::discardQueuedProfileWrites() {
    if (!m_transport) return 0;

    // uploadProfile() is the only producer of HEADER_WRITE and FRAME_WRITE, so
    // the characteristic alone identifies this operation's work. Not the
    // tank-preheat MMR write: it shares WRITE_TO_MMR with unrelated settings,
    // and a stale queued preheat is at worst one superseded write. Since no
    // MMR write is discarded, m_lastMMRValues needs no invalidation.
    const qsizetype dropped = m_transport->discardQueued(
        {DE1::Characteristic::HEADER_WRITE, DE1::Characteristic::FRAME_WRITE});
    if (dropped > 0) {
        DEVICE_LOG(QStringLiteral("Discarded %1 queued profile write(s) from a "
                                  "superseded or failed upload")
                       .arg(dropped));
    }
    return dropped;
}

void DE1Device::startProfileUploadTracking(const QString& profileTitle,
                                           const QList<QByteArray>& frames)
{
    // Surface a still-in-flight attempt as a failure rather than drop it. Its
    // queued frames are discarded inside finishProfileUpload(false); only a
    // producer withdraws its own work (de1app's rule).
    if (m_profileUploadInProgress) {
        finishProfileUpload(false, QStringLiteral("superseded by a new upload"));
    }

    m_uploadProfileTitle = profileTitle;
    m_uploadExpectedFrameBytes.clear();
    m_uploadExpectedFrameBytes.reserve(frames.size());
    for (const QByteArray& frame : frames) {
        m_uploadExpectedFrameBytes.append(frame.isEmpty()
                                              ? 0
                                              : static_cast<uint8_t>(frame.at(0)));
    }
    m_uploadSeenFrameBytes.clear();
    m_uploadSeenFrameBytes.reserve(frames.size());
    m_uploadHeaderAcked = false;

    m_profileUploadInProgress = true;

    m_uploadConnection = connect(m_transport, &DE1Transport::writeComplete, this,
                                 &DE1Device::onProfileUploadWriteComplete);

    m_uploadTimeoutTimer.start();
}

void DE1Device::onProfileUploadWriteComplete(const QBluetoothUuid& uuid,
                                             const QByteArray& data)
{
    if (uuid == DE1::Characteristic::HEADER_WRITE) {
        // Every HEADER_WRITE completion is a barrier: earlier FRAME_WRITE acks
        // belong to a batch queued before ours (notably sendInitialSettings()'s
        // basic profile on every (re)connect).
        m_uploadSeenFrameBytes.clear();
        m_uploadHeaderAcked = true;
    } else if (uuid == DE1::Characteristic::FRAME_WRITE) {
        if (!m_uploadHeaderAcked) return;
        m_uploadSeenFrameBytes.append(data.isEmpty()
                                          ? 0
                                          : static_cast<uint8_t>(data.at(0)));
    } else {
        return;
    }

    const bool allFrames =
        m_uploadSeenFrameBytes.size() >= m_uploadExpectedFrameBytes.size();
    const bool allRequired = m_uploadHeaderAcked && allFrames;
    if (!allRequired) return;

    bool sequenceMatches =
        (m_uploadSeenFrameBytes.size() == m_uploadExpectedFrameBytes.size());
    if (sequenceMatches) {
        for (qsizetype i = 0; i < m_uploadExpectedFrameBytes.size(); ++i) {
            if (m_uploadSeenFrameBytes[i] != m_uploadExpectedFrameBytes[i]) {
                sequenceMatches = false;
                break;
            }
        }
    }

    if (!sequenceMatches) {
        auto formatSeq = [](const QList<uint8_t>& seq) {
            QStringList parts;
            parts.reserve(seq.size());
            for (uint8_t b : seq) {
                parts.append(QString::asprintf("0x%02X", b));
            }
            return QStringLiteral("[") + parts.join(QStringLiteral(", "))
                   + QStringLiteral("]");
        };
        finishProfileUpload(
            false,
            QStringLiteral(
                "frame sequence mismatch (expected %1, got %2). Profile \"%3\" "
                "was likely NOT correctly loaded on the DE1.")
                .arg(formatSeq(m_uploadExpectedFrameBytes))
                .arg(formatSeq(m_uploadSeenFrameBytes))
                .arg(m_uploadProfileTitle));
        return;
    }

    finishProfileUpload(true);
}

void DE1Device::finishProfileUpload(bool success, const QString& reason)
{
    if (!m_profileUploadInProgress) return;

    m_uploadTimeoutTimer.stop();
    if (m_uploadConnection) {
        QObject::disconnect(m_uploadConnection);
        m_uploadConnection = {};
    }
    m_profileUploadInProgress = false;

    // A failed upload withdraws its own remaining frames (#1466). ProfileManager
    // never overlaps ATTEMPTS (m_uploadInFlight, profilemanager.cpp:2069), but
    // the 10 s m_uploadTimeoutTimer can expire while a timing-out write holds the
    // link, and the retry then queued behind every frame of the failed attempt.
    if (!success)
        discardQueuedProfileWrites();

    if (success) {
        // Starts the settle window for a startEspresso() queued right behind
        // this upload (the recipe-activation path).
        m_lastProfileUploadCompleteMs = monotonicMsNow();
        // INFO both ways: it answers "my shot ran the wrong curve" from the log.
        DEVICE_INFO(QStringLiteral("Profile upload verified — %1 frame(s) ACKed in order for "
                                  "profile %2")
                        .arg(m_uploadExpectedFrameBytes.size())
                        .arg(m_uploadProfileTitle));
    } else {
        DEVICE_WARN(QStringLiteral("Profile upload FAILED — %1")
                        .arg(reason.isEmpty() ? QStringLiteral("unknown reason") : reason));
    }

    m_uploadExpectedFrameBytes.clear();
    m_uploadSeenFrameBytes.clear();
    m_uploadHeaderAcked = false;
    m_uploadProfileTitle.clear();

    emit profileUploaded(success, reason);

    // On failure the deferred sleep is dropped: we can't vouch for the DE1's
    // profile state. The caller can re-issue goToSleep().
    if (m_sleepPendingAfterUpload) {
        m_sleepPendingAfterUpload = false;
        if (success) {
            DEVICE_LOG(QStringLiteral("Profile upload complete, now sending deferred sleep"));
            goToSleep();
        }
    }
}

QByteArray DE1Device::buildMMRPayload(uint32_t address, uint32_t value) {
    QByteArray data(20, 0);
    data[0] = 0x04;
    data[1] = (address >> 16) & 0xFF;
    data[2] = (address >> 8) & 0xFF;
    data[3] = address & 0xFF;
    data[4] = value & 0xFF;
    data[5] = (value >> 8) & 0xFF;
    data[6] = (value >> 16) & 0xFF;
    data[7] = (value >> 24) & 0xFF;
    return data;
}

void DE1Device::setFirmwareFlashInProgress(bool inProgress) {
    if (m_firmwareFlashInProgress == inProgress) return;
    m_firmwareFlashInProgress = inProgress;
    // DEBUG: the flash's own progress is the story; this is how it is enforced.
    FW_LOG(QStringLiteral("MMR-write guard %1")
               .arg(inProgress ? QStringLiteral("ENGAGED") : QStringLiteral("cleared")));
}

bool DE1Device::dropDeviceWriteIfFirmwareFlash(const char* label) const {
    if (!m_firmwareFlashInProgress) return false;
    DEVICE_WARN(QStringLiteral("%1 DROPPED (firmware flash in progress)")
                           .arg(QString::fromLatin1(label)));
    return true;
}

bool DE1Device::dropIfFirmwareFlashInProgress(uint32_t address, uint32_t value,
                                              const QString& reason,
                                              const char* label) const {
    if (!m_firmwareFlashInProgress) return false;
    MMR_WARN(QStringLiteral("%1 DROPPED (firmware flash in progress): %2%3")
                        .arg(QString::fromLatin1(label),
                             DE1::MMR::describeRegister(address, value),
                             reason.isEmpty() ? QString()
                                              : QStringLiteral(" [%1]").arg(reason)));
    return true;
}

void DE1Device::writeMMR(uint32_t address, uint32_t value,
                         const QString& reason, bool force) {
    if (!m_transport) return;

    // Dropped noisily during a flash (see setFirmwareFlashInProgress) so a
    // regression shows in the logs. Dual-bank flash makes a corrupted upload
    // recoverable, but a second 15-minute upload over BLE is worth preventing.
    if (dropIfFirmwareFlashInProgress(address, value, reason, "write")) {
        return;
    }

    const QString reasonSuffix = reason.isEmpty()
        ? QString() : QStringLiteral(" [%1]").arg(reason);

    // Dedup, as setShotSettings does (PR Kulitorum/Decenza#773): convergent callers
    // (applyFlushSettings/applySteamSettings/applyHotWaterSettings/
    // sendMachineSettings) re-apply the same values on page activation,
    // preset selection, slider commit and GHC operation entry.
    auto it = m_lastMMRValues.constFind(address);
    const bool valueUnchanged = (it != m_lastMMRValues.constEnd() && it.value() == value);

    if (!force && valueUnchanged) {
        // Once per distinct (register, value, caller) per session — see m_mmrSkipLog.
        // KEY IS THE TEXT: onTransportDisconnected() prints the keys flushAll()
        // returns (logcollapse.h), so any other key flushes a fragment. Keying
        // on the caller would also re-emit on every alternation, since shouldLog
        // emits whenever the text changes (logcollapse.h:81).
        const QString text = QStringLiteral("write skipped: %1 unchanged%2")
                                 .arg(DE1::MMR::describeRegister(address, value),
                                      reasonSuffix);
        LogCollapse::Collapsed collapsed;
        if (m_mmrSkipLog.shouldLog(text, text, QDateTime::currentMSecsSinceEpoch(), &collapsed)) {
            MMR_LOG(text + LogCollapse::suffix(collapsed));
        }
        return;
    }

    // Log every dispatched write, so a "Write timeout" can be traced to the
    // write that started it (#1309). Three tags keep grep counts accurate:
    //   "write:"       — value changed since the last write to this address.
    //   "retry-write:" — force=true + unchanged with a "-retry" reason suffix.
    //                    No caller produces it today; kept so such lines never
    //                    count as keepalives.
    //   "keepalive:"   — force=true + unchanged from any other caller; in
    //                    practice BatteryManager's 60 s USB-charger refresh.
    QString tag;
    if (!valueUnchanged) {
        tag = QStringLiteral("write");
    } else if (reason.endsWith(QStringLiteral("-retry"))) {
        tag = QStringLiteral("retry-write");
    } else {
        tag = QStringLiteral("keepalive");
    }
    const QString msg = QStringLiteral("%1: %2%3")
        .arg(tag, DE1::MMR::describeRegister(address, value), reasonSuffix);

    // Only the keepalive tag is collapsed; the other two are rare and are what a
    // wedge investigation reads (#1309).
    if (tag == QLatin1String("keepalive")) {
        LogCollapse::Collapsed collapsed;
        const QString key = QString::number(address, 16);
        if (m_keepaliveLog.shouldLog(key, msg, QDateTime::currentMSecsSinceEpoch(), &collapsed))
            MMR_LOG(msg + m_keepaliveLog.suffix(collapsed));
    } else {
        MMR_LOG(msg);
    }

    m_lastMMRValues.insert(address, value);
    m_transport->write(DE1::Characteristic::WRITE_TO_MMR, buildMMRPayload(address, value));
}

void DE1Device::writeMMRUrgent(uint32_t address, uint32_t value, const QString& reason) {
    if (!m_transport) return;

    if (dropIfFirmwareFlashInProgress(address, value, reason, "write urgent")) {
        return;
    }

    const QString reasonSuffix = reason.isEmpty()
        ? QString() : QStringLiteral(" [%1]").arg(reason);
    MMR_LOG(QStringLiteral("write urgent: %1%2")
                .arg(DE1::MMR::describeRegister(address, value), reasonSuffix));

    m_lastMMRValues.insert(address, value);
    m_transport->writeUrgent(DE1::Characteristic::WRITE_TO_MMR, buildMMRPayload(address, value));
}

// ----- Firmware update (A009 / A006) -------------------------------------

void DE1Device::setSimulatedFirmwareBuild(int build) {
    if (!m_simulationMode) return;
    m_firmwareBuildNumber = build;
    m_firmwareVersion = QStringLiteral("BLE v4.0.0, API v4\nFW v10.5.0, API v250\npcb=1.3, model=DE1PRO, firmware=v%1").arg(build);
    emit firmwareVersionChanged();
}

void DE1Device::requestFirmwareSleep() {
#ifdef DECENZA_SIMULATOR
    if (m_simulationMode) {
        if (m_simulator) m_simulator->goToSleep();
        setSimulatedState(DE1::State::Sleep, DE1::SubState::Ready);
        return;
    }
#endif
    if (!m_transport) return;
    writeRequestedState(DE1::State::Sleep, StateWrite::Normal);
}

void DE1Device::writeFWMapRequest(uint8_t fwToErase, uint8_t fwToMap,
                                  std::array<uint8_t, 3> firstError) {
    if (!m_transport) {
        FW_WARN(QStringLiteral("writeFWMapRequest dropped: no transport"));
        return;
    }
    const QByteArray packet = DE1::Firmware::buildFWMapRequest(fwToErase, fwToMap, firstError);
    FW_LOG(QStringLiteral("A009 write FWMapRequest: %1")
               .arg(QString::fromLatin1(packet.toHex(' '))));
    m_transport->write(DE1::Characteristic::FW_MAP_REQUEST, packet);
}

void DE1Device::writeFirmwareChunk(uint32_t address, const QByteArray& payload16) {
    if (!m_transport) return;
    QByteArray packet = DE1::Firmware::buildChunk(address, payload16);
    if (packet.isEmpty()) {
        // buildChunk rejects payload size != 16.
        return;
    }
    // Does NOT touch m_lastMMRValues; see the header's firmware-update section.
    m_transport->write(DE1::Characteristic::WRITE_TO_MMR, packet);
}

void DE1Device::subscribeFirmwareNotifications() {
    if (!m_transport) {
        FW_WARN(QStringLiteral("subscribeFirmwareNotifications dropped: no transport"));
        return;
    }
    FW_LOG(QStringLiteral("Subscribing to A009 (FW_MAP_REQUEST) notifications"));
    m_transport->subscribe(DE1::Characteristic::FW_MAP_REQUEST);
}

void DE1Device::setUsbChargerOn(bool on, bool force) {
    bool stateChanged = (m_usbChargerOn != on);

    if (!stateChanged && !force) {
        return;
    }

    if (stateChanged) {
        m_usbChargerOn = on;
    }

    // force=true bypasses writeMMR's dedup: the DE1's 10-min auto-enable
    // timeout silently overrides a value that is not reasserted.
    writeMMR(DE1::MMR::USB_CHARGER, on ? 1 : 0,
             QStringLiteral("setUsbChargerOn"), force);

    if (stateChanged) {
        emit usbChargerOnChanged();
    }
}

void DE1Device::setUsbChargerOnUrgent(bool on) {
    if (!m_transport) {
        DEVICE_WARN(QStringLiteral("setUsbChargerOnUrgent: no transport, cannot set charger %1")
                        .arg(on ? QStringLiteral("ON") : QStringLiteral("OFF")));
        return;
    }
    bool stateChanged = (m_usbChargerOn != on);
    if (stateChanged) {
        m_usbChargerOn = on;
    }
    writeMMRUrgent(DE1::MMR::USB_CHARGER, on ? 1 : 0,
                   QStringLiteral("setUsbChargerOnUrgent"));
    if (stateChanged) {
        emit usbChargerOnChanged();
    }
}

void DE1Device::setWaterRefillLevel(int refillPointMm) {
    if (!m_transport) return;
    if (dropDeviceWriteIfFirmwareFlash("setWaterRefillLevel")) return;
    QByteArray data;
    data.append(BinaryCodec::encodeShortBE(BinaryCodec::encodeU16P8(0)));
    data.append(BinaryCodec::encodeShortBE(BinaryCodec::encodeU16P8(static_cast<double>(refillPointMm))));

    WATER_LOG(QStringLiteral("write: StartFillLevel = %1 mm").arg(refillPointMm));
    m_transport->write(DE1::Characteristic::WATER_LEVELS, data);
}

void DE1Device::setFlowCalibrationMultiplier(double multiplier) {
    uint32_t value = static_cast<uint32_t>(1000.0 * multiplier);
    writeMMR(DE1::MMR::FLOW_CALIBRATION, value,
             QStringLiteral("setFlowCalibrationMultiplier"));
}

void DE1Device::setRefillKitPresent(int value) {
    writeMMR(DE1::MMR::REFILL_KIT, static_cast<uint32_t>(value),
             QStringLiteral("setRefillKitPresent"));
}

void DE1Device::requestRefillKitStatus() {
    if (!m_transport) return;
    issueMMRReadWithRetry(DE1::MMR::REFILL_KIT, QStringLiteral("refill kit status"));
}

// ---- Sensor calibration (A012) --------------------------------------------

namespace {

QString calibrationTargetName(DE1::Calibration::Target target) {
    switch (target) {
        case DE1::Calibration::Target::Flow:        return QStringLiteral("flow");
        case DE1::Calibration::Target::Pressure:    return QStringLiteral("pressure");
        case DE1::Calibration::Target::Temperature: return QStringLiteral("temperature");
    }
    return QStringLiteral("unknown");
}

QString calibrationCommandName(DE1::Calibration::Command command) {
    switch (command) {
        case DE1::Calibration::Command::ReadCurrent:  return QStringLiteral("read");
        case DE1::Calibration::Command::Write:        return QStringLiteral("write");
        case DE1::Calibration::Command::ResetFactory: return QStringLiteral("restore factory");
        case DE1::Calibration::Command::ReadFactory:  return QStringLiteral("read factory");
    }
    return QStringLiteral("unknown");
}

}  // namespace

bool DE1Device::sendCalibration(DE1::Calibration::Target target,
                                DE1::Calibration::Command command,
                                double reported,
                                double measured) {
#ifdef DECENZA_SIMULATOR
    if (m_simulationMode) {
        simulateCalibrationReply(target, command, reported, measured);
        return true;
    }
#endif
    if (!m_transport) {
        // Loud, so a refused request differs from one never made.
        CAL_WARN("Sensor") << "cannot" << calibrationCommandName(command)
                           << calibrationTargetName(target) << "— no transport";
        return false;
    }
    if (dropDeviceWriteIfFirmwareFlash("sendCalibration")) {
        // dropDeviceWriteIfFirmwareFlash logs on [DE1]; repeated here so one
        // [Calibration] grep tells the whole story.
        CAL_WARN("Sensor") << "cannot" << calibrationCommandName(command)
                           << calibrationTargetName(target) << "— firmware flash in progress";
        return false;
    }

    DE1::Calibration::Record record;
    // Both keys are sourced in de1characteristics.h.
    record.writeKey = (command == DE1::Calibration::Command::Write)
                          ? DE1::Calibration::WRITE_KEY
                          : DE1::Calibration::READ_KEY;
    record.command  = command;
    record.target   = target;
    record.reported = reported;
    record.measured = measured;

    // INFO: "why did my pressure calibration change" is a user question.
    CAL_INFO("Sensor") << calibrationCommandName(command) << calibrationTargetName(target)
                       << "reported=" << reported << "measured=" << measured;

    m_transport->write(DE1::Characteristic::CALIBRATION, DE1::Calibration::packRecord(record));
    return true;
}

bool DE1Device::readCalibration(int target) {
    if (!isCalibrationTarget(target)) {
        CAL_WARN("Sensor") << "read refused, target out of range:" << target;
        return false;
    }
    return sendCalibration(static_cast<DE1::Calibration::Target>(target),
                           DE1::Calibration::Command::ReadCurrent, 0.0, 0.0);
}

void DE1Device::clearCalibrationCache() {
    bool had = false;
    for (int i = 0; i < kCalibrationTargets; ++i) {
        had = had || m_storedCalibration[i].has_value();
        m_storedCalibration[i].reset();
    }
    if (!had) return;
    // Explains the wizard's Apply going unavailable mid-session.
    CAL_INFO("Sensor") << "calibration cache cleared — values belong to one machine";
    emit calibrationChanged();
}

#ifdef DECENZA_SIMULATOR
// A simulated machine's answer, a MODEL of behaviour measured on a real DE1
// (2026-08-29): a write moves the stored offset by a TENTH of (measured -
// reported), +0.2 -> +0.02 and +0.4 -> +0.04. Reads all return the current
// stored value, CalCommand 3 included.
void DE1Device::simulateCalibrationReply(DE1::Calibration::Target target,
                                         DE1::Calibration::Command command,
                                         double reported,
                                         double measured) {
    const int index = static_cast<int>(target);
    if (!isCalibrationTarget(index)) return;

    if (command == DE1::Calibration::Command::Write) {
        m_simStoredCalibration[index] += (measured - reported) * kFirmwareCorrectionFraction;
        CAL_INFO("Sensor") << "simulated machine stored"
                           << calibrationTargetName(target)
                           << "calibration =" << m_simStoredCalibration[index];
    }

    DE1::Calibration::Record reply;
    // WriteKey 0 marks a value-carrying reply, as the machine marks one.
    reply.writeKey = DE1::Calibration::REPLY_VALUE_KEY;
    reply.command  = command;
    reply.target   = target;
    reply.measured = m_simStoredCalibration[index];
    parseCalibration(DE1::Calibration::packRecord(reply));
}
#endif


double DE1Device::storedCalibration(int target) const {
    if (!isCalibrationTarget(target)) return 0.0;
    return m_storedCalibration[target].value_or(0.0);
}

bool DE1Device::hasStoredCalibration(int target) const {
    return isCalibrationTarget(target) && m_storedCalibration[target].has_value();
}

// A012 carries three kinds of traffic: echoes of our reads, echoes of our
// writes, and the machine's real stored value. Only the last has WriteKey == 0
// (de1app's calibration_ble_received, de1plus/bluetooth.tcl:3344), and only the
// last may update anything, or a REFUSED write would look like it succeeded.
void DE1Device::parseCalibration(const QByteArray& data) {
    const auto record = DE1::Calibration::parseRecord(data);
    if (!record) {
        CAL_WARN("Sensor") << "unparseable calibration reply,"
                           << data.size() << "bytes:" << data.toHex(' ');
        return;
    }

    if (!DE1::Calibration::replyCarriesValue(*record)) {
        // Expected: every read and write we send comes back this way.
        CAL_DETAIL("Sensor") << "echo for" << calibrationTargetName(record->target)
                             << calibrationCommandName(record->command);
        return;
    }

    const int index = static_cast<int>(record->target);
    if (!isCalibrationTarget(index)) return;

    // Every value-carrying reply is the CURRENT stored offset, whatever command
    // it answers (measured on hardware: CalCommand 3 "read factory" matches
    // CalCommand 0), so one slot per target.
    auto& slot = m_storedCalibration[index];

    if (slot.has_value() && qFuzzyCompare(*slot + 1.0, record->measured + 1.0)) {
        // NOT silent: a firmware-REFUSED write lands here, answering with the
        // pre-write value, and must differ from no reply at all.
        CAL_DETAIL("Sensor") << "stored" << calibrationTargetName(record->target)
                             << "confirmed unchanged at" << record->measured;
        return;
    }

    slot = record->measured;
    CAL_INFO("Sensor") << "stored" << calibrationTargetName(record->target)
                       << "calibration =" << record->measured;
    emit calibrationChanged();
}

int DE1Device::bucketHeaterVoltage(int raw) {
    // 0 means "we could not classify this", NOT "the machine does not know":
    // what the DE1 emits when it has not measured is not established.
    // The bands and the above-1000 subtraction are from decaid's
    // De1HeaterVoltage.fromInt (lib/src/models/device/de1_interface.dart:134),
    // which explains >1000 as "already set", i.e. told rather than measured.
    int volts = raw > 1000 ? raw - 1000 : raw;
    if (volts >= 90 && volts <= 150) return 120;
    if (volts >= 180 && volts <= 260) return 230;
    if (raw != 0) {
        // Renders identically to "nothing reported", so name it here.
        CAL_WARN("Sensor") << "heater voltage readback" << raw
                           << "falls in neither band — showing as unknown";
    }
    return 0;
}

void DE1Device::setHeaterVoltage(int volts) {
    // Refuse rather than clamp: a caller asking for something between the two
    // legal values is confused, not approximating.
    if (volts != 120 && volts != 230) {
        CAL_WARN("Sensor") << "heater voltage refused, expected 120 or 230, got" << volts;
        return;
    }
    // writeMMR returns unlogged without a transport, so check before the INFO.
    if (!m_transport) {
        CAL_WARN("Sensor") << "heater voltage" << volts << "not sent — no transport";
        return;
    }
#ifdef DECENZA_SIMULATOR
    if (m_simulationMode) {
        CAL_INFO("Sensor") << "heater voltage =" << volts << "(simulated)";
        if (m_heaterVoltage != volts) {
            m_heaterVoltage = volts;
            emit heaterVoltageChanged();
        }
        return;
    }
#endif
    CAL_INFO("Sensor") << "heater voltage =" << volts;
    writeMMR(DE1::MMR::HEATER_VOLTAGE, static_cast<uint32_t>(volts),
             QStringLiteral("setHeaterVoltage"));
    // Read back: HEATER_VOLTAGE is otherwise read only at connect, so the
    // display would stay on the OLD voltage for the session.
    issueMMRReadWithRetry(DE1::MMR::HEATER_VOLTAGE, QStringLiteral("heater voltage"));
}

void DE1Device::sendInitialSettings() {
    if (!m_transport) return;

    // No USB charger write here: BatteryManager owns the port and applies its
    // decision on connectedChanged, which onTransportConnected() emits before
    // calling this. A write here ran second and overrode it for up to 60 s.

    // Fan temperature threshold: the fan runs only above it; 0 = always on
    // (the DE1 firmware default).
    writeMMR(DE1::MMR::FAN_THRESHOLD, m_settings ? m_settings->fanThreshold() : 60,
             QStringLiteral("connect-setup"));

    // Heater tweaks — matches de1app's set_heater_tweaks()
    const QString kTweaks = QStringLiteral("heater-tweaks");
    if (m_settings) {
        writeMMR(DE1::MMR::PHASE1_FLOW_RATE, m_settings->heaterWarmupFlow(), kTweaks);
        writeMMR(DE1::MMR::PHASE2_FLOW_RATE, m_settings->heaterTestFlow(), kTweaks);
        writeMMR(DE1::MMR::HOT_WATER_IDLE_TEMP, m_settings->heaterIdleTemp(), kTweaks);
        writeMMR(DE1::MMR::ESPRESSO_WARMUP_TIMEOUT, m_settings->heaterWarmupTimeout(), kTweaks);
        writeMMR(DE1::MMR::HOT_WATER_FLOW_RATE, m_settings->hotWaterFlowRate(), kTweaks);
        writeMMR(DE1::MMR::STEAM_TWO_TAP_STOP, m_settings->steamTwoTapStop() ? 1 : 0, kTweaks);
        writeMMR(DE1::MMR::STEAM_HIGHFLOW_START, 70, kTweaks);
        writeMMR(DE1::MMR::TANK_TEMP_THRESHOLD, 0, kTweaks);
    } else {
        // No Settings object: de1app's documented defaults, tagged distinctly
        // from values a user chose.
        const QString kDefaults = QStringLiteral("heater-tweaks-defaults");
        writeMMR(DE1::MMR::PHASE1_FLOW_RATE, 20, kDefaults);
        writeMMR(DE1::MMR::PHASE2_FLOW_RATE, 40, kDefaults);
        writeMMR(DE1::MMR::HOT_WATER_IDLE_TEMP, 990, kDefaults);
        writeMMR(DE1::MMR::ESPRESSO_WARMUP_TIMEOUT, 10, kDefaults);
        writeMMR(DE1::MMR::HOT_WATER_FLOW_RATE, 10, kDefaults);
        writeMMR(DE1::MMR::STEAM_TWO_TAP_STOP, 1, kDefaults);
        writeMMR(DE1::MMR::STEAM_HIGHFLOW_START, 70, kDefaults);
        writeMMR(DE1::MMR::TANK_TEMP_THRESHOLD, 0, kDefaults);
    }

    // No profile here, unlike de1app (later_new_de1_connection_setup →
    // de1_send_shot_frames): the user's profile and steam/hot-water settings
    // go out from MainController::applyAllSettings() on initialSettingsComplete.
    // Hardcoded stand-ins would briefly set wrong values on the DE1 and pollute
    // the drift detector's commanded state.

    issueMMRReadWithRetry(DE1::MMR::GHC_INFO, QStringLiteral("GHC info"));

    // Identity reads populate the third line of the firmware version string.
    issueMMRReadWithRetry(DE1::MMR::CPU_BOARD_MODEL, QStringLiteral("CPU board model"));
    issueMMRReadWithRetry(DE1::MMR::MACHINE_MODEL, QStringLiteral("machine model"));
    issueMMRReadWithRetry(DE1::MMR::FIRMWARE_VERSION, QStringLiteral("firmware build number"));
    issueMMRReadWithRetry(DE1::MMR::HEATER_VOLTAGE, QStringLiteral("heater voltage"));
    issueMMRReadWithRetry(DE1::MMR::SERIAL_NUMBER, QStringLiteral("serial number"));

    requestRefillKitStatus();

    // MainController applies user settings (profile upload, steam/hotwater/
    // flush settings, water refill level, flow calibration) on this.
    emit initialSettingsComplete();
}

void DE1Device::setShotSettings(double steamTemp, int steamDuration,
                                double hotWaterTemp, int hotWaterVolume,
                                double groupTemp,
                                const QString& reason) {
    // Simulation leaves m_lastShotSettingsPayload untouched: drift detection
    // runs only against real DE1 indications.
#ifdef DECENZA_SIMULATOR
    if (m_simulationMode && m_simulator) {
        m_simulator->setTargetSteamTemp(steamTemp);
        m_commandedSteamTargetC = steamTemp;
        m_commandedSteamDurationSec = steamDuration;
        m_commandedHotWaterTempC = hotWaterTemp;
        m_commandedHotWaterVolMl = hotWaterVolume;
        m_commandedGroupTargetC = groupTemp;
        return;
    }
#endif
    if (!m_transport) return;
    if (dropDeviceWriteIfFirmwareFlash("setShotSettings")) return;
    QByteArray data(9, 0);
    data[0] = 0;  // SteamSettings flags
    data[1] = BinaryCodec::encodeU8P0(steamTemp);
    data[2] = BinaryCodec::encodeU8P0(steamDuration);
    data[3] = BinaryCodec::encodeU8P0(hotWaterTemp);
    data[4] = BinaryCodec::encodeU8P0(hotWaterVolume);
    data[5] = BinaryCodec::encodeU8P0(60);  // TargetHotWaterLength
    data[6] = BinaryCodec::encodeU8P0(200);  // TargetEspressoVol (safety limit, matches de1app)

    uint16_t groupTempEncoded = BinaryCodec::encodeU16P8(groupTemp);
    data[7] = (groupTempEncoded >> 8) & 0xFF;
    data[8] = groupTempEncoded & 0xFF;

    const QString reasonSuffix = reason.isEmpty()
        ? QString() : QStringLiteral(" [%1]").arg(reason);

    // Dedupe: several QML signals (DE1 state change, SteamPage activation,
    // pitcher clicks, +5s/-5s buttons) fire startSteamHeating() with the same
    // values in one steam session. Drift auto-heal resends go through
    // resendLastShotSettings() and bypass this.
    if (!m_shotSettingsNeedRetry && data == m_lastShotSettingsPayload) {
        // Once per distinct (payload, caller) per session — see m_shotSettingsSkipLog.
        const QString text = QStringLiteral(
            "write skipped: payload unchanged "
            "(steam=%1C duration=%2s hotWater=%3C vol=%4ml groupTemp=%5C)%6")
            .arg(steamTemp, 0, 'f', 1)
            .arg(steamDuration)
            .arg(hotWaterTemp, 0, 'f', 1)
            .arg(hotWaterVolume)
            .arg(groupTemp, 0, 'f', 2)
            .arg(reasonSuffix);
        LogCollapse::Collapsed collapsed;
        if (m_shotSettingsSkipLog.shouldLog(text, text, QDateTime::currentMSecsSinceEpoch(),
                                            &collapsed)) {
            SHOTSETTINGS_LOG(text + LogCollapse::suffix(collapsed));
        }
        return;
    }

    m_commandedSteamTargetC = steamTemp;
    m_commandedSteamDurationSec = steamDuration;
    m_commandedHotWaterTempC = hotWaterTemp;
    m_commandedHotWaterVolMl = hotWaterVolume;
    m_commandedGroupTargetC = groupTemp;
    m_lastShotSettingsPayload = data;
    pushPendingShotSettings({steamTemp, steamDuration, hotWaterTemp,
                             hotWaterVolume, groupTemp});

    // With parseShotSettings()'s "reported:" lines, this separates "never
    // wrote it", "the DE1 ignored us" and "stale indication crossed our write".
    SHOTSETTINGS_LOG(QStringLiteral(
        "write: steam=%1C duration=%2s hotWater=%3C vol=%4ml groupTemp=%5C%6")
        .arg(steamTemp, 0, 'f', 1)
        .arg(steamDuration)
        .arg(hotWaterTemp, 0, 'f', 1)
        .arg(hotWaterVolume)
        .arg(groupTemp, 0, 'f', 2)
        .arg(reasonSuffix));

    m_transport->write(DE1::Characteristic::SHOT_SETTINGS, data);

    // Read back: the firmware does NOT notify on SHOT_SETTINGS when written
    // (de1app doesn't subscribe either, de1_comms.tcl). BleTransport queues the
    // read behind this write, and the answer feeds drift detection.
    m_transport->read(DE1::Characteristic::SHOT_SETTINGS);
}

// Oldest matching unconfirmed write, or -1. Field-by-field, not by raw payload:
// bytes 5-6 are hardcoded on write and we assert only the five values we control.
qsizetype DE1Device::indexOfPendingShotSettings(const ShotSettingsValues& v) const {
    for (qsizetype i = 0; i < m_pendingShotSettings.size(); ++i) {
        const ShotSettingsValues& p = m_pendingShotSettings.at(i);
        if (std::abs(p.steamTargetC - v.steamTargetC) <= kShotSettingsTempToleranceC
            && p.steamDurationSec == v.steamDurationSec
            && std::abs(p.hotWaterTempC - v.hotWaterTempC) <= kShotSettingsTempToleranceC
            && p.hotWaterVolMl == v.hotWaterVolMl
            && std::abs(p.groupTargetC - v.groupTargetC) <= kShotSettingsTempToleranceC) {
            return i;
        }
    }
    return -1;
}

// Bounded because nothing guarantees an answer for every write (SerialTransport
// sends no read, a BLE read can be abandoned), and stale entries would let an
// old value keep passing as an echo.
void DE1Device::pushPendingShotSettings(const ShotSettingsValues& v) {
    m_shotSettingsNeedRetry = false;
    m_pendingShotSettings.append(v);
    if (m_pendingShotSettings.size() > kMaxPendingShotSettings) {
        m_pendingShotSettings.removeFirst();
    }
}

void DE1Device::parseShotSettings(const QByteArray& data) {
    // Wire format matches de1app's hotwater_steam_settings_spec:
    //   byte 0   SteamSettings flags (u8)
    //   byte 1   TargetSteamTemp     (u8p0, °C)
    //   byte 2   TargetSteamLength   (u8p0, seconds)
    //   byte 3   TargetHotWaterTemp  (u8p0, °C)
    //   byte 4   TargetHotWaterVol   (u8p0, ml)
    //   byte 5   TargetHotWaterLength(u8p0, seconds)
    //   byte 6   TargetEspressoVol   (u8p0, ml)
    //   bytes 7-8 TargetGroupTemp    (u16p8 big-endian, °C)
    if (data.size() < 9) {
        DEVICE_WARN(QStringLiteral("parseShotSettings: short payload, size=%1").arg(data.size()));
        m_expectedShotSettings = {};
        return;
    }
    const auto d = reinterpret_cast<const uint8_t*>(data.constData());
    const double steamTargetC = BinaryCodec::decodeU8P0(d[1]);
    const int steamDurationSec = static_cast<int>(BinaryCodec::decodeU8P0(d[2]));
    const double hotWaterTempC = BinaryCodec::decodeU8P0(d[3]);
    const int hotWaterVolMl = static_cast<int>(BinaryCodec::decodeU8P0(d[4]));
    const uint16_t groupRaw = BinaryCodec::decodeShortBE(data, 7);
    const double groupTargetC = BinaryCodec::decodeU16P8(groupRaw);

    SHOTSETTINGS_LOG(QStringLiteral(
        "reported: steam=%1C duration=%2s hotWater=%3C vol=%4ml group=%5C (%6 bytes)")
        .arg(steamTargetC, 0, 'f', 1)
        .arg(steamDurationSec)
        .arg(hotWaterTempC, 0, 'f', 1)
        .arg(hotWaterVolMl)
        .arg(groupTargetC, 0, 'f', 2)
        .arg(data.size()));

    // A match on an unconfirmed write is an in-flight echo, and every write
    // before it is superseded. No match means the report answers our newest
    // write, which is what the drift check is for. See m_pendingShotSettings.
    const ShotSettingsValues reported{steamTargetC, steamDurationSec,
                                      hotWaterTempC, hotWaterVolMl, groupTargetC};
    const qsizetype echoed = indexOfPendingShotSettings(reported);
    if (echoed >= 0) {
        m_expectedShotSettings = m_pendingShotSettings.at(echoed);
        m_pendingShotSettings.remove(0, echoed + 1);
    } else {
        m_expectedShotSettings = {m_commandedSteamTargetC, m_commandedSteamDurationSec,
                                  m_commandedHotWaterTempC, m_commandedHotWaterVolMl,
                                  m_commandedGroupTargetC};
    }

    m_deviceSteamTargetC = steamTargetC;
    m_deviceSteamDurationSec = steamDurationSec;
    m_deviceHotWaterTempC = hotWaterTempC;
    m_deviceHotWaterVolMl = hotWaterVolMl;
    m_deviceGroupTargetC = groupTargetC;

    emit shotSettingsReported(steamTargetC, steamDurationSec, hotWaterTempC, hotWaterVolMl, groupTargetC);
}

void DE1Device::resendLastShotSettings() {
    // Logged because MainController announces the resend before calling here;
    // DEBUG because an empty payload is the ordinary state before the first
    // write (tst_ShotSettings::resendLastShotSettingsNoOpBeforeFirstWrite).
    if (!m_transport || m_lastShotSettingsPayload.isEmpty()) {
        SHOTSETTINGS_LOG(QStringLiteral(
            "resend requested but nothing was sent — %1")
            .arg(!m_transport ? QStringLiteral("no transport")
                              : QStringLiteral("no payload retained (none written yet, or cleared on disconnect)")));
        return;
    }
    if (dropDeviceWriteIfFirmwareFlash("resendLastShotSettings")) return;
    SHOTSETTINGS_LOG(QStringLiteral(
        "resend: repeating last payload "
        "(steam=%1C duration=%2s hotWater=%3C vol=%4ml group=%5C)")
        .arg(m_commandedSteamTargetC, 0, 'f', 1)
        .arg(m_commandedSteamDurationSec)
        .arg(m_commandedHotWaterTempC, 0, 'f', 1)
        .arg(m_commandedHotWaterVolMl)
        .arg(m_commandedGroupTargetC, 0, 'f', 2));
    pushPendingShotSettings({m_commandedSteamTargetC, m_commandedSteamDurationSec,
                             m_commandedHotWaterTempC, m_commandedHotWaterVolMl,
                             m_commandedGroupTargetC});
    m_transport->write(DE1::Characteristic::SHOT_SETTINGS, m_lastShotSettingsPayload);
    // Read back, as setShotSettings() does, so the resend has its own answer.
    m_transport->read(DE1::Characteristic::SHOT_SETTINGS);
}
