#include "simulator/firmwareflashsimulator.h"
#include "core/diagnosticlogging.h"
#include "controllers/firmwareupdater.h"

#include <QCryptographicHash>
#include <QDebug>
#include <QFile>
#include <QLoggingCategory>

#include "ble/de1device.h"
#include "ble/de1transport.h"
#include "ble/protocol/firmwarepackets.h"
#include "machine/models/machinemodel.h"

#include <memory>

// Shared logging category with FirmwareAssetCache (defined there).
Q_DECLARE_LOGGING_CATEGORY(firmwareLog)

using namespace DE1::Firmware;

namespace {

// Fixed wait between the erase command and the first firmware chunk, on
// every platform. de1app waits 10 s on every real flash; its 1 s arm is the
// no-BLE dry run, chosen by `$::has_bluetooth`, not by platform
// (de1_comms.tcl:940-950). 1 s is too short anyway: a captured flash on a
// DE1+/PCB 1.3 took 1.31 s to report erase-complete.
constexpr int DEFAULT_POST_ERASE_WAIT_MS = 10000;

QString formatElapsed(qint64 ms) {
    if (ms < 0) return QStringLiteral("[+--:--.---]");
    const qint64 secs = ms / 1000;
    const qint64 mins = secs / 60;
    return QStringLiteral("[+%1:%2.%3]")
        .arg(mins,       2, 10, QLatin1Char('0'))
        .arg(secs % 60,  2, 10, QLatin1Char('0'))
        .arg(ms % 1000,  3, 10, QLatin1Char('0'));
}

}  // namespace

FirmwareUpdater::FirmwareUpdater(DE1Device* device, FirmwareAssetCache* cache,
                                 QObject* parent)
    : QObject(parent)
    , m_device(device)
    , m_cache(cache)
    , m_bundledFamily(cache ? cache->machineFamily() : QString())
    , m_postEraseWaitMs(DEFAULT_POST_ERASE_WAIT_MS)
{
    m_postEraseWaitTimer.setSingleShot(true);
    m_eraseTimeoutTimer.setSingleShot(true);
    m_verifyTimeoutTimer.setSingleShot(true);
    m_verifyDisconnectGrace.setSingleShot(true);

    connect(&m_postEraseWaitTimer, &QTimer::timeout,
            this, &FirmwareUpdater::onPostEraseWaitComplete);
    connect(&m_chunkPumpTimer, &QTimer::timeout,
            this, &FirmwareUpdater::onChunkPumpTick);
    connect(&m_eraseTimeoutTimer, &QTimer::timeout,
            this, &FirmwareUpdater::onEraseTimeout);
    connect(&m_verifyTimeoutTimer, &QTimer::timeout,
            this, &FirmwareUpdater::onVerifyTimeout);
    connect(&m_verifyDisconnectGrace, &QTimer::timeout,
            this, &FirmwareUpdater::onVerifyDisconnectGrace);

    if (m_cache) {
        connect(m_cache, &FirmwareAssetCache::checkFinished,
                this, &FirmwareUpdater::onCheckFinished);
        connect(m_cache, &FirmwareAssetCache::downloadFinished,
                this, &FirmwareUpdater::onDownloadFinished);
        connect(m_cache, &FirmwareAssetCache::downloadFailed,
                this, &FirmwareUpdater::onDownloadFailed);
    }

#ifdef DECENZA_SIMULATOR
    m_simulatedFlashTransport = new FirmwareFlashSimulator(this);
    connect(m_simulatedFlashTransport, &DE1Transport::dataReceived, this,
        [this](const QBluetoothUuid& uuid, const QByteArray& data) {
            if (!m_simulatedFlash || uuid != DE1::Characteristic::FW_MAP_REQUEST) return;
            const auto map = parseFWMapNotification(data);
            if (map) onFwMapResponse(map->windowIncrement, map->fwToErase, map->fwToMap,
                QByteArray(reinterpret_cast<const char*>(map->firstError.data()), 3));
        });
#endif
    if (m_device) {
        connect(m_device, &DE1Device::fwMapResponse, this,
            [this](uint16_t window, uint8_t erase, uint8_t map, const QByteArray& error) {
                if (!m_simulatedFlash) onFwMapResponse(window, erase, map, error);
            });
        connect(m_device, &DE1Device::connectedChanged,
                this, &FirmwareUpdater::onDeviceConnectionChanged);
        connect(m_device, &DE1Device::firmwareVersionChanged,
                this, &FirmwareUpdater::onDeviceFirmwareVersionChanged);
        connect(m_device, &DE1Device::simulationModeChanged,
                this, &FirmwareUpdater::isSimulatedChanged);
        connect(m_device, &DE1Device::machineModelChanged,
                this, &FirmwareUpdater::availabilityChanged);
        // The writeComplete subscription is deferred to beginErasePhase:
        // m_device->transport() is still null here, so a connect would no-op.
    }
    // Default here so application wiring and tests share one readback.
    setInstalledVersionProvider([this]() -> uint32_t {
        const int build = m_device ? m_device->firmwareBuildNumber() : 0;
        return build > 0 ? static_cast<uint32_t>(build) : 0;
    });
}

