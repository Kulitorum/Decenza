#pragma once

#include "requestservice.h"
#include "rep_importservice_replica.h"

#include <QMetaObject>
#include <QPointer>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

class QQmlEngine;
class QRemoteObjectNode;

class ImportService final : public RequestService
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged FINAL)
public:
    ~ImportService() override;
    static ImportService* create(QQmlEngine* engine);
    QVariantMap snapshot() const;
    bool ready() const override;
    void setNode(QRemoteObjectNode* node) override;
    Q_INVOKABLE QString execute(const QString& operation, const QVariantMap& arguments = {});
    Q_INVOKABLE void refresh();
signals:
    void stateChanged();
    void operationProgress(const QString& requestId, const QVariantMap& snapshot);
private:
    friend struct ImportServiceForeign;
    explicit ImportService(QRemoteObjectNode* node, QObject* parent);
    bool connected() const;
    void changed();
    QPointer<QRemoteObjectNode> m_node;
    QPointer<ImportStateReplica> m_state;
    QMetaObject::Connection m_nodeDestroyed;
};
