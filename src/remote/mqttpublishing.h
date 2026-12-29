#pragma once

#include <QStringList>

// Stable settings keys. Ordering is also the order in the publishing dialog.
namespace MqttPublishing {
struct Category {
    const char* key;
    bool enabled;
    QStringList topics;
};

inline const QList<Category>& categories()
{
    static const QList<Category> groups = {
        {"machine", true, {"state", "substate", "phase", "steam_mode", "steam_state"}},
        {"temperatures", true, {"temperature/head", "temperature/mix", "temperature/steam"}},
        {"telemetry", true, {"pressure", "flow", "weight", "shot_time", "target_weight"}},
        {"water", true, {"water_level", "water_level_ml"}},
        {"profiles", true, {"profile", "profile_filename", "recipe"}},
        {"events", true, {"event/shot"}},
        {"lastShot", true, {"last_shot"}},
        {"counters", true, {"espresso_count"}},
        {"battery", true, {"tablet/battery", "tablet/charging", "scale/battery"}},
        {"coffee", false, {"coffee"}},
        {"brews", false, {"recent_brews"}},
        {"visualizer", false, {"last_shot_visualizer", "event/visualizer"}},
    };
    return groups;
}

inline QStringList keys(bool defaultsOnly = false)
{
    QStringList result;
    for (const auto& group : categories())
        if (!defaultsOnly || group.enabled)
            result.append(QString::fromLatin1(group.key));
    return result;
}

inline bool valid(const QString& selection)
{
    if (selection.isEmpty())
        return true;
    auto remaining = keys();
    for (const auto& key : selection.split(','))
        if (!remaining.removeOne(key))
            return false;
    return true;
}
} // namespace MqttPublishing
