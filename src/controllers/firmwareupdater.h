#pragma once

#include <array>

#include <QBluetoothUuid>
#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include "core/firmwareassetcache.h"
#include "core/firmwareheader.h"

#include <QtQmlIntegration/qqmlintegration.h>
class DE1Device;
class DE1Transport;

// State machine (see docs/plans/2026-04-20-firmware-update-design.md §5):
//   Idle → Checking (checkForUpdate) → Idle (with updateAvailable=true/false)
//   Idle/Ready → Downloading (startUpdate; skipped if cache already valid)
//   Ready → Erasing → Uploading → Verifying → Succeeded
//   any → Failed on disconnect / timeout / verify error

class FirmwareUpdater : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("FirmwareUpdater is created in C++ and reached via MainController")
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString stateText READ stateText NOTIFY stateChanged)
    Q_PROPERTY(bool updateAvailable READ updateAvailable NOTIFY availabilityChanged)
    Q_PROPERTY(bool isDowngrade READ isDowngrade NOTIFY availabilityChanged)
    Q_PROPERTY(bool isReflash READ isReflash NOTIFY availabilityChanged)
    Q_PROPERTY(bool canInstall READ canInstall NOTIFY availabilityChanged)
    Q_PROPERTY(bool unsupportedMachine READ unsupportedMachine NOTIFY availabilityChanged)
    // Under the simulator only the flash itself is blocked.
    Q_PROPERTY(bool isSimulated READ isSimulated NOTIFY isSimulatedChanged)
    // Root QML suppresses the sleep countdown and screensaver while true,
    // for the ~15-minute flash.
    Q_PROPERTY(bool isFlashing READ isFlashing NOTIFY stateChanged)
    Q_PROPERTY(int availableVersion READ availableVersion NOTIFY availabilityChanged)
    Q_PROPERTY(QString availableVersionLabel READ availableVersionLabel NOTIFY availabilityChanged)
    Q_PROPERTY(QString availableChannelLabel READ availableChannelLabel NOTIFY availabilityChanged)
    Q_PROPERTY(QString availableReleaseNotes READ availableReleaseNotes NOTIFY availabilityChanged)
    Q_PROPERTY(int installedVersion READ installedVersion NOTIFY installedVersionChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY stateChanged)
    Q_PROPERTY(bool retryAvailable READ retryAvailable NOTIFY stateChanged)
    // Set on entering AwaitingReboot, cleared on Succeeded/Failed; the UI
    // then asks the user to power-cycle the DE1.
    Q_PROPERTY(bool needsManualReboot READ needsManualReboot NOTIFY needsManualRebootChanged)

public:
    enum class State {
        Idle,
        Checking,
        Downloading,
        Ready,
        Erasing,
        Uploading,
        Verifying,
        Succeeded,
        Failed,
        // Verified, but the DE1 still runs the old firmware: it never
        // auto-reboots (seen on every instrumented flash), so stay here until
        // it reconnects reporting the expected version. Appended last
        // (PR Kulitorum/Decenza#822) so existing numeric values stay stable.
        AwaitingReboot
    };
    Q_ENUM(State)

    explicit FirmwareUpdater(DE1Device* device,
                             DE1::Firmware::FirmwareAssetCache* cache,
                             QObject* parent = nullptr);
    ~FirmwareUpdater() override;

    // Dependency injection / test hooks --------------------------------

    // Installed version (typically MMR 0x800010); defaults to the device's
    // build, including in simulation. Also re-read to race-guard before erase.
    void setInstalledVersionProvider(std::function<uint32_t()> fn);

    // Unset allows. Typical wiring allows only Sleep/Idle/Heating/Ready.
    void setPreconditionProvider(std::function<bool()> fn);

    // Read-only state -----------------------------------------------

    State state() const { return m_state; }
    QString stateText() const;
    // The connected machine has reported its model, and the bundled firmware is
    // for it.
    bool canInstall() const;
    // The connected machine has reported a model the bundled firmware is not for.
    // Nothing about the bundled build is offered or shown while true.
    bool unsupportedMachine() const;
    bool updateAvailable() const { return m_updateAvailable && canInstall(); }
    // Mirrors de1app's "Firmware downgrade available": flashable, but labelled.
    bool isDowngrade() const { return m_isDowngrade && !unsupportedMachine(); }
    // Still flashable: de1app has no version gate (every check in
    // start_firmware_update is commented out), and a re-flash is the only way
    // to recover a bank that verified but did not take.
    bool isReflash() const { return m_isReflash && !unsupportedMachine(); }
    bool isSimulated() const;
    bool isFlashing() const {
        return m_state == State::Erasing ||
               m_state == State::Uploading ||
               m_state == State::Verifying ||
               m_state == State::AwaitingReboot;
    }
    bool needsManualReboot() const { return m_needsManualReboot; }
    int availableVersion() const { return unsupportedMachine() ? 0 : static_cast<int>(m_availableVersion); }
    QString availableVersionLabel() const { return m_availableVersionLabel; }
    QString availableChannelLabel() const { return m_availableChannelLabel; }
    QString availableReleaseNotes() const { return m_availableReleaseNotes; }
    int installedVersion() const;  // logs [firmware] getter call so we can verify QML reads it
    // Acknowledged packets, 0..1; preparation and verify are not a share of it.
    double progress() const { return m_progress; }
    // -1 until ACKs establish a rate, and outside Uploading.
    int estimatedUploadSecondsRemaining() const;
    QString errorMessage() const { return m_errorMessage; }
    // Stays available when a reconnect leaves the model unread: a failed flash
    // may be why.
    bool retryAvailable() const { return m_retryAvailable && !unsupportedMachine(); }

    // User-invocable actions ----------------------------------------

    Q_INVOKABLE void checkForUpdate();
    Q_INVOKABLE void startUpdate();
    Q_INVOKABLE void retry();
    Q_INVOKABLE void dismissAvailability();

    // Before a programmatic re-check (e.g. channel toggle), so a stale
    // failure doesn't show under the toggle.
    void dismissLingeringFailure();

