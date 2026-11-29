#include "difluidr2.h"
#include "../bledeviceid.h"
#include "../protocol/de1characteristics.h"
#include "refractometerlogging.h"
#include "../transport/scalebletransport.h"

#include <QtEndian>
#include <cmath>
#include <utility>

// Aliases over the shared macros (refractometerlogging.h) rather than a
// hand-copied body. [Refractometer], not [Scale]: these share the scale BLE
// transports but are a different instrument, so a TDS problem and a weight
// problem are searchable apart from each other.
#define R2_LOG(msg)  REFRACTOMETER_LOG("DiFluidR2", msg)
#define R2_INFO(msg) REFRACTOMETER_INFO("DiFluidR2", msg)
#define R2_WARN(msg) REFRACTOMETER_WARN("DiFluidR2", msg)

// Protocol constants
static constexpr uint8_t PACKET_HEADER = 0xDF;
static constexpr int PACKET_MIN_LENGTH = 6;  // header(2) + func(1) + cmd(1) + datalen(1) + checksum(1)

// R2 test status codes (protocolR2.md "Device Status"), cross-checked against
// Beanconqueror's `diFluid.R2.action.test.status` enum. Returns an empty string for
// a code we have no name for — the caller always logs the number, so an unnamed
// code is still visible rather than silently swallowed.
//
// These names are read by people and by AI assistants triaging a user's log over
// MCP. "Status: 5" says nothing; "Average test ongoing" says the device is healthy
// and working, which is the difference between a bug report and a non-report.
static QString r2StatusName(uint8_t status) {
    switch (status) {
    case 0:  return QStringLiteral("Test finished");
    case 1:  return QStringLiteral("Calibration finished");
    case 2:
    case 3:  return QStringLiteral("reserved");
    case 4:  return QStringLiteral("Average test started");
    case 5:  return QStringLiteral("Average test ongoing");
    case 6:  return QStringLiteral("Average test finished");
    case 7:  return QStringLiteral("Loop test started");
    case 8:  return QStringLiteral("Loop test ongoing");
    case 9:  return QStringLiteral("Loop test finished");
    // The R2 emits 10 specifically to say an individual test is taking a long time.
    // It is a liveness signal, not a fault — see the watchdog handling below.
    case 10: return QStringLiteral("Average test ongoing (this test is running long)");
    case 11: return QStringLiteral("Test started");
    case 12: return QStringLiteral("Calibration started");
    default: return QString();
    }
}

// Statuses that say the device is still working on the measurement. Restarting the
// liveness watchdog on these is what lets a multi-test averaged run outlive a single
// watchdog interval without the driver having to guess how long the run should take.
static bool r2StatusIsProgress(uint8_t status) {
    switch (status) {
    case 4:   // Average test started
    case 5:   // Average test ongoing
    case 7:   // Loop test started
    case 8:   // Loop test ongoing
    case 10:  // Average test ongoing — this individual test is running long
    case 11:  // Test started
        return true;
    default:
        return false;
    }
}

// The statuses that open a run: the only marker a device-initiated run gives us.
static bool r2StatusStartsRun(uint8_t status) { return status == 4 || status == 7 || status == 11; }

// Model "DFT-R102" is a genuine R2 Extract (reports coffee TDS); anything else is a Brix
// variant or rebrand whose concentration field is Brix, not TDS.
static QString r2ModelNote(const QString& model) {
    return model == QLatin1String("DFT-R102")
               ? QStringLiteral(" (genuine R2 Extract — concentration = TDS)")
               : QStringLiteral(" (NOT a standard R2 Extract — concentration may be Brix, not TDS)");
}

static const char* const OUT_OF_RANGE_ERROR = "R2 reported an out-of-range value";

// A DF DF request: header, func, cmd, data length, data, then the byte sum.
static QByteArray dfdfCommand(quint8 func, quint8 cmd, const QByteArray& data = {}) {
    QByteArray out = QByteArray::fromHex("DFDF");
    out.append(char(func)).append(char(cmd)).append(char(data.size())).append(data);
    quint8 checksum = 0;
    for (const char c : std::as_const(out)) checksum += quint8(c);
    return out.append(char(checksum));
}

// R2 error classes and codes (protocolR2.md "Error Code"). Always returns something
// printable, so an unrecognised pair degrades to its numbers rather than to silence.
static QString r2ErrorDescription(uint8_t errClass, uint8_t errCode) {
    if (errClass == 2) {  // General (software) errors
        switch (errCode) {
        case 1:  return QStringLiteral("Test error");
        case 2:  return QStringLiteral("Calibration failed");
        case 3:  return QStringLiteral("No liquid");
        case 4:  return QStringLiteral("Beyond range");
        default: return QStringLiteral("unrecognised general error (code %1)").arg(errCode);
        }
    }
    if (errClass == 3) {  // Hardware — the code is what the device itself displays
        return QStringLiteral("hardware error — the device screen is showing code %1")
            .arg(errCode);
    }
    if (errClass == 0) {
        // Observed in the field around SUCCESSFUL reads; see the note at the call site
        // on why these are log-only.
        return QStringLiteral("benign device status (code %1), not a fault").arg(errCode);
    }
    return QStringLiteral("unrecognised error (class %1, code %2)").arg(errClass).arg(errCode);
}

// R2-specific note on the shared plausibility ceiling: when an R2 measurement
// fails mid-flight it emits an out-of-range sentinel in the TDS field —
// observed as raw 0xFFE5 (65509 → 655.09%) one packet before an
// `R2 error class=0 code=2` storm — which used to flow through as a real
// reading and get autosaved onto the shot. The threshold lives on
// RefractometerDevice; this comment captures the R2-specific failure mode.