void FirmwareUpdater::onDeviceFirmwareVersionChanged() {
    if (!m_installedVersionProvider) return;
    const uint32_t v = m_installedVersionProvider();
    if (v != m_installedVersion) {
        m_installedVersion = v;
        DIAG_CDEBUG(DE1, "Firmware", firmwareLog) << "installed version refreshed:" << v;
        emit installedVersionChanged();
    }

    // Post-reboot version arrival decides AwaitingReboot/verify-reconnect. On a
    // real DE1 the MMR 0x800010 read lands after the connect signal, so
    // onDeviceConnectionChanged cannot decide it.
    //
    // m_flashCompleted lets this succeed retroactively from Failed, when the
    // grace window expired while the DE1 was still booting.
    const bool retroactiveFromFailed =
        m_state == State::Failed && m_flashCompleted;
    if ((m_verifyingAmbiguous || retroactiveFromFailed) && v > 0) {
        // Exact match, not >=: for a downgrade, `>= target` passes on the
        // stale pre-flash version. Only the exact target proves the DE1
        // booted into the new bank.
        if (v == m_availableVersion) {
            if (retroactiveFromFailed) {
                DIAG_CWARN(DE1, "Firmware", firmwareLog)
                    << formatElapsed(m_updateTimer.isValid() ? m_updateTimer.elapsed() : -1)
                    << "retroactive success: DE1 reconnected on v" << v
                    << "after failure — flashing actually worked";
                m_errorMessage.clear();
                m_retryAvailable = false;
            }
            completeSuccess();
        } else if (m_verifyingAmbiguous) {
            // Booted into something other than the target: prompt a power-cycle.
            m_verifyDisconnectGrace.stop();
            if (m_state != State::AwaitingReboot) {
                setProgress(1.0);
                setState(State::AwaitingReboot);
            }
            if (!m_needsManualReboot) {
                m_needsManualReboot = true;
                emit needsManualRebootChanged();
                DIAG_CWARN(DE1, "Firmware", firmwareLog)
                    << formatElapsed(m_updateTimer.isValid() ? m_updateTimer.elapsed() : -1)
                    << "DE1 reports old version" << v
                    << "after flash — prompting user to power-cycle";
            }
            // Leave m_verifyingAmbiguous=true so a later disconnect+
            // reconnect after the user power-cycles re-runs the check.
        }
    }
}

void FirmwareUpdater::onDeviceConnectionChanged() {
    if (!m_device) return;

    // Reconnect path. At reconnect `firmwareBuildNumber` is still the cached
    // pre-flash value until the MMR 0x800010 read lands (hundreds of ms later),
    // so onDeviceFirmwareVersionChanged decides. Short-circuit only when the
    // cached value already matches the target.
    if (m_device->isConnected()) {
        if (m_verifyingAmbiguous) {
            const uint32_t installed = m_installedVersionProvider
                ? m_installedVersionProvider() : m_installedVersion;
            m_installedVersion = installed;
            if (installed == m_availableVersion && installed > 0) {
                completeSuccess();
            }
        }
        return;
    }

    switch (m_state) {
        case State::Erasing:
        case State::Uploading:
            failWith(QStringLiteral("DE1 disconnected during firmware update"),
                     /*retryable*/ true);
            break;
        case State::Verifying:
        case State::AwaitingReboot:
            m_verifyingAmbiguous = true;
            m_verifyTimeoutTimer.stop();
            m_verifyDisconnectGrace.start(m_verifyDisconnectGraceMs);
            break;
        default:
            break;
    }
}

void FirmwareUpdater::onVerifyDisconnectGrace() {
    if (!m_verifyingAmbiguous) return;
    m_verifyingAmbiguous = false;
    failWith(QStringLiteral("DE1 did not reconnect after verify"),
             /*retryable*/ true);
}

FirmwareUpdater::~FirmwareUpdater() {
    // Torn down mid-flash, the DE1Device (owned by main.cpp) outlives us; a
    // stuck flash-in-progress flag would silently drop every later MMR write.
    if (m_device && m_device->firmwareFlashInProgress()) {
        m_device->setFirmwareFlashInProgress(false);
    }
}

// ---- Injection hooks ----------------------------------------------------

void FirmwareUpdater::setInstalledVersionProvider(std::function<uint32_t()> fn) {
    m_installedVersionProvider = std::move(fn);
    // Pull immediately: firmwareVersionChanged may already have fired.
    if (m_installedVersionProvider) {
        const uint32_t v = m_installedVersionProvider();
        if (v != m_installedVersion) {
            m_installedVersion = v;
            emit installedVersionChanged();
        }
    }
}

void FirmwareUpdater::setPreconditionProvider(std::function<bool()> fn) {
    m_preconditionProvider = std::move(fn);
}

// ---- Read-only state helpers -------------------------------------------

int FirmwareUpdater::installedVersion() const {
    return static_cast<int>(m_installedVersion);
}

bool FirmwareUpdater::canInstall() const {
    return m_device && m_device->machineModel() != 0
        && m_device->model().firmwareFamily() == m_bundledFamily;
}

bool FirmwareUpdater::unsupportedMachine() const {
    return m_device && m_device->machineModel() != 0 && !canInstall();
}

bool FirmwareUpdater::isSimulated() const {
    return m_device && m_device->simulationMode();
}

