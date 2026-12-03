#include <QtTest>

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimer>

#include <cstring>
#include <utility>

#include "ble/scaledevice.h"
#include "core/hdsfirmwareupdatecontroller.h"
#include "mocks/ScriptedNetworkAccessManager.h"

namespace {

QByteArray manifest(const char* version)
{
    return QByteArray("{\"model\":\"hds\",\"version\":\"") + version
        + QByteArray("\",\"releases\":[{\"model\":\"hds\",\"version\":\"") + version
        + QByteArray("\"}]}");
}

class FakeHdsScale final : public ScaleDevice {
public:
    explicit FakeHdsScale(QString version)
        : m_version(std::move(version))
    {
    }

    void connectToDevice(const QBluetoothDeviceInfo&) override {}
    void tare() override {}
    QString name() const override { return QStringLiteral("Half Decent Scale"); }
    QString firmwareVersion() const override { return m_version; }
    bool supportsFirmwareUpdate() const override { return !m_version.isEmpty(); }
    bool firmwareVersionIsLedPacked() const override { return ledPacked; }
    void startFirmwareUpdate(const QString& targetVersion) override {
        ++updateRequests;
        requestedVersions.append(targetVersion);
        // DecentScaleWifi's real send()-failure path emits firmwareUpdateRejected
        // synchronously, from inside startFirmwareUpdate() itself, rather than
        // later via a websocket reply — see rejectSynchronously below.
        if (rejectSynchronously)
            emit firmwareUpdateRejected(QStringLiteral("not connected — nothing was sent"));
    }
    void setTestConnected(bool connected) { setConnected(connected); }
    void simulateFirmwareUpdateRejected(const QString& reason) { emit firmwareUpdateRejected(reason); }

    bool rejectSynchronously = false;
    bool ledPacked = false;

    // WiFi reports its version on a status frame that arrives AFTER the scale is
    // selected, so the controller only ever learns it from the notification.
    void setTestVersion(QString version) {
        m_version = std::move(version);
        emit firmwareVersionChanged();
    }

    int updateRequests = 0;
    QStringList requestedVersions;

private:
    QString m_version;
};

} // namespace

class tst_HdsFirmwareUpdateController : public QObject {
    Q_OBJECT

private slots:
    void init() { QTest::failOnWarning(); }

    void firstHdsFetchesManifestAndCacheFollowsActiveScale();
    void manifestRequestUsesSharedGithubPolicy();
    void resumeRefreshesTheCatalog();
    void cancellationIgnoresTheSupersededReply();
    void failedRefreshRetainsTheLastKnownCatalog();
    void startUpdateNamesTheResolvedRelease();
    void aVersionArrivingLateMakesTheScaleEligible();
    void scaleRejectionClearsUpdateStartedAndSetsError();
    void rejectionOutsideAnInFlightRequestIsIgnored();
    void synchronousRejectionDuringDispatchIsNotDropped();
    void swappingScaleClearsStaleStartedAndError();
    void aLedPackedReadingOfTheCurrentReleaseIsUpToDate();
};

void tst_HdsFirmwareUpdateController::firstHdsFetchesManifestAndCacheFollowsActiveScale()
{
    ScriptedNam nam;
    nam.responses = {{manifest("3.1.14")}};
    HdsFirmwareUpdateController controller(&nam);
    FakeHdsScale scale(QStringLiteral("3.1.13"));
    scale.setTestConnected(true);
    controller.setScaleDevice(&scale);

    QTRY_COMPARE(nam.requests.size(), 1);
    QTRY_VERIFY(controller.updateAvailable());
    QCOMPARE(controller.availableVersion(), QStringLiteral("3.1.14"));

    FakeHdsScale otherScale(QStringLiteral("3.1.13"));
    otherScale.setTestConnected(true);
    controller.setScaleDevice(&otherScale);
    QCOMPARE(nam.requests.size(), 1); // The parsed manifest is a session cache.
    QVERIFY(controller.updateAvailable());

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(".*Half Decent Scale DISCONNECTED"));
    otherScale.setTestConnected(false);
    QVERIFY(!controller.updateAvailable());
    controller.startUpdate();
    QCOMPARE(otherScale.updateRequests, 0);
}