DiFluidR2::DiFluidR2(ScaleBleTransport* transport, QObject* parent)
    : RefractometerDevice(parent)
    , m_transport(transport)
    , m_ff01(DiFluidFrame::R2_CIPHER, Refractometer::DiFluidR2::SERVICE,
             Refractometer::DiFluidR2::ENCRYPTED_CHARACTERISTIC)
    , m_updateLink(&m_ff01, DiFluidFrame::R2_CIPHER.padding,
                   [this](const DiFluidFrame::Command& c, const QByteArray& p, quint8 level) {
                       return m_encrypted && m_connected && sendEncrypted(c, p, level);
                   }, this)
{
    // Liveness watchdog, NOT a bound on how long a measurement may take. A device that
    // goes silent (out of range, powered off mid-measurement) emits no event at all, and
    // no event-based mechanism can detect a missing event — which is why this timer is
    // the documented exception to the project's no-timers-as-guards rule.
    //
    // The interval is restarted by any packet saying the device is still working (see
    // r2StatusIsProgress). That distinction matters: armed once at request time, this
    // was effectively a 15-second ceiling, and an averaged run of several tests would
    // trip it and abort a perfectly healthy device. Silence still recovers, which is
    // the only property the exception was granted for.
    m_measurementTimer.setSingleShot(true);
    m_measurementTimer.setInterval(15000);
    connect(&m_measurementTimer, &QTimer::timeout, this, [this]() {
        if (!m_runInFlight) return;
        // Every other failure in this driver reaches the error dialog. This is the
        // most common real one — R2 out of range, asleep, or a write that never
        // landed — and it used to stop the spinner with no message at all, leaving
        // the user to conclude the button was broken.
        R2_WARN(QString("Measurement timeout — no packet from the R2 for %1 ms")
                    .arg(m_measurementTimer.interval()));
        emit errorOccurred(NO_RESPONSE_ERROR);
        // Route through the single end-of-run path rather than inlining a second one,
        // so anything added there is not silently skipped on the timeout branch.
        finishMeasurement(/*complete=*/false);
    });

    // Started on characteristic discovery (onCharacteristicsDiscoveryFinished). The extra
    // 100 ms before the first CCCD write is device timing inherited from de1app, not a Qt
    // limitation.
    m_initTimer.setSingleShot(true);
    m_initTimer.setInterval(100);
    connect(&m_initTimer, &QTimer::timeout, this, [this]() {
        if (!m_transport || !m_characteristicsReady) return;
        m_transport->enableNotifications(Refractometer::DiFluidR2::SERVICE,
                                         Refractometer::DiFluidR2::CHARACTERISTIC);
        if (m_encrypted)
            m_transport->enableNotifications(Refractometer::DiFluidR2::SERVICE,
                                             Refractometer::DiFluidR2::ENCRYPTED_CHARACTERISTIC);

        // Identify the unit: per DiFluid's protocolR2.md a genuine R2 Extract ("DFT-R102")
        // reports coffee *TDS*, while Brix-only variants and clones report Brix in the same
        // field. Then read Auto Test, so the setting below is written only if it differs.
        R2_LOG("Querying device info and Auto Test");
        if (m_encrypted) {
            sendEncrypted(DiFluidFrame::DEVICE_PROPS);
            sendEncrypted(DiFluidFrame::R2_AUTO_TEST);  // no value: a read
        } else {
            sendCommand(QByteArray::fromHex("DFDF000000BE"));  // Get SN (Func 0, Cmd 0)
            sendCommand(QByteArray::fromHex("DFDF000100BF"));  // Get Device Model (Func 0, Cmd 1)
            sendCommand(QByteArray::fromHex("DFDF000200C0"));  // Get Firmware Version (Func 0, Cmd 2)
            sendCommand(QByteArray::fromHex("DFDF010100C0"));  // Get Auto Test Status
        }

        m_connected = true;
        m_linkReachedReady = true;
        // Synchronously runs main.cpp's applyAutoTest, which records Decenza's setting;
        // it is written once the status query above has answered and only if it differs.
        emit connectedChanged();
        R2_INFO(QString("Connected and ready for measurements (%1)")
                    .arg(m_encrypted ? QStringLiteral("encrypted FF01 channel")
                                     : QStringLiteral("DF DF channel")));

        // Celsius: doubles as the init handshake (it confirms the link and may wake
        // the R2), and stops the device reporting in whatever unit it was left in.
        R2_LOG("Setting device temperature unit to Celsius");
        if (m_encrypted) {
            sendEncrypted(DiFluidFrame::R2_TEMP_UNIT, QByteArray(1, '\0'));
            requestHeartbeat();
        } else {
            sendCommand(QByteArray::fromHex("DFDF01000100C0"));  // Set Temperature Unit = °C
        }
    });

    if (m_transport) {
        m_transport->setParent(this);

        connect(m_transport, &ScaleBleTransport::connected,
                this, &DiFluidR2::onTransportConnected);
        connect(m_transport, &ScaleBleTransport::disconnected,
                this, &DiFluidR2::onTransportDisconnected);
        connect(m_transport, &ScaleBleTransport::error,
                this, &DiFluidR2::onTransportError);
        connect(m_transport, &ScaleBleTransport::serviceDiscovered,
                this, &DiFluidR2::onServiceDiscovered);
        connect(m_transport, &ScaleBleTransport::servicesDiscoveryFinished,
                this, &DiFluidR2::onServicesDiscoveryFinished);
        connect(m_transport, &ScaleBleTransport::characteristicDiscovered, this,
                [this](const QBluetoothUuid& service, const QBluetoothUuid& ch, int) {
            if (service == Refractometer::DiFluidR2::SERVICE
                && ch == Refractometer::DiFluidR2::ENCRYPTED_CHARACTERISTIC)
                m_encrypted = true;
        });
        connect(m_transport, &ScaleBleTransport::characteristicsDiscoveryFinished,
                this, &DiFluidR2::onCharacteristicsDiscoveryFinished);
        connect(m_transport, &ScaleBleTransport::characteristicChanged,
                this, &DiFluidR2::onCharacteristicChanged);
        connect(m_transport, &ScaleBleTransport::logMessage,
                this, &DiFluidR2::logMessage);
    }
}

DiFluidR2::~DiFluidR2() {
    if (m_transport) {
        m_transport->disconnectFromDevice();
    }
}

void DiFluidR2::connectToDevice(const QBluetoothDeviceInfo& device) {
    if (!m_transport) {
        R2_WARN("connectToDevice called with no transport");
        return;
    }

    const QString newName = device.name();
    const bool nameChange = (newName != m_name);
    m_name = newName;
    m_serviceFound = false;
    m_characteristicsReady = false;
    // Identity belongs to the device we are connecting to, not to the driver — a
    // different R2 must not inherit the last one's serial.
    m_serialNumber.clear();
    m_serialParts.clear();
    m_serialPartsSeen = 0;
    // Auto Test is likewise the device's state, not ours — drop it until this device
    // answers the query rather than carrying the last device's answer forward.
    m_autoTestKnown = false;
    m_autoTestWanted = -1;
    if (m_autoTest) {
        m_autoTest = false;
        emit autoTestChanged();
    }
    // Also an outstanding request — otherwise a dropped echo lets a stale one be
    // compared against a DIFFERENT R2's state, warning about a write never made to it.
    m_autoTestRequested = -1;
    if (nameChange) emit nameChanged();

    R2_LOG(QString("Connecting to %1 (%2)")
               .arg(device.name(), getDeviceIdentifier(device)));

    m_linkReachedReady = false;
    m_transport->connectToDevice(device);
}

void DiFluidR2::disconnectFromDevice() {
    m_measurementTimer.stop();
    m_initTimer.stop();
    if (m_transport) {
        m_transport->disconnectFromDevice();
    }
    m_connected = false;
    m_serviceFound = false;
    m_characteristicsReady = false;
    m_updateLink.setNotReady();
    emit connectedChanged();
    finishMeasurement(/*complete=*/false);
}

