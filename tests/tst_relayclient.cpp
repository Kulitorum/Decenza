#include <QtTest>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QWebSocket>
#include <QWebSocketServer>

#include "ble/de1device.h"
#include "core/settings.h"
#include "core/settings_app.h"
#include "network/relayclient.h"

// RelayClient against a local stand-in for wss://ws.decenza.coffee. The relay
// announces how many phones (controllers) watch the tablet; with none, the
// tablet pushes only isAwake changes, which the relay needs for the wake/sleep
// notification. A relay that never announces keeps the old 5 s push.
class tst_RelayClient : public QObject {
    Q_OBJECT

private:
    struct Fixture {
        QWebSocketServer server{QStringLiteral("FakeRelay"), QWebSocketServer::NonSecureMode};
        QPointer<QWebSocket> peer;
        QStringList actions;
        Settings settings;
        DE1Device device;
        RelayClient client{&device, nullptr, &settings};

        int count(const QString& action) const { return int(actions.count(action)); }

        void send(const QJsonObject& msg)
        {
            peer->sendTextMessage(QString::fromUtf8(QJsonDocument(msg).toJson(QJsonDocument::Compact)));
        }

        void sendCommand(const QString& command)
        {
            send({{"type", "relay_command"}, {"command_id", "c1"}, {"command", command}});
        }
    };

    // Connects and waits for the register message and the initial push.
    static bool start(Fixture& f)
    {
        if (!f.server.listen(QHostAddress::LocalHost, 0))
            return false;
        QObject::connect(&f.server, &QWebSocketServer::newConnection, &f.server, [&f]() {
            f.peer = f.server.nextPendingConnection();
            f.peer->setParent(&f.server);
            QObject::connect(f.peer, &QWebSocket::textMessageReceived, &f.server,
                             [&f](const QString& text) {
                f.actions << QJsonDocument::fromJson(text.toUtf8()).object()["action"].toString();
            });
        });
        f.client.m_relayUrl = QUrl(QStringLiteral("ws://127.0.0.1:%1").arg(f.server.serverPort()));
        f.settings.app()->setPocketPairingToken(QStringLiteral("token"));
        f.device.m_simulationMode = true;  // isConnected() -> true; starts asleep
        f.client.setEnabled(true);
        return QTest::qWaitFor([&f]() { return f.count("status_push") == 1; }, 5000)
            && f.count("register") == 1;
    }

private slots:
    void init() { QTest::failOnWarning(); }

    void legacyRelayKeepsPushing()
    {
        Fixture f;
        QVERIFY(start(f));
        QVERIFY(f.client.m_statusPushTimer.isActive());

        f.sendCommand(QStringLiteral("status"));
        QTRY_COMPARE(f.count("command_response"), 1);
        QCOMPARE(f.count("status_push"), 2);
    }

    void noControllersSuppressesPush()
    {
        Fixture f;
        QVERIFY(start(f));

        f.send({{"type", "controllers"}, {"count", 0}});
        f.sendCommand(QStringLiteral("status"));
        // Messages arrive in order, and a push from the command precedes its response.
        QTRY_COMPARE(f.count("command_response"), 1);
        QCOMPARE(f.count("status_push"), 1);
        QVERIFY(!f.client.m_statusPushTimer.isActive());
    }

    void wakeChangeStillPushedUnwatched()
    {
        Fixture f;
        QVERIFY(start(f));
        f.send({{"type", "controllers"}, {"count", 0}});
        f.sendCommand(QStringLiteral("status"));
        QTRY_COMPARE(f.count("command_response"), 1);

        f.device.setSimulatedState(DE1::State::Idle, DE1::SubState::Ready);
        QTRY_COMPARE(f.count("status_push"), 2);

        // Still awake: a state change that does not flip isAwake stays local.
        f.device.setSimulatedState(DE1::State::Espresso, DE1::SubState::Ready);
        f.sendCommand(QStringLiteral("stop_remote"));
        QTRY_COMPARE(f.count("command_response"), 2);
        QCOMPARE(f.count("status_push"), 2);
    }

    void firstControllerPushesAtOnce()
    {
        Fixture f;
        QVERIFY(start(f));

        f.send({{"type", "controllers"}, {"count", 0}});
        f.send({{"type", "controllers"}, {"count", 1}});
        QTRY_COMPARE(f.count("status_push"), 2);
        QVERIFY(f.client.m_statusPushTimer.isActive());

        // A second phone joining does not re-send unchanged status.
        f.send({{"type", "controllers"}, {"count", 2}});
        f.sendCommand(QStringLiteral("stop_remote"));
        QTRY_COMPARE(f.count("command_response"), 1);
        QCOMPARE(f.count("status_push"), 2);
    }
};

QTEST_GUILESS_MAIN(tst_RelayClient)
#include "tst_relayclient.moc"