signals:
    void stateChanged();
    void availabilityChanged();
    void progressChanged();
    void installedVersionChanged();
    void isSimulatedChanged();
    void needsManualRebootChanged();

private slots:
    void onCheckFinished(DE1::Firmware::FirmwareAssetCache::CheckResult result);
    void onDownloadFinished(QString path, DE1::Firmware::Header header);
    void onDownloadFailed(QString reason);
    void onFwMapResponse(uint16_t windowIncrement, uint8_t fwToErase,
                         uint8_t fwToMap, QByteArray firstError);
    void onDeviceConnectionChanged();
    void onDeviceFirmwareVersionChanged();
    void onPostEraseWaitComplete();
    void onChunkPumpTick();
    void onFirmwareWriteAcked(const QBluetoothUuid& uuid, const QByteArray& data);
    void onFirmwareWriteAbandoned(const QBluetoothUuid& uuid, const QByteArray& data);
    void onEraseTimeout();
    void onVerifyTimeout();
    void onVerifyDisconnectGrace();

private:
    void setState(State newState);
    void setProgress(double p);
    void failWith(const QString& reason, bool retryable);
    void beginUpdate();
    void beginErasePhase();
    void sendEraseRequest();
    DE1Transport* flashTransport() const;
    void writeFlashMap(uint8_t erase, std::array<uint8_t, 3> firstError = {0, 0, 0});
    void subscribeFlashNotifications();
    void beginUploadPhase();
    void beginVerifyPhase();
    void completeSuccess();
    void loadCachedPayload();

    DE1Transport* m_simulatedFlashTransport = nullptr;
    DE1Transport* m_activeFlashTransport = nullptr;
    bool m_simulatedFlash = false;
    DE1Device* m_device = nullptr;
    DE1::Firmware::FirmwareAssetCache* m_cache = nullptr;
    // Read once: the getters that need it run on every acknowledged packet.
    const QString m_bundledFamily;

    State       m_state            = State::Idle;
    bool        m_updateAvailable  = false;
    bool        m_isDowngrade      = false;
    bool        m_isReflash        = false;
    // Set when the erase FWMapRequest's own write ACK arrives. Until then an
    // A009 notification in state Erasing cannot be this cycle's erase-complete
    // — a terminal verify notification is byte-identical, and the retry path
    // can deliver one late.
    bool        m_eraseRequestAcked = false;
    bool        m_waitingForSleepAck = false;
    bool        m_verifyRequestAcked = false;
    bool        m_verifyTimedOut = false;
    uint32_t    m_availableVersion = 0;
    QString     m_availableVersionLabel;
    QString     m_availableChannelLabel;
    QString     m_availableReleaseNotes;
    uint32_t    m_installedVersion = 0;
    double      m_progress         = 0.0;
    QString     m_errorMessage;
    bool        m_retryAvailable   = false;

    // Loaded once at upload start rather than re-reading ~453 KB per chunk.
    //
    // Two counters, because queued and acked diverge on Android: 28k chunks
    // queue in seconds but BLE drains them at ~15 ms/ACK. Progress and the
    // verify trigger use m_chunksAcked so verify doesn't race ahead of the wire.
    QByteArray  m_firmwareBytes;
    qsizetype   m_chunksTotal      = 0;
    qsizetype   m_chunksQueued     = 0;   // handed to BleTransport
    qsizetype   m_chunksAcked      = 0;   // confirmed by DE1 via writeComplete

    // Pinned by the banner's "x"; a different remote version clears it.
    uint32_t    m_dismissedVersion = 0;

    // A disconnect during Verifying or AwaitingReboot waits for a reconnect
    // reporting the flashed version: the primary success path, since the DE1
    // doesn't auto-reboot.
    bool        m_verifyingAmbiguous    = false;
    QTimer      m_verifyDisconnectGrace;
    // Generous, to cover the user walking to the machine to power-cycle it.
    // DE1 boot + BLE rediscovery is typically 30–60 s; 180 s leaves room for
    // slow reconnects on Android.
    int         m_verifyDisconnectGraceMs = 180000;

    // True between verify success and Succeeded. Persists through a spurious
    // Failed so a DE1 that returns on the new firmware after the grace window
    // can still flip to Succeeded in onDeviceFirmwareVersionChanged.
    bool        m_flashCompleted       = false;

    bool        m_needsManualReboot    = false;

    QTimer      m_postEraseWaitTimer;
    QTimer      m_chunkPumpTimer;
    QTimer      m_eraseTimeoutTimer;
    QTimer      m_verifyTimeoutTimer;

    // Since "Update now"; drives the "[+MM:SS.ms]" log prefix.
    QElapsedTimer m_updateTimer;
    qint64 m_uploadStartedMs = 0;  // relative to m_updateTimer; excludes erase

    // Tests shorten these as a friend.
    int         m_postEraseWaitMs      = 0;       // set in ctor; see DEFAULT_POST_ERASE_WAIT_MS
    int         m_chunkPumpIntervalMs  = 1;
    int         m_eraseTimeoutMs       = 30000;
    int         m_verifyTimeoutMs      = 60000;

    std::function<uint32_t()> m_installedVersionProvider;
    std::function<bool()>     m_preconditionProvider;

    friend class tst_FirmwareUpdater;
};
