// MCP tool for shots: the history screen's search, edits, uploads and comparison.

#include "mcpdrinkblocks.h"
#include "mcplogfilter.h"
#include "mcplogging.h"
#include "mcptoolregistry.h"
#include "mcptools.h"
#include "mcptools_shots_helpers.h"
#include "../ai/shotsummarizer.h"
#include "../history/bagid.h"
#include "../history/shotcomparison.h"
#include "../history/shothistorystorage.h"
#include "../history/shotprojection.h"
#include "../network/shotpayloadhelpers.h"
#include "rep_historyservice_source.h"
#include "rep_settingspreferencesservice_source.h"
#include "rep_shotreviewactions_source.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace {

// An argument, and its name in the history service.
struct Name {
    const char* argument;
    const char* key;
    QJsonObject schema;
};

const QVector<Name>& filters()
{
    const QJsonObject number{{"type", "number"}}, flag{{"type", "boolean"}};
    static const QVector<Name> all{
        {"search", "searchText", {{"type", "string"}, {"description", "list: words in the notes, bean, profile, grinder or recipe name"}}},
        {"profileName", "profileName", {{"type", "string"}, {"description", "list: the exact profile title"}}},
        {"beanBrand", "beanBrand", {{"type", "string"}, {"description", "list: the roaster, exactly"}}},
        {"beanType", "beanType", {{"type", "string"}, {"description", "list: the coffee, exactly"}}},
        {"bagSearch", "bagTerm", {{"type", "string"}, {"description", "list: words of a bag's coffee, roaster or roast date (2026-07)"}}},
        {"roastLevel", "roastLevel", {{"type", "string"}}},
        {"grinderBrand", "grinderBrand", {{"type", "string"}}},
        {"grinderModel", "grinderModel", {{"type", "string"}}},
        {"recipeId", "recipeId", {{"type", "integer"}}},
        {"recipeName", "recipeName", {{"type", "string"}, {"description", "list: part of the recipe's name"}}},
        {"minEnjoyment", "minEnjoyment", {{"type", "integer"}, {"description", "list: 1 = only rated shots"}}},
        {"maxEnjoyment", "maxEnjoyment", {{"type", "integer"}}},
        {"minDoseG", "minDose", number}, {"maxDoseG", "maxDose", number},
        {"minYieldG", "minYield", number}, {"maxYieldG", "maxYield", number},
        {"minDurationSec", "minDuration", number}, {"maxDurationSec", "maxDuration", number},
        {"minTdsPct", "minTds", {{"type", "number"}, {"description", "list: 0.1 = only shots with a refractometer reading"}}},
        {"maxTdsPct", "maxTds", number},
        {"minEyPct", "minEy", number}, {"maxEyPct", "maxEy", number},
        {"onlyWithNotes", "onlyWithNotes", flag},
        {"onlyOnVisualizer", "onlyWithVisualizer", flag},
        {"onlyChanneling", "filterChanneling", flag},
        {"onlyGrindIssue", "filterGrindIssue", flag},
        {"onlySkippedFirstStep", "filterSkipFirstFrame", flag},
        {"onlyPourTruncated", "filterPourTruncated", flag},
    };
    return all;
}

