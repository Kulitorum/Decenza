#include "core/diagnosticlogging.h"
#include "profileshapeindex.h"

#include "shotsummarizer.h"
#include "profile/profile.h"

#include <QDir>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QJsonDocument>
#include <QMutex>
#include <QMutexLocker>
#include <QElapsedTimer>
#include <algorithm>
#include <QDebug>

namespace {

// signature -> what that shape resolves to, built once from the shipped profile
// set. `kbIds` is what resolution reads, `profiles` what the dial-in difference
// block reads; built in one walk so neither sees a bucket the other does not.
struct ShapeBucket {
    QStringList kbIds;                              // unique, sorted
    QVector<ProfileShapeIndex::BundledMatch> profiles;  // sorted by resourcePath
};

QHash<QString, ShapeBucket> s_index;
bool s_loaded = false;
QMutex s_mutex;

// Build the index from `:/profiles/*.json`, keeping only profiles whose own
// TITLE resolves to a KB entry: a shipped profile with no KB entry has no facts
// to lend.
//
// Cost: one-time per process, paid by the first profile that reaches shape
// resolution or the dial-in difference block (compareWithBundledBase() looks the
// shape up before branching on origin, so title-resolved profiles build it too).
//
// MEASURED, 2023 MacBook Pro, DEBUG build with ASan+UBSan, 100 shipped
// profiles through Profile::fromJson: 48 ms, yielding 85 shapes. Release is
// materially faster (sanitizers dominate this workload) but is not measured, so
// treat 48 ms as the pessimistic bound. A warm lookup afterwards is a hash probe.
//
// The callers:
//   - shot START (main thread, for the live graph's earlier shot; the startup
//     catalog scan has already built the index),
//   - shot SAVE (main thread, machine idle after the shot),
//   - shot LOAD (background DB thread),
//   - the profile CATALOG SCAN, ProfileManager::refreshProfiles(): main thread,
//     synchronous, reached from profile save/delete/import, Visualizer import
//     and startup. The one a user can feel; accepted because it is a discrete
//     action, not a repeating binding, and paid once per process.
//   - the DIAL-IN DIFFERENCE BLOCK on knowledge-dialog open (main thread).
//     A scan has usually paid already, but a cold index CAN land here.
// It must NOT be called from a QML binding or anything per-sample.
//
// Caller must hold s_mutex, which also covers the READS in candidatesForShape
// and bundledProfilesForShape: a double-checked `if (s_loaded) return;` outside
// it is a data race on the bool and the QHash, and a torn read yields an empty
// QStringList that resolveProfileKb cannot tell from a real no-match, so a shot
// would silently lose its suppression flags. An uncontended QMutex beside a
// hash probe is not a measurable cost, and TSan is unavailable in this build.
void loadIndexLocked()
{
    if (s_loaded) return;

    QElapsedTimer timer;
    timer.start();

    QDir dir(QStringLiteral(":/profiles"));
    const QStringList files =
        dir.entryList({ QStringLiteral("*.json") }, QDir::Files, QDir::Name);

    int parsed = 0, resolved = 0, unreadable = 0;
    for (const QString& name : files) {
        QFile f(dir.filePath(name));
        if (!f.open(QIODevice::ReadOnly)) {
            // A packaging defect, not a data outcome: its shape silently stops
            // matching for every user. Loud, and counted, so the summary line
            // below cannot read as a healthy build.
            DIAG_WARN(PROFILES, "ProfileShapeIndex").nospace()
                << "cannot open shipped profile '" << name
                << "' - its shape will never match; the index is incomplete";
            ++unreadable;
            continue;
        }
        QJsonParseError err{};
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &err);
        if (err.error != QJsonParseError::NoError) {
            DIAG_WARN(PROFILES, "ProfileShapeIndex").nospace()
                << "shipped profile '" << name
                << "' failed to parse: " << err.errorString()
                << " - its shape will never match";
            ++unreadable;
            continue;
        }
        const Profile p = Profile::fromJson(doc);
        ++parsed;

        // isValid() is a STRICTER bar than "parsed": it also rejects an
        // unsupported step key and a malformed value. Checked here so the index
        // never hands out a candidate the comparator would then reject.
        if (!p.isValid()) {
            DIAG_WARN(PROFILES, "ProfileShapeIndex").nospace()
                << "shipped profile '" << name
                << "' is not valid (" << p.validationErrors().join(QStringLiteral("; "))
                << ") - excluded from the shape index";
            ++unreadable;
            continue;
        }

        const QString sig = p.shapeSignature();
        if (sig.isEmpty()) continue;   // no frames: nothing to match on

        const QString kbId =
            ShotSummarizer::computeProfileKbId(p.title(), p.editorType());
        if (kbId.isEmpty()) continue;
        ++resolved;

        ShapeBucket& bucket = s_index[sig];
        if (!bucket.kbIds.contains(kbId))
            bucket.kbIds.append(kbId);
        // Every file, even when two of them share one id: the difference block
        // compares against a profile's VALUES, and two profiles behind one entry
        // carry different ones.
        bucket.profiles.append({ dir.filePath(name), kbId });
    }

