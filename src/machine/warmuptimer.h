#pragma once

#include "machinephase.h"
#include "shotsample.h"

#include <QObject>
#include <QVariantList>
#include <optional>

// Times each warm-up from waking to Ready, and counts down the next one from those that
// started about as warm, or else from when the latest colder one passed that temperature.
class WarmupTimer : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;

    // 0 when no past warm-up started about this warm or colder, or this one is overdue.
    int remainingSec() const { return m_remainingSec; }

    // Median of the last ten warm-ups, or the time to expect from startC going by them.
    static std::optional<int> typicalSec(std::optional<double> startC = std::nullopt);

    void onWoke() { m_warmingUp = true; }
    void onPhaseChanged(MachinePhase phase);
    void onShotSample(const ShotSample& sample);

signals:
    void remainingSecChanged();

private:
    void addReading();
    void setRemainingSec(int seconds);

    bool m_warmingUp = false;
    std::optional<ShotSample> m_first;  // the first reading after waking
    QVariantList m_readings;  // every 10 C, and at Ready
    double m_groupC = 0.0;
    int m_elapsedSec = 0;
    int m_typicalSec = 0;
    int m_remainingSec = 0;
};
