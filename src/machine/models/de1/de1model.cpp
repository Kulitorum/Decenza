#include "de1model.h"

#include "ble/protocol/binarycodec.h"
#include "machine/models/profilewire.h"

namespace {

constexpr ProfileWire::Format kProfileFormat{1, 6.0, &BinaryCodec::encodeU8P4};

}  // namespace

QByteArray De1Model::profileHeader(const Profile& profile) const
{
    return ProfileWire::header(profile, kProfileFormat);
}

QList<QByteArray> De1Model::profileFrames(const Profile& profile) const
{
    return ProfileWire::frames(profile, kProfileFormat);
}

QBluetoothUuid De1Model::shotSampleCharacteristic() const
{
    return DE1::Characteristic::SHOT_SAMPLE;
}

// Two BLE specs: 19 bytes from version 1.0, with pressure and flow as U16P12 and a
// 3-byte head temperature, and 17 bytes before it, with one-byte U8P4 pressure and flow.
std::optional<ShotSample> De1Model::decodeShotSample(const QByteArray& data) const
{
    if (data.size() < 17) return std::nullopt;

    const auto* d = reinterpret_cast<const uint8_t*>(data.constData());
    const auto shortAt = [&data](int offset) { return BinaryCodec::decodeShortBE(data, offset); };
    ShotSample sample;
    sample.timer = shortAt(0) / 100.0;

    if (data.size() >= 19) {
        sample.groupPressure = shortAt(2) / 4096.0;
        sample.groupFlow = shortAt(4) / 4096.0;
        sample.mixTemp = shortAt(6) / 256.0;
        sample.headTemp = BinaryCodec::decode3CharToU24P16(d[8], d[9], d[10]);
        sample.setMixTempGoal = shortAt(11) / 256.0;  // SetMixTemp
        sample.setTempGoal = shortAt(13) / 256.0;     // SetHeadTemp
        sample.setPressureGoal = d[15] / 16.0;
        sample.setFlowGoal = d[16] / 16.0;
        sample.frameNumber = d[17];
        sample.steamTemp = d[18];
    } else {
        sample.groupPressure = d[2] / 16.0;
        sample.groupFlow = d[3] / 16.0;
        sample.mixTemp = shortAt(4) / 256.0;
        sample.headTemp = shortAt(6) / 256.0;
        sample.setMixTempGoal = shortAt(8) / 256.0;   // SetMixTemp
        sample.setTempGoal = shortAt(10) / 256.0;     // SetHeadTemp
        sample.setPressureGoal = d[12] / 16.0;
        sample.setFlowGoal = d[13] / 16.0;
        sample.frameNumber = d[14];
        sample.steamTemp = shortAt(15) / 256.0;
    }
    return sample;
}

// Below 1356 the firmware silently DROPS a maintenance request (descale / clean / air
// purge) while the machine is still heating, so the button appears to do nothing.
// Matches Decaid's _kColdMaintenancePromotionMinFwBuild and de1app's onestep_cold
// workaround (machine.tcl:702-706, "the first (cold) Descale request is sometimes
// refused"). An unread build counts as old, as it does in both: a machine new enough to
// honour the request is new enough to report its build.
bool De1Model::dropsColdMaintenanceRequests(int build) const
{
    return build < 1356;
}

// Older firmware reports Error_NoAC spuriously; de1app's gate.
bool De1Model::reportsStandbySwitch(int build) const
{
    return build >= 1337;
}

// 10% below the firmware's own cap, so auto calibration has headroom: 2.0 up to
// build 1336, 3.0 from 1337 (newer pump hardware).
double De1Model::maxAutoFlowCalibration(int build) const
{
    return build >= 1337 ? 2.7 : 1.8;
}

// Each step runs for a FIXED time. Measured on firmware 1358 over two full descales,
// on different days from different starting levels, which agreed to the tenth of a
// second (720.1 s and 720.2 s total) with each step landing on a round number.
// DE1Device logs the boundaries on every run, so a machine that disagrees shows in its log.
const QList<DescaleStep>& De1Model::descaleSteps() const
{
    static const QList<DescaleStep> kSteps{
        {DE1::SubState::DescaleInit,      30},
        {DE1::SubState::DescaleFillGroup, 30},
        {DE1::SubState::DescaleReturn,   120},
        {DE1::SubState::DescaleGroup,    120},
        {DE1::SubState::DescaleSteam,    420},
    };
    return kSteps;
}
