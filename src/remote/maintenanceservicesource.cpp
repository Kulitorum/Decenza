#include "maintenanceservicesource.h"

#include "../ble/de1device.h"
#include "../controllers/maincontroller.h"
#include "../controllers/profilemanager.h"
#include "../controllers/sensorcalibrationcontroller.h"
#include "../core/settings_hardware.h"
#include "../machine/machinestate.h"
#include "maintenanceoperationpolicy.h"

#include <QMetaType>
#include <algorithm>

namespace { constexpr qint64 kMaxSafeRevision = 9007199254740991LL; }

NativeMaintenanceServiceSource::NativeMaintenanceServiceSource(
    MainController& controller, DE1Device& device, MachineState& machineState,
    ProfileManager& profiles, SettingsHardware& hardware, QObject* parent)
    : MaintenanceStateSimpleSource(parent), m_controller(controller), m_device(device),
      m_machineState(machineState), m_profiles(profiles), m_hardware(hardware)
{
    connect(&m_device, &DE1Device::connectedChanged, this, [this] { publish(true); });
    connect(&m_device, &DE1Device::stateChanged, this, [this] { publish(true); });
    connect(&m_device, &DE1Device::simulationModeChanged, this, [this] { publish(true); });
    connect(&m_device, &DE1Device::isHeadlessChanged, this, [this] { publish(true); });
    connect(&m_device, &DE1Device::descaleProgressChanged, this, [this] {
        // Back to 0 as the run ends, before the phase says it has.
        if (m_device.descaleProgress() > 0.0) m_descaleProgress = m_device.descaleProgress();
        if (m_descaleWorkflowActive
            && m_machineState.phase() == MachineState::Phase::Descaling) publish();
    });
    connect(&m_device, &DE1Device::shotSampleReceived, this, [this](const ShotSample& sample) {
        // Cooling is part of the workflow too: the shared page must see
        // the boiler cross its start threshold before a cycle starts.
        if (!m_descaleWorkflowActive) return;
        m_steamCooldown.observe(sample.steamTemp, sample.timestamp);
        publish();
    });
    m_lastObservedPhase = static_cast<int>(m_machineState.phase());
    m_transportWorkflowActive = m_machineState.phase() == MachineState::Phase::Transport;
    if (m_transportWorkflowActive)
        m_transportCompletion.observe(true, false, false);
    connect(&m_machineState, &MachineState::phaseChanged, this, [this] {
        const auto phase = m_machineState.phase();
        const int previousPhase = m_lastObservedPhase;
        m_lastObservedPhase = static_cast<int>(phase);
        if (m_descaleWorkflowActive && m_descaleStarted) {
            m_descaleCompletion.observe(
                phase == MachineState::Phase::Descaling,
                phase == MachineState::Phase::Disconnected,
                phase == MachineState::Phase::Idle || phase == MachineState::Phase::Ready,
                // Every descale takes the same time, so one that ends well short of it was stopped.
                m_descaleProgress >= 0.9);
        }
        if (!m_transportWorkflowActive && phase == MachineState::Phase::Transport
            && previousPhase != static_cast<int>(MachineState::Phase::Transport)) {
            // Also adopt a Transport phase started outside this facade (for
            // example by a physical GHC), so every client sees one lifecycle.
            m_transportWorkflowActive = true;
            m_transportCompletion.reset();
            m_transportCompletion.observe(true, false, false);
        } else if (m_transportWorkflowActive) {
            m_transportCompletion.observe(
                phase == MachineState::Phase::Transport,
                phase == MachineState::Phase::Disconnected,
                phase == MachineState::Phase::Idle || phase == MachineState::Phase::Ready
                    || phase == MachineState::Phase::Heating);
        }
        observeStandInPhase(previousPhase);
        publish(true);
    });
    connect(&m_machineState, &MachineState::shotTimeChanged, this, [this] {
        if (m_descaleWorkflowActive && m_machineState.phase() == MachineState::Phase::Descaling)
            publish();
    });
    connect(&m_controller, &MainController::cleaningRunFinished, this, [this] {
        if (m_profiles.standIn() == BackflushProfile && ++m_backflushRunsDone >= BackflushRuns)
            m_profiles.setStandIn({});
        publish(true);
    });
    connect(&m_controller, &MainController::recipeActivated, this, [this] {
        m_profiles.setStandIn({});
    });
    connect(&m_profiles, &ProfileManager::standInChanged, this, [this] { publish(true); });
    // The Run button waits for the profile to arrive.
    connect(&m_device, &DE1Device::profileUploaded, this, [this] { publish(true); }, Qt::QueuedConnection);
    connect(&m_hardware, &SettingsHardware::shotsSinceCleaningChanged, this, [this] { publish(); });
    connect(&m_hardware, &SettingsHardware::backflushReminderShotsChanged, this, [this] { publish(); });
    publish();
}

