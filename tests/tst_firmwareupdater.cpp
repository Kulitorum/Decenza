#include <QtTest>
#include <QSignalSpy>
#include <QSignalBlocker>

#include <algorithm>
#include <utility>
#include <QTemporaryDir>
#include <QFile>
#include <QRegularExpression>
#include <QUuid>
#include <QRemoteObjectHost>
#include <QRemoteObjectNode>
#include <QQmlEngine>
#include <QScopeGuard>

#include "controllers/firmwareupdater.h"
#include "simulator/firmwareflashsimulator.h"
#include "core/firmwareassetcache.h"
#include "core/firmwareheader.h"
#include "ble/de1device.h"
#include "ble/protocol/de1characteristics.h"
#include "ble/protocol/firmwarepackets.h"
#include "machine/models/machinemodels.h"
#include "mocks/MockTransport.h"
#include "remote/updateservicesource.h"
#include "remote/importservicesource.h"
#include "remote/updateservice_qml.h"
#include "core/updatechecker.h"
#include "core/settings.h"

namespace {

void packU32LE(QByteArray& buf, int off, uint32_t v) {
    buf[off + 0] = char(v       & 0xFF);
    buf[off + 1] = char((v >> 8) & 0xFF);
    buf[off + 2] = char((v >> 16)& 0xFF);
    buf[off + 3] = char((v >> 24)& 0xFF);
}

QByteArray makeFirmwareBlob(uint32_t version, qsizetype payloadSize = 256) {
    QByteArray blob(DE1::Firmware::HEADER_SIZE + payloadSize, char(0));
    packU32LE(blob, 0,  0x11223344);                            // CheckSum
    packU32LE(blob, 4,  DE1::Firmware::BOARD_MARKER);
    packU32LE(blob, 8,  version);
    packU32LE(blob, 12, static_cast<uint32_t>(payloadSize));    // ByteCount
    packU32LE(blob, 16, static_cast<uint32_t>(payloadSize / 2));// CpuBytes
    // offset 20 Unused stays zero
    packU32LE(blob, 24, 0x55667788);                            // DCSum
    // The checksum words and the IV must be non-zero: validateFile() rejects
    // an all-zero one, because no published image leaves them empty and that
    // is what distinguishes a real header from a spliced or synthetic one.
    for (int i = 0; i < 32; ++i) {
        blob[28 + i] = static_cast<char>(i + 1);                // IV
    }
    packU32LE(blob, 60, 0x99AABBCC);                            // HeaderCheckSum
    return blob;
}

void writeCachedBlob(const FirmwareUpdater*, DE1::Firmware::FirmwareAssetCache* cache,
                     const QByteArray& blob) {
    QFile f(cache->cachePath());
    QVERIFY2(f.open(QIODevice::WriteOnly), "can't write synthetic firmware cache file");
    f.write(blob);
    f.close();
}

// Drive the test through the upload phase by waiting for all chunks to be
// queued into MockTransport, then simulating BLE ACKs for each. Returns
// after the state has advanced to Verifying (or whatever follows, depending
// on timings in the specific test).
// A firmware chunk on the wire: 20 bytes on WRITE_TO_MMR whose length byte
// is 16. Same discriminator FirmwareUpdater::onFirmwareWriteAcked uses to
// tell chunks from the MMR writes that share the characteristic.
bool isFirmwareChunkWrite(const QPair<QBluetoothUuid, QByteArray>& w) {
    return w.first == DE1::Characteristic::WRITE_TO_MMR &&
           w.second.size() == 20 &&
           static_cast<uint8_t>(w.second[0]) == 16;
}

qsizetype firmwareChunkWriteCount(const MockTransport& transport) {
    return std::count_if(transport.writes.begin(), transport.writes.end(),
                         isFirmwareChunkWrite);
}

void simulateFullUpload(MockTransport& transport, const QByteArray& blob,
                        int ackWaitTimeoutMs = 5000) {
    const qsizetype expectedChunks = (blob.size() + 15) / 16;
    // Count the CHUNK writes, not the total. This used to wait for
    // `writes.size() >= 1 + expectedChunks` assumes exactly one non-chunk
    // write (the erase FWMapRequest) precedes them. Count the chunk packets
    // instead, so this helper stays correct if the setup traffic changes.
    QTRY_VERIFY_WITH_TIMEOUT(
        firmwareChunkWriteCount(transport) >= expectedChunks, ackWaitTimeoutMs);
    transport.ackAllWritesInOrder();
}

}  // namespace

// ACK the new Sleep prelude synchronously by default. This also exercises
// serial transports that can complete a write before write() returns.
class FirmwareTransport : public MockTransport {
public:
    bool ackSleep = true;
    void write(const QBluetoothUuid& uuid, const QByteArray& data) override {
        MockTransport::write(uuid, data);
        if (ackSleep && uuid == DE1::Characteristic::REQUESTED_STATE &&
            data == QByteArray(1, static_cast<char>(DE1::State::Sleep)))
            emit writeComplete(uuid, data);
    }
};

class tst_FirmwareUpdater : public QObject {
    Q_OBJECT

private:
    struct Fixture {
        QTemporaryDir                    tmp;
        FirmwareTransport                transport;
        DE1Device                        device;
        DE1::Firmware::FirmwareAssetCache cache;
        FirmwareUpdater                  updater;

        Fixture(bool useDeviceVersion = false) : updater(&device, &cache) {
            device.setTransport(&transport);
            transport.answerRegister(DE1::MMR::MACHINE_MODEL, MachineModels::kDe1Pro);
            cache.m_cacheRoot = tmp.path();

            // Fast timings so the test runs in milliseconds.
            updater.m_postEraseWaitMs = 0;
            updater.m_chunkPumpIntervalMs = 0;
            updater.m_eraseTimeoutMs = 5000;
            updater.m_verifyTimeoutMs = 5000;

            // Pretend machine is idle and installed firmware is older.
            updater.setPreconditionProvider([]{ return true; });
            if (!useDeviceVersion) updater.setInstalledVersionProvider([]{ return 1200u; });
        }
    };

private slots:
    void init() { QTest::failOnWarning(); }

