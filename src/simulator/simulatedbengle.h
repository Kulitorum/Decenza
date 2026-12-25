#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

#include <QList>
#include <QMap>

#include "machine/models/bengle/bengleregisters.h"

// What a Bengle adds to the simulated machine: its own scale, a milk probe, the two stops it
// makes by itself, a cup warmer, lights, a schedule, scale calibration and the piston purge. It
// undoes the register scaling with numbers of its own, so a stop happens at the right value only if
// the app wrote the right register the right way. Not modelled: sleeping when idle, which a real one
// does only while no app is connected, and refusing drinks while it requires a purge.
class SimulatedBengle {
public:
    // True if the write changed what the machine reports.
    bool write(uint32_t address, uint32_t value, double grossWeightG) {
        switch (address) {
        case Bengle::MMR::STOP_WEIGHT: m_stopWeightG = value / 100.0; return false;
        case Bengle::MMR::MILK_TARGET: m_milkTargetC = value / 10.0; return false;
        case Bengle::MMR::SCALE_TARE:
            if (value != 1) return false;
            m_tareG = grossWeightG;
            return true;
        case Bengle::MMR::CLOCK: m_clockSec = value; return false;
        case Bengle::MMR::ADD_WAKE_PERIOD: addPeriod(value); return false;
        case Bengle::MMR::SCHEDULE_ON:
            if (value == 0) m_periods.clear();
            m_held[address] = value;
            return false;
        case Bengle::MMR::SCALE_CAL_COMMAND: commandCalibration(value); return false;
        default:
            // Like a real one, it ignores a register it does not have.
            if (m_held.contains(address)) m_held[address] = value;
            return false;
        }
    }

    // Empty for a register it does not have: a real one never answers.
    std::optional<uint32_t> read(uint32_t address) const {
        if (address == Bengle::MMR::CUP_WARMER_TEMPERATURE)
            return static_cast<uint32_t>(m_plateC * 10.0);
        if (address == Bengle::MMR::CLOCK) return static_cast<uint32_t>(m_clockSec.value_or(0));
        const auto held = m_held.constFind(address);
        return held == m_held.constEnd() ? std::nullopt : std::optional(*held);
    }

    // True if the schedule wakes the machine now. Switched on by hand, the plate heats only while
    // the machine is awake and idle; the schedule heats it also asleep, until the period ends.
    bool passTime(double seconds, DE1::State state) {
        using namespace Bengle::MMR;
        runCalibration(seconds);
        if (m_parkingLeftSec > 0 && (m_parkingLeftSec -= seconds) <= 0) requirePurge(false);
        const bool wasInPeriod = inPeriod(0);
        if (m_clockSec) m_clockSec = std::fmod(*m_clockSec + seconds, kWeekSec);

        const bool ahead = m_held[WARM_AHEAD_ON] != 0 && inPeriod(m_held[WARM_AHEAD_MINUTES] * 60.0);
        m_held[WARM_AHEAD_HEATING] = ahead;
        const bool byHand = m_held[CUP_WARMER_ON] != 0 && state == DE1::State::Idle;
        const double heldC = m_held[CUP_WARMER_TARGET];
        const double targetC = (ahead || byHand) && heldC > 0 ? heldC : kRoomC;
        m_plateC = m_plateC < targetC ? std::min(m_plateC + kPlateRiseCPerSec * seconds, targetC)
                                      : std::max(m_plateC - kPlateFallCPerSec * seconds, targetC);

        return state == DE1::State::Sleep && !wasInPeriod && inPeriod(0);
    }

    // Falling asleep or waking puts that state's saved pair on the lights.
    void showSavedLights(bool asleep) {
        using namespace Bengle::MMR;
        m_held[FRONT_LIGHT_SHOWN] = m_held[asleep ? FRONT_LIGHT_ASLEEP : FRONT_LIGHT_AWAKE];
        m_held[REAR_LIGHT_SHOWN] = m_held[asleep ? REAR_LIGHT_ASLEEP : REAR_LIGHT_AWAKE];
    }

    // After transport. A real one also uses the purge state only once the app has said that it can.
    void requirePurge(bool required = true) {
        uint32_t& status = m_held[Bengle::MMR::PURGE_STATUS];
        status = (status & 0xFF000000) | (required ? 0x0101 : 0x0000);
    }
    bool asksForPurge() const { return canPurge() && (m_held[Bengle::MMR::PURGE_STATUS] & 1) != 0; }
    bool canPurge() const { return (m_held[Bengle::MMR::APP_FEATURES] & 0x04) != 0; }
    // It stays required until the machine has parked, and after a stop.
    void endPurge(bool done) {
        uint32_t& status = m_held[Bengle::MMR::PURGE_STATUS];
        status = (status & 0xFFFFFF) | (done ? 1u : 3u) << 24;
        if (done) m_parkingLeftSec = 3;
    }

    double netWeightG(double grossWeightG) const { return grossWeightG - m_tareG; }
    bool endsShotAt(double grossWeightG) const {
        return m_stopWeightG > 0 && netWeightG(grossWeightG) >= m_stopWeightG;
    }
    // The simulator starts each pour from an empty cup, which a tare must not outlive.
    void emptyCup() { m_tareG = 0; }

