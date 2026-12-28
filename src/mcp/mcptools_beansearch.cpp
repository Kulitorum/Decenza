// MCP tool for looking beans up: thin calls to the searches the app's bean pickers use.

#include "mcpservices.h"
#include "mcptoolregistry.h"
#include "rep_beansearchservice_source.h"
#include "rep_beanuiservice_source.h"

#include <QJsonArray>
#include <QJsonDocument>

namespace {

// The raw per-shot list is dropped: the LLM wants the aggregate, not 50 rows
// with epoch timestamps.
QJsonObject communitySummaryToJson(const QVariantMap& s)
{
    auto med = [](const QVariantMap& p, const char* k) {
        return p.value(QString::fromLatin1(k)).toMap().value(QStringLiteral("median")).toDouble();
    };
    QJsonArray profs;
    const QVariantList ps = s.value(QStringLiteral("profiles")).toList();
    for (int i = 0; i < ps.size() && i < 3; ++i) {
        const QVariantMap p = ps[i].toMap();
        QJsonObject po{
            {"title", p.value(QStringLiteral("title")).toString()},
            {"shots", p.value(QStringLiteral("shotCount")).toInt()},
            {"users", p.value(QStringLiteral("userCount")).toInt()},
            {"ratingMean0to100", p.value(QStringLiteral("ratingMean")).toDouble()},
            {"doseG", med(p, "dose")},
            {"yieldG", med(p, "yield")},
            {"ratio", med(p, "ratio")},
            {"timeSec", med(p, "timeSec")}
        };
        if (p.value(QStringLiteral("grinderMatched")).toBool()
            && !p.value(QStringLiteral("grindRepresentative")).toString().isEmpty()) {
            po.insert("grind", p.value(QStringLiteral("grindRepresentative")).toString());
            po.insert("grinder", p.value(QStringLiteral("grinderDisplayName")).toString());
        }
        profs.append(po);
    }
    return QJsonObject{
        {"shotCount", s.value(QStringLiteral("shotCount")).toInt()},
        {"userCount", s.value(QStringLiteral("userCount")).toInt()},
        {"ratedShotCount", s.value(QStringLiteral("ratedShotCount")).toInt()},
        {"hasSuggestion", s.value(QStringLiteral("hasSuggestion")).toBool()},
        {"allTime", s.value(QStringLiteral("isAllTime")).toBool()},
        {"topProfiles", profs},
        {"hint", s.value(QStringLiteral("hasSuggestion")).toBool()
            ? "Medians across the community's shots for this bean. Temperature isn't a shot field."
            : "Too few community shots to rank a profile for this bean yet."}
    };
}

void searchBeans(BeanSearchStateSource* search, const QString& query, const McpRespond& respond)
{
    constexpr qsizetype kMaxResults = 15;
    auto id = std::make_shared<QString>();
    // The first answer has every row; later ones only reorder them as product pages are checked.
    mcpCallService(search, &BeanSearchStateSource::resultsReady,
        [=](const QString& requestId) { *id = requestId; search->search(requestId, {}, query, {}); },
        [=](const QVariantList& rows, bool, bool complete, const QString& error) {
            if (!complete)
                search->cancelSearch(*id);
            if (rows.isEmpty() && !error.isEmpty()) {
                respond(QJsonObject{{"error", QString("The bean search failed: %1").arg(error)}});
                return;
            }
            QJsonArray results;
            for (const QVariant& value : rows.first(qMin(rows.size(), kMaxResults))) {
                const QVariantMap row = value.toMap();
                QJsonObject result{{"roasterName", row.value("roasterName").toString()},
                                   {"coffeeName", row.value("coffeeName").toString()},
                                   {"source", row.value("sources").toString()}};
                if (const qint64 bagId = row.value("bagId").toLongLong(); bagId > 0)
                    result["bagId"] = bagId;
                if (!row.value("beanBaseId").toString().isEmpty())
                    result["beanBase"] = QJsonDocument::fromJson(row.value("beanBaseData").toString().toUtf8()).object();
                results.append(result);
            }
            QJsonObject reply{{"count", rows.size()}, {"results", results},
                {"hint", rows.isEmpty()
                    ? "No matches — the bean may not be in the community database yet."
                    : "A row with a bagId is a bag the user has. To link a bag, pass a row's beanBase as the bag "
                      "tool's beanBase (action=create or update), then point shots at that bag with shots_update's bagId."}};
            if (!error.isEmpty())
                reply["warning"] = QString("Part of the search failed: %1").arg(error);
            respond(reply);
        });
}

void searchCommunity(BeanUiStateSource* beanUi, const QJsonObject& args, const McpRespond& respond)
{
    mcpCallService(beanUi, &BeanUiStateSource::result,
        [=](const QString& requestId) {
            beanUi->invoke(requestId, "communitySearch", {{"roaster", args["roaster"].toString().trimmed()},
                {"coffee", args["coffee"].toString().trimmed()}, {"canonicalId", args["canonicalId"].toString().trimmed()}});
        },
        [=](const QString&, const QVariantMap& summary, const QString& reason) {
            static const QHash<QString, QString> kWhy{
                {"invalidRequest", "community action needs roaster and coffee"},
                {"superseded", "Community search superseded by a concurrent search — retry"},
                {"unsupported", "Community endpoint not available on this server"}};
            respond(reason.isEmpty() ? communitySummaryToJson(summary)
                : QJsonObject{{"error", kWhy.value(reason, "Could not reach community data")}, {"status", reason}});
        });
}

} // namespace

void registerBeanSearchTool(McpToolRegistry* registry, const McpServices& services)
{
    registry->registerAsyncTool(
        "bean_search",
        "Coffee lookup. action=search (default): beans by roaster and/or name, as the app's bean picker "
        "finds them: the user's bags (with a bagId), Visualizer's community database, then past shots. "
        "beanBase is the database entry; pass it as "
        "the bag tool's beanBase arg to link a bag (shots take it by bagId). action=community: summarise community shots "
        "for a bean (needs roaster+coffee, optional canonicalId); returns top profiles ranked by "
        "rating with dose/yield/ratio/time medians.",
        QJsonObject{
            {"type", "object"},
            {"properties", QJsonObject{
                {"action", QJsonObject{{"type", "string"},
                    {"enum", QJsonArray{"search", "community"}},
                    {"description", "search (default): canonical beans. community: community-shot summary for a bean"}}},
                {"query", QJsonObject{{"type", "string"},
                    {"description", "search action: roaster and/or bean name; partial words OK"}}},
                {"roaster", QJsonObject{{"type", "string"},
                    {"description", "community action: roaster (bean_brand)"}}},
                {"coffee", QJsonObject{{"type", "string"},
                    {"description", "community action: bean/coffee name (bean_type)"}}},
                {"canonicalId", QJsonObject{{"type", "string"},
                    {"description", "community action: canonical bag UUID (optional; narrows the match)"}}}
            }}
            // No top-level required: `search` needs query, `community` needs roaster+coffee.
        },
        [services](const QJsonObject& args, McpRespond respond) {
            if (args["action"].toString() == "community")
                searchCommunity(services.beanUi, args, respond);
            else if (args["query"].toString().trimmed().size() < 2)
                respond(QJsonObject{{"error", "query must be at least 2 characters"}});
            else
                searchBeans(services.beanSearch, args["query"].toString(), respond);
        },
        "read", McpTierNiche);
}
