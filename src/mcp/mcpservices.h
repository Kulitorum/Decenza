#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QUuid>
#include <QVariantMap>

#include <functional>
#include <memory>

class BagStateSource;
class BeanSearchStateSource;
class BeanUiStateSource;
class EquipmentStateSource;
class RecipeContextStateSource;
class RecipeStateSource;

// The services the AI tools call: the ones the app's screens and the web client use.
struct McpServices {
    BagStateSource* bags = nullptr;
    RecipeStateSource* recipes = nullptr;
    RecipeContextStateSource* recipeContext = nullptr;
    EquipmentStateSource* equipment = nullptr;
    BeanUiStateSource* beanUi = nullptr;
    BeanSearchStateSource* beanSearch = nullptr;
};

using McpRespond = std::function<void(QJsonObject)>;

// Sends one service request with a fresh id, and hands `done` the reply to that id.
template <class Service, class... Reply, class Send, class Done>
void mcpCallService(Service* service, void (Service::*replied)(QString, Reply...), Send send, Done done)
{
    const QString requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = QObject::connect(service, replied, service,
        [requestId, connection, done](const QString& id, const Reply&... reply) {
            if (id != requestId)
                return;
            QObject::disconnect(*connection);
            done(reply...);
        });
    send(requestId);
}

// Runs `answer` once the service's list holds every change made so far. Queued, because the
// services say a first list is ready only after they stop loading.
template <class Service, class Answer>
void mcpWhenLoaded(Service* service, Answer answer)
{
    if (service->loading())
        QObject::connect(service, &Service::loadingChanged, service, answer,
                         static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection));
    else
        answer();
}
