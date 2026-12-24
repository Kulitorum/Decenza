#include "profilewire.h"

#include "ble/protocol/binarycodec.h"
#include "profile/profile.h"

QByteArray ProfileWire::header(const Profile& profile, const Format& format)
{
    QByteArray header(5, 0);
    header[0] = static_cast<char>(format.headerVersion);
    header[1] = static_cast<char>(profile.steps().size());
    header[2] = static_cast<char>(profile.preinfuseFrameCount());
    // MinimumPressure and MaximumFlow, fixed per machine as de1app sends them
    // (binary.tcl:867-868). They limit no frame, since every one sets IgnoreLimit.
    header[3] = 0;
    header[4] = static_cast<char>(format.encodePressureOrFlow(format.headerMaximumFlow));
    return header;
}

QList<QByteArray> ProfileWire::frames(const Profile& profile, const Format& format)
{
    const auto& steps = profile.steps();
    QList<QByteArray> frames;

    // FrameToWrite, Flag, SetVal, Temp (U8P1), FrameLen (F8_1_7), TriggerVal,
    // MaxVol (U10P0, 2 bytes)
    for (qsizetype i = 0; i < steps.size(); ++i) {
        const ProfileFrame& step = steps[i];
        QByteArray frame(8, 0);
        frame[0] = static_cast<char>(i);
        frame[1] = static_cast<char>(step.computeFlags());
        frame[2] = static_cast<char>(format.encodePressureOrFlow(step.getSetVal()));
        frame[3] = static_cast<char>(BinaryCodec::encodeU8P1(step.temperature));
        frame[4] = static_cast<char>(BinaryCodec::encodeF8_1_7(step.seconds));
        frame[5] = static_cast<char>(format.encodePressureOrFlow(step.getTriggerVal()));
        frame.replace(6, 2, BinaryCodec::encodeShortBE(BinaryCodec::encodeU10P0(step.volume)));
        frames.append(frame);
    }

    // Extension frames: the step's limiter, addressed as its index + 32.
    for (qsizetype i = 0; i < steps.size(); ++i) {
        const ProfileFrame& step = steps[i];
        if (step.maxFlowOrPressure > 0) {
            QByteArray extension(8, 0);
            extension[0] = static_cast<char>(i + 32);
            extension[1] = static_cast<char>(format.encodePressureOrFlow(step.maxFlowOrPressure));
            extension[2] = static_cast<char>(format.encodePressureOrFlow(step.maxFlowOrPressureRange));
            frames.append(extension);
        }
    }

    // MaxTotalVolume (bytes 1-2) stays a bare 0, NOT encodeU10P0, which ORs in the
    // bit-10 marker 0x0400: de1app sends 0x0000 (binary.tcl:1001, finding WIRE-1), and
    // its comment there says the high bit toggles preinfusion tracking, so the
    // firmware may act on it. The per-frame MaxVol keeps the marker.
    QByteArray tail(8, 0);
    tail[0] = static_cast<char>(steps.size());
    frames.append(tail);

    return frames;
}