// The whole point of the targeted flow: the release the user was shown is the
// release the scale is told to install. Sending no version is not a milder
// version of this — it starts the scale's own picker, which is the behaviour
// this replaced.
void tst_HdsFirmwareUpdateController::startUpdateNamesTheResolvedRelease()
{
    ScriptedNam nam;
    nam.responses = {{manifest("3.1.14")}};
    HdsFirmwareUpdateController controller(&nam);
    FakeHdsScale scale(QStringLiteral("3.1.13"));
    scale.setTestConnected(true);
    controller.setScaleDevice(&scale);

    QTRY_VERIFY(controller.updateAvailable());
    QVERIFY(!controller.updateStarted());

    controller.startUpdate();
    QCOMPARE(scale.updateRequests, 1);
    QCOMPARE(scale.requestedVersions, QStringList{QStringLiteral("3.1.14")});
    QVERIFY(controller.updateStarted());

    // A second confirmation must not queue a second install; the scale refuses
    // one anyway, but it should never be asked.
    controller.startUpdate();
    QCOMPARE(scale.updateRequests, 1);
}

// No HDS, no fetch: a scale that reports no firmware version (a Skale, or a WiFi HDS
// before its first status frame) costs nothing, and the hourly check is a no-op
// (#2253). The fetch waits for the version, which is also the WiFi ordering: the
// scale is selected first and only says what it runs afterwards.
void tst_HdsFirmwareUpdateController::aVersionArrivingLateMakesTheScaleEligible()
{
    ScriptedNam nam;
    nam.responses = {{manifest("3.1.14")}};
    HdsFirmwareUpdateController controller(&nam);
    controller.checkForUpdates();
    FakeHdsScale scale({});
    scale.setTestConnected(true);
    controller.setScaleDevice(&scale);
    controller.checkForUpdates();
    QCOMPARE(nam.requests.size(), 0);
    QVERIFY(!controller.updateAvailable());

    scale.setTestVersion(QStringLiteral("3.1.13"));
    QTRY_VERIFY(controller.updateAvailable());
    QCOMPARE(controller.availableVersion(), QStringLiteral("3.1.14"));

    // It goes away when the scale stops reporting one, and comes back from the
    // cached catalog rather than a second fetch.
    scale.setTestVersion({});
    QVERIFY(!controller.updateAvailable());
    scale.setTestVersion(QStringLiteral("3.1.13"));
    QVERIFY(controller.updateAvailable());
    QCOMPARE(nam.requests.size(), 1);
}

// The one channel that lets Decenza tell the user "this specific request
// failed" rather than leaving a scale rejection a silent no-op — see
// ScaleDevice::firmwareUpdateRejected.
void tst_HdsFirmwareUpdateController::scaleRejectionClearsUpdateStartedAndSetsError()
{
    ScriptedNam nam;
    nam.responses = {{manifest("3.1.14")}};
    HdsFirmwareUpdateController controller(&nam);
    FakeHdsScale scale(QStringLiteral("3.1.13"));
    scale.setTestConnected(true);
    controller.setScaleDevice(&scale);

    QTRY_VERIFY(controller.updateAvailable());
    controller.startUpdate();
    QVERIFY(controller.updateStarted());
    QVERIFY(controller.updateError().isEmpty());

    scale.simulateFirmwareUpdateRejected(QStringLiteral("unrecognized or malformed command"));
    QVERIFY(!controller.updateStarted());
    QCOMPARE(controller.updateError(), QStringLiteral("unrecognized or malformed command"));

    // Retrying clears the stale error rather than leaving last attempt's
    // message showing next to a fresh, unresolved request.
    controller.startUpdate();
    QVERIFY(controller.updateStarted());
    QVERIFY(controller.updateError().isEmpty());
}

