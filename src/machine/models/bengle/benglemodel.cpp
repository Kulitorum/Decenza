#include "benglemodel.h"

#include "bengleregisters.h"
#include "ble/protocol/binarycodec.h"
#include "machine/models/de1/de1model.h"
#include "machine/models/profilewire.h"

namespace {

// de1app found that a Bengle will not pour with the DE1's 6.0 in the header
// (binary.tcl, de1_packed_shot).
constexpr ProfileWire::Format kProfileFormat{2, 12.0, &BinaryCodec::encodeU8D1};

constexpr qsizetype kShotSampleBytes = 28;

}  // namespace

QByteArray BengleModel::profileHeader(const Profile& profile) const
{
    return ProfileWire::header(profile, kProfileFormat);
}

QList<QByteArray> BengleModel::profileFrames(const Profile& profile) const
{
    return ProfileWire::frames(profile, kProfileFormat);
}

QBluetoothUuid BengleModel::shotSampleCharacteristic() const
{
    return Bengle::SHOT_SAMPLE;
}

std::optional<ShotSample> BengleModel::decodeShotSample(const QByteArray& data) const
{
    if (data.size() < kShotSampleBytes) return std::nullopt;

    const auto hundredths = [&data](int offset) {
        return BinaryCodec::decodeShortBE(data, offset) / 100.0;
    };
    ShotSample sample;
    sample.timer = hundredths(0);
    sample.groupPressure = hundredths(2);
    sample.setPressureGoal = hundredths(4);
    sample.groupFlow = hundredths(6);
    sample.setFlowGoal = hundredths(8);
    sample.weightFlow = hundredths(10);
    sample.mixTemp = hundredths(12);
    sample.headTemp = hundredths(14);
    sample.setMixTempGoal = hundredths(16);  // SetMixTemp
    sample.setTempGoal = hundredths(18);     // SetHeadTemp
    // Signed: lifting the cup after a tare is a real negative weight.
    sample.weight = static_cast<int16_t>(BinaryCodec::decodeShortBE(data, 20)) / 16.0;
    sample.frameNumber = static_cast<uint8_t>(data[22]);
    sample.steamTemp = hundredths(23);
    if (const double milk = hundredths(25); milk > 0) sample.milkTemperature = milk;
    return sample;
}

// Bengle builds are numbered on their own, far below a DE1's (393 in de1app's
// fw/benglefw.dat, 472 in Decaid's notes), so the DE1 thresholds that both apps apply to a
// Bengle always come out as "old". The same answer here, without the accident: a later
// Bengle build that passes 1356 would not mean the same thing.
bool BengleModel::dropsColdMaintenanceRequests(int) const
{
    return true;
}

// de1app's threshold (1337, machine.tcl front_switch_is_pressed), for the same reason.
bool BengleModel::reportsStandbySwitch(int) const
{
    return false;
}

// Its own limit is not known, so the lower of the DE1's two.
double BengleModel::maxAutoFlowCalibration(int) const
{
    return 1.8;
}

// The same substates as a DE1, with the DE1's measured times. Nobody has timed a Bengle, and
// each step resyncs the progress when the machine reports it.
const QList<DescaleStep>& BengleModel::descaleSteps() const
{
    static const De1Model de1;
    return de1.descaleSteps();
}

RegisterWrite BengleModel::tare() const
{
    return {Bengle::MMR::SCALE_TARE, 1};
}

RegisterWrite BengleModel::stopWeight(double grams) const
{
    return {Bengle::MMR::STOP_WEIGHT, static_cast<uint32_t>(qRound(grams * 100))};
}

RegisterWrite BengleModel::milkTarget(double celsius) const
{
    return {Bengle::MMR::MILK_TARGET, static_cast<uint32_t>(qRound(celsius * 10))};
}

const DE1::MMR::RegisterInfo* BengleModel::registerInfo(uint32_t address) const
{
    for (const auto& info : Bengle::MMR::kRegisters) {
        if (info.address == address) return &info;
    }
    return MachineModel::registerInfo(address);
}