void DiFluidR2::requestMeasurement() {
    if (m_runInFlight) return;
    if (!m_connected || !m_characteristicsReady) {
        R2_WARN("Cannot read — not connected");
        return;
    }

    m_measuring = true;
    beginDeviceRun();
    emit measuringChanged();
    R2_LOG("Requesting single test from R2");
    if (m_encrypted)
        sendEncrypted(DiFluidFrame::R2_START_SINGLE);
    else
        sendCommand(dfdfCommand(3, 0));  // Device Action: Single Test
}

void DiFluidR2::setAutoTest(bool enabled) {
    if (!m_connected || !m_characteristicsReady) {
        R2_WARN("Cannot change Auto Test — not connected");
        return;
    }
    // Decenza owns the setting (main.cpp applies it on every connect), but the device
    // is only written when its own value, read on connect, differs.
    m_autoTestWanted = enabled ? 1 : 0;
    applyWantedAutoTest();
}

void DiFluidR2::applyWantedAutoTest() {
    if (m_autoTestRequested >= 0) {
        R2_LOG("Auto Test write still awaiting the R2's answer — the newer setting waits for it");
        return;
    }
    if (m_autoTestWanted < 0 || !m_autoTestKnown) return;
    const bool wanted = m_autoTestWanted == 1;
    if (wanted == m_autoTest) return;
    R2_INFO(QString("Auto Test on the R2 is %1 — setting it %2")
                .arg(m_autoTest ? "on" : "off", wanted ? "on" : "off"));
    // m_autoTest moves on the device's echo, not here: assuming the write took would
    // show a state the device might not be in.
    m_autoTestRequested = wanted ? 1 : 0;
    if (m_encrypted) {
        sendEncrypted(DiFluidFrame::R2_AUTO_TEST, QByteArray(1, char(wanted ? 1 : 0)));
        return;
    }
    // Func=1 (Device Settings), Cmd=1 (Auto Test Status), DataLen=1, Data0 = 0 off / 1 on.
    sendCommand(QByteArray::fromHex(wanted ? "DFDF01010101C2" : "DFDF01010100C1"));
}

void DiFluidR2::setDeviceTestCount(int count) {
    if (!m_connected || !m_characteristicsReady) {
        R2_WARN("Cannot set the device test count — not connected");
        return;
    }

    const int clamped = qBound(MIN_TEST_COUNT, count, MAX_TEST_COUNT);

    // Func=1 (Device Settings), Cmd=3 (Number of Tests), DataLen=1, Data0 = count.
    // Per protocolR2.md this "only takes effect on offline test" — a measurement the
    // device starts itself. Above 1 it also converts the loop test the R2 falls back
    // to on an unsettled prism into a real average test, which is what makes a
    // button-press or Auto Test reading averaged rather than single.
    R2_LOG(QString("Setting device-initiated test count to %1").arg(clamped));
    if (m_encrypted) {
        QByteArray payload(2, '\0');
        qToLittleEndian<quint16>(quint16(clamped), reinterpret_cast<uchar*>(payload.data()));
        sendEncrypted(DiFluidFrame::R2_BUTTON_TEST_COUNT, payload);
        return;
    }
    sendCommand(dfdfCommand(1, 3, QByteArray(1, char(clamped))));  // Device Settings: Number of Tests
}

void DiFluidR2::requestAveragedMeasurement(int testCount) {
    if (m_runInFlight) return;
    if (!m_connected || !m_characteristicsReady) {
        R2_WARN("Cannot read — not connected");
        return;
    }

    const int clamped = qBound(MIN_TEST_COUNT, testCount, MAX_TEST_COUNT);
    if (clamped != testCount) {
        R2_WARN(QString("Averaged test count %1 outside the device range %2-%3 — using %4")
                    .arg(testCount).arg(MIN_TEST_COUNT).arg(MAX_TEST_COUNT).arg(clamped));
    }

    m_measuring = true;
    beginDeviceRun();
    emit measuringChanged();
    R2_LOG(QString("Requesting averaged test (%1 tests) from R2").arg(clamped));
    if (m_encrypted)
        sendEncrypted(DiFluidFrame::R2_START_AVERAGE, QByteArray(1, char(clamped)));
    else
        sendCommand(dfdfCommand(3, 1, QByteArray(1, char(clamped))));  // Device Action: Average Test
}

// === Transport callbacks ===

// The instance address rides on this DEBUG line and nowhere else in the driver.
// It is here for the churn case — a second DiFluidR2 created while the first was
// still live — and one address per connect attempt is enough to see that, paired
// with BLEManager's "Holder: old=… new=…". The INFO/WARN lines below deliberately
// stay clean: they are what the connections view shows a user, and a hex pointer
// is not part of anybody's story but a developer's.
void DiFluidR2::onTransportConnected() {
    R2_LOG(DECENZA_BLE_MSG_TRANSPORT_CONNECTED
           + QStringLiteral(" (instance=%1)")
                 .arg(QString::number(reinterpret_cast<quintptr>(this), 16)));
    m_linkReachedReady = false;
    m_encrypted = false;
    m_transport->discoverServices();
}

void DiFluidR2::onTransportDisconnected() {
    // Says WHICH disconnect this is: a link that dropped after working and a
    // connect attempt that never got as far as ready both arrive here. Reads
    // m_linkReachedReady, not m_connected — a dropped link reports the error first,
    // and onTransportError has already cleared m_connected by the time this runs.
    R2_INFO(DECENZA_BLE_MSG_TRANSPORT_DISCONNECTED
            + DECENZA_BLE_MSG_INCOMPLETE_SUFFIX(m_linkReachedReady));
    m_measurementTimer.stop();
    m_initTimer.stop();
    m_ff01.clear();
    m_connected = false;
    m_characteristicsReady = false;
    m_serviceFound = false;
    m_updateLink.setNotReady();
    emit connectedChanged();
    finishMeasurement(/*complete=*/false);
}

void DiFluidR2::onTransportError(const QString& message) {
    R2_WARN(QString("Transport error: %1%2")
                .arg(message, DECENZA_BLE_MSG_INCOMPLETE_SUFFIX(m_linkReachedReady)));
    m_measurementTimer.stop();
    m_initTimer.stop();
    m_ff01.clear();
    m_connected = false;
    m_characteristicsReady = false;
    m_serviceFound = false;
    m_updateLink.setNotReady();
    emit connectedChanged();
    finishMeasurement(/*complete=*/false);
}

void DiFluidR2::onServiceDiscovered(const QBluetoothUuid& uuid) {
    R2_LOG(QString("Service discovered: %1").arg(uuid.toString()));
    if (uuid == Refractometer::DiFluidR2::SERVICE) {
        R2_LOG("Found DiFluid R2 service");
        m_serviceFound = true;
    }
}

void DiFluidR2::onServicesDiscoveryFinished() {
    R2_LOG(QString("Service discovery finished, service found: %1").arg(m_serviceFound));
    if (!m_serviceFound) {
        R2_WARN(QString("DiFluid R2 service %1 not found!")
                    .arg(Refractometer::DiFluidR2::SERVICE.toString()));
        return;
    }
    m_transport->discoverCharacteristics(Refractometer::DiFluidR2::SERVICE);
}

