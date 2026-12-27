#pragma once

#include <array>
#include <functional>
#include <cstdint>
#include <optional>

#include <QObject>
#include <QBluetoothDeviceInfo>
#include <QBluetoothUuid>
#include <QByteArray>
#include <QEvent>
#include <QHash>
#include <QList>
#include <QElapsedTimer>
#include <QString>
#include <QTimer>

#include "../core/logcollapse.h"
#include "../machine/shotsample.h"
#include "protocol/de1characteristics.h"

// Posted by WeightProcessor at Qt::HighEventPriority so, on slow devices, it
// jumps ahead of pending D-Flow setpoint events on the main thread.
class SawStopEvent : public QEvent {
public:
    static QEvent::Type eventType() {
        static int type = QEvent::registerEventType();
        return static_cast<QEvent::Type>(type);
    }
    explicit SawStopEvent(qint64 sawTriggerMs)
        : QEvent(eventType()), m_sawTriggerMs(sawTriggerMs) {}
    qint64 sawTriggerMs() const { return m_sawTriggerMs; }
private:
    qint64 m_sawTriggerMs;
};

class Profile;
class SettingsHardware;
class DE1Transport;
class BleTransport;
class MachineModel;
struct RegisterWrite;

class DE1Simulator;

class DE1Device : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool connected READ isConnected NOTIFY connectedChanged)
    Q_PROPERTY(bool connecting READ isConnecting NOTIFY connectingChanged)
    Q_PROPERTY(bool simulationMode READ simulationMode WRITE setSimulationMode NOTIFY simulationModeChanged)
    Q_PROPERTY(bool guiEnabled READ isGuiEnabled NOTIFY guiEnabledChanged)
    Q_PROPERTY(int state READ stateInt NOTIFY stateChanged)
    Q_PROPERTY(int subState READ subStateInt NOTIFY subStateChanged)
    Q_PROPERTY(QString stateString READ stateString NOTIFY stateChanged)
    Q_PROPERTY(QString subStateString READ subStateString NOTIFY subStateChanged)
    Q_PROPERTY(double pressure READ pressure NOTIFY shotSampleReceived)
    Q_PROPERTY(double flow READ flow NOTIFY shotSampleReceived)
    Q_PROPERTY(double temperature READ temperature NOTIFY shotSampleReceived)
    Q_PROPERTY(double goalPressure READ goalPressure NOTIFY shotSampleReceived)
    Q_PROPERTY(double goalFlow READ goalFlow NOTIFY shotSampleReceived)
    Q_PROPERTY(double goalTemperature READ goalTemperature NOTIFY shotSampleReceived)
    Q_PROPERTY(double steamTemperature READ steamTemperature NOTIFY shotSampleReceived)
    // DE1-reported SHOT_SETTINGS targets, -1 until first report. MainController
    // compares them with what we commanded to detect drift.
    Q_PROPERTY(double deviceSteamTargetC READ deviceSteamTargetC NOTIFY shotSettingsReported)
    Q_PROPERTY(double deviceGroupTargetC READ deviceGroupTargetC NOTIFY shotSettingsReported)
    Q_PROPERTY(double waterLevel READ waterLevel NOTIFY waterLevelChanged)
    Q_PROPERTY(double waterLevelMm READ waterLevelMm NOTIFY waterLevelChanged)
    Q_PROPERTY(int waterLevelMl READ waterLevelMl NOTIFY waterLevelChanged)
    Q_PROPERTY(QString firmwareVersion READ firmwareVersion NOTIFY firmwareVersionChanged)
    Q_PROPERTY(bool usbChargerOn READ usbChargerOn NOTIFY usbChargerOnChanged)
    Q_PROPERTY(bool isHeadless READ isHeadless NOTIFY isHeadlessChanged)
    Q_PROPERTY(int refillKitDetected READ refillKitDetected NOTIFY refillKitDetectedChanged)
    // Descale progress. The DE1 reports no percentage or duration, so real
    // machines use the measured firmware schedule and the simulator its
    // accelerated step duration, both resynced at each substate boundary.
    // 0 when not descaling.
    Q_PROPERTY(double descaleProgress READ descaleProgress NOTIFY descaleProgressChanged)
    Q_PROPERTY(int descaleStepIndex READ descaleStepIndex NOTIFY descaleProgressChanged)
    Q_PROPERTY(int descaleStepCount READ descaleStepCount CONSTANT)
    Q_PROPERTY(int descaleSecondsRemaining READ descaleSecondsRemaining NOTIFY descaleProgressChanged)
    Q_PROPERTY(int descaleCycle READ descaleCycle NOTIFY descaleProgressChanged)
    Q_PROPERTY(QString connectionType READ connectionType NOTIFY connectedChanged)
    Q_PROPERTY(int machineModel READ machineModel NOTIFY firmwareVersionChanged)
    Q_PROPERTY(int heaterVoltage READ heaterVoltage NOTIFY heaterVoltageChanged)
    Q_PROPERTY(QString serialNumber READ serialNumber NOTIFY serialNumberChanged)
    Q_PROPERTY(int nominalHeaterVoltage READ nominalHeaterVoltage NOTIFY heaterVoltageChanged)

