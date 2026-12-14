#include "core/diagnosticlogging.h"
#include "shotfileparser.h"
#include "core/grinderaliases.h"
#include "network/tastecvamap.h"
#include "network/visualizernotes.h"
#include <QFile>
#include <QRegularExpression>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QUuid>
#include <QCryptographicHash>
#include <QDateTime>
#include <QTimeZone>
#include <QDebug>

namespace {
// visualizer.coffee serialises telemetry samples as JSON *strings*
// ("0.0", "9.42") — the same Tcl-huddle convention the profile JSON uses.
QVector<double> jsonArrayToDoubles(const QJsonArray& arr)
{
    QVector<double> out;
    out.reserve(arr.size());
    for (const QJsonValue& v : arr) {
        if (v.isDouble()) {
            out.append(v.toDouble());
        } else if (v.isString()) {
            bool ok = false;
            double d = v.toString().toDouble(&ok);
            if (ok) out.append(d);
            else out.append(0.0);  // keep alignment with the timeframe array
        } else {
            out.append(0.0);
        }
    }
    return out;
}

// visualizer.coffee string-encodes DYE scalars too ("16.2"), while a few
// (espresso_enjoyment) arrive as bare numbers. QJsonValue::toDouble() returns 0
// for a string value, so branch on the type (mirrors jsonToDouble in
// profileframe.cpp).
double jsonToScalar(const QJsonValue& v, double defaultVal = 0.0)
{
    if (v.isString()) {
        bool ok = false;
        const double d = v.toString().toDouble(&ok);
        return ok ? d : defaultVal;
    }
    return v.toDouble(defaultVal);
}
}  // namespace

