#pragma once

#include "rep_beansearchservice_source.h"
#include "serviceoperation.h"

#include <QHash>
#include <QPointer>
#include <atomic>
#include <memory>

class BeanBaseClient;
class CoffeeBagStorage;
class BeanSearchQuery;

class NativeBeanSearchServiceSource final : public BeanSearchStateSimpleSource
{
    Q_OBJECT
public:
    NativeBeanSearchServiceSource(CoffeeBagStorage* bagStorage, QString databasePath,
                                  QObject* parent = nullptr);
    ~NativeBeanSearchServiceSource() override;

    void search(QString requestId, QString cancelRequestId,
                QString query, QString bagKind) override;
    void cancelSearch(QString requestId) override;

private:
#ifdef DECENZA_TESTING
    friend class tst_BeanSearchService;
#endif
    void startHistoryRead(BeanSearchQuery* query);
    void publish(BeanSearchQuery* query, const QString& error = QString());
    void cancel(const QString& requestId);
    bool finish(BeanSearchQuery* query);

    QPointer<CoffeeBagStorage> m_bagStorage;
    QString m_databasePath;
    // Link checks outlive a search, so link state is cached per URL for the
    // session (change-beans-dialog). Each search keeps its own client for the
    // canonical lane, where one client's searches supersede each other.
    BeanBaseClient* m_links;
    ServiceRequestIds m_requests;
    QHash<QString, BeanSearchQuery*> m_queries;
    // Cancelled searches no longer occupy m_queries, but their SQLite read
    // still runs to completion. Keep those workers inside the same fixed cap.
    int m_activeHistoryReads = 0;
    std::shared_ptr<std::atomic<bool>> m_destroyed = std::make_shared<std::atomic<bool>>(false);
};