const QVector<Name>& edits()
{
    static const QVector<Name> all{
        {"enjoyment0to100", "enjoyment", {{"type", "integer"}, {"minimum", 0}, {"maximum", 100}, {"description", "update: the rating; 0 = unrated"}}},
        {"notes", "espressoNotes", {{"type", "string"}, {"description", "update: tasting notes"}}},
        {"tasteBalance", "tasteBalance", {{"type", "string"},
            {"enum", QJsonArray::fromStringList(QStringList{QString()} + ShotHistoryStorage::tasteBalanceValues())},
            {"description", "update: empty clears it"}}},
        {"tasteBody", "tasteBody", {{"type", "string"},
            {"enum", QJsonArray::fromStringList(QStringList{QString()} + ShotHistoryStorage::tasteBodyValues())},
            {"description", "update: empty clears it"}}},
        {"doseG", "doseWeight", {{"type", "number"}, {"minimum", 0}, {"description", "update"}}},
        {"yieldG", "finalWeight", {{"type", "number"}, {"minimum", 0}, {"description", "update"}}},
        {"rpm", "rpm", {{"type", "integer"}, {"minimum", 0}, {"description", "update: the grinder's motor speed"}}},
        {"barista", "barista", {{"type", "string"}, {"description", "update"}}},
        {"beverageType", "beverageType", {{"type", "string"}, {"description", "update: e.g. espresso; Visualizer does not get it"}}},
        {"drinkTdsPct", "drinkTds", {{"type", "number"}, {"minimum", 0}, {"description", "update"}}},
        {"drinkEyPct", "drinkEy", {{"type", "number"}, {"minimum", 0}, {"description", "update"}}},
    };
    return all;
}

const QVector<Name>& filtersAndEdits()
{
    static const QVector<Name> all{
        {"grinderSetting", "grinderSetting", {{"type", "string"}, {"description", "list: exactly this grind. update: the grind the shot used"}}},
        {"equipmentId", "equipmentId", {{"type", "integer"}, {"description", "list: this package's shots. update: the package it used; 0 clears"}}},
        {"bagId", "bagId", {{"type", "integer"}, {"description", "list: this bag's shots. update: the bag it used, with its bean; 0 clears"}}},
    };
    return all;
}

QVariantMap valuesFor(const QVector<Name>& names, const QJsonObject& args)
{
    QVariantMap values;
    for (const Name& name : names)
        if (const QLatin1String argument(name.argument); args.contains(argument))
            values.insert(QLatin1String(name.key), args[argument].toVariant());
    return values;
}

// The first of these names that was sent. Ignored, it would read as a filter or a change that was made.
QString firstSent(const QVector<Name>& names, const QJsonObject& args)
{
    for (const Name& name : names)
        if (args.contains(QLatin1String(name.argument)))
            return QLatin1String(name.argument);
    return {};
}

QString failureText(const QString& reason)
{
    static const QHash<QString, QString> kTexts{
        {"unavailable", "The shot history is not ready"},
        {"notFound", "There is no such shot"},
        {"invalidFields", "One of those values was not accepted"},
        {"writeFailed", "Not saved: there is no such shot, or the history could not be written"},
        {"tooLarge", "That is too much for one reply; ask for fewer shots"}};
    return kTexts.value(reason, reason);
}

void historyRequest(HistoryStateSource* history, const std::function<void(const QString&)>& send,
                    const McpRespond& respond, const std::function<void(const QVariantMap&)>& done)
{
    mcpCallService(history, &HistoryStateSource::operationCompleted, send,
        [=](const QString&, bool success, const QVariantMap& result, const QString& reason) {
            if (success) done(result);
            else respond({{"error", failureText(reason)}});
        });
}

void withShot(HistoryStateSource* history, qint64 shotId, const McpRespond& respond,
              const std::function<void(const QVariantMap&)>& done)
{
    historyRequest(history, [=](const QString& id) { history->requestShot(id, shotId); }, respond,
                   [=](const QVariantMap& result) { done(result.value("shot").toMap()); });
}

