#include "core/diagnosticlogging.h"
#include "machinestatussnapshot.h"
#include "widgetsharedkeys.h"
#include "../ble/de1device.h"
#include "../machine/machinestate.h"

#include <atomic>
#include <cmath>

#include <QJsonObject>
#include <QJsonDocument>
#include <QDateTime>
#include <QThread>

#if defined(Q_OS_ANDROID)
#include <QJniObject>
#include <QJniEnvironment>
#include <QCoreApplication>
#elif defined(Q_OS_IOS)
// Implemented in ios/MachineStatusWidgetBridge.mm
extern void decenzaWriteWidgetSnapshotIOS(const QByteArray& json);
#else
#include <QStandardPaths>
#include <QDir>
#include <QSaveFile>
#endif

std::optional<WidgetLastShot> WidgetLastShot::make(double yieldG,
                                                   double durationSec,
                                                   const QString& qualityBadge)
{
    if (!std::isfinite(yieldG) || !std::isfinite(durationSec)
        || yieldG < 0.0 || durationSec < 0.0)
        return std::nullopt;
    return WidgetLastShot{ yieldG, durationSec, qualityBadge };
}

// --- WidgetSnapshot: the single serializer -----------------------------------

QByteArray WidgetSnapshot::toJson() const
{
    QJsonObject o;
    o["schemaVersion"] = WidgetSharedKeys::kSchemaVersion;
    o["connected"] = connected;
    o["phase"] = phase;
    if (temperatureC)        o["temperatureC"] = *temperatureC;
    if (targetTemperatureC)  o["targetTemperatureC"] = *targetTemperatureC;
    if (steamTemperatureC)   o["steamTemperatureC"] = *steamTemperatureC;
    if (lastShot) {
        QJsonObject shot;
        shot["yieldG"] = lastShot->yieldG;
        shot["durationSec"] = lastShot->durationSec;
        if (!lastShot->qualityBadge.isEmpty())
            shot["qualityBadge"] = lastShot->qualityBadge;
        o["lastShot"] = shot;
    }
    const QDateTime now = QDateTime::currentDateTime();
    o["capturedAt"] = now.toOffsetFromUtc(now.offsetFromUtc())
                          .toString(Qt::ISODate);
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

// --- MachineStatusSnapshot ---------------------------------------------------

MachineStatusSnapshot::MachineStatusSnapshot(DE1Device* device,
                                             MachineState* machineState,
                                             QObject* parent)
    : QObject(parent)
    , m_device(device)
    , m_machineState(machineState)
{
    if (m_machineState) {
        connect(m_machineState, &MachineState::phaseChanged,
                this, &MachineStatusSnapshot::onPhaseChanged);
    }
    if (m_device) {
        connect(m_device, &DE1Device::connectedChanged,
                this, &MachineStatusSnapshot::onConnectionChanged);
        connect(m_device, &DE1Device::shotSampleReceived,
                this, &MachineStatusSnapshot::onSampleReceived);
    }
    // Otherwise the widget shows the disconnected fallback until the first
    // state change.
    flush();
}

MachineStatusSnapshot::~MachineStatusSnapshot()
{
    m_shuttingDown = true;
    for (QThread* w : std::as_const(m_workers)) {
        if (w) {
            w->wait();
            delete w;
        }
    }
}

void MachineStatusSnapshot::setLastShot(double yieldG, double durationSec,
                                        const QString& qualityBadge)
{
    auto shot = WidgetLastShot::make(yieldG, durationSec, qualityBadge);
    if (!shot) {
        // Wired to MainController::shotPersisted, which carries the finalized
        // values from the stored row (#1658), so an invalid value here is a
        // contract violation. Throttled rather than latch-once so a later,
        // different regression still surfaces.
        static std::atomic<int> rejectCount{0};
        const int n = rejectCount.fetch_add(1);
        if (n == 0 || n % 100 == 0)
            DIAG_WARN(APP, "MachineStatusSnapshot") << "setLastShot rejected non-finalized shot:"
                       << "yieldG" << yieldG << "durationSec" << durationSec
                       << "(occurrence" << (n + 1) << ")";
        return;
    }
    m_lastShot = shot;
    flush();
}

void MachineStatusSnapshot::onPhaseChanged()
{
    m_lastTempKeyC.reset();
    flush();
}

void MachineStatusSnapshot::onConnectionChanged()
{
    flush();
}

void MachineStatusSnapshot::onSampleReceived()
{
    if (!m_device)
        return;
    const bool steaming = m_machineState
        && m_machineState->phase() == MachineState::Phase::Steaming;
    const double t = steaming ? m_device->steamTemperature()
                              : m_device->temperature();
    const int key = qRound(t);
    if (m_lastTempKeyC && *m_lastTempKeyC == key)
        return;
    m_lastTempKeyC = key;
    flush();
}

WidgetSnapshot MachineStatusSnapshot::buildSnapshot() const
{
    WidgetSnapshot s;
    s.connected = m_device && m_device->isConnected();
    if (m_machineState)
        s.phase = m_machineState->phaseString();
    // Readers gate on `connected`; temperatures while disconnected would be
    // self-contradicting JSON.
    if (s.connected) {
        s.temperatureC = m_device->temperature();
        s.targetTemperatureC = m_device->goalTemperature();
        s.steamTemperatureC = m_device->steamTemperature();
    }
    s.lastShot = m_lastShot;
    return s;
}

void MachineStatusSnapshot::flush()
{
    writeAsync(buildSnapshot().toJson());
}

void MachineStatusSnapshot::writeAsync(const QByteArray& json)
{
    if (m_shuttingDown)
        return;
    // Payload is a few hundred bytes and flushes are rare (phase/connection/
    // rounded-temperature changes), so a fire-and-forget worker per flush fits.
    QThread* worker = QThread::create([json]() { platformWrite(json); });
    m_workers.append(worker);
    connect(worker, &QThread::finished, this, [this, worker]() {
        m_workers.removeOne(worker);
        worker->deleteLater();
    });
    worker->start();
}

void MachineStatusSnapshot::publishDisconnected()
{
    // Shutdown path: latch the gate so connectedChanged firing later in the
    // same aboutToQuit teardown can't spawn a worker that outlives us, then
    // write synchronously (the event loop is going away).
    m_shuttingDown = true;
    // Join any in-flight workers first so a flush that started just before
    // shutdown can't commit AFTER this disconnected write and leave a stale
    // connected=true snapshot on disk.
    for (QThread* w : std::as_const(m_workers)) {
        if (w)
            w->wait();
    }
    WidgetSnapshot s;          // connected=false, phase="Disconnected"
    platformWrite(s.toJson());
}

void MachineStatusSnapshot::platformWrite(const QByteArray& json)
{
    // Best-effort, but never silently-forever: a persistent failure makes the
    // widget show "Disconnected" while the machine is live, so it leaves a
    // throttled breadcrumb. Atomic: each flush runs on a fresh worker thread.
    static std::atomic<int> failCount{0};
    // maybe_unused, not Q_UNUSED: only the iOS branch leaves it unused (its
    // bridge logs its own failures), and Q_UNUSED would mark it used on every
    // platform.
    [[maybe_unused]] auto logFail = [](const char* what) {
        const int n = failCount.fetch_add(1);
        if (n == 0 || n % 100 == 0)
            DIAG_WARN(APP, "MachineStatusSnapshot").noquote()
                << "snapshot write failed:" << what
                << "(occurrence" << (n + 1) << ")";
    };

#if defined(Q_OS_ANDROID)
    QJniObject context = QNativeInterface::QAndroidApplication::context();
    if (!context.isValid()) {
        logFail("Android context invalid");
        return;
    }
    QJniObject jJson = QJniObject::fromString(QString::fromUtf8(json));
    QJniObject::callStaticMethod<void>(
        "io/github/kulitorum/decenza_de1/MachineStatusWidget",
        "writeSnapshot",
        "(Landroid/content/Context;Ljava/lang/String;)V",
        context.object(), jJson.object<jstring>());
    QJniEnvironment env;
    if (env.checkAndClearExceptions())
        logFail("JNI exception in MachineStatusWidget.writeSnapshot "
                "(Java/C++ schema drift?)");
#elif defined(Q_OS_IOS)
    decenzaWriteWidgetSnapshotIOS(json);
#else
    const QString dir = QStandardPaths::writableLocation(
                            QStandardPaths::AppDataLocation)
                        + QDir::separator()
                        + QString::fromUtf8(WidgetSharedKeys::kDesktopSubdir);
    QDir().mkpath(dir);
    QSaveFile f(dir + QDir::separator()
                + QString::fromUtf8(WidgetSharedKeys::kDesktopFileName));
    if (!f.open(QIODevice::WriteOnly)) {
        logFail(qUtf8Printable("open " + f.fileName() + ": "
                               + f.errorString()));
        return;
    }
    f.write(json);
    if (!f.commit())
        logFail(qUtf8Printable("commit: " + f.errorString()));
#endif
}
