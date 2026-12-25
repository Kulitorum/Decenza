#include "benglefeatures.h"
#include "bengleregisters.h"

namespace {

using namespace Bengle::MMR;

class BengleLights final : public LightsFeature {
public:
    QList<uint32_t> registers() const override
    {
        return {FRONT_LIGHT_AWAKE, REAR_LIGHT_AWAKE, FRONT_LIGHT_ASLEEP, REAR_LIGHT_ASLEEP};
    }

    bool read(uint32_t address, std::optional<uint32_t> value, LightsState& state) const override
    {
        if (value) *value &= 0xFFFFFF;
        switch (address) {
        case FRONT_LIGHT_AWAKE: state.frontAwake = value; return true;
        case REAR_LIGHT_AWAKE: state.rearAwake = value; return true;
        case FRONT_LIGHT_ASLEEP: state.frontAsleep = value; return true;
        case REAR_LIGHT_ASLEEP: state.rearAsleep = value; return true;
        default: return false;
        }
    }

    QList<RegisterWrite> save(const LightsState& colours) const override
    {
        return {{FRONT_LIGHT_AWAKE, *colours.frontAwake, RegisterWrite::Kept},
                {REAR_LIGHT_AWAKE, *colours.rearAwake, RegisterWrite::Kept},
                {FRONT_LIGHT_ASLEEP, *colours.frontAsleep, RegisterWrite::Kept},
                {REAR_LIGHT_ASLEEP, *colours.rearAsleep, RegisterWrite::Kept}};
    }

    QList<RegisterWrite> show(uint32_t front, uint32_t rear) const override
    {
        // Commands: the machine changes these itself, so the last value sent proves nothing.
        return {{FRONT_LIGHT_SHOWN, front, RegisterWrite::Command},
                {REAR_LIGHT_SHOWN, rear, RegisterWrite::Command}};
    }
};

} // namespace

const LightsFeature& Bengle::lights()
{
    static const BengleLights feature;
    return feature;
}
