#include "benglefeatures.h"
#include "bengleregisters.h"

#include <algorithm>

namespace {

using namespace Bengle::MMR;

class BengleWakeSchedule final : public WakeScheduleFeature {
public:
    // No register returns the periods.
    QList<uint32_t> registers() const override { return {CLOCK, SCHEDULE_ON, SLEEP_AFTER_IDLE}; }

    bool read(uint32_t address, std::optional<uint32_t> value, WakeScheduleState& state) const override
    {
        const auto number = [value]() -> std::optional<int> {
            return value ? std::optional(static_cast<int>(*value)) : std::nullopt;
        };
        switch (address) {
        case CLOCK: state.clock = number(); return true;
        case SCHEDULE_ON: state.on = value ? std::optional(*value != 0) : std::nullopt; return true;
        case SLEEP_AFTER_IDLE: state.idleMinutes = number(); return true;
        default: return false;
        }
    }

    // Off first, which also clears: cut short, this leaves fewer wake times and never old ones.
    QList<RegisterWrite> store(const QList<WakePeriod>& periods, int clock) const override
    {
        QList<RegisterWrite> writes{
            {SCHEDULE_ON, 0, periods.isEmpty() ? RegisterWrite::Kept : RegisterWrite::Command},
            setClock(clock)};
        for (const WakePeriod& period : periods)
            writes.append({ADD_WAKE_PERIOD, packed(period), RegisterWrite::Command});
        if (!periods.isEmpty()) writes.append({SCHEDULE_ON, 1, RegisterWrite::Kept});
        return writes;
    }

    RegisterWrite setClock(int clock) const override
    {
        return {CLOCK, static_cast<uint32_t>(clock), RegisterWrite::Moving};
    }

    RegisterWrite sleepAfterIdle(int minutes) const override
    {
        return {SLEEP_AFTER_IDLE, static_cast<uint32_t>(std::clamp(minutes, 0, 240)),
                RegisterWrite::Kept};
    }

private:
    static uint32_t packed(const WakePeriod& period)
    {
        return static_cast<uint32_t>(period.day) << 22
            | static_cast<uint32_t>(period.startMinute) << 11
            | static_cast<uint32_t>(period.endMinute);
    }
};

} // namespace

const WakeScheduleFeature& Bengle::wakeSchedule()
{
    static const BengleWakeSchedule feature;
    return feature;
}
