#pragma once

// C++ reads typed fields; QML reads them by name, since the engine surfaces a
// Q_GADGET's Q_PROPERTYs as JS properties. Field names are the map keys that
// toVariantMap()/toJsonObject() emit for consumers that need a map (web HTML
// rendering, MCP JSON, the visualizer.coffee uploader).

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
    // Exposed so the shot editor can re-point a shot to a different package.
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
    // "No bag" sentinel is bagId <= 0 (default -1) — see bagIdIsSet() in bagid.h.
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

    // Loosely typed: nested structures passed through to QML / MCP without
    // per-field reads in C++.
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
    QString equipmentState;
    QString equipmentName;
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
    QString yieldMode;
    double yieldAnchorValue = 0.0;
    double flowCalibration = 0.0;
    QString stoppedBy;  // #1161: "weight"|"volume"|"manual"|"profileEnd"|""
    QString profileJson;
    QString profileKbId;
    // Canonical display name of the KB entry THIS SHOT's analysis was resolved
    // to by SHAPE. Empty for a title match (its own name said so, nothing to
    // explain), a miss, or an ambiguous shape (no single entry to name).
    //
    // Derived at load, never persisted. Distinct from ProfileInfo::kbDerivedFrom,
    // which describes whatever profile currently bears this title: the two
    // diverge once that profile is edited or deleted.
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

    // convertShotRecord() returns a default-constructed projection on lookup failure.
    bool isValid() const { return id != 0; }

    // e.g. "Niche Zero / Decent 18g Ridged"; empty when the shot has no package.
    Q_INVOKABLE QString equipmentLabel() const;

    Q_INVOKABLE bool hasBag() const { return bagIdIsSet(bagId); }

    // Q_INVOKABLE because QML needs a PLAIN-JS copy of a shot it can edit and
    // cannot make one itself: `Object.assign({}, shot)` and spread copy own
    // properties, while a gadget's Q_PROPERTYs are accessors on the prototype,
    // so enumeration silently returns almost nothing. Keep this the one field
    // list; a QML whitelist copy drops fields as they are added.
    Q_INVOKABLE QVariantMap toVariantMap() const;

    QJsonObject toJsonObject() const;

    // Also backs the registered QVariantMap → ShotProjection converter
    // (registerMetaTypeConverters()); invokables still go through coerce(),
    // since that converter is unreliable on QML argument binding.
    static ShotProjection fromVariantMap(const QVariantMap& map);

    // Accepts either a ShotProjection gadget or a plain JS object (e.g.
    // PostShotReviewPage's clonePersistedShot result). The registered
    // QVariantMap→ShotProjection converter does NOT reliably engage on the
    // Qt 6.11 QML→C++ invokable argument-binding path ("Could not convert
    // argument from [object Object] to ShotProjection"), so invokables that
    // may receive an edited/cloned shot take `const QVariant&` and coerce here.
    // Same approach as AIManager's coerceShot() (#1298).
    static ShotProjection coerce(const QVariant& v);

    // Call once at application startup (main.cpp). Idempotent.
    static void registerMetaTypeConverters();
};

Q_DECLARE_METATYPE(ShotProjection)