QString FirmwareUpdater::stateText() const {
    switch (m_state) {
        case State::Idle:           return QStringLiteral("Idle");
        case State::Checking:       return QStringLiteral("Checking for update");
        case State::Downloading:    return QStringLiteral("Downloading firmware");
        case State::Ready:           return QStringLiteral("Ready to install");
        case State::Erasing:        return QStringLiteral("Erasing flash");
        case State::Uploading:      return QStringLiteral("Uploading firmware");
        case State::Verifying:      return QStringLiteral("Verifying");
        case State::Succeeded:      return QStringLiteral("Update complete");
        case State::Failed:         return QStringLiteral("Update failed");
        case State::AwaitingReboot: return QStringLiteral("Power-cycle the DE1 to load new firmware");
    }
    return QString();
}

int FirmwareUpdater::estimatedUploadSecondsRemaining() const {
    if (m_state != State::Uploading || !m_updateTimer.isValid() ||
        m_chunksAcked <= 0 || m_chunksTotal <= 0) return -1;
    if (m_chunksAcked >= m_chunksTotal) return 0;
    const qint64 elapsedMs = m_updateTimer.elapsed() - m_uploadStartedMs;
    if (elapsedMs <= 0) return -1;
    // Queueing chunks is much faster than sending them, so only ACKs give a rate.
    const qint64 remainingMs = elapsedMs * (m_chunksTotal - m_chunksAcked) / m_chunksAcked;
    return static_cast<int>((remainingMs + 999) / 1000);
}

void FirmwareUpdater::setState(State newState) {
    if (m_state == newState) return;
    DIAG_CDEBUG(DE1, "Firmware", firmwareLog)
        << formatElapsed(m_updateTimer.isValid() ? m_updateTimer.elapsed() : -1)
        << "state:" << stateText() << "->" << [&]{
            const State old = m_state; m_state = newState;
            const QString s = stateText(); m_state = old;
            return s;
        }();

    // Defense in depth: the MMR-write guard is engaged by beginErasePhase()
    // and cleared by completeSuccess()/failWith(). Any other exit from an
    // active-flash state must clear it too, or every MMR write is dropped.
    const bool wasActiveFlash =
        m_state == State::Erasing || m_state == State::Uploading ||
        m_state == State::Verifying || m_state == State::AwaitingReboot;
    const bool nowActiveFlash =
        newState == State::Erasing || newState == State::Uploading ||
        newState == State::Verifying || newState == State::AwaitingReboot;
    if (wasActiveFlash && !nowActiveFlash && m_device &&
        m_device->firmwareFlashInProgress()) {
        DIAG_CWARN(DE1, "Firmware", firmwareLog)
            << formatElapsed(m_updateTimer.isValid() ? m_updateTimer.elapsed() : -1)
            << "leaving active-flash state without completeSuccess/"
               "failWith — clearing MMR guard as a safety net";
        m_device->setFirmwareFlashInProgress(false);
    }

    m_state = newState;
    emit stateChanged();
}

void FirmwareUpdater::setProgress(double p) {
    if (p < 0.0) p = 0.0;
    if (p > 1.0) p = 1.0;
    if (qFuzzyCompare(1.0 + m_progress, 1.0 + p)) return;
    m_progress = p;
    emit progressChanged();
}

// ---- Public actions -----------------------------------------------------

void FirmwareUpdater::checkForUpdate() {
    if (!m_cache) return;
    if (m_state == State::Checking || m_state == State::Downloading) return;
    // Refuse while a flash is running. The periodic check (MainController's
    // constructor: 30 s after first launch, then weekly) can fire mid-flash,
    // and setState(Checking) would abandon the flash with the MMR guard stuck.
    if (m_state == State::Erasing || m_state == State::Uploading ||
        m_state == State::Verifying || m_state == State::AwaitingReboot) {
        DIAG_CDEBUG(DE1, "Firmware", firmwareLog)
            << formatElapsed(m_updateTimer.isValid() ? m_updateTimer.elapsed() : -1)
            << "check skipped (flash in progress, state="
            << stateText() << ")";
        return;
    }
    if (!m_updateTimer.isValid()) m_updateTimer.start();
    const uint32_t installed = m_installedVersionProvider
        ? m_installedVersionProvider() : m_installedVersion;
    m_installedVersion = installed;
    DIAG_CDEBUG(DE1, "Firmware", firmwareLog)
        << formatElapsed(m_updateTimer.elapsed())
        << "check started, installed=" << installed;
    setState(State::Checking);
    m_cache->checkForUpdate(installed);
}

void FirmwareUpdater::startUpdate() {
    if (!canInstall()) {
        DIAG_CWARN(DE1, "Firmware", firmwareLog)
            << "startUpdate refused (the bundled firmware is for" << m_bundledFamily
            << "and the connected machine's model is"
            << (m_device ? m_device->machineModel() : 0) << ")";
        return;
    }
    beginUpdate();
}