// The profiles a page may put on the machine: the cleaning, and each sensor's test.
bool NativeMaintenanceServiceSource::mayStandIn(const QString& profile)
{
    const auto& sensors = SensorCalibrationController::sensorSpecs();
    return profile == BackflushProfile || std::any_of(sensors.cbegin(), sensors.cend(),
        [&profile](const auto& sensor) { return profile == QLatin1StringView(sensor.profileFilename); });
}

// A browser that closes never says so, so the machine's own next move ends a stand-in too.
void NativeMaintenanceServiceSource::observeStandInPhase(int previousPhase)
{
    const auto phase = m_machineState.phase();
    // Outlasts the stand-in itself, which the last cleaning run takes off as it ends.
    m_standInRunning = MachineState::isEspressoPhase(phase)
        && (m_standInRunning || !m_profiles.standIn().isEmpty());
    const auto isGone = [](MachineState::Phase at) {
        return at == MachineState::Phase::Sleep || at == MachineState::Phase::Disconnected;
    };
    if (isGone(phase))
        m_backflushRunsDone = 0;
    else if (isGone(static_cast<MachineState::Phase>(previousPhase)))
        m_backflushReminderAnswered = false;  // switched on again counts as woken
    if (isGone(phase) || phase == MachineState::Phase::Steaming || phase == MachineState::Phase::HotWater)
        m_profiles.setStandIn({});
}

void NativeMaintenanceServiceSource::refresh() { publish(); }

QVariantMap NativeMaintenanceServiceSource::capture() const
{
    const auto phase = m_machineState.phase();
    const bool canStartTransport = !m_transportWorkflowActive
        && MaintenanceOperationPolicy::startAllowed(
            m_device.simulationMode(), m_device.isConnected(), static_cast<int>(phase),
            static_cast<int>(MachineState::Phase::Idle),
            static_cast<int>(MachineState::Phase::Heating),
            static_cast<int>(MachineState::Phase::Ready));
    const bool standIn = !m_profiles.standIn().isEmpty();
    QVariantList standInSteps;
    if (standIn) {
        for (const ProfileFrame& step : m_profiles.machineProfile().steps())
            standInSteps.append(QVariantMap{{QStringLiteral("name"), step.name}, {QStringLiteral("seconds"), step.seconds}});
    }
    return {
        {QStringLiteral("shotsSinceCleaning"), m_hardware.shotsSinceCleaning()},
        {QStringLiteral("backflushReminderShots"), m_hardware.backflushReminderShots()},
        {QStringLiteral("backflushDue"), !m_machineState.isOperating()
            && MaintenanceOperationPolicy::backflushDue(m_hardware.shotsSinceCleaning(),
                m_hardware.backflushReminderShots(), m_backflushReminderAnswered)},
        {QStringLiteral("backflushRunsDone"), m_backflushRunsDone},
        {QStringLiteral("standIn"), m_profiles.standIn()},
        {QStringLiteral("standInSteps"), standInSteps},
        {QStringLiteral("standInRunning"), m_standInRunning},
        // The next run is the stand-in's. The simulator never acknowledges an upload.
        {QStringLiteral("standInReady"), standIn
            && (m_device.simulationMode() || m_profiles.machineHasProfile())},
        {QStringLiteral("canStartFromApp"), m_controller.canStartHomeOperation()},
        {QStringLiteral("connected"), m_device.isConnected()},
        {QStringLiteral("simulationMode"), m_device.simulationMode()},
        {QStringLiteral("isHeadless"), m_device.isHeadless()},
        {QStringLiteral("steamTemperature"), m_device.steamTemperature()},
        {QStringLiteral("descaleMaxSteamC"), DescaleMaxSteamC},
        {QStringLiteral("steamCoolMinutes"), m_steamCooldown.minutesLeft()},
        {QStringLiteral("subState"), m_device.subStateInt()},
        {QStringLiteral("descaleProgress"), m_device.descaleProgress()},
        {QStringLiteral("descaleStepIndex"), m_device.descaleStepIndex()},
        {QStringLiteral("descaleStepCount"), m_device.descaleStepCount()},
        {QStringLiteral("descaleSecondsRemaining"), m_device.descaleSecondsRemaining()},
        {QStringLiteral("phase"), static_cast<int>(phase)},
        {QStringLiteral("phaseIsIdle"), phase == MachineState::Phase::Idle},
        {QStringLiteral("phaseIsHeating"), phase == MachineState::Phase::Heating},
        {QStringLiteral("phaseIsReady"), phase == MachineState::Phase::Ready},
        {QStringLiteral("phaseIsDescaling"), phase == MachineState::Phase::Descaling},
        {QStringLiteral("phaseIsTransport"), phase == MachineState::Phase::Transport},
        {QStringLiteral("shotTime"), m_machineState.shotTime()},
        {QStringLiteral("canStartTransport"), canStartTransport},
        {QStringLiteral("descaleWorkflowActive"), m_descaleWorkflowActive},
        {QStringLiteral("descaleNeedsFinish"), m_descaleCompletion.needsFinish()},
        {QStringLiteral("descaleStopped"), m_descaleCompletion.stopped()},
        {QStringLiteral("transportWorkflowActive"), m_transportWorkflowActive},
        {QStringLiteral("transportNeedsFinish"), m_transportCompletion.needsFinish()},
        {QStringLiteral("transportStopped"), m_transportCompletion.stopped()}
    };
}

