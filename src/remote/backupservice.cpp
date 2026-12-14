#include "backupservice.h"
#include "backupoperationpolicy.h"

#include <QJSEngine>
#include <QQmlEngine>
#include <QRemoteObjectNode>



BackupService* BackupService::create(QQmlEngine* engine, QJSEngine*)
{
    auto* service = new BackupService(publishedNode(), engine);
    QJSEngine::setObjectOwnership(service, QJSEngine::CppOwnership);
    return service;
}
BackupService::BackupService(QRemoteObjectNode* node, QObject* parent) : RequestService(parent)
{
    setNode(node);
}
BackupService::~BackupService()
{
    if (m_state) disconnect(m_state, nullptr, this, nullptr);
}
bool BackupService::connected() const { return RemoteServiceReplica::isReady(m_node, m_state, publishedNode()); }
QVariantMap BackupService::snapshot() const
{
    return connected() && m_state->ready() ? m_state->snapshot() : QVariantMap();
}
bool BackupService::ready() const { return connected() && m_state->ready(); }

void BackupService::setNode(QRemoteObjectNode* node)
{
    if (!RemoteServiceReplica::replace(this, node, m_node, m_state, m_nodeDestroyed,
            [this] { failPending(QStringLiteral("disconnected")); }))
        return;
    m_clientId = node ? node->property("decenzaClientId").toString() : QString();
    if (m_state) {
        connect(m_state, &QRemoteObjectReplica::stateChanged, this, &BackupService::changed);
        connect(m_state, &QRemoteObjectReplica::notified, this, &BackupService::changed);
        connect(m_state, &BackupStateReplica::snapshotChanged, this, &BackupService::stateChanged);
        connect(m_state, &BackupStateReplica::readyChanged, this, &BackupService::stateChanged);
        connectReplies(m_state);
    }
    changed();
}

void BackupService::changed()
{
    if (!connected()) failPending(QStringLiteral("disconnected"));
    emit stateChanged();
}
QString BackupService::execute(const QString& operation, const QVariantMap& arguments)
{
    const QString id = newRequestId();
    QVariantMap ownedArguments = arguments;
    ownedArguments.remove(QStringLiteral("clientId"));
    const bool fileOperation = BackupOperationPolicy::isFileOperation(operation);
    if (fileOperation && m_clientId.isEmpty()) { failLater(id, operation, QStringLiteral("clientUnavailable")); return id; }
    if (!ready()) { failLater(id, operation, QStringLiteral("disconnected")); return id; }
    if (m_pending.size() >= 8) { failLater(id, operation, QStringLiteral("tooManyRequests")); return id; }
    if (!BackupOperationPolicy::supported(operation)
        || !BackupOperationPolicy::validArguments(operation, ownedArguments)) {
        failLater(id, operation, BackupOperationPolicy::supported(operation) ? QStringLiteral("invalidArguments")
                                                                             : QStringLiteral("unsupportedOperation"));
        return id;
    }
    if (fileOperation)
        ownedArguments.insert(QStringLiteral("clientId"), m_clientId);
    dispatch(id, operation, m_state, [operation, ownedArguments](auto* state, const QString& requestId) {
        state->execute(requestId, operation, ownedArguments);
    });
    return id;
}
void BackupService::refresh() { if (connected()) m_state->refresh(); }
