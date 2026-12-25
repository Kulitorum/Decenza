#pragma once

#include "requestservice.h"
#include "rep_machinefeaturesservice_replica.h"

#include <QPointer>
#include <QVariantMap>

class QRemoteObjectNode;

class MachineFeaturesService final : public RequestService
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged FINAL)
public:
    ~MachineFeaturesService() override;
    QVariantMap snapshot() const;
    bool ready() const override;
    void setNode(QRemoteObjectNode* node) override;
    Q_INVOKABLE QString execute(const QString& feature, const QString& operation,
                                const QVariantMap& arguments = {});
    Q_INVOKABLE void poll(const QString& feature);

signals:
    void stateChanged();

private:
    friend struct MachineFeaturesServiceForeign;
    explicit MachineFeaturesService(QRemoteObjectNode* node, QObject* parent);
    bool connected() const;
    void changed();
    QPointer<QRemoteObjectNode> m_node;
    QPointer<MachineFeaturesStateReplica> m_state;
    QMetaObject::Connection m_nodeDestroyed;
};
