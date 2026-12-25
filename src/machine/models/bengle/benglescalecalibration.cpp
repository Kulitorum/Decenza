#include "benglefeatures.h"
#include "bengleregisters.h"

namespace {

using namespace Bengle::MMR;
using Step = ScaleCalibrationState::Step;
using Problem = ScaleCalibrationState::Problem;

// Every number is from Decaid's scale_calibration.dart; de1app has no scale calibration.
class BengleScaleCalibration final : public ScaleCalibrationFeature {
public:
    // Firmware that cannot calibrate answers neither.
    QList<uint32_t> registers() const override { return {SCALE_CAL_WEIGHT, SCALE_CAL_STATE}; }
    QList<uint32_t> liveRegisters() const override { return {SCALE_CAL_STATE}; }

    bool read(uint32_t address, std::optional<uint32_t> value, ScaleCalibrationState& state) const override
    {
        switch (address) {
        case SCALE_CAL_WEIGHT:
            state.weightG.reset();
            if (value) state.weightG = *value / 10.0;
            return true;
        case SCALE_CAL_STATE:
            state.report.reset();
            if (value) state.report = report(*value);
            return true;
        default: return false;
        }
    }

    RegisterWrite zero() const override { return {SCALE_CAL_COMMAND, 1, RegisterWrite::Command}; }
    RegisterWrite weight(double grams) const override
    {
        return {SCALE_CAL_WEIGHT, static_cast<uint32_t>(qRound(grams * 10.0)), RegisterWrite::Kept};
    }
    RegisterWrite measure() const override { return {SCALE_CAL_COMMAND, 2, RegisterWrite::Command}; }
    RegisterWrite cancel() const override { return {SCALE_CAL_COMMAND, 0, RegisterWrite::Command}; }

private:
    static ScaleCalibrationState::Report report(uint32_t packed)
    {
        const int problem = packed & 0xFF;
        const int number = static_cast<int>(packed >> 24);
        return {packed, step(number), number, static_cast<int>(packed >> 20 & 0xF),
                (packed >> 16 & 0xF) == 0, static_cast<int>(packed >> 8 & 0xFF),
                problemOf(problem), problem};
    }

    static Step step(int number)
    {
        switch (number) {
        case 0: return Step::Idle;
        case 1: return Step::Zeroing;
        case 2: return Step::Measuring;
        case 4: return Step::Taring;
        case 5: return Step::Done;
        case 6: return Step::Failed;
        default: return Step::Unknown;
        }
    }

    static Problem problemOf(int number)
    {
        switch (number) {
        case 0:
        case 0xFF: return Problem::None;
        case 1: return Problem::Incomplete;
        case 2: return Problem::NoZero;
        case 3: return Problem::NotSettled;
        case 4: return Problem::BadWeight;
        case 5: return Problem::BadDelta;
        case 6: return Problem::IllConditioned;
        case 7: return Problem::OutOfRange;
        case 8: return Problem::NotIsolated;
        default: return Problem::Unknown;
        }
    }
};

} // namespace

const ScaleCalibrationFeature& Bengle::scaleCalibration()
{
    static const BengleScaleCalibration feature;
    return feature;
}