void FirmwareUpdater::beginUpdate() {
    if (!m_cache || !m_device) return;

    // Refuse to re-enter while a flash is running (a stray MCP call or
    // double tap), for the same reason as checkForUpdate().
    if (m_state == State::Erasing || m_state == State::Uploading ||
        m_state == State::Verifying || m_state == State::AwaitingReboot ||
        m_state == State::Downloading) {
        DIAG_CWARN(DE1, "Firmware", firmwareLog)
            << formatElapsed(m_updateTimer.isValid() ? m_updateTimer.elapsed() : -1)
            << "startUpdate ignored (flash already in progress, state="
            << stateText() << ")";
        return;
    }

    m_verifyingAmbiguous = false;
    m_flashCompleted = false;
    m_verifyRequestAcked = false;
    m_verifyTimedOut = false;
    m_verifyDisconnectGrace.stop();
    if (m_needsManualReboot) {
        m_needsManualReboot = false;
        emit needsManualRebootChanged();
    }

    if (m_preconditionProvider && !m_preconditionProvider()) {
        // Retryable once the shot/steam finishes.
        m_errorMessage = QStringLiteral("Finish current operation first");
        m_retryAvailable = true;
        setState(State::Failed);
        return;
    }

    // This attempt's log prefix starts at [+00:00.000].
    m_updateTimer.restart();
    setProgress(0.0);

    setState(State::Downloading);
    m_cache->downloadIfNeeded();
}

void FirmwareUpdater::retry() {
    if (!retryAvailable()) return;
    m_errorMessage.clear();
    m_retryAvailable = false;
    setProgress(0.0);
    beginUpdate();
}

void FirmwareUpdater::dismissLingeringFailure() {
    if (m_state != State::Failed) return;
    m_errorMessage.clear();
    m_retryAvailable = false;
    setProgress(0.0);
    setState(State::Idle);
}

void FirmwareUpdater::dismissAvailability() {
    if (!m_updateAvailable) return;
    m_dismissedVersion = m_availableVersion;
    m_updateAvailable = false;
    emit availabilityChanged();
}

// ---- Asset-cache callbacks ---------------------------------------------

void FirmwareUpdater::onCheckFinished(FirmwareAssetCache::CheckResult result) {
    if (m_state != State::Checking && m_state != State::Idle) return;
    if (result.kind == FirmwareAssetCache::CheckResult::Error) {
        m_availableVersion = 0;
        m_availableVersionLabel.clear();
        m_availableChannelLabel.clear();
        m_availableReleaseNotes.clear();
        m_updateAvailable = false;
        m_isDowngrade = false;
        m_isReflash = false;
        emit availabilityChanged();
        failWith(QStringLiteral("The firmware file is not valid. Please report this."),
                 /*retryable*/ false);
        return;
    }
    m_availableVersion = result.remoteVersion;
    m_availableVersionLabel = result.versionLabel.isEmpty()
        ? (result.remoteVersion > 0 ? QString::number(result.remoteVersion) : QString())
        : result.versionLabel;
    m_availableChannelLabel = result.channelLabel;
    m_availableReleaseNotes = result.releaseNotes;
    // updateAvailable reflects the pure version comparison, so users
    // can still see what *would* be flashable against a real DE1.
    const bool offersFlash =
        (result.kind == FirmwareAssetCache::CheckResult::Newer ||
         result.kind == FirmwareAssetCache::CheckResult::Older);
    m_isDowngrade = (result.kind == FirmwareAssetCache::CheckResult::Older);
    // Same build is not an "update available" — the banner stays quiet — but
    // it is still flashable, so the QML labels and warns off this flag rather
    // than off updateAvailable.
    m_isReflash   = (result.kind == FirmwareAssetCache::CheckResult::Same);
    if (offersFlash) {
        // The pin holds until the remote version changes, in either direction.
        if (result.remoteVersion != m_dismissedVersion) {
            m_dismissedVersion = 0;
            m_updateAvailable  = true;
        } else {
            m_updateAvailable  = false;
        }
    } else {
        m_updateAvailable = false;
    }
    DIAG_CDEBUG(DE1, "Firmware", firmwareLog)
        << "check finished: remote=" << result.remoteVersion
        << " kind=" << (result.kind == FirmwareAssetCache::CheckResult::Newer ? "Newer"
                       : result.kind == FirmwareAssetCache::CheckResult::Older ? "Older"
                       : result.kind == FirmwareAssetCache::CheckResult::Same  ? "Same"
                                                                                : "Error")
        << " updateAvailable=" << updateAvailable()
        << " isDowngrade=" << m_isDowngrade
        << " isReflash=" << m_isReflash
        << (result.errorDetail.isEmpty() ? QString() : QStringLiteral(" err=") + result.errorDetail);
    emit availabilityChanged();
    setState(State::Idle);
}

void FirmwareUpdater::onDownloadFinished(QString path, Header header) {
    Q_UNUSED(path);
    Q_UNUSED(header);
    if (m_state != State::Downloading) return;

    // No version gate, as in de1app (every version check in
    // start_firmware_update, de1_comms.tcl:884-895, is commented out). A re-flash
    // of the same build is how a bank that verified but did not take is
    // recovered, and it is safe: the write lands in the inactive bank. The UI
    // warns instead of blocking.
    const uint32_t currentInstalled = m_installedVersionProvider
        ? m_installedVersionProvider() : m_installedVersion;
    m_installedVersion = currentInstalled;

    m_availableVersion = header.version;
    if (m_availableVersionLabel.isEmpty()) {
        m_availableVersionLabel = QString::number(header.version);
    }
    if (m_cache) {
        if (m_availableChannelLabel.isEmpty()) {
            m_availableChannelLabel = m_cache->selectedChannelLabel();
        }
        if (m_availableReleaseNotes.isEmpty()) {
            m_availableReleaseNotes = m_cache->selectedReleaseNotes();
        }
    }
    emit availabilityChanged();
    setState(State::Ready);
    beginErasePhase();
}