void DiFluidR2::onCharacteristicsDiscoveryFinished(const QBluetoothUuid& serviceUuid) {
    if (serviceUuid != Refractometer::DiFluidR2::SERVICE) return;
    if (m_characteristicsReady) {
        R2_LOG(DECENZA_BLE_MSG_DUPLICATE_CHARACTERISTICS);
        return;
    }

    R2_LOG("Characteristics discovered, enabling notifications");
    m_characteristicsReady = true;
    m_initTimer.start();
}

void DiFluidR2::onCharacteristicChanged(const QBluetoothUuid& characteristicUuid,
                                        const QByteArray& value) {
    if (characteristicUuid == Refractometer::DiFluidR2::ENCRYPTED_CHARACTERISTIC) {
        handleEncryptedNotification(value);
        return;
    }
    handlePacket(value);
}

void DiFluidR2::requestHeartbeat() {
    sendEncrypted(DiFluidFrame::HEARTBEAT);
}

bool DiFluidR2::sendEncrypted(const DiFluidFrame::Command& command, const QByteArray& payload, quint8 keyLevel) {
    if (!m_transport) return false;
    bool sent = false;
    const QString line = m_ff01.sendAtLevel(*m_transport, command, payload, keyLevel, &sent);
    if (sent) R2_LOG(line);
    else R2_WARN(line);
    return sent;
}

void DiFluidR2::applyAutoTestEcho(bool enabled) {
    const bool echoOfWrite = m_autoTestRequested >= 0;
    const bool writeTook = echoOfWrite && enabled == (m_autoTestRequested == 1);
    if (echoOfWrite) {
        // A write that never landed and a device that is simply off read the same, so
        // the divergence is stated explicitly.
        if (enabled != (m_autoTestRequested == 1)) {
            R2_WARN(QString("Auto Test write did not take: asked for %1, device reports %2 "
                            "— try toggling it on the R2 itself")
                        .arg(m_autoTestRequested == 1 ? "on" : "off", enabled ? "on" : "off"));
        } else {
            R2_INFO(QString("Auto Test on the R2 is now %1").arg(enabled ? "on" : "off"));
        }
        m_autoTestRequested = -1;
    } else {
        R2_LOG(QString("Auto Test on the R2 reads %1").arg(enabled ? "on" : "off"));
    }
    const bool changed = enabled != m_autoTest;
    m_autoTest = enabled;
    m_autoTestKnown = true;
    if (changed) emit autoTestChanged();
    // After a write that took, re-apply in case the setting changed while it was in
    // flight; never after one that did not, or a device refusing it would loop.
    if (!echoOfWrite || writeTook) applyWantedAutoTest();
}

void DiFluidR2::handleEncryptedResult(const QByteArray& payload) {
    const auto result = DiFluidFrame::parseR2Result(payload);
    if (!result) {
        R2_WARN(QString("FF01: result too short (%1 bytes): %2")
                    .arg(payload.size()).arg(QString(payload.toHex(' '))));
        return;
    }
    R2_LOG(QString("FF01 result: det_result=%1 error=%2 TDS=%3 prism=%4°C RI=%5 battery=%6")
               .arg(result->detResult).arg(result->errorCode)
               .arg(double(result->tds), 0, 'f', 2).arg(double(result->temperatureC), 0, 'f', 1)
               .arg(double(result->refraction), 0, 'f', 5).arg(result->battery));
    if (result->battery >= 0 && result->battery != m_batteryLevel) {
        m_batteryLevel = result->battery;
        emit batteryChanged();
    }

    if (result->failed()) {
        const QString reason = DiFluidFrame::r2ErrorReason(*result);
        R2_WARN(QString("Measurement failed: %1").arg(reason));
        emit errorOccurred(reason);
        finishMeasurement(/*complete=*/false);
        return;
    }
    if (r2StatusStartsRun(result->detResult)) beginDeviceRun();
    if (r2StatusIsProgress(result->detResult) && !noteDeviceProgress()) return;
    if (!result->succeeded()) return;

    const double tds = double(result->tds);
    if (!std::isfinite(tds) || tds < 0) {
        R2_WARN(QString("TDS out of range: %1 — ignoring").arg(tds));
        emit errorOccurred(OUT_OF_RANGE_ERROR);
        finishMeasurement(/*complete=*/false);
        return;
    }
    if (std::isfinite(result->temperatureC)) {
        m_temperature = result->temperatureC;
        emit temperatureChanged(m_temperature);
    }
    // Clamped before rounding: qRound of a huge float overflows. emitTdsResult rejects it.
    emitTdsResult(quint16(qRound(qMin(tds * 100.0, 65535.0))), /*isAverage=*/false, /*terminal=*/true);
}

void DiFluidR2::handleEncryptedNotification(const QByteArray& value) {
    QStringList problems;
    const QList<DiFluidFrame::Message> messages = m_ff01.receive(value, &problems);
    for (const QString& problem : problems) R2_WARN(problem);
    for (const DiFluidFrame::Message& message : messages) handleEncryptedMessage(message);
}

void DiFluidR2::handleEncryptedMessage(const DiFluidFrame::Message& message) {
    if (DiFluidUpdateLink::isUpdateReply(message)) {
        m_updateLink.deliver(message);
        return;
    }
    if (message.is(DiFluidFrame::R2_DET_RESULT)) {
        handleEncryptedResult(message.payload);
        return;
    }
    if (message.addr == DiFluidFrame::ADDR_RESPONSE && message.is(DiFluidFrame::R2_AUTO_TEST)
        && !message.payload.isEmpty()) {
        applyAutoTestEcho(quint8(message.payload[0]) == 1);
        return;
    }
    if (message.addr == DiFluidFrame::ADDR_RESPONSE && message.is(DiFluidFrame::DEVICE_PROPS)) {
        const auto props = DiFluidFrame::parseR2DeviceProps(message.payload);
        if (!props) {
            R2_WARN(QString("FF01: device info too short (%1 bytes)").arg(message.payload.size()));
            return;
        }
        m_serialNumber = props->serial;
        m_deviceModel = props->model;
        R2_INFO(QString("Device: serial \"%1\", model \"%2\"%3, firmware \"%4\"")
                   .arg(props->serial, props->model, r2ModelNote(props->model), props->firmware));
        if (m_connected) m_updateLink.setReady(QString::fromLatin1(DiFluidFrame::R2_PRODUCT_CODE), props->firmware);
        return;
    }
    if (message.addr != DiFluidFrame::ADDR_RESPONSE || !message.is(DiFluidFrame::HEARTBEAT)) {
        R2_LOG(QString("FF01: ignoring func=%1 reg=%2 payload=%3")
                   .arg(message.func).arg(message.reg).arg(QString(message.payload.toHex(' '))));
        return;
    }
    const auto percent = DiFluidFrame::heartbeatBatteryPercent(message.payload);
    if (!percent) {
        R2_WARN(QString("FF01: heartbeat carried no battery: %1").arg(QString(message.payload.toHex(' '))));
        return;
    }
    m_batteryLevel = *percent;
    R2_INFO(QString("Battery %1%").arg(m_batteryLevel));
    emit batteryChanged();
}