ShotFileParser::ParseResult ShotFileParser::parse(const QByteArray& fileContents, const QString& filename)
{
    ParseResult result;
    QString content = QString::fromUtf8(fileContents);

    // Fall back to the filename: de1app names files YYYYMMDDTHHMMSS.shot.
    QString clockStr = extractValue(content, "clock");
    qint64 timestamp = clockStr.toLongLong();

    if (timestamp == 0) {
        QString base = filename.section('.', 0, 0);
        QDateTime dt = QDateTime::fromString(base, "yyyyMMddTHHmmss");
        if (dt.isValid()) {
            // de1app filenames are UTC. setTimeZone() relabels without converting.
            QDateTime utcDt(dt.date(), dt.time(), QTimeZone::utc());
            timestamp = utcDt.toSecsSinceEpoch();
            DIAG_DEBUG(STORAGE, "ShotFileParser") << "no clock field in" << filename << "- derived timestamp from filename:" << timestamp;
        }
    }

    if (timestamp == 0) {
        result.errorMessage = clockStr.isEmpty() ? "Missing clock timestamp" : "Invalid clock timestamp";
        return result;
    }

    result.record.summary.timestamp = timestamp;
    result.record.summary.uuid = generateUuid(timestamp, filename);

    QVector<double> elapsed = parseTclList(extractValue(content, "espresso_elapsed"));
    if (elapsed.isEmpty()) {
        result.errorMessage = "Missing espresso_elapsed data";
        return result;
    }

    // Core time-series
    QVector<double> pressure = parseTclList(extractValue(content, "espresso_pressure"));
    QVector<double> flow = parseTclList(extractValue(content, "espresso_flow"));
    QVector<double> tempBasket = parseTclList(extractValue(content, "espresso_temperature_basket"));
    QVector<double> weight = parseTclList(extractValue(content, "espresso_weight"));

    // Goal/target values
    QVector<double> pressureGoal = parseTclList(extractValue(content, "espresso_pressure_goal"));
    QVector<double> flowGoal = parseTclList(extractValue(content, "espresso_flow_goal"));
    QVector<double> tempGoal = parseTclList(extractValue(content, "espresso_temperature_goal"));

    QVector<double> tempMix = parseTclList(extractValue(content, "espresso_temperature_mix"));
    QVector<double> resistance = parseTclList(extractValue(content, "espresso_resistance"));
    QVector<double> waterDispensed = parseTclList(extractValue(content, "espresso_water_dispensed"));

    // Scale-based flow rate (g/s)
    QVector<double> flowWeight = parseTclList(extractValue(content, "espresso_flow_weight"));

    result.record.pressure = toPointVector(elapsed, pressure);
    result.record.flow = toPointVector(elapsed, flow);
    result.record.temperature = toPointVector(elapsed, tempBasket);
    result.record.weight = toPointVector(elapsed, weight);
    result.record.pressureGoal = toPointVector(elapsed, pressureGoal);
    result.record.flowGoal = toPointVector(elapsed, flowGoal);
    result.record.temperatureGoal = toPointVector(elapsed, tempGoal);
    if (!tempMix.isEmpty())
        result.record.temperatureMix = toPointVector(elapsed, tempMix);
    if (!resistance.isEmpty())
        result.record.resistance = toPointVector(elapsed, resistance);
    if (!waterDispensed.isEmpty()) {
        // de1app stores espresso_water_dispensed at 0.1× scale (tenths of ml); normalize to actual ml
        // so that all shots in the DB use the same unit regardless of import source.
        for (auto& v : waterDispensed)
            v *= 10.0;
        result.record.waterDispensed = toPointVector(elapsed, waterDispensed);
    }
    if (!flowWeight.isEmpty())
        result.record.weightFlowRate = toPointVector(elapsed, flowWeight);

    result.record.summary.duration = elapsed.isEmpty() ? 0 : elapsed.last();

    QString settingsBlock = extractBracedBlock(content, "settings");
    if (!settingsBlock.isEmpty()) {
        QVariantMap settings = parseTclDict(settingsBlock);

        result.record.summary.profileName = settings.value("profile_title", "Unknown").toString();
        result.record.summary.beanBrand = settings.value("bean_brand").toString();
        result.record.summary.beanType = settings.value("bean_type").toString();
        result.record.roastDate = settings.value("roast_date").toString();
        result.record.roastLevel = settings.value("roast_level").toString();
        QString rawGrinder = settings.value("grinder_model").toString();
        auto grinderLookup = GrinderAliases::lookup(rawGrinder);
        if (grinderLookup.found) {
            result.record.grinderBrand = grinderLookup.brand;
            result.record.grinderModel = grinderLookup.model;
            result.record.grinderBurrs = grinderLookup.stockBurrs;
        } else {
            result.record.grinderModel = rawGrinder;
        }
        result.record.grinderSetting = settings.value("grinder_setting").toString();
        result.record.drinkTds = settings.value("drink_tds").toDouble();
        result.record.drinkEy = settings.value("drink_ey").toDouble();
        result.record.summary.enjoyment = settings.value("espresso_enjoyment").toInt();
        result.record.espressoNotes = settings.value("espresso_notes").toString();
        result.record.barista = settings.value("my_name", settings.value("drinker_name")).toString();
        result.record.summary.doseWeight = settings.value("grinder_dose_weight").toDouble();
        result.record.summary.finalWeight = settings.value("drink_weight").toDouble();
        result.record.summary.beverageType = settings.value("beverage_type", "espresso").toString();
        result.record.beanNotes = settings.value("bean_notes").toString();
        result.record.profileNotes = settings.value("profile_notes").toString();
    }

    if (result.record.summary.finalWeight <= 0 && !result.record.weight.isEmpty()) {
        double maxWeight = 0;
        for (const auto& pt : result.record.weight) {
            if (pt.y() > maxWeight) maxWeight = pt.y();
        }
        result.record.summary.finalWeight = maxWeight;
    }

    result.record.profileJson = extractProfileJson(content);

    // Phase markers from timers
    QString preinfStartStr = extractValue(content, "timers(espresso_preinfusion_start)");
    QString pourStartStr = extractValue(content, "timers(espresso_pour_start)");
    QString espressoStartStr = extractValue(content, "timers(espresso_start)");

    qint64 espressoStart = espressoStartStr.toLongLong();
    qint64 preinfStart = preinfStartStr.toLongLong();
    qint64 pourStart = pourStartStr.toLongLong();

    if (espressoStart > 0) {
        if (preinfStart > 0 && preinfStart >= espressoStart) {
            HistoryPhaseMarker marker;
            marker.time = (preinfStart - espressoStart) / 1000.0;
            marker.label = "Preinfusion";
            marker.isFlowMode = true;
            result.record.phases.append(marker);
        }

        if (pourStart > 0 && pourStart > espressoStart) {
            HistoryPhaseMarker marker;
            marker.time = (pourStart - espressoStart) / 1000.0;
            marker.label = "Pour";
            marker.isFlowMode = false;
            result.record.phases.append(marker);
        }
    }

    result.success = true;
    return result;
}

