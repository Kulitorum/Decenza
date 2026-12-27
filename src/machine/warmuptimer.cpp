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
}

std::optional<int> WarmupTimer::typicalSec(std::optional<double> startC)
{
    QList<int> seconds;
    const QVariantList history = AppSettings().value(kHistoryKey).toList();
    for (const QVariant& entry : history) {
        const QVariantMap warmup = entry.toMap();
        if (!startC || std::abs(warmup["startC"].toDouble() - *startC) <= kSimilarStartC)
            seconds.append(warmup["seconds"].toInt());
    }
    if (seconds.isEmpty())
        return std::nullopt;
    std::sort(seconds.begin(), seconds.end());
    return seconds.at(seconds.size() / 2);
}

void WarmupTimer::onPhaseChanged(MachinePhase phase)
{
    const bool woke = m_phase == MachinePhase::Sleep;
    const bool over = phase == MachinePhase::Ready || phase == MachinePhase::Sleep
        || phase == MachinePhase::Disconnected;
    m_phase = phase;
    if (!woke && !over)
        return;

    // A machine woken while still hot is ready within a second and is not a warm-up.
    if (phase == MachinePhase::Ready && m_elapsedSec > 0) {
        AppSettings settings;
        QVariantList history = settings.value(kHistoryKey).toList();
        history.append(QVariantMap{{"startC", m_first->headTemp}, {"seconds", m_elapsedSec}});
        settings.setValue(kHistoryKey, history.mid(history.size() - kHistorySize));
        DE1_LOG_TAGGED("Warmup", QStringLiteral("Ready after %1 s from %2 C, expected %3 s")
                                     .arg(m_elapsedSec).arg(m_first->headTemp, 0, 'f', 1).arg(m_typicalSec));
    }
    m_warmingUp = woke && !over;
    m_first.reset();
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
    setRemainingSec(qMax(0, m_typicalSec - m_elapsedSec));
}

void WarmupTimer::setRemainingSec(int seconds)
{
    if (seconds == m_remainingSec)
        return;
    m_remainingSec = seconds;
    emit remainingSecChanged();
}
