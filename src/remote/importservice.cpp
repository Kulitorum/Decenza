#include "importservice.h"

#include <QJSEngine>
#include <QMetaObject>
#include <QRemoteObjectNode>
#include <QQmlEngine>


ImportService* ImportService::create(QQmlEngine* engine)
{
    auto* service = new ImportService(publishedNode(), engine);
    QJSEngine::setObjectOwnership(service, QJSEngine::CppOwnership);
    return service;
}

ImportService::ImportService(QRemoteObjectNode* node, QObject* parent)
    : RequestService(parent) { setNode(node); }

ImportService::~ImportService()
{
    if (m_state) disconnect(m_state, nullptr, this, nullptr);
}


bool ImportService::connected() const
{
    return RemoteServiceReplica::isReady(m_node, m_state, publishedNode());
}

QVariantMap ImportService::snapshot() const
{
    return connected() && m_state->ready() ? m_state->snapshot() : QVariantMap();
}

bool ImportService::ready() const { return connected() && m_state->ready(); }

void ImportService::setNode(QRemoteObjectNode* node)
{
    if (!RemoteServiceReplica::replace(this, node, m_node, m_state, m_nodeDestroyed,
            [this] { failPending(QStringLiteral("disconnected")); }))
        return;
    connect(m_state, &QRemoteObjectReplica::stateChanged, this, &ImportService::changed);
    connect(m_state, &QRemoteObjectReplica::notified, this, &ImportService::changed);
    connect(m_state, &ImportStateReplica::snapshotChanged, this, &ImportService::changed);
    connect(m_state, &ImportStateReplica::readyChanged, this, &ImportService::changed);
    connectReplies(m_state);
    connect(m_state, &ImportStateReplica::operationProgress, this,
            [this](const QString& id, const QVariantMap& snapshot) {
        if (m_pending.contains(id)) emit operationProgress(id, snapshot);
    }, Qt::QueuedConnection);
    emit stateChanged();
}

void ImportService::changed()
{
    if (!connected()) failPending(QStringLiteral("disconnected"));
    emit stateChanged();
}



QString ImportService::execute(const QString& operation, const QVariantMap& arguments)
{
    const QString id = newRequestId();
    const bool interrupt = operation == QLatin1String("cancel")
        || operation == QLatin1String("cancelTransfer");
    if (!ready()) failLater(id, operation, QStringLiteral("disconnected"));
    else if (!m_pending.isEmpty() && !interrupt) failLater(id, operation, QStringLiteral("busy"));
    else if (m_pending.size() >= 16) failLater(id, operation, QStringLiteral("tooManyRequests"));
    else {
        m_pending.insert(id, operation);
        emit busyChanged();
        m_state->execute(id, operation, arguments);
    }
    return id;
}

void ImportService::refresh()
{
    if (connected()) QMetaObject::invokeMethod(m_state, &ImportStateReplica::refresh, Qt::QueuedConnection);
}
