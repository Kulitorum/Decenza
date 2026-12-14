#include "core/diagnosticlogging.h"
#include "settings_calibration.h"
#include "settings.h"
#include "../machine/sawlogging.h"
#include "../machine/sawprediction.h"
#include "../ble/scales/scaletypeids.h"  // ScaleTypeIds::normalizeScaleTypeId (dependency-free)

// Aliases, not copies — see sawlogging.h.
#define SAWC_LOG(msg)  SAW_LOG_STDERR("Learning", msg)
#define SAWC_WARN(msg) SAW_WARN_STDERR("Learning", msg)

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QtMath>
#include <algorithm>
#include <limits>

namespace {

// One median is 3 shots. Unlike flow calibration, SAW sends only a stop command and
// creates no feedback loop, so a single confirmed batch is sufficient signal. See
// docs/CLAUDE_MD/SAW_LEARNING.md.
constexpr qsizetype kSawMinMediansForGraduation = 1;

constexpr qsizetype kBatchSize = 3;
constexpr qsizetype kMaxPairHistory = 10;
constexpr double kBatchMaxDeviation = 1.5;    // seconds — single lag from batch median

// The read window for sawLearnedLagFor and getExpectedDripFor. NOT every per-pair reader:
// sawLearningEntriesFor honours its caller's maxEntries (8 or 12), and sawLearnedLagFor may
// walk further than this to find three entries with flow > 0.5.
constexpr qsizetype kSawReadWindow = 3;

// No basket in the active package. Unreachable by sawBasketKey() because "(" and ")" are
// not alphanumeric (NOT because its output is [a-z0-9-]; it is not).
const QLatin1String kNoBasketKey("(none)");

QJsonObject parseFlowCalBatch(const QSettings& settings) {
    QJsonParseError parseError;
    QJsonObject map = QJsonDocument::fromJson(
        settings.value("calibration/flowCalBatch", "{}").toByteArray(),
        &parseError).object();
    if (parseError.error != QJsonParseError::NoError) {
        DIAG_WARN(CALIBRATION, "SettingsCalibration") << "corrupt flowCalBatch JSON:" << parseError.errorString();
        const_cast<QSettings&>(settings).setValue("calibration/flowCalBatch", "{}");
        return QJsonObject();
    }
    return map;
}

}  // namespace

SettingsCalibration::SettingsCalibration(Settings* owner, QObject* parent)
    : QObject(parent)
    , m_owner(owner)
{
}

void SettingsCalibration::setServingScaleTypeProvider(std::function<QString()> provider) {
    m_servingScaleType = std::move(provider);
}

QString SettingsCalibration::currentScaleType() const {
    // Keying on the SAVED type writes BLE-served shots into the "decent-wifi" pool: the
    // WiFi scale stays the saved primary while every sample arrives over BLE (four
    // consecutive BLE shots logged scale="decent-wifi" on-device).
    const QString serving = m_servingScaleType ? m_servingScaleType() : QString();
    if (!serving.isEmpty() && ScaleTypeIds::isCanonicalScaleTypeId(serving))
        return serving;

    // Non-canonical is EXPECTED for "flow" and test doubles. For a real driver missing
    // from ScaleTypeIds::kAll it silently trains the saved primary's pool with its own
    // latency; the real guard is everyScaleTypeIsInTheCanonicalVocabulary, this is for
    // field logs. qDebug, not qWarning: tests serving a non-canonical type run under
    // failOnWarning().
    if (!serving.isEmpty() && serving != QLatin1String("flow")
        && serving != m_warnedNonCanonicalScale) {
        m_warnedNonCanonicalScale = serving;
        DIAG_DEBUG(CALIBRATION, "SettingsCalibration") << "serving scale reports non-canonical type-id"
                 << serving << "- SAW will key on the saved primary instead."
                 << "If this is a real scale, add it to ScaleTypeIds::kAll.";
    }
    // Defensive: a legacy display name can slip through pre-migration.
    return ScaleTypeIds::normalizeScaleTypeId(m_owner ? m_owner->scaleType() : QStringLiteral("decent"));
}

QString SettingsCalibration::resolveScaleKey(const QString& explicitKey) const {
    if (explicitKey.isEmpty())
        return currentScaleType();
    // Load-bearing for sawModelSource(), which compares the key RAW against each
    // global-pool entry's "scale": an un-normalized legacy name there reports
    // "scaleDefault" where the truth is "globalPool". The key-derived paths normalize
    // again, which does not make this line removable.
    return ScaleTypeIds::normalizeScaleTypeId(explicitKey);
}

void SettingsCalibration::invalidateCache() {
    m_sawHistoryCacheDirty = true;
    m_sawConvergedCache = -1;
    m_sawConvergedScaleType.clear();
    m_perProfileFlowCalCacheValid = false;
    m_perProfileSawHistoryCacheValid = false;
    m_perProfileSawBatchCacheValid = false;

    // An open SettingsCalibrationTab would otherwise show pre-reset values.
    emit flowCalibrationMultiplierChanged();
    emit autoFlowCalibrationChanged();
    emit perProfileFlowCalibrationChanged();
    emit sawLearnedLagChanged();
}

// Flow calibration

double SettingsCalibration::flowCalibrationMultiplier() const {
    return m_settings.value("calibration/flowMultiplier", 1.0).toDouble();
}

void SettingsCalibration::setFlowCalibrationMultiplier(double multiplier) {
    // Upper bound 3.0 matches DE1 firmware v1337 (de1app parity).
    multiplier = qBound(0.35, multiplier, 3.0);
    if (qAbs(flowCalibrationMultiplier() - multiplier) > 0.001) {
        m_settings.setValue("calibration/flowMultiplier", multiplier);
        emit flowCalibrationMultiplierChanged();
    }
}

bool SettingsCalibration::autoFlowCalibration() const {
    return m_settings.value("calibration/autoFlowCalibration", true).toBool();
}

void SettingsCalibration::setAutoFlowCalibration(bool enabled) {
    if (autoFlowCalibration() != enabled) {
        m_settings.setValue("calibration/autoFlowCalibration", enabled);
        emit autoFlowCalibrationChanged();
    }
}

double SettingsCalibration::profileFlowCalibration(const QString& profileFilename) const {
    QJsonObject map = allProfileFlowCalibrations();
    if (map.contains(profileFilename)) {
        return map[profileFilename].toDouble();
    }
    return 0.0;
}