public:
    explicit DE1Device(QObject* parent = nullptr);
    ~DE1Device();

    bool isConnected() const;
    bool isConnecting() const;
    bool isGuiEnabled() const;

    DE1::State state() const { return m_state; }
    Q_INVOKABLE bool isSteamPurgeActive() const {
        return m_state == DE1::State::SteamRinse
            || ((m_steamPurgeRequest == SteamPurgeRequest::Running
                 || m_steamPurgeRequest == SteamPurgeRequest::Cancelling)
                && m_state == DE1::State::Steam);
    }
    DE1::SubState subState() const { return m_subState; }
    int stateInt() const { return static_cast<int>(m_state); }
    int subStateInt() const { return static_cast<int>(m_subState); }
    QString stateString() const { return shownName(DE1::stateName(m_state)); }
    QString subStateString() const { return shownName(DE1::subStateName(m_state, m_subState)); }

    double pressure() const { return m_pressure; }
    double flow() const { return m_flow; }
    double temperature() const { return m_headTemp; }
    double goalPressure() const { return m_goalPressure; }
    double goalFlow() const { return m_goalFlow; }
    double goalTemperature() const { return m_goalTemperature; }
    double mixTemperature() const { return m_mixTemp; }
    double steamTemperature() const { return m_steamTemp; }
    // °C. Empty without a milk probe, which can be plugged in at any time.
    std::optional<double> milkTemperature() const { return m_milkTemperature; }
    bool canStopAtMilkTemperature() const;
    double deviceSteamTargetC() const { return m_deviceSteamTargetC; }
    int deviceSteamDurationSec() const { return m_deviceSteamDurationSec; }
    double deviceHotWaterTempC() const { return m_deviceHotWaterTempC; }
    int deviceHotWaterVolMl() const { return m_deviceHotWaterVolMl; }
    double deviceGroupTargetC() const { return m_deviceGroupTargetC; }

    // The five ShotSettings values the drift check compares. All -1 means
    // "nothing to compare against"; entries in m_pendingShotSettings always
    // hold real written values.
    struct ShotSettingsValues {
        double steamTargetC = -1.0;
        int steamDurationSec = -1;
        double hotWaterTempC = -1.0;
        int hotWaterVolMl = -1;
        double groupTargetC = -1.0;
    };

    // What the CURRENT report should have carried; -1 until our first write.
    // Valid from shotSettingsReported() until the next report. Not always the
    // newest write: see m_pendingShotSettings.
    double expectedSteamTargetC() const { return m_expectedShotSettings.steamTargetC; }
    int expectedSteamDurationSec() const { return m_expectedShotSettings.steamDurationSec; }
    double expectedHotWaterTempC() const { return m_expectedShotSettings.hotWaterTempC; }
    int expectedHotWaterVolMl() const { return m_expectedShotSettings.hotWaterVolMl; }
    double expectedGroupTargetC() const { return m_expectedShotSettings.groupTargetC; }
    bool shotSettingsNeedRetry() const { return m_shotSettingsNeedRetry; }

    // Temperatures round-trip through u8p0 / u16p8, so 0.5C absorbs the encoding
    // quantum and FP noise. Shared with MainController's drift check.
    static constexpr double kShotSettingsTempToleranceC = 0.5;
    double waterLevel() const { return m_waterLevel; }
    double waterLevelMm() const { return m_waterLevelMm; }
    int waterLevelMl() const { return m_waterLevelMl; }
    QString firmwareVersion() const { return m_firmwareVersion; }
    bool usbChargerOn() const { return m_usbChargerOn; }
    bool isHeadless() const { return m_isHeadless; }

    double descaleProgress() const { return m_descaleProgress; }
    int descaleStepIndex() const { return m_descaleStepIndex; }
    int descaleStepCount() const;
    int descaleSecondsRemaining() const { return m_descaleSecondsRemaining; }
    int descaleCycle() const { return m_descaleCycle; }
    Q_INVOKABLE void setIsHeadless(bool headless);  // Debug toggle
    int refillKitDetected() const { return m_refillKitDetected; }  // -1=unknown, 0=not detected, 1=detected
    int machineModel() const { return m_machineModel; }  // 0 = unknown; names in MachineModels
    // From connect until the model read is answered or given up on. A profile
    // must not be uploaded meanwhile: its format is not known yet.
    bool awaitingModel() const { return m_awaitingModel; }
    // What this machine's bytes and firmware mean. Never null.
    const MachineModel& model() const { return *m_model; }
    int firmwareBuildNumber() const { return m_firmwareBuildNumber; }  // 0 = unknown
    int heaterVoltage() const { return m_heaterVoltage; }  // 0=unknown, otherwise volts (e.g. 110, 220)
    // Read from MMR SERIAL_NUMBER on connect. Empty when unread or when the machine
    // reports 0 (de1app treats 0 as "no serial" too); cleared on disconnect. The
    // simulator reports kSimulatedSerial, which no Decent account can own, so the
    // server refuses its uploads (403) unless setSimulatedSerialNumber set one.
    QString serialNumber() const;
    // The machine answered the serial read with 0, as older DE1s do. Unlike an
    // unread serial, this one will not arrive; DecentAccount stands in for it.
    bool reportsNoSerialNumber() const { return !m_simulationMode && m_serialNumberRead && m_serialNumber == 0; }
    static constexpr const char* kSimulatedSerial = "SIM-DE1";
    // A real serial for the simulator to report instead, so a developer can test
    // Decent uploads end to end. Set only over MCP, held in memory for this app
    // run, never saved; empty restores kSimulatedSerial.
    void setSimulatedSerialNumber(const QString& serial);
    QString simulatedSerialNumber() const { return m_simulatedSerial; }
    // The raw readback bucketed to 120 / 230 / 0=unknown for a two-way UI choice.
    // The raw value is kept: it still carries whether the machine measured the
    // voltage or was told it.
    int nominalHeaterVoltage() const { return bucketHeaterVoltage(m_heaterVoltage); }

    // Transport abstraction
    void setTransport(DE1Transport* transport);
    DE1Transport* transport() const { return m_transport; }
    QString connectionType() const;

    bool simulationMode() const { return m_simulationMode; }
    void setSimulationMode(bool enabled);

    // Firmware-flash guard, set by FirmwareUpdater for the whole erase/upload/
    // verify sequence so MMR writes are dropped: a stray MMR packet (length
    // byte 4) interleaved with firmware chunks (length byte 16) on A006 forces
    // a failed verify + full retry. Like de1app's `currently_erasing_firmware`
    // gate in `mmr_write`, but covering all three phases, since chunk and MMR
    // writes share the characteristic during upload.
    bool firmwareFlashInProgress() const { return m_firmwareFlashInProgress; }
    void setFirmwareFlashInProgress(bool inProgress);

    // Simulator integration
    void setSimulatedState(DE1::State state, DE1::SubState subState);
    void emitSimulatedShotSample(const ShotSample& sample);
    // Which machine to simulate, by the number MachineModels lists it under.
    void setSimulatedModel(int number);
    // Deliberately NOT guarded on DECENZA_SIMULATOR, unlike the branches that
    // dereference m_simulator: it needs only the forward declaration, so
    // callers such as main.cpp's teardown `setSimulator(nullptr)` compile in
    // every configuration. A guard here broke the RelWithDebInfo nightly while
    // debug builds stayed green (PR Kulitorum/Decenza#1629).
    void setSimulator(DE1Simulator* simulator) { m_simulator = simulator; }

    // Hardware settings (heater calibration sent to firmware)
    void setSettings(SettingsHardware* settings);

    // The screensaver's state, mirrored from QML. A connect wakes the machine
    // only while the app is awake, or for a wake asked for while the link was
    // down: a reconnect alone never wakes it (#1976). The app falling asleep
    // cancels an owed wake, since auto-sleep skips goToSleep() while disconnected.
    void setAppAsleep(bool asleep) {
        m_appAsleep = asleep;
        if (asleep)
            m_wakeOwed = false;
    }

