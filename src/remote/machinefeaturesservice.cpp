#include "machinefeaturesservice.h"

#include <QRemoteObjectNode>

MachineFeaturesService::MachineFeaturesService(QRemoteObjectNode* node, QObject* parent)
    : RequestService(parent)
{
    setNode(node);
}

MachineFeaturesService::~MachineFeaturesService()
{
    if (m_state) disconnect(m_state, nullptr, this, nullptr);
}

bool MachineFeaturesService::connected() const
{
    return RemoteServiceReplica::isReady(m_node, m_state, publishedNode());
}

bool MachineFeaturesService::ready() const { return connected() && m_state->ready(); }

QVariantMap MachineFeaturesService::snapshot() const
{
    return ready() ? m_state->snapshot() : QVariantMap();
}

void MachineFeaturesService::setNode(QRemoteObjectNode* node)
{
    if (!RemoteServiceReplica::replace(this, node, m_node, m_state, m_nodeDestroyed,
            [this] { failPending(QStringLiteral("disconnected")); }))
        return;
    if (m_state) {
        connect(m_state, &QRemoteObjectReplica::stateChanged, this, &MachineFeaturesService::changed);
        connect(m_state, &QRemoteObjectReplica::notified, this, &MachineFeaturesService::changed);
        connect(m_state, &MachineFeaturesStateReplica::snapshotChanged,
                this, &MachineFeaturesService::stateChanged);
        connect(m_state, &MachineFeaturesStateReplica::readyChanged,
                this, &MachineFeaturesService::stateChanged);
        connectReplies(m_state);
    }
    changed();
}

void MachineFeaturesService::changed()
{
    if (!connected()) failPending(QStringLiteral("disconnected"));
    emit stateChanged();
}

QString MachineFeaturesService::execute(const QString& feature, const QString& operation,
                                        const QVariantMap& arguments)
{
    return request(operation, {}, 8, m_state,
                   [feature, operation, arguments](auto* state, const QString& requestId) {
        state->execute(requestId, feature, operation, arguments);
    });
}

void MachineFeaturesService::poll(const QString& feature)
{
    if (ready()) m_state->poll(feature);
}
