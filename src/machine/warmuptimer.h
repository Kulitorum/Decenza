#pragma once

#include "machinephase.h"
#include "shotsample.h"

#include <QObject>
#include <optional>

// Times each warm-up from waking to Ready, and counts down the next one from those that
// started about as warm: a half-warm machine is ready much sooner than a cold one.
class WarmupTimer : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    // 0 when no past warm-up started about this warm, or this one is overdue.
    int remainingSec() const { return m_remainingSec; }

    // Median of the last ten warm-ups, or of those among them that started near startC.
    static std::optional<int> typicalSec(std::optional<double> startC = std::nullopt);

    void onPhaseChanged(MachinePhase phase);
    void onShotSample(const ShotSample& sample);

signals:
    void remainingSecChanged();

private:
    void setRemainingSec(int seconds);

    MachinePhase m_phase = MachinePhase::Disconnected;
    bool m_warmingUp = false;
    std::optional<ShotSample> m_first;  // the first reading after waking
    int m_elapsedSec = 0;
    int m_typicalSec = 0;
    int m_remainingSec = 0;
};
