#pragma once

// ShotProjection — typed value-type representation of a fully-loaded ShotRecord.
//
// Replaces the stringly-typed QVariantMap that ShotHistoryStorage::convertShotRecord
// used to return. Field access through Q_PROPERTYs gives compile-time safety on the
// C++ side (`shot.finalWeightG` instead of `shot["finalWeightG"].toDouble()`) while
// QML continues to read fields by name (`shotData.finalWeightG`) because the QML
// engine surfaces Q_PROPERTYs of a Q_GADGET as JS properties — the access syntax is
// identical to the previous QVariantMap shape.
//
// Field names match the legacy QVariantMap keys exactly so QML, MCP JSON, and any
// QVariantMap-flavoured consumers (Object.assign in QML, exporter pipeline) stay
// compatible. toVariantMap()/toJsonObject() are provided for the few consumers
// that still need a map (web HTML rendering, JSON serialisation for MCP, the
// visualizer.coffee uploader's JSON builder).

#include <QMetaType>
#include <QtQmlIntegration/qqmlintegration.h>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QJsonObject>
#include <QPointF>
#include <QVector>

#include "history/bagid.h"

struct ShotRecord;

// A projection curve ({"x": t, "y": v} maps) as points, for code that computes on it.
inline QVector<QPointF> curveToPoints(const QVariantList& curve)
{
    QVector<QPointF> out;
    out.reserve(curve.size());
    for (const QVariant& v : curve) {
        const QVariantMap m = v.toMap();
        out.append(QPointF(m.value(QStringLiteral("x")).toDouble(), m.value(QStringLiteral("y")).toDouble()));
    }
    return out;
}

class ShotProjection {
    Q_GADGET
    QML_VALUE_TYPE(shotProjection)

