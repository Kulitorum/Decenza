#include "updateservice.h"
#include "updateoperationpolicy.h"

#include <QJSEngine>
#include <QQmlEngine>
#include <QRemoteObjectNode>


UpdateService* UpdateService::create(QQmlEngine* engine, QJSEngine*)
{
    auto* service = new UpdateService(publishedNode(), engine);
    QJSEngine::setObjectOwnership(service, QJSEngine::CppOwnership);
    return service;
}
UpdateService::UpdateService(QRemoteObjectNode* node, QObject* parent) : RequestService(parent) { setNode(node); }
UpdateService::~UpdateService() { if (m_state) disconnect(m_state, nullptr, this, nullptr); }
bool UpdateService::connected() const { return RemoteServiceReplica::isReady(m_node, m_state, publishedNode()); }
QVariantMap UpdateService::snapshot() const { return connected() && m_state->ready() ? m_state->snapshot() : QVariantMap(); }
bool UpdateService::ready() const { return connected() && m_state->ready(); }

void UpdateService::setNode(QRemoteObjectNode* node)
{
    if (!RemoteServiceReplica::replace(this, node, m_node, m_state, m_nodeDestroyed,
            [this] { failPending(QStringLiteral("disconnected")); }))
        return;
    if (m_state) {
        connect(m_state, &QRemoteObjectReplica::stateChanged, this, &UpdateService::changed);
        connect(m_state, &QRemoteObjectReplica::notified, this, &UpdateService::changed);
        connect(m_state, &UpdateStateReplica::snapshotChanged, this, &UpdateService::stateChanged);
        connect(m_state, &UpdateStateReplica::readyChanged, this, &UpdateService::stateChanged);
        connectReplies(m_state);
    }
    changed();
}

void UpdateService::changed()
{
    if (!connected()) failPending(QStringLiteral("disconnected"));
    emit stateChanged();
}
QString UpdateService::execute(const QString& operation, const QVariantMap& arguments)
{
    const QString id = newRequestId();
    if (!ready()) { failLater(id, operation, QStringLiteral("disconnected")); return id; }
    if (m_pending.size() >= 8) { failLater(id, operation, QStringLiteral("tooManyRequests")); return id; }
    if (!UpdateOperationPolicy::supported(operation)
        || !UpdateOperationPolicy::validArguments(operation, arguments)) {
        failLater(id, operation, UpdateOperationPolicy::supported(operation) ? QStringLiteral("invalidArguments")
                                                                             : QStringLiteral("unsupportedOperation"));
        return id;
    }
    dispatch(id, operation, m_state, [operation, arguments](auto* state, const QString& requestId) {
        state->execute(requestId, operation, arguments);
    });
    return id;
}
void UpdateService::refresh() { if (connected()) m_state->refresh(); }
