#pragma once

#include <QObject>
#include <QTimer>
#include <QDate>
#include <QDateTime>
#include <QTime>
#include <QMap>

class SettingsAutoWake;

/**
 * isWithinStayAwakeWindow() is a pure function of the schedule and the wall
 * clock, so callers can keep the machine awake across app restarts and
 * missed wake ticks (Kulitorum/Decenza#1203).
 */
class AutoWakeManager : public QObject {
    Q_OBJECT

public:
    explicit AutoWakeManager(SettingsAutoWake* settings, QObject* parent = nullptr);

    /// Call after app initialization.
    void start();

    void stop();

    /// Window is [wakeTime, wakeTime + stayAwakeMinutes) on an enabled day, including one that
    /// began the previous day and spans midnight.
    Q_INVOKABLE bool isWithinStayAwakeWindow() const;

signals:
    void wakeRequested();

private slots:
    void onTimerFired();

private:
    void scheduleNextWake();

    // Pure date-math core of isWithinStayAwakeWindow(), with the clock
    // injected so the midnight-spanning logic is unit-testable.
    bool isWithinStayAwakeWindowAt(const QDateTime& now) const;

    SettingsAutoWake* m_settings;
    QTimer* m_checkTimer;

    // Key: dayOfWeek (0=Monday .. 6=Sunday), value: date last triggered.
    QMap<int, QDate> m_lastTriggeredDates;

#ifdef DECENZA_TESTING
    friend class tst_AutoWakeWindow;
#endif
};
