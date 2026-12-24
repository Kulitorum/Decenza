#pragma once

#include <algorithm>
#include <cstdint>

#include "machine/models/bengle/bengleregisters.h"

// What a Bengle adds to the simulated machine: its own scale, a milk probe, and the two stops it
// makes by itself. It undoes the register scaling with numbers of its own, so a stop happens at
// the right value only if the app wrote the right register the right way.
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
        default: return false;
        }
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

    double m_stopWeightG = 0;
    double m_milkTargetC = 0;
    double m_tareG = 0;
    double m_milkC = kFridgeMilkC;
};