void FirmwareUpdater::onDownloadFailed(QString reason) {
    if (m_state != State::Downloading) return;
    if (m_cache && m_cache->usesBundledSource()) {
        DIAG_CWARN(DE1, "Firmware", firmwareLog)
            << "bundled source validation failed:" << reason;
        failWith(QStringLiteral("The firmware file is not valid. Please report this."),
                 /*retryable*/ false);
        return;
    }
    failWith(reason, /*retryable*/ true);
}

// ---- Phase 1: Erase ----------------------------------------------------

void FirmwareUpdater::beginErasePhase() {
    m_simulatedFlash = isSimulated();
    m_activeFlashTransport = m_simulatedFlash ? m_simulatedFlashTransport
                                             : (m_device ? m_device->transport() : nullptr);
    if (!m_device || !m_activeFlashTransport) {
        failWith(QStringLiteral("No DE1 transport configured"), false);
        return;
    }
    m_eraseRequestAcked   = false;

    // Subscribe to write ACKs before the erase request goes out, so its own
    // ACK is observed (see m_eraseRequestAcked). Qt::UniqueConnection so
    // retries don't stack handlers.
    if (auto* t = flashTransport()) {
        connect(t, &DE1Transport::writeComplete,
                this, &FirmwareUpdater::onFirmwareWriteAcked,
                Qt::UniqueConnection);
        connect(t, &DE1Transport::writeAbandoned,
                this, &FirmwareUpdater::onFirmwareWriteAbandoned,
                Qt::UniqueConnection);
    }

    // Engage the MMR-write guard before writing anything: firmware chunks share
    // WRITE_TO_MMR with regular MMR writes (told apart only by the length byte),
    // so an interleaved MMR write would corrupt the flash.
    m_device->setFirmwareFlashInProgress(true);
    setProgress(0.0);
    m_waitingForSleepAck = true;
    setState(State::Erasing);
    // DE1app's firmware-mode reconnect and Decaid's firmware prelude both
    // request Sleep before erasing.
    if (m_simulatedFlash) m_activeFlashTransport->clearQueue();
    m_device->requestFirmwareSleep();
    if (m_simulatedFlash)
        m_activeFlashTransport->write(DE1::Characteristic::REQUESTED_STATE,
            QByteArray(1, static_cast<char>(DE1::State::Sleep)));
}

DE1Transport* FirmwareUpdater::flashTransport() const { return m_activeFlashTransport; }

void FirmwareUpdater::subscribeFlashNotifications() {
    if (m_simulatedFlash) flashTransport()->subscribe(DE1::Characteristic::FW_MAP_REQUEST);
    else m_device->subscribeFirmwareNotifications();
}

void FirmwareUpdater::writeFlashMap(uint8_t erase, std::array<uint8_t, 3> firstError) {
    if (m_simulatedFlash)
        flashTransport()->write(DE1::Characteristic::FW_MAP_REQUEST, buildFWMapRequest(erase, 1, firstError));
    else m_device->writeFWMapRequest(erase, 1, firstError);
}

void FirmwareUpdater::sendEraseRequest() {
    subscribeFlashNotifications();
    writeFlashMap(1);
    if (m_state != State::Erasing) return;

    // The erase-complete notification (fwToErase=0, fwToMap=1) starts the chunk
    // pump as soon as it lands, as decaid does; a captured DE1+/PCB 1.3 flash
    // reported it at +1.31 s against a 10 s wait. The timer is the fallback:
    // the A009 CCCD subscription is fragile enough that verify re-subscribes
    // (see beginVerifyPhase).
    DIAG_CDEBUG(DE1, "Firmware", firmwareLog) << "erase command sent, waiting for "
                            "erase-complete notification or"
                         << m_postEraseWaitMs << "ms, whichever is first";
    if (m_postEraseWaitMs <= 0) {
        onPostEraseWaitComplete();
    } else {
        m_postEraseWaitTimer.start(m_postEraseWaitMs);
    }
    // Safety net if even the post-erase wait fails to move us on.
    m_eraseTimeoutTimer.start(m_eraseTimeoutMs);
}

void FirmwareUpdater::onEraseTimeout() {
    if (m_state != State::Erasing) return;
    failWith(QStringLiteral("Erase did not complete. Retry, or power-cycle the DE1."),
             /*retryable*/ true);
}

// ---- Phase 2: Upload ---------------------------------------------------