QJsonObject shotDetail(const QVariantMap& shot, bool full)
{
    QJsonObject o = QJsonObject::fromVariantMap(shot);
    if (!full)
        McpShotsHelpers::stripTimeSeriesFields(o);
    McpShotsHelpers::reshapeDetectorEnvelopes(o);
    o["drinkTdsTempC"] = McpShotsHelpers::measured(o["drinkTdsTempC"].toDouble());
    // What a list row has, get has under the same names.
    for (const char* key : {"timestampIso", "dateTime", "doseWeightG", "finalWeightG", "espressoNotes", "targetWeightG"})
        o.remove(QLatin1String(key));
    const QJsonObject row = McpShotsHelpers::shotRow(shot);
    for (auto it = row.begin(); it != row.end(); ++it)
        o[it.key()] = it.value();
    McpDrinkBlocks::addTo(o, o.take("steamJson").toString(), o.take("hotWaterJson").toString());
    // An AI cannot reliably read JSON inside a JSON string.
    if (const QString blob = o.take("beanBaseJson").toString(); !blob.isEmpty()) {
        const QJsonObject beanBase = QJsonDocument::fromJson(blob.toUtf8()).object();
        if (beanBase.isEmpty())
            MCP_WARN_TAGGED("shot", QStringLiteral("corrupt beanBaseJson on shot %1").arg(shot.value("id").toLongLong()));
        else
            o["beanBase"] = beanBase;
    }
    // The advisor reads the same block, described once by the shared prompt.
    if (const QJsonValue portal = o.take("portalAnalysis"); portal.isObject())
        o["portal"] = ShotSummarizer::buildPortalBlock(portal.toObject().toVariantMap());
    return o;
}

void answerShot(HistoryStateSource* history, const QJsonObject& args, const McpRespond& respond)
{
    withShot(history, args["shotId"].toInteger(), respond, [=](const QVariantMap& shot) {
        respond(shotDetail(shot, args["detail"].toString() == "full"));
    });
}

void listShots(HistoryStateSource* history, const QJsonObject& args, const McpRespond& respond)
{
    if (const QString edit = firstSent(edits(), args); !edit.isEmpty()) {
        respond({{"error", QStringLiteral("%1 does not filter a list; update sets it. search finds words, and the "
                                          "min and max arguments find ranges").arg(edit)}});
        return;
    }
    QVariantMap filter = valuesFor(filters() + filtersAndEdits(), args);
    for (const auto& [argument, key] : {std::pair{"after", "dateFrom"}, std::pair{"before", "dateTo"}}) {
        if (!args.contains(QLatin1String(argument)))
            continue;
        const QDateTime time = QDateTime::fromString(args[QLatin1String(argument)].toString(), Qt::ISODate);
        if (!time.isValid()) {
            respond({{"error", QStringLiteral("%1 is not an ISO time, such as 2026-03-15T00:00:00").arg(QLatin1String(argument))}});
            return;
        }
        filter.insert(QLatin1String(key), time.toSecsSinceEpoch());
    }
    if (args.contains("sortBy"))
        filter.insert("sortField", args["sortBy"].toString());
    if (args["oldestOrLowestFirst"].toBool())
        filter.insert("sortDirection", "ASC");
    const int offset = qMax(0, args["offset"].toInt()), limit = qBound(1, args["limit"].toInt(20), 100);
    mcpCallService(history, &HistoryStateSource::pageReady,
        [=](const QString& id) { history->requestPage(id, filter, offset, limit); },
        [=](int, const QVariantList& rows, int total, const QString& reason) {
            if (!reason.isEmpty()) {
                respond({{"error", failureText(reason)}});
                return;
            }
            QJsonArray shots;
            for (const QVariant& row : rows)
                shots.append(McpShotsHelpers::shotRow(row.toMap()));
            const qsizetype next = offset + rows.size();
            respond({{"currentDateTime", mcpLocalTime(QDateTime::currentDateTime())}, {"shots", shots},
                     {"count", rows.size()}, {"total", total}, {"offset", offset},
                     {"nextOffset", next < total ? QJsonValue(next) : QJsonValue()}});
        });
}