    // Sorted so a bucket never depends on directory enumeration order: callers
    // compare and log these sets.
    for (ShapeBucket& bucket : s_index) {
        bucket.kbIds.sort();
        std::sort(bucket.profiles.begin(), bucket.profiles.end(),
                  [](const ProfileShapeIndex::BundledMatch& l,
                     const ProfileShapeIndex::BundledMatch& r) {
                      return l.resourcePath < r.resourcePath;
                  });
    }

    s_loaded = true;

    // An empty index turns shape resolution off for the whole process, bringing
    // back the false-positive channeling and flow-trend findings it suppresses.
    // INFO, because every cause is reported by its owner or is not a fault:
    //  - `:/profiles` absent: impossible in the app (profiles.qrc is
    //    unconditional on the Decenza target), normal in a test binary that
    //    links the KB but not the 494 KB set.
    //  - a file unreadable or unparseable: already warned per file above.
    //  - none RESOLVING: the KB is not loaded, which loadProfileKnowledge()
    //    warns about itself; the state of the four test binaries that link
    //    profiles.qrc without the KB.
    if (s_index.isEmpty()) {
        DIAG_INFO(PROFILES, "ProfileShapeIndex").nospace()
            << "empty - " << files.size() << " file(s) in :/profiles, "
            << unreadable << " unreadable, none resolved to a KB entry. Shape "
            << "resolution is unavailable for this process; every profile reads "
            << "as unmatched.";
        return;
    }

    // `resolved` counts PROFILES that contributed, not distinct ids, so
    // shapes < resolved is normal.
    DIAG_DEBUG(PROFILES, "ProfileShapeIndex").nospace()
        << "built shape index: " << s_index.size()
        << " shapes from " << resolved << " of " << parsed
        << " shipped profiles (" << unreadable << " unreadable) in "
        << timer.elapsed() << " ms";
}

} // namespace

namespace ProfileShapeIndex {

QStringList candidatesForShape(const Profile& p)
{
    const QString sig = p.shapeSignature();
    if (sig.isEmpty()) return {};
    QMutexLocker lock(&s_mutex);   // covers the build AND the read
    loadIndexLocked();
    return s_index.value(sig).kbIds;
}

QVector<BundledMatch> bundledProfilesForShape(const Profile& p)
{
    const QString sig = p.shapeSignature();
    if (sig.isEmpty()) return {};
    QMutexLocker lock(&s_mutex);
    loadIndexLocked();
    return s_index.value(sig).profiles;
}

#ifdef DECENZA_TESTING
void resetForTesting()
{
    QMutexLocker lock(&s_mutex);
    s_index.clear();
    s_loaded = false;
}
#endif

} // namespace ProfileShapeIndex

namespace {

// Do two delta lists say the SAME thing about a profile? Decides whether tied
// candidates may merge into one entry-level answer: if they disagree about any
// value there is no true "before" column, and the comparison must abstain.
bool sameDeltas(const QVector<ProfileFieldDelta>& a, const QVector<ProfileFieldDelta>& b)
{
    if (a.size() != b.size()) return false;
    for (qsizetype i = 0; i < a.size(); ++i) {
        const ProfileFieldDelta& x = a[i];
        const ProfileFieldDelta& y = b[i];
        if (x.kind != y.kind || x.unit != y.unit || x.frameIndex != y.frameIndex
            || x.numeric != y.numeric)
            return false;
        if (x.numeric) {
            if (qAbs(x.oldValue - y.oldValue) > x.tolerance
                || qAbs(x.newValue - y.newValue) > x.tolerance)
                return false;
        } else if (x.oldText != y.oldText || x.newText != y.newText) {
            return false;
        }
    }
    return true;
}

} // namespace