// === Packet parsing ===

void DiFluidR2::handlePacket(const QByteArray& packet) {
    // Official DiFluid protocol: DF DF <Func> <Cmd> <DataLen> <Data0..DataN> <Checksum>
    // Minimum packet: header(2) + func(1) + cmd(1) + datalen(1) + checksum(1) = 6 bytes
    //
    // One onCharacteristicChanged delivery is not guaranteed to hold exactly one frame:
    // the R2 sends notifications back-to-back and the BLE stack has been observed
    // (Android, live log) to coalesce two into a single characteristic-value update.
    // DataLen (byte 4) delimits each frame reliably, so walk the delivery one frame at
    // a time and checksum only that frame — checksumming the whole delivery as one blob
    // means two individually-valid frames fail together and both get dropped. Confirmed
    // on a captured "Checksum failed" packet that was exactly two valid 12-byte
    // serial-number-part frames back to back, each checksumming clean (0xDD, 0xC1) on
    // its own and only failing as a concatenated pair.
    qsizetype offset = 0;
    while (offset < packet.size()) {
        const QByteArray remaining = packet.mid(offset);

        if (remaining.size() < PACKET_MIN_LENGTH) {
            // A runt is at least as alarming as the bad-header case logged below — BLE
            // fragmentation, an MTU change, a firmware emitting a shape we do not know —
            // and it used to be the one malformed packet that left no evidence at all.
            R2_LOG(QString("Runt packet (%1 bytes, minimum %2): %3")
                       .arg(remaining.size()).arg(PACKET_MIN_LENGTH)
                       .arg(QString(remaining.toHex(' '))));
            return;
        }

        // Validate header (0xDF 0xDF)
        if (static_cast<uint8_t>(remaining[0]) != PACKET_HEADER ||
            static_cast<uint8_t>(remaining[1]) != PACKET_HEADER) {
            R2_LOG(QString("Non-protocol packet (%1 bytes): %2")
                .arg(remaining.size()).arg(QString(remaining.left(8).toHex(' '))));
            return;
        }

        // Data starts at byte 5, length = dataLen. Frame length = 2×header + func +
        // cmd + datalen (5) + dataLen data bytes + 1 checksum byte.
        const uint8_t dataLen = static_cast<uint8_t>(remaining[4]);
        const qsizetype frameLen = 5 + dataLen + 1;
        if (remaining.size() < frameLen) {
            R2_WARN(QString("Packet too short for declared data length: %1")
                        .arg(QString(remaining.toHex(' '))));
            return;
        }

        // Sliced to exactly this frame's declared length, so a second frame appended
        // after it cannot pollute this checksum — only this frame's own bytes count.
        const QByteArray frame = remaining.left(frameLen);
        if (!validateChecksum(frame)) {
            R2_WARN(QString("Checksum failed: %1").arg(QString(frame.toHex(' '))));
            return;
        }

        processFrame(frame);
        offset += frameLen;
    }
}

