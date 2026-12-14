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

// The single definition of "this string represents a linked bean". "" (the
// common case) is unlinked, not corrupt.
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

// Blob keys not listed (link ids, `canonical` snapshot, description, legacy
// image) are preserved untouched by mergeBeanDetails (add-bag-detail-editing).
// farm/qualityScore/placeOfPurchase exist only as user input — the canonical DB
// has no such columns. The tea vocabulary (add-recipe-wizard-tea:
// teaType…steepTime) is user/extraction input on tea bags only — coffee edits
// carry them empty, which is a no-op removal of keys coffee blobs never have.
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

// `canonical` is the pristine snapshot Revert restores. Captured on the FIRST
// edit-merge of a linked blob (values are pristine until then by construction, including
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

inline QString refuseCorruptBlob(const QString& blob, const char* action)
{
    BEANBASE_WARN_STDERR("Blob", QStringLiteral("Refusing %1 corrupt blob (kept unchanged)")
                                     .arg(QLatin1String(action)));
    return blob;
}

// Merging into (or reverting) a corrupt blob would silently REBUILD it, throwing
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

// The bag's own identity: what the USER says this coffee is. A struct, not two
// interchangeable QStrings, so the arguments cannot be silently transposed. A
// swapped brace-init `{coffee, roaster}` still compiles, but disagrees for nearly
// every real bag, so it over-unlinks and the "a consistent bag keeps its link"
// tests catch it.
struct BagIdentity {
    QString roaster;
    QString coffee;
};

// True when the canonical record behind this blob names a DIFFERENT coffee than
// the one stored locally (`identity` = the bag's or shot's own names).
//
// A guard on EXPORT, not on the link. visualizer.coffee treats a shot's
// canonical_coffee_bag_id as authoritative for identity: when the shot has no
// server-side coffee_bag, Shot#refresh_coffee_bag_fields (miharekar/visualizer,
// app/models/shot.rb:64-75) sets bean_brand/bean_type from the canonical record,
// so uploading the link for a borrowed record silently RENAMES the user's shot.
// A Coffee Management shot keeps its own bag's roaster. Borrowing is legitimate:
// identity stays editable while linked, which is how a Stavanger Kaffebrenneri bag
// ends up carrying Coava Coffee Roasters' canonical record for the same coffee.
//
// Compares the PRISTINE canonical names: the `canonical` snapshot wins where it
// exists. An empty name on either side proves nothing (legacy blobs stored no
// names), so only a populated disagreement conflicts.
inline bool canonicalIdentityConflicts(const QString& blob, const BagIdentity& identity)
{
    // Fails closed, unlike the mutators here: "no conflict" on an unreadable blob
    // would export the canonical id and let the server rename the shot.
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

// A bag's canonical link: the stored id and the blob that carries its keys,
// always read and mutated together — dropping the link clears the id AND strips
// the blob, and doing one without the other leaves a half-linked bag. A struct
// also stops the two strings being swapped, which would send the UUID through
// isCorruptBlob and make the conflict guard a silent no-op.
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

// Drops the marks that describe the URL being replaced: `linkChecked`/`linkDead` are verdicts about ONE URL, and
// `link` is an editable key while they are not, so a revert that restored the
// canonical URL would otherwise leave a URL nothing would ever probe.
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

// The URL is KEPT: linkIsUsable already answers false for a `linkDead` URL, on a
// manual bag it is the only record of where the bag came from, and keeping it
// lets a later run ask the archive again.
inline void markLinkDead(QJsonObject& obj, const QString& link)
{
    writeLinkValue(obj, link);
    obj[QStringLiteral("linkChecked")] = true;
    obj[QStringLiteral("linkDead")] = true;
}

inline QString serializeBlob(const QJsonObject& obj)
{
    if (obj.isEmpty())
        return QString();
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

// `link` carries write semantics of its own, so every loop that edits a blob
// routes through here.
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

inline QString blobWithLink(const QString& blob, const QString& link)
{
    if (isCorruptBlob(blob))
        return refuseCorruptBlob(blob, "a link write into");
    QJsonObject obj = QJsonDocument::fromJson(blob.toUtf8()).object();
    setBlobLink(obj, link);
    return serializeBlob(obj);
}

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
// search is offered instead, so a dead URL gets the search. Not a probe: this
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

// Only editableKeys() entries in `edits` apply; an empty value REMOVES the key
// (absent-not-empty keeps the details popup's zero-footprint-per-field rule
// working). "" when nothing is left: a manual bag whose last detail was cleared
// goes back to a truly empty blob. The bag editor sends every detail key, MCP
// bag action=update only the provided params.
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

// The app's and web's bag editors both save through here. The identity working
// keys follow the bag's own fields only when a blob exists or a detail was
// entered: a plain rename of a detail-less manual bag must not conjure a blob.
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
// captureCanonicalIfNeeded runs first, so a never-edited linked blob gets its
// snapshot BEFORE anything is corrected, which keeps "Revert to Bean Base data"
// able to undo a correction. The snapshot itself is never modified here.
//
// `corrections` is what the caller reports to the user; fills are not corrections.
struct ExtractionApplication {
    QString blob;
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
    // The extraction prompt's one name that is not a blob key. The MCP
    // bag-update path maps the same pair for its own arguments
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

// Working keys the canonical entry lacked (e.g. a user-added link) are
// removed. No-op without a link or snapshot.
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

// Drives the Revert affordance's visibility.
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
