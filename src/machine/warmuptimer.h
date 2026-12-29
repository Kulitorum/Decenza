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

    // 0 when history cannot estimate this warm-up, or it is overdue.
    int remainingSec() const { return m_remainingSec; }

    // Median of the last ten warm-ups, or the time to expect from startC going by them.
    static std::optional<int> typicalSec(std::optional<double> startC = std::nullopt);

    void onWoke() { reset(Mode::FromWake); }
    void onConnectedHeating() { reset(Mode::EstimateOnly); }
    void cancel() { reset(Mode::Inactive); }
    void onPhaseChanged(MachinePhase phase);
    void onShotSample(const ShotSample& sample);

signals:
    void remainingSecChanged();

private:
    void addReading();
    void setRemainingSec(int seconds);

    enum class Mode { Inactive, FromWake, EstimateOnly };
    void reset(Mode mode);
    Mode m_mode = Mode::Inactive;
    std::optional<ShotSample> m_first;
    qint64 m_lastTimestamp = 0;
    QVariantList m_readings;  // every 10 C, and at Ready
    double m_groupC = 0.0;
    int m_elapsedSec = 0;
    int m_typicalSec = 0;
    int m_remainingSec = 0;
};
