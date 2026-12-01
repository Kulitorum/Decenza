#pragma once

#include "core/beanbaselogging.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

// Helpers over the compact-JSON linked-bean snapshot ("the blob") — the one
// string carried by SettingsDye::dyeBeanBaseData, preset rows,
// shots.beanbase_json, and the ShotMetadata/ShotSaveData/ShotRecord/
// ShotProjection beanBaseJson fields. Header-only so the uploader, settings,
// and tests share one definition without link-time coupling.
namespace BeanBaseBlob {

// True iff the blob parses to a non-empty JSON object carrying a non-empty
// `id` — the single definition of "this string represents a linked bean".
// "" (unlinked, the common case) is simply not linked, not corrupt.
inline bool isLinked(const QString& blob)
{
    if (blob.isEmpty())
        return false;
    const QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    return !obj.value(QStringLiteral("id")).toVariant().toString().isEmpty();
}

// Bag markers (bean-values "Bag markers are not part of the bean values"): work
// done ON a bag, kept in coffee_bags.beanbase_markers and merged into the bag's
// blob on read. A shot's values never hold them.
inline const QStringList& markerKeys()
{
    static const QStringList keys{QStringLiteral("linkChecked"), QStringLiteral("linkDead"),
                                  QStringLiteral("aiPageSearched")};
    return keys;
}

// `blob` as a shot records it: markers removed, compact JSON, so a bag's blob
// and a shot's compare equal when they hold the same values. A blob that is not
// a JSON object is returned whole.
inline QString valuesOnly(const QString& blob)
{
    if (blob.trimmed().isEmpty())
        return QString();
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(blob.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return blob;
    QJsonObject obj = doc.object();
    for (const QString& key : markerKeys())
        obj.remove(key);
    return obj.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

// Visualizer canonical UUID for shot PATCH linkage, or "" when the blob is
// empty, corrupt, or Bean-Base-sourced without a canonical id. The emit-only
// contract lives on this emptiness: callers must NOT write the key (let
// alone null it) when this returns "" — the user may have linked the bag in
// Visualizer's own UI.
inline QString canonicalId(const QString& blob)
{
    if (blob.isEmpty())
        return QString();
    return QJsonDocument::fromJson(blob.toUtf8())
        .object().value(QStringLiteral("visualizerCanonicalId")).toString();
}

// The user-editable working keys (add-bag-detail-editing): identity display
// names, roast degree, and the descriptive detail fields. Everything else in
// the blob (link ids, `canonical` snapshot, description, legacy image) is
// preserved untouched by mergeBeanDetails. farm/qualityScore/placeOfPurchase
// exist only as user input — the canonical DB has no such columns. The tea
// vocabulary (add-recipe-wizard-tea: teaType…steepTime) is user/extraction
// input on tea bags only — coffee edits carry them empty, which is a no-op
// removal of keys coffee blobs never have.
inline const QStringList& editableKeys()
{
    static const QStringList keys{
        QStringLiteral("roasterName"), QStringLiteral("roastName"),
        QStringLiteral("degree"),      QStringLiteral("origin"),
        QStringLiteral("region"),      QStringLiteral("farm"),
        QStringLiteral("producer"),    QStringLiteral("variety"),
        QStringLiteral("elevation"),   QStringLiteral("process"),
        QStringLiteral("harvest"),     QStringLiteral("qualityScore"),
        QStringLiteral("placeOfPurchase"), QStringLiteral("tastingNotes"),
        QStringLiteral("link"),
        QStringLiteral("teaType"),     QStringLiteral("garden"),
        QStringLiteral("cultivar"),    QStringLiteral("flush"),
        QStringLiteral("brewTempC"),   QStringLiteral("leafGramsPer100Ml"),
        QStringLiteral("steepTime"),
    };
    return keys;
}

// Copy the current non-empty editable values into a `canonical` sub-object —
// the pristine snapshot Revert restores. Captured on the FIRST edit-merge of
// a linked blob (values are pristine until then by construction, including
// blobs linked before this feature existed); edits never touch it after.
inline void captureCanonicalIfNeeded(QJsonObject& obj)
{
    if (obj.value(QStringLiteral("id")).toVariant().toString().isEmpty())
        return;  // unlinked: nothing authoritative to snapshot
    if (obj.contains(QStringLiteral("canonical")))
        return;
    QJsonObject snapshot;
    for (const QString& key : editableKeys()) {
        const QString value = obj.value(key).toVariant().toString();
        if (!value.isEmpty())
            snapshot[key] = value;
    }
    obj[QStringLiteral("canonical")] = snapshot;
}

// Every corrupt-blob refusal, said once. These were five bare qWarnings that a
// [BeanBase] grep could not see — the same split the marker was registered to
// end, one file over. `action` names what was refused ("merge into", "revert of").
inline QString refuseCorruptBlob(const QString& blob, const char* action)
{
    BEANBASE_WARN_STDERR("Blob", QStringLiteral("Refusing %1 corrupt blob (kept unchanged)")
                                     .arg(QLatin1String(action)));
    return blob;
}

// True when the string is non-empty but does not parse to a JSON object —
// merging into (or reverting) such a blob would silently REBUILD it, throwing
// away the canonical link, snapshot, and description. Corrupt machine-written
// JSON is rare, which is exactly why it must be loud and non-destructive.
inline bool isCorruptBlob(const QString& blob)
{
    if (blob.isEmpty())
        return false;
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(blob.toUtf8(), &parseError);
    return parseError.error != QJsonParseError::NoError || !doc.isObject();
}

// True when the canonical record behind this blob names a DIFFERENT coffee than
// the one stored locally (`identity` = the bag's or shot's own names).
//
// This is a guard on EXPORT, not on the link. visualizer.coffee treats a shot's
// canonical_coffee_bag_id as authoritative for identity — Shot#refresh_coffee_
// bag_fields (miharekar/visualizer, app/models/shot.rb:64-75, upstream/main) is a
// before_validation on `coffee_bag_id_changed? || canonical_coffee_bag_id_changed?`,
// and its `elsif canonical_coffee_bag` branch sets bean_brand =
// canonical_roaster.name and bean_type = canonical_coffee_bag.name — so uploading
// the link for a borrowed record silently RENAMES the user's shot on the server.
// That branch is reached only when the shot has no server-side coffee_bag; a
// Coffee Management shot takes the first branch and keeps the user's own bag
// roaster, which is why CM users saw this less than everyone else. Borrowing is legitimate and expected: the bag
// editor keeps identity editable while linked (the canonical link is a badge,
// not a lock), which is exactly how a Stavanger Kaffebrenneri bag ends up
// carrying Coava Coffee Roasters' canonical record for the same coffee.
//
// Compares the PRISTINE canonical names — roasterName/roastName are user-
// editable working keys, so the `canonical` snapshot wins where it exists. An
// empty name on either side proves nothing (legacy blobs stored no names), so
// only a populated disagreement conflicts: unknown must not block a link that
// works today.
// The bag's own identity: what the USER says this coffee is. Bundled rather
// than passed as two loose QStrings because every consumer of this header takes
// both together, and an argument list of interchangeable strings is a silent
// transposition waiting to happen. Brace-init order is the residual hazard —
// `{coffee, roaster}` still compiles — but that swap makes the predicate
// disagree for essentially every real bag, so it over-unlinks rather than
// under-unlinks and the "a consistent bag keeps its link" tests catch it.
struct BagIdentity {
    QString roaster;
    QString coffee;
};

inline bool canonicalIdentityConflicts(const QString& blob, const BagIdentity& identity)
{
    // A blob we cannot read is not a blob we can vouch for. Returning "no
    // conflict" here is the PERMISSIVE answer — it exports the canonical id and
    // lets the server rename the shot, which is the defect this function exists
    // to prevent. Every other mutator in this header refuses a corrupt blob;
    // this one, whose wrong answer reaches the user's cloud account, fails
    // closed instead: withhold the claim we cannot verify.
    if (isCorruptBlob(blob)) {
        BEANBASE_WARN_STDERR("Blob", QStringLiteral("Corrupt blob - treating the canonical link as conflicted"));
        return true;
    }
    const QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    if (obj.isEmpty())
        return false;
    const QJsonObject snapshot = obj.value(QStringLiteral("canonical")).toObject();
    auto pristine = [&](const char* key) {
        const QString snap = snapshot.value(QLatin1String(key)).toString().trimmed();
        return snap.isEmpty() ? obj.value(QLatin1String(key)).toString().trimmed() : snap;
    };
    auto disagrees = [](const QString& canonicalName, const QString& localName) {
        return !canonicalName.isEmpty() && !localName.isEmpty()
               && canonicalName.compare(localName, Qt::CaseInsensitive) != 0;
    };
    return disagrees(pristine("roasterName"), identity.roaster.trimmed())
           || disagrees(pristine("roastName"), identity.coffee.trimmed());
}

// A bag's canonical link: the stored id and the blob that carries its keys.
// They are only ever read together and only ever mutated together — dropping
// the link clears the id AND strips the blob, and doing one without the other
// leaves a half-linked bag. That co-mutation used to be a comment; as a struct
// it is the shape of the code. It also removes the transposition that mattered:
// two adjacent `QString*` out-params could be swapped silently, which sent the
// UUID through isCorruptBlob — non-empty and not JSON, so "corrupt" — and the
// function then returned false, i.e. NO conflict, for every bag. The guard
// became a no-op at a call site that discards the return value.
struct CanonicalLink {
    QString id;
    QString blob;
};

// Drop the canonical LINK from a blob, keeping every descriptive value as the
// user's own data. Used when a bag's identity no longer matches the record it
// points at: the record described another roaster's product, so the id, the
// roaster id and the pristine snapshot are claims we can no longer make — but
// origin/process/variety/tasting notes/link are what the user is looking at,
// and deleting those would be a second wrong. Returns "" when nothing is left.
inline QString stripCanonicalLink(const QString& blob)
{
    if (isCorruptBlob(blob)) {
        return refuseCorruptBlob(blob, "to strip a");
    }
    QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    // NOT `source`: that records where the descriptive values came from, and
    // they are being kept. Only the identity claims go.
    for (const char* key : {"id", "visualizerCanonicalId", "canonicalRoasterId",
                            "canonical"})
        obj.remove(QLatin1String(key));
    if (obj.isEmpty())
        return QString();
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

// Write `link` (empty removes it), dropping the marks that describe the URL
// being replaced. `linkChecked`/`linkDead` are verdicts about ONE URL, and
// `link` is an editable key while they are not — so "Revert to Bean Base data"
// restored the canonical URL over marks that survived it, leaving a bag holding
// a URL nothing would ever probe.
// The write itself, with no opinion about the marks. Only setBlobLink and the
// verdict writers below call it, which is what keeps `obj["link"] =` to one site.
inline void writeLinkValue(QJsonObject& obj, const QString& link)
{
    const QString next = link.trimmed();
    if (next.isEmpty())
        obj.remove(QStringLiteral("link"));
    else
        obj[QStringLiteral("link")] = next;
}

inline void setBlobLink(QJsonObject& obj, const QString& link)
{
    const QString next = link.trimmed();
    if (next == obj.value(QStringLiteral("link")).toVariant().toString().trimmed())
        return;
    writeLinkValue(obj, next);
    obj.remove(QStringLiteral("linkChecked"));
    obj.remove(QStringLiteral("linkDead"));
}

// The verdicts. These SET the marks setBlobLink drops, which is the whole
// reason they are separate — a probe that resolved a URL and a probe that
// buried one are the two answers the link check can reach.
inline void markLinkChecked(QJsonObject& obj, const QString& link)
{
    writeLinkValue(obj, link);
    obj[QStringLiteral("linkChecked")] = true;
    obj.remove(QStringLiteral("linkDead"));
}

// The URL is KEPT. `linkDead` names it as not resolving, and linkIsUsable
// already answers false for it, so nothing downstream needs the key gone —
// deleting it was how "unusable" was said before there was a word for it, and
// on a manual bag it destroyed the only record of where the bag came from.
// Retaining it is also what lets a later run ask the archive again: the URL to
// retry is the bag's own, so a manual bag can recover, which it never could
// while the retry had to read `canonical.link`.
inline void markLinkDead(QJsonObject& obj, const QString& link)
{
    writeLinkValue(obj, link);
    obj[QStringLiteral("linkChecked")] = true;
    obj[QStringLiteral("linkDead")] = true;
}

// Serialize a mutated blob back, collapsing an emptied one to "" — the tail
// every mutator here shares.
inline QString serializeBlob(const QJsonObject& obj)
{
    if (obj.isEmpty())
        return QString();
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

// Apply one editable key. `link` carries write semantics of its own, so the
// loops that edit a blob route through here rather than each remembering it.
inline void applyEditableKey(QJsonObject& obj, const QString& key, const QString& value)
{
    if (key == QLatin1String("link")) {
        setBlobLink(obj, value);
        return;
    }
    if (value.isEmpty())
        obj.remove(key);
    else
        obj[key] = value;
}

// Write `link`, dropping the marks that described whatever it replaces.
inline QString blobWithLink(const QString& blob, const QString& link)
{
    if (isCorruptBlob(blob))
        return refuseCorruptBlob(blob, "a link write into");
    QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    setBlobLink(obj, link);
    return serializeBlob(obj);
}

// Record the link check's verdict. `dead` buries the URL; otherwise it stands
// as checked and alive.
inline QString blobWithLinkVerdict(const QString& blob, const QString& link, bool dead)
{
    if (isCorruptBlob(blob))
        return refuseCorruptBlob(blob, "a link-verdict write into");
    QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    if (dead)
        markLinkDead(obj, link);
    else
        markLinkChecked(obj, link);
    return serializeBlob(obj);
}

// "There is a product URL here that we have no reason to think is gone."
//
// ONE definition, read by the bag editor, the /beans page and the MCP tool. It
// decides both whether Get info reads a page and whether the product-page
// search is offered instead — as separate `isEmpty()` tests, a DEAD URL
// satisfied "extract from it" AND "do not search", so the user got the action
// that could not succeed and no route to the one that could. Not a probe: this
// is read from bindings and request handlers.
inline bool linkIsUsable(const QString& blob, const QString& link)
{
    const QString candidate = link.trimmed();
    if (candidate.isEmpty())
        return false;
    const QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    if (!obj.value(QStringLiteral("linkDead")).toBool())
        return true;
    // The mark describes the STORED url. A candidate the user has typed or
    // accepted since is a different url and inherits no verdict — the same
    // reason setBlobLink drops the mark when the stored url changes.
    return obj.value(QStringLiteral("link")).toString().trimmed() != candidate;
}

// Merge user edits into the blob's working keys. Only editableKeys() entries
// in `edits` apply; an empty value REMOVES the key (absent-not-empty keeps the
// details popup's zero-footprint-per-field rule working). Returns the compact
// blob, or "" when the result carries no keys at all (a manual bag whose last
// detail was cleared goes back to a truly empty blob). A corrupt input blob
// is returned unchanged (edits refused) rather than destructively rebuilt.
// Shared by the bag editor (via the QML bridge) and MCP bag action=update so both
// paths have identical merge semantics (the callers assemble their own edit
// maps: the editor always sends every detail key, MCP only provided params).
inline QString mergeBeanDetails(const QString& blob, const QVariantMap& edits)
{
    if (isCorruptBlob(blob)) {
        return refuseCorruptBlob(blob, "merge into");
    }
    QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    captureCanonicalIfNeeded(obj);
    for (const QString& key : editableKeys()) {
        if (!edits.contains(key))
            continue;
        applyEditableKey(obj, key, edits.value(key).toString().trimmed());
    }
    if (obj.isEmpty())
        return QString();
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

// A bag editor's save: its detail fields (every one, an empty value removes the
// key) merged into `blob`. The identity working keys follow the bag's own fields,
// but only when a blob exists or a detail was entered — a plain rename of a
// detail-less manual bag must not conjure a blob. The app's and web's editors
// both go through here.
inline QString mergeEditorDetails(const QString& blob, QVariantMap details,
                                  const QString& roasterName, const QString& coffeeName,
                                  const QString& roastLevel)
{
    bool anyDetail = false;
    for (auto it = details.cbegin(); it != details.cend() && !anyDetail; ++it)
        anyDetail = !it.value().toString().trimmed().isEmpty();
    if (!blob.isEmpty() || anyDetail) {
        details.insert(QStringLiteral("roasterName"), roasterName.trimmed());
        details.insert(QStringLiteral("roastName"), coffeeName.trimmed());
        details.insert(QStringLiteral("degree"), roastLevel);
    }
    return mergeBeanDetails(blob, details);
}

// Apply AI-extracted page values to a blob (add-beanbase-archive-link-fallback).
//
// Three-way, and the blob already carries what decides it — no new state and
// no heuristic. `canonical` is the pristine Bean Base snapshot and the flat
// keys are the working copy, so a flat value EQUAL to its canonical
// counterpart came from Bean Base, and one that DIFFERS was typed by the user:
//
//   empty                        -> filled
//   equals its canonical value   -> REPLACED (the roaster's page is the better
//                                   source for the roaster's own coffee), and
//                                   reported
//   differs from canonical, or
//   no canonical at all (manual) -> kept: the user knows something the page
//                                   does not, and discarding that silently is
//                                   worse than leaving a field stale
//
// captureCanonicalIfNeeded runs first, so a linked blob that has never been
// edited gets its snapshot BEFORE anything is corrected — which is what keeps
// "Revert to Bean Base data" able to undo a correction. The snapshot itself is
// never modified here.
//
// Returns {"blob": <merged>, "corrections": [{field, from, to}, ...]}. The
// corrections list is what the caller reports to the user; an empty list means
// nothing was overwritten (fills are not corrections).
struct ExtractionApplication {
    QString blob;          // the merged blob
    QVariantMap applied;   // key -> new value, for a caller holding form fields
    QVariantList corrections;  // {field, from, to} for each value REPLACED
};

// `current` lets a caller whose live values are not (yet) in the blob — the bag
// editor, whose form fields are the working copy — have its own values judged.
// Keys absent from it fall back to the blob's.
inline ExtractionApplication applyExtraction(const QString& blob, const QVariantMap& raw,
                                             const QVariantMap& current = {})
{
    if (isCorruptBlob(blob)) {
        return {refuseCorruptBlob(blob, "extraction into"), {}, {}};
    }
    // The extraction prompt's one name that is not a blob key. Aliased HERE so
    // that every caller of THIS function shares it rather than repeating it;
    // the MCP bag-update path maps the same pair for its own arguments
    // (mcptools_write.cpp) and does not come through here.
    QVariantMap extracted = raw;
    if (raw.contains(QStringLiteral("roastLevel")) && !raw.contains(QStringLiteral("degree")))
        extracted.insert(QStringLiteral("degree"), raw.value(QStringLiteral("roastLevel")));

    QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    captureCanonicalIfNeeded(obj);
    const bool hasCanonical = obj.contains(QStringLiteral("canonical"));
    const QJsonObject canonical = obj.value(QStringLiteral("canonical")).toObject();

    QVariantMap applied;
    QVariantList corrections;
    for (const QString& key : editableKeys()) {
        if (key == QLatin1String("link"))
            continue;  // the URL is how the page was reached, never read off it
        if (!extracted.contains(key))
            continue;
        const QString value = extracted.value(key).toString().trimmed();
        if (value.isEmpty())
            continue;  // the page stating nothing never clears a field
        const QString currentValue = current.contains(key)
            ? current.value(key).toString().trimmed()
            : obj.value(key).toVariant().toString().trimmed();
        if (currentValue == value)
            continue;
        if (currentValue.isEmpty()) {
            obj[key] = value;
            applied.insert(key, value);
            continue;
        }
        const QString canonicalValue = canonical.value(key).toVariant().toString().trimmed();
        if (!hasCanonical || canonicalValue != currentValue)
            continue;  // user-entered: untouchable
        obj[key] = value;
        applied.insert(key, value);
        corrections.append(QVariantMap{{QStringLiteral("field"), key},
                                       {QStringLiteral("from"), currentValue},
                                       {QStringLiteral("to"), value}});
    }
    if (obj.isEmpty())
        return {QString(), applied, corrections};
    return {QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact)), applied,
            corrections};
}

// Restore the pristine canonical values: every editable key returns to the
// snapshot's value, and working keys the canonical entry lacked (e.g. a
// user-added link) are removed. No-op without a link or snapshot, and on a
// corrupt blob (same non-destructive rule as mergeBeanDetails).
inline QString revertToCanonical(const QString& blob)
{
    if (isCorruptBlob(blob)) {
        return refuseCorruptBlob(blob, "revert of");
    }
    QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    if (obj.value(QStringLiteral("id")).toVariant().toString().isEmpty()
        || !obj.contains(QStringLiteral("canonical")))
        return blob;
    const QJsonObject snapshot = obj.value(QStringLiteral("canonical")).toObject();
    for (const QString& key : editableKeys()) {
        applyEditableKey(obj, key, snapshot.value(key).toString());
    }
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

// True when the blob is linked, has a snapshot, and any editable working key
// differs from it — drives the Revert affordance's visibility.
inline bool differsFromCanonical(const QString& blob)
{
    const QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    if (obj.value(QStringLiteral("id")).toVariant().toString().isEmpty()
        || !obj.contains(QStringLiteral("canonical")))
        return false;
    const QJsonObject snapshot = obj.value(QStringLiteral("canonical")).toObject();
    for (const QString& key : editableKeys()) {
        if (obj.value(key).toVariant().toString() != snapshot.value(key).toVariant().toString())
            return true;
    }
    return false;
}

}  // namespace BeanBaseBlob
