#pragma once

#include "rep_shotserversettingsservice_source.h"

class MainController;
class RemoteAccess;
class Settings;
class ShotServer;

class NativeShotServerSettingsSource final : public ShotServerSettingsStateSimpleSource
{
    Q_OBJECT
public:
    NativeShotServerSettingsSource(Settings& settings, ShotServer& shotServer,
                                   MainController& controller, RemoteAccess& remoteAccess,
                                   QObject* parent = nullptr);
    void refresh() override;
    QVariantMap executePrivate(QString requestId, QString operation,
                               QVariantMap arguments) override;
private:
    void refreshSnapshot();
    Settings& m_settings;
    ShotServer& m_shotServer;
    MainController& m_controller;
    RemoteAccess& m_remoteAccess;
};
