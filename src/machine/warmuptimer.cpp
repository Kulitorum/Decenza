#include "warmuptimer.h"

#include "ble/de1logging.h"
#include "core/appsettings.h"

#include <QVariantMap>
#include <algorithm>
#include <cmath>

namespace {
constexpr auto kHistoryKey = "machine/warmups";
constexpr qsizetype kHistorySize = 10;
constexpr double kSimilarStartC = 10.0;
constexpr double kReadingStepC = 10.0;

// Time to expect from startC, going by one warm-up's readings. The group stays flat for the
// first 15 s or so after any wake, so the time to the first reading is added to the time left.
std::optional<int> secondsFrom(double startC, const QVariantList& readings)
{
    for (qsizetype i = 1; i < readings.size(); ++i) {
        const QVariantMap from = readings.at(i - 1).toMap();
        const QVariantMap to = readings.at(i).toMap();
        const double fromC = from["groupC"].toDouble();
        const double toC = to["groupC"].toDouble();
        if (startC >= toC)
            continue;
        if (startC < fromC)
            return std::nullopt;  // the samples began too late to say
        const double fromSec = from["seconds"].toDouble();
        const double reachedSec = fromSec
            + (to["seconds"].toDouble() - fromSec) * (startC - fromC) / (toC - fromC);
        return qRound(readings.first().toMap()["seconds"].toDouble()
                      + readings.last().toMap()["seconds"].toDouble() - reachedSec);
    }
    return std::nullopt;
}
}

std::optional<int> WarmupTimer::typicalSec(std::optional<double> startC)
{
    QList<int> seconds;
    QVariantList colder;  // the latest colder warm-up's readings
    const QVariantList history = AppSettings().value(kHistoryKey).toList();
    for (const QVariant& entry : history) {
        const QVariantMap warmup = entry.toMap();
        const double pastStartC = warmup["startC"].toDouble();
        if (!startC || std::abs(pastStartC - *startC) <= kSimilarStartC)
            seconds.append(warmup["seconds"].toInt());
        else if (pastStartC < *startC)
            colder = warmup["readings"].toList();
    }
    if (seconds.isEmpty())
        return startC ? secondsFrom(*startC, colder) : std::nullopt;
    std::sort(seconds.begin(), seconds.end());
    return seconds.at(seconds.size() / 2);
}

void WarmupTimer::onPhaseChanged(MachinePhase phase)
{
    // Anything else ends the warm-up: waiting for a refill, say, is not heating time.
    if (phase == MachinePhase::Idle || phase == MachinePhase::Heating)
        return;

    // A machine woken while still hot is ready within a second and is not a warm-up.
    if (phase == MachinePhase::Ready && m_elapsedSec > 0) {
        AppSettings settings;
        QVariantList history = settings.value(kHistoryKey).toList();
        addReading();
        history.append(QVariantMap{{"startC", m_first->headTemp}, {"seconds", m_elapsedSec},
                                   {"readings", m_readings}});
        settings.setValue(kHistoryKey, history.mid(history.size() - kHistorySize));
        const QString estimate = m_typicalSec > 0 ? QStringLiteral("expected %1 s").arg(m_typicalSec)
                                                  : QStringLiteral("no estimate");
        DE1_LOG_TAGGED("Warmup", QStringLiteral("Ready after %1 s from %2 C, %3")
                                     .arg(m_elapsedSec).arg(m_first->headTemp, 0, 'f', 1).arg(estimate));
    }
    m_warmingUp = false;
    m_first.reset();
    m_readings.clear();
    m_elapsedSec = 0;
    setRemainingSec(0);
}

void WarmupTimer::onShotSample(const ShotSample& sample)
{
    if (!m_warmingUp)
        return;
    if (!m_first) {
        m_first = sample;
        m_typicalSec = typicalSec(sample.headTemp).value_or(0);
    }
    m_elapsedSec = int((sample.timestamp - m_first->timestamp) / 1000);
    m_groupC = sample.headTemp;
    // The first is taken when the group starts to warm.
    const double nextC = m_readings.isEmpty()
        ? m_first->headTemp + 1.0
        : m_readings.last().toMap()["groupC"].toDouble() + kReadingStepC;
    if (m_groupC >= nextC)
        addReading();
    setRemainingSec(qMax(0, m_typicalSec - m_elapsedSec));
}

void WarmupTimer::addReading()
{
    m_readings.append(QVariantMap{{"groupC", m_groupC}, {"seconds", m_elapsedSec}});
}

void WarmupTimer::setRemainingSec(int seconds)
{
    if (seconds == m_remainingSec)
        return;
    m_remainingSec = seconds;
    emit remainingSecChanged();
}