    Q_PROPERTY(qint64 id MEMBER id)
    Q_PROPERTY(QString uuid MEMBER uuid)
    Q_PROPERTY(qint64 timestamp MEMBER timestamp)
    Q_PROPERTY(QString timestampIso MEMBER timestampIso)
    Q_PROPERTY(QString dateTime MEMBER dateTime)
    Q_PROPERTY(QString profileName MEMBER profileName)
    Q_PROPERTY(double durationSec MEMBER durationSec)
    Q_PROPERTY(double finalWeightG MEMBER finalWeightG)
    Q_PROPERTY(double doseWeightG MEMBER doseWeightG)
    Q_PROPERTY(QString beanBrand MEMBER beanBrand)
    Q_PROPERTY(QString beanType MEMBER beanType)
    Q_PROPERTY(int enjoyment0to100 MEMBER enjoyment0to100)
    Q_PROPERTY(bool hasVisualizerUpload MEMBER hasVisualizerUpload)
    Q_PROPERTY(QString beverageType MEMBER beverageType)
    Q_PROPERTY(QString roastDate MEMBER roastDate)
    Q_PROPERTY(QString roastLevel MEMBER roastLevel)
    Q_PROPERTY(QString grinderBrand MEMBER grinderBrand)
    Q_PROPERTY(QString grinderModel MEMBER grinderModel)
    Q_PROPERTY(QString grinderBurrs MEMBER grinderBurrs)
    // Basket identity resolved via the shot's equipment_id (add-basket-equipment);
    // empty when the package has no basket. Specs are derived downstream from
    // BasketAliases, not stored here.
    Q_PROPERTY(QString basketBrand MEMBER basketBrand)
    Q_PROPERTY(QString basketModel MEMBER basketModel)
    // Puck-prep canonical flag string (add-puckprep-equipment); flags +
    // distribution derived downstream from core/puckprep.h.
    Q_PROPERTY(QString puckPrep MEMBER puckPrep)
    Q_PROPERTY(QString grinderSetting MEMBER grinderSetting)
    Q_PROPERTY(qlonglong rpm MEMBER rpm)
    Q_PROPERTY(bool rpmCapable MEMBER rpmCapable)
    // The shot's equipment package id (add-equipment-packages) — exposed so the
    // shot editor can re-point a shot to a different package; 0 = none.
    Q_PROPERTY(qlonglong equipmentId MEMBER equipmentId)
    // "" = current/none, "older" = superseded by a newer package, "retired" =
    // out of inventory with no successor (add-equipment-packages 4b.7).
    Q_PROPERTY(QString equipmentState MEMBER equipmentState)
    // Package display name (defaults to "{brand} {model}") — shown instead of the
    // raw grinder identity.
    Q_PROPERTY(QString equipmentName MEMBER equipmentName)
    Q_PROPERTY(double drinkTdsPct MEMBER drinkTdsPct)
    Q_PROPERTY(double drinkTdsTempC MEMBER drinkTdsTempC)
    Q_PROPERTY(double drinkEyPct MEMBER drinkEyPct)
    Q_PROPERTY(QString espressoNotes MEMBER espressoNotes)
    Q_PROPERTY(QString beanNotes MEMBER beanNotes)
    Q_PROPERTY(QString barista MEMBER barista)
    Q_PROPERTY(QString profileNotes MEMBER profileNotes)
    Q_PROPERTY(QString visualizerId MEMBER visualizerId)
    Q_PROPERTY(QString visualizerUrl MEMBER visualizerUrl)
    Q_PROPERTY(QString debugLog MEMBER debugLog)
    Q_PROPERTY(double temperatureOverrideC MEMBER temperatureOverrideC)
    Q_PROPERTY(double targetWeightG MEMBER targetWeightG)
    // Yield anchor provenance (add-yield-ratio-anchor): the anchor that
    // produced targetWeightG. yieldMode is "none"|"absolute"|"ratio";
    // yieldAnchorValue is grams when absolute, a dose multiplier when ratio.
    Q_PROPERTY(QString yieldMode MEMBER yieldMode)
    Q_PROPERTY(double yieldAnchorValue MEMBER yieldAnchorValue)
    // The flow calibration multiplier the shot poured under; 0 = not recorded
    // (see ShotRecord::flowCalibration). Sparse-emitted in toVariantMap().
    Q_PROPERTY(double flowCalibration MEMBER flowCalibration)
    Q_PROPERTY(QString stoppedBy MEMBER stoppedBy)
    Q_PROPERTY(QString profileJson MEMBER profileJson)
    Q_PROPERTY(QString profileKbId MEMBER profileKbId)
    Q_PROPERTY(QString profileKbDerivedFrom MEMBER profileKbDerivedFrom)
    Q_PROPERTY(QString beanBaseJson MEMBER beanBaseJson)
    // Coffee bag snapshot (bean-bag-inventory): the bag this shot was pulled
    // with and the beans' freeze lifecycle at shot time (ISO dates, "" = unset).
    // "No bag" sentinel is bagId <= 0 (default -1; the DB read maps NULL to -1)
    // — see bagIdIsSet() in bagid.h for the canonical rule; hasBag() is the
    // ShotProjection-typed form.
    Q_PROPERTY(qint64 bagId MEMBER bagId)
    Q_PROPERTY(QString frozenDate MEMBER frozenDate)
    Q_PROPERTY(QString defrostDate MEMBER defrostDate)
    // Non-frozen storage lifecycle snapshot (bean-freshness-followup): storage
    // category + opened date at shot time (ISO date, "" = unset).
    Q_PROPERTY(QString storageHint MEMBER storageHint)
    Q_PROPERTY(QString openedDate MEMBER openedDate)
    // Structured taste axes (add-ai-taste-intake): "sour"|"balanced"|"bitter"
    // and "thin"|"medium"|"heavy". "" = unset.
    Q_PROPERTY(QString tasteBalance MEMBER tasteBalance)
    Q_PROPERTY(QString tasteBody MEMBER tasteBody)
    // Recipe provenance (add-recipes): the recipe active at shot time
    // (<= 0 = none) and the steam-spec snapshot — the composer's
    // promote-from-shot prefill reads these.
    Q_PROPERTY(qint64 recipeId MEMBER recipeId)
    Q_PROPERTY(QString steamJson MEMBER steamJson)
    Q_PROPERTY(QString hotWaterJson MEMBER hotWaterJson)
    Q_PROPERTY(QVariantMap hotWaterResult MEMBER hotWaterResult)
    // Recipe DISPLAY fields (history-recipe-identity). Unlike the snapshots
    // above, these are resolved live from the `recipes` row by recipeId at
    // list-query time, so a rename relabels history. Populated only by the
    // list queries that join `recipes`; empty everywhere else, which is why
    // nothing may treat them as shot data.
    Q_PROPERTY(QString recipeName MEMBER recipeName)
    Q_PROPERTY(QString recipeDrinkType MEMBER recipeDrinkType)
    Q_PROPERTY(bool recipeArchived MEMBER recipeArchived)

    Q_PROPERTY(bool channelingDetected MEMBER channelingDetected)
    Q_PROPERTY(bool grindIssueDetected MEMBER grindIssueDetected)
    Q_PROPERTY(bool skipFirstFrameDetected MEMBER skipFirstFrameDetected)
    Q_PROPERTY(bool pourTruncatedDetected MEMBER pourTruncatedDetected)