DialInComparison compareWithBundledBase(const Profile& p, const KbResolution& resolution)
{
    using ProfileShapeIndex::BundledMatch;

    DialInComparison out;
    if (resolution.isEmpty()) return out;

    // No candidates covers both a frameless profile and an unmatched structure.
    QVector<BundledMatch> candidates = ProfileShapeIndex::bundledProfilesForShape(p);
    if (candidates.isEmpty()) return out;

    if (resolution.origin == KbResolution::Origin::Title) {
        const QString id = resolution.ids.first();
        QVector<BundledMatch> sameEntry;
        for (const BundledMatch& m : candidates)
            if (m.kbId == id) sameEntry.append(m);
        candidates = sameEntry;
        if (candidates.isEmpty()) return out;
    }

    // EVERY candidate tied on the best count is kept: equal counts are not
    // equal content. The six bundled tea profiles all differ from an 85
    // degree copy on the same NUMBER of fields while each states a different
    // "before" value (the count is pinned by the test, not asserted here).
    struct Scored {
        QString path;
        QString title;
        QString kbId;
        QVector<ProfileFieldDelta> deltas;
    };
    QVector<Scored> best;
    qsizetype bestCount = -1;

    for (const BundledMatch& m : candidates) {
        const Profile bundled = Profile::loadFromFile(m.resourcePath);
        if (!bundled.isValid()) {
            // Unreachable short of the resource system changing: the index
            // refuses invalid profiles. ABSTAIN rather than skip: an incomplete
            // set cannot establish "strictly nearest", and skipping could turn
            // a genuine tie into a confident wrong answer.
            DIAG_WARN(PROFILES, "ProfileShapeIndex").nospace()
                << "bundled base '" << m.resourcePath
                << "' did not load; the candidate set is incomplete, so no base "
                << "can be established";
            return {};
        }

        QVector<ProfileFieldDelta> deltas = Profile::dialInDeltas(bundled, p);
        const qsizetype count = deltas.size();
        if (bestCount < 0 || count < bestCount) {
            bestCount = count;
            best.clear();
            best.append({ m.resourcePath, bundled.title(), m.kbId, std::move(deltas) });
        } else if (count == bestCount) {
            best.append({ m.resourcePath, bundled.title(), m.kbId, std::move(deltas) });
        }
    }

    if (best.isEmpty()) return {};

    // A profile compared with itself is the documentation, not a copy of it.
    //
    // Gated on the DELTAS, not Profile::functionallyEqual(), which ignores
    // profile-level limits and never compares a frame's display name: five of
    // the fields this block shows.
    //
    // Checked against EVERY tied candidate's title: chinese green and white tea
    // are byte-identical apart from their titles, so the bundled white tea
    // scores chinese green first.
    if (bestCount == 0)
        for (const Scored& s : best)
            if (s.title == p.title()) return {};

    const Scored* winner = &best.first();

    if (best.size() > 1) {
        QSet<QString> distinctIds;
        for (const Scored& s : best) distinctIds.insert(s.kbId);
        if (distinctIds.size() > 1) return {};

        for (const Scored& s : best)
            if (!sameDeltas(s.deltas, winner->deltas)) return {};

        // An entry-level answer needs an entry NAME. winner->title would be
        // the first tied candidate's, the arbitrary pick the checks above
        // prevent. Abstain instead.
        const QString canonical = ShotSummarizer::canonicalNameForKbId(winner->kbId);
        if (canonical.isEmpty()) return {};

        out.baseResourcePath = winner->path;
        out.baseTitle = canonical;
        out.baseKbId = winner->kbId;
        out.deltas = winner->deltas;
        return out;
    }

    out.baseResourcePath = winner->path;
    out.baseTitle = winner->title;
    out.baseKbId = winner->kbId;
    out.deltas = winner->deltas;
    return out;
}

KbResolution resolveProfileKb(const Profile& p)
{
    // Title steps first. Every shipped/starter profile and both
    // editor-canonical outputs resolve here, so the shape step cannot alter a
    // built-in's resolution.
    const QString titleId =
        ShotSummarizer::computeProfileKbId(p.title(), p.editorType());
    if (!titleId.isEmpty())
        return KbResolution{ { titleId }, KbResolution::Origin::Title };

    const QStringList byShape = ProfileShapeIndex::candidatesForShape(p);
    if (byShape.isEmpty())
        return {};

    // INFO, not DEBUG: an inference made on the user's behalf that changes what
    // their shot is told, and the connections views default to minLevel INFO
    // (LOGGING.md). It fires only for a profile whose title resolved to nothing
    // and whose shape then matched, which no shipped profile ever does.
    DIAG_INFO(PROFILES, "ProfileShapeIndex").nospace()
        << "'" << p.title() << "' resolved by shape to ["
        << byShape.join(QStringLiteral(", ")) << "]"
        << (byShape.size() > 1 ? " (ambiguous: identity withheld)" : "");
    return KbResolution{ byShape, KbResolution::Origin::Shape };
}
