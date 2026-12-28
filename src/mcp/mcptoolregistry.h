#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QJsonObject>
#include <QJsonArray>
#include <QHash>
#include <QList>
#include <QVector>
#include <QFile>
#include <QByteArray>
#include <QDateTime>
#include <QtNumeric>
#include <algorithm>
#include <functional>

using McpToolHandler = std::function<QJsonObject(const QJsonObject& arguments)>;

// Must call respond(result) on the main thread.
using McpAsyncToolHandler = std::function<void(const QJsonObject& arguments,
                                               std::function<void(QJsonObject)> respond)>;

// Why a registry lookup failed, so a caller picks the JSON-RPC code without
// matching on the `errorOut` text. Shared by the tool and resource registries.
enum class McpRegistryFailure {
    None,
    NotFound,
    WrongDispatch,  // registered, but reached through the wrong sync/async path
    AccessDenied,
};

// One verb of a merged tool, selected by the `action` argument. Each verb keeps
// its OWN category and confirmation policy rather than inheriting the family's
// most dangerous member's.
struct McpToolAction {
    QString name;               // the `action` value, e.g. "list", "delete"
    QString category;           // "read", "control", or "settings"
    QString confirmDescription; // shown in the confirmation dialog / chat payload
    McpToolHandler handler;     // null when asyncHandler is set
    McpAsyncToolHandler asyncHandler;
    QStringList requiredArgs;
    int confirmLevel = 1;       // the confirmation setting that starts asking: 2 is All Control
    bool confirmOnMachine = false;
    std::function<bool()> offered;  // null: always
    QStringList ownArguments;       // listed only while offered

    McpToolAction needs(const QStringList& arguments) const
    {
        McpToolAction a = *this;
        a.requiredArgs = arguments;
        return a;
    }
    McpToolAction confirm(const QString& description, int level = 1) const
    {
        McpToolAction a = *this;
        a.confirmDescription = description;
        a.confirmLevel = level;
        return a;
    }
    // Asked in a dialog on the machine's own screen instead of in the chat.
    McpToolAction confirmAtMachine(const QString& description) const
    {
        McpToolAction a = confirm(description);
        a.confirmOnMachine = true;
        return a;
    }

    // For what only some machines have: left out of the listing, with the arguments nothing else
    // takes, and refused, while the connected machine lacks it.
    McpToolAction onlyWhile(std::function<bool()> isOffered, const QStringList& arguments) const
    {
        McpToolAction a = *this;
        a.offered = std::move(isOffered);
        a.ownArguments = arguments;
        return a;
    }
    bool isOffered() const { return !offered || offered(); }

    // Confirmation is the presence of the wording for it; no separate bool that
    // could raise a dialog without saying what it will do.
    bool confirms() const { return !confirmDescription.isEmpty(); }
};

// Where a tool sorts in `tools/list`. Clients truncate long tool lists, so the
// order decides what a client loses. Emitted order is (tier, name), so a
// truncating client loses the niche tail.
enum McpToolTier {
    // 0: what a dial-in conversation reaches for — machine control and state,
    //    shots, dialing, profiles, recipes, scale, settings.
    McpTierCore = 0,
    // 1: the default. Everything not deliberately placed in one of the others.
    McpTierStandard = 1,
    // 2: real but rarely first — the Home Assistant bridge, themes, backups,
    //    saved AI conversations, bean search, one-shot diagnostics.
    McpTierNiche = 2,
};

struct McpToolDefinition {
    QString name;
    QString description;
    QJsonObject inputSchema;
    McpToolHandler handler;
    McpAsyncToolHandler asyncHandler;
    QString category;           // "read", "control", or "settings" (see actions)
    bool isAsync = false;
    McpToolTier tier = McpTierStandard;
    QVector<McpToolAction> actions;  // empty for a single-verb tool
};

struct McpConfirmationRequirement {
    bool required = false;
    int level = 1;
    bool onMachine = false;
    QString actionId;     // "preset.delete", or just the tool name without an action
    QString description;
};

namespace McpRegistryHelpers {
    // snake_case → "Snake Case" for an auto-derived `title` per MCP 2025-06-18.
    inline QString deriveTitle(const QString& name) {
        QStringList parts = name.split(QLatin1Char('_'), Qt::SkipEmptyParts);
        for (QString& p : parts) {
            if (p.isEmpty()) continue;
            p[0] = p[0].toUpper();
        }
        return parts.join(QLatin1Char(' '));
    }

