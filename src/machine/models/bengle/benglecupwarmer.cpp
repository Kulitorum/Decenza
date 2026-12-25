#include "benglefeatures.h"
#include "bengleregisters.h"

namespace {

using namespace Bengle::MMR;

class BengleCupWarmer final : public CupWarmerFeature {
public:
    QList<uint32_t> registers() const override
    {
        return QList<uint32_t>{CUP_WARMER_ON, CUP_WARMER_TARGET, WARM_AHEAD_ON, WARM_AHEAD_MINUTES}
            + liveRegisters();
    }

    QList<uint32_t> liveRegisters() const override
    {
        return {CUP_WARMER_TEMPERATURE, CUP_WARMER_FAULT, WARM_AHEAD_HEATING};
    }

    bool read(uint32_t address, std::optional<uint32_t> value, CupWarmerState& state) const override
    {
        const auto flag = [value]() -> std::optional<bool> {
            return value ? std::optional(*value != 0) : std::nullopt;
        };
        const auto number = [value]() -> std::optional<int> {
            return value ? std::optional(static_cast<int>(*value)) : std::nullopt;
        };
        switch (address) {
        case CUP_WARMER_ON: state.on = flag(); return true;
        case CUP_WARMER_TARGET: state.targetC = number(); return true;
        case CUP_WARMER_TEMPERATURE:
            state.plateC.reset();
            if (const auto tenths = number(); tenths && *tenths > 0) state.plateC = *tenths / 10.0;
            return true;
        case CUP_WARMER_FAULT:
            state.fault.reset();
            if (value) state.fault = fault(*value);
            return true;
        case WARM_AHEAD_ON: state.warmAhead = flag(); return true;
        case WARM_AHEAD_MINUTES: state.warmAheadMinutes = number(); return true;
        case WARM_AHEAD_HEATING: state.warmingAhead = flag(); return true;
        default: return false;
        }
    }

    RegisterWrite switchTo(bool on) const override
    {
        return {CUP_WARMER_ON, on ? 1u : 0u, RegisterWrite::Kept};
    }

    RegisterWrite target(int celsius) const override
    {
        return {CUP_WARMER_TARGET, static_cast<uint32_t>(celsius), RegisterWrite::Kept};
    }

    // Never on with a lead time from before: both references order it this way.
    QList<RegisterWrite> warmAhead(bool on, int minutes) const override
    {
        const RegisterWrite lead{WARM_AHEAD_MINUTES, static_cast<uint32_t>(minutes),
                                 RegisterWrite::Kept};
        const RegisterWrite enable{WARM_AHEAD_ON, on ? 1u : 0u, RegisterWrite::Kept};
        return on ? QList{lead, enable} : QList{enable, lead};
    }

private:
    static CupWarmerState::Fault fault(uint32_t value)
    {
        switch (value) {
        case 0: return CupWarmerState::Fault::None;
        case 1: return CupWarmerState::Fault::Sensor;
        case 2: return CupWarmerState::Fault::Overheating;
        default: return CupWarmerState::Fault::Unknown;
        }
    }
};

} // namespace

const CupWarmerFeature& Bengle::cupWarmer()
{
    static const BengleCupWarmer feature;
    return feature;
}
