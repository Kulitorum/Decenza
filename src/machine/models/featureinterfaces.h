#pragma once

#include <cstdint>
#include <optional>

#include <QDateTime>
#include <QList>

struct RegisterWrite {
    enum Kind {
        Setting,  // skipped when it was the last value sent
        Kept,     // always sent, then read back
        Moving,   // as Kept, but it runs on, so what is read back is not the value sent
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
    // Those of them the machine changes by itself, to read again while a screen shows them.
    virtual QList<uint32_t> liveRegisters() const { return {}; }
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
    QDateTime plateReadAt;       // the machine does not announce plateC
    std::optional<Fault> fault;
    std::optional<bool> warmAhead;
    std::optional<int> warmAheadMinutes;
    std::optional<bool> warmingAhead;
};

class CupWarmerFeature : public ReportedFeature<CupWarmerState> {
public:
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
    // Only the colours that are set.
    virtual QList<RegisterWrite> save(const LightsState& colours) const = 0;
    // Until the machine next sleeps or wakes.
    virtual QList<RegisterWrite> show(uint32_t front, uint32_t rear) const = 0;

protected:
    ~LightsFeature() = default;
};

// Within one day, which starts with Sunday as 0. The end is exclusive, 1440 at most.
struct WakePeriod {
    int day;
    int startMinute;
    int endMinute;
};

struct WakeScheduleState {
    std::optional<bool> on;
    std::optional<int> idleMinutes;  // 0: never
    std::optional<int> clock;        // seconds since Sunday 0:00, local
};

// A machine that wakes and sleeps by its own clock, also without the app.
class WakeScheduleFeature : public ReportedFeature<WakeScheduleState> {
public:
    // Replaces the periods the machine holds. None turns its schedule off.
    virtual QList<RegisterWrite> store(const QList<WakePeriod>& periods, int clock) const = 0;
    virtual RegisterWrite setClock(int clock) const = 0;
    // How long it stays awake unused while no app is connected. 0: for ever.
    virtual RegisterWrite sleepAfterIdle(int minutes) const = 0;

protected:
    ~WakeScheduleFeature() = default;
};

struct ScaleCalibrationState {
    enum class Step { Idle, Zeroing, Measuring, Taring, Done, Failed, Unknown };
    enum class Problem {
        None,
        Incomplete,      // the other sensor is not measured yet
        NoZero,
        NotSettled,
        BadWeight,
        BadDelta,        // the weight changed the reading too little or too much
        IllConditioned,  // the two measurements do not tell the sensors apart
        OutOfRange,
        NotIsolated,     // the weight rests on both sensors
        Unknown
    };
    struct Report {
        uint32_t raw;
        Step step;
        int stepNumber;  // the machine's own, as problemNumber
        int sensor;  // 1 or 2; 0: none recognised
        bool settling;
        int secondsLeft;
        Problem problem;
        int problemNumber;  // the machine's own, for one the app has no name for
    };

    std::optional<Report> report;
    std::optional<double> weightG;
};

// Calibrating the built-in scale: a zero, then a known weight on each of its two sensors, in
// either order. A command is refused without an answer; only the report shows it.
class ScaleCalibrationFeature : public ReportedFeature<ScaleCalibrationState> {
public:
    virtual RegisterWrite zero() const = 0;
    virtual RegisterWrite weight(double grams) const = 0;
    // Finds the loaded sensor by itself. The machine saves once it has both.
    virtual RegisterWrite measure() const = 0;
    virtual RegisterWrite cancel() const = 0;

protected:
    ~ScaleCalibrationFeature() = default;
};

struct PistonPurgeState {
    enum class Cause { None, Transport, Service, ReadFailure, Unknown };
    // In the machine's order.
    enum class Result {
        None,
        Done,
        TimeLimit,
        Stopped,
        Interrupted,
        SetupNeeded,
        NotReady,
        OldFirmware,
        StepFailed,
        Overpressure,
        OutletBlocked,
        SensorFault,
        LowWater,
        PumpFault,
        Unknown
    };
    struct Support {
        uint32_t raw;
        bool purge;
    };
    struct Status {
        uint32_t raw;
        bool required;
        Cause cause;
        Result result;     // of the last purge
        int resultNumber;  // the machine's own, for one the app has no name for
    };

    std::optional<Support> support;
    // As last reported: only a new answer says that a purge is no longer required.
    std::optional<Status> status;
    bool statusAnswered = false;  // the last read of it
};

// Freeing the pump pistons, which a machine may insist on before it makes drinks. It runs as
// DE1::State::PistonPurge.
class PistonPurgeFeature : public ReportedFeature<PistonPurgeState> {
public:
    // Until the app says that it can guide a purge, the machine does not use that state.
    virtual RegisterWrite announce() const = 0;

protected:
    ~PistonPurgeFeature() = default;
};