public slots:
    void connectToDevice(const QString& address);
    void connectToDevice(const QBluetoothDeviceInfo& device);
    void disconnect();

    // Machine control
    void requestState(DE1::State state);
    void startEspresso();
    void startSteam();
    bool startHotWater();
    void setHotWaterStartGuard(std::function<QString()> guard) { m_hotWaterStartGuard = std::move(guard); }
    QString hotWaterStartError() const { return m_hotWaterStartGuard ? m_hotWaterStartGuard() : QString(); }
    // Start HotWater or Espresso with no one at the machine: a recipe's second
    // step. Same BLE request as startHotWater/startEspresso; a GHC machine
    // accepts it only inside the firmware's post-step window, a rule the
    // simulator applies when its GHC is active.
    // True means requested; false means locally refused, before firmware acts.
    bool startUnattended(DE1::State state);
    // The firmware's steam-wand purge (SteamRinse). It ends by itself, and a GHC
    // machine accepts it without a tap.
    void startSteamPurge();
    void startFlush();
    void startDescale();
    bool cancelPendingDescale(); // Cancel only a descale still waiting for cold preparation
    void startClean();
    void startAirPurge();         // Transport mode: drains internal water via AirPurge state
    bool cancelPendingAirPurge(); // Cancel only a drain still waiting for cold preparation
    void stopOperation();         // Soft stop (for steam: stops flow, no purge)
    void stopOperationUrgent();   // Front of the GATT queue, for a faster stop (SAW)
    void stopOperationUrgent(qint64 sawTriggerMs);  // For SAW latency tracing
    void requestIdle();           // Hard stop (requests Idle state, triggers steam purge)
    void skipToNextFrame();   // Skip to next profile frame during extraction (0x0E)
    // True when the sleep command actually reached the transport; false when it
    // was dropped or deferred (flash in progress, profile upload in flight, no
    // transport). Not [[nodiscard]]: most callers are fire-and-forget UI
    // actions, and only the firmware flash needs the machine genuinely asleep.
    bool goToSleep();
    void wakeUp();

    // For the machine's own scale. Nothing happens on a machine without one.
    void tareIntegratedScale();
    void setIntegratedScaleStopWeight(double grams);  // 0 = the machine does not stop by weight
    // Nothing happens on a machine that cannot end steam this way. 0 = off.
    void setMilkTemperatureTarget(double celsius);

    // Profile upload
    void uploadProfile(const Profile& profile);
    void clearCommandQueue();  // Clear all pending BLE commands (use when extraction starts)

    // `reason` is an optional caller tag in the [ShotSettings] write / write
    // skipped log lines, so redundant calls can be attributed to their origin.
    void setShotSettings(double steamTemp, int steamDuration,
                        double hotWaterTemp, int hotWaterVolume,
                        double groupTemp,
                        const QString& reason = QString());

    // Re-send the last ShotSettings payload exactly as last commanded, for the
    // drift auto-heal path. Not re-derived from Settings: startSteamHeating()
    // and softStopSteam() write values that intentionally diverge from it
    // (e.g. heater on even when keepWarmWhenIdle is false), and
    // sendMachineSettings() would clobber them.
    void resendLastShotSettings();

    // The user's heater calibration, hot water flow and steam stop mode.
    void writeHeaterTweaks(const QString& reason);

    // MMR write. Identical writes to the same register are deduped against
    // m_lastMMRValues (a session log showed ~30 identical flush-flow MMR bursts
    // in 2.5 s from convergent slider signals). `reason` tags the [DE1][MMR]
    // log lines. `force=true` bypasses the dedup: the USB-charger register's
    // 10-minute auto-enable timeout needs the value reasserted.
    void writeMMR(uint32_t address, uint32_t value,
                  const QString& reason = QString(),
                  bool force = false);

    // Answered by registerRead() or registerReadFailed(); the answer is logged either way.
    // One still unanswered is not asked again.
    void readRegister(uint32_t address, const QString& reason) {
        if (!m_pendingMMRReads.contains(address)) issueMMRReadWithRetry(address, reason);
    }
    // After a command that changes the register: an answer to an earlier read does not count.
    void readRegisterAgain(uint32_t address, const QString& reason) {
        issueMMRReadWithRetry(address, reason);
    }
    // A Kept value the machine then reports differently is a warning in the log. Without the
    // hardware here, that is how an owner's log shows a setting that did not take.
    void writeRegister(const RegisterWrite& write, const QString& reason);

    // MMR write at the FRONT of the shared GATT queue, for writes that must go
    // out before the app suspends (ensureChargerOn on iOS). Always bypasses the
    // dedup check, but still updates m_lastMMRValues so a later identical
    // writeMMR is elided.
    void writeMMRUrgent(uint32_t address, uint32_t value,
                        const QString& reason = QString());

    // force=true resends an unchanged state, for the DE1's 10-min auto-disable.
    void setUsbChargerOn(bool on, bool force = false);

    // Like setUsbChargerOn but at the FRONT of the shared GATT queue. Used by
    // ensureChargerOn() on app exit and suspend; see the two call sites in
    // main.cpp for why the posted dispatch still gets an event-loop turn.
    void setUsbChargerOnUrgent(bool on);

    // Writes StartFillLevel via the WaterLevels characteristic.
    void setWaterRefillLevel(int refillPointMm);

    // Flow calibration multiplier (MMR 0x80383C: value = int(1000 * multiplier))
    void setFlowCalibrationMultiplier(double multiplier);

    // Refill kit control (MMR 0x80385C: 0=off, 1=on, 2=auto-detect)
    void setRefillKitPresent(int value);
    void requestRefillKitStatus();

    // ---- Sensor calibration (BLE A012) ------------------------------------
    //
    // The correction lives in the machine: nothing here is persisted, backed up,
    // or re-applied on connect.
    //
    // `reported` must be the MACHINE's reading, never a profile target; the
    // pair is assembled only in SensorCalibrationController::applyCorrection.
    //
    // False means the request was refused and NOTHING reached the machine.
    [[nodiscard]] bool sendCalibration(DE1::Calibration::Target target,
                                       DE1::Calibration::Command command,
                                       double reported,
                                       double measured);
    Q_INVOKABLE bool readCalibration(int target);
    // No restore-to-factory. Measured on hardware (2026-08-29): CalCommand 3
    // returns the CURRENT stored value, not a distinct factory one (both read
    // +0.89 before a write and +0.91 after). tst_de1device_mmrreads asserts
    // Command::ResetFactory is never sent.

    // The stored offset as last reported by the machine, per target. `has` is
    // false until a read is answered; do not substitute 0, which reads as "no
    // correction".
    Q_INVOKABLE double storedCalibration(int target) const;
    Q_INVOKABLE bool hasStoredCalibration(int target) const;

    // Nominal heater voltage (MMR 0x803834). Accepts 120 or 230 only; anything
    // else is refused and logged, because a wrong nominal voltage runs the
    // heater at the wrong duty.
    Q_INVOKABLE void setHeaterVoltage(int volts);

    // Buckets a raw HEATER_VOLTAGE readback to 120, 230, or 0 for "unclassified".
    static int bucketHeaterVoltage(int raw);

    // ---- Firmware update (BLE A009 / A006) --------------------------------
    // These writers talk directly to the transport and bypass the MMR dedup
    // cache: ~28,000 unique 16-byte chunks would grow the hash uselessly and
    // risk colliding with real register addresses.

    // Firmware owner's prelude: queue Sleep without clearing commands or
    // dropping the flash guard that blocks all ordinary state writes.
    void requestFirmwareSleep();
    void setSimulatedFirmwareBuild(int build);

    // Write the 7-byte FWMapRequest to A009 (firmware-update control).
    // `fwToErase=1, fwToMap=1` starts Phase 1 (erase). A second call with
    // `fwToErase=0, fwToMap=1, firstError={0xFF,0xFF,0xFF}` starts Phase 3
    // (verify-and-activate). See `DE1::Firmware::buildFWMapRequest`.
    void writeFWMapRequest(uint8_t fwToErase, uint8_t fwToMap,
                           std::array<uint8_t, 3> firstError = {0, 0, 0});

    // Stream one 16-byte firmware chunk to A006 (WRITE_TO_MMR) with opcode
    // 0x10 and a 24-bit little-endian address. Caller paces (de1app uses
    // ~1 ms between chunks). A non-16-byte payload is silently dropped.
    void writeFirmwareChunk(uint32_t address, const QByteArray& payload16);

    // Subscribe to FW_MAP_REQUEST notifications, on demand at the start of an
    // update (A009 is silent otherwise). There is no unsubscribe; the power
    // cycle at the end of verify disconnects BLE and ends the subscription.
    void subscribeFirmwareNotifications();

