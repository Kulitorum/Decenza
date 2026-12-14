#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include "profile/profile.h"

// Resolves a profile to KB entries by its SHAPE, for profiles whose TITLE
// resolves to nothing (change: resolve-profile-kb-by-shape).
//
// A user copies a documented profile, re-tunes temperature or yield, and renames
// it beyond the title steps' reach. The KB's suppression flags (flow_trend_ok,
// channeling_expected) are claims about the extraction SHAPE and still hold for
// that copy; without them it gets told a by-design curve is a fault.
//
// Its own TU, not shotsummarizer_kb.cpp: that file stays a lean KB-data layer so
// shot_eval, whose CMake source list excludes profile*.cpp, links a small
// closure (every tst_* binary gets the whole Profile closure from
// decenza_testlib anyway). Shape resolution needs Profile, which reaches Qt
// Bluetooth through profileframe.cpp's DE1::FrameFlag: ~4,900 lines and a
// Bluetooth dependency. Every caller already has a Profile in hand.
//
// So shot_eval does NOT do shape resolution: the regression corpus gates the
// title steps but not this one.
namespace ProfileShapeIndex {

// A PAIR because resolution wants the ids, while the dial-in difference block
// wants the FILE and filters files by id: one KB entry can be authored against
// several bundled profiles (gentle-flat-long-preinfusion-family has four), so an
// id does not name a file.
struct BundledMatch {
    QString resourcePath;
    QString kbId;
};

// The bundled profiles whose shape equals `p`'s, ordered by resource path so the
// answer never depends on directory enumeration order. Empty when the profile
// matches nothing, which is the ordinary outcome.
QVector<BundledMatch> bundledProfilesForShape(const Profile& p);

// KB ids whose shipped profile has the same shape as `p`; empty (stay
// unresolved) when it matches nothing, the ordinary outcome.
//
// A SET, not a winner: several shipped profiles can share one shape (measured:
// 2 such buckets over the shipped set, pinned by
// tst_shotsummarizer::shippedShapeCollisionsAreExactlyTheKnownTwo), and picking
// one would assert an identity the shape never established. Callers apply
// per-fact transfer rules (see the profile-knowledge-base capability). Order is
// deterministic.
QStringList candidatesForShape(const Profile& p);

#ifdef DECENZA_TESTING
// Nothing at runtime invalidates the index: it is derived from shipped resources.
void resetForTesting();
#endif

} // namespace ProfileShapeIndex

// The full resolution of a profile to KB entries, and HOW it got there.
//
// Origin matters to callers, not just the ids: a Title match is an identity
// the user's own naming asserts, while a Shape match is one this code
// inferred. Surfaces that name the matched profile to a user must say which
// they are looking at rather than presenting an inference as a fact.
struct KbResolution {
    enum class Origin { None, Title, Shape };

    QStringList ids;
    Origin origin = Origin::None;

    bool isEmpty() const { return ids.isEmpty(); }
    // Identity facts (the prose body, the canonical display name, roast
    // affinity) require a SINGLE member, not merely agreement: with two
    // candidates there is no one profile to name. Analysis facts still transfer
    // under their own rules, since a false positive can be suppressed without
    // knowing which profile the shot's was derived from.
    bool hasIdentity() const { return ids.size() == 1; }

    // What may be written to the shot's `profile_kb_id` column — a TITLE
    // resolution only, empty for everything else.
    //
    // That column is not merely an analysis key: it is the grouping key for
    // dial-in history (`WHERE profile_kb_id = ?`). Shape equivalence
    // deliberately ignores temperature, pressure/flow setpoints, volume and
    // exit thresholds, which is exactly what makes it safe for transferring
    // suppression FACTS and exactly what makes it wrong as an identity —
    // persisting one would merge a user's 6-bar variant into the documented
    // 9-bar profile's dialInSessions and have the advisor compute grind advice
    // across two different coffees.
    //
    // Nothing is lost by withholding it: every analysis path re-resolves from
    // the shot's own profileJson via prepareAnalysisInputs.
    QString persistableId() const
    {
        return origin == Origin::Title ? ids.first() : QString();
    }
};

// The bundled profile a dial-in difference block compares `p` against, and the
// differences themselves. `base` is empty exactly when no block may be shown.
//
// The base is the candidate `p` differs from on the FEWEST dial-in fields, so the
// winner's difference list is the same list that selected it.
struct DialInComparison {
    QString baseResourcePath;
    QString baseTitle;
    QString baseKbId;
    QVector<ProfileFieldDelta> deltas;   // empty AND a base set == unchanged copy

    bool hasBase() const { return !baseResourcePath.isEmpty(); }
};

// Gated on SHAPE equality however the KB id was reached, so a profile that
// merely shares a name with a documented one does not get diffed against it —
// that comparison would be unbounded and would falsely present the profile as a
// modified copy. `resolution` is `p`'s own resolution, whose ORIGIN chooses the
// candidate list:
//   - Title: only bundled profiles carrying the resolved id, because that is the
//     entry whose prose is on screen.
//   - Shape: the whole bucket, since the shape is all that was established.
// Both then converge on fewest-differences. A strictly nearest candidate wins
// outright. A TIE is answered only when the tied candidates would tell the user
// the same story: they must all carry the same KB id AND produce equivalent
// delta lists, in which case the answer is named for the entry rather than for
// an arbitrary member of it. Same id but different numbers is still an
// abstention — the six tea profiles tie on row COUNT while each states a
// different "before" temperature, so there is no single true column to show.
//
// A bundled profile compared with itself yields no base: there is nothing to
// tell the user about a profile that IS the documentation.
DialInComparison compareWithBundledBase(const Profile& p, const KbResolution& resolution);

// Resolve `p` to KB entries: the TITLE steps first (exact alias →
// profile-alias longest-boundary-prefix → editor-type default), always winning;
// the SHAPE step only when those all miss. A title-resolvable profile never
// touches the shape index during resolution, though compareWithBundledBase()
// may reach it afterwards for a different question.
KbResolution resolveProfileKb(const Profile& p);
