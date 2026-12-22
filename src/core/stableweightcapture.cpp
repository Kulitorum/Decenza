#include "stableweightcapture.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

namespace {
// Long enough to outvote one stray sample, short enough that beans added late in the
// hold still count: a change must stand for half of it.
constexpr int kLoadedMedianMs = 500;

void setError(QString* error, const QString& value)
{
    if (error)
        *error = value;
}

} // namespace

bool StableWeightCapture::setConfig(const Config& config, QString* error)
{
    if (!std::isfinite(config.minNet) || !std::isfinite(config.maxNet) || !std::isfinite(config.tolerance)
        || !std::isfinite(config.loadThreshold) || !std::isfinite(config.rearmDelta)
        || config.minNet < 0.0 || config.maxNet < config.minNet || config.tolerance < 0.0
        || config.stableMs <= 0 || config.baselineMs <= 0 || config.loadThreshold < 0.0
        || config.rearmDelta < 0.0) {
        setError(error, QStringLiteral("Stable weight capture configuration is invalid"));
        return false;
    }
    m_config = config;
    if (error)
        error->clear();
    return true;
}

StableWeightCapture::Result StableWeightCapture::update(double rawWeight, double cupWeight,
                                                         Arming arming, qint64 nowMs)
{
    if (!std::isfinite(rawWeight) || !std::isfinite(cupWeight))
        return makeResult(false, QStringLiteral("Scale and cup weights must be finite"));

    QString timeError;
    if (!acceptTime(nowMs, &timeError))
        return makeResult(false, timeError);

    m_rawWeight = rawWeight;
    m_cupWeight = cupWeight;
    m_arming = arming;
    if (m_arming == Arming::Off) {
        clearTracking();
        return makeResult();
    }

    const Evaluation evaluation = evaluate(nowMs);
    Result result = makeResult();
    result.capturedGrams = evaluation.capturedGrams;
    result.rejectedGrams = evaluation.rejectedGrams;
    result.nextWakeMs = evaluation.nextWakeMs;
    result.baselineSettled = evaluation.baselineSettled;
    return result;
}

StableWeightCapture::Result StableWeightCapture::reset(qint64 nowMs)
{
    QString timeError;
    if (!acceptTime(nowMs, &timeError))
        return makeResult(false, timeError);

    clearTracking();
    const Evaluation evaluation = m_arming != Arming::Off ? evaluate(nowMs) : Evaluation{};
    Result result = makeResult();
    result.capturedGrams = evaluation.capturedGrams;
    result.rejectedGrams = evaluation.rejectedGrams;
    result.nextWakeMs = evaluation.nextWakeMs;
    result.baselineSettled = evaluation.baselineSettled;
    return result;
}

StableWeightCapture::Result StableWeightCapture::makeResult(bool valid, const QString& error) const
{
    Result result;
    result.valid = valid;
    result.error = error;
    result.virtualZero = m_virtualZero;
    result.seeded = m_seeded;
    result.loadPresent = m_seeded && (m_rawWeight - m_virtualZero) >= m_config.loadThreshold;
    result.netWeight = result.loadPresent
        ? m_rawWeight - m_virtualZero - m_cupWeight : 0.0;
    result.captured = m_captured;
    return result;
}

StableWeightCapture::Evaluation StableWeightCapture::evaluate(qint64 nowMs)
{
    Evaluation result;
    if (m_arming == Arming::Off)
        return result;

    if (!m_seeded) {
        if (settled(nowMs, m_config.baselineMs, &result)) {
            m_virtualZero = settledReading(nowMs, m_config.baselineMs);
            m_seeded = true;
            result.baselineSettled = true;
        }
        return result;
    }

    const bool loaded = (m_rawWeight - m_virtualZero) >= m_config.loadThreshold;
    if (m_arming == Arming::Tracking) {
        // A load seen while disarmed starts its capture dwell only once armed.
        m_captured = false;
        if (loaded) {
            m_hasCandidate = false;
            return result;
        }
    }

    const double net = m_rawWeight - m_virtualZero - m_cupWeight;
    if (m_captured) {
        if (loaded && std::abs(net - m_capturedNet) <= m_config.rearmDelta) {
            return result;
        }
        m_captured = false;
        m_hasCandidate = false;
    }

    if (!loaded) {
        if (settled(nowMs, m_config.baselineMs, &result)) {
            m_virtualZero = settledReading(nowMs, m_config.baselineMs);
            result.baselineSettled = true;
        }
        return result;
    }

    if (settled(nowMs, m_config.stableMs, &result)) {
        const int windowMs = std::min(m_config.stableMs, kLoadedMedianMs);
        const double settledNet = settledReading(nowMs, windowMs) - m_virtualZero - m_cupWeight;
        if (m_cupWeight > 0.0 && settledNet >= m_config.minNet && settledNet <= m_config.maxNet) {
            m_captured = true;
            m_capturedNet = settledNet;
            result.capturedGrams = settledNet;
        } else if (m_cupWeight > 0.0 && !m_candidateRejected) {
            m_candidateRejected = true;
            result.rejectedGrams = settledNet;
        }
    }
    return result;
}

bool StableWeightCapture::settled(qint64 nowMs, int dwellMs, Evaluation* evaluation)
{
    if (!m_hasCandidate || std::abs(m_rawWeight - m_candidate) > m_config.tolerance) {
        m_candidate = m_rawWeight;
        m_candidateSinceMs = nowMs;
        m_candidateRejected = false;
        m_hasCandidate = true;
        m_readings.clear();
    }
    if (m_readings.empty() || m_readings.back().weight != m_rawWeight)
        m_readings.push_back({nowMs, m_rawWeight});
    const int keepMs = std::max(m_config.baselineMs, kLoadedMedianMs);
    while (m_readings.size() > 1 && m_readings[1].sinceMs <= nowMs - keepMs)
        m_readings.pop_front();

    const qint64 elapsed = nowMs - m_candidateSinceMs;
    if (elapsed >= dwellMs)
        return true;

    const qint64 maxTime = std::numeric_limits<qint64>::max();
    const qint64 deadline = m_candidateSinceMs > maxTime - dwellMs
        ? maxTime : m_candidateSinceMs + dwellMs;
    if (evaluation)
        evaluation->nextWakeMs = deadline;
    return false;
}

double StableWeightCapture::settledReading(qint64 nowMs, int windowMs) const
{
    std::vector<std::pair<double, qint64>> stood; // weight, ms shown within the window
    qint64 until = nowMs;
    for (auto it = m_readings.rbegin(); it != m_readings.rend(); ++it) {
        const qint64 since = std::max(it->sinceMs, nowMs - windowMs);
        stood.emplace_back(it->weight, until - since);
        until = since;
    }
    std::sort(stood.begin(), stood.end());
    qint64 covered = 0;
    for (const auto& [weight, ms] : stood) {
        covered += ms;
        if (2 * covered >= windowMs)
            return weight;
    }
    return m_rawWeight;
}

void StableWeightCapture::clearTracking()
{
    m_seeded = false;
    m_captured = false;
    m_capturedNet = 0.0;
    m_hasCandidate = false;
    m_candidateRejected = false;
}

bool StableWeightCapture::acceptTime(qint64 nowMs, QString* error)
{
    if (nowMs < 0 || (m_hasLastNow && nowMs < m_lastNowMs)) {
        setError(error, QStringLiteral("Clock must be nonnegative and monotonic"));
        return false;
    }
    m_lastNowMs = nowMs;
    m_hasLastNow = true;
    return true;
}
