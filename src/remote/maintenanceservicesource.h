#pragma once

#include "rep_maintenanceservice_source.h"
#include "maintenanceoperationpolicy.h"
#include "serviceoperation.h"

class DE1Device;
class MachineState;
class MainController;
class ProfileManager;
class SettingsHardware;

class NativeMaintenanceServiceSource final : public MaintenanceStateSimpleSource
{
    Q_OBJECT
public:
    NativeMaintenanceServiceSource(MainController& controller, DE1Device& device,
                                    MachineState& machineState, ProfileManager& profiles,
                                    SettingsHardware& hardware, QObject* parent = nullptr);

    void refresh() override;
    void execute(QString requestId, QString operation, QVariantMap arguments,
                 qint64 expectedRevision) override;

private:
    void publish(bool changed = false);
    QVariantMap capture() const;
    void finish(const QString& requestId, const QString& operation, bool success,
                const QVariantMap& result = {}, const QString& reason = {});
    void finishDescaleWorkflow(bool stopped = false);
    void finishTransportWorkflow(bool stopped = false);
    void observeStandInPhase(int previousPhase);
    static bool mayStandIn(const QString& profile);

    MainController& m_controller;
    DE1Device& m_device;
    MachineState& m_machineState;
    ProfileManager& m_profiles;
    SettingsHardware& m_hardware;
    ServiceRequestIds m_requests;
    qint64 m_revision = 0;
    bool m_descaleWorkflowActive = false;
    bool m_descaleStarted = false;
    MaintenanceWorkflowCompletion m_descaleCompletion;
    double m_descaleProgress = 0.0;  // how far the last run got
    SteamBoilerCooldown m_steamCooldown;
    bool m_transportWorkflowActive = false;
    MaintenanceWorkflowCompletion m_transportCompletion;
    static constexpr QLatin1StringView BackflushProfile{"cleaning_forward_flush_x5"};
    static constexpr int BackflushRuns = 2;  // with detergent, then without
    bool m_standInRunning = false;
    int m_backflushRunsDone = 0;
    bool m_backflushReminderAnswered = false;
    int m_lastObservedPhase = -1;
};
