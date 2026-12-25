#pragma once

#include <QBluetoothUuid>

#include "ble/protocol/de1characteristics.h"

// What a Bengle has beyond a DE1. Every address, scale and offset is from Decaid c32f64fb
// (lib/src/models/device/impl/bengle/, impl/de1/unified_de1/bengle_shot_sample.dart) and
// de1app 913c72d5 (de1plus/de1_comms.tcl, de1_de1.tcl), which agree except where one is named.
namespace Bengle {

// Shot data at 0.01 resolution, plus weight and milk temperature. Serial letter S.
inline const QBluetoothUuid SHOT_SAMPLE(QStringLiteral("0000A013-0000-1000-8000-00805F9B34FB"));

namespace MMR {
constexpr uint32_t STOP_WEIGHT = 0x803864;  // The machine ends the shot here; kept across power cycles
constexpr uint32_t SCALE_TARE  = 0x80388C;  // Write 1
constexpr uint32_t MILK_TARGET = 0x8038A8;  // The machine ends the steam here

// "Stored" survives a power cycle. A build that lacks a register never answers a read of it and
// ignores a write (Decaid, doc/plans/archive/bengle-feature-completion/).
constexpr uint32_t CUP_WARMER_TARGET      = 0x803874;  // Stored
constexpr uint32_t CUP_WARMER_ON          = 0x8038AC;  // Off after each power cycle
constexpr uint32_t CUP_WARMER_TEMPERATURE = 0x8038CC;  // 0 or less is no reading. Decaid only
constexpr uint32_t CUP_WARMER_FAULT       = 0x8038B8;  // de1app only: 1 open or short, 2 runaway
constexpr uint32_t WARM_AHEAD_ON          = 0x8038D0;  // Stored
constexpr uint32_t WARM_AHEAD_MINUTES     = 0x8038D4;  // Stored
constexpr uint32_t WARM_AHEAD_HEATING     = 0x8038D8;  // Decaid only

constexpr uint32_t FRONT_LIGHT_SHOWN  = 0x803890;
constexpr uint32_t REAR_LIGHT_SHOWN   = 0x803894;
constexpr uint32_t FRONT_LIGHT_AWAKE  = 0x803898;  // Stored, as the three below
constexpr uint32_t REAR_LIGHT_AWAKE   = 0x80389C;
constexpr uint32_t FRONT_LIGHT_ASLEEP = 0x8038A0;
constexpr uint32_t REAR_LIGHT_ASLEEP  = 0x8038A4;

constexpr uint32_t SLEEP_AFTER_IDLE = 0x8038BC;  // Stored
constexpr uint32_t CLOCK            = 0x8038C0;  // Seconds since Sunday 0:00 local; lost with power
constexpr uint32_t ADD_WAKE_PERIOD  = 0x8038C4;  // day << 22 | start minute << 11 | end minute
constexpr uint32_t SCHEDULE_ON      = 0x8038C8;  // Writing 0 also clears the periods

// Decaid only, from here down, except APP_FEATURES.
constexpr uint32_t SCALE_CAL_COMMAND = 0x803880;
constexpr uint32_t SCALE_CAL_STATE   = 0x803884;  // Packed: step, sensor, sub-step, seconds, problem
constexpr uint32_t SCALE_CAL_WEIGHT  = 0x803888;

constexpr uint32_t APP_FEATURES      = 0x803858;  // Which of the machine's features the app uses
constexpr uint32_t MACHINE_FEATURES  = 0x803970;
constexpr uint32_t PURGE_STATUS      = 0x803994;  // Packed: required, cause, stage, last result

using DE1::MMR::kColor;
using DE1::MMR::kPacked;

inline constexpr DE1::MMR::RegisterInfo kRegisters[] = {
    { STOP_WEIGHT, "StopWeight",         100, "g",       "off" },
    { SCALE_TARE,  "ScaleTare",            0, "" },
    { MILK_TARGET, "TargetMilkTemp",      10, "\u00B0C", "off" },

    { CUP_WARMER_TARGET,      "CupWarmerTarget",       1, "\u00B0C", "off" },
    { CUP_WARMER_ON,          "CupWarmerOn",           0, "", "off" },
    { CUP_WARMER_TEMPERATURE, "CupWarmerTemperature", 10, "\u00B0C", "no reading" },
    { CUP_WARMER_FAULT,       "CupWarmerFault",        0, "", "none" },
    { WARM_AHEAD_ON,          "WarmAheadOn",           0, "", "off" },
    { WARM_AHEAD_MINUTES,     "WarmAheadMinutes",      1, "min" },
    { WARM_AHEAD_HEATING,     "WarmAheadHeating",      0, "", "no" },

    { FRONT_LIGHT_SHOWN,  "FrontLightShown",  kColor, "" },
    { REAR_LIGHT_SHOWN,   "RearLightShown",   kColor, "" },
    { FRONT_LIGHT_AWAKE,  "FrontLightAwake",  kColor, "" },
    { REAR_LIGHT_AWAKE,   "RearLightAwake",   kColor, "" },
    { FRONT_LIGHT_ASLEEP, "FrontLightAsleep", kColor, "" },
    { REAR_LIGHT_ASLEEP,  "RearLightAsleep",  kColor, "" },

    { SLEEP_AFTER_IDLE, "SleepAfterIdle", 1, "min", "never" },
    { CLOCK,            "Clock",          1, "s since Sunday 0:00" },
    { ADD_WAKE_PERIOD,  "AddWakePeriod",  kPacked, "" },
    { SCHEDULE_ON,      "ScheduleOn",     0, "", "off" },

    { SCALE_CAL_COMMAND, "ScaleCalCommand", 0, "" },
    { SCALE_CAL_STATE,   "ScaleCalState",   kPacked, "" },
    { SCALE_CAL_WEIGHT,  "ScaleCalWeight", 10, "g" },

    { APP_FEATURES,     "AppFeatures",     kPacked, "" },
    { MACHINE_FEATURES, "MachineFeatures", kPacked, "" },
    { PURGE_STATUS,     "PurgeStatus",     kPacked, "" },
};
}  // namespace MMR

}  // namespace Bengle