signals:
    void connectedChanged();
    void connectingChanged();
    void stateChanged();
    void subStateChanged();
    // The machine left a Sleep it had reported on this connection. state() alone can't tell:
    // it reads Sleep, or the last session's state, until the first report.
    void woke();
    void shotSampleReceived(const ShotSample& sample);
    void milkProbeChanged();
    void waterLevelChanged();
    void firmwareVersionChanged();
    void machineModelChanged();
    // On failure, `reason` matches the qWarning text so listeners can tell
    // retryable transients (frame sequence mismatch, ACK timeout) from
    // non-retryable events (supersede, queue clear, BLE disconnect). Empty on
    // success.
    void profileUploaded(bool success, const QString& reason = QString());
    void initialSettingsComplete();
    // The machine, real or simulated, is identified and has its initial settings.
    void machineReady();
    // The app is about to send the sleep, and has emptied the write queue. On Bluetooth the sleep
    // still overtakes a write made here.
    void aboutToSleep();
    // The app asked the machine to stop, for whatever reason.
    void idleRequested();
    void registerRead(uint32_t address, uint32_t value);
    void registerReadFailed(uint32_t address);  // no answer after the retries
    void errorOccurred(const QString& error);
    // Forwarded from the transport so consumers bind once to the stable
    // DE1Device and survive transport swaps.
    void de1LinkFault(const QString& kind);
    void simulationModeChanged();
    void guiEnabledChanged();
    void usbChargerOnChanged();
    void isHeadlessChanged();
    void refillKitDetectedChanged();
    // One signal for every descale progress property: they are recomputed
    // together from the same tick.
    void descaleProgressChanged();
    void heaterVoltageChanged();
    void serialNumberChanged();
    // Any stored calibration value changed; QML re-reads storedCalibration().
    void calibrationChanged();

    // A009 notification. de1app's spec describes two Phase 1 notifications —
    // fwToErase=1 (erase in progress) then fwToErase=0 (erase complete) — but
    // v1333+ sends only the completion one. Phase 3 success has firstError ==
    // {0xFF,0xFF,0xFD}.
    //
    // windowIncrement helps separate a terminal response from an in-progress
    // one: FirstError {0xFF,0xFF,0xFF} ("no error found", also what the request
    // carries) comes back on in-progress notifications too. See
    // FirmwareUpdater::onFwMapResponse for the full predicate.
    void fwMapResponse(uint16_t windowIncrement, uint8_t fwToErase,
                       uint8_t fwToMap, QByteArray firstError);
    // The DE1's stored ShotSettings, from the connect read or an indication
    // after a write; 0 means the heater/setting is off.
    void shotSettingsReported(double deviceSteamTargetC, int deviceSteamDurationSec,
                              double deviceHotWaterTempC, int deviceHotWaterVolMl,
                              double deviceGroupTargetC);