void FirmwareUpdater::beginUploadPhase() {
    loadCachedPayload();
    if (m_firmwareBytes.isEmpty()) {
        failWith(QStringLiteral("Firmware file missing or unreadable"), true);
        return;
    }
    m_chunksTotal  = (m_firmwareBytes.size() + CHUNK_SIZE - 1) / CHUNK_SIZE;
    m_chunksQueued = 0;
    m_chunksAcked  = 0;
    m_uploadStartedMs = m_updateTimer.elapsed();

    // Normally already connected in beginErasePhase(); Qt::UniqueConnection
    // keeps this from stacking handlers.
    if (auto* t = flashTransport()) {
        connect(t, &DE1Transport::writeComplete,
                this, &FirmwareUpdater::onFirmwareWriteAcked,
                Qt::UniqueConnection);
    } else {
        DIAG_CWARN(DE1, "Firmware", firmwareLog) << "beginUploadPhase: no transport — "
                                  "progress/verify will stall";
    }

    setProgress(0.0);
    setState(State::Uploading);
    m_chunkPumpTimer.start(m_chunkPumpIntervalMs);
}

void FirmwareUpdater::loadCachedPayload() {
    if (!m_cache) {
        m_firmwareBytes.clear();
        return;
    }
    QFile f(m_cache->cachePath());
    if (!f.open(QIODevice::ReadOnly)) {
        m_firmwareBytes.clear();
        return;
    }
    m_firmwareBytes = f.readAll();

    // Fingerprint what we are about to write, so a submitted log states exactly
    // which bytes went to the machine. Compare against the selected Decaid
    // manifest entry.
    const QByteArray digest =
        QCryptographicHash::hash(m_firmwareBytes, QCryptographicHash::Sha256).toHex();
    auto header = DE1::Firmware::parseHeader(m_firmwareBytes);
    DIAG_CDEBUG(DE1, "Firmware", firmwareLog)
        << formatElapsed(m_updateTimer.isValid() ? m_updateTimer.elapsed() : -1)
        << "payload:" << m_firmwareBytes.size() << "bytes sha256="
        << QString::fromLatin1(digest)
        << "version=" << (header ? header->version : 0)
        << "byteCount=" << (header ? header->byteCount : 0)
        << "cpuBytes=" << (header ? header->cpuBytes : 0);
}

void FirmwareUpdater::onChunkPumpTick() {
    if (m_state != State::Uploading) {
        m_chunkPumpTimer.stop();
        return;
    }
    if (m_chunksQueued >= m_chunksTotal) {
        // All chunks are *queued*. Verify waits for the last ACK in
        // onFirmwareWriteAcked, so progress tracks the wire.
        m_chunkPumpTimer.stop();
        DIAG_CDEBUG(DE1, "Firmware", firmwareLog) << "upload queued to BLE ("
                             << m_chunksTotal << "chunks), waiting for ACKs";
        return;
    }
    const qsizetype byteOffset = m_chunksQueued * CHUNK_SIZE;
    QByteArray payload = m_firmwareBytes.mid(byteOffset, CHUNK_SIZE);
    if (payload.size() < CHUNK_SIZE) {
        payload.append(QByteArray(CHUNK_SIZE - payload.size(), char(0xFF)));
    }
    if (m_simulatedFlash)
        flashTransport()->write(DE1::Characteristic::WRITE_TO_MMR,
            buildChunk(static_cast<uint32_t>(byteOffset), payload));
    else
        m_device->writeFirmwareChunk(static_cast<uint32_t>(byteOffset), payload);
    m_chunksQueued++;
}

void FirmwareUpdater::onFirmwareWriteAcked(const QBluetoothUuid& uuid,
                                           const QByteArray& data) {
    if (sender() && sender() != m_activeFlashTransport) return;
    if (m_state == State::Erasing && m_waitingForSleepAck &&
        uuid == DE1::Characteristic::REQUESTED_STATE &&
        data == QByteArray(1, static_cast<char>(DE1::State::Sleep))) {
        m_waitingForSleepAck = false;
        sendEraseRequest();
        return;
    }
    if (m_state == State::Verifying && uuid == DE1::Characteristic::FW_MAP_REQUEST &&
        data == buildFWMapRequest(0, 1, {0xFF, 0xFF, 0xFF})) {
        if (!m_verifyRequestAcked) {
            m_verifyRequestAcked = true;
            // Time the DE1's response, not the shared GATT queue's backlog.
            m_verifyTimeoutTimer.start(m_verifyTimeoutMs);
        }
        return;
    }
    // The erase request's own ACK is what proves this erase cycle has begun.
    // Until it lands, an A009 notification in state Erasing cannot have been
    // caused by our request — see onFwMapResponse.
    if (m_state == State::Erasing && !m_waitingForSleepAck &&
        uuid == DE1::Characteristic::FW_MAP_REQUEST &&
        data == buildFWMapRequest(1, 1)) {
        m_eraseRequestAcked = true;
        return;
    }

    if (m_state != State::Uploading) return;
    if (uuid != DE1::Characteristic::WRITE_TO_MMR || !isChunk(data)) return;

    m_chunksAcked++;

    // Heartbeat log every 5 % of what can be a 5–10 minute upload on Android.
    const qsizetype fivePercent = qMax<qsizetype>(m_chunksTotal / 20, 1);
    if (m_chunksAcked % fivePercent == 0) {
        // qRound (not int-truncation) so the 5% boundary prints "5%" rather
        // than "4%" (1449/28992 = 4.9985...).
        DIAG_CDEBUG(DE1, "Firmware", firmwareLog)
            << formatElapsed(m_updateTimer.isValid() ? m_updateTimer.elapsed() : -1)
            << "upload progress:"
            << m_chunksAcked << "/" << m_chunksTotal
            << "(" << qRound(100.0 * m_chunksAcked / m_chunksTotal) << "%)";
    }

    const double uploadFrac = double(m_chunksAcked) / double(m_chunksTotal);
    setProgress(uploadFrac);

    if (m_chunksAcked >= m_chunksTotal) {
        DIAG_CDEBUG(DE1, "Firmware", firmwareLog)
            << formatElapsed(m_updateTimer.isValid() ? m_updateTimer.elapsed() : -1)
            << "all" << m_chunksTotal
            << "chunks ACKed, starting verify";
        // Every chunk is acknowledged, so nothing is left in flight for the verify request to
        // land behind; decaid and de1app verify at this point too. Queued, to leave the
        // write-complete handler before the next write.
        QMetaObject::invokeMethod(this, [this]() {
            if (m_state == State::Uploading) beginVerifyPhase();
        }, Qt::QueuedConnection);
    }
}