    double milkC() const { return m_milkC; }
    void fillPitcher() { m_milkC = kFridgeMilkC; }
    void heatMilk(double seconds) { m_milkC = std::min(m_milkC + kMilkRiseCPerSec * seconds, 100.0); }
    bool endsSteam() const { return m_milkTargetC > 0 && m_milkC >= m_milkTargetC; }

private:
    struct Period { double startSec; double lengthSec; };  // from Sunday 0:00

    void addPeriod(uint32_t packed) {
        const uint32_t day = packed >> 22, start = packed >> 11 & 0x7FF, end = packed & 0x7FF;
        if (day > 6 || start >= end || end > 1440 || m_periods.size() == 32) return;
        m_periods.append({(day * 1440 + start) * 60.0, (end - start) * 60.0});
    }
    // Counting the time ahead of each period too.
    bool inPeriod(double aheadSec) const {
        if (!m_clockSec || m_held[Bengle::MMR::SCHEDULE_ON] == 0) return false;
        return std::any_of(m_periods.cbegin(), m_periods.cend(), [&](const Period& period) {
            return std::fmod(*m_clockSec - period.startSec + aheadSec + kWeekSec, kWeekSec)
                < aheadSec + period.lengthSec;
        });
    }

    // Each step takes 15 s, as on a real one. The second measurement after a zero always fails,
    // to show what a failure looks like; the third is of the other sensor.
    void commandCalibration(uint32_t command) {
        if (command == 0) {
            m_calibrationLeftSec = 0;
            reportCalibration(0, 0, 0, 0xFF);
        } else if (m_calibrationLeftSec <= 0 && command <= 2) {
            m_measurements = command == 1 ? 0 : m_measurements + 1;
            m_calibrationLeftSec = 15;
            runCalibration(0);
        }
    }
    void runCalibration(double seconds) {
        if (m_calibrationLeftSec <= 0) return;
        m_calibrationLeftSec -= seconds;
        const bool zeroing = m_measurements == 0;
        const uint32_t sensor = zeroing || m_measurements == 2 ? 0 : m_measurements == 1 ? 1 : 2;
        if (m_calibrationLeftSec > 0)
            reportCalibration(zeroing ? 1 : 2, m_calibrationLeftSec > 5 ? 0 : 1, sensor, 0xFF);
        else if (m_measurements == 2)
            reportCalibration(6, 3, 0, 3);
        else
            reportCalibration(5, 2, sensor, m_measurements < 3 ? 1 : 0);
    }
    void reportCalibration(uint32_t step, uint32_t subStep, uint32_t sensor, uint32_t problem) {
        m_held[Bengle::MMR::SCALE_CAL_STATE] = step << 24 | sensor << 20 | subStep << 16
            | static_cast<uint32_t>(std::ceil(std::max(m_calibrationLeftSec, 0.0))) << 8 | problem;
    }
    double m_parkingLeftSec = 0;
    double m_calibrationLeftSec = 0;
    int m_measurements = 0;  // since the last zero

    static constexpr double kWeekSec = 7 * 24 * 3600.0;
    std::optional<double> m_clockSec;  // lost with power, as the periods are
    QList<Period> m_periods;

    static constexpr double kFridgeMilkC = 5.0;
    static constexpr double kMilkRiseCPerSec = 2.0;  // a guess: 60 C in about half a minute

    static constexpr double kRoomC = 22.0;
    static constexpr double kPlateRiseCPerSec = 0.5;
    static constexpr double kPlateFallCPerSec = 0.1;

    // One nobody has used yet. A real one keeps the cup warmer's target through a power cycle.
    QMap<uint32_t, uint32_t> m_held{
        {Bengle::MMR::CUP_WARMER_ON, 0},       {Bengle::MMR::CUP_WARMER_TARGET, 0},
        {Bengle::MMR::CUP_WARMER_FAULT, 0},    {Bengle::MMR::WARM_AHEAD_ON, 0},
        {Bengle::MMR::WARM_AHEAD_MINUTES, 30}, {Bengle::MMR::WARM_AHEAD_HEATING, 0},
        {Bengle::MMR::FRONT_LIGHT_SHOWN, 0xFFFFFF}, {Bengle::MMR::REAR_LIGHT_SHOWN, 0xFFC880},
        {Bengle::MMR::FRONT_LIGHT_AWAKE, 0xFFFFFF}, {Bengle::MMR::REAR_LIGHT_AWAKE, 0xFFC880},
        {Bengle::MMR::FRONT_LIGHT_ASLEEP, 0x101010}, {Bengle::MMR::REAR_LIGHT_ASLEEP, 0x000000},
        {Bengle::MMR::SCHEDULE_ON, 0},         {Bengle::MMR::SLEEP_AFTER_IDLE, 60},
        {Bengle::MMR::SCALE_CAL_WEIGHT, 2000}, {Bengle::MMR::SCALE_CAL_STATE, 0xFF},
        {Bengle::MMR::MACHINE_FEATURES, 0x02}, {Bengle::MMR::APP_FEATURES, 0},
        {Bengle::MMR::PURGE_STATUS, 0},
    };
    double m_plateC = kRoomC;

    double m_stopWeightG = 0;
    double m_milkTargetC = 0;
    double m_tareG = 0;
    double m_milkC = kFridgeMilkC;
};