    // For MCP `icons[].src` (2025-11-25).
    //
    // RESOURCES ONLY, and only where the URI maps to an icon of its own. On tools
    // they were 216 KB of a ~312 KB `tools/list` (measured), 41 of 97 tools
    // shipping the SAME 2292-byte fallback.
    inline QString iconDataUri(const QString& qrcPath) {
        // QFile("").open() emits "QFSFileEngine::open: No file name specified"
        // (qtbase/src/corelib/io/qfsfileengine.cpp:204) — 15 warning lines per
        // MCP client connect.
        if (qrcPath.isEmpty()) return QString();
        QFile f(qrcPath);
        if (!f.open(QIODevice::ReadOnly)) return QString();
        const QByteArray svg = f.readAll();
        return QStringLiteral("data:image/svg+xml;base64,")
            + QString::fromLatin1(svg.toBase64());
    }

    // Map a resource URI to a qrc icon path. Empty means NO icon, never a default:
    // the 15 decenza://tools/<topic> resources would add ~46 KB of identical
    // base64 to every resources/list.
    inline QString iconQrcForResource(const QString& uri) {
        if (uri.startsWith(QStringLiteral("decenza://machine"))) return ":/icons/decent-de1.svg";
        if (uri.startsWith(QStringLiteral("decenza://shots")))   return ":/icons/Graph.svg";
        if (uri.startsWith(QStringLiteral("decenza://profiles"))) return ":/icons/coffeebeans.svg";
        if (uri.startsWith(QStringLiteral("decenza://dialing"))) return ":/icons/grind.svg";
        if (uri.startsWith(QStringLiteral("decenza://debug")))   return ":/icons/list.svg";
        return QString();
    }

    inline QJsonArray iconsArrayFromQrc(const QString& qrcPath) {
        const QString uri = iconDataUri(qrcPath);
        if (uri.isEmpty()) return {};
        QJsonObject icon;
        icon["src"] = uri;
        icon["mimeType"] = "image/svg+xml";
        icon["sizes"] = QJsonArray{ QStringLiteral("any") };  // SVG scales freely; MCP schema requires string[]
        return QJsonArray{ icon };
    }

    inline McpToolAction syncAction(const QString& name, const QString& category,
                                    McpToolHandler handler)
    {
        McpToolAction a;
        a.name = name;
        a.category = category;
        a.handler = std::move(handler);
        return a;
    }

    inline McpToolAction asyncAction(const QString& name, const QString& category,
                                     McpAsyncToolHandler handler)
    {
        McpToolAction a;
        a.name = name;
        a.category = category;
        a.asyncHandler = std::move(handler);
        return a;
    }

    // The enum is filled from the actions so the schema cannot drift from dispatch. `listed` leaves
    // out what the connected machine lacks.
    inline QJsonObject actionProperty(const QVector<McpToolAction>& actions,
                                      const QString& description, bool listed = false)
    {
        QJsonArray values;
        for (const McpToolAction& a : actions)
            if (!listed || a.isOffered()) values.append(a.name);
        return QJsonObject{{"type", "string"},
                           {"enum", values},
                           {"description", description}};
    }

    // MCP 2025-11-25.
    inline QJsonObject withJsonSchemaDialect(QJsonObject schema) {
        if (!schema.contains(QStringLiteral("$schema")))
            schema[QStringLiteral("$schema")] = QStringLiteral("https://json-schema.org/draft/2020-12/schema");
        return schema;
    }
}

class McpToolRegistry : public QObject {
    Q_OBJECT
public:
    explicit McpToolRegistry(QObject* parent = nullptr) : QObject(parent) {}

    // Tool input schemas are stored in their registered form. The 2025-11-25
    // `$schema` dialect declaration is stamped per-request in listTools() so
    // it can be gated on the negotiated protocol version.
    void registerTool(const QString& name, const QString& description,
                      const QJsonObject& inputSchema, McpToolHandler handler,
                      const QString& category, McpToolTier tier = McpTierStandard)
    {
        McpToolDefinition tool;
        tool.name = name;
        tool.description = description;
        tool.inputSchema = inputSchema;
        tool.handler = handler;
        tool.category = category;
        tool.tier = tier;
        m_tools[name] = tool;
    }

