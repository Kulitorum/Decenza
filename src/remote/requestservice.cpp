#include "requestservice.h"

#include <QMetaObject>

void RequestService::failLater(const QString& id, const QString& operation, const QString& reason)
{
    QMetaObject::invokeMethod(this, [this, id, operation, reason] {
        emit operationCompleted(id, operation, false, {}, reason);
    }, Qt::QueuedConnection);
}

void RequestService::failPending(const QString& reason)
{
    m_pending.failAll([this] { emit busyChanged(); },
                      [this, reason](const QString& id, const QString& operation) {
        failLater(id, operation, reason);
    });
}

void RequestService::complete(const QString& id, const QString& operation, bool success,
                              const QVariantMap& result, const QString& reason)
{
    if (!m_pending.finish(id, operation)) return;
    emit busyChanged();
    emit operationCompleted(id, operation, success, result, reason);
}
