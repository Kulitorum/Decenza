#pragma once

#include "remoteservice.h"
#include "serviceoperation.h"

#include <QPointer>
#include <QVariantMap>

// A facade whose requests each end in one operationCompleted, success or not.
// A request that fails here, or is left pending by a disconnect, is reported on
// a later turn, so the caller always holds its id first.
class RequestService : public RemoteService
{
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged FINAL)
public:
    virtual bool ready() const = 0;
    bool busy() const { return !m_pending.isEmpty(); }
    Q_INVOKABLE QString newRequestId() const { return ServiceOperation::newId(); }

signals:
    void busyChanged();
    void operationCompleted(const QString& requestId, const QString& operation,
                            bool success, const QVariantMap& result, const QString& reason);

protected:
    using RemoteService::RemoteService;

    void failLater(const QString& id, const QString& operation, const QString& reason);
    void failPending(const QString& reason);
    // Reports the reply to a pending request; any other reply is dropped.
    void complete(const QString& id, const QString& operation, bool success,
                  const QVariantMap& result, const QString& reason);

    // Reports current's replies, until current is replaced.
    template<class Replica>
    void connectReplies(const QPointer<Replica>& current)
    {
        connect(current, &Replica::operationCompleted, this,
                [this, &current, replica = current](const QString& id, const QString& operation,
                                                    bool success, const QVariantMap& result,
                                                    const QString& reason) {
            if (current == replica) complete(id, operation, success, result, reason);
        }, Qt::QueuedConnection);
    }

    // Admits a request and sends call(replica, id) on the next turn, if the
    // replica that admitted it is still current and ready then.
    template<class Replica, class Call>
    void dispatch(const QString& id, const QString& operation,
                  const QPointer<Replica>& current, Call call)
    {
        const QPointer<Replica> replica = current;
        const quint64 ticket = m_pending.insert(id, operation);
        emit busyChanged();
        m_pending.dispatch(this, id, ticket,
            [this, &current, replica] { return replica && current == replica && ready(); },
            [replica, id, call] { call(replica.data(), id); },
            [this, id, operation] {
                emit busyChanged();
                emit operationCompleted(id, operation, false, {}, QStringLiteral("disconnected"));
            });
    }

    // For a facade that takes caller-supplied ids: admits up to limit requests.
    template<class Replica, class Call>
    QString request(const QString& operation, const QString& suppliedId, qsizetype limit,
                    const QPointer<Replica>& current, Call call)
    {
        const QString id = suppliedId.isEmpty() ? newRequestId() : suppliedId;
        if (id.isEmpty() || m_pending.contains(id)) failLater(id, operation, QStringLiteral("invalidRequestId"));
        else if (!ready()) failLater(id, operation, QStringLiteral("unavailable"));
        else if (m_pending.size() >= limit) failLater(id, operation, QStringLiteral("tooManyRequests"));
        else dispatch(id, operation, current, call);
        return id;
    }

    ServiceRequests m_pending;
};
