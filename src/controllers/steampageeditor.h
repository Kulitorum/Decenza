#pragma once

#include "../network/steameditrequest.h"

#include <QObject>
#include <QString>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

class MachineState;
class SettingsBrew;

class SteamPageEditor : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by MainController")
    Q_PROPERTY(QString editorRevision READ editorRevision NOTIFY editorRevisionChanged FINAL)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged FINAL)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged FINAL)

public:
    explicit SteamPageEditor(SettingsBrew* brew, MachineState* machineState,
                             QObject* parent = nullptr);

    QString editorRevision() const;
    bool busy() const { return m_busy; }
    QString errorMessage() const { return m_errorMessage; }

    // SteamServiceSource validates the request and calls this.
    bool dispatch(const SteamEditRequest::Command& command, const QString& expectedRevision,
                  const QString& requestId);

signals:
    void editorRevisionChanged();
    void busyChanged();
    void errorMessageChanged();
    void operationCompleted(const QString& requestId, const QString& operation,
                           bool success, const QString& message, const QVariantMap& result,
                           const QString& newRevision);
    void steamFlowCommitRequested(int flow);
    void steamTemperatureCommitRequested(double temperatureC);

private:
    void finish(const QString& requestId, const QString& operation,
                bool success, const QString& message = {}, const QVariantMap& result = {});
    void setBusy(bool busy);
    void setErrorMessage(const QString& message);

    SettingsBrew* m_brew = nullptr;
    MachineState* m_machineState = nullptr;
    mutable bool m_revisionValid = false;
    mutable QString m_cachedRevision;
    bool m_busy = false;
    QString m_errorMessage;
};
