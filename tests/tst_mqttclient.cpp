#include <QtTest>
#include <QTcpServer>
#include <QTcpSocket>
#include <QSqlQuery>
#include <algorithm>
#include <QSignalSpy>
#include <QJsonArray>
#include <QSslError>
#include <QtMqtt/qmqttclient.h>

#include "ble/de1device.h"
#include "ble/scaledeviceproxy.h"
#include "mocks/MockScaleDevice.h"
#include "mocks/MockTransport.h"
#include "core/appsettings.h"
#include "core/dbutils.h"
#include "core/settings.h"
#include "core/settings_dye.h"
#include "core/settings_mqtt.h"
#include "history/shothistorystorage.h"
#include "machine/machinestate.h"
#include "network/mqttclient.h"
#include "remote/mqttpublishing.h"
#include "remote/mqttservicepolicy.h"

// MqttClient's own logic: the reconnect state machine, status text, Home Assistant
// discovery, remote stop gating and shot-event bookkeeping.
//
// Everything here drives private members through the DECENZA_TESTING friend declaration.
// For reconnect tests, QMqttClient's setState()/setError() are public slots
// (qmqttclient.h:179-180), so the client's reaction to a broker outcome can be driven
// directly.
class tst_MqttClient : public QObject {
    Q_OBJECT

private:
    static MqttClient* makeClient(Settings& settings, DE1Device* device = nullptr,
                                  MachineState* state = nullptr) {
        return new MqttClient(device, state, &settings, settings.mqtt());
    }

    static void enableMqtt(Settings& settings) {
        settings.mqtt()->setMqttEnabled(true);
        settings.mqtt()->setMqttBrokerHost(QStringLiteral("192.0.2.1"));  // TEST-NET-1
    }

    static QJsonObject configFor(MqttClient* c, const QString& objectId) {
        for (const auto& entry : c->discoveryEntries()) {
            if (entry.objectId == objectId)
                return c->componentConfig(entry);
        }
        return {};
    }

    // The test store is shared by every function in this process; a password, TLS or
    // identity left by one test would otherwise shape the next.
    static void clearMqttSettings() {
        AppSettings raw;
        raw.remove(QStringLiteral("mqtt"));
    }

private slots:
    void init() { QTest::failOnWarning(); clearMqttSettings(); }

    // ===== The regression this file was created for =====

    void disconnectWhileNotConnectedDoesNotStrandTheNextRealDrop() {
        // disconnectFromBroker() used to arm m_userRequestedDisconnect even when no
        // callback would consume it, so the next GENUINE drop was read as user-requested
        // and nothing re-armed — MQTT dead until app restart.
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        QVERIFY2(!c->isConnected(), "precondition: never connected");
        c->disconnectFromBroker();          // client Disconnected — no callback follows
        QVERIFY2(!c->m_reconnectTimer.isActive(), "an explicit disconnect must not retry");

        c->onSessionDown();                 // a real broker-initiated drop
        QVERIFY2(c->m_reconnectTimer.isActive(),
                 "a genuine broker drop after a no-op disconnect must still re-arm");
    }

    void userDisconnectIsConsumedExactlyOnce() {
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        c->m_userRequestedDisconnect = true;
        c->onSessionDown();                 // the drop the user's disconnect caused
        QVERIFY2(!c->m_reconnectTimer.isActive(), "user disconnect must not re-arm");
        QCOMPARE(c->status(), QStringLiteral("Disconnected"));

        c->onSessionDown();                 // a later, genuine drop
        QVERIFY2(c->m_reconnectTimer.isActive(), "flag must be one-shot, not sticky");
    }

    void reconnectingClearsAStrandedUserDisconnectFlag() {
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        c->m_userRequestedDisconnect = true;   // as if its callback never arrived
        c->connectToBroker();                  // must clear it
        QVERIFY2(!c->m_userRequestedDisconnect,
                 "a new connect attempt means the prior user-disconnect is meaningless");

        c->onSessionDown();
        QVERIFY2(c->m_reconnectTimer.isActive(),
                 "a drop after reconnecting must re-arm, not read as user-requested");
    }

    void aNewAttemptCancelsTheScheduledRetry() {
        // Connect pressed while a retry was armed: the retry fired after the session came
        // up and aborted it, then re-armed — a drop every cycle, forever.
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        c->scheduleReconnect(QStringLiteral("bad username or password"));
        QVERIFY(c->m_reconnectTimer.isActive());
        c->connectToBroker();
        QVERIFY2(!c->m_reconnectTimer.isActive(),
                 "a retry left armed aborts the session this attempt opens");
    }

