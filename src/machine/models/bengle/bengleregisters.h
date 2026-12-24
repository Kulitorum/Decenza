#pragma once

#include <QBluetoothUuid>

#include "ble/protocol/de1characteristics.h"

// What a Bengle has beyond a DE1. Every address, scale and offset is from Decaid c32f64fb
// (lib/src/models/device/impl/bengle/, impl/de1/unified_de1/bengle_shot_sample.dart) and
// de1app 913c72d5 (de1plus/de1_comms.tcl, de1_de1.tcl), which agree on all of them.
namespace Bengle {

// Shot data at 0.01 resolution, plus weight and milk temperature. Serial letter S.
inline const QBluetoothUuid SHOT_SAMPLE(QStringLiteral("0000A013-0000-1000-8000-00805F9B34FB"));

namespace MMR {
constexpr uint32_t STOP_WEIGHT = 0x803864;  // The machine ends the shot here; kept across power cycles
constexpr uint32_t SCALE_TARE  = 0x80388C;  // Write 1
constexpr uint32_t MILK_TARGET = 0x8038A8;  // The machine ends the steam here

inline constexpr DE1::MMR::RegisterInfo kRegisters[] = {
    { STOP_WEIGHT, "StopWeight",         100, "g",       "off" },
    { SCALE_TARE,  "ScaleTare",            0, "" },
    { MILK_TARGET, "TargetMilkTemp",      10, "\u00B0C", "off" },
};
}  // namespace MMR

}  // namespace Bengle