bool SettingsCalibration::setProfileFlowCalibration(const QString& profileFilename, double multiplier) {
    if (profileFilename.isEmpty()) {
        DIAG_WARN(CALIBRATION, "SettingsCalibration") << "setProfileFlowCalibration called with empty profile filename";
        return false;
    }
    // Only rejects obviously-corrupt values; MainController::computeAutoFlowCalibration
    // applies the firmware-dependent ceiling (1.8 on older firmware, 2.7 on v1337+).
    if (multiplier < kProfileFlowCalMin || multiplier > kProfileFlowCalMax) {
        DIAG_WARN(CALIBRATION, "SettingsCalibration") << "rejecting per-profile flow calibration"
                   << multiplier << "for" << profileFilename
                   << "(outside [" << kProfileFlowCalMin << "," << kProfileFlowCalMax << "])";
        return false;
    }
    QJsonObject map = allProfileFlowCalibrations();
    map[profileFilename] = multiplier;
    savePerProfileFlowCalMap(map);
    // Pending ideals were computed against the OLD C. Here rather than at the callers so
    // an MCP write or settings import cannot fold stale ideals into the next median.
    clearFlowCalPendingIdeals(profileFilename);
    return true;
}

void SettingsCalibration::clearProfileFlowCalibration(const QString& profileFilename) {
    if (profileFilename.isEmpty()) {
        DIAG_WARN(CALIBRATION, "SettingsCalibration") << "clearProfileFlowCalibration called with empty profile filename";
        return;
    }
    QJsonObject map = allProfileFlowCalibrations();
    map.remove(profileFilename);
    savePerProfileFlowCalMap(map);
    // Pending ideals were computed at the old C.
    clearFlowCalPendingIdeals(profileFilename);
}

double SettingsCalibration::effectiveFlowCalibration(const QString& profileFilename) const {
    if (autoFlowCalibration()) {
        double perProfile = profileFlowCalibration(profileFilename);
        if (perProfile > 0.0) {
            return perProfile;
        }
    }
    return flowCalibrationMultiplier();
}

bool SettingsCalibration::hasProfileFlowCalibration(const QString& profileFilename) const {
    if (!autoFlowCalibration()) return false;
    QJsonObject map = allProfileFlowCalibrations();
    return map.contains(profileFilename);
}

QJsonObject SettingsCalibration::allProfileFlowCalibrations() const {
    if (m_perProfileFlowCalCacheValid)
        return m_perProfileFlowCalCache;

    QJsonParseError parseError;
    QJsonObject map = QJsonDocument::fromJson(
        m_settings.value("calibration/perProfileFlow", "{}").toByteArray(),
        &parseError).object();
    if (parseError.error != QJsonParseError::NoError) {
        DIAG_WARN(CALIBRATION, "SettingsCalibration") << "corrupt perProfileFlow JSON:" << parseError.errorString()
                   << "- raw data:" << m_settings.value("calibration/perProfileFlow").toByteArray().left(200)
                   << "- per-profile flow calibrations lost";
        m_settings.setValue("calibration/perProfileFlow", "{}");
        map = QJsonObject();
    }
    // INVARIANT: All modifications to "calibration/perProfileFlow" in QSettings
    // MUST go through savePerProfileFlowCalMap() to maintain cache consistency.
    m_perProfileFlowCalCache = map;
    m_perProfileFlowCalCacheValid = true;
    return m_perProfileFlowCalCache;
}

void SettingsCalibration::savePerProfileFlowCalMap(const QJsonObject& map) {
    m_settings.setValue("calibration/perProfileFlow", QJsonDocument(map).toJson(QJsonDocument::Compact));
    m_perProfileFlowCalCache = map;
    m_perProfileFlowCalCacheValid = true;
    m_perProfileFlowCalVersion++;
    emit perProfileFlowCalibrationChanged();
}

// Auto flow calibration batch accumulator

QVector<double> SettingsCalibration::flowCalPendingIdeals(const QString& profileFilename) const {
    QJsonObject map = parseFlowCalBatch(m_settings);
    QVector<double> result;
    QJsonArray arr = map.value(profileFilename).toArray();
    for (const auto& v : arr)
        result.append(v.toDouble());
    return result;
}

void SettingsCalibration::appendFlowCalPendingIdeal(const QString& profileFilename, double ideal) {
    QJsonObject map = parseFlowCalBatch(m_settings);
    QJsonArray arr = map.value(profileFilename).toArray();
    arr.append(ideal);
    map[profileFilename] = arr;
    m_settings.setValue("calibration/flowCalBatch", QJsonDocument(map).toJson(QJsonDocument::Compact));
}

void SettingsCalibration::clearFlowCalPendingIdeals(const QString& profileFilename) {
    QJsonObject map = parseFlowCalBatch(m_settings);
    map.remove(profileFilename);
    m_settings.setValue("calibration/flowCalBatch", QJsonDocument(map).toJson(QJsonDocument::Compact));
}

namespace {
// Kept separate from flowCalBatch so clearing a batch (every formula migration does)
// does not erase the evidence that a profile is being rejected.
QJsonObject parseFlowCalRejections(const QSettings& s) {
    QJsonParseError err{};
    const QJsonObject parsed = QJsonDocument::fromJson(
        s.value("calibration/flowCalRejections", "{}").toString().toUtf8(), &err).object();
    if (err.error != QJsonParseError::NoError) {
        // RESET, not just return {}: the next noteFlowCalRejection() would otherwise
        // rewrite it from the empty map, discarding every other profile's run silently.
        DIAG_WARN(CALIBRATION, "SettingsCalibration") << "corrupt flowCalRejections JSON:"
                   << err.errorString() << "- rejection counts reset";
        const_cast<QSettings&>(s).setValue("calibration/flowCalRejections", "{}");
        return QJsonObject();
    }
    return parsed;
}
}  // namespace

int SettingsCalibration::flowCalRejectedShots(const QString& profileFilename) const {
    return parseFlowCalRejections(m_settings).value(profileFilename).toObject()
        .value("count").toInt(0);
}

QString SettingsCalibration::flowCalLastRejectionReason(const QString& profileFilename) const {
    return parseFlowCalRejections(m_settings).value(profileFilename).toObject()
        .value("reason").toString();
}

