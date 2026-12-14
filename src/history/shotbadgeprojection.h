#pragma once

#include <limits>
#include "ai/shotanalysis.h"

#include <QString>
#include <cmath>

// Shared by save-time computation and recompute-on-load. Full mapping table:
// docs/SHOT_REVIEW.md §4.
//
// Mapping notes:
//   - channelingDetected fires ONLY on Sustained severity. Transient
//     channeling surfaces as a "Transient channel at Xs" caution line in the
//     dialog and as channelingSeverity == "transient" in MCP, but the
//     boolean badge stays false (matches PR Kulitorum/Decenza#922's invariant).
//   - grindIssueDetected mirrors ShotAnalysis::detectGrindIssue's semantics.
//
// Header-only so `tst_shotanalysis`'s `badgeProjection_*` tests call it
// without linking the full storage TU.

namespace decenza {

struct BadgeFlags {
    bool pourTruncatedDetected = false;
    bool channelingDetected = false;
    bool grindIssueDetected = false;
    bool skipFirstFrameDetected = false;
};

inline BadgeFlags deriveBadgesFromAnalysis(const ShotAnalysis::DetectorResults& d)
{
    BadgeFlags flags;
    flags.pourTruncatedDetected = d.pourTruncated;
    flags.skipFirstFrameDetected = d.skipFirstFrame;
    flags.channelingDetected = (d.channelingSeverity == QStringLiteral("sustained"));
    flags.grindIssueDetected = d.grindHasData
        && (d.grindChokedPuck
            || d.grindYieldOvershoot
            || d.grindLimiterPinned
            || std::abs(d.grindFlowDeltaMlPerSec) > ShotAnalysis::FLOW_DEVIATION_THRESHOLD);
    return flags;
}

// How strongly a shot's Shot Summary criticises it, for ordering a bag's good
// shots in the grind calibration (grinder-ugs-calibration: "Good shots SHALL
// be ordered by their Shot Summary criticisms"). Lower sorts first; compare
// group, then distance. Never stored: the expert band must not be persisted.
struct CriticismRank {
    int group = 0;          // 0 none, 1 puck prep, 2 outside expert band, 3 a badge now
    double distance = 0.0;  // within the group: band miss fraction, or |flow delta|

    bool operator<(const CriticismRank& o) const
    {
        return group != o.group ? group < o.group : distance < o.distance;
    }
    bool operator==(const CriticismRank& o) const
    {
        return group == o.group && distance == o.distance;
    }
};

inline CriticismRank criticismRank(const ShotAnalysis::DetectorResults& d)
{
    const BadgeFlags b = deriveBadgesFromAnalysis(d);
    if (b.pourTruncatedDetected || b.channelingDetected || b.grindIssueDetected
        || b.skipFirstFrameDetected)
        // No flow reading (a truncated pour suppresses it) sorts last, not first.
        return {3, d.grindHasData ? std::abs(d.grindFlowDeltaMlPerSec)
                                  : std::numeric_limits<double>::infinity()};
    if (d.expertBandMissFraction > 0.0)
        return {2, d.expertBandMissFraction};
    if (d.channelingSeverity == QStringLiteral("transient")
        || d.flowTrend == QStringLiteral("rising") || d.flowTrend == QStringLiteral("falling"))
        return {1, 0.0};
    return {};
}

// For a target whose field names match BadgeFlags (ShotSaveData, ShotRecord).
template <typename T>
inline void applyBadgesToTarget(T& target, const ShotAnalysis::DetectorResults& d)
{
    const auto flags = deriveBadgesFromAnalysis(d);
    target.pourTruncatedDetected = flags.pourTruncatedDetected;
    target.skipFirstFrameDetected = flags.skipFirstFrameDetected;
    target.channelingDetected = flags.channelingDetected;
    target.grindIssueDetected = flags.grindIssueDetected;
}

} // namespace decenza