protected:
    void customEvent(QEvent* event) override;

private:
    std::function<QString()> m_hotWaterStartGuard;
    enum class StateWrite { Normal, Urgent };

    // The one place REQUESTED_STATE is written (from requestState,
    // stopOperationUrgent, goToSleep), so its log line tells a machine that
    // ignored us from one never asked. Callers check m_transport first.
    void writeRequestedState(DE1::State state, StateWrite urgency);

    // The 20-byte payload writeMMR and writeMMRUrgent share.
    static QByteArray buildMMRPayload(uint32_t address, uint32_t value);

    // Shared by writeMMR / writeMMRUrgent. True (and logs) when the caller
    // should bail.
    bool dropIfFirmwareFlashInProgress(uint32_t address, uint32_t value,
                                       const QString& reason,
                                       const char* label) const;

    // The same guard for command paths that don't go through writeMMR (state
    // changes, profile upload, shot settings, water levels, etc.).
    bool dropDeviceWriteIfFirmwareFlash(const char* label) const;

    // Transport signal handlers
    void clearTransportQueue();
    void onTransportConnected();
    void onTransportDisconnected();
    void forgetMachine();
    void onTransportDataReceived(const QBluetoothUuid& uuid, const QByteArray& data);
    void onTransportWriteComplete(const QBluetoothUuid& uuid, const QByteArray& data);

    // Parse methods (dispatch from onTransportDataReceived)
    void parseStateInfo(const QByteArray& data);
    void updateSteamPurgeRequest();
    void trackSteamPurgeRequest(DE1::State requestedState);
    void parseShotSample(const QByteArray& data);
    void publishShotSample(const ShotSample& sample);
    void parseShotSettings(const QByteArray& data);
    qsizetype indexOfPendingShotSettings(const ShotSettingsValues& v) const;
    void pushPendingShotSettings(const ShotSettingsValues& v);
    void parseWaterLevel(const QByteArray& data);
    void parseVersion(const QByteArray& data);
    void parseMMRResponse(const QByteArray& data);
    void parseCalibration(const QByteArray& data);
    void rebuildVersionLine3();

    static QString shownName(const char* name) {
        return QString::fromLatin1(name ? name : "Unknown");
    }

    // One-shot MMR read with timeout + bounded retry, so a dropped READ_FROM_MMR
    // notification (e.g. the post-connect subscription race) cannot leave a value
    // silently missing.
    // See docs/CLAUDE_MD/BLE_PROTOCOL.md (harden-de1-ble-reliability).
    void issueMMRReadWithRetry(uint32_t address, const QString& reason,
                               std::optional<uint32_t> written = std::nullopt);
    void finishRegisterRead(uint32_t address, uint32_t value);
    bool toSimulator() const { return m_simulationMode && m_simulator; }
    void sendMMRReadRequest(uint32_t address);
    void checkMMRReadTimeouts();

    void selectModel(int number);
    void setMilkTemperature(std::optional<double> celsius);
    // Ends the wait for the model number and sends the initial settings, once.
    void finishIdentification();
    void sendInitialSettings();

    // Profile upload tracking (frame-ACK verification, modeled on de1app's
    // confirm_de1_send_shot_frames_worked). startProfileUploadTracking() must
    // be called BEFORE queuing the header/frame writes so the listener is
    // attached in time to observe every writeComplete.
    void startProfileUploadTracking(const QString& profileTitle,
                                    const QList<QByteArray>& frames);
    void onProfileUploadWriteComplete(const QBluetoothUuid& uuid,
                                      const QByteArray& data);

    // Drop the dedup-cache entry for an MMR write that never landed, and name
    // the register in the log.
    void onWriteAbandoned(const QBluetoothUuid& uuid, const QByteArray& data);
    void finishProfileUpload(bool success, const QString& reason = QString());

    // Withdraw an upload's own still-queued HEADER_WRITE/FRAME_WRITE commands.
    qsizetype discardQueuedProfileWrites();

    // Writes the profile's tank_desired_water_temperature (clamped 0-45 °C)
    // to TANK_TEMP_THRESHOLD on every profile upload, so the next profile
    // overrides or clears the previous one's preheat. Direct-control mode's
    // raw header/frame path skips this and leaves the old preheat active.
    void writeTankPreheatForProfile(const Profile& profile);

    // Emits descaleProgressChanged() only when a value moved.
    void updateDescaleProgress();
    // Shared by BLE packet parsing and simulator state updates so both feed the
    // same progress timing and completion reset path.
    void updateDescaleProgressState(DE1::State previousState, DE1::SubState previousSubState);
    // Maintenance states (descale/clean/air purge) that the machine refused while
    // cold, deferred until it reports that it has left preheat. See requestMaintenanceState().
    void requestMaintenanceState(DE1::State state);
    bool applyColdMaintenanceWorkaround(DE1::State state);
    bool isMachineHeating() const;
    void flushPendingMaintenanceState();

    // Owned when created internally via connectToDevice(); set externally via setTransport() for USB
    DE1Transport* m_transport = nullptr;
    bool m_ownsTransport = false;

    DE1::State m_state = DE1::State::Sleep;
    bool m_stateReported = false;  // On this connection; until then m_state is a guess
    bool m_sleepSent = false;  // Sent, while m_state still shows the state before it
    enum class SteamPurgeRequest { None, Pending, Acknowledged, Running, Cancelling };
    SteamPurgeRequest m_steamPurgeRequest = SteamPurgeRequest::None;
    DE1::SubState m_subState = DE1::SubState::Ready;

    // Started when the machine enters Descale, read at each substate change.
    QElapsedTimer m_descaleTimer;
    qint64 m_descaleStepStartMs = 0;
    // Recomputes progress once a second so the bar advances between substate
    // boundaries, which can be seven minutes apart. Periodic UI refresh.
    QTimer* m_descaleTicker = nullptr;
    double m_descaleProgress = 0.0;
    int m_descaleStepIndex = 0;
    int m_descaleSecondsRemaining = 0;
    // Firmware runs the five steps more than once per descale, so a step alone
    // does not say how far along it is. Counted from the substate walking
    // BACKWARD (DescaleSteam back to a group step), the only signal the
    // firmware gives that a cycle restarted.
    int m_descaleCycle = 0;

    // Set when a maintenance request was held back because the machine was cold on
    // firmware that drops those requests (see applyColdMaintenanceWorkaround). Cleared
    // by the state packet that shows the machine has left preheat.
    DE1::State m_pendingMaintenanceState = DE1::State::NoRequest;
    double m_pressure = 0.0;
    double m_flow = 0.0;
    double m_mixTemp = 0.0;
    double m_headTemp = 0.0;
    double m_goalPressure = 0.0;
    double m_goalFlow = 0.0;
    double m_goalTemperature = 0.0;
    double m_steamTemp = 0.0;
    std::optional<double> m_milkTemperature;
    // -1 until first report, so "never heard back" differs from "target is 0".
    double m_deviceSteamTargetC = -1.0;
    int m_deviceSteamDurationSec = -1;
    double m_deviceHotWaterTempC = -1.0;
    int m_deviceHotWaterVolMl = -1;
    double m_deviceGroupTargetC = -1.0;
    // Last ShotSettings values we wrote, tracked here so every setShotSettings
    // caller is covered. -1 until first write.
    double m_commandedSteamTargetC = -1.0;
    int m_commandedSteamDurationSec = -1;
    double m_commandedHotWaterTempC = -1.0;
    int m_commandedHotWaterVolMl = -1;
    double m_commandedGroupTargetC = -1.0;
    // Writes we have not yet seen the DE1 confirm, oldest first, and what the
    // most recent report should have carried.
    //
    // A report can answer an OLDER write than our newest: profile activation
    // writes ShotSettings three times in ~12 ms (uploadCurrentProfile,
    // applySteamSettings, applyHotWaterSettings) and the answers trail behind.
    // A user log (2026-09-01) showed 12 false drift WARNs across six bursts.
    //
    // So a report is an in-flight echo, not drift, when it matches ANY write
    // still unconfirmed. A match rather than a positional pop: one answer per
    // write holds only on BleTransport; SerialTransport's read() is a no-op once
    // subscribed (serialtransport.cpp:104), and clearCommandQueue() or an
    // abandoned read breaks it on BLE too. A slipped queue stays slipped for
    // the connection. With no match it falls back to the newest write.
    static constexpr qsizetype kMaxPendingShotSettings = 8;
    QList<ShotSettingsValues> m_pendingShotSettings;
    ShotSettingsValues m_expectedShotSettings;
    // Raw 9-byte payload of the most recent ShotSettings write, for
    // resendLastShotSettings(). Bytes 5-6 (TargetHotWaterLength,
    // TargetEspressoVol) are hardcoded in setShotSettings() and have no
    // commanded-value members.
    QByteArray m_lastShotSettingsPayload;
    // Retain the payload for drift recovery even if queue cancellation made
    // it unsafe to suppress a matching write.
    bool m_shotSettingsNeedRetry = false;
    // Last value written to each MMR address; writeMMR() skips a matching
    // write. Cleared on transport disconnect so a reconnect re-writes real values.
    QHash<uint32_t, uint32_t> m_lastMMRValues;
    // Keepalive writes re-assert an unchanged value every 60 s (BatteryManager's USB-charger
    // refresh; the DE1 auto-disables the port after 10 minutes). Their log line was 3,042 lines in
    // a 48-hour capture, 15% of the log, so it prints only on a value CHANGE (with the count of
    // re-asserts it stood for) and at the disconnect flush.
    // Episodic: a run is one connected session. Flushed in forgetMachine().
    LogCollapse m_keepaliveLog{LogCollapse::kChangesOnly};

    // Elided writes (the MMR cache and the ShotSettings payload compare, both above). One line
    // answers "the machine ignored my setting" by naming the caller; repeats do not (one field
    // session carried 65, in byte-identical bursts of four). Keyed by message TEXT, so a different
    // caller eliding the same value still prints.
    //
    // TWO instances because the flush prints its keys under one tag: a shared table would send
    // [ShotSettings] text out under [MMR].
    // Episodic: a run is one connected session. Both flushed in forgetMachine().
    LogCollapse m_mmrSkipLog{LogCollapse::kChangesOnly};
    LogCollapse m_shotSettingsSkipLog{LogCollapse::kChangesOnly};
    // Answers to register reads, keyed by address, so a polled value prints when it changes.
    // Episodic, as above.
    LogCollapse m_registerReadLog{LogCollapse::kChangesOnly};
    // Cleared on a response for that address, when retries are exhausted, and
    // on transport disconnect.
    struct PendingMMRRead {
        int attemptsRemaining;
        qint64 deadlineMs;
        QString reason;
        std::optional<uint32_t> written = std::nullopt;  // what a Kept write expects to read
        // Answers still due to earlier reads of this register.
        int outdatedAnswers = 0;
    };
    QHash<uint32_t, PendingMMRRead> m_pendingMMRReads;
    QTimer m_mmrReadRetryTimer;
    // Decaid's proven values for this DE1 read pattern (subscribe-before-write,
    // 4s timeout, 2 retries); the write retry constants are tuned for a
    // different failure (a write that never gets a GATT-level ack).
    static constexpr int MMR_READ_TIMEOUT_MS = 4000;
    static constexpr int MMR_READ_MAX_RETRIES = 2;
    double m_waterLevel = 0.0;
    double m_waterLevelMm = 0.0;  // Smoothed mm value (sensor offset applied) — see parseWaterLevel
    int m_waterLevelMl = 0;       // Volume in ml (from CAD lookup table)
    double m_lastEmittedWaterLevel = -1.0;  // Throttle: only emit when change >= 0.5%
    int m_lastEmittedWaterLevelMl = -1;    // Throttle: also emit when ml changes (color thresholds)

    // Why the level is smoothed. At idle the sensor dithers ~+/-1 mm, under a 2 mm hysteresis.
    // Under the pump the tank sloshes: a field log measured swings of 5.5 mm to 33.5 mm inside
    // four seconds, 220 lines in one 3.7-hour session. A higher threshold would also swallow a
    // slow drawdown; slosh differs in FREQUENCY, so filter instead. This EMA has a time constant
    // near 3 s at the observed ~4 Hz sample rate: slosh falls below the 2 mm gate, a refill
    // resolves within a few seconds, a drawdown is untouched.
    //
    // The smoothed value feeds the PROPERTY too: the refill warning and tank colour band want
    // stability, at the cost of a genuine step (tank lifted out) reported ~3 s late.
    static constexpr double WATER_LEVEL_SMOOTHING_ALPHA = 0.08;
    // Seeded from the first sample, or every connect shows the tank filling from empty.
    bool m_waterLevelSeeded = false;

    // Last water level LOGGED, not EMITTED: the log speaks only on a 2 mm move, and keeps both
    // endpoints so the line can state the DELTA it represents.
    double m_lastLoggedWaterLevelMm = -1000.0;
    int m_lastLoggedWaterLevelMl = -1;
    static constexpr double WATER_LEVEL_LOG_HYSTERESIS_MM = 2.0;
    QString m_firmwareVersion;
    int m_firmwareBuildNumber = 0;
    int m_firmwareBuildBeforeSimulation = 0;
    QString m_firmwareVersionBeforeSimulation;
    int m_machineModel = 0;
    int m_machineModelBeforeSimulation = 0;
    const MachineModel* m_model;
    bool m_awaitingModel = false;
    int m_heaterVoltage = 0;  // 0=unknown, read from MMR HEATER_VOLTAGE
    uint32_t m_serialNumber = 0;  // 0=unknown, read from MMR SERIAL_NUMBER
    bool m_serialNumberRead = false;
    QString m_simulatedSerial;
    QString simulatedVersionText() const;

    // Stored calibration per target, absent until the machine answers a read.
    // Indexed by DE1::Calibration::Target; the flow slot exists because the
    // enum has three values, not because flow is offered.
    static constexpr int kCalibrationTargets = 3;
    std::optional<double> m_storedCalibration[kCalibrationTargets];
    // Facts about one machine, and the app can be pointed at another. Cleared
    // in the same reset block as m_lastMMRValues.
    void clearCalibrationCache();

    // Simulation only: the values a simulated machine holds, so the wizard is
    // testable off hardware. de1app likewise feeds its Calibrate page synthetic
    // replies when no machine is present (de1plus/gui.tcl:2525-2529).
    double m_simStoredCalibration[kCalibrationTargets] = {0.0, 0.0, 0.0};
    // The machine applies a TENTH of each requested correction. Measured on
    // hardware: +0.2 moved the stored offset +0.02, +0.4 moved it +0.04. Hence
    // the vendor instruction "retest until the two agree".
    static constexpr double kFirmwareCorrectionFraction = 0.1;
    // Feeds parseCalibration() a packed reply, so the simulated path exercises
    // the same parse and WriteKey == 0 rule the machine will drive.
    void simulateCalibrationReply(DE1::Calibration::Target target,
                                  DE1::Calibration::Command command,
                                  double reported, double measured);
    // So a bad index from QML cannot walk off the arrays above.
    static bool isCalibrationTarget(int target) {
        return target >= 0 && target < kCalibrationTargets;
    }
    uint32_t m_cpuBoardModel = 0;

    // True from connectToDevice() until the ready marker fires. Not the same as
    // isConnected(), which goes true when the characteristics register
    // (bletransport.cpp:579), about 0.75 s earlier on an SM-X210; writes go
    // through in that gap (PR Kulitorum/Decenza#1955, PR Kulitorum/Decenza#1956, PR Kulitorum/Decenza#1957). Test anything that cares
    // against BOTH, as goToSleep() and wakeUp() do.
    bool m_connecting = false;
    bool m_simulationMode = false;
    bool m_firmwareFlashInProgress = false;
    DE1Simulator* m_simulator = nullptr;
    SettingsHardware* m_settings = nullptr;
    bool m_profileUploadInProgress = false;
    bool m_sleepPendingAfterUpload = false;  // Sleep requested during profile upload
    // A sleep asked for while the connect was still in flight. Owed and Sent
    // differ because the characteristics can go ready while m_connecting is
    // still true: goToSleep() then writes at once, and the connect must not
    // re-send it (SM-X210, 2026-09-19). Either way the connect must not send
    // its usual wake.
    enum class ConnectSleep { None, Owed, Sent };
    ConnectSleep m_connectSleep = ConnectSleep::None;
    bool m_appAsleep = false;
    bool m_linkWasUp = false;  // onTransportConnected() ran for the current link
    // A wake asked for while the link was down. Survives failed attempts (they
    // run onTransportDisconnected()) until a connect sends it or a sleep
    // supersedes it.
    bool m_wakeOwed = false;
    void oweWakeToConnect();

    // Frame-ACK verification for the in-flight upload (cleared by
    // finishProfileUpload()): the leading byte of every queued frame, against
    // the leading byte of each FRAME_WRITE ACK, compared once all have arrived.
    QString m_uploadProfileTitle;
    QList<uint8_t> m_uploadExpectedFrameBytes;
    QList<uint8_t> m_uploadSeenFrameBytes;
    bool m_uploadHeaderAcked = false;
    QMetaObject::Connection m_uploadConnection;
    QTimer m_uploadTimeoutTimer;
    // Monotonic ms of the last SUCCESSFUL upload, or 0. startEspresso() defers
    // up to PROFILE_UPLOAD_SETTLE_MS from here so it doesn't race the
    // firmware's post-upload flash write. Reset only on transport disconnect:
    // re-entrancy is gated by m_espressoStartDeferred, and the elapsed-time
    // check makes a stale timestamp harmless.
    qint64 m_lastProfileUploadCompleteMs = 0;
    // So a concurrent second startEspresso() can't bypass the settle window.
    bool m_espressoStartDeferred = false;
    // A member timer, not QTimer::singleShot, so a disconnect inside the
    // window can cancel the pending start.
    QTimer m_espressoSettleTimer;
    // Decaid's proven profileDownloadGuard value for the same firmware timing.
    static constexpr int PROFILE_UPLOAD_SETTLE_MS = 500;
    bool m_usbChargerOn = true;  // Default on (safe default like de1app)
    // True if the app may start operations (no GHC, or a GHC present but
    // inactive). Default TRUE like de1app's ghc_is_installed = 0; only a
    // positive GHC read flips it (see parseMMRResponse). Defaulting false
    // would brick every start button until that read returns, or forever if
    // it is dropped.
    bool m_isHeadless = true;
    bool m_ghcStatusKnown = false;
    int m_refillKitDetected = -1;  // -1=unknown, 0=not detected, 1=detected

    // SAW stop latency instrumentation (monotonic ms timestamps)
    // A stop-at-weight ack slower than this logs at WARN rather than DEBUG.
    // 300 ms is roughly 0.6 g at a typical 2 ml/s pour, where overshoot is
    // something a user would taste. Only picks the log tier.
    static constexpr qint64 SAW_SLOW_ACK_WARN_MS = 300;

    bool m_sawStopWritePending = false;
    qint64 m_lastSawTriggerMs = 0;
    qint64 m_lastSawWriteMs = 0;

#ifdef DECENZA_TESTING
    friend class tst_SAV;
    friend class tst_MachineState;
    friend class tst_ProfileManager;
    friend class tst_MachineStatusSnapshot;
    friend class tst_MqttClient;
    friend class tst_RelayClient;
    friend class tst_MMRWrite;
    friend class tst_DE1DeviceFirmware;
    friend class tst_ShotSampleDecode;
    friend class tst_DE1DeviceMMRReads;
    friend class tst_SensorCalibration;
    friend class tst_DE1DeviceHeadless;
    friend class tst_ShotSettings;
#endif
};