void DiFluidR2::processFrame(const QByteArray& packet) {
    uint8_t func = static_cast<uint8_t>(packet[2]);
    uint8_t cmd = static_cast<uint8_t>(packet[3]);
    uint8_t dataLen = static_cast<uint8_t>(packet[4]);

    // Func 0 = Device Info: decode the model/firmware strings for instrumentation.
    if (func == 0) {
        const QByteArray data = packet.mid(5, dataLen);
        if (cmd == 0) {  // Serial Number (arrives in parts)
            handleSerialNumberPart(data);
        } else if (cmd == 1) {  // Device Model
            m_deviceModel = QString::fromLatin1(data);
            R2_LOG(QString("Device model: \"%1\"%2").arg(m_deviceModel, r2ModelNote(m_deviceModel)));
        } else if (cmd == 2) {  // Firmware Version
            R2_INFO(QString("Firmware version: \"%1\"").arg(QString::fromLatin1(data)));
        } else {
            R2_LOG(QString("Device info response: Cmd=%1 data=%2")
                       .arg(cmd).arg(QString(data.toHex(' '))));
        }
        return;
    }

    // Func 1 = Device Settings. The R2 echoes the setting back, so the response to
    // the connect-time "set Celsius" write is the confirmation that it took. Worth
    // logging on its own line: if a reading ever looks unit-shifted, this says
    // whether the device was actually switched or the write went missing.
    if (func == 1 && cmd == 0) {
        // Absent data must not be printed as data: defaulting to 0 made a
        // zero-length response log a confident "°C", and this line is exactly what
        // someone will trust when diagnosing a unit-shifted reading.
        if (dataLen < 1) {
            R2_WARN(QString("Temperature-unit response carried no data byte: %1")
                        .arg(QString(packet.toHex(' '))));
            return;
        }
        const uint8_t unit = static_cast<uint8_t>(packet[5]);
        R2_LOG(QString("Temperature unit now: %1")
                   .arg(unit == 1 ? QStringLiteral("°F") : QStringLiteral("°C")));
        return;
    }

    // Number-of-Tests echo. Governs device-initiated runs only; logging it makes it
    // possible to tell from a log whether a button-press reading was averaged.
    if (func == 1 && cmd == 3) {
        if (dataLen < 1) {
            R2_WARN(QString("Test-count echo carried no data byte (%1)")
                        .arg(QString(packet.toHex(' '))));
            return;
        }
        const int count = static_cast<uint8_t>(packet[5]);
        R2_LOG(QString("Device-initiated test count is now %1%2")
                   .arg(count)
                   .arg(count > 1 ? QStringLiteral(" (device-started reads are averaged)")
                                  : QStringLiteral(" (device-started reads are single)")));
        return;
    }

    // Auto Test Status echo — the device's answer to both our query and our write, and
    // the only thing that moves m_autoTest. Reading it back rather than assuming means
    // the UI shows what the device is actually doing.
    if (func == 1 && cmd == 1) {
        // A malformed echo must not move device state. Defaulting an absent byte to 0
        // let a zero-length packet flip m_autoTest to false and log a confident
        // "Auto Test is off" — a packet carrying no answer, reported as an answer.
        if (dataLen < 1) {
            R2_WARN(QString("Auto Test echo carried no data byte (%1) — state unchanged")
                        .arg(QString(packet.toHex(' '))));
            return;
        }
        applyAutoTestEcho(static_cast<uint8_t>(packet[5]) == 1);
        return;
    }

    // Func 3 = Device Action (test results)
    if (func == 3) {
        // Instrumentation: full raw bytes of every result packet, so a Brix-vs-TDS
        // mismatch (concentration field vs. the refractive index) is diagnosable from logs.
        R2_LOG(QString("Action packet raw: %1").arg(QString(packet.toHex(' '))));

        if (cmd == 254) {
            // Error response. class=0 code=0 is a real pair, so substituting zeros for
            // absent bytes both fabricates a plausible code and skips the class-2
            // branch below — a truncated "No liquid detected" would reach the user as
            // nothing at all.
            if (dataLen < 2) {
                R2_WARN(QString("Error packet truncated (dataLen=%1, need 2): %2 — "
                                "cannot classify, clearing the measurement")
                            .arg(dataLen).arg(QString(packet.toHex(' '))));
                emit errorOccurred("The refractometer reported a failure that could not "
                                   "be identified. Try the measurement again.");
                finishMeasurement(/*complete=*/false);
                return;
            }
            // A V230 R2 sends three bytes, 00 class code: a dry read gave 00 02 03 (no
            // liquid) and an on-screen "Error 0x01" gave 00 03 01. Two bytes are class code.
            const int at = dataLen >= 3 ? 6 : 5;
            uint8_t errClass = static_cast<uint8_t>(packet[at]);
            uint8_t errCode = static_cast<uint8_t>(packet[at + 1]);
            const QString statusMessage = QString("%1 (class=%2 code=%3)")
                .arg(r2ErrorDescription(errClass, errCode)).arg(errClass).arg(errCode);
            if (errClass == 0)
                R2_LOG(statusMessage);
            else
                R2_WARN(statusMessage);
            // Class 2 is a measurement failure, class 3 a hardware fault the screen
            // shows; both reach the user, worded as for the R2's FF01 results. Class 0
            // is device status around a read and stays in the log.
            if (errClass == 2 || errClass == 3) {
                DiFluidFrame::R2Result result;
                result.detResult = errClass;
                result.errorCode = errCode;
                emit errorOccurred(DiFluidFrame::r2ErrorReason(result));
            }
            finishMeasurement(/*complete=*/false);
            return;
        }
        if (cmd == 255) {
            // Non-actionable — log only (see the cmd==254 note above).
            R2_WARN("R2 unknown error");
            finishMeasurement(/*complete=*/false);
            return;
        }

        // Test result packets: Data0 = package number.
        // Every malformed-packet path in this switch warns; a reading dropped in
        // silence is the one that costs a user their measurement with a clean log.
        //
        // Which packet is THE reading depends on the action this response belongs to.
        // During an averaged run the R2 emits a full packet set per constituent test,
        // so pack 2 (single-test result) arrives once per test carrying that one test's
        // concentration — it is per-test detail, not the answer. Only under a single-test
        // action is pack 2 the final reading.
        //
        // Anything that is not explicitly the average action is treated as it was before
        // this dispatch existed. A physical-button read is Cmd 0 (verified on hardware,
        // DFT-R102 fw V230), so it already lands on the single-test path; the fallback
        // is for codes we have not seen. It is not hypothetical: an exhaustive dispatch
        // would have taken Cmd 3 silent before we knew loop tests existed.
        const bool averagedRun = (cmd == 1);
        // Cmd 3 is a loop test: undocumented by DiFluid and absent from Beanconqueror's
        // enum, but observed on hardware as what Auto Test escalates to when the prism
        // is not thermally settled. It re-measures every ~3s until the reading stops
        // moving, then ends with status 9 — one settling measurement, not N finished
        // ones. Treating each reading as terminal fired measurementComplete five times
        // in a 16s run and let a mid-loop save persist a superseded value.
        const bool loopRun = (cmd == 3);
        if (dataLen < 1) {
            R2_WARN(QString("Action packet carried no pack number: %1")
                        .arg(QString(packet.toHex(' '))));
            return;
        }
        uint8_t packNo = static_cast<uint8_t>(packet[5]);

        switch (packNo) {
        case 0: {
            // Status: Data1 = status code
            // Status 0 is "Test finished", so defaulting an absent byte to 0 turned a
            // truncated packet into a confident claim that the measurement completed.
            if (dataLen < 2) {
                R2_WARN(QString("Status packet carried no status byte: %1")
                            .arg(QString(packet.toHex(' '))));
                return;
            }
            uint8_t status = static_cast<uint8_t>(packet[6]);
            const QString name = r2StatusName(status);
            // Bind the ternary to a local: R2_LOG concatenates its argument onto a
            // prefix, so an unparenthesised ternary would bind as (prefix + cond) ? a : b.
            const QString statusLine =
                name.isEmpty() ? QString("Status %1 (no name for this code)").arg(status)
                               : QString("Status %1: %2").arg(status).arg(name);
            R2_LOG(statusLine);
            if (r2StatusStartsRun(status)) beginDeviceRun();
            // The device is telling us it is still working — keep the run alive.
            if (r2StatusIsProgress(status) && !noteDeviceProgress())
                break;
            // Status 6 (Average Test Finished) and 9 (Loop Test Finished) are the
            // device's terminal signals for the two multi-reading run types. The value
            // itself already arrived — these only end the run, which is why a dropped
            // terminal status costs the spinner and not the reading. The liveness
            // watchdog covers the case where one never comes.
            if (status == 6 || status == 9)
                finishMeasurement(/*complete=*/true);
            break;
        }
        case 1: {
            // Temperature: Data1-2 = prism temp * 10, Data3-4 = tank temp * 10,
            // Data5 = the unit those two are expressed in (0 = °C, 1 = °F).
            //
            // The unit is a device setting the user flips on the R2 itself, and it
            // changes the wire values — DiFluid's own worked example in protocolR2.md
            // is a °F packet (`... 03 17 03 14 01` = 79.1/78.8 °F). Ignoring Data5
            // meant an R2 set to Fahrenheit reported 79.1 as if it were Celsius.
            // RefractometerDevice::temperature() is Celsius (DiFluidR1 emits °C), so
            // convert here rather than let a unit-tagged number escape the driver.
            if (dataLen < 5) {
                // Every neighbouring malformed-packet path warns; this one used to
                // return in silence, so a framing change would show up as the
                // temperature simply never updating against a clean log.
                R2_WARN(QString("Temperature packet too short (dataLen=%1, need 5): %2")
                            .arg(dataLen).arg(QString(packet.toHex(' '))));
                return;
            }
            uint16_t prismTemp = static_cast<uint16_t>(
                (static_cast<uint8_t>(packet[6]) << 8) | static_cast<uint8_t>(packet[7]));
            uint16_t tankTemp = static_cast<uint16_t>(
                (static_cast<uint8_t>(packet[8]) << 8) | static_cast<uint8_t>(packet[9]));

            // Unit provenance matters as much as the unit. A packet with no Data5 and
            // a packet that says "Celsius" used to log identically, so the one case
            // where we know the unit and the one where we are guessing were
            // indistinguishable in the only record that exists.
            enum class Unit { Celsius, Fahrenheit, Unreported, Unrecognised };
            Unit unit = Unit::Unreported;
            if (dataLen >= 6) {
                const uint8_t raw = static_cast<uint8_t>(packet[10]);
                unit = raw == 0 ? Unit::Celsius
                     : raw == 1 ? Unit::Fahrenheit
                                : Unit::Unrecognised;
                if (unit == Unit::Unrecognised)
                    R2_WARN(QString("Unrecognised temperature unit byte 0x%1 — treating as °C")
                                .arg(raw, 2, 16, QLatin1Char('0')));
            }
            const bool fahrenheit = (unit == Unit::Fahrenheit);
            const auto toCelsius = [fahrenheit](double t) {
                return fahrenheit ? (t - 32.0) * 5.0 / 9.0 : t;
            };
            const double prismC = toCelsius(prismTemp / 10.0);
            const double tankC = toCelsius(tankTemp / 10.0);
            // A temperature packet lands per test, so it is progress too. Note the
            // ordering: m_temperature must not be assigned before this, or a run that
            // trips the ceiling commits the member and then skips the notify below —
            // leaving every binding rendering a stale value with no way to know.
            if (!noteDeviceProgress()) break;
            m_temperature = prismC;
            R2_LOG(QString("Temperature: prism=%1°C tank=%2°C (unit: %3)")
                .arg(prismC, 0, 'f', 1).arg(tankC, 0, 'f', 1)
                .arg(unit == Unit::Celsius      ? QStringLiteral("°C, reported by device")
                   : unit == Unit::Fahrenheit   ? QStringLiteral("°F, converted")
                   : unit == Unit::Unreported   ? QStringLiteral("not reported — assuming °C")
                                                : QStringLiteral("unrecognised — assuming °C")));
            emit temperatureChanged(m_temperature);
            break;
        }
        case 2: {
            // TDS result: Data1-2 = concentration * 100, Data3-6 = refractive index * 100000
            if (dataLen < 3) return;
            quint16 tdsRaw = static_cast<quint16>(
                (static_cast<uint8_t>(packet[6]) << 8) | static_cast<uint8_t>(packet[7]));
            logRefractiveIndex(packet, dataLen);
            if (averagedRun) {
                // One test of several. Informative in the log — it shows the scatter the
                // averaging exists to smooth — but it is not the reading.
                R2_LOG(QString("Individual test in averaged run: %1%% (raw=%2) — not emitted")
                           .arg(tdsRaw / 100.0, 0, 'f', 2).arg(tdsRaw));
                // Nothing follows in this branch, so an abandoned run needs no
                // further action here — finishMeasurement has already run.
                (void)noteDeviceProgress();
                break;
            }
            // In a loop run the reading is real and must reach consumers — latest wins,
            // so the settled value is the one that survives — but the run continues
            // until status 9.
            emitTdsResult(tdsRaw, /*isAverage=*/false, /*terminal=*/!loopRun);
            break;
        }
        case 3: {
            // Average result: same format as pack 2. Under an averaged run this lands once
            // per constituent test carrying the average so far, so each is emitted and the
            // last one wins. Delivery is never contingent on a terminal packet arriving:
            // a dropped terminal status would otherwise mean the user gets nothing.
            if (dataLen < 3) return;
            quint16 tdsRaw = static_cast<quint16>(
                (static_cast<uint8_t>(packet[6]) << 8) | static_cast<uint8_t>(packet[7]));
            // Data3-6 is NOT the refractive index here, despite occupying the same
            // offsets as in pack 2. Observed on hardware: a run whose per-test RI read
            // 1.34689 reported 782332 in this field alongside a 7.83% average — i.e. the
            // averaged concentration at higher precision, not an RI (which is ~1.3).
            // Logging it as "refractive index" would put a wrong number in the record
            // someone later reasons from.
            if (dataLen >= 7) {
                const quint32 extra = (static_cast<quint32>(static_cast<uint8_t>(packet[8])) << 24)
                                    | (static_cast<quint32>(static_cast<uint8_t>(packet[9])) << 16)
                                    | (static_cast<quint32>(static_cast<uint8_t>(packet[10])) << 8)
                                    | static_cast<quint32>(static_cast<uint8_t>(packet[11]));
                R2_LOG(QString("Average high-precision concentration: %1%% (raw=%2)")
                           .arg(extra / 100000.0, 0, 'f', 5).arg(extra));
            }
            emitTdsResult(tdsRaw, /*isAverage=*/true, /*terminal=*/!averagedRun);
            break;
        }
        case 4: {
            // Average temp + count info: Data5 = tests completed, Data6 = tests total.
            // One lands per completed test, so it is both a progress signal and a sign
            // the device is still working.
            if (dataLen >= 7) {
                const int completed = static_cast<uint8_t>(packet[10]);
                const int total = static_cast<uint8_t>(packet[11]);
                R2_LOG(QString("Averaged run progress: test %1 of %2").arg(completed).arg(total));
                beginDeviceRun();
                emit averageProgress(completed, total);
            } else {
                R2_LOG(QString("Average temp/count packet (no counter, %1 data bytes)")
                           .arg(dataLen));
            }
            (void)noteDeviceProgress();  // nothing follows; see note above
            break;
        }
        default:
            R2_LOG(QString("Unknown pack number: %1").arg(packNo));
            break;
        }
    } else {
        // Non-action responses (device info, settings)
        R2_LOG(QString("Response: Func=%1 Cmd=%2").arg(func).arg(cmd));
    }
}