// Loads one shot after another, then compares each with the oldest.
void compareShots(HistoryStateSource* history, QJsonArray ids, const std::shared_ptr<QVariantList>& shots,
                  bool full, const McpRespond& respond)
{
    if (!ids.isEmpty()) {
        const qint64 shotId = ids.takeAt(0).toInteger();
        withShot(history, shotId, [=](const QJsonObject&) {
            respond({{"error", QStringLiteral("Shot id %1 could not be read").arg(shotId)}});
        }, [=](const QVariantMap& shot) {
            shots->append(shot);
            compareShots(history, ids, shots, full, respond);
        });
        return;
    }
    QList<ShotProjection> projections;
    QJsonArray rows;
    QSet<QString> profiles;
    for (const QVariant& shot : std::as_const(*shots)) {
        projections.append(ShotProjection::fromVariantMap(shot.toMap()));
        rows.append(shotDetail(shot.toMap(), full));
        profiles.insert(projections.last().profileName + projections.last().profileNotes);
    }
    std::stable_sort(projections.begin(), projections.end(),
                     [](const ShotProjection& a, const ShotProjection& b) { return a.timestamp < b.timestamp; });
    QJsonObject reply{{"comparison", ShotComparison::compare(projections, 0)}, {"count", rows.size()}};
    if (profiles.size() == 1) {
        QJsonObject shared;
        for (const char* key : {"profileName", "profileKbId", "profileNotes"})
            shared[QLatin1String(key)] = rows.first()[QLatin1String(key)];
        for (QJsonValueRef row : rows) {
            QJsonObject shot = row.toObject();
            shot.remove("profileNotes");
            shot.remove("profileKbId");
            row = shot;
        }
        reply["sharedProfile"] = shared;
    }
    reply["shots"] = rows;
    respond(reply);
}

void uploadShot(const McpServices& services, qint64 shotId, const McpRespond& respond)
{
    ShotReviewActionStateSource* review = services.shotReview;
    QJsonArray destinations;
    if (review->visualizerActive()) destinations.append("visualizer");
    if (review->decentActive()) destinations.append("decent");
    if (destinations.isEmpty()) {
        respond({{"error", "No upload destination is switched on and connected"}});
        return;
    }
    withShot(services.history, shotId, respond, [=](const QVariantMap& shot) {
        const double minDurationSec = services.preferences->preferences().value("upload.minDuration").toDouble();
        // One already uploaded is updated, whatever it is.
        if (!shot.value("hasVisualizerUpload").toBool()) {
            const UploadIneligible why = uploadIneligibility(ShotProjection::fromVariantMap(shot), minDurationSec);
            if (why != UploadIneligible::None) {
                respond({{"error", why == UploadIneligible::Maintenance
                    ? QStringLiteral("Not uploaded: it is a cleaning or descaling run")
                    : QStringLiteral("Not uploaded: it is shorter than uploadMinDurationSec (%1 s)").arg(minDurationSec)}});
                return;
            }
        }
        mcpCallService(review, &ShotReviewActionStateSource::actionCompleted,
            [=](const QString& id) { review->execute(id, "upload", {{"shotId", shotId}}); },
            [=](const QString&, bool success, const QVariantMap&, const QString& reason) {
                if (success)
                    respond({{"success", true}, {"destinations", destinations},
                             {"message", "Upload started; get shows visualizerId once it is there"}});
                else
                    respond({{"error", reason}});
            });
    });
}

McpToolAction shotAction(const QString& name, const QString& category, const QString& argument,
                         const std::function<void(const QJsonObject&, const McpRespond&)>& run)
{
    return McpRegistryHelpers::asyncAction(name, category, run).needs({argument});
}

} // namespace