void NativeMaintenanceServiceSource::publish(bool changed)
{
    if (changed && m_revision < kMaxSafeRevision) ++m_revision;
    setSnapshot(capture());
    setRevision(m_revision);
    setReady(true);
}

void NativeMaintenanceServiceSource::finish(const QString& requestId, const QString& operation,
                                             bool success, const QVariantMap& result,
                                             const QString& reason)
{
    if (m_requests.finish(requestId))
        emit operationCompleted(requestId, operation, success, result, reason, m_revision);
}

void NativeMaintenanceServiceSource::finishDescaleWorkflow(bool stopped)
{
    if (m_descaleWorkflowActive) {
        // The old-firmware cold-preparation path defers the actual Descale request.
        // Exiting while it cools must cancel that queued request before it can fire.
        m_device.cancelPendingDescale();
        if (m_machineState.phase() == MachineState::Phase::Descaling)
            m_device.stopOperation();
        m_controller.endDescaleHeaterHold();
        // The native page restores the cold-maintenance profile on its explicit
        // cleanup path. Use the host's settled-phase restore so an explicit Stop
        // during a cycle defers the profile upload until the machine is safe.
        m_profiles.restoreCurrentProfile();
        m_descaleWorkflowActive = false;
        m_descaleStarted = false;
    }
    // A Finish/Done acknowledgement also clears an outcome after cleanup already ran.
    m_descaleCompletion.end(stopped);
}

void NativeMaintenanceServiceSource::finishTransportWorkflow(bool stopped)
{
    if (m_transportWorkflowActive) {
        if (m_machineState.phase() == MachineState::Phase::Transport)
            m_device.stopOperation();
        else
            m_device.cancelPendingAirPurge();
        m_profiles.restoreCurrentProfile();
        m_transportWorkflowActive = false;
    }
    m_transportCompletion.end(stopped);
}