    // Dispatch is uniformly ASYNC so a family mixing sync and async verbs needs no
    // special case; a sync action's result goes to respond() inline, on the main
    // thread.
    //
    // An absent, unrecognised or unoffered action never reaches it: refusal() names the valid ones.
    void registerActionTool(const QString& name, const QString& description,
                            const QJsonObject& inputSchema,
                            const QVector<McpToolAction>& actions,
                            McpToolTier tier = McpTierStandard,
                            const QString& actionDescription = QStringLiteral("Which operation to perform"))
    {
        McpToolDefinition tool;
        tool.name = name;
        tool.description = description;
        // Injected here, never at a registration site, so the schema cannot drift
        // from what dispatch accepts.
        QJsonObject schema = inputSchema;
        QJsonObject props = schema.value("properties").toObject();
        props["action"] = McpRegistryHelpers::actionProperty(actions, actionDescription);
        if (std::any_of(actions.cbegin(), actions.cend(), [](const McpToolAction& a) { return a.confirms(); }))
            props["confirmed"] = QJsonObject{{"type", "boolean"},
                {"description", "Set to true after user confirms this action in chat"}};
        schema["properties"] = props;
        QJsonArray required = schema.value("required").toArray();
        if (!required.contains(QJsonValue(QStringLiteral("action"))))
            required.prepend(QStringLiteral("action"));
        schema["required"] = required;
        tool.inputSchema = schema;
        tool.actions = actions;
        tool.isAsync = true;
        tool.tier = tier;
        // A safe default only: readers with the call's arguments use categoryFor().
        tool.category = strictestCategory(actions);
        tool.asyncHandler = [actions](const QJsonObject& args, std::function<void(QJsonObject)> respond) {
            for (const McpToolAction& a : actions) {
                if (a.name != args["action"].toString()) continue;
                if (a.asyncHandler) a.asyncHandler(args, std::move(respond));
                else respond(a.handler(args));
                return;
            }
        };
        m_tools[name] = tool;
    }

    // A missing or unknown `action` gets the most restrictive category, so
    // omitting an argument cannot get a call gated as a read.
    QString categoryFor(const QString& name, const QJsonObject& args) const
    {
        auto it = m_tools.constFind(name);
        if (it == m_tools.constEnd()) return QString();
        const auto& tool = it.value();
        if (tool.actions.isEmpty()) return tool.category;
        const QString requested = args["action"].toString();
        for (const McpToolAction& a : tool.actions)
            if (a.name == requested) return a.category;
        return strictestCategory(tool.actions);
    }

    McpConfirmationRequirement confirmationFor(const QString& name, const QJsonObject& args) const
    {
        McpConfirmationRequirement req;
        auto it = m_tools.constFind(name);
        if (it == m_tools.constEnd() || it.value().actions.isEmpty()) return req;
        const auto& actions = it.value().actions;
        const QString requested = args["action"].toString();
        for (const McpToolAction& a : actions) {
            if (a.name != requested) continue;
            req.required = a.confirms();
            req.level = a.confirmLevel;
            req.onMachine = a.confirmOnMachine;
            req.actionId = name + QLatin1Char('.') + a.name;
            req.description = a.confirmDescription;
            return req;
        }
        return req;
    }

    // Why this call cannot run: an unknown or missing action, one the connected machine lacks, or a
    // wrong argument. Asked, with accessRefusal(), before any confirmation, so nobody approves what
    // would then be refused.
    QString refusal(const QString& name, const QJsonObject& args) const
    {
        QString error;
        if (const auto it = m_tools.constFind(name); it != m_tools.constEnd())
            checkedArguments(it.value(), args, error);
        return error;
    }

    // Empty for an unregistered tool: dispatch reports that.
    QString accessRefusal(const QString& name, const QJsonObject& args, int accessLevel) const
    {
        const int needed = categoryMinLevel(categoryFor(name, args));
        if (!m_tools.contains(name) || needed <= accessLevel) return {};
        return QStringLiteral("Access level insufficient: this needs '%1' in Settings > AI > MCP")
            .arg(levelName(needed));
    }

