#pragma once

#include <QJsonObject>
#include <QStringList>

class Settings;

/**
 * @brief Serializes Settings to/from portable JSON for cross-platform migration
 * (QSettings is the Windows Registry, a macOS plist or a Linux config file).
 */
class SettingsSerializer {
public:
    /**
     * @param includeSensitive If true, includes credentials — API keys, passwords,
     *        and the visualizer/MQTT usernames. Keep false for anything served over
     *        the (default-unauthenticated) LAN web endpoints.
     */
    static QJsonObject exportToJson(Settings* settings, bool includeSensitive = false);

    static bool importFromJson(Settings* settings, const QJsonObject& json,
                               const QStringList& excludeKeys = {});

    static QStringList sensitiveKeys();
};
