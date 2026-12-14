#pragma once

#include "mcptoolregistry.h"

#include <QObject>
#include <QString>
#include <QJsonObject>
#include <QJsonArray>
#include <QHash>
#include <QList>
#include <algorithm>
#include <functional>

using McpResourceReader = std::function<QJsonObject()>;
using McpAsyncResourceReader = std::function<void(std::function<void(QJsonObject)> respond)>;

struct McpResourceDefinition {
    QString uri;
    QString name;
    QString description;
    QString mimeType;
    McpResourceReader reader;
    McpAsyncResourceReader asyncReader;
    bool isAsync = false;
};

class McpResourceRegistry : public QObject {
    Q_OBJECT
public:
    explicit McpResourceRegistry(QObject* parent = nullptr) : QObject(parent) {}

    void registerResource(const QString& uri, const QString& name,
                          const QString& description, const QString& mimeType,
                          McpResourceReader reader)
    {
        McpResourceDefinition res;
        res.uri = uri;
        res.name = name;
        res.description = description;
        res.mimeType = mimeType;
        res.reader = reader;
        m_resources[uri] = res;
    }

    void registerAsyncResource(const QString& uri, const QString& name,
                               const QString& description, const QString& mimeType,
                               McpAsyncResourceReader reader)
    {
        McpResourceDefinition res;
        res.uri = uri;
        res.name = name;
        res.description = description;
        res.mimeType = mimeType;
        res.asyncReader = reader;
        res.isAsync = true;
        m_resources[uri] = res;
    }

    // protocolVersion gates spec-versioned optional fields: strict clients
    // reject fields from a newer spec than was negotiated.
    QJsonArray listResources(const QString& protocolVersion) const
    {
        const bool emitIcons = protocolVersion >= QStringLiteral("2025-11-25");

        // Sorted by URI: Qt randomizes the QHash seed per process
        // (qtbase/src/corelib/tools/qhash.cpp:121-127, :178), so hash order
        // differs across restarts. MCP 2026-07-28 makes deterministic list
        // order a SHOULD.
        QList<const McpResourceDefinition*> ordered;
        ordered.reserve(m_resources.size());
        for (auto it = m_resources.constBegin(); it != m_resources.constEnd(); ++it)
            ordered.append(&it.value());
        std::sort(ordered.begin(), ordered.end(),
                  [](const McpResourceDefinition* a, const McpResourceDefinition* b) {
                      return a->uri < b->uri;
                  });

        QJsonArray result;
        for (const McpResourceDefinition* resPtr : ordered) {
            const auto& res = *resPtr;
            QJsonObject resJson;
            resJson["uri"] = res.uri;
            resJson["name"] = res.name;
            // MCP 2025-06-18 `title`. Unconditional — see McpToolRegistry::listTools.
            // Registrations already put a display name in `name`.
            resJson["title"] = res.name;
            resJson["description"] = res.description;
            resJson["mimeType"] = res.mimeType;

            if (emitIcons) {
                // MCP 2025-11-25.
                QJsonArray icons = McpRegistryHelpers::iconsArrayFromQrc(
                    McpRegistryHelpers::iconQrcForResource(res.uri));
                if (!icons.isEmpty())
                    resJson["icons"] = icons;
            }

            result.append(resJson);
        }
        return result;
    }

    // `failureOut`, when supplied, classifies a failure so the caller can pick a
    // JSON-RPC code without reading `errorOut`'s wording. The resources spec
    // gives "Resource not found" its own code (-32002), so this distinction is
    // wire-visible here in a way it is not for tools.
    QJsonObject readResource(const QString& uri, QString& errorOut,
                             McpRegistryFailure* failureOut = nullptr) const
    {
        if (failureOut)
            *failureOut = McpRegistryFailure::None;
        auto it = m_resources.constFind(uri);
        if (it == m_resources.constEnd()) {
            errorOut = "Unknown resource: " + uri;
            if (failureOut) *failureOut = McpRegistryFailure::NotFound;
            return {};
        }
        if (it.value().isAsync) {
            errorOut = "Resource is async, use readAsyncResource(): " + uri;
            if (failureOut) *failureOut = McpRegistryFailure::WrongDispatch;
            return {};
        }
        return it.value().reader();
    }

    // Returns true if the async reader was dispatched. Each reader must invoke
    // respond() on the main thread (unenforced).
    bool readAsyncResource(const QString& uri, QString& errorOut,
                           std::function<void(QJsonObject)> respond,
                           McpRegistryFailure* failureOut = nullptr) const
    {
        if (failureOut)
            *failureOut = McpRegistryFailure::None;
        auto it = m_resources.constFind(uri);
        if (it == m_resources.constEnd()) {
            errorOut = "Unknown resource: " + uri;
            if (failureOut) *failureOut = McpRegistryFailure::NotFound;
            return false;
        }
        if (!it.value().isAsync || !it.value().asyncReader) {
            errorOut = "Resource is not async: " + uri;
            if (failureOut) *failureOut = McpRegistryFailure::WrongDispatch;
            return false;
        }
        it.value().asyncReader(std::move(respond));
        return true;
    }

    bool isAsyncResource(const QString& uri) const
    {
        auto it = m_resources.constFind(uri);
        return (it != m_resources.constEnd()) && it.value().isAsync;
    }

private:
    QHash<QString, McpResourceDefinition> m_resources;
};