// ---- Phase 3: Verify ---------------------------------------------------

void FirmwareUpdater::onFirmwareWriteAbandoned(const QBluetoothUuid& uuid,
                                               const QByteArray& data) {
    if (sender() && sender() != m_activeFlashTransport) return;
    if (m_state == State::Erasing && m_waitingForSleepAck &&
        uuid == DE1::Characteristic::REQUESTED_STATE &&
        data == QByteArray(1, static_cast<char>(DE1::State::Sleep))) {
        failWith(QStringLiteral("Could not put DE1 to sleep before firmware update"), true);
        return;
    }
    // The fallback can start the upload while the erase write is still in flight.
    const bool erase = (m_state == State::Erasing || m_state == State::Uploading)
        && !m_waitingForSleepAck && !m_eraseRequestAcked
        && uuid == DE1::Characteristic::FW_MAP_REQUEST && data == buildFWMapRequest(1, 1);
    const bool chunk = m_state == State::Uploading
        && uuid == DE1::Characteristic::WRITE_TO_MMR && isChunk(data);
    if (erase || chunk) {
        // Normal MMR writes are blocked until failWith releases the flash guard.
        if (m_state == State::Uploading)
            flashTransport()->discardQueued({DE1::Characteristic::WRITE_TO_MMR});
        failWith(erase ? QStringLiteral("Could not send firmware erase request to DE1")
                       : QStringLiteral("Could not send firmware chunk to DE1"), true);
        return;
    }
    if (m_state == State::Verifying && uuid == DE1::Characteristic::FW_MAP_REQUEST &&
        data == buildFWMapRequest(0, 1, {0xFF, 0xFF, 0xFF})) {
        failWith(QStringLiteral("Could not send firmware verification request to DE1"), true);
    }
}

void FirmwareUpdater::beginVerifyPhase() {
    if (!m_device) return;
    m_verifyRequestAcked = false;
    m_verifyTimedOut = false;
    setState(State::Verifying);
    setProgress(1.0);

    // Match de1app: re-enable A009 notifications RIGHT before the verify
    // request (de1_comms.tcl:991). The upload burst can invalidate the CCCD
    // subscription on Android BLE; without this re-subscribe no verify response
    // arrives. (de1app leaves the erase-phase subscription disabled, line 903;
    // ours stays on for the erase-done notification.)
    subscribeFlashNotifications();
    writeFlashMap(0, {0xFF, 0xFF, 0xFF});
}

void FirmwareUpdater::onVerifyTimeout() {
    if (m_state != State::Verifying || !m_verifyRequestAcked) return;
    m_verifyTimedOut = true;
    failWith(QStringLiteral("No response from DE1 during verify"), true);
}

// ---- fwMapResponse router ----------------------------------------------

