#pragma once

#include "requestservice.h"
#include "rep_backupservice_replica.h"

#include <QPointer>
#include <QVariantMap>

class QQmlEngine;
class QJSEngine;
class QRemoteObjectNode;

class BackupService final : public RequestService
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY stateChanged FINAL)
    Q_PROPERTY(bool ready READ ready NOTIFY stateChanged FINAL)
public:
    ~BackupService() override;
    static BackupService* create(QQmlEngine* engine, QJSEngine* jsEngine);
    QVariantMap snapshot() const;
    bool ready() const override;
    void setNode(QRemoteObjectNode* node) override;
    Q_INVOKABLE QString execute(const QString& operation, const QVariantMap& arguments = {});
    Q_INVOKABLE void refresh();
signals:
    void stateChanged();
private:
    friend struct BackupServiceForeign;
    explicit BackupService(QRemoteObjectNode* node, QObject* parent);
    bool connected() const;
    void changed();
    QPointer<QRemoteObjectNode> m_node;
    QPointer<BackupStateReplica> m_state;
    QMetaObject::Connection m_nodeDestroyed;
    QString m_clientId;
};
