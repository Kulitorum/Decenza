#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

#include <QMap>

#include "machine/models/bengle/bengleregisters.h"

// What a Bengle adds to the simulated machine: its own scale, a milk probe, the two stops it
// makes by itself, a cup warmer and lights. It undoes the register scaling with numbers of its
// own, so a stop happens at the right value only if the app wrote the right register the right way.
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
        const auto held = m_held.constFind(address);
        return held == m_held.constEnd() ? std::nullopt : std::optional(*held);
    }

    // The plate heats only while the machine is awake and idle.
    void passTime(double seconds, bool idle) {
        const double targetC = idle && m_held[Bengle::MMR::CUP_WARMER_ON] != 0
            ? m_held[Bengle::MMR::CUP_WARMER_TARGET] : kRoomC;
        m_plateC = m_plateC < targetC ? std::min(m_plateC + kPlateRiseCPerSec * seconds, targetC)
                                      : std::max(m_plateC - kPlateFallCPerSec * seconds, targetC);
    }

    // Falling asleep or waking puts that state's saved pair on the lights.
    void showSavedLights(bool asleep) {
        using namespace Bengle::MMR;
        m_held[FRONT_LIGHT_SHOWN] = m_held[asleep ? FRONT_LIGHT_ASLEEP : FRONT_LIGHT_AWAKE];
        m_held[REAR_LIGHT_SHOWN] = m_held[asleep ? REAR_LIGHT_ASLEEP : REAR_LIGHT_AWAKE];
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
    static constexpr double kFridgeMilkC = 5.0;
    static constexpr double kMilkRiseCPerSec = 2.0;  // a guess: 60 C in about half a minute

    static constexpr double kRoomC = 22.0;
    static constexpr double kPlateRiseCPerSec = 0.5;
    static constexpr double kPlateFallCPerSec = 0.1;

    // What a power cycle leaves: the cup warmer is off and holds no target.
    QMap<uint32_t, uint32_t> m_held{
        {Bengle::MMR::CUP_WARMER_ON, 0},       {Bengle::MMR::CUP_WARMER_TARGET, 0},
        {Bengle::MMR::CUP_WARMER_FAULT, 0},    {Bengle::MMR::WARM_AHEAD_ON, 0},
        {Bengle::MMR::WARM_AHEAD_MINUTES, 0},  {Bengle::MMR::WARM_AHEAD_HEATING, 0},
        {Bengle::MMR::FRONT_LIGHT_SHOWN, 0xFFFFFF}, {Bengle::MMR::REAR_LIGHT_SHOWN, 0xFFC880},
        {Bengle::MMR::FRONT_LIGHT_AWAKE, 0xFFFFFF}, {Bengle::MMR::REAR_LIGHT_AWAKE, 0xFFC880},
        {Bengle::MMR::FRONT_LIGHT_ASLEEP, 0x101010}, {Bengle::MMR::REAR_LIGHT_ASLEEP, 0x000000},
    };
    double m_plateC = kRoomC;

    double m_stopWeightG = 0;
    double m_milkTargetC = 0;
    double m_tareG = 0;
    double m_milkC = kFridgeMilkC;
};
