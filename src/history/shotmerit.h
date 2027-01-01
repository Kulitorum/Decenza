#pragma once

#include "shotbadgeprojection.h"

#include <QList>
#include <QSqlQuery>
#include <QString>
#include <cmath>
#include <optional>

// Which of several shots is the one to reproduce: one rule for Genius Grind's starting
// shot (grinder-ugs-calibration) and the live graph's Best Prior Shot (charting).
struct ShotMerit {
    // Ratings are the user's taste call. 75+ is a shot to reproduce: it counts whatever
    // its badges or weight, and the highest rating wins. 1-49 is a bad shot, never picked
    // even if it hit its weight. 50-74 counts as an unrated shot does, through dialedIn
    // (raise-genius-grind-rating-bar).
    static constexpr int kReproduceRating = 75;
    static constexpr int kBadRatingBelow = 50;

    qint64 id = 0;
    qint64 ts = 0;
    int enjoyment = 0;      // 0 = unrated
    QString rejection;      // "tooLight" or "badged"; empty = neither
    double targetG = 0;
    bool dialedIn = false;  // rated 75+, within 10% of its target weight, or has a TDS reading
    decenza::CriticismRank criticism;  // set by rank()

    bool isToReproduce() const { return enjoyment >= kReproduceRating; }
    bool isRatedBad() const { return enjoyment > 0 && enjoyment < kBadRatingBelow; }
    bool counts() const { return rejection.isEmpty() ? dialedIn : isToReproduce(); }
    void rank(const std::optional<ShotAnalysis::DetectorResults>& analysis)
    {
        if (analysis)
            criticism = decenza::criticismRank(*analysis);
    }

    // What read() takes: the first columns of a SELECT over `shots s`.
    static constexpr int kColumnCount = 8;
    static QString columns()
    {
        return QStringLiteral(
            "s.id, s.timestamp, COALESCE(s.enjoyment, 0), s.final_weight, "
            "COALESCE(s.drink_tds, 0), COALESCE(s.yield_override, 0), "
            "CASE WHEN json_valid(s.profile_json) THEN json_extract(s.profile_json, '$.target_weight') END, "
            "COALESCE(s.grind_issue_detected, 0) + COALESCE(s.channeling_detected, 0) "
            "+ COALESCE(s.pour_truncated_detected, 0) + COALESCE(s.skip_first_frame_detected, 0)");
    }

    static ShotMerit read(const QSqlQuery& q)
    {
        ShotMerit m;
        m.id = q.value(0).toLongLong();
        m.ts = q.value(1).toLongLong();
        m.enjoyment = q.value(2).toInt();
        const double finalWeight = q.value(3).toDouble();
        // Same precedence as effectiveTargetWeightG(): yield_override wins (native SAW
        // shots persist it there, NOT in profile_json); profile_json target_weight is the
        // fallback for imports (#1236).
        const double yieldOverride = q.value(5).toDouble();
        const double target = yieldOverride > 0.0 ? yieldOverride : q.value(6).toString().toDouble();
        m.targetG = target;
        m.dialedIn = m.isToReproduce()
            || (target > 0.0 && std::abs(finalWeight - target) <= 0.10 * target)
            || q.value(4).toDouble() > 0.0;
        if (finalWeight < 15.0)
            m.rejection = QStringLiteral("tooLight");
        else if (q.value(7).toInt() > 0)
            m.rejection = QStringLiteral("badged");
        return m;
    }

    // Rated: the highest rating 75+. Latest: the least-criticised shot not rated bad
    // (genius-grind-least-criticised-start), so rank() the rows first. The newest on a tie.
    enum class Pick { Rated, Latest };
    template <typename Row, typename Accept>
    static const Row* pick(const QList<Row>& rows, Pick mode, const Accept& accept)
    {
        const Row* best = nullptr;
        for (const Row& r : rows) {
            if (!accept(r)) continue;
            if (mode == Pick::Latest) {
                if (!r.isRatedBad() && (!best || r.criticism < best->criticism
                                        || (r.criticism == best->criticism && r.ts > best->ts)))
                    best = &r;
            } else if (r.isToReproduce()
                       && (!best || r.enjoyment > best->enjoyment
                           || (r.enjoyment == best->enjoyment && r.ts > best->ts))) {
                best = &r;
            }
        }
        return best;
    }

    // Eligible rows arrive newest first. Once a clean shot wins, no older
    // shot can improve on it, even in a large unrated group.
    template <typename Row, typename Accept, typename Analyze>
    static const Row* bestOf(QList<Row>& rows, const Accept& accept, const Analyze& analyze)
    {
        if (const Row* best = pick(rows, Pick::Rated, accept))
            return best;
        for (Row& row : rows) {
            if (!accept(row) || row.isRatedBad())
                continue;
            const auto analysis = analyze(row.id);
            if (!analysis) return nullptr;
            row.rank(analysis);
            if (row.criticism == decenza::CriticismRank{})
                return &row;
        }
        return pick(rows, Pick::Latest, accept);
    }
};
