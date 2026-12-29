#include "mqttservicepolicy.h"
#include "core/settings_mqtt.h"

// Interactive edits from the app, browser and authorized MCP writers reuse the
// saved credentials even when the destination changes. Backup imports retain
// their independent protection against redirecting a password omitted from a backup.
bool MqttServicePolicy::applyPreference(SettingsMqtt& mqtt, const QVariantMap& arguments, QString* reason)
{
    const QVariant key = arguments.value(QStringLiteral("name"));
    const QString name = key.toString();
    for (auto it = arguments.cbegin(); it != arguments.cend(); ++it) {
        if (it.key() != "name" && it.key() != "value"
            && !(it.key() == "recommendedPort" && name == "mqttUseTls")) {
            *reason = QStringLiteral("invalidArguments");
            return false;
        }
    }
    if (key.metaType().id() != QMetaType::QString) {
        *reason = QStringLiteral("invalidValue");
        return false;
    }
    if (!supportedPreference(name)) {
        *reason = QStringLiteral("invalidPreference");
        return false;
    }
    const QVariant value = arguments.value(QStringLiteral("value"));
    if (!validPreferenceValue(name, value)) {
        *reason = name == QLatin1String("mqttBaseTopic") ? QStringLiteral("invalidBaseTopic")
                                                       : QStringLiteral("invalidValue");
        return false;
    }
    if (name == QLatin1String("mqttPassword")) {
        mqtt.setMqttPassword(value.toString());
    } else if (name == QLatin1String("mqttCaCertificate")) {
        if (!value.toString().trimmed().isEmpty()
            && SettingsMqtt::describeCaCertificate(value.toString()).isEmpty()) {
            *reason = QStringLiteral("invalidCertificate");
            return false;
        }
        mqtt.setMqttCaCertificate(value.toString().trimmed());
    } else if (name == QLatin1String("mqttBrokerHost")) {
        mqtt.setMqttBrokerHost(value.toString().trimmed());
    } else if (name == QLatin1String("mqttBrokerPort")) {
        mqtt.setMqttBrokerPort(value.toInt());
    } else if (name == QLatin1String("mqttUseTls")) {
        const bool enabled = value.toBool();
        int recommendedPort = 0;
        const bool hasRecommendedPort = arguments.contains(QStringLiteral("recommendedPort"));
        if (hasRecommendedPort) {
            if (!ServiceValue::boundedInteger(arguments.value(QStringLiteral("recommendedPort")),
                                                  1, 65535, &recommendedPort)
                || (enabled && recommendedPort != 8883)
                || (!enabled && recommendedPort != 1883)
                || (mqtt.mqttBrokerPort() != (enabled ? 1883 : 8883))) {
                *reason = QStringLiteral("invalidValue");
                return false;
            }
        }
        if (hasRecommendedPort && enabled) {
            // Enable TLS before moving to 8883 so the reconnect from changing
            // the port can never send credentials in clear text.
            mqtt.setMqttUseTls(true);
            mqtt.setMqttBrokerPort(recommendedPort);
        } else if (hasRecommendedPort) {
            // Move to 1883 while TLS is still enabled, then disable TLS. The
            // transient reconnect cannot expose the stored password.
            mqtt.setMqttBrokerPort(recommendedPort);
            mqtt.setMqttUseTls(false);
        } else mqtt.setMqttUseTls(enabled);
    } else if (name == QLatin1String("mqttEnabled")) mqtt.setMqttEnabled(value.toBool());
    else if (name == QLatin1String("mqttUsername")) mqtt.setMqttUsername(value.toString());
    else if (name == QLatin1String("mqttBaseTopic")) mqtt.setMqttBaseTopic(value.toString());
    else if (name == QLatin1String("mqttPublishInterval")) mqtt.setMqttPublishInterval(value.toInt());
    else if (name == QLatin1String("mqttCategories")) mqtt.setMqttCategories(value.toString());
    else if (name == QLatin1String("mqttQuietIdle")) mqtt.setMqttQuietIdle(value.toBool());
    else if (name == QLatin1String("mqttAllowTare")) mqtt.setMqttAllowTare(value.toBool());
    else if (name == QLatin1String("mqttAllowFeedback")) mqtt.setMqttAllowFeedback(value.toBool());
    else if (name == QLatin1String("mqttRetainMessages")) mqtt.setMqttRetainMessages(value.toBool());
    else if (name == QLatin1String("mqttHomeAssistantDiscovery")) mqtt.setMqttHomeAssistantDiscovery(value.toBool());
    else if (name == QLatin1String("mqttClientId")) mqtt.setMqttClientId(value.toString().trimmed());
    return true;
}
