#include <QtTest>

#include "../src/remote/mqttservicepolicy.h"

class MqttServicePolicyTest final : public QObject
{
    Q_OBJECT
private slots:
    void init() { QTest::failOnWarning(); }

    void rejectsUnknownPreferences()
    {
        QVERIFY(MqttServicePolicy::validPreferenceValue("mqttCategories", QStringLiteral("coffee,brews")));
        QVERIFY(MqttServicePolicy::validPreferenceValue("mqttCategories", QStringLiteral("")));
        QVERIFY(!MqttServicePolicy::validPreferenceValue("mqttCategories", QStringLiteral("coffee,coffee")));
        QVERIFY(!MqttServicePolicy::validPreferenceValue("mqttCategories", QStringLiteral("arbitrary")));
        QVERIFY(!MqttServicePolicy::validPreferenceValue("mqttCategories", 1));
        QVERIFY(!MqttServicePolicy::supportedPreference(QStringLiteral("mqttPasswordConfigured")));
        QVERIFY(!MqttServicePolicy::validPreferenceValue(QStringLiteral("arbitrary"), true));
    }

    void validatesTypesAndRanges()
    {
        QVERIFY(MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttEnabled"), true));
        QVERIFY(!MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttEnabled"), 1));
        QVERIFY(MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttBrokerPort"), 65535));
        // A whole number from JSON is a qlonglong.
        QVERIFY(MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttBrokerPort"), 8883LL));
        QVERIFY(!MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttBrokerPort"), 65536));
        QVERIFY(MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttPublishInterval"), 5000));
        QVERIFY(!MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttPublishInterval"), 750));
        QVERIFY(!MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttPassword"), 15));
    }

    void validatesBaseTopic()
    {
        QVERIFY(MqttServicePolicy::validPreferenceValue("mqttBaseTopic", QStringLiteral("home/de1")));
        for (const auto& topic : {QStringLiteral("a/+"), QStringLiteral("a/#"), QStringLiteral("a\0b")})
            QVERIFY(!MqttServicePolicy::validPreferenceValue("mqttBaseTopic", topic));
    }

    void enforcesStringLimitsAndClientId()
    {
        QVERIFY(MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttBrokerHost"), QString()));
        QVERIFY(!MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttClientId"), QStringLiteral("  ")));
        QVERIFY(!MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttUsername"), QString(257, QLatin1Char('x'))));
        QVERIFY(MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttCaCertificate"), QString(65536, QLatin1Char('x'))));
        QVERIFY(!MqttServicePolicy::validPreferenceValue(QStringLiteral("mqttCaCertificate"), QString(65537, QLatin1Char('x'))));
    }
};

QTEST_GUILESS_MAIN(MqttServicePolicyTest)
#include "tst_mqttservicepolicy.moc"
