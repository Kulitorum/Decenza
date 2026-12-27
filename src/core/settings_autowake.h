#pragma once

#include <QObject>
#include "appsettings.h"
#include <QVariantList>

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

signals:
    void autoWakeEnabledChanged();
    void autoWakeScheduleChanged();
    void autoWakeStayAwakeEnabledChanged();
    void autoWakeStayAwakeMinutesChanged();
    void autoSleepMinutesChanged();

private:
    mutable AppSettings m_settings;
};
