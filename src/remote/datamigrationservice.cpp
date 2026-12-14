#include "datamigrationservice.h"
#include "datamigrationcommandpolicy.h"

#include <QJSEngine>
#include <QRemoteObjectNode>
#include <QQmlEngine>


DataMigrationService* DataMigrationService::create(QQmlEngine* engine, QJSEngine*)
{
    auto* service = new DataMigrationService(publishedNode(), engine);
    QJSEngine::setObjectOwnership(service, QJSEngine::CppOwnership);
    return service;
}

DataMigrationService::DataMigrationService(QRemoteObjectNode* node, QObject* parent)
    : RequestService(parent) { setNode(node); }

DataMigrationService::~DataMigrationService()
{
    if (m_state) disconnect(m_state, nullptr, this, nullptr);
}


bool DataMigrationService::connected() const
{
    return RemoteServiceReplica::isReady(m_node, m_state, publishedNode());
}

QVariantMap DataMigrationService::snapshot() const
{
    return connected() && m_state->ready() ? m_state->snapshot() : QVariantMap();
}

bool DataMigrationService::ready() const { return connected() && m_state->ready(); }

void DataMigrationService::setNode(QRemoteObjectNode* node)
{
    if (!RemoteServiceReplica::replace(this, node, m_node, m_state, m_nodeDestroyed,
            [this] { failPending(QStringLiteral("disconnected")); }))
        return;
    if (m_state) {
        connect(m_state, &QRemoteObjectReplica::stateChanged, this, &DataMigrationService::changed);
        connect(m_state, &QRemoteObjectReplica::notified, this, &DataMigrationService::changed);
        connect(m_state, &DataMigrationStateReplica::snapshotChanged, this, &DataMigrationService::stateChanged);
        connect(m_state, &DataMigrationStateReplica::readyChanged, this, &DataMigrationService::stateChanged);
        connectReplies(m_state);
        connect(m_state, &DataMigrationStateReplica::operationProgress, this,
                [this](const QString& id, double progress, const QString& operation) {
            if (m_pending.contains(id)) emit operationProgress(id, progress, operation);
        }, Qt::QueuedConnection);
    }
    changed();
}

void DataMigrationService::changed()
{
    if (!connected()) failPending(QStringLiteral("disconnected"));
    emit stateChanged();
}



QString DataMigrationService::execute(const QString& operation, const QVariantMap& arguments)
{
    const QString id = newRequestId();
    QString reason;
    const bool interrupt = operation == QLatin1String("cancel")
        || operation == QLatin1String("disconnect") || operation == QLatin1String("stopDiscovery");
    if (!DataMigrationCommandPolicy::validate(operation, arguments, &reason)) failLater(id, operation, reason);
    else if (!ready()) failLater(id, operation, QStringLiteral("disconnected"));
    else if (!m_pending.isEmpty() && !interrupt) failLater(id, operation, QStringLiteral("busy"));
    else if (m_pending.size() >= 16) failLater(id, operation, QStringLiteral("tooManyRequests"));
    else {
        m_pending.insert(id, operation);
        emit busyChanged();
        m_state->execute(id, operation, arguments);
    }
    return id;
}

void DataMigrationService::refresh() { if (connected()) m_state->refresh(); }