void SettingsCalibration::noteFlowCalRejection(const QString& profileFilename,
                                               const QString& reason) {
    QJsonObject map = parseFlowCalRejections(m_settings);
    QJsonObject entry = map.value(profileFilename).toObject();
    entry["count"] = entry.value("count").toInt(0) + 1;
    entry["reason"] = reason;
    map[profileFilename] = entry;
    m_settings.setValue("calibration/flowCalRejections",
                        QJsonDocument(map).toJson(QJsonDocument::Compact));
}

void SettingsCalibration::clearFlowCalRejections(const QString& profileFilename) {
    QJsonObject map = parseFlowCalRejections(m_settings);
    if (!map.contains(profileFilename))
        return;  // Don't rewrite the key on every successful shot.
    map.remove(profileFilename);
    m_settings.setValue("calibration/flowCalRejections",
                        QJsonDocument(map).toJson(QJsonDocument::Compact));
}

// SAW (Stop-at-Weight) learning

double SettingsCalibration::sawLearnedLag() const {
    ensureSawCacheLoaded();

    const QJsonArray& arr = m_sawHistoryCache;
    if (arr.isEmpty()) {
        return 1.5;
    }

    QString currentScale = currentScaleType();
    double sumLag = 0;
    int count = 0;

    for (qsizetype i = arr.size() - 1; i >= 0 && count < 3; --i) {
        QJsonObject obj = arr[i].toObject();
        if (obj["scale"].toString() == currentScale) {
            if (obj.contains("drip") && obj.contains("flow")) {
                double drip = obj["drip"].toDouble();
                double flow = obj["flow"].toDouble();
                if (flow > 0.5) {
                    sumLag += drip / flow;
                    count++;
                }
            } else if (obj.contains("lag")) {
                // Old format
                sumLag += obj["lag"].toDouble();
                count++;
            }
        }
    }

    return count > 0 ? sumLag / count : 1.5;
}

void SettingsCalibration::ensureSawCacheLoaded() const {
    if (!m_sawHistoryCacheDirty) return;
    QByteArray data = m_settings.value("saw/learningHistory").toByteArray();
    if (data.isEmpty()) {
        m_sawHistoryCache = QJsonArray();
    } else {
        QJsonDocument doc = QJsonDocument::fromJson(data);
        m_sawHistoryCache = doc.array();
    }
    m_sawHistoryCacheDirty = false;
    m_sawConvergedCache = -1;
}

bool SettingsCalibration::isSawConverged(QString scaleType) const {
    scaleType = ScaleTypeIds::normalizeScaleTypeId(scaleType);
    ensureSawCacheLoaded();

    if (m_sawConvergedCache >= 0 && m_sawConvergedScaleType == scaleType) {
        return m_sawConvergedCache == 1;
    }

    const QJsonArray& arr = m_sawHistoryCache;
    if (arr.isEmpty()) {
        m_sawConvergedCache = 0;
        m_sawConvergedScaleType = scaleType;
        return false;
    }

    QVector<double> overshoots;
    for (qsizetype i = arr.size() - 1; i >= 0 && overshoots.size() < 5; --i) {
        QJsonObject obj = arr[i].toObject();
        if (obj["scale"].toString() == scaleType && obj.contains("overshoot")) {
            overshoots.append(qAbs(obj["overshoot"].toDouble()));
        }
    }

    if (overshoots.size() < 3) {
        m_sawConvergedCache = 0;
        m_sawConvergedScaleType = scaleType;
        return false;
    }

    double sum = 0;
    for (double v : overshoots) sum += v;
    bool converged = (sum / overshoots.size()) < 1.5;

    // Three same-direction misses over 1g mean the prediction is systematically off
    // (bean/grind change).
    if (converged && overshoots.size() >= 3) {
        QVector<double> signedOvershoots;
        for (qsizetype i = arr.size() - 1; i >= 0 && signedOvershoots.size() < 3; --i) {
            QJsonObject obj = arr[i].toObject();
            if (obj["scale"].toString() == scaleType && obj.contains("overshoot")) {
                signedOvershoots.append(obj["overshoot"].toDouble());
            }
        }
        if (signedOvershoots.size() >= 3) {
            bool allPositive = true, allNegative = true;
            for (double v : signedOvershoots) {
                if (v <= 1.0) allPositive = false;
                if (v >= -1.0) allNegative = false;
            }
            if (allPositive || allNegative) {
                SAWC_LOG(QStringLiteral("Divergence detected: last 3 overshoots all %1 "
                                        "— forcing adaptation mode")
                             .arg(allPositive ? QStringLiteral("positive")
                                              : QStringLiteral("negative")));
                converged = false;
            }
        }
    }

    m_sawConvergedCache = converged ? 1 : 0;
    m_sawConvergedScaleType = scaleType;
    return converged;
}

QList<QPair<double, double>> SettingsCalibration::sawLearningEntries(QString scaleType, int maxEntries) const {
    scaleType = ScaleTypeIds::normalizeScaleTypeId(scaleType);
    ensureSawCacheLoaded();
    QList<QPair<double, double>> result;
    for (qsizetype i = m_sawHistoryCache.size() - 1; i >= 0 && result.size() < maxEntries; --i) {
        QJsonObject obj = m_sawHistoryCache[i].toObject();
        if (obj["scale"].toString() == scaleType) {
            if (obj.contains("drip")) {
                result.append({obj["drip"].toDouble(), obj["flow"].toDouble()});
            } else if (obj.contains("lag")) {
                // Convert old lag format: drip ≈ lag * typical_flow
                double lag = obj["lag"].toDouble();
                result.append({lag * 4.0, 4.0});
            }
        }
    }
    return result;
}

double SettingsCalibration::sensorLag(const QString& scaleType)
{
    // Values from de1app device_scale.tcl. The +0.1s call sites add is the DE1's own
    // stop-command lag, so this stays scale-specific.
    const QString id = ScaleTypeIds::normalizeScaleTypeId(scaleType);
    if (id == "bookoo")           return 0.50;
    if (id == "acaia")            return 0.69;
    if (id == "acaiapyxis")       return 0.69;  // Same Acaia BLE protocol
    if (id == "felicita")         return 0.50;
    if (id == "atomheart_eclair") return 0.50;
    if (id == "hiroiajimmy")      return 0.25;
    if (id == "decent")           return 0.38;  // also the QSettings default before pairing
    if (id == "skale")            return 0.38;
    if (id == "decent-wifi")      return 0.38;  // WiFi transport of the Half Decent Scale
    if (id == "decent-usb")       return 0.38;  // USB transport of the Half Decent Scale
    // A canonical id here is a supported scale nobody has measured yet (six of the
    // sixteen), so warning would fire on every SAW read. Only a non-canonical id, which
    // keys its own orphan pool, is worth a warning.
    if (ScaleTypeIds::isCanonicalScaleTypeId(id)) {
        SAWC_LOG(QStringLiteral("No measured sensor lag for %1 — using the 0.38 s default "
                                "until learning has data").arg(id));
    } else {
        SAWC_WARN(QStringLiteral("Unknown scale type for sensorLag: %1 — using default 0.38 s. "
                                 "If this is a real scale, add it to ScaleTypeIds::kAll.")
                      .arg(scaleType));
    }
    return 0.38;  // de1app default
}