ShotFileParser::ParseResult ShotFileParser::parseFile(const QString& filePath)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        ParseResult result;
        result.errorMessage = QString("Cannot open file: %1").arg(file.errorString());
        return result;
    }

    QString filename = filePath.section('/', -1).section('\\', -1);
    return parse(file.readAll(), filename);
}

ShotFileParser::ParseResult ShotFileParser::parseVisualizerShot(const QJsonObject& shotJson,
                                                                const QString& profileJson,
                                                                const QString& visualizerId,
                                                                qint64 clockEpoch)
{
    ParseResult result;
    result.record.weightSource = shotJson.value("decenza_weight_source").toString();
    result.record.portalMountingMode = shotJson.value("decenza_portal_mounting_mode").toString();
    result.record.portalSamples = PortalSamples::fromVariant(
        shotJson["decenza_portal_samples"].toArray().toVariantList());

    // The download response's `clock` is null and `start_time` is an ISO
    // string, so the authoritative start time comes from the shot-list
    // entry the caller already fetched. Fall back to parsing start_time.
    qint64 timestamp = clockEpoch;
    if (timestamp <= 0) {
        const QString startStr = shotJson.value("start_time").toString();
        if (!startStr.isEmpty()) {
            QDateTime dt = QDateTime::fromString(startStr, Qt::ISODate);
            if (dt.isValid()) timestamp = dt.toSecsSinceEpoch();
        }
    }
    if (timestamp <= 0) {
        result.errorMessage = "Missing shot start time";
        return result;
    }

    result.record.summary.timestamp = timestamp;
    // A deterministic uuid keyed on the Visualizer id makes re-runs of the
    // recovery idempotent (importShotRecord dedupes on uuid first).
    //
    // A shot pulled ON THIS DEVICE has a uuid keyed on its filename, so this
    // one can't match it; importShotRecordStatic's visualizer_id dedupe probe
    // covers that case.
    result.record.summary.uuid = generateUuid(timestamp, visualizerId);
    result.record.visualizerId = visualizerId;

    const QJsonObject data = shotJson.value("data").toObject();
    const QVector<double> elapsed = jsonArrayToDoubles(shotJson.value("timeframe").toArray());
    if (elapsed.isEmpty()) {
        result.errorMessage = "Missing timeframe data";
        return result;
    }

    // Keys mirror the DE1 .shot field names
    // (the visualizer download echoes them verbatim).
    const QVector<double> pressure     = jsonArrayToDoubles(data.value("espresso_pressure").toArray());
    // Every espresso shot has a pressure series; without one (partial upload,
    // schema change on visualizer.coffee) fail rather than import a hollow shot
    // that would still be counted as "imported".
    if (pressure.isEmpty()) {
        result.errorMessage = "Missing pressure samples";
        return result;
    }
    // A truncated upload still imports (toPointVector zips with qMin), with a
    // chopped-off trace; log so systematic upstream truncation is diagnosable.
    if (pressure.size() < elapsed.size() - 1) {
        DIAG_WARN(STORAGE, "ShotFileParser") << "parseVisualizerShot: pressure series truncated for" << visualizerId
                   << "-" << pressure.size() << "of" << elapsed.size()
                   << "samples; importing partial trace";
    }
    const QVector<double> flow         = jsonArrayToDoubles(data.value("espresso_flow").toArray());
    const QVector<double> tempBasket   = jsonArrayToDoubles(data.value("espresso_temperature_basket").toArray());
    const QVector<double> weight       = jsonArrayToDoubles(data.value("espresso_weight").toArray());
    const QVector<double> pressureGoal = jsonArrayToDoubles(data.value("espresso_pressure_goal").toArray());
    const QVector<double> flowGoal     = jsonArrayToDoubles(data.value("espresso_flow_goal").toArray());
    const QVector<double> tempGoal     = jsonArrayToDoubles(data.value("espresso_temperature_goal").toArray());
    const QVector<double> tempMix      = jsonArrayToDoubles(data.value("espresso_temperature_mix").toArray());
    const QVector<double> resistance   = jsonArrayToDoubles(data.value("espresso_resistance").toArray());
    QVector<double> waterDisp          = jsonArrayToDoubles(data.value("espresso_water_dispensed").toArray());
    const QVector<double> flowWeight   = jsonArrayToDoubles(data.value("espresso_flow_weight").toArray());

    result.record.pressure        = toPointVector(elapsed, pressure);
    result.record.flow            = toPointVector(elapsed, flow);
    result.record.temperature     = toPointVector(elapsed, tempBasket);
    result.record.weight          = toPointVector(elapsed, weight);
    result.record.pressureGoal    = toPointVector(elapsed, pressureGoal);
    result.record.flowGoal        = toPointVector(elapsed, flowGoal);
    result.record.temperatureGoal = toPointVector(elapsed, tempGoal);
    if (!tempMix.isEmpty())
        result.record.temperatureMix = toPointVector(elapsed, tempMix);
    if (!resistance.isEmpty())
        result.record.resistance = toPointVector(elapsed, resistance);
    if (!waterDisp.isEmpty()) {
        // Same 0.1x (tenths-of-ml) scale as de1app .shot files; Decenza's
        // uploader applies it on the way up (see
        // VisualizerUploader::buildHistoryShotJson). The DB unit is real ml.
        for (auto& v : waterDisp)
            v *= 10.0;
        result.record.waterDispensed = toPointVector(elapsed, waterDisp);
    }
    if (!flowWeight.isEmpty())
        result.record.weightFlowRate = toPointVector(elapsed, flowWeight);

    double duration = jsonToScalar(shotJson.value("duration"));
    if (duration <= 0) duration = elapsed.isEmpty() ? 0 : elapsed.last();
    result.record.summary.duration = duration;

    // DYE metadata (flat on the download response).
    result.record.summary.profileName = shotJson.value("profile_title").toString();
    if (result.record.summary.profileName.isEmpty())
        result.record.summary.profileName = "Unknown";
    result.record.summary.beanBrand = shotJson.value("bean_brand").toString();
    result.record.summary.beanType  = shotJson.value("bean_type").toString();
    result.record.roastDate  = shotJson.value("roast_date").toString();
    result.record.roastLevel = shotJson.value("roast_level").toString();

    const QString rawGrinder = shotJson.value("grinder_model").toString();
    auto grinderLookup = GrinderAliases::lookup(rawGrinder);
    if (grinderLookup.found) {
        result.record.grinderBrand = grinderLookup.brand;
        result.record.grinderModel = grinderLookup.model;
        result.record.grinderBurrs = grinderLookup.stockBurrs;
    } else {
        result.record.grinderModel = rawGrinder;
    }
    result.record.grinderSetting = shotJson.value("grinder_setting").toString();
    result.record.drinkTds = jsonToScalar(shotJson.value("drink_tds"));
    result.record.drinkTdsTempC = jsonToScalar(shotJson.value("decenza_drink_tds_temp_c"));
    result.record.drinkEy  = jsonToScalar(shotJson.value("drink_ey"));
    result.record.summary.enjoyment = qRound(jsonToScalar(shotJson.value("espresso_enjoyment")));
    // Visualizer returns notes as rich-text HTML since 2026-08-02.
    result.record.espressoNotes = VisualizerNotes::htmlToPlain(shotJson.value("espresso_notes").toString());
    result.record.beanNotes = VisualizerNotes::htmlToPlain(shotJson.value("bean_notes").toString());
    result.record.barista = shotJson.value("barista").toString();
    result.record.summary.doseWeight = jsonToScalar(shotJson.value("bean_weight"));
    result.record.summary.finalWeight = jsonToScalar(shotJson.value("drink_weight"));
    result.record.summary.beverageType = "espresso";

    // Structured taste axes: reverse the CVA mapping the uploader applies
    // (tasteBalance/tasteBody → acidity/bitterness/mouthfeel) so a recovered
    // shot keeps its taste dial-in. See applyTasteCvaMapping in tastecvamap.h.
    const int acidity    = qRound(jsonToScalar(shotJson.value("acidity")));
    const int bitterness = qRound(jsonToScalar(shotJson.value("bitterness")));
    const int mouthfeel  = qRound(jsonToScalar(shotJson.value("mouthfeel")));
    result.record.tasteBalance = cvaToTasteBalance(acidity, bitterness);
    result.record.tasteBody    = cvaToTasteBody(mouthfeel);

    if (result.record.summary.finalWeight <= 0 && !result.record.weight.isEmpty()) {
        double maxWeight = 0;
        for (const auto& pt : result.record.weight)
            if (pt.y() > maxWeight) maxWeight = pt.y();
        result.record.summary.finalWeight = maxWeight;
    }

    // Frame boundaries: the download has no de1app timers block, but its
    // espresso_state_change flips sign (+/-10000000) at each frame transition
    // (see VISUALIZER.md "state_change Array"). Markers are numbered 0,1,2,…
    // to match the live-shot convention (MainController / ShotDataModel):
    //   - shot_phases.label is NOT NULL, so an empty label makes the INSERT
    //     fail and the shot silently loses all frame lines. It must NOT be
    //     "Start", which ShotAnalysis::detectSkipFirstFrame skips as synthetic.
    //   - a frameNumber==0 marker MUST exist: without it detectSkipFirstFrame
    //     (sawFrameZero) spuriously badges every recovered shot "skipped
    //     first frame".
    const QVector<double> stateChange = jsonArrayToDoubles(data.value("espresso_state_change").toArray());
    if (stateChange.size() >= 2 && stateChange.size() <= elapsed.size()) {
        int frameNumber = 0;
        // Real downloads start the series at 0.0; frame 0 begins at the first
        // non-zero sample, which also seeds the reference sign so the leading
        // 0 -> ±1e7 step isn't counted as a transition.
        bool havePrev = false;
        bool prevPos = false;
        for (qsizetype i = 0; i < stateChange.size(); ++i) {
            if (stateChange[i] == 0.0)
                continue;
            const bool curPos = stateChange[i] > 0;
            if (!havePrev) {
                HistoryPhaseMarker marker;
                marker.time = elapsed[i];
                marker.frameNumber = 0;
                marker.label = QStringLiteral("Frame 1");
                result.record.phases.append(marker);
                prevPos = curPos;
                havePrev = true;
                continue;
            }
            if (prevPos != curPos) {
                HistoryPhaseMarker marker;
                marker.time = elapsed[i];
                marker.frameNumber = ++frameNumber;
                marker.label = QStringLiteral("Frame %1").arg(frameNumber + 1);
                result.record.phases.append(marker);
                prevPos = curPos;
            }
        }
    } else if (!stateChange.isEmpty()) {
        DIAG_WARN(STORAGE, "ShotFileParser") << "parseVisualizerShot: unusable espresso_state_change for" << visualizerId
                   << "(" << stateChange.size() << "samples vs" << elapsed.size()
                   << "timeframe); no frame markers";
    }

    if (!profileJson.isEmpty()) {
        QJsonDocument pdoc = QJsonDocument::fromJson(profileJson.toUtf8());
        if (!pdoc.isNull())
            result.record.profileJson = profileJson;
        else
            DIAG_WARN(STORAGE, "ShotFileParser") << "parseVisualizerShot: malformed profile JSON for"
                       << visualizerId << "- importing shot without a profile";
    }

    result.success = true;
    return result;
}