    void aStaleMdnsAnswerDoesNotConnect() {
        // Android resolves .local on a worker; Disconnect pressed during the ~2 s lookup
        // used to be overridden when the answer arrived.
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));
        const QString host = settings.mqtt()->mqttBrokerHost();

        c->connectToBroker();
        const quint64 lookup = c->m_attemptGeneration;
        c->disconnectFromBroker();
        c->onMdnsResolved(lookup, host, QStringLiteral("192.0.2.1"));
        QVERIFY2(!c->m_pendingSocket, "an answer for an ended attempt must not dial");

        c->onMdnsResolved(c->m_attemptGeneration, host, QStringLiteral("192.0.2.1"));
        QVERIFY2(c->m_pendingSocket, "the current attempt's answer still dials");
    }

    void manualMdnsConnectWhileAutoConnectOff()
    {
        Settings settings;
        auto* mqtt = settings.mqtt();
        mqtt->setMqttBrokerHost("broker.local");
        QVERIFY(!mqtt->mqttEnabled());
        QTcpServer broker;
        QVERIFY(broker.listen(QHostAddress::LocalHost));
        mqtt->setMqttBrokerPort(broker.serverPort());
        QScopedPointer<MqttClient> c(makeClient(settings));
        const auto old = c->m_attemptGeneration;
        mqtt->setMqttUsername("changed");
        c->onMdnsResolved(old, mqtt->mqttBrokerHost(), "127.0.0.1");
        QVERIFY(!c->m_pendingSocket);
        c->onMdnsResolved(c->m_attemptGeneration, mqtt->mqttBrokerHost(), "127.0.0.1");
        QTRY_VERIFY(broker.hasPendingConnections());
        c->disconnectFromBroker();
    }

    // ===== Backoff cadence =====

    void backoffWalksUpThenSettlesOnTheSlowCadence() {
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        QList<int> intervals;
        for (int i = 0; i < MqttClient::MAX_FAST_RECONNECT_ATTEMPTS; ++i) {
            c->m_reconnectAttempts = i;
            intervals << c->reconnectDelayMs();
        }
        for (int i = 1; i < intervals.size(); ++i)
            QVERIFY2(intervals[i] >= intervals[i - 1], "backoff must not go backwards");
        QCOMPARE(intervals.first(), MqttClient::INITIAL_RECONNECT_DELAY_MS);
        QVERIFY(intervals.last() <= MqttClient::MAX_RECONNECT_DELAY_MS);

        c->m_reconnectAttempts = MqttClient::MAX_FAST_RECONNECT_ATTEMPTS;
        QCOMPARE(c->reconnectDelayMs(), MqttClient::IDLE_RECONNECT_DELAY_MS);
        c->m_reconnectAttempts = MqttClient::MAX_FAST_RECONNECT_ATTEMPTS + 500;
        QCOMPARE(c->reconnectDelayMs(), MqttClient::IDLE_RECONNECT_DELAY_MS);
    }

    void slowCadenceIsAnnouncedOnceNotEveryCycle() {
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        c->m_reconnectAttempts = MqttClient::MAX_FAST_RECONNECT_ATTEMPTS;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("broker unreachable after"));
        c->scheduleReconnect(QStringLiteral("test"));

        // A second pass must be silent — init()'s failOnWarning() is the assertion.
        c->scheduleReconnect(QStringLiteral("test"));
        QVERIFY(c->m_reconnectTimer.isActive());
    }

    // ===== Network reachability =====

    void networkDownSuspendsRetriesAndComingBackRefundsTheBudget() {
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        c->m_reconnectAttempts = 4;
        c->scheduleReconnect(QStringLiteral("test"));
        QVERIFY(c->m_reconnectTimer.isActive());

        c->onNetworkReachabilityChanged(false);
        QVERIFY2(!c->m_reconnectTimer.isActive(), "no point dialling a down interface");
        QCOMPARE(c->status(), QStringLiteral("Waiting for network..."));

        c->onNetworkReachabilityChanged(true);
        QCOMPARE(c->m_reconnectAttempts, 0);
        QVERIFY2(c->status() != QStringLiteral("Waiting for network..."),
                 "the waiting status describes a condition that has ended");
    }

    void aDeferredTickDoesNotSpendAnAttempt() {
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        c->m_networkDown = true;
        const int before = c->m_reconnectAttempts;
        c->onReconnectTimerTick();
        QCOMPARE(c->m_reconnectAttempts, before);
    }

    void connectedNetworkUnreachableStatusDoesNotLatch() {
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        // A live session whose subscription was refused: recovery must restore that, not
        // guess "Connected"/"Disconnected" from the connected flag.
        c->m_sessionUp = true;
        c->m_refusedSubscription = QStringLiteral("decenza/command");
        c->onNetworkReachabilityChanged(false);
        QCOMPARE(c->status(), QStringLiteral("Connected - network unreachable"));

        c->onNetworkReachabilityChanged(true);
        QVERIFY2(c->status().contains(QStringLiteral("decenza/command")), qPrintable(c->status()));
    }

    void wildcardBaseTopicIsRefusedUpFront() {
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        settings.mqtt()->setMqttBaseTopic(QStringLiteral("decenza/#"));   // reconnects
        QVERIFY2(c->status().contains(QStringLiteral("base topic")), qPrintable(c->status()));
        QVERIFY2(!c->m_pendingSocket, "no attempt with topics that can never be valid");
        settings.mqtt()->setMqttBaseTopic(QStringLiteral("decenza"));
    }

    // ===== Enable/disable =====

    void disablingMqttStopsTheLoopAndSaysSo() {
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        c->scheduleReconnect(QStringLiteral("test"));
        QVERIFY(c->m_reconnectTimer.isActive());

        settings.mqtt()->setMqttEnabled(false);   // fires onSettingsChanged()
        QVERIFY2(!c->m_reconnectTimer.isActive(), "a disabled feature must not retry");
        QCOMPARE(c->status(), QStringLiteral("Disabled"));
    }

    void failureWhileDisabledIsReportedRatherThanSwallowed() {
        Settings settings;
        settings.mqtt()->setMqttEnabled(false);
        settings.mqtt()->setMqttBrokerHost(QStringLiteral("192.0.2.1"));
        QScopedPointer<MqttClient> c(makeClient(settings));

        QTest::ignoreMessage(QtWarningMsg,
                             QRegularExpression("connect attempt failed while MQTT is disabled"));
        c->scheduleReconnect(QStringLiteral("connection refused"));

        QVERIFY2(!c->m_reconnectTimer.isActive(), "still must not retry while disabled");
        QVERIFY2(c->status().contains(QStringLiteral("connection refused")),
                 "the reason must survive to the UI, not be discarded");
    }

    // ===== Status text =====

    void brokerReasonSurvivesIntoTheStatus() {
        // "bad username or password" is the whole diagnosis; a bare
        // "reconnecting (3/10)..." that overwrites it makes the fault unfindable.
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("Connection failed"));
        c->onConnectionFailed(QStringLiteral("bad username or password"));

        QVERIFY(c->status().contains(QStringLiteral("bad username or password")));
        QVERIFY(c->m_reconnectTimer.isActive());
    }

    void failureReasonIsWordsNeverABareCode_data() {
        QTest::addColumn<int>("clientError");
        QTest::addColumn<int>("socketError");
        QTest::addColumn<bool>("sslFailure");
        QTest::addColumn<QString>("expected");

        const int none = QAbstractSocket::UnknownSocketError;
        QTest::newRow("connack 1") << int(QMqttClient::InvalidProtocolVersion) << none << false << QStringLiteral("protocol version");
        QTest::newRow("connack 2") << int(QMqttClient::IdRejected) << none << false << QStringLiteral("client ID");
        QTest::newRow("connack 3") << int(QMqttClient::ServerUnavailable) << none << false << QStringLiteral("broker unavailable");
        QTest::newRow("connack 4") << int(QMqttClient::BadUsernameOrPassword) << none << false << QStringLiteral("bad username or password");
        QTest::newRow("connack 5") << int(QMqttClient::NotAuthorized) << none << false << QStringLiteral("not authorized");
        QTest::newRow("unreachable") << int(QMqttClient::NoError) << int(QAbstractSocket::NetworkError) << false << QStringLiteral("unreachable");
        QTest::newRow("refused") << int(QMqttClient::NoError) << int(QAbstractSocket::ConnectionRefusedError) << false << QStringLiteral("refused");
        QTest::newRow("timeout") << int(QMqttClient::NoError) << int(QAbstractSocket::SocketTimeoutError) << false << QStringLiteral("timed out");
        QTest::newRow("no dns") << int(QMqttClient::NoError) << int(QAbstractSocket::HostNotFoundError) << false << QStringLiteral("not resolved");
        QTest::newRow("cert") << int(QMqttClient::NoError) << int(QAbstractSocket::SslHandshakeFailedError) << true << QStringLiteral("certificate rejected");
        // An error with no dedicated wording still names itself.
        QTest::newRow("other") << int(QMqttClient::NoError) << int(QAbstractSocket::ProxyNotFoundError) << false << QStringLiteral("ProxyNotFoundError");
    }

    void failureReasonIsWordsNeverABareCode() {
        QFETCH(int, clientError);
        QFETCH(int, socketError);
        QFETCH(bool, sslFailure);
        QFETCH(QString, expected);

        QList<QSslError> ssl;
        if (sslFailure)
            ssl << QSslError(QSslError::SelfSignedCertificate);
        const QString reason = MqttClient::failureReason(
            clientError, static_cast<QAbstractSocket::SocketError>(socketError), ssl);

        QVERIFY2(reason.contains(expected, Qt::CaseInsensitive), qPrintable(reason));
        QVERIFY2(!QRegularExpression(QStringLiteral("^\\(?-?\\d+\\)?$")).match(reason).hasMatch(),
                 "a bare number is not a reason");
    }

    void refusedSubscriptionIsNamedAndNotConnected() {
        // An account that may not read the command topic must not look healthy: every
        // Home Assistant command would silently go nowhere.
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));

        c->m_sessionUp = true;
        c->m_connected = true;
        c->m_status = QStringLiteral("Connected");
        // ShotServer's connect endpoint reads isConnected() inside statusChanged.
        bool connectedSeenByStatusHandler = true;
        connect(c.data(), &MqttClient::statusChanged, c.data(),
                [&]() { connectedSeenByStatusHandler = c->isConnected(); });

        c->m_refusedSubscription = QStringLiteral("decenza/command");
        c->updateVerifiedState();

        QVERIFY(!c->isConnected());
        QVERIFY2(!connectedSeenByStatusHandler, "statusChanged fired before isConnected() was updated");
        QVERIFY(c->status().contains(QStringLiteral("decenza/command")));
        QVERIFY(c->status().contains(QStringLiteral("permission")));
    }

    void brokerRejectingMqtt311FallsBackTo31WithoutSpendingAnAttempt() {
        Settings settings;
        enableMqtt(settings);
        QScopedPointer<MqttClient> c(makeClient(settings));
        c->m_attemptAddress = QStringLiteral("192.0.2.1");
        c->m_reconnectAttempts = 3;

        c->m_client->setState(QMqttClient::Connecting);
        c->m_client->setError(QMqttClient::InvalidProtocolVersion);
        c->m_client->setState(QMqttClient::Disconnected);

        QVERIFY(c->m_useMqtt31);
        QCOMPARE(c->m_reconnectAttempts, 3);
        QVERIFY2(!c->status().startsWith(QStringLiteral("Error")), "a fallback is not a failure");

        // A second rejection, already on 3.1, is a real failure.
        c->m_client->setState(QMqttClient::Connecting);
        c->m_client->setError(QMqttClient::NoError);
        c->m_client->setError(QMqttClient::InvalidProtocolVersion);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("protocol version"));
        c->m_client->setState(QMqttClient::Disconnected);
        QVERIFY(c->status().contains(QStringLiteral("protocol version")));
    }

    void brokerEditsReuseSavedPassword()
    {
        Settings settings;
        auto& mqtt = *settings.mqtt();
        mqtt.setMqttPassword("saved");
        mqtt.setMqttUseTls(true);
        mqtt.setMqttBrokerPort(8883);
        QString reason;
        auto apply = [&](const QString& name, const QVariant& value, QVariantMap extra = {}) {
            extra.insert("name", name);
            extra.insert("value", value);
            return MqttServicePolicy::applyPreference(mqtt, extra, &reason);
        };
        QVERIFY(apply("mqttPassword", "replacement"));
        QCOMPARE(mqtt.mqttPassword(), "replacement");
        QVERIFY(apply("mqttBrokerHost", "test.local"));
        QCOMPARE(mqtt.mqttBrokerHost(), "test.local");
        QVERIFY(apply("mqttUseTls", false, {{"recommendedPort", 1883}}));
        QVERIFY(!mqtt.mqttUseTls());
        QCOMPARE(mqtt.mqttBrokerPort(), 1883);
        QVERIFY(apply("mqttBrokerPort", 1884));
        QCOMPARE(mqtt.mqttBrokerPort(), 1884);
        QVERIFY(apply("mqttUseTls", true));
        QVERIFY(apply("mqttUseTls", false));
        QCOMPARE(mqtt.mqttBrokerPort(), 1884);
        mqtt.setMqttCaCertificate("old");
        QVERIFY(!apply("mqttCaCertificate", "invalid"));
        QCOMPARE(reason, "invalidCertificate");
        QCOMPARE(mqtt.mqttCaCertificate(), "old");
        QVERIFY(apply("mqttCaCertificate", ""));
        QVERIFY(mqtt.mqttCaCertificate().isEmpty());
        QVERIFY(!apply("mqttBrokerPort", 0));
        QCOMPARE(mqtt.mqttBrokerPort(), 1884);
        QCOMPARE(mqtt.mqttPassword(), "replacement");
    }

    void backupChangesThatWouldExposeTheStoredPasswordAreFlagged() {
        Settings settings;
        SettingsMqtt* m = settings.mqtt();
        m->setMqttBrokerHost(QStringLiteral("broker.lan"));
        m->setMqttUseTls(true);

        const QJsonObject risky{{"mqttBrokerHost", "evil.lan"}, {"mqttBrokerPort", 1884},
                                {"mqttUseTls", false}, {"mqttCaCertificate", "x"}};
        QVERIFY2(m->passwordExposingChanges(risky).isEmpty(), "no stored password, nothing to expose");

        m->setMqttPassword(QStringLiteral("secret"));
        QCOMPARE(m->passwordExposingChanges(risky).size(), 4);

        // Same values, or turning TLS ON, expose nothing.
        const QJsonObject harmless{{"mqttBrokerHost", "broker.lan"}, {"mqttBrokerPort", m->mqttBrokerPort()},
                                   {"mqttUseTls", true}, {"mqttBaseTopic", "elsewhere"}};
        QVERIFY(m->passwordExposingChanges(harmless).isEmpty());
    }

    // ===== Home Assistant discovery =====

    void existingEntitiesKeepTheirIds() {
        // Upgrading must not create a second device or set of entities: Home Assistant
        // matches on these, so each is spelled out here, never read back from the code.
        Settings settings;
        settings.mqtt()->importMqttDeviceId(QStringLiteral("cid"));
        QScopedPointer<MqttClient> c(makeClient(settings));

        const QList<std::tuple<QString, QString, QString>> shipped = {
            {"sensor", "state", "state"}, {"sensor", "phase", "phase"}, {"sensor", "substate", "substate"},
            {"sensor", "temperature_head", "temp_head"}, {"sensor", "temperature_mix", "temp_mix"},
            {"sensor", "temperature_steam", "temp_steam"}, {"sensor", "pressure", "pressure"},
            {"sensor", "flow", "flow"}, {"sensor", "weight", "weight"},
            {"sensor", "target_weight", "target_weight"}, {"sensor", "water_level", "water_level"},
            {"sensor", "water_level_ml", "water_level_ml"}, {"sensor", "shot_time", "shot_time"},
            {"text", "profile", "profile"}, {"switch", "power", "power"},
            {"binary_sensor", "connected", "connected"}, {"binary_sensor", "scale_connected", "scale_connected"},
            {"sensor", "steam_mode", "steam_mode"}, {"switch", "steam", "steam"},
            {"sensor", "espresso_count", "espresso_count"}, {"sensor", "profile_filename", "profile_filename"},
        };
        const auto entries = c->discoveryEntries();
        for (const auto& [component, objectId, suffix] : shipped) {
            bool found = false;
            for (const auto& entry : entries) {
                if (entry.component == component && entry.objectId == objectId) {
                    found = true;
                    QCOMPARE(c->componentConfig(entry).value("unique_id").toString(),
                             QStringLiteral("de1_cid_") + suffix);
                }
            }
            QVERIFY2(found, qPrintable(component + "/" + objectId + " missing"));
        }

        // Every topic the migration must clear, or a stale entity outlives the move.
        QSet<QString> topics;
        for (const auto& [component, objectId, suffix] : shipped)
            topics << QStringLiteral("homeassistant/%1/de1_%2/config").arg(component, objectId);
        const QStringList legacy = MqttClient::legacyDiscoveryTopics();
        QCOMPARE(QSet<QString>(legacy.cbegin(), legacy.cend()), topics);

        QCOMPARE(c->deviceDiscoveryPayload().value("device").toObject().value("identifiers").toArray(),
                 (QJsonArray{QStringLiteral("decenza_de1_cid")}));
    }

    void entityAvailabilityFollowsTheDeviceItReads() {
        Settings settings;
        QScopedPointer<MqttClient> c(makeClient(settings));

        auto deviceTopicOf = [](const QJsonObject& config) {
            const QJsonArray list = config.value("availability").toArray();
            return list.size() == 2 ? list.at(1).toObject().value("topic").toString() : QString();
        };

        const QJsonObject temp = configFor(c.data(), "temperature_head");
        QCOMPARE(deviceTopicOf(temp), QStringLiteral("decenza/connected"));
        QCOMPARE(temp.value("availability_mode").toString(), QStringLiteral("all"));

        QCOMPARE(deviceTopicOf(configFor(c.data(), "weight")), QStringLiteral("decenza/scale_connected"));

        // The connection entities themselves must stay readable while the device is gone.
        const QJsonObject link = configFor(c.data(), "connected");
        QVERIFY(!link.contains("availability"));
        QCOMPARE(link.value("availability_topic").toString(), QStringLiteral("decenza/availability"));

        // What those topics carry: retained whatever the retain setting, or the retained
        // will/exit "offline" is what Home Assistant reads on subscribing (every entity
        // unavailable on a tablet with retain off), and with the payloads the configs expect.
        settings.mqtt()->setMqttRetainMessages(false);
        c->m_scaleConnected = true;
        QList<MqttClient::Published> sent;
        c->m_publishRecorder = &sent;
        c->republishAll();
        const QHash<QString, QString> expected{
            {"decenza/availability", "online"},
            {"decenza/connected", "false"},          // no DE1 in this test
            {"decenza/scale_connected", temp.value("availability").toArray().at(1).toObject()
                                             .value("payload_available").toString()},
        };
        for (auto it = expected.cbegin(); it != expected.cend(); ++it) {
            const auto m = std::find_if(sent.cbegin(), sent.cend(),
                                        [&](const auto& p) { return p.topic == it.key(); });
            QVERIFY2(m != sent.cend(), qPrintable(it.key() + " not published"));
            QVERIFY2(m->retain, qPrintable(it.key() + " must be retained"));
            QCOMPARE(m->payload, it.value());
        }
    }

    void profileSelectListsTheInstalledTitles() {
        Settings settings;
        QScopedPointer<MqttClient> c(makeClient(settings));

        QVERIFY2(configFor(c.data(), "profile_select").isEmpty(),
                 "Home Assistant rejects a select with no options");

        c->setProfileTitles({QStringLiteral("D-Flow / Q"), QStringLiteral("Londinium")});
        const QJsonObject select = configFor(c.data(), "profile_select");
        QCOMPARE(select.value("options").toArray().size(), 2);
        QCOMPARE(select.value("command_topic").toString(), QStringLiteral("decenza/profile/select"));

        // The older text entity stays for existing users but is not offered to new ones.
        const QJsonObject text = configFor(c.data(), "profile");
        QVERIFY(text.contains("enabled_by_default"));
        QVERIFY(!text.value("enabled_by_default").toBool(true));
    }

    void upgradeKeepsTheHomeAssistantIdentityAndRenewsTheClientId() {
        // The old client ID built every unique_id, so it becomes the device ID; the client
        // ID itself is renewed, which also separates installs a backup gave the same ID.
        Settings settings;
        settings.mqtt()->setMqttClientId(QStringLiteral("decenza_localhost_45d999b4"));
        QScopedPointer<MqttClient> c(makeClient(settings));

        QCOMPARE(settings.mqtt()->mqttDeviceId(), QStringLiteral("decenza_localhost_45d999b4"));
        QVERIFY(settings.mqtt()->mqttClientId() != QStringLiteral("decenza_localhost_45d999b4"));
        QVERIFY2(!settings.mqtt()->mqttDiscoveryMigrated(), "an upgraded install has per-entity topics to move");
        QCOMPARE(configFor(c.data(), "temperature_head").value("unique_id").toString(),
                 QStringLiteral("de1_decenza_localhost_45d999b4_temp_head"));
    }

    void devicePayloadFollowsHomeAssistantsShape() {
        Settings settings;
        QScopedPointer<MqttClient> c(makeClient(settings));
        c->setProfileTitles({QStringLiteral("D-Flow / Q")});

        const QJsonObject payload = c->deviceDiscoveryPayload();
        QVERIFY(payload.value("device").toObject().contains("identifiers"));
        QVERIFY2(payload.value("origin").toObject().contains("name"), "origin is mandatory for device discovery");
        const QJsonObject components = payload.value("components").toObject();
        QCOMPARE(components.size(), c->discoveryEntries().size());
        for (auto it = components.begin(); it != components.end(); ++it) {
            const QJsonObject component = it.value().toObject();
            QVERIFY2(component.contains("platform") && component.contains("unique_id"), qPrintable(it.key()));
            QVERIFY2(!component.contains("device"), "device belongs at the root, once");
        }
        QVERIFY(c->deviceDiscoveryTopic().startsWith(QStringLiteral("homeassistant/device/decenza_")));
    }

    void migrationFollowsHomeAssistantsOrder() {
        Settings settings;
        settings.mqtt()->setMqttClientId(QStringLiteral("old_client"));   // an upgraded install
        settings.mqtt()->setMqttHomeAssistantDiscovery(true);
        QScopedPointer<MqttClient> c(makeClient(settings));
        QList<MqttClient::Published> sent;
        c->m_publishRecorder = &sent;

        c->publishHomeAssistantDiscovery();

        const QStringList legacy = MqttClient::legacyDiscoveryTopics();
        QCOMPARE(sent.size(), legacy.size() * 2 + 1);
        for (int i = 0; i < legacy.size(); ++i) {
            QCOMPARE(sent[i].topic, legacy[i]);
            QVERIFY(sent[i].payload.contains(QStringLiteral("migrate_discovery")));
            QVERIFY2(!sent[i].retain, "the migrate message is not retained");
        }
        QCOMPARE(sent[legacy.size()].topic, c->deviceDiscoveryTopic());
        for (int i = 0; i < legacy.size(); ++i) {
            const auto& clear = sent[legacy.size() + 1 + i];
            QCOMPARE(clear.topic, legacy[i]);
            QVERIFY(clear.payload.isEmpty() && clear.retain);
        }
        QVERIFY(settings.mqtt()->mqttDiscoveryMigrated());

        sent.clear();
        c->publishHomeAssistantDiscovery();
        QCOMPARE(sent.size(), 1);   // once migrated, only the device message
    }

    void categoryChangesReconcileManualDiscovery()
    {
        Settings settings;
        auto* mqtt = settings.mqtt();
        mqtt->setMqttHomeAssistantDiscovery(false);
        mqtt->setMqttRetainMessages(true);
        QList<MqttClient::Published> sent;
        QScopedPointer<MqttClient> c(makeClient(settings));
        c->m_publishRecorder = &sent;
        c->m_sessionUp = true;
        c->publishDiscovery();
        sent.clear();
        c->setProfileTitles({"Private"});
        QVERIFY(std::any_of(sent.cbegin(), sent.cend(), [&](const auto& msg) {
            return msg.topic == c->deviceDiscoveryTopic() && msg.payload.contains("Private");
        }));
        sent.clear();
        mqtt->setMqttCategories("battery");
        int announcements = 0;
        for (const auto& msg : sent) {
            if (msg.topic != c->deviceDiscoveryTopic()) continue;
            ++announcements;
            QVERIFY(msg.retain);
            QVERIFY(!msg.payload.contains("Private"));
            const auto components = QJsonDocument::fromJson(msg.payload.toUtf8()).object()["components"].toObject();
            QCOMPARE(components["profile_select"].toObject(), (QJsonObject{{"platform", "select"}}));
        }
        QCOMPARE(announcements, 1);
        QVERIFY(!mqtt->mqttHomeAssistantDiscovery());
        c->endSession();
        c->m_sessionUp = true;
        sent.clear();
        c->setProfileTitles({"Next"});
        c->setRecipeTitles({"Next recipe"});
        c->onMessageReceived("online", "homeassistant/status");
        QVERIFY(sent.isEmpty());
    }

    void invalidTopicStopsConnect()
    {
        Settings settings;
        settings.mqtt()->setMqttBrokerHost("127.0.0.1");
        settings.mqtt()->setMqttBaseTopic("invalid/#");
        QScopedPointer<MqttClient> c(makeClient(settings));
        QVERIFY(!c->connectToBroker());
        QVERIFY(!c->m_pendingSocket);
    }

    void aComponentThatLeavesIsSentOnceWithOnlyItsPlatform() {
        Settings settings;
        QScopedPointer<MqttClient> c(makeClient(settings));
        QList<MqttClient::Published> sent;
        c->m_publishRecorder = &sent;

        c->setProfileTitles({QStringLiteral("Londinium")});
        c->publishHomeAssistantDiscovery();
        c->setProfileTitles({});

        sent.clear();
        c->publishHomeAssistantDiscovery();
        QJsonObject select = QJsonDocument::fromJson(sent.last().payload.toUtf8())
                                 .object().value("components").toObject().value("profile_select").toObject();
        QCOMPARE(select, (QJsonObject{{"platform", "select"}}));

        sent.clear();
        c->publishHomeAssistantDiscovery();
        QVERIFY(!QJsonDocument::fromJson(sent.last().payload.toUtf8())
                     .object().value("components").toObject().contains("profile_select"));
    }

    void turningDiscoveryOffClearsOnlyThisDevice() {
        // Retained regardless of the retain setting: a non-retained empty payload leaves the
        // retained device message behind, and the device returns on the next restart.
        Settings settings;
        settings.mqtt()->setMqttHomeAssistantDiscovery(true);
        settings.mqtt()->setMqttRetainMessages(false);
        QScopedPointer<MqttClient> c(makeClient(settings));   // fresh install: migrated
        QList<MqttClient::Published> sent;
        c->m_publishRecorder = &sent;
        c->m_sessionUp = true;
        c->publishHomeAssistantDiscovery();
        sent.clear();

        settings.mqtt()->setMqttHomeAssistantDiscovery(false);

        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent[0].topic, c->deviceDiscoveryTopic());
        QVERIFY(sent[0].payload.isEmpty());
        QVERIFY(sent[0].retain);
        QCOMPARE(sent[0].qos, quint8(1));
        QVERIFY(settings.mqtt()->mqttPublishedDiscoveryComponents().isEmpty());
    }

    void newDeviceIdLeavesThePreviousIdentityAlone_data() {
        QTest::addColumn<bool>("automatic");
        QTest::newRow("automatic") << true;
        QTest::newRow("manual") << false;
    }

    void newDeviceIdLeavesThePreviousIdentityAlone() {
        QFETCH(bool, automatic);
        // Its use is a second install restored from the same backup: the previous identity
        // is the other install's, so nothing published under it may be cleared or migrated.
        Settings settings;
        settings.mqtt()->setMqttClientId(QStringLiteral("shared_with_the_tablet"));
        settings.mqtt()->setMqttHomeAssistantDiscovery(automatic);
        QScopedPointer<MqttClient> c(makeClient(settings));
        const QString previousTopic = c->deviceDiscoveryTopic();
        QList<MqttClient::Published> sent;
        c->m_publishRecorder = &sent;
        c->m_sessionUp = true;
        if (!automatic) {
            c->publishDiscovery();
            sent.clear();
        }

        c->newDeviceId();

        QVERIFY(settings.mqtt()->mqttDeviceId() != QStringLiteral("shared_with_the_tablet"));
        const QStringList legacy = MqttClient::legacyDiscoveryTopics();
        for (const auto& message : sent) {
            QVERIFY2(message.topic != previousTopic, "the shared device message must not be touched");
            QVERIFY2(!legacy.contains(message.topic), "the shared per-entity topics must not be touched");
        }
        QVERIFY(std::any_of(sent.cbegin(), sent.cend(),
                            [&](const auto& m) { return m.topic == c->deviceDiscoveryTopic(); }));
    }

    void recipeSelectListsRecipesAndSaysNoneWhenInactive() {
        Settings settings;
        QScopedPointer<MqttClient> c(makeClient(settings));
        QVERIFY2(configFor(c.data(), "recipe_select").isEmpty(), "no recipes, no select");

        c->setRecipeTitles({QStringLiteral("Morning Latte"), QStringLiteral("Cortado")});
        const QJsonObject select = configFor(c.data(), "recipe_select");
        QCOMPARE(select.value("options").toArray().size(), 2);
        QCOMPARE(select.value("command_topic").toString(), QStringLiteral("decenza/recipe/select"));

        // An MQTT select has no current option only when told "None".
        QList<MqttClient::Published> sent;
        c->m_publishRecorder = &sent;
        c->setActiveRecipe(QStringLiteral("Cortado"));
        c->setActiveRecipe(QString());
        QCOMPARE(sent.size(), 2);
        QCOMPARE(sent[0].payload, QStringLiteral("Cortado"));
        QCOMPARE(sent[1].payload, QStringLiteral("None"));
    }

    // ===== Last shot and shot events =====

    void writesThroughMqttSubscriptions()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("mqtt.db");
        ShotHistoryStorage history;
        QVERIFY(history.initialize(path));
        QVERIFY(withTempDb(path, "mqtt_seed", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("INSERT INTO shots(id,uuid,timestamp,profile_name,duration_seconds,beverage_type) "
                           "VALUES(1,'abc',123,'Brew',25,'espresso')"));
        }));

        QTcpServer broker;
        QVERIFY(broker.listen(QHostAddress::LocalHost));
        Settings settings;
        auto* mqtt = settings.mqtt();
        mqtt->setMqttBaseTopic("test");
        mqtt->setMqttBrokerHost("127.0.0.1");
        mqtt->setMqttBrokerPort(broker.serverPort());
        mqtt->setMqttAllowTare(true);
        mqtt->setMqttAllowFeedback(true);
        MockTransport transport;
        DE1Device device;
        device.setTransport(&transport);
        device.m_state = DE1::State::Idle;
        MockScaleDevice scale;
        scale.mockSetConnected(true);
        ScaleDeviceProxy proxy;
        MachineState state(&device);
        state.m_phase = MachineState::Phase::Ready;
        state.setScale(&scale);
        proxy.setTarget(&scale);
        QList<MqttClient::Published> sent;
        QScopedPointer<MqttClient> c(makeClient(settings, &device, &state));
        c->m_publishRecorder = &sent;
        c->bindScale(proxy);
        connect(c.data(), &MqttClient::feedbackRequested, &history, &ShotHistoryStorage::requestUpdateShotMetadataForRequest);
        connect(&history, &ShotHistoryStorage::shotMetadataUpdateRequestFinished, c.data(), &MqttClient::onFeedbackFinished);
        connect(c.data(), &MqttClient::brewSnapshotRequested, &history, &ShotHistoryStorage::requestBrewSnapshot);
        connect(&history, &ShotHistoryStorage::brewSnapshotReady, c.data(), &MqttClient::acceptBrewSnapshot);
        connect(&history, &ShotHistoryStorage::historyDataChanged, c.data(), &MqttClient::refreshBrews);

        // Only CONNECT and short SUBSCRIBEs go over loopback. Outbound application
        // publications use the recorder, so no external broker or upload service is involved.
        c->setCurrentProfile("Startup");
        c->setCurrentProfileFilename("startup");
        c->connectWithHost("127.0.0.1");
        QTRY_VERIFY(broker.hasPendingConnections());
        auto* peer = broker.nextPendingConnection();
        QTRY_VERIFY(peer->bytesAvailable() >= 2);
        QCOMPARE(peer->peek(1), QByteArray::fromHex("10"));
        const int connectSize = 2 + quint8(peer->peek(2).at(1));
        QTRY_VERIFY(peer->bytesAvailable() >= connectSize);
        peer->read(connectSize);
        peer->write(QByteArray::fromHex("20020000")); // CONNACK
        QTRY_VERIFY(!c->m_sessionSubscriptions.isEmpty());
        for (qsizetype i = 0; i < c->m_sessionSubscriptions.size(); ++i) {
            QTRY_VERIFY(peer->bytesAvailable() >= 2);
            QCOMPARE(peer->peek(1), QByteArray::fromHex("82"));
            const int size = 2 + quint8(peer->peek(2).at(1));
            QTRY_VERIFY(peer->bytesAvailable() >= size);
            const auto sub = peer->read(size);
            peer->write(QByteArray::fromHex("9003") + sub.mid(2, 2) + char(1)); // SUBACK
        }
        QTRY_VERIFY(c->isConnected());
        QTRY_VERIFY(c->m_targets.contains("abc"));
        QVERIFY(c->m_publishTimer.isActive());
        for (int ms : MqttServicePolicy::publishIntervals()) {
            mqtt->setMqttPublishInterval(ms);
            QCOMPARE(c->m_publishTimer.interval(), ms);
        }
        QMap<QString, QString> startup;
        for (const auto& msg : sent)
            startup.insert(msg.topic, msg.payload);
        QCOMPARE(startup.value("test/profile"), "Startup");
        QCOMPARE(startup.value("test/profile_filename"), "startup");

        // MQTT 3.1.1 QoS 1. Exercise Qt's RETAIN and DUP decoding as well as routing.
        auto publish = [peer](const QByteArray& topic, const QByteArray& data, int id, int flags) {
            QByteArray body;
            body += char(0);
            body += char(topic.size());
            body += topic;
            body += char(0);
            body += char(id);
            body += data;
            QByteArray frame(1, char(0x32 | flags));
            frame += char(body.size() < 128 ? body.size() : (body.size() % 128) | 128);
            if (body.size() >= 128) frame += char(body.size() / 128);
            peer->write(frame + body);
        };
        const auto token = c->m_tareToken.toUtf8();
        QVERIFY(!token.isEmpty());
        const auto revision = c->m_targets.value("abc").revision;
        const auto edit = QJsonDocument(QJsonObject{{"request_id", "a"}, {"shot_uuid", "abc"},
            {"revision", revision}, {"enjoyment", 91}, {"notes", "test notes"}}).toJson(QJsonDocument::Compact);
        publish("test/scale/tare", token, 1, 1);
        publish("test/scale/tare", token, 2, 8);
        publish("test/feedback/set", edit, 3, 1);
        publish("test/feedback/set", edit, 4, 8);
        QTRY_COMPARE(peer->bytesAvailable(), 16); // four PUBACKs
        peer->readAll();
        QCOMPARE(scale.tareCount(), 0);
        QVERIFY(c->m_recentRequests.isEmpty());

        publish("test/scale/tare", token, 5, 0);
        publish("test/scale/tare", token, 6, 0);
        publish("test/feedback/set", edit, 7, 0);
        publish("test/feedback/set", edit, 8, 0);
        QTRY_COMPARE(peer->bytesAvailable(), 16);
        QCOMPARE(scale.tareCount(), 1);
        QTRY_VERIFY(c->m_targets.contains("abc") && c->m_targets.value("abc").revision != revision);
        QStringList results;
        for (const auto& message : sent) {
            QVERIFY(!message.payload.contains("test notes"));
            if (message.topic == "test/feedback/result")
                results << QJsonDocument::fromJson(message.payload.toUtf8()).object()["status"].toString();
        }
        results.sort();
        QCOMPARE(results, QStringList({"duplicate", "saved"}));
        QVERIFY(withTempDb(path, "mqtt_check", [](QSqlDatabase& db) {
            QSqlQuery q(db);
            QVERIFY(q.exec("SELECT enjoyment, espresso_notes, visualizer_dirty_seq FROM shots WHERE id=1"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 91);
            QCOMPARE(q.value(1).toString(), "test notes");
            QCOMPARE(q.value(2).toInt(), 1);
        }));
        QTRY_COMPARE(c->m_activeSocket->bytesToWrite(), 0);
        sent.clear();
        mqtt->setMqttBaseTopic("next");
        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent.first().topic, "test/availability");
        QCOMPARE(sent.first().payload, "offline");
        QVERIFY(sent.first().retain);
    }

    void targetedFeedback()
    {
        Settings settings;
        settings.mqtt()->setMqttAllowFeedback(true);
        settings.mqtt()->setMqttCategories("lastShot");
        QList<MqttClient::Published> sent;
        QScopedPointer<MqttClient> c(makeClient(settings));
        c->m_publishRecorder = &sent;
        c->m_sessionUp = true;
        QSignalSpy writes(c.data(), &MqttClient::feedbackRequested);
        BrewSummary shot;
        shot.id = 42;
        shot.feedback = {"abc", "local-only"};
        auto older = shot;
        older.id = 41;
        older.feedback.uuid = "older";
        c->refreshBrews();
        c->acceptBrewSnapshot(c->m_brewRequest, true, {shot, {shot, older}});
        QVERIFY(!configFor(c.data(), "feedback_targets").isEmpty());
        const auto targets = QJsonDocument::fromJson(c->m_dashboard.value("feedback/targets").toUtf8())
                                 .object()["shots"].toArray();
        QCOMPARE(targets.size(), 1);
        auto request = targets.first().toObject();
        QCOMPARE(request.take("shot_id").toString(), "42");
        request["request_id"] = "edit-1";
        auto send = [&](bool retained = false, bool duplicate = false) {
            c->handleWrite("feedback/set", QJsonDocument(request).toJson(), retained, duplicate);
        };
        auto status = [&]() {
            return QJsonDocument::fromJson(sent.last().payload.toUtf8()).object()["status"].toString();
        };
        auto expectReply = [&](const QString& expected) {
            const auto before = sent.size();
            send();
            QCOMPARE(sent.size(), before + 1);
            QCOMPARE(sent.last().topic, "decenza/feedback/result");
            const auto reply = QJsonDocument::fromJson(sent.last().payload.toUtf8()).object();
            QCOMPARE(reply["request_id"].toString(), request["request_id"].toString());
            QCOMPARE(status(), expected);
        };
        expectReply("invalid");
        request["notes"] = QString(513, QChar(0xe9));
        expectReply("invalid");
        request["notes"] = "private notes";
        for (const auto& value : QJsonArray{-1, 101, 1.2, "80", true}) {
            request["enjoyment"] = value;
            expectReply("invalid");
        }
        request["enjoyment"] = 0;
        request["profile"] = "forbidden";
        expectReply("invalid");
        request.remove("profile");
        const auto beforeIgnored = sent.size();
        send(true);
        send(false, true);
        QCOMPARE(sent.size(), beforeIgnored);
        QCOMPARE(writes.size(), 0);
        send();
        QCOMPARE(writes.size(), 1);
        QCOMPARE(writes.first().at(1).toLongLong(), 42);
        QCOMPARE(writes.first().at(2).toMap().value("espressoNotes").toString(), "private notes");
        expectReply("duplicate");
        request["request_id"] = "edit-2";
        expectReply("busy");
        const auto beforeFinish = sent.size();
        c->onFeedbackFinished("unrelated", 42, true, {});
        QCOMPARE(sent.size(), beforeFinish);
        c->onFeedbackFinished(writes.first().at(0).toString(), 42, true, {});
        QCOMPARE(sent.size(), beforeFinish + 1);
        QCOMPARE(status(), "saved");
        QVERIFY(!sent.last().retain);
        send();
        QCOMPARE(status(), "stale");
        settings.mqtt()->setMqttCategories("machine");
        QVERIFY(configFor(c.data(), "feedback_targets").isEmpty());
        send();
        QCOMPARE(writes.size(), 1);
        bool cleared = false;
        for (const auto& msg : sent) {
            QVERIFY(!msg.payload.contains("private notes") && !msg.payload.contains("local-only"));
            if (msg.topic.endsWith("/feedback/targets") && msg.retain && msg.payload.isEmpty())
                cleared = true;
        }
        QVERIFY(cleared);
    }

    void tareRequiresFreshEligiblePress()
    {
        Settings settings;
        settings.mqtt()->setMqttAllowTare(true);
        settings.mqtt()->setMqttRetainMessages(false);
        MockTransport transport;
        DE1Device device;
        device.setTransport(&transport);
        device.m_state = DE1::State::Idle;
        MockScaleDevice first, replacement;
        first.mockSetConnected(true);
        replacement.mockSetConnected(true);
        ScaleDeviceProxy proxy;
        MachineState state(&device);
        state.m_phase = MachineState::Phase::Ready;
        state.setScale(&first);
        proxy.setTarget(&first);
        QList<MqttClient::Published> sent;
        QScopedPointer<MqttClient> c(makeClient(settings, &device, &state));
        c->m_publishRecorder = &sent;
        c->m_sessionUp = true;
        c->bindScale(proxy);
        auto token = [&] { return configFor(c.data(), "tare")["payload_press"].toString().toUtf8(); };
        const auto old = token();
        QVERIFY(!old.isEmpty() && old != "None");
        QVERIFY(std::any_of(sent.cbegin(), sent.cend(), [&](const auto& msg) {
            return msg.topic.endsWith("/scale/tare_token") && msg.retain && msg.payload.toUtf8() == old;
        }));
        c->handleWrite("scale/tare", old, true, false);
        c->handleWrite("scale/tare", old, false, true);
        QCOMPARE(first.tareCount(), 0);
        state.m_phase = MachineState::Phase::Pouring;
        c->onPhaseChanged();
        c->handleWrite("scale/tare", old, false, false);
        QCOMPARE(first.tareCount(), 0);
        state.m_phase = MachineState::Phase::Idle;
        c->onPhaseChanged();
        const auto beforeSwap = token();
        state.setScale(&replacement);
        proxy.setTarget(&replacement);
        c->handleWrite("scale/tare", beforeSwap, false, false);
        const auto beforeReconnect = token();
        c->endSession();
        c->m_sessionUp = true;
        c->refreshTare();
        c->handleWrite("scale/tare", beforeReconnect, false, false);
        QCOMPARE(replacement.tareCount(), 0);
        settings.mqtt()->setMqttHomeAssistantDiscovery(false);
        c->publishDiscovery();
        const auto current = token();
        sent.clear();
        c->handleWrite("scale/tare", current, false, false);
        QVERIFY(token() != current);
        QVERIFY(std::any_of(sent.cbegin(), sent.cend(), [&](const auto& msg) {
            if (msg.topic != c->deviceDiscoveryTopic()) return false;
            const auto components = QJsonDocument::fromJson(msg.payload.toUtf8()).object()["components"].toObject();
            return components["tare"].toObject()["payload_press"].toString().toUtf8() == token();
        }));
        c->handleWrite("scale/tare", current, false, false);
        QCOMPARE(replacement.tareCount(), 1);
        replacement.markExpectedDisconnect();
        replacement.mockSetConnected(false);
        QCOMPARE(token(), "None");
        replacement.setIsFlowScale(true);
        replacement.mockSetConnected(true);
        QCOMPARE(token(), "None");
        settings.mqtt()->setMqttAllowTare(false);
        c->clearExcludedState();
        QVERIFY(configFor(c.data(), "tare").isEmpty());
        QVERIFY(std::any_of(sent.cbegin(), sent.cend(), [](const auto& msg) {
            return msg.topic.endsWith("/scale/tare_token") && msg.retain && msg.payload.isEmpty();
        }));
    }

    void writePermissionsAreIndependent()
    {
        Settings settings;
        auto* mqtt = settings.mqtt();
        mqtt->setMqttCategories(MqttPublishing::keys().join(','));
        QVERIFY(!mqtt->mqttQuietIdle() && !mqtt->mqttAllowTare() && !mqtt->mqttAllowFeedback());
        mqtt->setMqttAllowTare(true);
        QVERIFY(!mqtt->mqttAllowFeedback());
        mqtt->setMqttAllowFeedback(true);
        mqtt->setMqttQuietIdle(true);
        SettingsMqtt reloaded;
        QVERIFY(reloaded.mqttQuietIdle() && reloaded.mqttAllowTare() && reloaded.mqttAllowFeedback());
    }

    void idleTelemetryTrace()
    {
        Settings settings;
        DE1Device device;
        device.m_simulationMode = true;
        device.m_state = DE1::State::Idle;
        MockScaleDevice scale;
        scale.mockSetConnected(true);
        MachineState state(&device);
        state.setScale(&scale);
        state.m_phase = MachineState::Phase::Ready;
        QList<MqttClient::Published> sent;
        QScopedPointer<MqttClient> c(makeClient(settings, &device, &state));
        c->m_publishRecorder = &sent;
        c->m_sessionUp = true;
        auto trace = [&] {
            sent.clear();
            for (int i = 0; i < 60; ++i) {
                scale.mockSetWeight(10.0 + (i % 4) * 0.1);
                c->onPublishTimerTick();
            }
            QHash<QString, QString> previous;
            int changes = 0;
            for (const auto& msg : sent) {
                if (previous.value(msg.topic) != msg.payload) ++changes;
                previous.insert(msg.topic, msg.payload);
            }
            return changes;
        };
        QCOMPARE(trace(), 67);
        QCOMPARE(sent.size(), 480);
        settings.mqtt()->setMqttQuietIdle(true);
        QCOMPARE(trace(), 8);
        QCOMPARE(sent.size(), 8);
        scale.mockSetWeight(10.5);
        c->onPublishTimerTick();
        QCOMPARE(sent.size(), 9);
        QCOMPARE(sent.last().payload, "10.5");
        for (int interval : MqttServicePolicy::publishIntervals()) {
            settings.mqtt()->setMqttPublishInterval(interval);
            state.m_phase = MachineState::Phase::Pouring;
            c->onPhaseChanged();
            trace();
            QCOMPARE(sent.size(), 480);
            state.m_phase = MachineState::Phase::Ready;
            c->onPhaseChanged();
            QCOMPARE(trace(), 8);
            sent.clear();
            c->republishAll();
            QVERIFY(std::any_of(sent.cbegin(), sent.cend(), [](const auto& m) {
                return m.topic.endsWith("/weight");
            }));
        }
    }

    void categoriesControlDiscoveryStateAndCleanup()
    {
        Settings settings;
        auto* mqtt = settings.mqtt();
        mqtt->setMqttBaseTopic("kitchen/de1");
        QList<MqttClient::Published> sent;
        QScopedPointer<MqttClient> c(makeClient(settings));
        c->m_publishRecorder = &sent;
        c->m_sessionUp = true;
        QVERIFY(configFor(c.data(), "coffee_bean").isEmpty());
        QVERIFY(configFor(c.data(), "recent_brews").isEmpty());
        QVERIFY(configFor(c.data(), "visualizer_linked").isEmpty());
        QVERIFY(!configFor(c.data(), "tablet_battery").isEmpty());
        BrewSummary a;
        a.id = 12;
        a.visualizerUrl = "https://visualizer.coffee/shots/00000000-0000-4000-8000-000000000012";
        mqtt->setMqttCategories(MqttPublishing::keys().join(','));
        c->acceptBrewSnapshot(c->m_brewRequest, true, {a, {a}});
        QVERIFY(c->m_dashboard.value("recent_brews").contains(a.visualizerUrl));
        QVERIFY(!configFor(c.data(), "coffee_bean").isEmpty());
        c->onVisualizerLinkChanged(a.id, a.visualizerUrl);
        const auto stale = c->m_brewRequest;
        sent.clear();
        mqtt->setMqttCategories("brews");
        c->acceptBrewSnapshot(stale, true, {a, {a}});
        c->acceptBrewSnapshot(c->m_brewRequest, true, {a, {a}});
        QSet<QString> cleared;
        QJsonObject components;
        for (const auto& message : sent) {
            QVERIFY(!message.payload.contains(a.visualizerUrl));
            QVERIFY(!message.topic.contains("/event/"));
            if (message.topic == c->deviceDiscoveryTopic()) {
                components = QJsonDocument::fromJson(message.payload.toUtf8()).object()["components"].toObject();
            } else if (message.payload.isEmpty()) {
                QVERIFY(message.retain);
                QCOMPARE(message.qos, 1);
                QVERIFY(message.topic.startsWith("kitchen/de1/"));
                cleared.insert(message.topic);
            }
        }
        for (const auto& suffix : {"last_shot", "coffee", "tablet/battery", "profile", "recent_brews",
                                   "last_shot_visualizer", "temperature/head", "weight", "state"})
            QVERIFY2(cleared.contains(c->topicPath(suffix)), suffix);
        QVERIFY(!cleared.contains(c->topicPath("connected")));
        QVERIFY(!cleared.contains(c->topicPath("command")));
        QCOMPARE(components["coffee_bean"].toObject(), (QJsonObject{{"platform", "sensor"}}));
        QVERIFY(components["recent_brews"].toObject().contains("unique_id"));
        QVERIFY(components["stop"].toObject().contains("unique_id"));
        QVERIFY(c->m_dashboard.value("recent_brews").contains("shot_id"));
        QVERIFY(!c->m_dashboard.value("recent_brews").contains("visualizer_url"));
        sent.clear();
        c->setTabletBattery(31, 0);
        c->setActiveRecipe("Hidden");
        c->onEspressoCycleStarted(false);
        c->onShotPersisted(21, 33);
        c->onVisualizerLinkChanged(a.id, a.visualizerUrl);
        c->publishStateValue("pressure", "8");
        QVERIFY(sent.isEmpty());
        mqtt->setMqttCategories("events,battery");
        QCOMPARE(c->m_dashboard.value("tablet/battery"), "31");
        for (const auto& message : sent)
            QVERIFY(!message.topic.contains("/event/"));
    }

    void disabledRetentionRemovesOldDiscoveryBeforeReplacement()
    {
        Settings settings;
        auto* mqtt = settings.mqtt();
        mqtt->setMqttRetainMessages(true);
        QList<MqttClient::Published> sent;
        QScopedPointer<MqttClient> c(makeClient(settings));
        c->m_publishRecorder = &sent;
        c->m_sessionUp = true;
        c->publishHomeAssistantDiscovery();
        sent.clear();
        mqtt->setMqttRetainMessages(false);
        mqtt->setMqttCategories("battery");
        int updates = 0;
        for (const auto& message : sent) {
            if (message.topic != c->deviceDiscoveryTopic()) continue;
            QCOMPARE(message.retain, updates == 0);
            QCOMPARE(message.payload.isEmpty(), updates == 0);
            ++updates;
        }
        QCOMPARE(updates, 2);
    }

    void offlineCategoryEditsClearEvenWithoutRetentionOrDiscovery()
    {
        Settings settings;
        auto* mqtt = settings.mqtt();
        mqtt->setMqttCategories("coffee");
        mqtt->setMqttRetainMessages(false);
        mqtt->setMqttHomeAssistantDiscovery(false);
        QList<MqttClient::Published> sent;
        QScopedPointer<MqttClient> c(makeClient(settings));
        c->m_publishRecorder = &sent;
        mqtt->setMqttCategories("");
        QVERIFY(sent.isEmpty());
        c->m_sessionUp = true;
        c->clearExcludedState();
        c->republishAll();
        QVERIFY(!c->m_readingBrews);
        bool coffeeCleared = false;
        for (const auto& message : sent) {
            if (message.topic == "decenza/coffee")
                coffeeCleared = message.payload.isEmpty() && message.retain;
            if (!message.payload.isEmpty())
                QVERIFY(message.topic.endsWith("connected") || message.topic.endsWith("availability"));
        }
        QVERIFY(coffeeCleared);
    }

    void delayedLinkStaysWithItsBrew()
    {
        Settings settings;
        settings.mqtt()->setMqttCategories(MqttPublishing::keys().join(','));
        QScopedPointer<MqttClient> c(makeClient(settings));
        QList<MqttClient::Published> sent;
        c->m_publishRecorder = &sent;
        c->m_sessionUp = true;
        QSignalSpy reads(c.data(), &MqttClient::brewSnapshotRequested);
        BrewSummary a;
        a.id = 41;
        a.startEpochSec = 1790000000;
        a.durationSec = 28.04;
        a.doseG = 18;
        a.yieldG = 36;
        a.visualizerUrl = "https://visualizer.coffee/shots/298fbba1-ac7a-49eb-b293-b0620e99dca6";
        BrewSummary b;
        b.id = 42;
        b.startEpochSec = a.startEpochSec + 60;
        c->refreshBrews();
        c->refreshBrews();
        c->onVisualizerLinkChanged(a.id, a.visualizerUrl);
        QCOMPARE(reads.size(), 1);
        c->acceptBrewSnapshot(1, true, {a, {a}});
        QCOMPARE(reads.size(), 2);
        c->acceptBrewSnapshot(1, true, {});
        QVERIFY(sent.isEmpty());
        c->acceptBrewSnapshot(2, true, {b, {b, a}});
        const auto json = [&](const QString& key) {
            return QJsonDocument::fromJson(c->m_dashboard.value(key).toUtf8()).object();
        };
        const auto rows = json("recent_brews")["shots"].toArray();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.first().toObject()["shot_id"].toString(), "42");
        QVERIFY(!rows.first().toObject().contains("ratio"));
        const auto older = rows.last().toObject();
        QCOMPARE(older["ratio"].toDouble(), 2.0);
        QCOMPARE(older["duration_s"].toDouble(), 28.0);
        QCOMPARE(older["visualizer_url"].toString(), a.visualizerUrl);
        QVERIFY(!older.contains("notes") && !older.contains("curves"));
        QVERIFY(!json("last_shot_visualizer").contains("visualizer_url"));
        int events = 0;
        for (const auto& message : sent) {
            if (!message.topic.contains("/event/")) continue;
            ++events;
            QCOMPARE(message.topic, "decenza/event/visualizer");
            QVERIFY(!message.retain);
            QCOMPARE(QJsonDocument::fromJson(message.payload.toUtf8()).object()["shot_id"].toString(), "41");
        }
        QCOMPARE(events, 1);
        sent.clear();
        c->refreshBrews();
        c->acceptBrewSnapshot(3, false, {});
        QVERIFY(sent.isEmpty());
        QCOMPARE(json("recent_brews")["shots"].toArray(), rows);
        c->refreshBrews();
        c->acceptBrewSnapshot(4, true, {a, {a}});
        QCOMPARE(json("last_shot_visualizer")["visualizer_url"].toString(), a.visualizerUrl);
        a.visualizerUrl += "?token=private";
        c->onVisualizerLinkChanged(a.id, a.visualizerUrl);
        c->acceptBrewSnapshot(5, true, {a, {a}});
        QVERIFY(!json("last_shot_visualizer").contains("visualizer_url"));
        c->refreshBrews();
        c->acceptBrewSnapshot(6, true, {});
        QVERIFY(json("recent_brews")["shots"].toArray().isEmpty());
        for (const auto& message : sent)
            QVERIFY(!message.topic.contains("/event/") && !message.payload.contains("private"));
    }

    void dashboardRecovery()
    {
        for (bool retain : {false, true}) {
            Settings settings;
            settings.mqtt()->setMqttCategories(MqttPublishing::keys().join(','));
            settings.mqtt()->setMqttRetainMessages(retain);
            settings.mqtt()->setMqttHomeAssistantDiscovery(false);
            QScopedPointer<MqttClient> c(makeClient(settings));
            QList<MqttClient::Published> sent;
            c->m_publishRecorder = &sent;
            connect(c.data(), &MqttClient::brewSnapshotRequested, this, [&](quint64 request) {
                c->acceptBrewSnapshot(request, true, {});
            });
            c->m_sessionUp = true;
            c->republishAll();
            for (int pass = 0; pass < 3; ++pass) {
                for (const auto& topic : {"coffee", "tablet/battery", "tablet/charging", "scale/battery",
                                          "recent_brews", "last_shot_visualizer"}) {
                    const auto found = std::find_if(sent.cbegin(), sent.cend(), [&](const auto& m) {
                        return m.topic == c->topicPath(topic);
                    });
                    QVERIFY2(found != sent.cend(), topic);
                    QCOMPARE(found->retain, retain);
                }
                for (const auto& message : sent)
                    QVERIFY(!message.topic.contains("/event/"));
                sent.clear();
                if (pass == 0) {
                    settings.mqtt()->setMqttHomeAssistantDiscovery(true);
                    sent.clear();
                    c->onMessageReceived("online", "homeassistant/status");
                } else if (pass == 1) {
                    c->endSession();
                    c->m_sessionUp = true;
                    c->republishAll();
                }
            }
            QCOMPARE(configFor(c.data(), "recent_brews")["json_attributes_topic"].toString(),
                     "decenza/recent_brews");
        }
    }

    void measuredBatteriesAndCoffee()
    {
        Settings settings;
        settings.mqtt()->setMqttCategories(MqttPublishing::keys().join(','));
        QScopedPointer<MqttClient> c(makeClient(settings));
        QList<MqttClient::Published> sent;
        c->m_publishRecorder = &sent;
        c->m_sessionUp = true;
        c->republishAll();
        const auto& state = c->m_dashboard;
        QCOMPARE(state.value("tablet/battery"), "None");
        QCOMPARE(state.value("tablet/charging"), "None");
        c->setTabletBattery(0, 1);
        QCOMPARE(state.value("tablet/battery"), "0");
        QCOMPARE(state.value("tablet/charging"), "true");
        c->setTabletBattery(100, 0);
        QCOMPARE(state.value("tablet/charging"), "false");
        struct Scale : MockScaleDevice { using ScaleDevice::setBatteryLevel; };
        Scale first, replacement, flow;
        ScaleDeviceProxy proxy;
        c->bindScale(proxy);
        first.mockSetConnected(true);
        first.setBatteryLevel(45);
        proxy.setTarget(&first);
        QCOMPARE(state.value("scale/battery"), "45");
        first.markExpectedDisconnect();
        first.mockSetConnected(false);
        QCOMPARE(state.value("scale/battery"), "None");
        replacement.mockSetConnected(true);
        proxy.setTarget(&replacement);
        first.setBatteryLevel(23);
        QCOMPARE(state.value("scale/battery"), "None");
        replacement.setBatteryLevel(31);
        QCOMPARE(state.value("scale/battery"), "31");
        flow.setIsFlowScale(true);
        flow.mockSetConnected(true);
        flow.setBatteryLevel(88);
        proxy.setTarget(&flow);
        QVERIFY(!c->m_scaleConnected);
        QCOMPARE(state.value("scale/battery"), "None");
        QCOMPARE(configFor(c.data(), "scale_battery")["availability"].toArray().size(), 2);
        QVERIFY(!configFor(c.data(), "tablet_battery").contains("availability"));

        const auto coffee = [&] { return QJsonDocument::fromJson(state.value("coffee").toUtf8()).object(); };
        auto* dye = settings.dye();
        dye->setDyeBeanType("Washed");
        c->setActiveRecipe("Morning");
        dye->setDyeBeanType("Natural");
        dye->setDyeBeanWeight(18.5);
        dye->setDyeGrinderSetting("3.2a");
        QCOMPARE(coffee()["bean"].toString(), "Natural");
        QCOMPARE(coffee()["dose_g"].toDouble(), 18.5);
        QCOMPARE(coffee()["grinder_setting"].toString(), "3.2a");
        dye->setDyeBeanType({});
        dye->setDyeBeanWeight(0);
        QVERIFY(!coffee().contains("bean") && !coffee().contains("dose_g"));
        int targets = 0;
        for (const auto& entry : c->discoveryEntries())
            targets += entry.config.value("state_topic").toString() == "decenza/target_weight";
        QCOMPARE(targets, 1);
        QSignalSpy reads(c.data(), &MqttClient::brewSnapshotRequested);
        c->acceptBrewSnapshot(c->m_brewRequest, true, {});
        sent.clear();
        c->onPublishTimerTick();
        QCOMPARE(reads.size(), 0);
        QVERIFY(sent.isEmpty());
    }

    void lastShotOmitsWhatTheShotDoesNotHave() {
        MqttClient::LastShot noScale;
        noScale.startEpochSec = 1790000000;
        noScale.durationSec = 28.04;
        noScale.doseG = 18.0;
        noScale.profile = QStringLiteral("D-Flow / Q");
        const QJsonObject summary = MqttClient::lastShotSummary(noScale);
        QVERIFY2(!summary.contains("yield_g") && !summary.contains("ratio"),
                 "a 0 g yield would read as a measurement");
        QCOMPARE(summary.value("duration_s").toDouble(), 28.0);
        QVERIFY(summary.value("finished_at").toString().contains('T'));

        MqttClient::LastShot full = noScale;
        full.yieldG = 36.0;
        QCOMPARE(MqttClient::lastShotSummary(full).value("ratio").toDouble(), 2.0);
    }

    void eachEspressoGetsAtMostOneOutcomeAndMaintenanceNone() {
        Settings settings;
        settings.mqtt()->setMqttRetainMessages(true);
        QScopedPointer<MqttClient> c(makeClient(settings));
        QList<MqttClient::Published> sent;
        c->m_publishRecorder = &sent;

        c->onEspressoCycleStarted(false);
        c->onShotPersisted(28.0, 36.0);
        c->onShotNotSaved();               // must not add an aborted to a finished shot
        c->onEspressoCycleStarted(false);
        c->onShotNotSaved();
        c->onEspressoCycleStarted(true);   // cleaning profile
        c->onShotPersisted(10.0, 0.0);

        QStringList events;
        for (const auto& m : sent) {
            QCOMPARE(m.topic, QStringLiteral("decenza/event/shot"));
            // A retained event would fire automations again on every Home Assistant restart.
            QVERIFY2(!m.retain, "events are never retained, whatever the setting");
            events << QJsonDocument::fromJson(m.payload.toUtf8()).object().value("event_type").toString();
        }
        QCOMPARE(events, (QStringList{"started", "finished", "started", "aborted"}));
    }

    // ===== Remote stop =====

    void stopActsOnlyDuringBeverageAndRinsePhases() {
        Settings settings;
        DE1Device device;
        device.m_simulationMode = true;    // isConnected() -> true
        MachineState state(&device);
        QScopedPointer<MqttClient> c(makeClient(settings, &device, &state));
        QSignalSpy stops(c.data(), &MqttClient::stopRequested);

        using Phase = MachineState::Phase;
        const QList<Phase> allowed{Phase::EspressoPreheating, Phase::Preinfusion, Phase::Pouring,
                                   Phase::Ending, Phase::Steaming, Phase::HotWater, Phase::Flushing};
        for (auto phase : allowed) {
            state.m_phase = phase;
            c->handleCommand(QStringLiteral("stop"));
        }
        QCOMPARE(stops.count(), allowed.size());

        for (auto phase : {Phase::Cleaning, Phase::Descaling, Phase::Idle, Phase::Sleep}) {
            state.m_phase = phase;
            c->handleCommand(QStringLiteral("stop"));
        }
        state.m_phase = Phase::Pouring;
        device.m_simulationMode = false;   // DE1 gone: nothing to stop
        c->handleCommand(QStringLiteral("stop"));
        QCOMPARE(stops.count(), allowed.size());
    }
};

QTEST_MAIN(tst_MqttClient)
#include "tst_mqttclient.moc"