void SettingsCalibration::addSawLearningPoint(double drip, double flowRate, QString scaleType,
                                              double overshoot, const QString& profileFilename,
                                              const QString& basketKey) {
    scaleType = ScaleTypeIds::normalizeScaleTypeId(scaleType);

    // Scale glitches can produce negative values.
    if (drip < 0 || flowRate < 0) {
        SAWC_WARN(QStringLiteral("Invalid learning point rejected: drip=%1 g flow=%2 g/s")
                      .arg(drip, 0, 'f', 2).arg(flowRate, 0, 'f', 2));
        return;
    }

    // Implied lag > 4s is beyond any real BLE scale (≈ 3.5s worst case). Below 0.5 g/s
    // the ratio is meaningless (0.1 g/s would flag a 0.39g drip).
    if (flowRate > 0.5 && drip / flowRate > 4.0) {
        SAWC_WARN(QStringLiteral("Implied lag too high (%1 s), skipping learning: "
                                 "drip=%2 g flow=%3 g/s")
                      .arg(drip / flowRate, 0, 'f', 2).arg(drip, 0, 'f', 2)
                      .arg(flowRate, 0, 'f', 2));
        return;
    }

    // Not for an auto-reset candidate (overshoot < -6g): the model may be systematically
    // wrong and must accept the new baseline rather than defend the stale one.
    bool isAutoResetCandidate = (overshoot < -6.0);
    if (!isAutoResetCandidate && isSawConverged(scaleType)) {
        double expectedDrip = getExpectedDripFor(profileFilename, scaleType, flowRate, basketKey);
        double threshold = qMax(3.0, expectedDrip);
        if (qAbs(drip - expectedDrip) > threshold) {
            SAWC_WARN(QStringLiteral("Outlier rejected: drip=%1 g expected=%2 g threshold=%3 g "
                                     "(converged, deviation too high)")
                          .arg(drip, 0, 'f', 2).arg(expectedDrip, 0, 'f', 2)
                          .arg(threshold, 0, 'f', 2));
            return;
        }
    }

    if (!profileFilename.isEmpty()) {
        addSawPerPairEntry(drip, flowRate, scaleType, overshoot, profileFilename, basketKey);
        return;
    }

    // Legacy path (profile unknown): straight into the global pool.
    QByteArray data = m_settings.value("saw/learningHistory").toByteArray();
    QJsonArray arr;
    if (!data.isEmpty()) {
        QJsonParseError parseError;
        QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
        if (doc.isArray()) {
            arr = doc.array();
        } else {
            SAWC_WARN(QStringLiteral("Learning history corrupted, starting fresh: %1")
                          .arg(parseError.errorString()));
        }
    }

    // Two consecutive 6g+ early stops on this scale mean learning is stuck; the new
    // entry becomes the sole baseline. Do NOT return early here, or the reset wipes
    // history without saving anything.
    if (isAutoResetCandidate) {
        bool prevAlsoEarly = false;
        for (qsizetype i = arr.size() - 1; i >= 0; --i) {
            QJsonObject obj = arr[i].toObject();
            if (obj["scale"].toString() == scaleType) {
                prevAlsoEarly = (obj["overshoot"].toDouble() < -6.0);
                break;
            }
        }
        if (prevAlsoEarly) {
            SAWC_WARN(QStringLiteral("2nd consecutive early stop for %1 — resetting learning "
                                     "(both shots overshoot <-6g)").arg(scaleType));
            QJsonArray filtered;
            for (int i = 0; i < arr.size(); ++i) {
                if (arr[i].toObject()["scale"].toString() != scaleType)
                    filtered.append(arr[i]);
            }
            arr = filtered;
        }
    }

    QJsonObject entry;
    entry["drip"] = drip;          // grams after the stop command
    entry["flow"] = flowRate;      // at the stop
    entry["scale"] = scaleType;
    entry["overshoot"] = overshoot; // grams over/under target
    entry["ts"] = QDateTime::currentSecsSinceEpoch();
    arr.append(entry);

    // Converged mode reads up to 20.
    while (arr.size() > 50) {
        arr.removeFirst();
    }

    m_settings.setValue("saw/learningHistory", QJsonDocument(arr).toJson());
    m_sawHistoryCacheDirty = true;
    m_sawConvergedCache = -1;
    emit sawLearnedLagChanged();
}

QJsonObject SettingsCalibration::sawLearningExport() const {
    QJsonObject o;
    const QByteArray lh = m_settings.value("saw/learningHistory").toByteArray();
    if (!lh.isEmpty()) o["learningHistory"] = QJsonDocument::fromJson(lh).array();
    const QByteArray ph = m_settings.value("saw/perProfileHistory").toByteArray();
    if (!ph.isEmpty()) o["perProfileHistory"] = QJsonDocument::fromJson(ph).object();
    const QByteArray pb = m_settings.value("saw/perProfileBatch").toByteArray();
    if (!pb.isEmpty()) o["perProfileBatch"] = QJsonDocument::fromJson(pb).object();
    if (m_settings.contains("saw/globalBootstrapLag"))
        o["globalBootstrapLag"] = m_settings.value("saw/globalBootstrapLag").toDouble();
    // Carry the quarantined blob, or a transfer after a corruption leaves the only copy of
    // the salvageable bytes on the old device.
    for (const auto& key : {QStringLiteral("saw/perProfileHistory.corrupt"),
                            QStringLiteral("saw/perProfileHistory.corruptAt"),
                            QStringLiteral("saw/perProfileBatch.corrupt"),
                            QStringLiteral("saw/perProfileBatch.corruptAt")}) {
        if (m_settings.contains(key))
            o[key.mid(4)] = QString::fromUtf8(m_settings.value(key).toByteArray());
    }
    return o;
}

