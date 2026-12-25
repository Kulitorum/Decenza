#pragma once

#include <QObject>
#include "appsettings.h"
#include <QVariantList>
#include <QList>
#include <optional>

class SettingsAutoWake : public QObject {
    Q_OBJECT

    Q_PROPERTY(bool autoWakeEnabled READ autoWakeEnabled WRITE setAutoWakeEnabled NOTIFY autoWakeEnabledChanged FINAL)
    Q_PROPERTY(QVariantList autoWakeSchedule READ autoWakeSchedule WRITE setAutoWakeSchedule NOTIFY autoWakeScheduleChanged FINAL)
    Q_PROPERTY(bool autoWakeStayAwakeEnabled READ autoWakeStayAwakeEnabled WRITE setAutoWakeStayAwakeEnabled NOTIFY autoWakeStayAwakeEnabledChanged FINAL)
    Q_PROPERTY(int autoWakeStayAwakeMinutes READ autoWakeStayAwakeMinutes WRITE setAutoWakeStayAwakeMinutes NOTIFY autoWakeStayAwakeMinutesChanged FINAL)
    Q_PROPERTY(int autoSleepMinutes READ autoSleepMinutes WRITE setAutoSleepMinutes NOTIFY autoSleepMinutesChanged FINAL)

public:
    explicit SettingsAutoWake(QObject* parent = nullptr);

    bool autoWakeEnabled() const;
    void setAutoWakeEnabled(bool enabled);

    QVariantList autoWakeSchedule() const;
    void setAutoWakeSchedule(const QVariantList& schedule);

    bool autoWakeStayAwakeEnabled() const;
    void setAutoWakeStayAwakeEnabled(bool enabled);

    int autoWakeStayAwakeMinutes() const;
    void setAutoWakeStayAwakeMinutes(int minutes);

    // 0: never.
    int autoSleepMinutes() const;
    void setAutoSleepMinutes(int minutes);

    // Full warm-ups (leaving Sleep, through Heating, to the first Ready), oldest first, at
    // most kWarmupHistorySize. /api/power/status reports their median.
    static constexpr qsizetype kWarmupHistorySize = 10;
    static constexpr const char* kWarmupKey = "autoWake/warmupSeconds";
    QList<int> warmupHistorySeconds() const;
    void recordWarmupSeconds(int seconds);
    // Median, so one abandoned or unusual warm-up cannot drag it; empty with no history.
    std::optional<int> averageWarmupSeconds() const;

signals:
    void autoWakeEnabledChanged();
    void autoWakeScheduleChanged();
    void autoWakeStayAwakeEnabledChanged();
    void autoWakeStayAwakeMinutesChanged();
    void autoSleepMinutesChanged();

private:
    mutable AppSettings m_settings;
};
