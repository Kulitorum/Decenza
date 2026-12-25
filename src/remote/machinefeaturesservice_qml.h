#pragma once

#include "machinefeaturesservice.h"
#include <QtQml/QQmlEngine>
#include <QtQml/QJSEngine>
#include <type_traits>

struct MachineFeaturesServiceForeign
{
    Q_GADGET
    QML_FOREIGN(MachineFeaturesService)
    QML_SINGLETON
    QML_NAMED_ELEMENT(MachineFeaturesService)
public:
    static MachineFeaturesService* create(QQmlEngine* engine, QJSEngine*)
    {
        static_assert(!std::is_default_constructible_v<MachineFeaturesService>);
        return new MachineFeaturesService(RemoteService::publishedNode(), engine);
    }
};

struct MachineFeaturesStateReplicaForeign
{
    Q_GADGET
    QML_FOREIGN(MachineFeaturesStateReplica)
    QML_NAMED_ELEMENT(MachineFeaturesStateReplica)
    QML_UNCREATABLE("MachineFeaturesStateReplica is owned by MachineFeaturesService")
};