void SettingsCalibration::sawLearningImport(const QJsonObject& o) {
    for (const auto& key : {QStringLiteral("perProfileHistory.corrupt"),
                            QStringLiteral("perProfileHistory.corruptAt"),
                            QStringLiteral("perProfileBatch.corrupt"),
                            QStringLiteral("perProfileBatch.corruptAt")}) {
        if (o.contains(key))
            m_settings.setValue(QStringLiteral("saw/") + key, o[key].toString().toUtf8());
    }
    if (o.contains("learningHistory"))
        m_settings.setValue("saw/learningHistory", QJsonDocument(o["learningHistory"].toArray()).toJson());
    if (o.contains("perProfileHistory"))
        m_settings.setValue("saw/perProfileHistory", QJsonDocument(o["perProfileHistory"].toObject()).toJson());
    if (o.contains("perProfileBatch"))
        m_settings.setValue("saw/perProfileBatch", QJsonDocument(o["perProfileBatch"].toObject()).toJson());
    if (o.contains("globalBootstrapLag"))
        m_settings.setValue("saw/globalBootstrapLag", o["globalBootstrapLag"].toDouble());
    m_sawHistoryCacheDirty = true;
    m_sawConvergedCache = -1;
    m_perProfileSawHistoryCacheValid = false;
    m_perProfileSawBatchCacheValid = false;
    emit sawLearnedLagChanged();
}

void SettingsCalibration::resetSawLearning() {
    m_settings.remove("saw/learningHistory");
    m_settings.remove("saw/perProfileHistory");
    m_settings.remove("saw/perProfileBatch");
    m_settings.remove("saw/globalBootstrapLag");
    // The corruption latch too: this is the user saying "start over".
    for (const auto& qkey : {QStringLiteral("saw/perProfileHistory.corrupt"),
                             QStringLiteral("saw/perProfileHistory.corruptAt"),
                             QStringLiteral("saw/perProfileBatch.corrupt"),
                             QStringLiteral("saw/perProfileBatch.corruptAt")}) {
        m_settings.remove(qkey);
    }
    m_sawHistoryCacheDirty = true;
    m_sawConvergedCache = -1;
    m_perProfileSawHistoryCacheValid = false;
    m_perProfileSawBatchCacheValid = false;
    SAWC_LOG(QStringLiteral("Reset all learning"));
    emit sawLearnedLagChanged();

    emit sawLearningResetRequested();
}

bool SettingsCalibration::hasSawLearningForProfile(const QString& profileFilename,
                                                   const QString& scaleType) const {
    if (profileFilename.isEmpty()) return false;
    // Same exact-or-"::" prefix rule as resetSawLearningForProfile, for the reason there.
    const QString legacyKey = sawLegacyPairKey(profileFilename, resolveScaleKey(scaleType));
    const QString perBasketPrefix = legacyKey + QStringLiteral("::");
    const auto anyIn = [&](const QJsonObject& map) {
        for (auto it = map.begin(); it != map.end(); ++it) {
            if ((it.key() == legacyKey || it.key().startsWith(perBasketPrefix))
                && !it.value().toArray().isEmpty())
                return true;
        }
        return false;
    };
    return anyIn(loadPerProfileSawHistoryMap()) || anyIn(loadPerProfileSawBatchMap());
}

void SettingsCalibration::resetSawLearningForProfile(const QString& profileFilename, const QString& scaleType) {
    if (profileFilename.isEmpty()) {
        SAWC_WARN(QStringLiteral("resetSawLearningForProfile called with empty profile"));
        return;
    }
    // The legacy key prefixes every per-basket key for the pair, so one test covers both
    // shapes. It must be exact-or-"::", not a bare startsWith: "p::decent" IS a prefix of
    // "p::decent-wifi::<basket>", so resetting the BLE scale would wipe the WiFi and USB
    // scales' learning.
    const QString legacyKey = sawLegacyPairKey(profileFilename, scaleType);
    const QString perBasketPrefix = legacyKey + QStringLiteral("::");
    const auto matches = [&](const QString& k) {
        return k == legacyKey || k.startsWith(perBasketPrefix);
    };
    QJsonObject historyMap = loadPerProfileSawHistoryMap();
    QJsonObject batchMap = loadPerProfileSawBatchMap();
    int removed = 0;
    for (const QString& k : historyMap.keys()) {
        if (matches(k)) { historyMap.remove(k); ++removed; }
    }
    for (const QString& k : batchMap.keys()) {
        if (matches(k)) { batchMap.remove(k); ++removed; }
    }
    if (removed > 0) {
        savePerProfileSawHistoryMap(historyMap);
        savePerProfileSawBatchMap(batchMap);
        SAWC_LOG(QStringLiteral("Reset perProfileHistory for %1 — %2 bucket(s) across all baskets")
                     .arg(legacyKey).arg(removed));
        emit sawLearnedLagChanged();
    }
}

// ---- per-(profile, scale) helpers ----

QString SettingsCalibration::sawLegacyPairKey(const QString& profileFilename, const QString& scaleType) {
    // The single normalization choke point for every per-pair key.
    return profileFilename + QStringLiteral("::") + ScaleTypeIds::normalizeScaleTypeId(scaleType);
}

QString SettingsCalibration::sawPairKey(const QString& profileFilename, const QString& scaleType,
                                        const QString& basketKey) {
    // Two-segment keys are what every pre-basket build wrote. They are NOT a fallback tier;
    // 2.0.3 copied them forward once and left them in place so a rollback is lossless.
    return sawLegacyPairKey(profileFilename, scaleType) + QStringLiteral("::")
           + (basketKey.isEmpty() ? QString(kNoBasketKey) : basketKey);
}

QString SettingsCalibration::sawBasketKey(const QString& brand, const QString& model) {
    const QString combined = (brand.trimmed() + QLatin1Char(' ') + model.trimmed()).trimmed();
    if (combined.isEmpty()) return QString(kNoBasketKey);
    QString out;
    out.reserve(combined.size());
    bool pendingDash = false;
    for (const QChar c : combined) {
        if (c.isLetterOrNumber()) {
            // NOT restricted to [a-z0-9-]: a non-Latin basket name passes through in its
            // own script.
            if (pendingDash && !out.isEmpty()) out.append(QLatin1Char('-'));
            pendingDash = false;
            out.append(c.toLower());
        } else {
            pendingDash = true;
        }
    }
    return out.isEmpty() ? QString(kNoBasketKey) : out;
}

