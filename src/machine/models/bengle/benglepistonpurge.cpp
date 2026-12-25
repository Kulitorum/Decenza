#include "benglefeatures.h"
#include "bengleregisters.h"

namespace {

using namespace Bengle::MMR;
using Cause = PistonPurgeState::Cause;
using Result = PistonPurgeState::Result;

// Every number is from Decaid's piston_purge.dart and doc/device-notes/bengle.md; de1app has no
// piston purge.
class BenglePistonPurge final : public PistonPurgeFeature {
public:
    QList<uint32_t> registers() const override { return {MACHINE_FEATURES}; }
    QList<uint32_t> liveRegisters() const override { return {PURGE_STATUS}; }

    bool read(uint32_t address, std::optional<uint32_t> value, PistonPurgeState& state) const override
    {
        switch (address) {
        case MACHINE_FEATURES:
            state.support.reset();
            if (value) state.support = {*value, (*value & 0x02) != 0};
            return true;
        case PURGE_STATUS:
            // Decaid takes no other number for "required" either.
            state.statusAnswered = value && (*value & 0xFF) <= 1;
            if (state.statusAnswered) state.status = status(*value);
            return true;
        default: return false;
        }
    }

    // Decaid also sets 0x01, which promises messages about the user's presence. Decenza sends none.
    RegisterWrite announce() const override { return {APP_FEATURES, 0x04, RegisterWrite::Command}; }

private:
    static PistonPurgeState::Status status(uint32_t packed)
    {
        const int result = static_cast<int>(packed >> 24);
        return {packed, (packed & 0xFF) == 1, cause(packed >> 8 & 0xFF),
                result < static_cast<int>(Result::Unknown) ? static_cast<Result>(result) : Result::Unknown,
                result};
    }

    static Cause cause(uint32_t number)
    {
        switch (number) {
        case 0: return Cause::None;
        case 1: return Cause::Transport;
        case 4: return Cause::Service;
        case 5: return Cause::ReadFailure;
        default: return Cause::Unknown;
        }
    }
};

} // namespace

const PistonPurgeFeature& Bengle::pistonPurge()
{
    static const BenglePistonPurge feature;
    return feature;
}
