#pragma once

#include <QString>

#include <deque>
#include <optional>

// Deterministic stable-weight capture engine. The caller supplies a monotonic
// millisecond clock and schedules evaluation at Result::nextWakeMs.
class StableWeightCapture final
{
public:
    struct Config {
        double minNet = 5.0;
        double maxNet = 45.0;
        double tolerance = 0.5;
        int stableMs = 2500;
        int baselineMs = 1000;
        double loadThreshold = 3.0;
        double rearmDelta = 6.0;
    };

    struct Result {
        bool valid = true;
        QString error;
        double virtualZero = 0.0;
        bool seeded = false;
        bool loadPresent = false;
        double netWeight = 0.0;
        bool captured = false;
        bool baselineSettled = false;
        std::optional<double> capturedGrams;
        std::optional<double> rejectedGrams;
        std::optional<qint64> nextWakeMs;
    };

    // Off: no trustworthy scale reading, so everything learned is dropped.
    // Tracking: the empty reading is still learned but nothing is captured, so a load
    // that is already on the scale when capture is armed is measured from it rather
    // than adopted as the zero (#2058). Armed: capture.
    enum class Arming { Off, Tracking, Armed };

    StableWeightCapture() = default;

    bool setConfig(const Config& config, QString* error = nullptr);
    Config config() const { return m_config; }

    // Call on any input change and again at nextWakeMs. Invalid samples or a
    // backwards clock value are rejected without changing the current state.
    Result update(double rawWeight, double cupWeight, Arming arming, qint64 nowMs);

    // Mirrors a tare/reset: force baseline re-adoption while retaining the last
    // virtualZero value for diagnostics, and immediately evaluate current inputs.
    Result reset(qint64 nowMs);

private:
    struct Evaluation {
        bool baselineSettled = false;
        std::optional<double> capturedGrams;
        std::optional<double> rejectedGrams;
        std::optional<qint64> nextWakeMs;
    };

    Result makeResult(bool valid = true, const QString& error = {}) const;
    Evaluation evaluate(qint64 nowMs);
    bool settled(qint64 nowMs, int dwellMs, Evaluation* evaluation);
    // Median reading of the last windowMs, weighted by how long each one stood. The newest
    // reading has stood for no time, so neither the first touch of a load nor a stray
    // last sample can become the zero or the weight (#2462).
    double settledReading(qint64 nowMs, int windowMs) const;
    void clearTracking();
    bool acceptTime(qint64 nowMs, QString* error);

    Config m_config;
    double m_rawWeight = 0.0;
    double m_cupWeight = 0.0;
    Arming m_arming = Arming::Armed;
    double m_virtualZero = 0.0;
    bool m_seeded = false;
    bool m_captured = false;
    double m_capturedNet = 0.0;
    bool m_hasCandidate = false;
    double m_candidate = 0.0;
    bool m_candidateRejected = false;
    qint64 m_candidateSinceMs = 0;
    struct Reading { qint64 sinceMs; double weight; };
    std::deque<Reading> m_readings; // changes since the candidate, trimmed to the longer median window
    bool m_hasLastNow = false;
    qint64 m_lastNowMs = 0;
};
