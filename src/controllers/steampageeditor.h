#pragma once

#include "../network/steameditrequest.h"

#include <QObject>
#include <QString>
#include <QVariantMap>

class MachineState;
class SettingsBrew;

class SteamPageEditor : public QObject
{
    Q_OBJECT

public:
    explicit SteamPageEditor(SettingsBrew* brew, MachineState* machineState,
                             QObject* parent = nullptr);

    QString editorRevision() const;

    // SteamServiceSource validates the request and calls this.
    bool dispatch(const SteamEditRequest::Command& command, const QString& expectedRevision,
                  const QString& requestId);

signals:
    void editorRevisionChanged();
    void operationCompleted(const QString& requestId, const QString& operation,
                           bool success, const QString& message, const QVariantMap& result,
                           const QString& newRevision);
    void steamFlowCommitRequested(int flow);
    void steamTemperatureCommitRequested(double temperatureC);

private:
    void finish(const QString& requestId, const QString& operation,
                bool success, const QString& message = {}, const QVariantMap& result = {});

    SettingsBrew* m_brew = nullptr;
    MachineState* m_machineState = nullptr;
    mutable bool m_revisionValid = false;
    mutable QString m_cachedRevision;
    bool m_busy = false;

#ifdef DECENZA_TESTING
    friend class tst_SteamPageEditor;
#endif
};
