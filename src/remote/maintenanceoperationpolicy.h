#pragma once

#include <QList>
#include <QString>
#include <QtMath>

#include <cmath>
#include <optional>

// Tracks only machine-observed phase transitions. A transport drop between an
// active maintenance phase and a settled phase is not evidence of completion.
class MaintenanceWorkflowCompletion final
{
public:
    void reset()
    {
        m_observedActive = false;
        m_interrupted = false;
        m_needsFinish = false;
        m_stopped = false;
    }

    void end(bool stopped)
    {
        m_observedActive = false;
        m_interrupted = false;
        m_needsFinish = false;
        m_stopped = stopped;
    }

    // ranToEnd: false when the machine settled too early to have finished.
    void observe(bool activePhase, bool disconnected, bool settledPhase, bool ranToEnd = true)
    {
        if (m_stopped) return;
        if (activePhase) {
            m_observedActive = true;
            m_interrupted = false;
            m_needsFinish = false;
        } else if (disconnected) {
            if (m_observedActive) m_interrupted = true;
            m_needsFinish = false;
        } else if (m_observedActive && !m_interrupted && settledPhase) {
            m_needsFinish = ranToEnd;
            m_stopped = !ranToEnd;
        }
    }

    bool needsFinish() const { return m_needsFinish; }
    bool stopped() const { return m_stopped; }

private:
    bool m_observedActive = false;
    bool m_interrupted = false;
    bool m_needsFinish = false;
    bool m_stopped = false;
};

// Decent's limit for the steam boiler before a descale.
inline constexpr double DescaleMaxSteamC = 60.0;

// How long until the steam boiler, its heater off, is cool enough to descale, going by how fast it
// is cooling now. A DE1 reports whole degrees, so only the moment it loses one says how fast.
class SteamBoilerCooldown final
{
public:
    void observe(double steamC, qint64 atMs)
    {
        if (!m_lastC || steamC > *m_lastC + 2.0) {  // the first reading, or it heated again
            m_drops.clear();
            m_lastC = steamC;
        } else if (steamC <= *m_lastC - 1.0) {
            m_lastC = steamC;
            m_drops.append({steamC, atMs});
            if (m_drops.size() > 11) m_drops.removeFirst();
        }
    }

    // 0 when it is cool enough, or has not cooled for long enough to say.
    int minutesLeft() const
    {
        if (m_drops.size() < 4 || m_drops.last().steamC <= DescaleMaxSteamC) return 0;
        // What it cools towards. A DE1 asleep went from 160 to 61 C in 87 min, its group then at 30 C.
        constexpr double restingC = 30.0;
        const auto above = [](double celsius) { return celsius - restingC; };
        const Drop& first = m_drops.first();
        const Drop& last = m_drops.last();
        const double minutes = (last.atMs - first.atMs) / 60000.0;
        return qCeil(minutes * std::log(above(last.steamC) / above(DescaleMaxSteamC))
                     / std::log(above(first.steamC) / above(last.steamC)));
    }

private:
    struct Drop { double steamC; qint64 atMs; };
    std::optional<double> m_lastC;
    QList<Drop> m_drops;
};

class MaintenanceOperationPolicy final
{
public:
    static bool supported(const QString& operation)
    {
        return operation == QLatin1String("beginDescaleHold")
            || operation == QLatin1String("finishDescale")
            || operation == QLatin1String("cancelDescale")
            || operation == QLatin1String("startDescale")
            || operation == QLatin1String("stopDescale")
            || operation == QLatin1String("startTransport")
            || operation == QLatin1String("finishTransport")
            || operation == QLatin1String("stopTransport")
            || operation == QLatin1String("setHeadless")
            || operation == QLatin1String("beginStandIn")
            || operation == QLatin1String("runStandIn")
            || operation == QLatin1String("stopStandIn")
            || operation == QLatin1String("flush")
            || operation == QLatin1String("finishStandIn")
            || operation == QLatin1String("answerBackflushReminder");
    }

    // `answered` holds from Run now or Later until the machine next wakes or reconnects.
    static bool backflushDue(int shots, int reminderShots, bool answered)
    {
        return reminderShots > 0 && shots >= reminderShots && !answered;
    }

    static bool startAllowed(bool simulation, bool connected, int phase,
                             int idlePhase, int heatingPhase, int readyPhase)
    {
        return simulation || (connected && (phase == idlePhase || phase == heatingPhase
                                            || phase == readyPhase));
    }

    static bool revisionMatches(qint64 expectedRevision, qint64 currentRevision)
    {
        return expectedRevision >= 0 && expectedRevision == currentRevision;
    }

    static bool hotDescaleAllowed(double steamTemperatureC, bool allowHotSteam)
    {
        return steamTemperatureC <= DescaleMaxSteamC || allowHotSteam;
    }
};