// A rejection has to belong to a request Decenza actually made: one arriving
// with no request in flight leaves updateStarted/updateError untouched rather
// than being treated as a refusal of something never sent.
void tst_HdsFirmwareUpdateController::rejectionOutsideAnInFlightRequestIsIgnored()
{
    ScriptedNam nam;
    nam.responses = {{manifest("3.1.14")}};
    HdsFirmwareUpdateController controller(&nam);
    FakeHdsScale scale(QStringLiteral("3.1.13"));
    scale.setTestConnected(true);
    controller.setScaleDevice(&scale);

    QTRY_VERIFY(controller.updateAvailable());
    QVERIFY(!controller.updateStarted());

    scale.simulateFirmwareUpdateRejected(QStringLiteral("stray"));
    QVERIFY(!controller.updateStarted());
    QVERIFY(controller.updateError().isEmpty());
}

// Regression: startUpdate() used to set m_updateStarted AFTER dispatching to
// the scale. DecentScaleWifi's real send()-failure path emits
// firmwareUpdateRejected synchronously, from inside startFirmwareUpdate()
// itself — so with the old ordering, onFirmwareUpdateRejected() would see
// m_updateStarted still false, its own guard would drop the signal, and
// updateStarted() would be left permanently (and wrongly) true with no error
// ever shown. FakeHdsScale's rejectSynchronously reproduces that call shape.
void tst_HdsFirmwareUpdateController::synchronousRejectionDuringDispatchIsNotDropped()
{
    ScriptedNam nam;
    nam.responses = {{manifest("3.1.14")}};
    HdsFirmwareUpdateController controller(&nam);
    FakeHdsScale scale(QStringLiteral("3.1.13"));
    scale.setTestConnected(true);
    scale.rejectSynchronously = true;
    controller.setScaleDevice(&scale);

    QTRY_VERIFY(controller.updateAvailable());
    controller.startUpdate();

    QCOMPARE(scale.updateRequests, 1);
    QVERIFY(!controller.updateStarted());
    QCOMPARE(controller.updateError(), QStringLiteral("not connected — nothing was sent"));
}

// A rejection or error belongs to the scale that was actually asked, not
// whichever scale happens to be selected when it's read later.
void tst_HdsFirmwareUpdateController::swappingScaleClearsStaleStartedAndError()
{
    ScriptedNam nam;
    nam.responses = {{manifest("3.1.14")}};
    HdsFirmwareUpdateController controller(&nam);
    FakeHdsScale scaleA(QStringLiteral("3.1.13"));
    scaleA.setTestConnected(true);
    controller.setScaleDevice(&scaleA);

    QTRY_VERIFY(controller.updateAvailable());
    controller.startUpdate();
    scaleA.simulateFirmwareUpdateRejected(QStringLiteral("refused by scale A"));
    QVERIFY(!controller.updateStarted());
    QCOMPARE(controller.updateError(), QStringLiteral("refused by scale A"));

    // Scale B reports the exact same eligibility as A, so
    // reevaluateAvailability()'s own change-triggered reset would not fire on
    // its own — setScaleDevice() must clear the stale state unconditionally.
    FakeHdsScale scaleB(QStringLiteral("3.1.13"));
    scaleB.setTestConnected(true);
    controller.setScaleDevice(&scaleB);
    QVERIFY(!controller.updateStarted());
    QVERIFY(controller.updateError().isEmpty());
}

void tst_HdsFirmwareUpdateController::manifestRequestUsesSharedGithubPolicy()
{
    ScriptedNam nam;
    nam.responses = {{manifest("3.1.14")}};
    HdsFirmwareUpdateController controller(&nam);
    FakeHdsScale scale(QStringLiteral("3.1.13"));
    scale.setTestConnected(true);
    controller.setScaleDevice(&scale);

    QTRY_COMPARE(nam.requests.size(), 1);
    const QNetworkRequest request = nam.requests.first();
    QCOMPARE(request.header(QNetworkRequest::UserAgentHeader).toString(), QStringLiteral("Decenza"));
    QCOMPARE(request.rawHeader("Accept"), QByteArray("application/vnd.github.v3+json"));
    QCOMPARE(request.attribute(QNetworkRequest::ConnectionCacheExpiryTimeoutSecondsAttribute).toInt(), 0);
}