QVector<double> ShotFileParser::parseTclList(const QString& listStr)
{
    QVector<double> result;
    QString str = listStr.trimmed();

    if (str.startsWith('{') && str.endsWith('}')) {
        str = str.mid(1, str.length() - 2);
    }

    QStringList parts = str.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);

    result.reserve(parts.size());
    for (const QString& part : parts) {
        bool ok;
        double val = part.toDouble(&ok);
        if (ok) {
            result.append(val);
        }
    }

    return result;
}

QVariantMap ShotFileParser::parseTclDict(const QString& dictStr)
{
    QVariantMap result;
    QString str = dictStr.trimmed();

    if (str.startsWith('{') && str.endsWith('}')) {
        str = str.mid(1, str.length() - 2);
    }

    int pos = 0;
    while (pos < str.length()) {
        while (pos < str.length() && str[pos].isSpace()) pos++;
        if (pos >= str.length()) break;

        QString key;
        while (pos < str.length() && !str[pos].isSpace() && str[pos] != '{') {
            key += str[pos++];
        }

        while (pos < str.length() && str[pos].isSpace()) pos++;
        if (pos >= str.length()) break;

        QString value;
        if (str[pos] == '{') {
            int braceCount = 1;
            pos++;
            int valueStart = pos;
            while (pos < str.length() && braceCount > 0) {
                if (str[pos] == '{') braceCount++;
                else if (str[pos] == '}') braceCount--;
                pos++;
            }
            value = str.mid(valueStart, pos - valueStart - 1);
        } else {
            while (pos < str.length() && !str[pos].isSpace()) {
                value += str[pos++];
            }
        }

        if (!key.isEmpty()) {
            result[key] = value;
        }
    }

    return result;
}