    // Tools above the access level are still listed so the AI knows they exist;
    // access is enforced in callTool.
    // 0 = Monitor (read only), 1 = Control (read + control), 2 = Full (all)
    //
    // protocolVersion gates spec-versioned optional fields. Strict clients reject
    // tools/list responses containing fields from a newer spec than was negotiated,
    // which surfaces as the server connecting with zero tools.
    //
    // Emission order is (tier, name), never hash order: real clients truncate this
    // list (ChatGPT exposed 87 of 97 tools), and hash order varies between runs.
    //
    // No `icons` here at any protocol version: see iconDataUri() above.
    QJsonArray listTools(int accessLevel, const QString& protocolVersion) const
    {
        const bool emitSchemaDialect = protocolVersion >= QStringLiteral("2025-11-25");

        QList<const McpToolDefinition*> ordered;
        ordered.reserve(m_tools.size());
        for (auto it = m_tools.constBegin(); it != m_tools.constEnd(); ++it)
            ordered.append(&it.value());
        std::sort(ordered.begin(), ordered.end(),
                  [](const McpToolDefinition* a, const McpToolDefinition* b) {
                      if (a->tier != b->tier) return a->tier < b->tier;
                      return a->name < b->name;
                  });

        QJsonArray result;
        for (const McpToolDefinition* toolPtr : ordered) {
            const auto& tool = *toolPtr;
            // A merged tool is "disabled" only when EVERY one of its verbs is out of
            // reach; a client at Control level can still call `bag` with action=list.
            int required = tool.actions.isEmpty() ? categoryMinLevel(tool.category)
                                                  : leastRestrictiveLevel(tool.actions);

            QJsonObject toolJson;
            toolJson["name"] = tool.name;
            // MCP 2025-06-18 `title`. Unconditional: that is the lowest revision
            // this server negotiates.
            toolJson["title"] = McpRegistryHelpers::deriveTitle(tool.name);
            if (required > accessLevel) {
                toolJson["description"] = QString("[DISABLED — requires '%1' access level in Settings > AI > MCP] ")
                    .arg(levelName(required)) + tool.description;
            } else {
                toolJson["description"] = tool.description;
            }
            const QJsonObject schema = offeredSchema(tool);
            toolJson["inputSchema"] = emitSchemaDialect
                ? McpRegistryHelpers::withJsonSchemaDialect(schema) : schema;

            result.append(toolJson);
        }
        return result;
    }

    QJsonObject callTool(const QString& name, const QJsonObject& arguments,
                         int accessLevel, QString& errorOut,
                         McpRegistryFailure* failureOut = nullptr) const
    {
        if (failureOut)
            *failureOut = McpRegistryFailure::None;
        auto it = m_tools.constFind(name);
        if (it == m_tools.constEnd()) {
            errorOut = "Unknown tool: " + name;
            if (failureOut) *failureOut = McpRegistryFailure::NotFound;
            return {};
        }
        const auto& tool = it.value();
        if (tool.isAsync || !tool.handler) {
            errorOut = "Tool is async, use callAsyncTool(): " + name;
            if (failureOut) *failureOut = McpRegistryFailure::WrongDispatch;
            return {};
        }
        if (const QString refused = accessRefusal(name, arguments, accessLevel); !refused.isEmpty()) {
            errorOut = refused;
            if (failureOut) *failureOut = McpRegistryFailure::AccessDenied;
            return {};
        }
        QString typeError;
        const QJsonObject typed = checkedArguments(tool, arguments, typeError);
        return typeError.isEmpty() ? tool.handler(typed) : QJsonObject{{"error", typeError}};
    }