void FirmwareUpdater::onFwMapResponse(uint16_t windowIncrement, uint8_t fwToErase,
                                     uint8_t fwToMap, QByteArray firstError) {
    DIAG_CDEBUG(DE1, "Firmware", firmwareLog)
        << "fwMapResponse received: windowIncrement=" << windowIncrement
        << "erase=" << fwToErase
        << "map=" << fwToMap << "firstError=" << firstError.toHex(' ');

    if (m_state == State::Erasing) {
        if (fwToErase == 1) {
            // "Still erasing." Older firmware emits this before the
            // completion notification; v1333+ skips it. Informational.
            return;
        }
        if (windowIncrement != 0 || fwToMap != 1) {
            return;  // not the erase-complete shape
        }
        if (!m_eraseRequestAcked) {
            // Not our erase's answer. A terminal VERIFY notification has the
            // identical shape, and after a verify timed out at 60 s and the user
            // taps Retry, its late response can land here; acting on it would
            // stream the upload into a bank still being erased.
            DIAG_CDEBUG(DE1, "Firmware", firmwareLog)
                << "ignoring A009 notification before the erase request "
                   "was ACKed (stale response from a previous phase): firstError="
                << firstError.toHex(' ');
            return;
        }
        // Erase complete. Deliberately does NOT test firstError: the DE1
        // echoes back what the erase request sent (0,0,0 in, 0,0,0 out —
        // captured flash, DE1+/PCB 1.3), so a constant would test our own bytes.
        DIAG_CDEBUG(DE1, "Firmware", firmwareLog)
            << formatElapsed(m_updateTimer.isValid() ? m_updateTimer.elapsed() : -1)
            << "erase-complete notification — starting chunk pump "
               "without waiting out the remaining"
            << m_postEraseWaitTimer.remainingTime() << "ms";
        m_postEraseWaitTimer.stop();
        onPostEraseWaitComplete();
        return;
    }

    const bool lateVerify = m_state == State::Failed && m_verifyTimedOut && m_verifyRequestAcked;
    if (m_state == State::Verifying || lateVerify) {
        // A notification is a verdict only when all four hold, as in decaid's
        // `_isTerminalVerificationResponse` (unified_de1.firmware.dart:142-147):
        // WindowIncrement == 0, fwToErase == 0, fwToMap == 1, FirstError != FF FF FF.
        //
        // FF FF FF is what the verify request sends and the DE1 echoes back while
        // still verifying; without the last test it reads as "Verification failed
        // at block 255.255.255". Success is FF FF FD; a failure carries a real
        // address. The verify timeout is the backstop.
        const QByteArray noErrorYet = QByteArray::fromHex("FFFFFF");
        if (windowIncrement != 0 || fwToErase != 0 || fwToMap != 1 ||
            firstError == noErrorYet) {
            DIAG_CDEBUG(DE1, "Firmware", firmwareLog)
                << "ignoring non-terminal verify notification: "
                   "windowIncrement=" << windowIncrement << "erase=" << fwToErase
                << "map=" << fwToMap << "firstError=" << firstError.toHex(' ');
            return;
        }
        m_verifyTimeoutTimer.stop();
        const QByteArray expected = QByteArray::fromHex("FFFFFD");
        if (firstError == expected) {
            if (m_simulatedFlash) {
                // A simulated reboot applies the version locally; never ask the
                // user to power-cycle physical hardware for a simulated flash.
                m_device->setSimulatedFirmwareBuild(m_availableVersion);
                completeSuccess();
                return;
            }
            if (lateVerify) {
                m_errorMessage.clear();
                m_retryAvailable = false;
                m_verifyTimedOut = false;
                m_device->setFirmwareFlashInProgress(true);
                DIAG_INFO(DE1, "Firmware") << "Late verification succeeded; power-cycle the DE1 to load the firmware";
            }
            // Not success yet: the DE1 stays on the old firmware until the
            // user power-cycles (every captured flash). Prompt now and wait for
            // a reconnect on the expected version.
            m_verifyingAmbiguous = true;
            m_flashCompleted = true;
            m_needsManualReboot = true;
            emit needsManualRebootChanged();
            DIAG_CDEBUG(DE1, "Firmware", firmwareLog)
                << formatElapsed(m_updateTimer.isValid() ? m_updateTimer.elapsed() : -1)
                << "verify OK — prompting user to power-cycle";
            setProgress(1.0);
            setState(State::AwaitingReboot);
        } else {
            m_verifyTimedOut = false;
            const QString detail = QStringLiteral(
                "Verification failed at block %1.%2.%3"
            ).arg(uint8_t(firstError[0]))
             .arg(uint8_t(firstError[1]))
             .arg(uint8_t(firstError[2]));
            failWith(detail, /*retryable*/ true);
        }
        return;
    }
}

void FirmwareUpdater::onPostEraseWaitComplete() {
    if (m_state != State::Erasing) return;
    beginUploadPhase();
}

void FirmwareUpdater::completeSuccess() {
    if (m_device) m_device->setFirmwareFlashInProgress(false);
    m_verifyDisconnectGrace.stop();
    m_verifyingAmbiguous = false;
    m_flashCompleted = false;
    if (m_needsManualReboot) {
        m_needsManualReboot = false;
        emit needsManualRebootChanged();
    }
    setProgress(1.0);
    setState(State::Succeeded);
    m_updateAvailable = false;
    m_installedVersion = m_availableVersion;
    emit availabilityChanged();
    emit installedVersionChanged();
}

void FirmwareUpdater::failWith(const QString& reason, bool retryable) {
    DIAG_CWARN(DE1, "Firmware", firmwareLog)
        << formatElapsed(m_updateTimer.isValid() ? m_updateTimer.elapsed() : -1)
        << "FAIL phase=" << stateText()
        << " chunks acked=" << m_chunksAcked
        << " queued=" << m_chunksQueued
        << " total=" << m_chunksTotal
        << " retry=" << (retryable ? "yes" : "no")
        << " reason=" << reason;
    if (m_simulatedFlash && m_activeFlashTransport) m_activeFlashTransport->clearQueue();
    if (m_device) m_device->setFirmwareFlashInProgress(false);
    m_waitingForSleepAck = false;
    m_eraseTimeoutTimer.stop();
    m_verifyTimeoutTimer.stop();
    m_postEraseWaitTimer.stop();
    m_chunkPumpTimer.stop();
    m_verifyDisconnectGrace.stop();
    m_verifyingAmbiguous = false;
    if (m_needsManualReboot) {
        m_needsManualReboot = false;
        emit needsManualRebootChanged();
    }
    m_errorMessage   = reason;
    m_retryAvailable = retryable;
    setState(State::Failed);
}
