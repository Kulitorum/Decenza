#pragma once

#include "completedtransfer.h"
#include "rep_layoutservice_source.h"
#include "serviceoperation.h"

#include <utility>

class SettingsNetwork;

class NativeLayoutServiceSource final : public LayoutStateSimpleSource
{
    Q_OBJECT
public:
    explicit NativeLayoutServiceSource(SettingsNetwork& settings,
                                       QObject* parent = nullptr);

    void execute(QString requestId, qint64 expectedRevision,
                 QString operation, QVariantMap fields) override;
    void prepareImage(QString requestId, QString transferId) override;
    void setTakeTransfer(TakeCompletedTransfer take) { m_takeTransfer = std::move(take); }

private:
    void publishSnapshot(bool advanceRevision);
    void complete(const QString& requestId, const QString& operation,
                  bool success, const QString& reason = {});

    SettingsNetwork& m_settings;
    TakeCompletedTransfer m_takeTransfer;
    ServiceRequestIds m_requests;
    qint64 m_revision = 0;
};