    // Returns true if dispatched. Each handler must invoke respond() on the main
    // thread (unenforced).
    bool callAsyncTool(const QString& name, const QJsonObject& arguments,
                       int accessLevel, QString& errorOut,
                       std::function<void(QJsonObject)> respond,
                       McpRegistryFailure* failureOut = nullptr) const
    {
        if (failureOut)
            *failureOut = McpRegistryFailure::None;
        auto it = m_tools.constFind(name);
        if (it == m_tools.constEnd()) {
            errorOut = "Unknown tool: " + name;
            if (failureOut) *failureOut = McpRegistryFailure::NotFound;
            return false;
        }
        const auto& tool = it.value();
        if (!tool.isAsync || !tool.asyncHandler) {
            errorOut = "Tool is not async: " + name;
            if (failureOut) *failureOut = McpRegistryFailure::WrongDispatch;
            return false;
        }
        if (const QString refused = accessRefusal(name, arguments, accessLevel); !refused.isEmpty()) {
            errorOut = refused;
            if (failureOut) *failureOut = McpRegistryFailure::AccessDenied;
            return false;
        }
        QString typeError;
        const QJsonObject typed = checkedArguments(tool, arguments, typeError);
        if (typeError.isEmpty())
            tool.asyncHandler(typed, std::move(respond));
        else
            respond(QJsonObject{{"error", typeError}});
        return true;
    }

    bool isAsyncTool(const QString& name) const
    {
        auto it = m_tools.constFind(name);
        return (it != m_tools.constEnd()) && it.value().isAsync;
    }

private:
    static QJsonObject offeredSchema(const McpToolDefinition& tool)
    {
        QJsonObject schema = tool.inputSchema;
        if (std::all_of(tool.actions.cbegin(), tool.actions.cend(),
                        [](const McpToolAction& a) { return a.isOffered(); }))
            return schema;
        QJsonObject props = schema["properties"].toObject();
        for (const McpToolAction& a : tool.actions)
            if (!a.isOffered())
                for (const QString& argument : a.ownArguments) props.remove(argument);
        props["action"] = McpRegistryHelpers::actionProperty(tool.actions,
                                                             props["action"].toObject()["description"].toString(),
                                                             true);
        schema["properties"] = props;
        return schema;
    }

    // An argument the tool does not declare is refused: ignored, a misspelt or retired one would
    // read as a change that was made. The same goes for a name inside an object argument.
    static QString undeclaredArguments(const QString& owner, const QJsonObject& args, const QJsonObject& schema)
    {
        const QJsonObject properties = schema["properties"].toObject();
        if (properties.isEmpty() || schema["additionalProperties"].toBool())
            return {};
        QStringList unknown;
        for (const QString& key : args.keys()) {
            if (!properties.contains(key))
                unknown << QLatin1Char('\'') + key + QLatin1Char('\'');
            else if (const QString inner = undeclaredArguments(key, args[key].toObject(), properties[key].toObject());
                     !inner.isEmpty())
                return inner;
        }
        return unknown.isEmpty() ? QString() : QStringLiteral("%1 does not take %2; nothing was changed. It takes: %3")
            .arg(owner, unknown.join(QStringLiteral(", ")), properties.keys().join(QStringLiteral(", ")));
    }

    static QJsonObject checkedArguments(const McpToolDefinition& tool, const QJsonObject& args, QString& error)
    {
        error = undeclaredArguments(tool.name, args, tool.inputSchema);
        if (!error.isEmpty())
            return {};
        if (tool.actions.isEmpty())
            return typedArguments(args, tool.inputSchema, error);
        const QString requested = args["action"].toString();
        QStringList valid;
        for (const McpToolAction& a : tool.actions) {
            if (a.isOffered()) valid << a.name;
            if (a.name != requested) continue;
            if (!a.isOffered()) {
                error = QStringLiteral("%1 action=%2 needs a machine that has it, and the connected machine "
                                       "does not; nothing was changed.").arg(tool.name, a.name);
                return {};
            }
            for (const QString& key : a.requiredArgs)
                if (args[key].isUndefined() || args[key].isNull() || args[key] == QJsonValue(QString())) {
                    error = QStringLiteral("%1 action=%2 requires '%3'; nothing was changed.")
                                .arg(tool.name, a.name, key);
                    return {};
                }
            return typedArguments(args, tool.inputSchema, error);
        }
        error = QStringLiteral("%1 has no action \"%2\"; nothing was changed. Valid actions: %3")
                    .arg(tool.name, requested, valid.join(QStringLiteral(", ")));
        return {};
    }