void tst_HdsFirmwareUpdateController::resumeRefreshesTheCatalog()
{
    ScriptedNam nam;
    nam.responses = {{manifest("3.1.14")}, {manifest("3.1.15")}};
    HdsFirmwareUpdateController controller(&nam);
    FakeHdsScale scale(QStringLiteral("3.1.13"));
    scale.setTestConnected(true);
    controller.setScaleDevice(&scale);

    QTRY_COMPARE(controller.availableVersion(), QStringLiteral("3.1.14"));
    controller.checkForUpdates();
    QTRY_COMPARE(nam.requests.size(), 2);
    QTRY_COMPARE(controller.availableVersion(), QStringLiteral("3.1.15"));
}

void tst_HdsFirmwareUpdateController::cancellationIgnoresTheSupersededReply()
{
    ScriptedNam nam;
    nam.responses = {{manifest("3.1.14"), QNetworkReply::NoError, 100}, {manifest("3.1.15")}};
    HdsFirmwareUpdateController controller(&nam);
    FakeHdsScale scale(QStringLiteral("3.1.13"));
    scale.setTestConnected(true);
    controller.setScaleDevice(&scale);

    controller.checkForUpdates();
    QTRY_COMPARE(nam.requests.size(), 2);
    QTRY_COMPARE(controller.availableVersion(), QStringLiteral("3.1.15"));
    QTest::qWait(120);
    QCOMPARE(controller.availableVersion(), QStringLiteral("3.1.15"));
}

void tst_HdsFirmwareUpdateController::failedRefreshRetainsTheLastKnownCatalog()
{
    ScriptedNam nam;
    nam.responses = {{manifest("3.1.14")}, {{}, QNetworkReply::HostNotFoundError}};
    HdsFirmwareUpdateController controller(&nam);
    FakeHdsScale scale(QStringLiteral("3.1.13"));
    scale.setTestConnected(true);
    controller.setScaleDevice(&scale);

    QTRY_VERIFY(controller.updateAvailable());
    QTest::ignoreMessage(QtInfoMsg, QRegularExpression(".*Manifest check failed.*"));
    controller.checkForUpdates();
    QTRY_COMPARE(nam.requests.size(), 2);
    QTRY_VERIFY(!controller.checking());
    QTRY_VERIFY(controller.updateAvailable());
    QCOMPARE(controller.availableVersion(), QStringLiteral("3.1.14"));
}

// A Bluetooth HDS on 3.1.18 reads as 3.1.2 and was offered 3.1.18 forever.
// The same string over WiFi is exact, so it must still be offered the update.
void tst_HdsFirmwareUpdateController::aLedPackedReadingOfTheCurrentReleaseIsUpToDate()
{
    ScriptedNam nam;
    nam.responses = {{manifest("3.1.18")}};
    HdsFirmwareUpdateController controller(&nam);
    QSignalSpy availability(&controller, &HdsFirmwareUpdateController::availabilityChanged);
    FakeHdsScale bluetooth(QStringLiteral("3.1.2"));
    bluetooth.ledPacked = true;
    bluetooth.setTestConnected(true);
    controller.setScaleDevice(&bluetooth);
    QCOMPARE(controller.installedVersion(), QStringLiteral("3.1.2"));
    const qsizetype beforeManifest = availability.count();

    QTRY_COMPARE(controller.installedVersion(), QStringLiteral("3.1.18"));
    QCOMPARE(availability.count(), beforeManifest + 1);   // the shown version moved
    QVERIFY(!controller.updateAvailable());

    FakeHdsScale wifi(QStringLiteral("3.1.2"));
    wifi.setTestConnected(true);
    controller.setScaleDevice(&wifi);
    QCOMPARE(controller.installedVersion(), QStringLiteral("3.1.2"));
    QVERIFY(controller.updateAvailable());
}

QTEST_GUILESS_MAIN(tst_HdsFirmwareUpdateController)
#include "tst_hdsfirmwareupdatecontroller.moc"