void NativeMaintenanceServiceSource::execute(QString requestId, QString operation,
                                              QVariantMap arguments, qint64 expectedRevision)
{
    const auto start = m_requests.begin(requestId);
    if (start == ServiceRequestIds::Start::DuplicateId) return;
    if (start != ServiceRequestIds::Start::Accepted) {
        emit operationCompleted(requestId, operation, false, {},
            start == ServiceRequestIds::Start::LimitReached ? QStringLiteral("tooManyRequests")
                                                            : QStringLiteral("invalidRequestId"),
            m_revision);
        return;
    }
    if (!MaintenanceOperationPolicy::supported(operation)) {
        finish(requestId, operation, false, {}, QStringLiteral("unsupportedOperation"));
        return;
    }
    const bool startOperation = operation == QLatin1String("startDescale")
        || operation == QLatin1String("startTransport")
        || operation == QLatin1String("runStandIn")
        || operation == QLatin1String("flush");
    if (startOperation && !MaintenanceOperationPolicy::revisionMatches(expectedRevision, m_revision)) {
        finish(requestId, operation, false, {}, QStringLiteral("conflict"));
        return;
    }
    if (operation == QLatin1String("setHeadless")) {
        const QVariant value = arguments.value(QStringLiteral("headless"));
        if (arguments.size() != 1 || value.metaType().id() != QMetaType::Bool) {
            finish(requestId, operation, false, {}, QStringLiteral("invalidArguments"));
            return;
        }
        m_device.setIsHeadless(value.toBool());
        finish(requestId, operation, true,
               {{QStringLiteral("isHeadless"), m_device.isHeadless()}});
        return;
    }
    const bool namesStandIn = operation == QLatin1String("beginStandIn") || operation == QLatin1String("finishStandIn");
    const QString standIn = arguments.value(QStringLiteral("profile")).toString();
    if (namesStandIn ? arguments.size() != 1 || !mayStandIn(standIn)
                     : !arguments.isEmpty() && operation != QLatin1String("startDescale")) {
        finish(requestId, operation, false, {}, QStringLiteral("invalidArguments"));
        return;
    }

    const auto phase = m_machineState.phase();
    const bool canStart = MaintenanceOperationPolicy::startAllowed(
        m_device.simulationMode(), m_device.isConnected(), static_cast<int>(phase),
        static_cast<int>(MachineState::Phase::Idle),
        static_cast<int>(MachineState::Phase::Heating),
        static_cast<int>(MachineState::Phase::Ready));
    QVariantMap result;
    if (operation == QLatin1String("beginDescaleHold")) {
        // Every time: steaming since the last visit gave the hold up.
        m_controller.beginDescaleHeaterHold();
        if (!m_descaleWorkflowActive) {
            m_descaleWorkflowActive = true;
            m_descaleStarted = phase == MachineState::Phase::Descaling;
            m_descaleCompletion.reset();
            m_steamCooldown = {};
            if (m_descaleStarted)
                m_descaleCompletion.observe(true, false, false);
        }
    } else if (operation == QLatin1String("finishDescale")
               || operation == QLatin1String("cancelDescale")) {
        finishDescaleWorkflow(false);
    } else if (operation == QLatin1String("startDescale")) {
        const QVariant allowHotValue = arguments.value(QStringLiteral("allowHotSteam"));
        if (arguments.size() != 1 || allowHotValue.metaType().id() != QMetaType::Bool
            || !m_descaleWorkflowActive) {
            finish(requestId, operation, false, {}, QStringLiteral("invalidArguments")); return;
        }
        if (!canStart) { finish(requestId, operation, false, {}, QStringLiteral("notReady")); return; }
        if (!MaintenanceOperationPolicy::hotDescaleAllowed(m_device.steamTemperature(), allowHotValue.toBool())) {
            finish(requestId, operation, false, {}, QStringLiteral("steamTooHot")); return;
        }
        m_device.startDescale();
        m_descaleStarted = true;
        m_descaleProgress = 0.0;
        m_descaleCompletion.reset();
        result.insert(QStringLiteral("submitted"), true);
    } else if (operation == QLatin1String("stopDescale")) {
        const bool stopped = m_descaleWorkflowActive
            && phase == MachineState::Phase::Descaling;
        if (m_descaleWorkflowActive)
            finishDescaleWorkflow(stopped);
        result.insert(QStringLiteral("stopped"), stopped);
    } else if (operation == QLatin1String("startTransport")) {
        if (!canStart) { finish(requestId, operation, false, {}, QStringLiteral("notReady")); return; }
        if (!m_transportWorkflowActive) {
            m_transportWorkflowActive = true;
            m_transportCompletion.reset();
            if (phase == MachineState::Phase::Transport)
                m_transportCompletion.observe(true, false, false);
            m_device.startAirPurge();
            result.insert(QStringLiteral("submitted"), true);
        } else {
            result.insert(QStringLiteral("submitted"), false);
            result.insert(QStringLiteral("alreadyRunning"), true);
        }
    } else if (operation == QLatin1String("finishTransport")) {
        finishTransportWorkflow(false);
    } else if (operation == QLatin1String("stopTransport")) {
        const bool stopped = m_transportWorkflowActive
            && phase == MachineState::Phase::Transport;
        if (m_transportWorkflowActive)
            finishTransportWorkflow(stopped);
        result.insert(QStringLiteral("stopped"), stopped);
    } else if (operation == QLatin1String("beginStandIn")) {
        if (standIn != BackflushProfile || m_backflushRunsDone >= BackflushRuns)
            m_backflushRunsDone = 0;
        m_profiles.setStandIn(standIn);
    } else if (operation == QLatin1String("runStandIn")) {
        const QVariantMap state = capture();
        if (!state.value(QStringLiteral("standInReady")).toBool()
            || !state.value(QStringLiteral("canStartFromApp")).toBool()) {
            finish(requestId, operation, false, {}, QStringLiteral("notReady")); return;
        }
        m_device.startEspresso();
    } else if (operation == QLatin1String("stopStandIn")) {
        if (m_standInRunning || phase == MachineState::Phase::Flushing)
            m_device.stopOperation();
    } else if (operation == QLatin1String("flush")) {
        if (!m_controller.canStartHomeOperation()) {
            finish(requestId, operation, false, {}, QStringLiteral("notReady")); return;
        }
        m_device.startFlush();
    } else if (operation == QLatin1String("finishStandIn")) {
        // Another client's page may have put a different one on since.
        if (m_profiles.standIn() == standIn) {
            if (m_standInRunning)
                m_device.stopOperation();
            m_profiles.setStandIn({});
        }
        if (standIn == BackflushProfile)
            m_backflushRunsDone = 0;
    } else if (operation == QLatin1String("answerBackflushReminder")) {
        m_backflushReminderAnswered = true;
    }

    publish(true);
    finish(requestId, operation, true, result);
}