    // The arguments as the types the schema declares. Clients send 18 as "18" and a grind of
    // 8.25 unquoted. A value of another type is refused: toDouble(), toString() and toObject()
    // read it as 0, "" or {}, which most fields take as "clear". So is a number outside the
    // range the schema declares, or a word outside its list.
    static QJsonObject typedArguments(const QJsonObject& args, const QJsonObject& schema, QString& error)
    {
        const QJsonObject properties = schema["properties"].toObject();
        QJsonObject typed = args;
        for (auto it = args.begin(); it != args.end(); ++it) {
            const QJsonObject property = properties[it.key()].toObject();
            const QString type = property["type"].toString();
            QJsonValue value = it.value();
            bool ok = true;
            if (type == "integer") {
                if (value.isString()) value = value.toString().toLongLong(&ok);
                ok = ok && value.isDouble() && value.toDouble() == double(value.toInteger());
            } else if (type == "number") {
                if (value.isString()) value = value.toString().toDouble(&ok);
                ok = ok && value.isDouble();
            } else if (type == "boolean") {
                const QString text = value.toString().toLower();
                if (text == "true" || text == "false") value = text == "true";
                ok = value.isBool();
            } else if (type == "string") {
                if (value.isDouble()) value = value.toVariant().toString();
                ok = value.isString();
            } else if (type == "array") {
                ok = value.isArray();
            } else if (type == "object") {
                ok = value.isObject();
                value = typedArguments(value.toObject(), property, error);
            }
            const QJsonValue minimum = property["minimum"], maximum = property["maximum"];
            if (minimum.isDouble() && !(value.toDouble() >= minimum.toDouble()
                                        && value.toDouble() <= maximum.toDouble(qInf())))
                error = QStringLiteral("'%1' must be %2; nothing was changed.").arg(it.key(), maximum.isDouble()
                    ? QStringLiteral("from %1 to %2").arg(minimum.toDouble()).arg(maximum.toDouble())
                    : QStringLiteral("at least %1").arg(minimum.toDouble()));
            if (const QStringList words = property["enum"].toVariant().toStringList(); ok && !words.isEmpty()) {
                const qsizetype word = words.indexOf(value.toString(), 0, Qt::CaseInsensitive);
                if (word < 0)
                    error = QStringLiteral("'%1' must be one of: %2; not \"%3\", so nothing was changed.")
                                .arg(it.key(), words.join(QStringLiteral(", ")), value.toString());
                else
                    value = words.at(word);
            }
            if (!ok)
                error = QStringLiteral("'%1' must be of type %2; nothing was changed.").arg(it.key(), type);
            typed[it.key()] = value;
        }
        return typed;
    }

    static int categoryMinLevel(const QString& category)
    {
        if (category == "read") return 0;
        if (category == "control") return 1;
        if (category == "settings") return 2;
        return 3; // unknown category — deny
    }

    static QString levelName(int level)
    {
        return QStringList{"Monitor", "Control", "Full"}.at(qBound(0, level, 2));
    }

    // The strictest verb of a merged tool. This is what an unresolvable `action`
    // gets gated as, and what legacy single-category readers see.
    static QString strictestCategory(const QVector<McpToolAction>& actions)
    {
        // No actions is a registration bug; return an unrecognised category so the
        // gate denies it, as leastRestrictiveLevel() does for the listing.
        if (actions.isEmpty()) return QString();
        QString strictest = QStringLiteral("read");
        for (const McpToolAction& a : actions)
            if (categoryMinLevel(a.category) > categoryMinLevel(strictest))
                strictest = a.category;
        return strictest;
    }

    // The access level at which a merged tool becomes useful at all — used only to
    // decide whether to stamp the "[DISABLED — …]" prefix on its listing.
    static int leastRestrictiveLevel(const QVector<McpToolAction>& actions)
    {
        int lowest = 3;
        for (const McpToolAction& a : actions)
            lowest = qMin(lowest, categoryMinLevel(a.category));
        return lowest;
    }

    QHash<QString, McpToolDefinition> m_tools;
};

// For a brew or profile change made while ProfileManager::isShotLatched().
inline QString mcpShotInProgressNote()
{
    return QStringLiteral("A shot is in progress and keeps its target; the change applies to the next shot.");
}

// ISO 8601 with the local offset; empty for no time.
inline QString mcpLocalTime(const QDateTime& time)
{
    const QDateTime local = time.toLocalTime();
    return time.isValid() ? local.toOffsetFromUtc(local.offsetFromUtc()).toString(Qt::ISODate) : QString();
}