    Q_PROPERTY(QString weightSource MEMBER weightSource)
    Q_PROPERTY(QString portalMountingMode MEMBER portalMountingMode)
    Q_PROPERTY(QVariantList portalSamples MEMBER portalSamples)
    Q_PROPERTY(QVariantList pressure MEMBER pressure)
    Q_PROPERTY(QVariantList flow MEMBER flow)
    Q_PROPERTY(QVariantList temperature MEMBER temperature)
    Q_PROPERTY(QVariantList temperatureMix MEMBER temperatureMix)
    Q_PROPERTY(QVariantList resistance MEMBER resistance)
    Q_PROPERTY(QVariantList conductance MEMBER conductance)
    Q_PROPERTY(QVariantList darcyResistance MEMBER darcyResistance)
    Q_PROPERTY(QVariantList conductanceDerivative MEMBER conductanceDerivative)
    Q_PROPERTY(QVariantList waterDispensed MEMBER waterDispensed)
    Q_PROPERTY(QVariantList pressureGoal MEMBER pressureGoal)
    Q_PROPERTY(QVariantList flowGoal MEMBER flowGoal)
    Q_PROPERTY(QVariantList temperatureGoal MEMBER temperatureGoal)
    Q_PROPERTY(QVariantList temperatureMixGoal MEMBER temperatureMixGoal)
    Q_PROPERTY(QVariantList weight MEMBER weight)
    Q_PROPERTY(QVariantList weightFlowRate MEMBER weightFlowRate)

    // summaryLines, detectorResults, phaseSummaries, phases stay loosely typed:
    // they are nested structures or free-form lists that are themselves passed
    // through to QML / MCP without per-field reads. Promoting them to sub-gadgets
    // would multiply the migration surface without adding compile-time safety to
    // any current consumer site.
    Q_PROPERTY(QVariantList summaryLines MEMBER summaryLines)
    Q_PROPERTY(QVariantMap detectorResults MEMBER detectorResults)
    Q_PROPERTY(QVariantMap portalAnalysis MEMBER portalAnalysis)
    Q_PROPERTY(QVariant phaseSummaries MEMBER phaseSummaries)
    Q_PROPERTY(QVariantList phases MEMBER phases)

public:
    qint64 id = 0;
    QString uuid;
    qint64 timestamp = 0;
    QString timestampIso;
    QString dateTime;
    QString profileName;
    double durationSec = 0.0;
    double finalWeightG = 0.0;
    double doseWeightG = 0.0;
    QString beanBrand;
    QString beanType;
    int enjoyment0to100 = 0;
    bool hasVisualizerUpload = false;
    QString beverageType;
    QString roastDate;
    QString roastLevel;
    QString grinderBrand;
    QString grinderModel;
    QString grinderBurrs;
    QString basketBrand;
    QString basketModel;
    QString puckPrep;
    QString grinderSetting;
    qint64 rpm = 0;
    // Derived from this shot's grinder identity, independent of active inventory.
    bool rpmCapable = false;
    qint64 equipmentId = 0;  // FK -> equipment_packages.id (add-equipment-packages); 0 = none
    QString equipmentState;  // "", "older", or "retired" (add-equipment-packages 4b.7)
    QString equipmentName;   // package display name (default "{brand} {model}")
    double drinkTdsPct = 0.0;
    double drinkTdsTempC = 0.0;
    double drinkEyPct = 0.0;
    QString espressoNotes;
    QString beanNotes;
    QString barista;
    QString profileNotes;
    QString visualizerId;
    QString visualizerUrl;
    QString debugLog;
    double temperatureOverrideC = 0.0;
    double targetWeightG = 0.0;
    QString yieldMode;             // add-yield-ratio-anchor: "none"|"absolute"|"ratio"
    double yieldAnchorValue = 0.0; // grams (absolute) or dose multiplier (ratio)
    double flowCalibration = 0.0;  // multiplier the shot poured under; 0 = not recorded
    QString stoppedBy;  // #1161: "weight"|"volume"|"manual"|"profileEnd"|""
    QString profileJson;
    QString profileKbId;
    // Canonical display name of the KB entry THIS SHOT's analysis was resolved
    // to by SHAPE. Empty for a title match (its own name said so, nothing to
    // explain), a miss, or an ambiguous shape (no single entry to name).
    //
    // Derived at load, never persisted. Distinct from the catalog's
    // ProfileInfo::kbDerivedFrom, which answers the same question about
    // whatever profile currently bears this shot's title — the two diverge the
    // moment the user edits or deletes that profile, and only this one names
    // the entry the shot's badges were actually computed under.
    QString profileKbDerivedFrom;
    // Compact-JSON linked-bean snapshot ("" = unlinked) — Visualizer canonical
    // or Bean Base sourced; see ShotRecord::beanBaseJson.
    QString beanBaseJson;
    qint64 bagId = -1;
    QString frozenDate;
    qint64 recipeId = -1;
    QString steamJson;
    QString hotWaterJson;
    QVariantMap hotWaterResult;
    QString recipeName;
    QString recipeDrinkType;
    bool recipeArchived = false;
    QString defrostDate;
    QString storageHint;
    QString openedDate;
    QString tasteBalance;
    QString tasteBody;