QString ShotFileParser::extractValue(const QString& content, const QString& key)
{
    // Match patterns like: key {value} or key value
    QRegularExpression re(QString("^%1\\s+(.+)$").arg(QRegularExpression::escape(key)),
                          QRegularExpression::MultilineOption);
    QRegularExpressionMatch match = re.match(content);

    if (match.hasMatch()) {
        QString value = match.captured(1).trimmed();

        if (value.startsWith('{')) {
            int braceCount = 1;
            int pos = 1;
            while (pos < value.length() && braceCount > 0) {
                if (value[pos] == '{') braceCount++;
                else if (value[pos] == '}') braceCount--;
                pos++;
            }
            return value.left(pos);
        }

        return value.split(QRegularExpression("\\s+")).first();
    }

    return QString();
}

QString ShotFileParser::extractBracedBlock(const QString& content, const QString& key)
{
    qsizetype keyPos = content.indexOf(QRegularExpression(QString("^%1\\s+\\{").arg(QRegularExpression::escape(key)),
                                                     QRegularExpression::MultilineOption));
    if (keyPos < 0) return QString();

    qsizetype braceStart = content.indexOf('{', keyPos);
    if (braceStart < 0) return QString();

    int braceCount = 1;
    qsizetype pos = braceStart + 1;
    while (pos < content.length() && braceCount > 0) {
        if (content[pos] == '{') braceCount++;
        else if (content[pos] == '}') braceCount--;
        pos++;
    }

    return content.mid(braceStart, pos - braceStart);
}

