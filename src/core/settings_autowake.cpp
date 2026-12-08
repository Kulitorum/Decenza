#include "settings_autowake.h"
#include "settings.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVariantMap>

#include <algorithm>

SettingsAutoWake::SettingsAutoWake(QObject* parent)
    : QObject(parent)
{
}

bool SettingsAutoWake::autoWakeEnabled() const {
    return m_settings.value("autoWake/enabled", false).toBool();
}

void SettingsAutoWake::setAutoWakeEnabled(bool enabled) {
    if (autoWakeEnabled() != enabled) {
        m_settings.setValue("autoWake/enabled", enabled);
        emit autoWakeEnabledChanged();
    }
}

QVariantList SettingsAutoWake::autoWakeSchedule() const {
    QByteArray data = m_settings.value("autoWake/schedule").toByteArray();
    if (data.isEmpty()) {
        // Return default schedule: all days disabled, 07:00
        QVariantList defaultSchedule;
        for (int i = 0; i < 7; ++i) {
            QVariantMap day;
            day["enabled"] = false;
            day["hour"] = 7;
            day["minute"] = 0;
            defaultSchedule.append(day);
        }
        return defaultSchedule;
    }
    QJsonDocument doc = QJsonDocument::fromJson(data);
    QJsonArray arr = doc.array();

    QVariantList result;
    for (const QJsonValue& v : arr) {
        result.append(v.toObject().toVariantMap());
    }
    return result;
}

void SettingsAutoWake::setAutoWakeSchedule(const QVariantList& schedule) {
    QJsonArray arr;
    for (const QVariant& v : schedule) {
        arr.append(QJsonObject::fromVariantMap(v.toMap()));
    }
    m_settings.setValue("autoWake/schedule", QJsonDocument(arr).toJson());
    emit autoWakeScheduleChanged();
}

void SettingsAutoWake::setAutoWakeDayEnabled(int dayIndex, bool enabled) {
    if (dayIndex < 0 || dayIndex > 6) return;

    QVariantList schedule = autoWakeSchedule();
    QVariantMap day = schedule[dayIndex].toMap();
    day["enabled"] = enabled;
    schedule[dayIndex] = day;
    setAutoWakeSchedule(schedule);
}

void SettingsAutoWake::setAutoWakeDayTime(int dayIndex, int hour, int minute) {
    if (dayIndex < 0 || dayIndex > 6) return;
    if (hour < 0 || hour > 23) return;
    if (minute < 0 || minute > 59) return;

    QVariantList schedule = autoWakeSchedule();
    QVariantMap day = schedule[dayIndex].toMap();
    day["hour"] = hour;
    day["minute"] = minute;
    schedule[dayIndex] = day;
    setAutoWakeSchedule(schedule);
}

bool SettingsAutoWake::autoWakeStayAwakeEnabled() const {
    return m_settings.value("autoWake/stayAwakeEnabled", false).toBool();
}

void SettingsAutoWake::setAutoWakeStayAwakeEnabled(bool enabled) {
    if (autoWakeStayAwakeEnabled() != enabled) {
        m_settings.setValue("autoWake/stayAwakeEnabled", enabled);
        emit autoWakeStayAwakeEnabledChanged();
    }
}

int SettingsAutoWake::autoWakeStayAwakeMinutes() const {
    return m_settings.value("autoWake/stayAwakeMinutes", 120).toInt();
}

void SettingsAutoWake::setAutoWakeStayAwakeMinutes(int minutes) {
    if (autoWakeStayAwakeMinutes() != minutes) {
        m_settings.setValue("autoWake/stayAwakeMinutes", minutes);
        emit autoWakeStayAwakeMinutesChanged();
    }
}

QList<int> SettingsAutoWake::warmupHistorySeconds() const {
    QList<int> result;
    const QVariantList stored = m_settings.value("autoWake/warmupSeconds").toList();
    for (const QVariant& v : stored)
        result.append(v.toInt());
    return result;
}

void SettingsAutoWake::recordWarmupSeconds(int seconds) {
    QList<int> history = warmupHistorySeconds();
    history.append(seconds);
    while (history.size() > kWarmupHistorySize)
        history.removeFirst();
    QVariantList stored;
    for (int s : history)
        stored.append(s);
    m_settings.setValue("autoWake/warmupSeconds", stored);
}

std::optional<int> SettingsAutoWake::averageWarmupSeconds() const {
    QList<int> history = warmupHistorySeconds();
    if (history.isEmpty())
        return std::nullopt;
    std::sort(history.begin(), history.end());
    const qsizetype mid = history.size() / 2;
    if (history.size() % 2 == 1)
        return history.at(mid);
    return (history.at(mid - 1) + history.at(mid)) / 2;
}
