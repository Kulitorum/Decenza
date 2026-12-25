#pragma once

#include <cstdint>
#include <optional>

#include <QList>

struct RegisterWrite {
    enum Kind {
        Setting,  // skipped when it was the last value sent
        Kept,     // always sent, then read back
        Command,  // always sent
    };
    uint32_t address;
    uint32_t value;
    Kind kind = Setting;
};

// Optional features. A model returns null for one its machine does not have.
class IntegratedScaleFeature {
public:
    virtual RegisterWrite tare() const = 0;
    // Where the machine ends the shot by itself. 0 turns that off.
    virtual RegisterWrite stopWeight(double grams) const = 0;

protected:
    ~IntegratedScaleFeature() = default;
};

class MilkTemperatureStopFeature {
public:
    // Where the machine ends the steam by itself. 0 turns that off.
    virtual RegisterWrite milkTarget(double celsius) const = 0;

protected:
    ~MilkTemperatureStopFeature() = default;
};

// A feature whose values the machine holds. An empty field in State is one it has not reported.
template <class State>
class ReportedFeature {
public:
    // Read on connection, in this order.
    virtual QList<uint32_t> registers() const = 0;
    // Takes an answer, or no answer, into the state. False for a register of another feature.
    virtual bool read(uint32_t address, std::optional<uint32_t> value, State& state) const = 0;

protected:
    ~ReportedFeature() = default;
};

struct CupWarmerState {
    enum class Fault { None, Sensor, Overheating, Unknown };

    std::optional<bool> on;
    std::optional<int> targetC;  // 0: the machine holds none
    std::optional<double> plateC;
    std::optional<Fault> fault;
    std::optional<bool> warmAhead;
    std::optional<int> warmAheadMinutes;
    std::optional<bool> warmingAhead;
};

class CupWarmerFeature : public ReportedFeature<CupWarmerState> {
public:
    // What changes by itself while the warmer is in use.
    virtual QList<uint32_t> liveRegisters() const = 0;
    virtual RegisterWrite switchTo(bool on) const = 0;
    virtual RegisterWrite target(int celsius) const = 0;
    virtual QList<RegisterWrite> warmAhead(bool on, int minutes) const = 0;

protected:
    ~CupWarmerFeature() = default;
};

// 0xRRGGBB.
struct LightsState {
    std::optional<uint32_t> frontAwake;
    std::optional<uint32_t> rearAwake;
    std::optional<uint32_t> frontAsleep;
    std::optional<uint32_t> rearAsleep;
};

class LightsFeature : public ReportedFeature<LightsState> {
public:
    // Every colour must be known: a save sends all four.
    virtual QList<RegisterWrite> save(const LightsState& colours) const = 0;
    // Until the machine next sleeps or wakes.
    virtual QList<RegisterWrite> show(uint32_t front, uint32_t rear) const = 0;

protected:
    ~LightsFeature() = default;
};