QString SettingsCalibration::currentBasketKey() const {
    // SettingsDye caches the basket, so this is safe on the shot path.
    if (!m_owner || !m_owner->dye()) return QString(kNoBasketKey);
    return sawBasketKey(m_owner->dye()->dyeBasketBrand(), m_owner->dye()->dyeBasketModel());
}

QString SettingsCalibration::resolveBasketKey(const QString& explicitKey) const {
    return explicitKey.isEmpty() ? currentBasketKey() : explicitKey;
}

QJsonObject SettingsCalibration::loadSawMap(const QString& settingsKey) const {
    QJsonParseError parseError;
    const QByteArray raw = m_settings.value(settingsKey, "{}").toByteArray();
    QJsonObject map = QJsonDocument::fromJson(raw, &parseError).object();
    if (parseError.error == QJsonParseError::NoError) return map;

    // Resetting to "{}" destroys the only copy, and a truncated write is partly salvageable.
    // NEWEST capture wins: keep-first would retain a stale blob over months of rebuilt
    // learning. ("{}" is valid JSON, so a later read never re-quarantines it.)
    const QString quarantineKey = settingsKey + QStringLiteral(".corrupt");
    m_settings.setValue(quarantineKey, raw);
    m_settings.setValue(quarantineKey + QStringLiteral("At"),
                        QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    m_settings.setValue(settingsKey, "{}");
    SAWC_WARN(QStringLiteral("Corrupt %1 JSON: %2 — %3 bytes quarantined at %4, store reset")
                  .arg(settingsKey, parseError.errorString())
                  .arg(raw.size()).arg(quarantineKey));
    return QJsonObject();
}

QJsonObject SettingsCalibration::loadPerProfileSawHistoryMap() const {
    if (m_perProfileSawHistoryCacheValid) return m_perProfileSawHistoryCache;
    m_perProfileSawHistoryCache = loadSawMap(QStringLiteral("saw/perProfileHistory"));
    m_perProfileSawHistoryCacheValid = true;
    return m_perProfileSawHistoryCache;
}

void SettingsCalibration::savePerProfileSawHistoryMap(const QJsonObject& map) {
    m_settings.setValue("saw/perProfileHistory",
                        QJsonDocument(map).toJson(QJsonDocument::Compact));
    m_perProfileSawHistoryCache = map;
    m_perProfileSawHistoryCacheValid = true;
}

QJsonObject SettingsCalibration::loadPerProfileSawBatchMap() const {
    if (m_perProfileSawBatchCacheValid) return m_perProfileSawBatchCache;
    m_perProfileSawBatchCache = loadSawMap(QStringLiteral("saw/perProfileBatch"));
    m_perProfileSawBatchCacheValid = true;
    return m_perProfileSawBatchCache;
}

void SettingsCalibration::savePerProfileSawBatchMap(const QJsonObject& map) {
    m_settings.setValue("saw/perProfileBatch",
                        QJsonDocument(map).toJson(QJsonDocument::Compact));
    m_perProfileSawBatchCache = map;
    m_perProfileSawBatchCacheValid = true;
}

QJsonArray SettingsCalibration::perProfileSawHistory(const QString& profileFilename,
                                                     const QString& scaleType,
                                                     const QString& basketKey) const {
    return loadPerProfileSawHistoryMap()
        .value(sawPairKey(profileFilename, resolveScaleKey(scaleType), resolveBasketKey(basketKey)))
        .toArray();
}

double SettingsCalibration::globalSawBootstrapLag(const QString& scaleType) const {
    const QString key = QStringLiteral("saw/globalBootstrapLag/") + ScaleTypeIds::normalizeScaleTypeId(scaleType);
    return m_settings.value(key, 0.0).toDouble();
}

void SettingsCalibration::setGlobalSawBootstrapLag(const QString& scaleType, double lag) {
    const QString key = QStringLiteral("saw/globalBootstrapLag/") + ScaleTypeIds::normalizeScaleTypeId(scaleType);
    m_settings.setValue(key, lag);
}

// ---- per-(profile, scale) read path ----

QString SettingsCalibration::sawModelSource(const QString& profileFilename, QString scaleType,
                                            const QString& basketKey) const {
    scaleType = resolveScaleKey(scaleType);
    if (!profileFilename.isEmpty()) {
        if (!graduatedPairHistory(profileFilename, scaleType, basketKey).isEmpty())
            return QStringLiteral("perProfile");
    }
    if (globalSawBootstrapLag(scaleType) > 0.0) return QStringLiteral("globalBootstrap");
    ensureSawCacheLoaded();
    for (const auto& v : std::as_const(m_sawHistoryCache)) {
        if (v.toObject().value("scale").toString() == scaleType) return QStringLiteral("globalPool");
    }
    return QStringLiteral("scaleDefault");
}

// Oldest-first. Deliberately NO basket-blind fallback tier: pre-basket history was copied
// once (2.0.3) into the combinations actually pulled.
QJsonArray SettingsCalibration::graduatedPairHistory(const QString& profileFilename,
                                                     const QString& scaleType,
                                                     const QString& basketKey) const {
    if (profileFilename.isEmpty()) return QJsonArray();
    const QJsonArray pairHistory = perProfileSawHistory(profileFilename, scaleType, basketKey);
    return (pairHistory.size() >= kSawMinMediansForGraduation) ? pairHistory : QJsonArray();
}

QList<QPair<double, double>> SettingsCalibration::sawLearningEntriesFor(const QString& profileFilename,
                                                                       const QString& scaleType,
                                                                       int maxEntries,
                                                                       const QString& basketKey) const {
    const QString scale = resolveScaleKey(scaleType);
    QList<QPair<double, double>> result;
    const QJsonArray pairHistory = graduatedPairHistory(profileFilename, scale, basketKey);
    for (qsizetype i = pairHistory.size() - 1; i >= 0 && result.size() < maxEntries; --i) {
        QJsonObject obj = pairHistory[i].toObject();
        if (obj.contains("drip")) {
            result.append({obj["drip"].toDouble(), obj["flow"].toDouble()});
        }
    }
    if (!result.isEmpty()) return result;
    return sawLearningEntries(scale, maxEntries);
}

double SettingsCalibration::sawLearnedLagFor(const QString& profileFilename, const QString& scaleType,
                                             const QString& basketKey) const {
    const QString scale = resolveScaleKey(scaleType);
    const QJsonArray pairHistory = graduatedPairHistory(profileFilename, scale, basketKey);
    if (!pairHistory.isEmpty()) {
        double sumLag = 0;
        qsizetype count = 0;
        for (qsizetype i = pairHistory.size() - 1; i >= 0 && count < kSawReadWindow; --i) {
            QJsonObject obj = pairHistory[i].toObject();
            double drip = obj.value("drip").toDouble();
            double flow = obj.value("flow").toDouble();
            if (flow > 0.5) {
                sumLag += drip / flow;
                ++count;
            }
        }
        if (count > 0) return sumLag / count;
    }
    double bootstrap = globalSawBootstrapLag(scale);
    if (bootstrap > 0.0) return bootstrap;
    return sawLearnedLag();
}

double SettingsCalibration::getExpectedDripFor(const QString& profileFilename,
                                               const QString& scaleType,
                                               double currentFlowRate,
                                               const QString& basketKey) const {
    const QString scale = resolveScaleKey(scaleType);
    const QJsonArray pairHistory = graduatedPairHistory(profileFilename, scale, basketKey);
    if (!pairHistory.isEmpty()) {
        struct Entry { double drip; double flow; };
        QVector<Entry> entries;
        for (qsizetype i = pairHistory.size() - 1; i >= 0 && entries.size() < kSawReadWindow; --i) {
            QJsonObject obj = pairHistory[i].toObject();
            if (obj.contains("drip")) entries.append({obj["drip"].toDouble(), obj["flow"].toDouble()});
        }
        if (!entries.isEmpty()) {
            QVector<double> drips, flows;
            drips.reserve(entries.size());
            flows.reserve(entries.size());
            for (const Entry& e : std::as_const(entries)) {
                drips.append(e.drip);
                flows.append(e.flow);
            }
            const double prediction = SawPrediction::weightedDripPrediction(
                drips, flows, currentFlowRate,
                /*recencyMax=*/10.0, /*recencyMin=*/3.0);
            if (!qIsNaN(prediction)) {
                return prediction;
            }
        }
    }
    double bootstrap = globalSawBootstrapLag(scale);
    if (bootstrap > 0.0) {
        return qMin(currentFlowRate * bootstrap, 8.0);
    }
    return qMin(currentFlowRate * (sensorLag(scale) + 0.1), 8.0);
}

// ---- per-pair batch accumulator + commit ----

void SettingsCalibration::addSawPerPairEntry(double drip, double flowRate, const QString& scaleType,
                                             double overshoot, const QString& profileFilename,
                                             const QString& basketKey) {
    // An empty key would open a bucket no reader ever looks in.
    const QString basket = resolveBasketKey(basketKey);
    const QString key = sawPairKey(profileFilename, scaleType, basket);

    // 1. Pending batch
    QJsonObject batchMap = loadPerProfileSawBatchMap();
    QJsonArray batch = batchMap.value(key).toArray();
    QJsonObject entry;
    entry["drip"] = drip;
    entry["flow"] = flowRate;
    entry["overshoot"] = overshoot;
    entry["scale"] = scaleType;
    entry["profile"] = profileFilename;
    entry["basket"] = basket;
    entry["ts"] = QDateTime::currentSecsSinceEpoch();
    batch.append(entry);

    if (batch.size() < kBatchSize) {
        batchMap[key] = batch;
        savePerProfileSawBatchMap(batchMap);
        const double lag = (flowRate > 0.5) ? drip / flowRate : 0.0;
        SAWC_LOG(QStringLiteral("Accumulated drip=%1 g flow=%2 g/s for %3 (%4/%5) lag=%6 s")
                     .arg(drip, 0, 'f', 2).arg(flowRate, 0, 'f', 2).arg(key)
                     .arg(batch.size()).arg(kBatchSize).arg(lag, 0, 'f', 3));
        return;
    }

    // 2. Batch full. Each usable shot's lag sits beside the pair it came from.
    struct BatchLag { double lag; double drip; double flow; };
    QVector<double> overs;
    QVector<BatchLag> lagOf;
    overs.reserve(batch.size());
    lagOf.reserve(batch.size());
    for (const auto& v : std::as_const(batch)) {
        const QJsonObject o = v.toObject();
        const double entryDrip = o["drip"].toDouble();
        const double entryFlow = o["flow"].toDouble();
        overs.append(o["overshoot"].toDouble());
        if (entryFlow > 0.5) lagOf.append({entryDrip / entryFlow, entryDrip, entryFlow});
    }

    auto medianOf = [](QVector<double> v) -> double {
        if (v.isEmpty()) return 0.0;
        std::sort(v.begin(), v.end());
        const qsizetype n = v.size();
        return (n % 2 == 0) ? (v[n / 2 - 1] + v[n / 2]) / 2.0 : v[n / 2];
    };
    const double medianOver = medianOf(overs);

    // Unreachable from the app (ShotTimingController returns before emitting below
    // 0.5 g/s, shottimingcontroller.cpp), but sawLearningImport() writes a pending batch
    // with no validation.
    if (lagOf.isEmpty()) {
        SAWC_WARN(QStringLiteral("batch rejected — no shot had a usable flow for %1 — "
                                 "dropping batch").arg(key));
        batchMap.remove(key);
        savePerProfileSawBatchMap(batchMap);
        return;
    }

    // The committed pair is ONE shot's own (drip, flow), not medianOf(drips) over
    // medianOf(flows): with a small batch those come from different shots, so their
    // quotient is a lag no shot had, and sawLearningEntriesFor hands the pair to the
    // WeightProcessor that fires the stop.
    //
    // Measured on a 250-shot corpus via tools/saw_parity: −1.0% MAE overall, −2.3%
    // mid-flow, +2.4% WORSE at high flow (n=14) — noise. It is here for correctness, not
    // prediction; do not cite it as a performance result.
    //
    // medianOver stays a true median: it is never paired with a drip or flow to form a lag.
    //
    // Closest-lag rather than exact equality: an unusable flow can make the count even,
    // and no shot owns the averaged middle value.
    double commitDrip = 0.0;
    double commitFlow = 0.0;
    {
        QVector<double> lags;
        lags.reserve(lagOf.size());
        for (const auto& l : std::as_const(lagOf)) lags.append(l.lag);
        const double lagMedian = medianOf(lags);
        double bestDev = std::numeric_limits<double>::max();
        for (const auto& l : std::as_const(lagOf)) {
            const double dev = qAbs(l.lag - lagMedian);
            if (dev < bestDev) {
                bestDev = dev;
                commitDrip = l.drip;
                commitFlow = l.flow;
            }
        }
    }
    const double medianLag = commitDrip / commitFlow;

    // 3. Outlier check. Not IQR: three values are too few for a meaningful IQR.
    QString rejectReason;
    for (const auto& l : std::as_const(lagOf)) {
        const double dev = qAbs(l.lag - medianLag);
        if (dev > kBatchMaxDeviation) {
            rejectReason = QString("outlier lag=%1 deviates %2s > %3s from median")
                               .arg(l.lag).arg(dev).arg(kBatchMaxDeviation);
            break;
        }
    }
    if (!rejectReason.isEmpty()) {
        SAWC_WARN(QStringLiteral("batch rejected — %1 median_lag=%2 s for %3 — dropping batch")
                      .arg(rejectReason).arg(medianLag, 0, 'f', 3).arg(key));
        batchMap.remove(key);
        savePerProfileSawBatchMap(batchMap);
        return;
    }

    // 4. Auto-reset on the 2nd consecutive batch below -6g: effectively 6 bad shots,
    //    intentional debouncing for the batched model.
    QJsonObject historyMap = loadPerProfileSawHistoryMap();
    QJsonArray pairHistory = historyMap.value(key).toArray();
    if (medianOver < -6.0 && !pairHistory.isEmpty()) {
        QJsonObject lastMedian = pairHistory.last().toObject();
        if (lastMedian["overshoot"].toDouble() < -6.0) {
            SAWC_WARN(QStringLiteral("2nd consecutive overshoot<-6g for %1 — clearing "
                                     "committed history").arg(key));
            pairHistory = QJsonArray();
        }
    }

    // 5. Commit.
    QJsonObject medianEntry;
    medianEntry["drip"] = commitDrip;
    medianEntry["flow"] = commitFlow;
    medianEntry["overshoot"] = medianOver;
    medianEntry["scale"] = scaleType;
    medianEntry["profile"] = profileFilename;
    medianEntry["basket"] = basket;
    medianEntry["ts"] = QDateTime::currentSecsSinceEpoch();
    medianEntry["batchSize"] = batch.size();
    pairHistory.append(medianEntry);
    while (pairHistory.size() > kMaxPairHistory) pairHistory.removeFirst();
    historyMap[key] = pairHistory;
    savePerProfileSawHistoryMap(historyMap);

    // 6. Mirror into the global pool so isSawConverged and the legacy path keep working.
    QByteArray data = m_settings.value("saw/learningHistory").toByteArray();
    QJsonArray pool;
    if (!data.isEmpty()) {
        QJsonParseError parseError;
        QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
        if (doc.isArray()) pool = doc.array();
    }
    pool.append(medianEntry);
    while (pool.size() > 50) pool.removeFirst();
    m_settings.setValue("saw/learningHistory", QJsonDocument(pool).toJson());
    m_sawHistoryCacheDirty = true;
    m_sawConvergedCache = -1;

    batchMap.remove(key);
    savePerProfileSawBatchMap(batchMap);

    SAWC_LOG(QStringLiteral("Committed median lag=%1 s (drip=%2 g flow=%3 g/s) for %4 "
                            "— n_medians=%5")
                 .arg(medianLag, 0, 'f', 3).arg(commitDrip, 0, 'f', 2)
                 .arg(commitFlow, 0, 'f', 2).arg(key).arg(pairHistory.size()));

    recomputeGlobalSawBootstrap(scaleType);

    emit sawLearnedLagChanged();
}

void SettingsCalibration::recomputeGlobalSawBootstrap(const QString& scaleType) {
    // A cold-start prior for NEW pairs: one committed median (3 real shots) already beats
    // the sensorLag() constant, so every bucket with one contributes. The key stays
    // per-scale, so a new basket cold-starts from this scale's history.
    //
    // A store holding only pre-basket buckets yields NO bootstrap. That is correct: every
    // candidate would have been a frozen snapshot.
    QJsonObject map = loadPerProfileSawHistoryMap();
    QVector<double> lags;
    for (auto it = map.begin(); it != map.end(); ++it) {
        QJsonArray pairHistory = it.value().toArray();
        if (pairHistory.isEmpty()) continue;
        if (pairHistory.last().toObject().value("scale").toString() != scaleType) continue;
        QJsonObject last = pairHistory.last().toObject();
        // An inherited seed median was copied into EVERY basket, so it would vote N times.
        if (last.value("inherited").toBool()) continue;
        // Nor the frozen pre-basket bucket the 2.0.3 seed copied FROM: with one profile and
        // basket it alone would lift the count to 2 and average the live bucket with its past.
        if (it.key().count(QStringLiteral("::")) != 2) continue;
        double drip = last.value("drip").toDouble();
        double flow = last.value("flow").toDouble();
        if (flow > 0.5) lags.append(drip / flow);
    }
    if (lags.size() < 2) {
        // Logged: the exclusions above make zero contributors reachable, and a silent
        // return would leave no per-scale prior and no explanation.
        SAWC_LOG(QStringLiteral("Global bootstrap for %1 not computed — %2 eligible bucket(s)")
                     .arg(scaleType).arg(lags.size()));
        return;
    }
    std::sort(lags.begin(), lags.end());
    // Same IQR fence as flow cal's global median.
    if (lags.size() >= 4) {
        const qsizetype n = lags.size();
        const double q1 = lags[n / 4];
        const double q3 = lags[3 * n / 4];
        const double iqr = q3 - q1;
        const double lower = q1 - 1.5 * iqr;
        const double upper = q3 + 1.5 * iqr;
        QVector<double> filtered;
        for (double v : std::as_const(lags)) if (v >= lower && v <= upper) filtered.append(v);
        if (filtered.size() >= 2) lags = filtered;
    }
    const qsizetype n = lags.size();
    const double median = (n % 2 == 0) ? (lags[n / 2 - 1] + lags[n / 2]) / 2.0 : lags[n / 2];
    setGlobalSawBootstrapLag(scaleType, median);
    SAWC_LOG(QStringLiteral("Global bootstrap lag for %1 updated to %2 s "
                            "(median of %3 pairs with committed history)")
                 .arg(scaleType).arg(median, 0, 'f', 3).arg(n));
}