void DiFluidR2::handleSerialNumberPart(const QByteArray& data) {
    // Data0 = part index, Data1..Data5 = five bytes of serial.
    if (data.size() < 1 + SERIAL_PART_BYTES) {
        R2_WARN(QString("Serial number packet too short (%1 bytes): %2")
                    .arg(data.size()).arg(QString(data.toHex(' '))));
        return;
    }
    const int part = static_cast<uint8_t>(data[0]);
    if (part >= SERIAL_PART_COUNT) {
        R2_WARN(QString("Serial number part index %1 out of range: %2")
                    .arg(part).arg(QString(data.toHex(' '))));
        return;
    }

    if (m_serialParts.size() != SERIAL_PART_COUNT * SERIAL_PART_BYTES)
        m_serialParts = QByteArray(SERIAL_PART_COUNT * SERIAL_PART_BYTES, '\0');
    m_serialParts.replace(part * SERIAL_PART_BYTES, SERIAL_PART_BYTES,
                          data.mid(1, SERIAL_PART_BYTES));
    m_serialPartsSeen |= static_cast<quint8>(1u << part);

    // Only once every part is in. A partial buffer still contains zero bytes for the
    // parts that have not arrived, and logging that as the serial number would put a
    // wrong device identity into a log someone later reasons from.
    constexpr quint8 allParts = (1u << SERIAL_PART_COUNT) - 1;
    if (m_serialPartsSeen != allParts) {
        int held = 0;
        for (quint8 bit = m_serialPartsSeen; bit; bit >>= 1) held += (bit & 1);
        R2_LOG(QString("Serial number part index %1 received (%2 of %3 parts held)")
                   .arg(part).arg(held).arg(SERIAL_PART_COUNT));
        return;
    }

    QByteArray assembled = m_serialParts;
    while (assembled.endsWith('\0')) assembled.chop(1);
    m_serialNumber = QString::fromLatin1(assembled);
    R2_INFO(QString("Serial number: \"%1\"").arg(m_serialNumber));
}

