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
        switch (address) {
        case CUP_WARMER_ON: state.on = Bengle::flag(value); return true;
        case CUP_WARMER_TARGET: state.targetC = Bengle::number(value); return true;
        case CUP_WARMER_TEMPERATURE:
            state.plateC.reset();
            state.plateReadAt = value ? QDateTime::currentDateTimeUtc() : QDateTime();
            if (const auto tenths = Bengle::number(value); tenths && *tenths > 0) state.plateC = *tenths / 10.0;
            return true;
        case CUP_WARMER_FAULT:
            state.fault.reset();
            if (value) state.fault = fault(*value);
            return true;
        case WARM_AHEAD_ON: state.warmAhead = Bengle::flag(value); return true;
        case WARM_AHEAD_MINUTES: state.warmAheadMinutes = Bengle::number(value); return true;
        case WARM_AHEAD_HEATING: state.warmingAhead = Bengle::flag(value); return true;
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
