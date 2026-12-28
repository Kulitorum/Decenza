#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QUuid>
#include <QVariantMap>

#include <functional>
#include <memory>

class AIManager;
class AISettingsStateSource;
class BLEManager;
class BackupStateSource;
class BagStateSource;
class BeanSearchStateSource;
class BeanUiStateSource;
class CalibrationStateSource;
class ConnectionsStateSource;
class DE1Device;
class EquipmentStateSource;
class FlowCalibrationStateSource;
class HistoryStateSource;
class HostStatusStateSource;
class LanguageStateSource;
class MachineControlStateSource;
class MachineFeaturesStateSource;
class MachineState;
class MainController;
class MemoryMonitor;
class MqttStateSource;
class ProfileManager;
class ProfileStateSource;
class RecipeContextStateSource;
class RecipeStateSource;
class Settings;
class SettingsPreferencesStateSource;
class ShotHistoryStorage;
class ShotReviewActionStateSource;
class ShotUploadStateSource;
class SteamStateSource;
class ThemeManagementStateSource;
class UpdateStateSource;
class VisualizerProfileImportStateSource;

// What the AI tools call.
struct McpServices {
    // Read directly, for live values and what no screen changes.
    DE1Device* device = nullptr;
    MachineState* machineState = nullptr;
    MainController* mainController = nullptr;
    ProfileManager* profileManager = nullptr;
    ShotHistoryStorage* shotHistory = nullptr;
    BLEManager* bleManager = nullptr;
    Settings* settings = nullptr;
    AIManager* aiManager = nullptr;
    MemoryMonitor* memoryMonitor = nullptr;

    // The services the app's screens and the web client use.
    BagStateSource* bags = nullptr;
    RecipeStateSource* recipes = nullptr;
    RecipeContextStateSource* recipeContext = nullptr;
    EquipmentStateSource* equipment = nullptr;
    BeanUiStateSource* beanUi = nullptr;
    BeanSearchStateSource* beanSearch = nullptr;
    ProfileStateSource* profiles = nullptr;
    VisualizerProfileImportStateSource* profileImport = nullptr;
    HistoryStateSource* history = nullptr;
    ShotReviewActionStateSource* shotReview = nullptr;
    ShotUploadStateSource* shotUploads = nullptr;
    MachineControlStateSource* machineControl = nullptr;
    MachineFeaturesStateSource* machineFeatures = nullptr;
    SteamStateSource* steam = nullptr;
    ConnectionsStateSource* connections = nullptr;
    CalibrationStateSource* calibration = nullptr;
    SettingsPreferencesStateSource* preferences = nullptr;
    ThemeManagementStateSource* themes = nullptr;
    MqttStateSource* mqtt = nullptr;
    BackupStateSource* backups = nullptr;
    UpdateStateSource* updates = nullptr;
    HostStatusStateSource* hostStatus = nullptr;
    AISettingsStateSource* aiSettings = nullptr;
    FlowCalibrationStateSource* flowCalibration = nullptr;
    LanguageStateSource* language = nullptr;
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

// One machine control request; `done` gets its result, and a refusal goes to the caller.
template <class MachineControl, class Done>
void mcpMachineControl(MachineControl* control, const QString& contextId, const QString& operation,
                       const QVariantMap& fields, const McpRespond& respond, Done done)
{
    mcpCallService(control, &MachineControl::operationCompleted,
        [=](const QString& requestId) { control->execute(requestId, operation, fields, contextId); },
        [=](const QString&, bool success, const QString& message, const QVariantMap& result) {
            if (success)
                done(result);
            else
                respond(QJsonObject{{"error", message}});
        });
}