void registerShotTools(McpToolRegistry* registry, const McpServices& services)
{
    HistoryStateSource* history = services.history;
    QJsonObject properties = McpLogFilter::pageProperties();
    for (const Name& name : filters() + edits() + filtersAndEdits())
        properties.insert(QLatin1String(name.argument), name.schema);
    const QJsonObject own{
        {"shotId", QJsonObject{{"type", "integer"}, {"description", "Shot id from list"}}},
        {"shotIds", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "integer"}}},
            {"description", "compare: 2 to 10 shot ids"}}},
        {"detail", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"summary", "full"}},
            {"description", "get, compare: full adds every curve, the debug log and the profile, about 85K characters a shot"}}},
        {"after", QJsonObject{{"type", "string"}, {"description", "list: from this ISO time, e.g. 2026-03-15T00:00:00"}}},
        {"before", QJsonObject{{"type", "string"}, {"description", "list: up to this ISO time"}}},
        {"sortBy", QJsonObject{{"type", "string"},
            {"enum", QJsonArray{"timestamp", "profile_name", "bean_brand", "bean_type", "enjoyment", "ratio",
                                "duration_seconds", "dose_weight", "final_weight"}},
            {"description", "list: default timestamp, newest first"}}},
        {"oldestOrLowestFirst", QJsonObject{{"type", "boolean"}, {"description", "list: reverses the order"}}}};
    for (auto it = own.begin(); it != own.end(); ++it)
        properties.insert(it.key(), it.value());

    const QVector<McpToolAction> shotActions{
        McpRegistryHelpers::asyncAction("list", "read", [history](const QJsonObject& args, McpRespond respond) {
            listShots(history, args, respond);
        }),
        shotAction("get", "read", "shotId", [history](const QJsonObject& args, const McpRespond& respond) {
            answerShot(history, args, respond);
        }),
        shotAction("compare", "read", "shotIds", [history](const QJsonObject& args, const McpRespond& respond) {
            const QJsonArray ids = args["shotIds"].toArray();
            if (ids.size() < 2 || ids.size() > 10) {
                respond({{"error", "Compare 2 to 10 shots"}});
                return;
            }
            compareShots(history, ids, std::make_shared<QVariantList>(), args["detail"].toString() == "full", respond);
        }),
        shotAction("debug_log", "read", "shotId", [history](const QJsonObject& args, const McpRespond& respond) {
            withShot(history, args["shotId"].toInteger(), respond, [=](const QVariantMap& shot) {
                const QString log = shot.value("debugLog").toString();
                if (log.isEmpty())
                    respond({{"error", "That shot has no debug log"}});
                else
                    respond(McpLogFilter::pageJson(log.split('\n'), 0, args));
            });
        }),
        shotAction("update", "control", "shotId", [history](const QJsonObject& args, const McpRespond& respond) {
            if (const QString filter = firstSent(filters(), args); !filter.isEmpty()) {
                respond({{"error", QStringLiteral("Nothing was changed: %1 only filters a list. A shot's bean is "
                                                  "set by bagId and its grinder by equipmentId").arg(filter)}});
                return;
            }
            QVariantMap values = valuesFor(edits() + filtersAndEdits(), args);
            if (values.isEmpty()) {
                respond({{"error", "There is nothing to change; send at least one field"}});
                return;
            }
            if (values.contains("bagId") && !bagIdIsSet(values.value("bagId").toLongLong()))
                values["bagId"] = -1;
            historyRequest(history, [=](const QString& id) {
                history->updateMetadata(id, args["shotId"].toInteger(), values);
            }, respond, [=](const QVariantMap&) { answerShot(history, args, respond); });
        }),
        shotAction("delete", "settings", "shotId", [history](const QJsonObject& args, const McpRespond& respond) {
            historyRequest(history, [=](const QString& id) { history->deleteShot(id, args["shotId"].toInteger()); },
                           respond, [=](const QVariantMap&) { respond({{"success", true}}); });
        }).confirm(QStringLiteral("Delete a shot permanently")),
        shotAction("upload", "control", "shotId", [services](const QJsonObject& args, const McpRespond& respond) {
            uploadShot(services, args["shotId"].toInteger(), respond);
        }),
    };

    registry->registerActionTool(
        "shot",
        "Shots in the history. list searches them as the history screen does. get returns one with its phase "
        "summaries, detector results and ratings. compare sets 2 to 10 against the oldest: what changed and how the "
        "result moved. debug_log reads what the app logged during a shot. update changes what the shot page can. "
        "upload sends a shot to Visualizer and the Decent account, or updates it there. Tell the user a shot's date "
        "and time, never its id.",
        QJsonObject{{"type", "object"}, {"properties", properties}},
        shotActions,
        McpTierCore);
}
