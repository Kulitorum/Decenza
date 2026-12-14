#pragma once

#include "requestservice.h"
#include "rep_updateservice_replica.h"

#include <QPointer>
#include <QVariantMap>

class QQmlEngine;
class QJSEngine;
class QRemoteObjectNode;

class UpdateService final : public RequestService
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged FINAL)
public:
    ~UpdateService() override;
    static UpdateService* create(QQmlEngine* engine, QJSEngine* jsEngine);
    QVariantMap snapshot() const;
    bool ready() const override;
    void setNode(QRemoteObjectNode* node) override;
    Q_INVOKABLE QString execute(const QString& operation, const QVariantMap& arguments = {});
    Q_INVOKABLE void refresh();

signals:
    void stateChanged();

private:
    friend struct UpdateServiceForeign;
    explicit UpdateService(QRemoteObjectNode* node, QObject* parent);
    bool connected() const;
    void changed();
    QPointer<QRemoteObjectNode> m_node;
    QPointer<UpdateStateReplica> m_state;
    QMetaObject::Connection m_nodeDestroyed;
};