QVector<QPointF> ShotFileParser::toPointVector(const QVector<double>& times, const QVector<double>& values)
{
    QVector<QPointF> result;
    qsizetype count = qMin(times.size(), values.size());
    result.reserve(count);

    for (qsizetype i = 0; i < count; ++i) {
        // -1 means "no goal for this mode"
        if (values[i] >= 0) {
            result.append(QPointF(times[i], values[i]));
        }
    }

    return result;
}

QString ShotFileParser::extractProfileJson(const QString& content)
{
    qsizetype profileStart = content.indexOf(QRegularExpression("^profile\\s+\\{", QRegularExpression::MultilineOption));
    if (profileStart < 0) return QString();

    qsizetype jsonStart = content.indexOf('{', profileStart);
    if (jsonStart < 0) return QString();

    int braceCount = 1;
    qsizetype pos = jsonStart + 1;
    while (pos < content.length() && braceCount > 0) {
        if (content[pos] == '{') braceCount++;
        else if (content[pos] == '}') braceCount--;
        pos++;
    }

    QString jsonStr = content.mid(jsonStart, pos - jsonStart);

    QJsonDocument doc = QJsonDocument::fromJson(jsonStr.toUtf8());
    if (doc.isNull()) return QString();

    return jsonStr;
}

QString ShotFileParser::generateUuid(qint64 timestamp, const QString& filename)
{
    // Deterministic, so a re-import is detected as a duplicate.
    QByteArray data;
    data.append(QByteArray::number(timestamp));
    data.append(filename.toUtf8());

    QByteArray hash = QCryptographicHash::hash(data, QCryptographicHash::Sha256);

    QString uuid = QString("%1-%2-%3-%4-%5")
        .arg(QString(hash.mid(0, 4).toHex()))
        .arg(QString(hash.mid(4, 2).toHex()))
        .arg(QString(hash.mid(6, 2).toHex()))
        .arg(QString(hash.mid(8, 2).toHex()))
        .arg(QString(hash.mid(10, 6).toHex()));

    return uuid;
}
