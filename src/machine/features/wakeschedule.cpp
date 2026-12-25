#include "wakeschedule.h"

#include <algorithm>
#include <cstdlib>

#include <QDateTime>
#include <QLocale>
#include <QStringList>

#include "core/settings_autowake.h"

namespace {

constexpr int kMinutesPerDay = 24 * 60;
constexpr int kSecondsPerDay = kMinutesPerDay * 60;
constexpr int kSecondsPerWeek = 7 * kSecondsPerDay;
// Decaid's length for a wake without an end (doc/device-notes/bengle.md).
constexpr int kOpenEndedMinutes = 240;

// Local, as seconds since Sunday 0:00. From the calendar fields, so a clock change cannot shift it.
int clockNow()
{
    const QDateTime now = QDateTime::currentDateTime();
    return now.date().dayOfWeek() % 7 * kSecondsPerDay + QTime(0, 0).secsTo(now.time());
}

// Sunday is 0 here and 7 in Qt.
QString dayName(int day)
{
    return QLocale::c().dayName(day == 0 ? 7 : day, QLocale::ShortFormat);
}

QString clockText(int clock)
{
    if (clock < 0 || clock >= kSecondsPerWeek) return QStringLiteral("not set");
    return dayName(clock / kSecondsPerDay) + QLatin1Char(' ')
        + QTime(0, 0).addSecs(clock % kSecondsPerDay).toString(QStringLiteral("HH:mm:ss"));
}

QString minuteText(int minute)
{
    return QStringLiteral("%1:%2").arg(minute / 60, 2, 10, QLatin1Char('0'))
        .arg(minute % 60, 2, 10, QLatin1Char('0'));
}

int periodMinutes(const SettingsAutoWake& settings)
{
    if (settings.autoWakeStayAwakeEnabled() && settings.autoWakeStayAwakeMinutes() > 0)
        return settings.autoWakeStayAwakeMinutes();
    return settings.autoSleepMinutes() > 0 ? settings.autoSleepMinutes() : kOpenEndedMinutes;
}

} // namespace

WakeSchedule::WakeSchedule(DE1Device* machine, const SettingsAutoWake& settings, QObject* parent)
    : ReportedMachineFeature(machine, QStringLiteral("wakeSchedule"), parent), m_settings(settings)
{
    connect(machine, &DE1Device::aboutToSleep, this, &WakeSchedule::beforeSleep);
    connect(this, &MachineFeature::settled, this, [this](bool taken) { m_stored = taken; });
    for (auto changed : {&SettingsAutoWake::autoWakeScheduleChanged,
                         &SettingsAutoWake::autoWakeStayAwakeEnabledChanged,
                         &SettingsAutoWake::autoWakeStayAwakeMinutesChanged,
                         &SettingsAutoWake::autoSleepMinutesChanged})
        connect(&settings, changed, this, &WakeSchedule::store);
}

QList<WakePeriod> WakeSchedule::periods(const SettingsAutoWake& settings)
{
    QList<WakePeriod> result;
    const int length = std::min(periodMinutes(settings), kMinutesPerDay);
    const QVariantList days = settings.autoWakeSchedule();  // Monday first
    for (qsizetype i = 0; i < days.size(); ++i) {
        const QVariantMap wake = days.at(i).toMap();
        if (!wake.value(QStringLiteral("enabled")).toBool()) continue;
        const int day = static_cast<int>(i + 1) % 7;
        const int start = wake.value(QStringLiteral("hour")).toInt() * 60
            + wake.value(QStringLiteral("minute")).toInt();
        const int end = start + length;
        result.append({day, start, std::min(end, kMinutesPerDay)});
        if (end > kMinutesPerDay) result.append({(day + 1) % 7, 0, end - kMinutesPerDay});
    }
    return result;
}

QString WakeSchedule::inWords(const QList<WakePeriod>& periods)
{
    QStringList parts;
    for (const WakePeriod& period : periods)
        parts << QStringLiteral("%1 %2-%3").arg(dayName(period.day), minuteText(period.startMinute),
                                                minuteText(period.endMinute));
    return parts.isEmpty() ? QStringLiteral("no wake times") : parts.join(QStringLiteral(", "));
}

void WakeSchedule::store()
{
    if (!available()) return;
    const QList<WakePeriod> wanted = periods(m_settings);
    logInfo(QStringLiteral("Storing %1; Auto-Sleep %2 min")
                .arg(inWords(wanted)).arg(m_settings.autoSleepMinutes()));
    m_stored = false;
    m_clockSent = true;
    send(feature()->store(wanted, clockNow())
         + QList<RegisterWrite>{feature()->sleepAfterIdle(m_settings.autoSleepMinutes())});
}

// The machine's clock is only as good as the last time it was set, and the queue clear that comes
// with a sleep may have dropped part of a schedule.
void WakeSchedule::beforeSleep()
{
    if (!available()) return;
    if (m_stored) send({feature()->setClock(clockNow())});
    else store();
}

void WakeSchedule::onTaken(uint32_t address)
{
    if (address != feature()->setClock(0).address || !state().clock) return;
    const int ahead = (*state().clock - clockNow() + kSecondsPerWeek + kSecondsPerWeek / 2)
            % kSecondsPerWeek - kSecondsPerWeek / 2;
    const QString text = QStringLiteral("The machine's clock: %1, %2 s from the app's")
                             .arg(clockText(*state().clock)).arg(ahead);
    // It has not been set yet when a connection first reads it.
    if (m_clockSent && std::abs(ahead) > 60) logWarning(text);
    else logInfo(text);
}

void WakeSchedule::forget()
{
    ReportedMachineFeature::forget();
    m_clockSent = false;
    m_stored = false;
}

QString WakeSchedule::describe() const
{
    const QString unknown = QStringLiteral("unknown");
    const auto idle = state().idleMinutes;
    return QStringLiteral("schedule %1, sleep after idle %2")
        .arg(!state().on ? unknown : *state().on ? QStringLiteral("on") : QStringLiteral("off"),
             !idle ? unknown : *idle == 0 ? QStringLiteral("never")
                                          : QStringLiteral("%1 min").arg(*idle));
}