    void checkingDoesNotInterruptDownload()
    {
        Fixture f;
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        QSignalBlocker blockCacheSignals(&f.cache);
        f.updater.startUpdate();
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Downloading);
        f.updater.checkForUpdate();
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Downloading);
        blockCacheSignals.unblock();
        emit f.cache.downloadFinished(f.cache.cachePath(), DE1::Firmware::Header{});
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
    }

    void sharedSourceProjectsCanonicalVersionAndAllowsSimulatedFlash()
    {
        Fixture f;
        NativeUpdateServiceSource source(nullptr, f.updater, nullptr, f.device, {});
        // The fixture's provider seeds the canonical updater immediately,
        // even though the transport has no connected-device version.
        QCOMPARE(source.snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("installedVersion")).toInt(), 1200);
        QSignalSpy completed(&source, &UpdateStateSimpleSource::operationCompleted);
        QSignalBlocker blockCacheSignals(&f.cache);
        source.execute(QStringLiteral("check-firmware"), QStringLiteral("checkFirmware"), {});
        QCOMPARE(f.updater.installedVersion(), 1200);
        QCOMPARE(source.snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("installedVersion")).toInt(), 1200);
        QCOMPARE(completed.size(), 1);
        QVERIFY(completed.last().at(2).toBool()); // Admission, not terminal check success.
        blockCacheSignals.unblock();
        f.updater.setPreconditionProvider([] { return false; });
        f.updater.startUpdate();
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Failed);
        QVERIFY(f.updater.retryAvailable());
        f.device.setSimulationMode(true);
        f.updater.setPreconditionProvider([] { return true; });
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        static_cast<FirmwareFlashSimulator*>(f.updater.m_simulatedFlashTransport)->m_ackMs = 0;
        f.updater.m_postEraseWaitMs = 5000;
        source.execute(QStringLiteral("retry-firmware"), QStringLiteral("retryFirmware"), {});
        QCOMPARE(completed.size(), 2);
        QVERIFY(completed.last().at(2).toBool());
        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(), FirmwareUpdater::State::Succeeded, 5000);
        QCOMPARE(source.snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("state")).toInt(), int(FirmwareUpdater::State::Succeeded));
        const auto writes = f.transport.writes;
        source.refresh();
        source.refresh();
        QCOMPARE(f.transport.writes, writes); // State reconciliation never replays a flash.
    }

    void sharedSourceReportsImmediateFlashRefusal()
    {
        Fixture f;
        NativeUpdateServiceSource source(nullptr, f.updater, nullptr, f.device, {});
        DE1::Firmware::FirmwareAssetCache::CheckResult available;
        available.kind = DE1::Firmware::FirmwareAssetCache::CheckResult::Newer;
        available.remoteVersion = 1352;
        emit f.cache.checkFinished(available);
        f.updater.setPreconditionProvider([] { return false; });
        QSignalSpy completed(&source, &UpdateStateSimpleSource::operationCompleted);
        source.execute(QStringLiteral("start-firmware"), QStringLiteral("startFirmware"), {});
        QCOMPARE(completed.size(), 1);
        QVERIFY(!completed.first().at(2).toBool());
        QCOMPARE(completed.first().at(4).toString(), QStringLiteral("Finish current operation first"));
        QCOMPARE(source.snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("errorMessage")).toString(), f.updater.errorMessage());
        QVERIFY(f.transport.writes.isEmpty());
    }

    void sharedSourceRefusesLocalApkOnNonAndroid()
    {
#ifdef Q_OS_ANDROID
        QSKIP("Real Android installation remains a separate platform gate.");
#else
        Fixture f;
        Settings settings;
        QNetworkAccessManager network;
        UpdateChecker app(&network, &settings);
        NativeImportServiceSource imports(nullptr, nullptr);
        NativeUpdateServiceSource source(&app, f.updater, settings.app(), f.device, {});
        source.setImportService(&imports);
        source.setInstallAllowed([] { return true; });
        QVERIFY(source.ready());
        QVERIFY(!source.snapshot().value(QStringLiteral("app")).toMap()
            .value(QStringLiteral("canInstallLocalApk")).toBool());
        QSignalSpy completed(&source, &UpdateStateSimpleSource::operationCompleted);
        QSignalSpy dispatch(&app, &UpdateChecker::aboutToDispatchInstall);
        source.execute(QStringLiteral("local-apk"), QStringLiteral("installLocalApk"),
            {{QStringLiteral("transferId"), QUuid::createUuid().toString(QUuid::WithoutBraces)}});
        QCOMPARE(completed.size(), 1);
        QVERIFY(!completed.first().at(2).toBool());
        QCOMPARE(completed.first().at(4).toString(), QStringLiteral("unsupportedPlatform"));
        QCOMPARE(dispatch.size(), 0);
        QVERIFY(!app.isInstalling());
#endif
    }

    void sharedFirmwareProgressAndFailureSurviveClientReconnect()
    {
        Fixture f;
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352, 4096));
        f.updater.m_chunkPumpIntervalMs = 10;
        Settings settings;
        QNetworkAccessManager network;
        UpdateChecker app(&network, &settings);
        NativeUpdateServiceSource source(&app, f.updater, settings.app(), f.device, {});
        DE1::Firmware::FirmwareAssetCache::CheckResult available;
        available.kind = DE1::Firmware::FirmwareAssetCache::CheckResult::Newer;
        available.remoteVersion = 1352;
        emit f.cache.checkFinished(available);
        QRemoteObjectHost host;
        QVERIFY(host.setHostUrl(QUrl(QStringLiteral("tcp://127.0.0.1:0"))));
        QVERIFY(host.enableRemoting<UpdateStateSourceAPI>(&source));
        QRemoteObjectNode node;
        QVERIFY(node.connectToNode(host.hostUrl()));
        RemoteService::setPublishedNode(&node);
        const auto clearNode = qScopeGuard([] { RemoteService::setPublishedNode(nullptr); });
        QQmlEngine engine;
        std::unique_ptr<UpdateService> service(UpdateServiceForeign::create(&engine, &engine));
        QTRY_VERIFY(service->ready());
        QSignalSpy completed(service.get(), &UpdateService::operationCompleted);
        const QString request = service->execute(QStringLiteral("startFirmware"));
        QTRY_COMPARE(completed.size(), 1);
        QCOMPARE(completed.first().at(0).toString(), request);
        QVERIFY(completed.first().at(2).toBool()); // Only command admission is acknowledged.
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        QTRY_COMPARE(service->snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("state")).toInt(), int(FirmwareUpdater::State::Uploading));
        QCOMPARE(service->snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("progress")).toDouble(), 0.0);
        QCOMPARE(service->snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("estimatedUploadSecondsRemaining")).toInt(), -1);
        QTRY_VERIFY(firmwareChunkWriteCount(f.transport) > 0);
        f.updater.m_uploadStartedMs = f.updater.m_updateTimer.elapsed() - 60000;
        for (const auto& write : std::as_const(f.transport.writes)) {
            if (!isFirmwareChunkWrite(write)) continue;
            emit f.transport.writeComplete(write.first, write.second);
            break;
        }
        QTRY_VERIFY(service->snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("estimatedUploadSecondsRemaining")).toInt() > 0);
        QTRY_VERIFY(service->snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("progress")).toDouble() > 0.0);
        service->setNode(nullptr);
        QVERIFY(!service->ready());
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Uploading); // Client departure is navigation only.
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Uploading.*reason=\s*DE1 disconnected)"));
        f.transport.setConnectedSim(false);
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Failed);
        const auto writes = f.transport.writes;
        service->setNode(&node);
        QTRY_VERIFY(service->ready());
        QTRY_COMPARE(service->snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("state")).toInt(), int(FirmwareUpdater::State::Failed));
        QCOMPARE(service->snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("errorMessage")).toString(), f.updater.errorMessage());
        QVERIFY(service->snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("retryAvailable")).toBool());
        QCOMPARE(f.transport.writes, writes);
        QCOMPARE(completed.size(), 1); // Reconnect refreshed state without replaying start.
        QCOMPARE(service->snapshot().value(QStringLiteral("firmware")).toMap()
            .value(QStringLiteral("estimatedUploadSecondsRemaining")).toInt(), -1);
    }

    void uploadEstimateUsesAcknowledgementsAndExcludesEraseTime()
    {
        Fixture f;
        const QByteArray blob = makeFirmwareBlob(1352);
        writeCachedBlob(&f.updater, &f.cache, blob);
        QCOMPARE(f.updater.estimatedUploadSecondsRemaining(), -1);
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        const qsizetype chunks = blob.size() / 16;
        QTRY_COMPARE(firmwareChunkWriteCount(f.transport), chunks);
        QCOMPARE(f.updater.progress(), 0.0);
        // All packets queued without ACKs must still leave the estimate unknown.
        QCOMPARE(f.updater.estimatedUploadSecondsRemaining(), -1);

        // Shift only the upload origin, without waiting or including erase.
        // Half the image ACKed in one minute means about one minute remains.
        f.updater.m_uploadStartedMs = f.updater.m_updateTimer.elapsed() - 60000;
        qsizetype acked = 0;
        for (const auto& write : std::as_const(f.transport.writes)) {
            if (!isFirmwareChunkWrite(write)) continue;
            emit f.transport.writeComplete(write.first, write.second);
            if (++acked == chunks / 2) break;
        }
        const int remaining = f.updater.estimatedUploadSecondsRemaining();
        QVERIFY(remaining >= 60 && remaining <= 61);
        QCOMPARE(f.updater.progress(), 0.5);

        qsizetype seen = 0;
        for (const auto& write : std::as_const(f.transport.writes)) {
            if (!isFirmwareChunkWrite(write) || ++seen <= acked) continue;
            emit f.transport.writeComplete(write.first, write.second);
        }
        QCOMPARE(f.updater.estimatedUploadSecondsRemaining(), 0);
        QCOMPARE(f.updater.progress(), 1.0);
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Verifying);
        QCOMPARE(f.updater.estimatedUploadSecondsRemaining(), -1);

        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Verifying.*reason=\s*Verification failed at block)"));
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
                                      QByteArray::fromHex("00000001123456"));
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Failed);
        f.updater.retry();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        QCOMPARE(f.updater.estimatedUploadSecondsRemaining(), -1);
        QCOMPARE(f.updater.progress(), 0.0);
        QVERIFY(f.updater.m_uploadStartedMs >= 0);
    }

    // ===== §4b: error paths =====

    void preparationDoesNotAdvanceUploadProgress()
    {
        Fixture f;
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        f.updater.m_postEraseWaitMs = 5000;
        QSignalBlocker blocked(&f.cache);
        f.updater.startUpdate();
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Downloading);
        blocked.unblock();
        emit f.cache.downloadProgress(100, 100);
        QCOMPARE(f.updater.progress(), 0.0);
        emit f.cache.downloadFinished(f.cache.cachePath(), DE1::Firmware::Header{});
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);
        QCOMPARE(f.updater.progress(), 0.0);
    }

    void verifyTimeoutStartsAtRequestAckAndLateSuccessRecovers()
    {
        Fixture f;
        const QByteArray blob = makeFirmwareBlob(1352);
        writeCachedBlob(&f.updater, &f.cache, blob);
        f.updater.m_verifyTimeoutMs = 50;
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        simulateFullUpload(f.transport, blob);
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Verifying);
        // Model a shared-queue backlog longer than the response budget.
        QTest::qWait(100);
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Verifying);
        QVERIFY(!f.updater.m_verifyTimeoutTimer.isActive());

        // An erase ACK on the same characteristic is not the verify request.
        emit f.transport.writeComplete(DE1::Characteristic::FW_MAP_REQUEST,
                                        DE1::Firmware::buildFWMapRequest(1, 1));
        QVERIFY(!f.updater.m_verifyTimeoutTimer.isActive());
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Verifying.*reason=\s*No response from DE1 during verify)"));
        emit f.transport.writeComplete(DE1::Characteristic::FW_MAP_REQUEST,
            DE1::Firmware::buildFWMapRequest(0, 1, {0xFF, 0xFF, 0xFF}));
        QVERIFY(f.updater.m_verifyTimeoutTimer.isActive());
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Failed);

        // A late echo is still not a verdict; a real success corrects the UI.
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
                                      QByteArray::fromHex("00000001FFFFFF"));
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Failed);
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
                                      QByteArray::fromHex("00000001FFFFFD"));
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::AwaitingReboot);
        QVERIFY(f.updater.needsManualReboot());
        QVERIFY(f.updater.errorMessage().isEmpty());
        QVERIFY(!f.updater.retryAvailable());
        QVERIFY(f.device.firmwareFlashInProgress());
    }

    void lateVerifyCannotCompleteRetriedUpload()
    {
        Fixture f;
        const QByteArray blob = makeFirmwareBlob(1352);
        writeCachedBlob(&f.updater, &f.cache, blob);
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        simulateFullUpload(f.transport, blob);
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Verifying);
        emit f.transport.writeComplete(DE1::Characteristic::FW_MAP_REQUEST,
            DE1::Firmware::buildFWMapRequest(0, 1, {0xFF, 0xFF, 0xFF}));
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Verifying.*reason=\s*No response from DE1 during verify)"));
        f.updater.onVerifyTimeout();
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Failed);
        f.updater.retry();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
                                      QByteArray::fromHex("00000001FFFFFD"));
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        QVERIFY(!f.updater.needsManualReboot());
    }

    void abandonedVerifyRequestFailsWithoutWaitingForAnAck()
    {
        Fixture f;
        const QByteArray blob = makeFirmwareBlob(1352);
        writeCachedBlob(&f.updater, &f.cache, blob);
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        simulateFullUpload(f.transport, blob);
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Verifying);
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Verifying.*reason=\s*verifyWriteFailed)"));
        emit f.transport.writeAbandoned(DE1::Characteristic::FW_MAP_REQUEST,
            DE1::Firmware::buildFWMapRequest(0, 1, {0xFF, 0xFF, 0xFF}));
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Failed);
        QCOMPARE(f.updater.errorMessage(), QStringLiteral("verifyWriteFailed"));
        QVERIFY(f.updater.retryAvailable());
        QVERIFY(!f.updater.m_verifyTimeoutTimer.isActive());
    }

    void eraseTimeout_failsRetryable() {
        Fixture f;
        // failWith() logs a qCWarning; that's the behaviour under test here.
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Erasing.*reason=\s*Erase did not complete)"));
        // Erase-timeout path requires that the post-erase wait does NOT fire
        // first — otherwise state transitions Erasing → Uploading and the
        // timeout's early-return guard (state != Erasing) means no Failed.
        // Set wait >> timeout so the timeout is the first thing to fire.
        f.updater.m_eraseTimeoutMs = 50;
        f.updater.m_postEraseWaitMs = 5000;
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);
        // Deliberately never send the erase-done notification.
        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(), FirmwareUpdater::State::Failed, 2000);
        QVERIFY(f.updater.retryAvailable());
        QVERIFY(f.updater.errorMessage().contains("Erase"));
    }

    void erasePhase_waitsForSleepAckBeforeSendingErase() {
        Fixture f;
        f.transport.ackSleep = false;
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);
        const QByteArray sleep(1, static_cast<char>(DE1::State::Sleep));
        QCOMPARE(f.transport.writesFor(DE1::Characteristic::REQUESTED_STATE), QList<QByteArray>{sleep});
        QVERIFY(f.transport.writesFor(DE1::Characteristic::FW_MAP_REQUEST).isEmpty());
        QVERIFY(f.transport.subscribes.isEmpty());
        QVERIFY(!f.updater.m_postEraseWaitTimer.isActive());
        QVERIFY(!f.updater.m_eraseTimeoutTimer.isActive());
        QCOMPARE(firmwareChunkWriteCount(f.transport), 0);
        QVERIFY(f.device.firmwareFlashInProgress());

        // Old map traffic and unrelated state ACKs cannot start erasing.
        emit f.transport.writeComplete(DE1::Characteristic::FW_MAP_REQUEST,
            DE1::Firmware::buildFWMapRequest(1, 1));
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
            DE1::Firmware::buildFWMapRequest(0, 1, {0xFF, 0xFF, 0xFD}));
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);
        emit f.transport.writeComplete(DE1::Characteristic::REQUESTED_STATE,
            QByteArray(1, static_cast<char>(DE1::State::Idle)));
        QVERIFY(f.transport.writesFor(DE1::Characteristic::FW_MAP_REQUEST).isEmpty());
        emit f.transport.writeComplete(DE1::Characteristic::REQUESTED_STATE, sleep);
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        QCOMPARE(f.transport.writesFor(DE1::Characteristic::FW_MAP_REQUEST).size(), 1);
        QCOMPARE(f.transport.writes.first().first, DE1::Characteristic::REQUESTED_STATE);
        emit f.transport.writeComplete(DE1::Characteristic::REQUESTED_STATE, sleep);
        QCOMPARE(f.transport.writesFor(DE1::Characteristic::FW_MAP_REQUEST).size(), 1);
    }

    void sleepWriteAbandoned_stopsBeforeEraseAndCanRetry() {
        Fixture f;
        f.transport.ackSleep = false;
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);
        const QByteArray sleep(1, static_cast<char>(DE1::State::Sleep));
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Erasing.*reason=\s*sleepWriteFailed)"));
        emit f.transport.writeAbandoned(DE1::Characteristic::REQUESTED_STATE, sleep);
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Failed);
        QCOMPARE(f.updater.errorMessage(), QStringLiteral("sleepWriteFailed"));
        QVERIFY(f.updater.retryAvailable());
        QVERIFY(!f.device.firmwareFlashInProgress());
        emit f.transport.writeComplete(DE1::Characteristic::REQUESTED_STATE, sleep);
        QVERIFY(f.transport.writesFor(DE1::Characteristic::FW_MAP_REQUEST).isEmpty());
        QCOMPARE(firmwareChunkWriteCount(f.transport), 0);

        f.transport.ackSleep = true;
        f.updater.retry();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        QCOMPARE(f.transport.writesFor(DE1::Characteristic::REQUESTED_STATE).size(), 2);
        QCOMPARE(f.transport.writesFor(DE1::Characteristic::FW_MAP_REQUEST).size(), 1);
    }

    void abandonedTransferWrite_data() {
        QTest::addColumn<bool>("uploading");
        QTest::addColumn<bool>("chunk");
        QTest::newRow("erase") << false << false;
        QTest::newRow("erase-after-fallback") << true << false;
        QTest::newRow("chunk") << true << true;
    }

    void abandonedTransferWrite() {
        QFETCH(bool, uploading);
        QFETCH(bool, chunk);
        using namespace DE1::Characteristic;
        Fixture f;
        const QByteArray blob = makeFirmwareBlob(1352);
        writeCachedBlob(&f.updater, &f.cache, blob);
        f.updater.m_postEraseWaitMs = 60000;
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);
        const auto erase = DE1::Firmware::buildFWMapRequest(1, 1);
        QCOMPARE(f.transport.writesFor(FW_MAP_REQUEST), QList<QByteArray>{erase});
        if (chunk)
            emit f.transport.writeComplete(FW_MAP_REQUEST, erase);
        if (uploading) {
            f.updater.onPostEraseWaitComplete();
            QTRY_VERIFY(firmwareChunkWriteCount(f.transport) >= 2);
            f.transport.pendingQueued = {WRITE_TO_MMR, WATER_LEVELS, WRITE_TO_MMR};
        }
        // Notifications are still arriving, so a disconnect cannot rescue the transfer.
        emit f.transport.dataReceived(FW_MAP_REQUEST, QByteArray::fromHex("00000101000000"));
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*(Erasing|Uploading).*reason=\s*(erase|chunk)WriteFailed)"));
        if (chunk)
            emit f.transport.writeAbandoned(WRITE_TO_MMR, f.transport.writesFor(WRITE_TO_MMR).first());
        else
            emit f.transport.writeAbandoned(FW_MAP_REQUEST, erase);
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Failed);
        QCOMPARE(f.updater.errorMessage(), chunk ? QStringLiteral("chunkWriteFailed") : QStringLiteral("eraseWriteFailed"));
        QVERIFY(f.updater.retryAvailable());
        QVERIFY(!f.device.firmwareFlashInProgress());
        QVERIFY(!f.updater.m_chunkPumpTimer.isActive());
        QVERIFY(!f.updater.m_postEraseWaitTimer.isActive());
        if (uploading)
            QCOMPARE(f.transport.pendingQueued, QList<QBluetoothUuid>{WATER_LEVELS});

        f.transport.clearWrites();
        f.updater.retry();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);
        QCOMPARE(f.transport.writesFor(FW_MAP_REQUEST), QList<QByteArray>{erase});
        QCOMPARE(firmwareChunkWriteCount(f.transport), 0);
    }

    void eraseCompleteNotification_startsUploadBeforeFallbackTimer() {
        Fixture f;
        // The post-erase wait is a fallback, not the trigger. With it set far
        // beyond the test's patience, the only thing that can reach Uploading
        // is the erase-complete notification. A captured DE1+/PCB 1.3 flash
        // reported it at +1.31 s against a 10 s wait, so this is the normal
        // path and the timer is the exception.
        f.updater.m_postEraseWaitMs = 60000;
        f.updater.m_eraseTimeoutMs = 60000;
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);

        // The erase request's own write ACK is what marks this erase cycle as
        // started; a notification arriving before it cannot be its answer.
        emit f.transport.writeComplete(DE1::Characteristic::FW_MAP_REQUEST,
                                       QByteArray::fromHex("00000101000000"));

        // firstError here is the 0,0,0 we sent on the erase request, echoed
        // back — the transition must not depend on its value.
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
                                      QByteArray::fromHex("00000001000000"));
        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(),
                                  FirmwareUpdater::State::Uploading, 2000);
    }

    void eraseCompleteBeforeRequestAck_isIgnored() {
        Fixture f;
        // A terminal VERIFY notification is byte-identical to an
        // erase-complete one. The retry path makes that reachable: a verify
        // that timed out at 60 s leaves the DE1 still scanning, the user taps
        // Retry, and the late response lands in the new Erasing window. Acting
        // on it would stream the whole upload into a bank still being erased.
        // Without the ACK gate this test transitions to Uploading.
        f.updater.m_postEraseWaitMs = 60000;
        f.updater.m_eraseTimeoutMs = 60000;
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);

        // No writeComplete for the erase request — so this notification cannot
        // be its answer.
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
                                      QByteArray::fromHex("00000001FFFFFD"));
        QTest::qWait(100);
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);

        // Once the request is ACKed, the next notification is acted on.
        emit f.transport.writeComplete(DE1::Characteristic::FW_MAP_REQUEST,
                                       QByteArray::fromHex("00000101000000"));
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
                                      QByteArray::fromHex("00000001000000"));
        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(),
                                  FirmwareUpdater::State::Uploading, 2000);
    }

    void eraseInProgressNotification_doesNotStartUpload() {
        Fixture f;
        // fwToErase=1 is "still erasing" — v1333+ skips it, but older
        // firmware sends it first and it must not be mistaken for completion.
        f.updater.m_postEraseWaitMs = 60000;
        f.updater.m_eraseTimeoutMs = 60000;
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);

        const auto uuid = DE1::Characteristic::FW_MAP_REQUEST;
        const auto erase = DE1::Firmware::buildFWMapRequest(1, 1);
        emit f.transport.writeComplete(uuid, erase);
        emit f.transport.dataReceived(uuid, erase);
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);
        emit f.transport.dataReceived(uuid, DE1::Firmware::buildFWMapRequest(0, 1));
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
    }

    void disconnectDuringUpload_failsRetryable() {
        Fixture f;
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Uploading.*reason=\s*DE1 disconnected)"));
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352, 4096));  // more chunks
        f.updater.m_chunkPumpIntervalMs = 5;            // slow enough to catch mid-upload
        f.updater.startUpdate();
        // Fixture's postEraseWaitMs=0 races past Erasing synchronously —
        // observe Uploading directly. The erase notifications that used to
        // live here were informational (didn't trigger the transition) so
        // dropping them doesn't change behavior.
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        // Yank the BLE transport mid-upload.
        f.transport.setConnectedSim(false);
        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(), FirmwareUpdater::State::Failed, 2000);
        QVERIFY(f.updater.retryAvailable());
        QVERIFY(f.updater.errorMessage().contains("disconnected", Qt::CaseInsensitive));
    }

    void verifyFailure_reportsErrorOffsetRetryable() {
        Fixture f;
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Verifying.*reason=\s*Verification failed at block)"));
        const QByteArray blob = makeFirmwareBlob(1352);
        writeCachedBlob(&f.updater, &f.cache, blob);
        f.updater.startUpdate();
        // postEraseWaitMs=0 races past Erasing — observe Uploading directly.
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        simulateFullUpload(f.transport, blob);
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Verifying);
        // Non-success firstError: {0x12, 0x34, 0x56} (arbitrary non-success)
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
                                      QByteArray::fromHex("00000001123456"));
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Failed);
        QVERIFY(f.updater.retryAvailable());
        QVERIFY(f.updater.errorMessage().contains("Verification"));
    }

    void verifyIgnoresNonTerminalNotification_thenAcceptsVerdict() {
        Fixture f;
        const QByteArray blob = makeFirmwareBlob(1352);
        writeCachedBlob(&f.updater, &f.cache, blob);
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        simulateFullUpload(f.transport, blob);
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Verifying);

        // WindowIncrement 0x0120 — the bootloader talking mid-scan. Its
        // FirstError is a cursor, not a corrupt-block address. Treating it as
        // a verdict reports "Verification failed at block 0.72.0" on a flash
        // that is still verifying, and Retry cannot help because the next
        // attempt reports the same cursor.
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
                                      QByteArray::fromHex("01200001004800"));
        QTest::qWait(50);
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Verifying);

        // The real verdict still lands.
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
                                      QByteArray::fromHex("00000001FFFFFD"));
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::AwaitingReboot);
    }

    void preconditionRefuses_duringShot() {
        Fixture f;
        // The precondition-fail path goes through setState(Failed) in
        // startUpdate(), not failWith(), so there's no [firmware] FAIL log.
        // No ignoreMessage needed — verified by noting no warnings in the
        // original run.
        // Override: machine is pulling a shot — Update must refuse.
        f.updater.setPreconditionProvider([]{ return false; });
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        f.updater.startUpdate();

        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Failed);
        QVERIFY(f.updater.retryAvailable());
        QVERIFY(f.updater.errorMessage().contains("Finish", Qt::CaseInsensitive));
        // No Sleep prelude either: an active operation must remain untouched.
        QVERIFY(f.transport.writesFor(DE1::Characteristic::REQUESTED_STATE).isEmpty());
        // No BLE writes — refused before any firmware transaction.
        bool sawFirmwareWrite = false;
        for (const auto& w : f.transport.writes) {
            if (w.first == DE1::Characteristic::FW_MAP_REQUEST ||
                (w.first == DE1::Characteristic::WRITE_TO_MMR &&
                 w.second.size() == 20 && uint8_t(w.second[0]) == 0x10)) {
                sawFirmwareWrite = true; break;
            }
        }
        QVERIFY(!sawFirmwareWrite);
    }

    void sameVersion_stillFlashes() {
        Fixture f;
        // Installed version already equals what the file contains. This used
        // to short-circuit to Succeeded without writing anything, which made
        // the case that most needs a flash — a bank that verified but did not
        // take, so the DE1 reports the new build while running the old one —
        // unreachable. de1app has no version gate at all (every check in
        // start_firmware_update is commented out); we match it and warn in the
        // UI instead. The flash must actually start.
        f.updater.setInstalledVersionProvider([]{ return 1352u; });
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        f.updater.startUpdate();

        QTRY_VERIFY(f.updater.state() != FirmwareUpdater::State::Downloading);
        QVERIFY(f.updater.state() != FirmwareUpdater::State::Succeeded);

        bool sawEraseReq = false;
        for (const auto& w : f.transport.writes) {
            if (w.first == DE1::Characteristic::FW_MAP_REQUEST) {
                sawEraseReq = true; break;
            }
        }
        QVERIFY(sawEraseReq);
    }

    // ===== §4b+: firmware-flash MMR-write guard =====

    void firmwareGuard_engagedDuringFlash_andClearedOnSuccess() {
        Fixture f;
        auto installed = std::make_shared<uint32_t>(1200);
        f.updater.setInstalledVersionProvider([installed]{ return *installed; });
        const QByteArray blob = makeFirmwareBlob(/*version*/ 1352);
        writeCachedBlob(&f.updater, &f.cache, blob);

        QVERIFY(!f.device.firmwareFlashInProgress());
        f.updater.startUpdate();

        // The guard is engaged inside beginErasePhase, before setState(Erasing).
        // With the fixture's postEraseWaitMs=0 the state machine transitions
        // Erasing → Uploading synchronously, so we check the guard once state
        // settles in Uploading (the first state that persists long enough for
        // QTRY_COMPARE to observe).
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        QVERIFY(f.device.firmwareFlashInProgress());

        // Drive the flash to completion.
        simulateFullUpload(f.transport, blob);
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Verifying);
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
                                      QByteArray::fromHex("00000001FFFFFD"));

        // Verify-success no longer jumps straight to Succeeded; it enters
        // AwaitingReboot until the DE1 actually comes back on the new
        // firmware. Guard stays engaged through the wait.
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::AwaitingReboot);
        QVERIFY(f.device.firmwareFlashInProgress());

        // Simulate auto-reboot: DE1 disconnects, reconnects with new version.
        f.transport.setConnectedSim(false);
        *installed = 1352;
        f.transport.setConnectedSim(true);

        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(),
                                  FirmwareUpdater::State::Succeeded, 2000);

        // Guard must be cleared once we reach Succeeded — otherwise every
        // subsequent MMR write would be silently dropped.
        QVERIFY(!f.device.firmwareFlashInProgress());
    }

    void firmwareGuard_clearedOnFailure() {
        Fixture f;
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Uploading.*reason=\s*DE1 disconnected)"));
        // More chunks + slow pump so the upload is still in flight when we
        // yank the transport. A disconnect mid-upload routes through
        // failWith(), which is the path we want to cover here.
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352, 4096));
        f.updater.m_chunkPumpIntervalMs = 5;
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        QVERIFY(f.device.firmwareFlashInProgress());

        // Yank BLE → failWith fires → guard must be cleared.
        f.transport.setConnectedSim(false);
        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(),
                                  FirmwareUpdater::State::Failed, 2000);
        QVERIFY(!f.device.firmwareFlashInProgress());
    }

    void firmwareGuard_dropsMMRWrites() {
        Fixture f;
        // The guard emits a qWarning on every drop — verifying both drop paths
        // also means we expect both warnings.
        const QRegularExpression dropRe(
            R"(\[MMR\] write(?: urgent)? DROPPED \(firmware flash in progress\))");
        QTest::ignoreMessage(QtWarningMsg, dropRe);
        QTest::ignoreMessage(QtWarningMsg, dropRe);

        // Baseline: a normal writeMMR goes through to the transport.
        f.device.writeMMR(0x80000C, 42, QStringLiteral("baseline"));
        const qsizetype baselineWrites = f.transport.writes.size();
        QVERIFY(baselineWrites > 0);

        // Engage the guard directly (avoid the full flash flow here — this
        // test targets only the DE1Device write gate).
        f.device.setFirmwareFlashInProgress(true);

        // Both MMR write paths must now drop their packets. We call each with
        // a distinct address so dedup can't mask the drop via an
        // unchanged-value short-circuit. (There were three: writeMMRVerified
        // was removed with the read-after-write machinery.)
        f.device.writeMMR(0x80000D, 42, QStringLiteral("blocked"));
        f.device.writeMMRUrgent(0x80000E, 42, QStringLiteral("blocked"));

        QCOMPARE(f.transport.writes.size(), baselineWrites);

        // Once the guard clears, writes go through again.
        f.device.setFirmwareFlashInProgress(false);
        f.device.writeMMR(0x800010, 42, QStringLiteral("post-flash"));
        QVERIFY(f.transport.writes.size() > baselineWrites);
    }

    void simulatorFlashCompletesWithoutPhysicalTransportTraffic() {
        Fixture f(true); // Exercise the production device-version provider.
        f.device.setSimulationMode(true);
        QCOMPARE(f.updater.installedVersion(), 1342);
        auto* simulator = static_cast<FirmwareFlashSimulator*>(f.updater.m_simulatedFlashTransport);
        QVERIFY(simulator);
        simulator->m_ackMs = 0;
        f.updater.m_postEraseWaitMs = 5000;
        const QByteArray blob = makeFirmwareBlob(1352);
        writeCachedBlob(&f.updater, &f.cache, blob);
        f.updater.startUpdate();
        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(), FirmwareUpdater::State::Succeeded, 5000);
        QCOMPARE(simulator->receivedBytes(), blob.size());
        QCOMPARE(f.device.firmwareBuildNumber(), 1352);
        QCOMPARE(f.updater.installedVersion(), 1352);
        QVERIFY(!f.device.firmwareFlashInProgress());
        QVERIFY(!f.updater.needsManualReboot());
        QVERIFY(f.transport.writes.isEmpty());
        QVERIFY(f.transport.subscribes.isEmpty());
        // A fresh check must classify the flashed image as the same version.
        f.updater.checkForUpdate();
        QCOMPARE(f.updater.installedVersion(), 1352);
        QVERIFY(!f.updater.updateAvailable());
        QVERIFY(f.updater.isReflash());
        f.device.setSimulationMode(false);
        QCOMPARE(f.device.firmwareBuildNumber(), 0); // Original physical identity restored.
    }

    void simulatorModeCannotChangeWhileFlashing() {
        Fixture f;
        f.device.setSimulationMode(true);
        static_cast<FirmwareFlashSimulator*>(f.updater.m_simulatedFlashTransport)->m_ackMs = 0;
        f.updater.m_postEraseWaitMs = 5000;
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        f.updater.startUpdate();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Device\].*Simulation mode change blocked during firmware flash)"));
        f.device.setSimulationMode(false);
        QVERIFY(f.device.simulationMode());
        // Physical transport/map traffic must not complete the simulated erase.
        emit f.device.fwMapResponse(0, 0, 1, QByteArray::fromHex("000000"));
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Erasing);
        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(), FirmwareUpdater::State::Succeeded, 5000);
        QVERIFY(f.transport.writes.isEmpty());
    }

    void simulatorRejectsNoncontiguousFirmwareChunks() {
        FirmwareFlashSimulator simulator;
        simulator.m_ackMs = 0;
        QSignalSpy replies(&simulator, &DE1Transport::dataReceived);
        simulator.write(DE1::Characteristic::FW_MAP_REQUEST, DE1::Firmware::buildFWMapRequest(1, 1));
        QTRY_COMPARE(replies.size(), 1);
        simulator.write(DE1::Characteristic::WRITE_TO_MMR,
            DE1::Firmware::buildChunk(16, QByteArray(16, 'x')));
        simulator.write(DE1::Characteristic::FW_MAP_REQUEST,
            DE1::Firmware::buildFWMapRequest(0, 1, {0xFF,0xFF,0xFF}));
        QTRY_COMPARE(replies.size(), 2);
        const auto reply = DE1::Firmware::parseFWMapNotification(replies.last().at(1).toByteArray());
        QVERIFY(reply);
        QVERIFY(reply->firstError != DE1::Firmware::VERIFY_SUCCESS);
        QCOMPARE(simulator.receivedBytes(), 0);
    }

    // ===== §4c: retry, dismiss, verify-disconnect retroactive success =====

    void retryAfterFailure_restartsFromErase() {
        Fixture f;
        // First attempt intentionally fails with an erase timeout.
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Erasing.*reason=\s*Erase did not complete)"));
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        // Short erase timeout so the first attempt fails fast. Bump the
        // post-erase wait past the timeout so the timeout actually fires
        // before the synchronous transition to Uploading would mask it.
        f.updater.m_eraseTimeoutMs = 50;
        f.updater.m_postEraseWaitMs = 5000;
        f.updater.startUpdate();
        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(),
                                  FirmwareUpdater::State::Failed, 2000);
        QVERIFY(f.updater.retryAvailable());

        // Restore a sensible erase timeout so retry has room to succeed.
        // Leave postEraseWaitMs large so retry observably re-enters Erasing.
        f.updater.m_eraseTimeoutMs = 5000;
        f.transport.clearWrites();

        f.updater.retry();
        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(),
                                  FirmwareUpdater::State::Erasing, 2000);

        // A fresh erase packet (the same 7-byte "00000101000000") must
        // appear on the wire — retry restarts from Phase 1, not from wherever
        // the previous attempt left off.
        bool sawFreshErase = false;
        for (const auto& w : f.transport.writes) {
            if (w.first == DE1::Characteristic::FW_MAP_REQUEST &&
                w.second == QByteArray::fromHex("00000101000000")) {
                sawFreshErase = true; break;
            }
        }
        QVERIFY2(sawFreshErase, "retry did not re-issue the erase request");
    }

    void dismissAvailability_suppressesBannerForSameVersion() {
        Fixture f;
        // Drive the availability signal directly — no startUpdate, no
        // Erasing state to get in the way.
        DE1::Firmware::FirmwareAssetCache::CheckResult r;
        r.kind = DE1::Firmware::FirmwareAssetCache::CheckResult::Newer;
        r.remoteVersion = 1352;

        emit f.cache.checkFinished(r);
        QVERIFY(f.updater.updateAvailable());

        f.updater.dismissAvailability();
        QVERIFY(!f.updater.updateAvailable());

        // Same remote version again → stays dismissed.
        emit f.cache.checkFinished(r);
        QVERIFY(!f.updater.updateAvailable());
    }

    void bundledCheck_exposesReleaseNotesForQml() {
        DE1Device device;
        DE1::Firmware::FirmwareAssetCache cache;
        FirmwareUpdater updater(&device, &cache);
        updater.setInstalledVersionProvider([]{ return 1200u; });

        updater.checkForUpdate();

        QCOMPARE(updater.availableVersion(), 1358);
        QCOMPARE(updater.availableVersionLabel(), QStringLiteral("1358"));
        QCOMPARE(updater.availableChannelLabel(), QStringLiteral("Stable"));
        QVERIFY(updater.availableReleaseNotes().contains(QStringLiteral("Cold maintenance")));

        cache.setChannel(DE1::Firmware::FirmwareAssetCache::Channel::EarlyAccess);
        updater.checkForUpdate();

        QCOMPARE(updater.availableVersion(), 1359);
        QCOMPARE(updater.availableVersionLabel(), QStringLiteral("1359"));
        QCOMPARE(updater.availableChannelLabel(), QStringLiteral("Early access"));
        QVERIFY(updater.availableReleaseNotes().contains(QStringLiteral("hot water")));
    }

    void bundledCheckError_surfacesNonRetryableFileValidityFailure() {
        Fixture f;
        DE1::Firmware::FirmwareAssetCache::CheckResult r;
        r.kind = DE1::Firmware::FirmwareAssetCache::CheckResult::Error;
        r.errorDetail = QStringLiteral("Bundled firmware manifest is unreadable");

        QTest::ignoreMessage(
            QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Idle.*reason=\s*The firmware file is not valid)"));
        emit f.cache.checkFinished(r);

        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Failed);
        QCOMPARE(f.updater.errorMessage(),
                 QStringLiteral("The firmware file is not valid. Please report this."));
        QVERIFY(!f.updater.retryAvailable());
        QCOMPARE(f.updater.availableVersion(), 0u);
        QVERIFY(f.updater.availableVersionLabel().isEmpty());
        QVERIFY(f.updater.availableChannelLabel().isEmpty());
        QVERIFY(f.updater.availableReleaseNotes().isEmpty());
        QVERIFY(!f.updater.updateAvailable());
    }

    void bundledDownloadFailure_surfacesGenericNonRetryableError() {
        MockTransport transport;
        DE1Device device;
        device.setTransport(&transport);
        transport.answerRegister(DE1::MMR::MACHINE_MODEL, MachineModels::kDe1Pro);
        DE1::Firmware::FirmwareAssetCache cache;
        FirmwareUpdater updater(&device, &cache);
        updater.setPreconditionProvider([]{ return true; });
        updater.setInstalledVersionProvider([]{ return 1200u; });

        QSignalBlocker blockCacheSignals(&cache);
        updater.startUpdate();
        QCOMPARE(updater.state(), FirmwareUpdater::State::Downloading);
        blockCacheSignals.unblock();

        QTest::ignoreMessage(
            QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* bundled source validation failed:.*digest mismatch)"));
        QTest::ignoreMessage(
            QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Downloading.*reason=\s*The firmware file is not valid)"));
        emit cache.downloadFailed(QStringLiteral("Bundled firmware digest mismatch"));

        QCOMPARE(updater.state(), FirmwareUpdater::State::Failed);
        QCOMPARE(updater.errorMessage(),
                 QStringLiteral("The firmware file is not valid. Please report this."));
        QVERIFY(!updater.retryAvailable());
    }

    void olderRemoteSetsDowngradeAvailability() {
        // Mirrors de1app's "Firmware downgrade available" UX: when the
        // cached firmware is strictly older than what's on the DE1 (e.g.
        // user flipped channel early access -> stable), updateAvailable still
        // becomes true and isDowngrade is set.
        Fixture f;
        f.updater.setInstalledVersionProvider([]{ return uint32_t(1352); });
        DE1::Firmware::FirmwareAssetCache::CheckResult r;
        r.kind          = DE1::Firmware::FirmwareAssetCache::CheckResult::Older;
        r.remoteVersion = 1333;
        emit f.cache.checkFinished(r);

        QVERIFY(f.updater.updateAvailable());
        QVERIFY(f.updater.isDowngrade());
        QCOMPARE(f.updater.availableVersion(), 1333);
    }

    // The bundled builds are the DE1's, and model 128 is a Bengle.
    void bundledFirmwareIsOnlyForTheMachineItWasBuiltFor() {
        Fixture f;
        DE1::Firmware::FirmwareAssetCache::CheckResult r;
        r.kind = DE1::Firmware::FirmwareAssetCache::CheckResult::Newer;
        r.remoteVersion = 1352;
        emit f.cache.checkFinished(r);
        QVERIFY(f.updater.updateAvailable());
        const auto state = f.updater.state();
        const QRegularExpression refused(QStringLiteral("startUpdate refused"));

        QSignalSpy changed(&f.updater, &FirmwareUpdater::availabilityChanged);
        f.transport.answerRegister(DE1::MMR::MACHINE_MODEL, 128);
        QCOMPARE(changed.count(), 1);
        QVERIFY(f.updater.unsupportedMachine());
        QVERIFY(!f.updater.updateAvailable());
        QCOMPARE(f.updater.availableVersion(), 0);
        QTest::ignoreMessage(QtWarningMsg, refused);
        f.updater.startUpdate();
        QCOMPARE(f.updater.state(), state);

        // Not known yet is not a mismatch, but it is no reason to flash either.
        f.transport.setConnectedSim(false);
        QVERIFY(!f.updater.unsupportedMachine());
        f.transport.setConnectedSim(true);
        QVERIFY(!f.updater.unsupportedMachine());
        QCOMPARE(f.updater.availableVersion(), 1352);
        QVERIFY(!f.updater.updateAvailable());
        QTest::ignoreMessage(QtWarningMsg, refused);
        f.updater.startUpdate();
        QCOMPARE(f.updater.state(), state);

        f.transport.answerRegister(DE1::MMR::MACHINE_MODEL, 3);
        QVERIFY(!f.updater.unsupportedMachine());
        QVERIFY(f.updater.updateAvailable());
    }

    // A failed flash may be the reason the machine no longer says what it is.
    void aFailedUpdateCanBeRetriedWithTheModelUnread() {
        Fixture f;
        writeCachedBlob(&f.updater, &f.cache, makeFirmwareBlob(1352));
        f.updater.setPreconditionProvider([]{ return false; });
        f.updater.startUpdate();
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Failed);

        f.transport.setConnectedSim(false);
        f.transport.setConnectedSim(true);
        QCOMPARE(f.device.machineModel(), 0);
        f.updater.setPreconditionProvider([]{ return true; });
        f.updater.retry();
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
    }

    void dismissedBannerReappearsOnNewerVersion() {
        Fixture f;
        DE1::Firmware::FirmwareAssetCache::CheckResult r;
        r.kind = DE1::Firmware::FirmwareAssetCache::CheckResult::Newer;

        r.remoteVersion = 1352;
        emit f.cache.checkFinished(r);
        f.updater.dismissAvailability();
        QVERIFY(!f.updater.updateAvailable());

        // A strictly newer version clears the dismissal → banner returns.
        r.remoteVersion = 1353;
        emit f.cache.checkFinished(r);
        QVERIFY(f.updater.updateAvailable());
    }

    void verifyDisconnectRetroactive_succeedsOnVersionMatch() {
        Fixture f;
        auto installed = std::make_shared<uint32_t>(1200);
        f.updater.setInstalledVersionProvider([installed]{ return *installed; });
        const QByteArray blob = makeFirmwareBlob(1352);
        writeCachedBlob(&f.updater, &f.cache, blob);

        f.updater.startUpdate();
        // postEraseWaitMs=0 races past Erasing synchronously — observe
        // Uploading directly.
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        simulateFullUpload(f.transport, blob);
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Verifying);

        // Disconnect mid-verify — ambiguous: could be a real failure, could
        // be the DE1's post-flash reboot.
        f.transport.setConnectedSim(false);
        // State should NOT flip to Failed immediately; it waits in the
        // grace window.
        QCOMPARE(f.updater.state(), FirmwareUpdater::State::Verifying);

        // Post-reboot: DE1 comes back reporting the new firmware version.
        *installed = 1352;
        f.transport.setConnectedSim(true);

        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(),
                                  FirmwareUpdater::State::Succeeded, 2000);
    }

    void verifyDisconnectGraceTimeout_failsRetryable() {
        Fixture f;
        QTest::ignoreMessage(QtWarningMsg,
            QRegularExpression(R"(\[DE1\]\[Firmware\].* FAIL phase=\s*Verifying.*reason=\s*DE1 did not reconnect)"));
        f.updater.m_verifyDisconnectGraceMs = 50;   // short grace for test
        const QByteArray blob = makeFirmwareBlob(1352);
        writeCachedBlob(&f.updater, &f.cache, blob);
        f.updater.startUpdate();
        // postEraseWaitMs=0 races past Erasing — observe Uploading directly.
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Uploading);
        simulateFullUpload(f.transport, blob);
        QTRY_COMPARE(f.updater.state(), FirmwareUpdater::State::Verifying);

        f.transport.setConnectedSim(false);
        // Never reconnects; grace timer fires → Failed (retryable).
        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(),
                                  FirmwareUpdater::State::Failed, 2000);
        QVERIFY(f.updater.retryAvailable());
    }

    // ===== §4a: happy path =====

    void happyPath_endToEnd() {
        Fixture f;
        auto installed = std::make_shared<uint32_t>(1200);
        f.updater.setInstalledVersionProvider([installed]{ return *installed; });
        const QByteArray blob = makeFirmwareBlob(/*version*/ 1352);
        writeCachedBlob(&f.updater, &f.cache, blob);

        QSignalSpy stateSpy(&f.updater, &FirmwareUpdater::stateChanged);

        // Kick off the update.
        f.updater.startUpdate();

        // Downloading should finish synchronously (cache short-circuits when
        // the file already exists and validates), and with postEraseWaitMs=0
        // the state machine transitions Downloading → Ready → Erasing →
        // Uploading synchronously inside the startUpdate() call chain. So we
        // observe Uploading directly — the intermediate Erasing packet is
        // verified below by inspecting the wire log, not by catching state.
        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(), FirmwareUpdater::State::Uploading, 2000);

        // Verify the erase packet landed on A009.
        bool sawEraseReq = false;
        for (const auto& w : f.transport.writes) {
            if (w.first == DE1::Characteristic::FW_MAP_REQUEST &&
                w.second == QByteArray::fromHex("00000101000000")) {
                sawEraseReq = true; break;
            }
        }
        QVERIFY2(sawEraseReq, "erase FWMapRequest was not written to A009");

        // Verify the firmware notifications characteristic was subscribed.
        QVERIFY(f.transport.subscribes.contains(DE1::Characteristic::FW_MAP_REQUEST));

        // Wait for all chunks to land in MockTransport (the pump queues them
        // synchronously with a 0 ms interval). Count chunk writes rather than
        // total writes — the erase FWMapRequest is a non-chunk write. See
        // firmwareChunkWriteCount().
        const qsizetype expectedChunksQueued = (blob.size() + 15) / 16;
        QTRY_VERIFY_WITH_TIMEOUT(
            firmwareChunkWriteCount(f.transport) >= expectedChunksQueued, 5000);

        // Now simulate BLE ACKing each write. The updater counts
        // WRITE_TO_MMR ACKs with length==16; the last chunk's ACK queues
        // beginVerifyPhase().
        f.transport.ackAllWritesInOrder();

        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(), FirmwareUpdater::State::Verifying, 5000);

        // Confirm the exact number of 16-byte chunks went out on A006.
        qsizetype chunkCount = 0;
        bool       sawVerifyReq = false;
        for (const auto& w : f.transport.writes) {
            if (w.first == DE1::Characteristic::WRITE_TO_MMR &&
                w.second.size() == 20 && uint8_t(w.second[0]) == 0x10) {
                chunkCount++;
            }
            if (w.first == DE1::Characteristic::FW_MAP_REQUEST &&
                w.second == QByteArray::fromHex("00000001FFFFFF")) {
                sawVerifyReq = true;
            }
        }
        // de1app streams the ENTIRE file starting at offset 0 (header + payload):
        // the DE1 itself parses the 64-byte header during flash. A 320-byte
        // synthetic blob therefore produces 20 chunks, not 16.
        const qsizetype expectedChunks = (blob.size() + 15) / 16;
        QCOMPARE(chunkCount, expectedChunks);
        QVERIFY2(sawVerifyReq, "verify FWMapRequest was not written to A009");

        // Simulate Phase 3 success notification. State should transition to
        // AwaitingReboot first; Succeeded only lands once the DE1 actually
        // reconnects reporting the new firmware version.
        emit f.transport.dataReceived(DE1::Characteristic::FW_MAP_REQUEST,
                                      QByteArray::fromHex("00000001FFFFFD"));

        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(),
                                  FirmwareUpdater::State::AwaitingReboot, 2000);

        // Simulate auto-reboot: disconnect → reconnect with new version.
        f.transport.setConnectedSim(false);
        *installed = 1352;
        f.transport.setConnectedSim(true);

        QTRY_COMPARE_WITH_TIMEOUT(f.updater.state(), FirmwareUpdater::State::Succeeded, 2000);
        QCOMPARE(f.updater.progress(), 1.0);
        QVERIFY(!f.updater.updateAvailable());

        // stateSpy fired at least once per transition; sanity check the count.
        QVERIFY2(stateSpy.count() >= 4,
                 qPrintable(QStringLiteral("only %1 state transitions").arg(stateSpy.count())));
    }
};

QTEST_GUILESS_MAIN(tst_FirmwareUpdater)
#include "tst_firmwareupdater.moc"
