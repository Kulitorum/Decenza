#include "remoteprofilemanager.h"
#include <QQmlEngine>
#include <QJSEngine>

RemoteProfileManager::RemoteProfileManager(QObject* parent) : RemoteMachineUiSource(parent) {}

RemoteProfileManager* RemoteProfileManager::create(QQmlEngine* engine, QJSEngine*)
{
    auto* instance = new RemoteProfileManager(engine);
    QJSEngine::setObjectOwnership(instance, QJSEngine::CppOwnership);
    return instance;
}