    bool channelingDetected = false;
    bool grindIssueDetected = false;
    bool skipFirstFrameDetected = false;
    bool pourTruncatedDetected = false;

    QString weightSource;
    QString portalMountingMode;
    QVariantList portalSamples;
    QVariantList pressure;
    QVariantList flow;
    QVariantList temperature;
    QVariantList temperatureMix;
    QVariantList resistance;
    QVariantList conductance;
    QVariantList darcyResistance;
    QVariantList conductanceDerivative;
    QVariantList waterDispensed;
    QVariantList pressureGoal;
    QVariantList flowGoal;
    QVariantList temperatureGoal;
    QVariantList temperatureMixGoal;
    QVariantList weight;
    QVariantList weightFlowRate;
    // Upload payload only; not exposed to QML.
    QVariantList weightFlowRateRaw;

    QVariantList summaryLines;
    QVariantMap detectorResults;
    QVariantMap portalAnalysis;
    QVariant phaseSummaries;
    QVariantList phases;

    // True when this projection holds a real shot (id != 0). convertShotRecord()
    // returns a default-constructed ShotProjection on lookup failure; isValid()
    // is the cheapest reliable way to detect that.
    bool isValid() const { return id != 0; }

    // Human-readable equipment package, e.g. "Niche Zero / Decent 18g Ridged".
    // Empty when the shot has no package. The advisor scopes and keys on
    // equipmentId; this is what a person reads for the same thing.
    Q_INVOKABLE QString equipmentLabel() const;

    // "Is this shot linked to a coffee bag?" — the ShotProjection-typed form of
    // the shared bagIdIsSet() predicate. Q_INVOKABLE so QML can ask the same.
    Q_INVOKABLE bool hasBag() const { return bagIdIsSet(bagId); }

    // Build the legacy QVariantMap shape — same keys, same nested types as the
    // pre-Q_GADGET convertShotRecord() return value. Callers: toJsonObject()
    // (delegates here), tests, and QML. Direct C++ consumers in the shot-list
    // HTML page and visualizer exporter read fields off the typed projection
    // instead.
    //
    // Q_INVOKABLE because QML needs a PLAIN-JS copy of a shot it can then edit,
    // and cannot make one itself: `Object.assign({}, shot)` and spread copy own
    // properties, while a gadget's Q_PROPERTYs are accessors on the prototype,
    // so enumeration silently returns almost nothing. PostShotReviewPage
    // answered that with a hand-written field whitelist, which is a second
    // declaration of this function's body in another language — it fell behind
    // twice (recipeId, then the whole equipment package, which keyed every
    // conversation opened from that page to the unpackaged pool). One list.
    Q_INVOKABLE QVariantMap toVariantMap() const;

    // QJsonObject form for MCP (shots_get_detail, shots_compare). Internally
    // delegates to QJsonObject::fromVariantMap(toVariantMap()).
    QJsonObject toJsonObject() const;

    // Build a ShotProjection from the legacy QVariantMap shape (or any JS
    // object QML hands across a Q_INVOKABLE boundary). Used by Q_INVOKABLE
    // methods that take `const ShotProjection&`: a registered QMetaType
    // converter (see registerMetaTypeConverters() called once at startup)
    // routes QVariantMap → ShotProjection through this method, so QML callers
    // passing a JS object — including the plain-JS clone produced by
    // PostShotReviewPage's clonePersistedShot (used in onShotBadgesUpdated and
    // saveEditedShot) — still satisfy the parameter.
    static ShotProjection fromVariantMap(const QVariantMap& map);

    // Coerce a QVariant arg (from a Q_INVOKABLE taking `const QVariant&`) into a
    // ShotProjection, accepting BOTH shapes QML may hand across the boundary:
    //   - a genuine ShotProjection gadget (e.g. the raw shotReady() wrapper), or
    //   - a plain JS object → QVariantMap (e.g. PostShotReviewPage's
    //     clonePersistedShot result after a badge update / metadata edit).
    // The registered QVariantMap→ShotProjection metatype converter does NOT
    // reliably engage on the Qt 6.11 QML→C++ invokable argument-binding path
    // (it throws "Could not convert argument from [object Object] to
    // ShotProjection"), so invokables that may receive an edited/cloned shot
    // take `const QVariant&` and coerce here instead. Same approach as
    // AIManager's coerceShot() (#1298).
    static ShotProjection coerce(const QVariant& v);

    // Register the QVariantMap → ShotProjection converter. Call once at
    // application startup (main.cpp). Idempotent across calls.
    static void registerMetaTypeConverters();
};

Q_DECLARE_METATYPE(ShotProjection)
