#include "hoststatusservice.h"

HostStatusService::HostStatusService(QRemoteObjectNode* node, QObject* parent)
    : RemoteService(parent)
{
    setNode(node);
}


bool HostStatusService::ready() const
{
    return RemoteServiceReplica::isReady(m_node, m_state, publishedNode());
}

void HostStatusService::setNode(QRemoteObjectNode* node)
{
    if (!RemoteServiceReplica::replace(this, node, m_node, m_state, m_nodeDestroyed,
            [] {}))
        return;
    connect(m_state, &QRemoteObjectReplica::stateChanged, this, &HostStatusService::stateChanged);
    connect(m_state, &QRemoteObjectReplica::notified, this, &HostStatusService::stateChanged);
    emit stateChanged();
}
