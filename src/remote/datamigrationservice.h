#pragma once

#include "requestservice.h"
#include "rep_datamigrationservice_replica.h"
#include <QMetaObject>
#include <QPointer>
#include <QVariantMap>

class QQmlEngine;
class QJSEngine;
class QRemoteObjectNode;

class DataMigrationService final : public RequestService
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged FINAL)
public:
    ~DataMigrationService() override;
    static DataMigrationService* create(QQmlEngine* engine, QJSEngine* jsEngine);
    QVariantMap snapshot() const;
    bool ready() const override;
    void setNode(QRemoteObjectNode* node) override;
    Q_INVOKABLE QString execute(const QString& operation, const QVariantMap& arguments = {});
    Q_INVOKABLE void refresh();
signals:
    void stateChanged();
    void operationProgress(const QString& requestId, double progress, const QString& currentOperation);
private:
    friend struct DataMigrationServiceForeign;
    explicit DataMigrationService(QRemoteObjectNode* node, QObject* parent);
    bool connected() const;
    void changed();
    QPointer<QRemoteObjectNode> m_node;
    QPointer<DataMigrationStateReplica> m_state;
    QMetaObject::Connection m_nodeDestroyed;
};