void DiFluidR2::beginDeviceRun() {
    if (m_runInFlight) return;
    m_runInFlight = true;
    m_runDeliveredReading = false;
    m_runElapsed.start();
    m_measurementTimer.start();
    emit measurementStarted();
}

bool DiFluidR2::noteDeviceProgress() {
    if (!m_runInFlight) return true;
    if (m_runElapsed.isValid() && m_runElapsed.elapsed() > m_maxRunMs) {
        R2_WARN(QString("Run still reporting progress after %1 s — abandoning. The prism "
                        "may not be settling; wipe it and let the R2 rest.")
                    .arg(m_runElapsed.elapsed() / 1000));
        emit errorOccurred("The refractometer kept re-measuring without settling. "
                           "Wipe the prism and try again.");
        finishMeasurement(/*complete=*/false);
        return false;
    }
    m_measurementTimer.start();
    return true;
}

void DiFluidR2::finishMeasurement(bool complete) {
    // A run can end cleanly having delivered nothing — every reading rejected mid-run
    // by the plausibility gate, which deliberately does not surface an error while the
    // device is still measuring. Without this the spinner just stops, the field keeps
    // its old value, and the user is told nothing.
    if (complete && m_runInFlight && !m_runDeliveredReading) {
        R2_WARN("Run finished without a usable reading — every result was rejected");
        emit errorOccurred("The refractometer finished without a usable reading. "
                           "Wipe the prism, re-load the sample and try again.");
        complete = false;
    }
    const bool wasInFlight = m_runInFlight;
    m_runInFlight = false;
    m_runElapsed.invalidate();
    m_measurementTimer.stop();
    if (complete) emit measurementComplete();
    if (wasInFlight) emit measurementFinished();
    // measuringChanged is emitted unconditionally, matching what every other end-of-run
    // path in this driver has always done — a device-initiated run leaves m_measuring
    // false throughout, and consumers tolerate the redundant notification.
    m_measuring = false;
    emit measuringChanged();
}

void DiFluidR2::emitTdsResult(quint16 tdsRaw, bool isAverage, bool terminal) {
    const double tds = tdsRaw / 100.0;
    const QString label = isAverage ? QStringLiteral("Average TDS")
                                     : QStringLiteral("TDS");

    // The R2's failure sentinel lands in the same field as a real reading and
    // passes the checksum (it's a well-formed packet). The only thing that
    // distinguishes it is being physically impossible — gate on that. This is
    // the single chokepoint for every TDS that can reach a consumer: the app's
    // "Read TDS" button (single test → pack 2), the physical R2 Start button
    // (streamed pack 2), and the averaged result (pack 3) all arrive here.
    if (tds > MAX_PLAUSIBLE_TDS) {
        R2_WARN(QString("%1 out of range: %2% (raw=%3) — ignoring")
                    .arg(label).arg(tds, 0, 'f', 2).arg(tdsRaw));
        // Mid-run, ending our side leaves the two disagreeing: we clear the measuring
        // state and re-enable the button while the R2 keeps measuring, so the user
        // gets an error dialog and then a good reading seconds later, and can start a
        // second run on top of the first. Skip the bad reading and let the run finish.
        if (!terminal) {
            // Reading skipped, run left alive. Nothing follows either way.
            (void)noteDeviceProgress();
            return;
        }
        emit errorOccurred(OUT_OF_RANGE_ERROR);
        finishMeasurement(/*complete=*/false);
        return;
    }

    beginDeviceRun();
    m_tds = tds;
    m_runDeliveredReading = true;
    // A non-terminal reading means something different in the two multi-reading runs:
    // an averaged run is converging on a mean, a loop test is re-measuring the same
    // sample until it settles. Saying "running average" for a loop test would describe
    // the wrong mechanism to whoever reads the log next.
    const QString progressNote =
        terminal   ? QString()
        : isAverage ? QStringLiteral(" (running average, not final)")
                    : QStringLiteral(" (still settling, not final)");
    R2_LOG(QString("%1: %2% (raw=%3)%4").arg(label).arg(tds, 0, 'f', 2).arg(tdsRaw)
               .arg(progressNote));
    emit tdsChanged(m_tds);

    if (!terminal) {
        // A converging average: the value is delivered, but the run continues. The
        // value has already been emitted, so an abandoned run needs nothing more here.
        (void)noteDeviceProgress();
        return;
    }
    finishMeasurement(/*complete=*/true);
}

void DiFluidR2::logRefractiveIndex(const QByteArray& packet, quint8 dataLen) {
    // Data3-6 (packet bytes 8..11) = refractive index * 100000. Caller already verified
    // the packet holds dataLen data bytes, so bytes 8..11 are in range when dataLen >= 7.
    if (dataLen < 7) {
        R2_LOG("No refractive index in packet (short packet / older firmware)");
        return;
    }
    quint32 riRaw = (static_cast<quint32>(static_cast<uint8_t>(packet[8])) << 24)
                  | (static_cast<quint32>(static_cast<uint8_t>(packet[9])) << 16)
                  | (static_cast<quint32>(static_cast<uint8_t>(packet[10])) << 8)
                  | static_cast<quint32>(static_cast<uint8_t>(packet[11]));
    R2_LOG(QString("Refractive index: %1 (raw=%2)")
               .arg(riRaw / 100000.0, 0, 'f', 5).arg(riRaw));
}

bool DiFluidR2::validateChecksum(const QByteArray& packet) const {
    if (packet.size() < PACKET_MIN_LENGTH) return false;

    // Checksum = sum of all bytes from index 0 to N-2, mod 256
    uint8_t calculated = 0;
    for (qsizetype i = 0; i < packet.size() - 1; ++i) {
        calculated += static_cast<uint8_t>(packet[i]);
    }
    uint8_t received = static_cast<uint8_t>(packet[packet.size() - 1]);
    return calculated == received;
}

void DiFluidR2::sendCommand(const QByteArray& cmd) {
    // Silence here is the empty-catch-block of BLE drivers: requestMeasurement()
    // has already set the measuring state and armed the watchdog by this point, so
    // a dropped write shows up as a spinner that runs to timeout with nothing in
    // the log to say the request never left.
    if (!m_transport || !m_characteristicsReady) {
        R2_WARN(QString("Dropping command %1 — %2")
                    .arg(QString(cmd.toHex(' ')),
                         m_transport ? QStringLiteral("characteristics not ready")
                                     : QStringLiteral("no transport")));
        return;
    }
    m_transport->writeCharacteristic(Refractometer::DiFluidR2::SERVICE,
                                     Refractometer::DiFluidR2::CHARACTERISTIC, cmd);
}
