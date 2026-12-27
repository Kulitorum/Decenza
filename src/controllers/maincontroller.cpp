#include "core/diagnosticlogging.h"
#include "core/settings_app.h"
#include "core/appsettings.h"
#include "maincontroller.h"
#include "core/difluidfirmwareupdatecontroller.h"
#include "core/wateramount.h"
#include "history/shotwaterresult.h"
#include <QScopeGuard>
#include "shotsettings.h"
#include "steamautoflushcontroller.h"
#include "drinksequencecontroller.h"
#include "recipewatercontroller.h"
#include "core/recipeeditfields.h"
#include "core/steamcalculations.h"
#include "ble/scaledeviceproxy.h"
#include <QUuid>
#include "shottimingcontroller.h"
#include "autoflowcalclassifier.h"
#include "calibrationlogging.h"
#include "abortedshotclassifier.h"
#include "../core/settings.h"
#include "../core/settings_brew.h"
#include "../core/machinecontrolpresets.h"
#include "../core/machinecontrolstartpolicy.h"
#include "../core/settings_dye.h"
#include "../core/settings_graph.h"
#include "../core/yieldspec.h"
#include "../core/drinktypes.h"
#include "../core/communityhelpers.h"
#include "../network/beanbase_blob.h"
#include "../core/settings_network.h"
#include "../core/settings_calibration.h"
#include "../core/settings_mqtt.h"
#include "../core/settings_hardware.h"
#include "../core/settings_decent.h"
#include "../core/settings_visualizer.h"
#include "../core/profilestorage.h"
#include "../ble/de1device.h"
#include "../ble/de1logging.h"
#include "../machine/machinestate.h"
#include "../machine/models/machinemodels.h"
#include "../machine/frameexitreason.h"
#include "../models/shotdatamodel.h"
#include "../models/shotcomparisonmodel.h"
#include "../network/visualizeruploader.h"
#include "../network/visualizerimporter.h"
#include "../network/visualizersync.h"
#include "../network/visualizershotsync.h"
#include "../ai/aimanager.h"
#include "../ai/shotanalysis.h"
#include "../history/equipmentlogging.h"
#include "../history/equipmentstorage.h"
#include "../history/shothistorystorage.h"
#include "../history/shotimporter.h"
#include "../history/shotdebuglogger.h"
#include "../network/shotserver.h"
#include "../network/locationprovider.h"
#include "../core/crashhandler.h"
#include "../ble/blegattqueue.h"
#include "../ble/blemanager.h"
#include "../ble/scaledevice.h"
#include "../ble/scales/flowscale.h"
#include <QGuiApplication>
#include <QClipboard>
#include <cmath>
#include <QDir>
#include <QFile>
#include <QTextStream>
#include <QThread>
#include <QSqlDatabase>
#include "../core/dbutils.h"
#include <QSqlError>
#include <QPointer>
#include <QScopedValueRollback>
#include <tuple>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>
#include <QSqlQuery>
#include <optional>
#include <QVariantMap>
#include <QRandomGenerator>
#include <algorithm>
#include <memory>
#include <utility>
#include <QCoreApplication>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#endif
#include "../core/storagelogging.h"
#include <QEventLoop>
#include <QTimer>

// ShotSettings drift: the DE1 reporting back something other than what we
// commanded, and the resend ladder that answers it. Aliased so a misspelt tag
// cannot drop a line from [DE1][SettingsDrift] searches. See LOGGING.md, "Alias
// the macro, never copy its body".
#define DRIFT_LOG(msg)  DE1_LOG_TAGGED("SettingsDrift", msg)
#define DRIFT_INFO(msg) DE1_INFO_TAGGED("SettingsDrift", msg)
#define DRIFT_WARN(msg) DE1_WARN_TAGGED("SettingsDrift", msg)

// Collapse key for the drift ladder's terminal WARN — see
// MainController::m_driftGiveUpLog. A constant, not the line's text, which
// embeds the resend count.
namespace {
QJsonObject parseHotWaterBlock(const QString& json);
QString compactJson(const QJsonObject& object);

constexpr auto kDriftGiveUpLogKey = QLatin1String("shotSettingsDriftGiveUp");
constexpr int kMaxDriftResendAttempts = 3;

// The mismatch and its resends are DEBUG: one resend fixes them on every
// connect to a sleeping DE1, which wipes the write it took before Sleep -> Init.
// Only giving up is WARN, so an episode's end is INFO only when that WARN fired.
// Call before flushDriftGiveUpLog(), which forgets it.
void logDriftEnd(const LogCollapse& giveUpLog, const QString& text)
{
    if (giveUpLog.hasKey(kDriftGiveUpLogKey))
        DRIFT_INFO(text);
    else
        DRIFT_LOG(text);
}
}  // namespace

void MainController::setScaleDeviceProxy(ScaleDeviceProxy* proxy)
{
    m_preparation->setScaleDeviceProxy(proxy);
    if (!m_hdsFirmwareUpdate)
        return;
    m_hdsFirmwareUpdate->setScaleDevice(proxy ? proxy->target() : nullptr);
    if (proxy) {
        connect(proxy, &ScaleDeviceProxy::targetChanged, m_hdsFirmwareUpdate, [this, proxy]() {
            m_hdsFirmwareUpdate->setScaleDevice(proxy->target());
        });
    }
}

void MainController::setBLEManager(BLEManager* bleManager)
{
    m_bleManager = bleManager;
}

MainController::MainController(QNetworkAccessManager* networkManager,
                               Settings* settings, DE1Device* device,
                               MachineState* machineState, ShotDataModel* shotDataModel,
                               ProfileStorage* profileStorage,
                               QObject* parent)
    : QObject(parent)
    , m_networkManager(networkManager)
    , m_settings(settings)
    , m_device(device)
    , m_machineState(machineState)
    , m_shotDataModel(shotDataModel)
    , m_profileStorage(profileStorage)
{
    if (m_device) {
        connect(m_device, &DE1Device::stateChanged,
                this, &MainController::refreshSteamStopState);
        connect(m_device, &DE1Device::connectedChanged,
                this, &MainController::refreshSteamStopState);
        refreshSteamStopState();
    }

    // The one place the steam-heater target is decided. Created before
    // ProfileManager because ProfileManager resolves through it too.
    m_steamHeaterPolicy = new SteamHeaterPolicy(m_settings, this);
    connect(this, &MainController::activeRecipeChanged, this, [this] {
        m_steamHeaterPolicy->setActiveRecipe(m_recipeWiring.activeRecipe());
    });
    connect(m_steamHeaterPolicy, &SteamHeaterPolicy::resolvedChanged,
            this, &MainController::steamHeaterStateChanged);

    // Reconcile before the settings sender below can resend the previous
    // drink's pitcher when recipe control is enabled.
    connect(m_settings->brew(), &SettingsBrew::letRecipeDecideChanged,
            this, &MainController::reconcileRecipeHeaterOff);

    // Re-announce the resolved heater state whenever any of its inputs move, so
    // the steam readouts can bind to it, AND push the new target to the machine.
    // Every one of these can flip the answer: the two settings, the transient
    // flag, and which pitcher is effective.
    //
    // The push belongs HERE, on the change, not at each writer, so MCP, the web
    // UI, a settings import and QML all reach the machine without having to
    // remember applySteamSettings(). The BLE layer dedups an unchanged payload,
    // so redundant pushes cost nothing on the wire.
    for (auto signal : {&SettingsBrew::keepWarmWhenIdleChanged,
                        &SettingsBrew::letRecipeDecideChanged,
                        &SettingsBrew::steamDisabledChanged,
                        &SettingsBrew::selectedSteamPitcherChanged,
                        &SettingsBrew::steamPitcherPresetsChanged,
                        &SettingsBrew::steamTemperatureChanged}) {
        connect(m_settings->brew(), signal, this, &MainController::steamHeaterStateChanged);
        connect(m_settings->brew(), signal, this, [this]() {
            // Not while a recipe is mid-apply: activation writes several of
            // these in sequence and ends with its own send, so the intermediate
            // states are noise.
            if (!m_applyingRecipe)
                sendMachineSettings(QStringLiteral("steam-setting-changed"));
        });
    }

    m_profileManager = new ProfileManager(m_settings, m_device, m_machineState, m_profileStorage,
                                          m_steamHeaterPolicy, this);

    m_preparation = new PreparationController(m_settings, m_machineState, this);
    m_steamPageEditor = new SteamPageEditor(m_settings ? m_settings->brew() : nullptr,
                                           m_machineState, this);
    connect(m_steamPageEditor, &SteamPageEditor::steamFlowCommitRequested,
            this, &MainController::setSteamFlowImmediate);
    connect(m_steamPageEditor, &SteamPageEditor::steamTemperatureCommitRequested,
            this, &MainController::setSteamTemperatureImmediate);
    connect(m_preparation, &PreparationController::applySteamSettingsRequested,
            this, &MainController::applySteamSettings);
    connect(m_preparation, &PreparationController::steamTimeoutImmediateRequested,
            this, &MainController::setSteamTimeoutImmediate);
    connect(m_preparation, &PreparationController::steamSessionEndedRequested,
            this, &MainController::releaseSteamEventPermission);

    m_steamAutoFlush = new SteamAutoFlushController(m_settings ? m_settings->brew() : nullptr,
                                                    m_device, m_machineState, this);
    m_drinkSequence = new DrinkSequenceController(m_device, m_machineState,
                                                  [this] { return activeRecipe(); }, this);
    m_drinkSequence->setEspressoOperationProvider([this] { return m_espressoOperationId; });
    m_recipeWater = new RecipeWaterController(m_settings, m_device, m_machineState, m_drinkSequence,
        [this] { applyHotWaterSettings(); }, this, [this] { deactivateRecipe(); });
    m_device->setHotWaterStartGuard([this] { return recipeWaterStartError(); });
    connect(this, &MainController::activeRecipeChanged, this, [this] {
        QMetaObject::invokeMethod(this, [this] { refreshRecipeWater(); }, Qt::QueuedConnection);
    });
    connect(m_profileManager, &ProfileManager::targetWeightChanged, this,
            [this] { refreshRecipeWater(true); });
    connect(m_drinkSequence, &DrinkSequenceController::waterEspressoAssociated, this,
            [this](qint64 operation, const QString& waterSpec) {
        m_waterResultJoin.expect(operation);
        const auto spec = m_recipeWater->historySnapshot();
        m_shotReviewBaselines.associateWater(operation, spec.isEmpty() ? waterSpec : compactJson(spec));
    });
    connect(m_drinkSequence, &DrinkSequenceController::waterResultReady, this,
            [this](qint64 operation, const QVariantMap& result) {
        persistWaterResult(m_waterResultJoin.result(operation, m_recipeWater->waterResult(operation, result)));
    });
    connect(m_drinkSequence, &DrinkSequenceController::pendingStepChanged,
            this, &MainController::pendingDrinkStepChanged);
    connect(m_drinkSequence, &DrinkSequenceController::activeChanged,
            this, &MainController::drinkSequenceActiveChanged);
    connect(m_steamAutoFlush, &SteamAutoFlushController::remainingSecondsChanged,
            this, &MainController::steamAutoFlushCountdownChanged);
    connect(m_steamAutoFlush, &SteamAutoFlushController::expired, this, [this] {
        if (!m_steamAutoFlush || !m_steamAutoFlush->isPuffing())
            return;

        DIAG_DEBUG(STEAM, "MainController")
            << "Steam auto-flush elapsed; releasing event permission and requesting Idle";
        releaseSteamEventPermission();
        // Revalidate after releasing permission: do not send a stale Idle if the
        // machine moved into another operation while the heater policy resolved.
        if (m_steamAutoFlush && m_steamAutoFlush->isPuffing())
            m_device->requestIdle();
    });

    m_liveSteamCoach = new LiveSteamCoach(m_machineState, m_settings, this);
    connect(m_preparation, &PreparationState::changed, this, [this] {
        if (m_liveSteamCoach && m_preparation)
            m_liveSteamCoach->setDurationMilkDerived(m_preparation->steamTimeoutScaled());
    });
    m_liveSteamCoach->setDurationMilkDerived(m_preparation->steamTimeoutScaled());

    if (m_device) {
        connect(m_device, &DE1Device::shotSampleReceived,
                this, &MainController::onShotSampleReceived);

        // BleTransport's FIFO queue guarantees these writes follow the device's
        // initial (hardcoded) settings.
        connect(m_device, &DE1Device::initialSettingsComplete,
                this, &MainController::applyAllSettings);

        // Fires on every SHOT_SETTINGS indication (subscribed in
        // BleTransport::subscribeAll()) and on its one-time read at connect.
        connect(m_device, &DE1Device::shotSettingsReported,
                this, &MainController::onShotSettingsReported);
    }
    if (m_settings && m_device) {
        connect(m_device, &DE1Device::milkProbeChanged,
                this, &MainController::applySteamSettings);
        connect(m_settings->brew(), &SettingsBrew::milkTargetCChanged,
                this, &MainController::applySteamSettings);
        connect(m_settings->app(), &SettingsApp::waterRefillPointChanged,
                this, &MainController::applyWaterRefillLevel);
    }

    // Kit state also gates the effective refill level (see applyWaterRefillLevel), so
    // re-send the refill level on those transitions too.
    if (m_settings && m_device) {
        connect(m_settings->app(), &SettingsApp::refillKitOverrideChanged,
                this, &MainController::applyRefillKitOverride);
        connect(m_settings->app(), &SettingsApp::refillKitOverrideChanged,
                this, &MainController::applyWaterRefillLevel);
        connect(m_device, &DE1Device::refillKitDetectedChanged,
                this, &MainController::applyRefillKitOverride);
        connect(m_device, &DE1Device::refillKitDetectedChanged,
                this, &MainController::applyWaterRefillLevel);
    }

    if (m_settings && m_device) {
        connect(m_settings->calibration(), &SettingsCalibration::flowCalibrationMultiplierChanged,
                this, &MainController::applyFlowCalibration);
        connect(m_settings->calibration(), &SettingsCalibration::autoFlowCalibrationChanged,
                this, &MainController::applyFlowCalibration);
        connect(m_settings->calibration(), &SettingsCalibration::perProfileFlowCalibrationChanged,
                this, &MainController::applyFlowCalibration);
    }
    // Debounced to avoid a BLE flood.
    m_heaterTweaksTimer.setSingleShot(true);
    m_heaterTweaksTimer.setInterval(300);
    connect(&m_heaterTweaksTimer, &QTimer::timeout, this, &MainController::applyHeaterTweaks);

    if (m_settings && m_device) {
        auto startHeaterTimer = [this]() { m_heaterTweaksTimer.start(); };
        auto* hw = m_settings->hardware();
        connect(hw, &SettingsHardware::heaterIdleTempChanged, this, startHeaterTimer);
        connect(hw, &SettingsHardware::heaterWarmupFlowChanged, this, startHeaterTimer);
        connect(hw, &SettingsHardware::heaterTestFlowChanged, this, startHeaterTimer);
        connect(hw, &SettingsHardware::heaterWarmupTimeoutChanged, this, startHeaterTimer);
        connect(hw, &SettingsHardware::hotWaterFlowRateChanged, this, startHeaterTimer);
        connect(hw, &SettingsHardware::steamTwoTapStopChanged, this, startHeaterTimer);
        connect(hw, &SettingsHardware::fanThresholdChanged, this, startHeaterTimer);
    }
    if (m_machineState) {
        const auto reviewOperationKind = [this] {
            using Phase = MachineState::Phase;
            switch (m_machineState->phase()) {
            case Phase::EspressoPreheating: case Phase::Preinfusion:
            case Phase::Pouring: case Phase::Ending: return 1;
            case Phase::Steaming: return 2;
            case Phase::HotWater: return 3;
            case Phase::Flushing: return 4;
            case Phase::Descaling: return 5;
            case Phase::Cleaning: return 6;
            case Phase::Transport: return 7;
            case Phase::PistonPurge: return 8;
            default: return 0;
            }
        };
        m_reviewOperationKind = reviewOperationKind();
        connect(m_machineState, &MachineState::phaseChanged, this, [this, reviewOperationKind] {
            const int kind = reviewOperationKind();
            if ((kind != 0 && kind != m_reviewOperationKind)
                || m_machineState->phase() == MachineState::Phase::Disconnected) {
                ++m_reviewOperationGeneration;
                emit reviewOperationGenerationChanged();
            }
            m_reviewOperationKind = kind;
        });
        connect(m_machineState, &MachineState::espressoCycleStarted,
                this, &MainController::onEspressoCycleStarted);
        // Capture both edges before their deferred presentation signals. Each
        // queued event then carries the operation/phase that actually started
        // or ended, even if another BLE update arrives first.
        connect(m_machineState, &MachineState::shotFlowStarted, this,
                [this](int phase) {
            const bool espressoFlow = phase == static_cast<int>(MachineState::Phase::Preinfusion)
                || phase == static_cast<int>(MachineState::Phase::Pouring);
            m_startedFlows.enqueue({espressoFlow ? m_espressoOperationId : 0, phase});
        });
        connect(m_machineState, &MachineState::shotFlowEnded, this,
                [this](bool espressoFlow) {
            EndedEspressoOperation ended;
            if (espressoFlow && m_extractionStarted && m_espressoOperationId > 0)
                ended.operationId = m_espressoOperationId;
            ended.stopReason = shotStopReasonForPresentation();
            // Queue placeholders for non-espresso flows too: timing receives
            // every shotEnded signal and the corresponding FIFO must stay
            // aligned across mixed machine operations.
            m_endedEspressoOperations.enqueue(ended);
        });
        // shotEnded -> onShotEnded is NOT connected here: main.cpp connects
        // ShotTimingController::shotProcessingReady instead, so processing waits for SAW settling.
        // Move the already-latched token into the processing queue before
        // ShotTimingController handles the same direct signal. SAW completion
        // can be delayed until a later shot starts, so these queues preserve
        // the identity independently of the current operation.
        connect(m_machineState, &MachineState::shotStarted, this, [this] {
            StartedFlow started;
            if (!m_startedFlows.isEmpty())
                started = m_startedFlows.dequeue();
            else if (m_machineState)
                started.phase = static_cast<int>(m_machineState->phase());
            emit shotFlowStartedForOperation(started.operationId, started.phase);
        });
        connect(m_machineState, &MachineState::shotEnded, this, [this] {
            EndedEspressoOperation ended;
            if (!m_endedEspressoOperations.isEmpty()) {
                ended = m_endedEspressoOperations.dequeue();
            } else {
                ended.stopReason = shotStopReasonForPresentation();
            }
            // `shotProcessingReady` is emitted once per deferred shotEnded.
            // Keep a matching placeholder for non-espresso flow so later
            // completion callbacks cannot consume a different cycle's token.
            m_processingEspressoOperations.enqueue(ended);
            emit shotFlowEndedForOperation(ended.operationId, ended.stopReason);
        });
        // Clear any pre-tare weight samples when tare completes (race condition fix)
        connect(m_machineState, &MachineState::tareCompleted, this, [this]() {
            if (m_shotDataModel) {
                m_shotDataModel->clearWeightData();
            }
        });

        connect(m_machineState, &MachineState::phaseChanged, this, [this]() {
            auto phase = m_machineState->phase();
            const int previousPhase = m_lastPhaseForSteam;
            m_lastPhaseForSteam = static_cast<int>(phase);

            const bool dormant = phase == MachineState::Phase::Sleep
                              || phase == MachineState::Phase::Disconnected;
            if (dormant) {
                // A descale hold outranks this: its wait for the boiler to cool to 60 °C
                // routinely spans an auto-sleep, and clearing the veto here (then
                // re-asserting on wake, below) would put the boiler back on heat.
                if (m_settings && m_settings->brew()->steamDisabled() && !m_descaleHeaterHold) {
                    DIAG_DEBUG(APP, "MainController") << "Machine entering" << m_machineState->phaseString() << "- clearing temporary steamDisabled flag";
                    m_settings->brew()->setSteamDisabled(false);
                }
                // Event permission is for the steam session in front of you; it
                // does not survive a sleep or a disconnect.
                if (m_steamHeaterPolicy) {
                    m_steamHeaterPolicy->setEventPermission(false);
                    m_steamHeaterPolicy->resetShotDelay();
                }
            }

            // Coming BACK from dormant — waking, or connecting for the first
            // time this run — re-assert the resolved target. The block above
            // clears the transient veto and sends nothing, so without this the
            // machine keeps whatever it was last told (e.g. 0 from a persisted
            // steamDisabled).
            //
            // "Never seen a phase yet" (-1) counts as dormant: that is STARTUP,
            // and nothing else pushes ShotSettings when a machine first becomes
            // live — the profile upload runs before the device is connected, so
            // its write is dropped.
            const bool wasDormant = previousPhase < 0
                                 || previousPhase == static_cast<int>(MachineState::Phase::Sleep)
                                 || previousPhase == static_cast<int>(MachineState::Phase::Disconnected);
            if (wasDormant && !dormant)
                sendMachineSettings(QStringLiteral("wake-steam-reassert"));


            if (previousPhase == static_cast<int>(MachineState::Phase::Flushing)
                && phase != MachineState::Phase::Flushing && m_flushSecondsBeforeBump >= 0.0) {
                // Same resting value FlushPage applies on every open, so a GHC-started
                // flush does not inherit this flush's -5/+5.
                const QVariantMap preset = m_settings->brew()->getFlushPreset(
                    m_settings->brew()->selectedFlushPreset());
                const double restored = preset.isEmpty() ? m_flushSecondsBeforeBump
                                                         : preset.value(QStringLiteral("seconds")).toDouble();
                m_flushSecondsBeforeBump = -1.0;
                DIAG_INFO(SHOT, "MainController").noquote() << "flush ended: flushSeconds"
                                  << m_settings->brew()->flushSeconds() << "->" << restored
                                  << "s (mid-flush adjustment discarded)";
                m_settings->brew()->setFlushSeconds(restored);
                applyFlushSettings();
            }

            // Steam session ended — run post-session analysis. m_steamStartTimeMs
            // is only set when isFlowing() was true (Steaming/Pouring substates),
            // so this fires after all flowing samples have been collected even
            // though the Steaming phase persists through Puffing/Ending substates.
            if (phase != MachineState::Phase::Steaming && m_steamStartTimeMs > 0) {
                if (m_steamHealthTracker && m_steamDataModel) {
                    m_steamHealthTracker->onSessionComplete(
                        m_steamDataModel,
                        m_settings->brew()->steamFlow(),
                        static_cast<int>(m_settings->brew()->steamTemperature()));
                }
                m_steamStartTimeMs = 0;
                if (m_steamHealthTracker) {
                    m_steamHealthTracker->endSession();
                    m_steamHealthTracker->resetSession();
                }
            }
        });
    }
    m_visualizer = new VisualizerUploader(m_networkManager, m_settings, this);
    m_visualizer->setDevice(m_device);
    m_visualizerImporter = new VisualizerImporter(m_networkManager, this, m_settings, this);
    m_beanbase = new BeanBaseClient(m_networkManager, this);
    m_communitySettings = new CommunitySettingsClient(m_networkManager, m_settings, this);
    m_decentAccount = new DecentAccount(m_networkManager, m_settings->decent(), this);

    m_shotHistory = new ShotHistoryStorage(this);
    m_shotHistory->initialize();
    // No emit: QML bindings haven't been created yet.
    m_lastSavedShotId = m_shotHistory->lastSavedShotId();
    m_shotReviewBaselines = ShotReviewBaselines(m_lastSavedShotId);
    connect(m_shotHistory, &QObject::destroyed, this, [this]() { m_savingShot = false; });

    m_decentUploader = new DecentShotUploader(m_networkManager, m_decentAccount, m_shotHistory, this);
    m_decentUploader->setMachineIdentityProvider([this]() {
        DecentMachineIdentity id;
        if (!m_device || !m_device->isConnected()) return id;
        id.serialNumber = m_device->serialNumber();
        if (m_device->reportsNoSerialNumber()) {
            id.serialNumber = m_decentAccount->serialForUnreportedMachine(m_device->machineModel());
            id.serialUnreported = id.serialNumber.isEmpty();
        }
        if (m_device->firmwareBuildNumber() > 0) id.firmwareVersion = QString::number(m_device->firmwareBuildNumber());
        id.model = MachineModels::name(m_device->machineModel());
        return id;
    });
    m_decentUploader->setMinDurationProvider([this]() { return m_settings->upload()->minDuration(); });
    m_visualizer->setStorage(m_shotHistory);
    m_shotUploads = new ShotUploads(m_settings->upload(), m_shotHistory, {m_visualizer, m_decentUploader}, this);
    if (m_device) {   // Decent's first uploads wait for the machine's serial
        connect(m_device, &DE1Device::connectedChanged, m_shotUploads, &ShotUploads::readinessChanged);
        connect(m_device, &DE1Device::serialNumberChanged, m_shotUploads, &ShotUploads::readinessChanged);
        // or, for a DE1 that reports none, for the account to settle one.
        connect(m_decentAccount, &DecentAccount::machinesChanged, m_shotUploads, &ShotUploads::readinessChanged);
        const auto noteUnreportedSerial = [this]() {
            if (m_device->isConnected() && m_device->reportsNoSerialNumber())
                m_decentAccount->machineReportsNoSerial(m_device->machineModel());
        };
        connect(m_device, &DE1Device::serialNumberChanged, m_decentAccount, noteUnreportedSerial);
        connect(m_decentAccount, &DecentAccount::machinesChanged, m_decentAccount, noteUnreportedSerial);
    }
    if (m_machineState) {
        const auto operating = [this]() {
            m_shotUploads->setMachineOperating(m_machineState->isOperating());
            BleGattQueue::instance().setMachineOperating(m_machineState->isOperating());
        };
        connect(m_machineState, &MachineState::phaseChanged, m_shotUploads, operating);
        operating();
    }
    // A destination switched on or off, or signed in or out, changes what it is
    // missing, and one back on picks up a run it could not resume at startup.
    for (auto changed : {&ShotUploads::refreshMissing, &ShotUploads::resumeMissingRuns}) {
        connect(m_settings->visualizer(), &SettingsVisualizer::visualizerActiveChanged, m_shotUploads, changed);
        connect(m_settings->decent(), &SettingsDecent::activeChanged, m_shotUploads, changed);
    }
    // An Upload missing shots run a restart interrupted resumes once the history is readable.
    if (m_shotHistory->isReady())
        m_shotUploads->resumeMissingRuns();
    connect(m_shotHistory, &ShotHistoryStorage::readyChanged, m_shotUploads, [this]() {
        if (m_shotHistory->isReady()) m_shotUploads->resumeMissingRuns();
    });

    // profile-usage-history: refreshed at startup and after every shot save.
    connect(m_shotHistory, &ShotHistoryStorage::profileUsageReady,
            m_profileManager, &ProfileManager::setProfileUsage);
    connect(m_shotHistory, &ShotHistoryStorage::shotSaved, this, [this](qint64) {
        m_shotHistory->requestProfileUsage();
    });
    m_shotHistory->requestProfileUsage();

    // coffee_bags is created by m_shotHistory->initialize() above.
    m_bagStorage = new CoffeeBagStorage(this);
    m_bagStorage->initialize(m_shotHistory->databasePath());
    m_settings->dye()->setBagStorage(m_bagStorage);

    // Its tables are created by m_shotHistory->initialize() above.
    m_equipmentStorage = new EquipmentStorage(this);
    m_equipmentStorage->initialize(m_shotHistory->databasePath());
    m_settings->dye()->setEquipmentStorage(m_equipmentStorage);


    // Wired BEFORE the clearBrewOverrides connection below on purpose: the
    // deactivate-on-bag-swap watcher inside must see the swap first, so the
    // override reset that follows a bag change cannot be stamped onto a
    // recipe the user is in the act of leaving (add-recipes).
    m_recipeStorage = new RecipeStorage(this);
    m_recipeStorage->setProfileBrewSnapshotProvider([this] {
        return m_profileManager->recipeBrewDefaultsSnapshot();
    });
    m_recipeStorage->initialize(m_shotHistory->databasePath());
    // The deferred temp-offset conversion must be queued on the FIFO recipe
    // worker BEFORE setupRecipeConnections(), whose tail enqueues the startup
    // active-recipe restore read, so that read sees converted values (else the
    // designed temperature shows as a phantom override for a session).
    // ProfileManager scanned its catalog in its constructor, so the
    // title→temperature snapshot is ready.
    requestRecipeTempOffsetConversion();
    setupRecipeConnections();

    // Switching beans resets the brew overrides to the baseline — a new coffee
    // starts from the profile + bean, or from a recipe that stays active (a
    // finished bag's recipe moving to its successor, a recipe with no bean),
    // not the previous coffee's manual tweaks (the bag's own dose is applied by
    // SettingsDye when the bag loads). Loading a favorite or historical shot
    // is NOT affected: applyLoadedShotMetadata re-applies that shot's saved
    // overrides AFTER the bag change (this is a synchronous direct
    // connection), so the loaded settings win.
    connect(m_settings->dye(), &SettingsDye::activeBagIdChanged, this, [this]() {
        if (!m_profileManager || m_applyingShotReview)
            return;
        // Mid-activation the cached recipe is still the one being left.
        m_profileManager->clearBrewOverrides(m_applyingRecipe
            ? m_profileManager->profileTargetTemperature() : activeBaselineTemperatureC());
    });

    // A bean switch carries the bag's yield spec; a same-bag reload, an
    // Update Bag write and a keep-fields load (historical/favorite shot,
    // recipe activation) do not (#1960). A switch's
    // clear-to-profile reset has already run, so a bag with a saved anchor
    // re-establishes it (idle brew-settings widget turns yellow); a bag whose
    // mode is "none" leaves the brew at the profile default the clear set.
    //
    // This walks the FULL ladder (recipe -> bag -> profile) rather than just
    // vetoing the bag while a recipe is active: the activeBagIdChanged clear
    // above has already wiped the session anchor, so whatever this handler
    // declines to arm is gone, and targetWeight() would drop to the profile
    // while every surface still renders the recipe's ratio.
    //
    // A bean-linked recipe deactivates on the bag change before this fires,
    // so it lands in the no-recipe branch. The recipe branches serve a recipe
    // with NO bean link, and the spec's "recipe mode none falls through to the
    // bag" rung.
    connect(m_settings->dye(), &SettingsDye::activeBagYieldSpecApplied, this,
            [this](double value, const QString& mode) {
        if (!m_settings || !m_settings->brew())
            return;
        if (m_settings->dye()->activeRecipeId() >= 0) {
            if (m_recipeWiring.activeRecipe().isEmpty()) {
                // A recipe is active BY ID but its row hasn't arrived yet:
                // STARTUP, where the bag's async read is enqueued before the
                // recipe's. Nothing has cleared the session anchor — restored
                // from settings, it already IS the recipe's — so arming the
                // bag's would demote a ratio recipe to its bean's grams on
                // every launch. The recipe's own load path owns re-seeding.
                return;
            }
            const QString recipeMode =
                YieldSpec::normalizedMode(m_recipeWiring.activeRecipe().value("yieldMode").toString());
            const double recipeValue = m_recipeWiring.activeRecipe().value("yieldValue").toDouble();
            if (YieldSpec::isSet(recipeMode) && recipeValue > 0) {
                // Recipe outranks bag — re-arm the RECIPE's own anchor, which
                // the bag-switch clear just wiped.
                m_settings->brew()->setBrewYieldAnchor(recipeValue, recipeMode);
                return;
            }
            // The recipe designs no yield: the ladder falls through to the
            // bag rung below, exactly as with no recipe active.
        }
        // An anchor already standing wins: at launch it was restored from
        // settings and nothing cleared it (a switch clears first, so a switch
        // always lands here empty). The bag's spec fills an empty session; it
        // never replaces one (#1960 across a relaunch).
        if (m_settings->brew()->hasBrewYieldOverride())
            return;
        if (value > 0 && mode != QLatin1String("none"))
            m_settings->brew()->setBrewYieldAnchor(value, mode);
    });

    // Coffee Management sync needs the local DB to read the uploaded shot's
    // bag and persist the remote ids back onto it.
    m_visualizer->setLocalDbPath(m_shotHistory->databasePath());

    // Gated on the SAME toggle as shot metadata updates (bag sync follows shot
    // sync). Create/link rides the post-upload sync chain instead.
    connect(m_bagStorage, &CoffeeBagStorage::bagVisualizerFieldsChanged, this,
            [this](qint64 bagId) {
        if (m_visualizer && m_settings && m_settings->visualizer()->visualizerActive()
            && m_settings->upload()->autoUpdate())
            m_visualizer->updateBagOnVisualizer(bagId);
    });

    // Here, independent of any UI page (persist-visualizer-id-in-controller).
    connect(m_visualizer, &VisualizerUploader::uploadSucceededForShot, this,
            [this](qint64 dbShotId, const QString& visualizerId, const QString& url, qint64 seq, qint64 valuesId) {
        if (dbShotId <= 0 || visualizerId.isEmpty()) {
            DIAG_WARN(VISUALIZER, "MainController") << "upload succeeded but no local shot id"
                          " to link (dbShotId=" << dbShotId << ")";
            return;
        }
        if (m_shotHistory && m_shotHistory->isReady())
            m_shotHistory->requestUpdateVisualizerInfo(dbShotId, visualizerId, url, seq, valuesId);
    });

    // Edits made on visualizer.coffee come back: a pass now, every 30 minutes,
    // and as soon as an account is connected.
    m_visualizerSync = new VisualizerShotSync(m_visualizer, m_shotHistory, m_bagStorage, m_beanbase,
                                              m_networkManager, m_settings, this);
    m_visualizerSync->start();
    connect(m_visualizer, &VisualizerUploader::accountConnectFinished, this,
            [this](AccountLink::Error error) {
        if (error == AccountLink::Error::None)
            m_visualizerSync->start();
    });

    // The bean-repair queue's result handler: connected ONCE here, because
    // processVisualizerBeanRepair can run many times a session (startup, and
    // every bag inventory change).
    connect(m_shotHistory, &ShotHistoryStorage::pendingBeanRepairsReady, this,
            [this](bool ok, const QVector<BeanRepair>& repairs) {
        if (!ok) {
            // NOT the same as an empty queue: the read failed, so shots that
            // need repairing may be sitting there unseen.
            DIAG_WARN(STORAGE, "MainController") << "Visualizer bean-repair queue could not be read "
                          "- no repair this session";
            return;
        }
        // Handed over even when empty: repairShotBeans clears its
        // dropped-snapshot flag for any snapshot it accepts, and stays silent on
        // an empty one, so this is what stops a re-drain answering itself.
        if (m_visualizer)
            m_visualizer->repairShotBeans(repairs);
    });

    // A shot the server confirmed needs nothing (repaired, already right, or
    // deleted there) leaves the queue for good.
    connect(m_visualizer, &VisualizerUploader::beanRepairSettled, this, [this](qint64 shotId) {
        if (m_shotHistory)
            m_shotHistory->clearBeanRepairPending(shotId);
    });

    // A pass ignores re-entry while it runs, so a bag unlinked mid-pass leaves
    // its shots flagged but unseen by the snapshot already draining; re-drain on
    // completion. Terminates because repairShotBeans emits nothing for an empty
    // snapshot AND clears the flag it is gated on.
    connect(m_visualizer, &VisualizerUploader::beanRepairFinished, this, [this](int, bool) {
        if (m_visualizer && m_visualizer->beanRepairMissedWork())
            processVisualizerBeanRepair();
    });

    // Drain the Visualizer bean-repair queue: the shots whose bag was unlinked
    // from a borrowed canonical record. There is no index on the flag, so this
    // is a full scan of `shots` — it runs on the serial DB worker, never the
    // main thread, and the empty-queue case (the normal one) ends there.
    processVisualizerBeanRepair();

    // A bag edited into (or out of) a borrowed link queues its shots, so drain
    // again when the inventory changes rather than waiting for the next launch.
    connect(m_bagStorage, &CoffeeBagStorage::bagsChanged, this,
            [this]() { processVisualizerBeanRepair(); });

    m_shotImporter = new ShotImporter(m_shotHistory, this);

    m_profileConverter = new ProfileConverter(this);

    m_profileImporter = new ProfileImporter(this, settings, this);

    m_shotComparison = new ShotComparisonModel(this);
    m_shotComparison->setStorage(m_shotHistory);

    m_shotDebugLogger = new ShotDebugLogger(this);
    m_shotServer = new ShotServer(m_shotHistory, m_device, this);
    m_shotServer->setSettings(m_settings);
    m_shotServer->setProfileStorage(m_profileStorage);
    if (m_settings) {
        m_shotServer->setPort(m_settings->network()->shotServerPort());

        if (m_settings->network()->shotServerEnabled()) {
            m_shotServer->start();
        }

        connect(m_settings->network(), &SettingsNetwork::shotServerEnabledChanged, this, [this]() {
            if (m_settings->network()->shotServerEnabled()) {
                m_shotServer->start();
            } else {
                m_shotServer->stop();
            }
        });
        connect(m_settings->network(), &SettingsNetwork::shotServerPortChanged, this, [this]() {
            bool wasRunning = m_shotServer->isRunning();
            if (wasRunning) {
                m_shotServer->stop();
            }
            m_shotServer->setPort(m_settings->network()->shotServerPort());
            if (wasRunning) {
                m_shotServer->start();
            }
        });
        connect(m_settings->network(), &SettingsNetwork::webSecurityEnabledChanged, this, [this]() {
            bool wasRunning = m_shotServer->isRunning();
            if (wasRunning) {
                m_shotServer->stop();
            }
            if (wasRunning || m_settings->network()->shotServerEnabled()) {
                m_shotServer->start();
            }
        });
    }

    m_shotServer->setMachineState(m_machineState);
    // MainController for the recipes/bags/equipment web surfaces (add-recipes)
    m_shotServer->setMainController(this);

    m_mqttClient = new MqttClient(m_device, m_machineState, m_settings, m_settings->mqtt(), this);
    m_mqttClient->setMainController(this);

    connect(m_mqttClient, &MqttClient::profileSelectRequested, this, [this](const QString& profileName) {
        DIAG_DEBUG(NETWORK, "MainController") << "MQTT profile selection requested:" << profileName;
        m_profileManager->loadProfile(profileName);
    });

    connect(m_profileManager, &ProfileManager::currentProfileChanged, this, [this]() {
        if (m_mqttClient) {
            m_mqttClient->setCurrentProfile(m_profileManager->currentProfile().title());
            // Settings::currentProfile() stores the filename (set in loadProfile)
            if (m_settings) {
                m_mqttClient->setCurrentProfileFilename(m_settings->app()->currentProfile());
            }
        }
    });

    connect(m_mqttClient, &MqttClient::steamOnRequested, this, [this]() {
        startSteamHeating(QStringLiteral("mqtt-steam-on"));
    });
    connect(m_mqttClient, &MqttClient::steamOffRequested, this, [this]() {
        turnOffSteamHeater();
    });

    // Remote stop (MqttClient only emits it in a beverage/rinse phase). Same calls as the
    // app's own Stop buttons: requestIdle() for steam (stop + purge, the single-tap
    // SteamPage path), stopOperation() otherwise, with "manual" recorded for an espresso
    // the way EspressoPage.stopAndGoBack() does.
    connect(m_mqttClient, &MqttClient::stopRequested, this, [this]() {
        if (!m_device)
            return;
        using Phase = MachineState::Phase;
        const Phase phase = m_machineState ? m_machineState->phase() : Phase::Disconnected;
        if (phase == Phase::Steaming) {
            m_device->requestIdle();
            return;
        }
        if (MachineState::isEspressoPhase(phase))
            reportShotStopReason(QStringLiteral("manual"));
        m_device->stopOperation();
    });

    // Profile picked by title in the Home Assistant select.
    connect(m_mqttClient, &MqttClient::profileTitleSelectRequested, this, [this](const QString& title) {
        const QString filename = m_profileManager->findProfileByTitle(title);
        if (filename.isEmpty()) {
            DIAG_WARN(NETWORK, "MainController") << "MQTT profile select: no profile titled" << title;
            return;
        }
        m_profileManager->loadProfile(filename);
    });
    // In the profile page's "Recently used" order, which moves with the profile list,
    // the current profile and every saved shot.
    auto pushProfileTitles = [this]() {
        m_mqttClient->setProfileTitles(
            m_profileManager->titlesByRecentUse(m_profileManager->baseProfileName()));
    };
    pushProfileTitles();
    connect(m_profileManager, &ProfileManager::profilesChanged, m_mqttClient, pushProfileTitles);
    connect(m_profileManager, &ProfileManager::profileUsageChanged, m_mqttClient, pushProfileTitles);
    connect(m_profileManager, &ProfileManager::currentProfileChanged, m_mqttClient, pushProfileTitles);

    // Recipe select: the non-archived recipes. inventoryReady is a broadcast, but every
    // answer is the same full list, so whoever asked, it is the right one.
    connect(m_recipeStorage, &RecipeStorage::inventoryReady, m_mqttClient,
            [this](const QVariantList& recipes) {
                m_mqttRecipeIds.clear();
                QStringList names;
                for (const QVariant& r : recipes) {
                    const QVariantMap recipe = r.toMap();
                    const QString name = recipe.value("name").toString();
                    names << name;
                    m_mqttRecipeIds.insert(name, recipe.value("id").toLongLong());
                }
                m_mqttClient->setRecipeTitles(names);
            });
    connect(m_recipeStorage, &RecipeStorage::recipesChanged, m_recipeStorage, &RecipeStorage::requestInventory);
    connect(m_shotHistory, &ShotHistoryStorage::importedDatabaseChanged,
            m_recipeStorage, &RecipeStorage::recipesChanged);
    connect(m_shotHistory, &ShotHistoryStorage::importedDatabaseChanged,
            m_bagStorage, &CoffeeBagStorage::bagsChanged);
    connect(m_shotHistory, &ShotHistoryStorage::importedDatabaseChanged,
            m_equipmentStorage, &EquipmentStorage::packagesChanged);
    connect(m_shotHistory, &ShotHistoryStorage::priorShotCurvesReady, this,
            [this](qint64 request, const PriorShotCurves& curves) {
        if (m_shotDataModel && request == m_priorShotRequest)
            m_shotDataModel->setPriorShot(curves);
    });
    connect(m_settings->graph(), &SettingsGraph::priorShotChanged, this, &MainController::loadPriorShot);
    // Not before the startup migrations are done: ShotHistoryStorage reports ready only then.
    if (m_shotHistory->isReady())
        m_recipeStorage->requestInventory();
    connect(m_shotHistory, &ShotHistoryStorage::readyChanged, m_recipeStorage, [this]() {
        if (m_shotHistory->isReady())
            m_recipeStorage->requestInventory();
    });
    connect(this, &MainController::activeRecipeChanged, m_mqttClient, [this]() {
        m_mqttClient->setActiveRecipe(m_recipeWiring.activeRecipe().value("name").toString());
    });
    connect(m_mqttClient, &MqttClient::recipeTitleSelectRequested, this, [this](const QString& name) {
        const qint64 id = m_mqttRecipeIds.value(name, 0);
        if (id <= 0) {
            DIAG_WARN(NETWORK, "MainController") << "MQTT recipe select: no recipe named" << name;
            return;
        }
        activateRecipe(id);
    });

    // Shot events.
    connect(m_machineState, &MachineState::espressoCycleStarted, m_mqttClient, [this]() {
        m_mqttClient->onEspressoCycleStarted(
            Profile::isMaintenanceBeverageType(m_profileManager->currentProfile().beverageType()));
    });
    connect(this, &MainController::shotDiscarded, m_mqttClient, [this]() { m_mqttClient->onShotNotSaved(); });
    connect(this, &MainController::shotAbortedNoScale, m_mqttClient, &MqttClient::onShotNotSaved);

    // Last-shot summary: read the saved row back so dose and profile are what history holds.
    // shotReady and mostRecentShotIdReady are broadcasts — answer only our own requests.
    connect(this, &MainController::shotPersisted, m_mqttClient,
            [this](qint64 shotId, double durationSec, double yieldG) {
                m_mqttClient->onShotPersisted(durationSec, yieldG);
                if (shotId > 0) {
                    m_mqttLastShotRequestId = shotId;
                    m_shotHistory->requestShot(shotId);
                }
            });
    connect(m_mqttClient, &MqttClient::lastShotRequested, this, [this]() {
        m_mqttWantsMostRecentShot = true;
        m_shotHistory->requestMostRecentShotId();
    });
    connect(m_shotHistory, &ShotHistoryStorage::mostRecentShotIdReady, this, [this](qint64 shotId) {
        if (!m_mqttWantsMostRecentShot)
            return;
        m_mqttWantsMostRecentShot = false;
        if (shotId > 0) {
            m_mqttLastShotRequestId = shotId;
            m_shotHistory->requestShot(shotId);
        }
    });
    connect(m_shotHistory, &ShotHistoryStorage::shotReady, this,
            [this](qint64 shotId, const ShotProjection& shot) {
                if (shotId != m_mqttLastShotRequestId || shot.id == 0)
                    return;
                m_mqttLastShotRequestId = 0;
                MqttClient::LastShot last;
                last.startEpochSec = shot.timestamp;
                last.durationSec = shot.durationSec;
                last.doseG = shot.doseWeightG;
                last.yieldG = shot.finalWeightG;
                last.profile = shot.profileName;
                m_mqttClient->setLastShot(last);
            });

    connect(m_settings->brew(), &SettingsBrew::steamDisabledChanged, m_mqttClient, &MqttClient::onSteamSettingsChanged);
    connect(m_settings->brew(), &SettingsBrew::keepWarmWhenIdleChanged, m_mqttClient, &MqttClient::onSteamSettingsChanged);
    connect(m_settings->brew(), &SettingsBrew::letRecipeDecideChanged, m_mqttClient, &MqttClient::onSteamSettingsChanged);

    // Recipe-aware brew baseline (recipe-baseline-not-override, #1485): the
    // effective baseline + real-override flags change with the active recipe, the
    // live brew overrides, and the profile's own target/temp. Relay all of those
    // into one signal so the baseline Q_PROPERTYs re-evaluate everywhere at once.
    connect(this, &MainController::activeRecipeChanged, this, &MainController::brewBaselineChanged);
    connect(m_settings->brew(), &SettingsBrew::temperatureOverrideChanged, this, &MainController::brewBaselineChanged);
    connect(m_settings->brew(), &SettingsBrew::brewOverridesChanged, this, &MainController::brewBaselineChanged);
    connect(m_profileManager, &ProfileManager::currentProfileChanged, this, &MainController::brewBaselineChanged);
    connect(m_profileManager, &ProfileManager::targetWeightChanged, this, &MainController::brewBaselineChanged);
    // The bag rung of the yield-baseline ladder: a bean switch, an Update Bag
    // write, or the keep-fields cache refresh on recipe activation all move
    // the baseline spec even with no recipe active. activeBagYieldSpecChanged
    // covers every one (activeBagYieldSpecApplied deliberately skips the
    // keep-fields path, so it is the wrong signal to hang this on).
    connect(m_settings->dye(), &SettingsDye::activeBagYieldSpecChanged, this,
            &MainController::brewBaselineChanged);
    connect(m_settings->dye(), &SettingsDye::activeBagIdChanged, this, &MainController::brewBaselineChanged);
    // yieldPersistTarget reads the id; a restored recipe dropped before its row
    // loads changes the id without activeRecipeChanged.
    connect(m_settings->dye(), &SettingsDye::activeRecipeIdChanged, this, &MainController::brewBaselineChanged);

    if (m_settings && m_settings->mqtt()->mqttEnabled() && !m_settings->mqtt()->mqttBrokerHost().isEmpty()) {
        // Deferred call ensures construction completes first.
        // MQTT connects to an external broker over TCP — no BLE dependency.
        QMetaObject::invokeMethod(this, [this]() {
            if (m_settings->mqtt()->mqttEnabled()) {
                m_mqttClient->connectToBroker();
            }
        }, Qt::QueuedConnection);
    }

    // For the decenza.coffee shot map.
    m_locationProvider = new LocationProvider(m_networkManager, this);
    m_shotReporter = new ShotReporter(m_networkManager, m_settings, m_locationProvider, this);

    m_locationProvider->startPositioning();

    if (m_settings && m_settings->value("shotmap/enabled", false).toBool()) {
        m_locationProvider->requestUpdate();
    }

    m_updateChecker = new UpdateChecker(m_networkManager, m_settings, this);
    m_hdsFirmwareUpdate = new HdsFirmwareUpdateController(m_networkManager, this);

    // The firmware catalogs refresh on the app-update checker's cadence: its
    // hourly timer and 30 s post-startup kick (gated on autoCheckUpdates and an
    // active app, compiled out on iOS; see UpdateChecker::periodicCheckTriggered())
    // plus resume (checkForSoftwareUpdates). Each controller fetches only while
    // its device is connected.
    connect(m_updateChecker, &UpdateChecker::periodicCheckTriggered,
            m_hdsFirmwareUpdate, &HdsFirmwareUpdateController::checkForUpdates);
    m_difluidFirmwareUpdate = new DiFluidFirmwareUpdateController(m_networkManager, this);
    connect(m_updateChecker, &UpdateChecker::periodicCheckTriggered,
            m_difluidFirmwareUpdate, &DiFluidFirmwareUpdateController::checkForUpdates);

    m_firmwareAssetCache = new DE1::Firmware::FirmwareAssetCache(this);
    if (m_settings) {
        m_firmwareAssetCache->setChannel(m_settings->app()->firmwareEarlyAccess()
            ? DE1::Firmware::FirmwareAssetCache::Channel::EarlyAccess
            : DE1::Firmware::FirmwareAssetCache::Channel::Stable);
        connect(m_settings->app(), &SettingsApp::firmwareEarlyAccessChanged,
                this, [this]() {
            if (!m_firmwareAssetCache) return;
            m_firmwareAssetCache->setChannel(m_settings->app()->firmwareEarlyAccess()
                ? DE1::Firmware::FirmwareAssetCache::Channel::EarlyAccess
                : DE1::Firmware::FirmwareAssetCache::Channel::Stable);
            // Re-check immediately for the new channel. dismissLingeringFailure()
            // first, so a stale Failed state from a prior check doesn't flash
            // the "Update failed" strip while the new check resolves.
            if (m_firmwareUpdater) {
                m_firmwareUpdater->dismissLingeringFailure();
                m_firmwareUpdater->checkForUpdate();
            }
        });
    }
    m_firmwareUpdater    = new FirmwareUpdater(m_device, m_firmwareAssetCache, this);
    DIAG_DEBUG(DE1, "MainController") << "MainController wired FirmwareUpdater"
             << "device=" << (m_device ? "ok" : "null")
             << "device.firmwareBuildNumber=" << (m_device ? m_device->firmwareBuildNumber() : -1);

    m_firmwareUpdater->setPreconditionProvider([this]() -> bool {
        if (!m_machineState) return true;
        using P = MachineState::Phase;
        switch (m_machineState->phase()) {
            case P::Sleep:
            case P::Idle:
            case P::Heating:
            case P::Ready:
                return true;
            default:
                return false;
        }
    });
    // firmware/lastCheckedAt persists so a daily relaunch doesn't re-check
    // on every launch.
    const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
    const qint64 lastCheckedAt = m_settings
        ? m_settings->value("firmware/lastCheckedAt", 0).toLongLong() : 0;
    const qint64 weekSec = 168LL * 3600LL;
    const qint64 sinceLast = nowSec - lastCheckedAt;
    const int startupDelayMs = (lastCheckedAt > 0 && sinceLast < weekSec)
        ? int(qMin<qint64>((weekSec - sinceLast) * 1000, INT_MAX))
        : 30 * 1000;
    QTimer::singleShot(startupDelayMs, this, [this]() {
        if (m_firmwareUpdater) m_firmwareUpdater->checkForUpdate();
        if (m_settings) m_settings->setValue(
            "firmware/lastCheckedAt", QDateTime::currentSecsSinceEpoch());
    });
    m_firmwareCheckTimer = new QTimer(this);
    m_firmwareCheckTimer->setSingleShot(false);
    m_firmwareCheckTimer->setInterval(int(weekSec * 1000LL));
    connect(m_firmwareCheckTimer, &QTimer::timeout, this, [this]() {
        if (m_firmwareUpdater) m_firmwareUpdater->checkForUpdate();
        if (m_settings) m_settings->setValue(
            "firmware/lastCheckedAt", QDateTime::currentSecsSinceEpoch());
    });
    m_firmwareCheckTimer->start();

    m_dataMigration = new DataMigrationClient(m_networkManager, this);
    m_dataMigration->setSettings(m_settings);
    m_dataMigration->setProfileStorage(m_profileStorage);
    m_dataMigration->setShotHistoryStorage(m_shotHistory);

    connect(m_profileManager, &ProfileManager::profileUploadBlocked, this, [this](const QString& phaseString, const QString& stackTrace) {
        if (m_shotDebugLogger) {
            m_shotDebugLogger->logInfo(QString("BLOCKED uploadCurrentProfile() during %1\n%2")
                .arg(phaseString)
                .arg(stackTrace));
        }
    });

    // Re-run the temp-offset conversion after any import that can land
    // legacy-source rows.
    connect(m_shotHistory, &ShotHistoryStorage::importDatabaseFinished, this,
            [this](bool success) {
        if (success)
            requestRecipeTempOffsetConversion();
    });
    // A device transfer imports profile FILES too (a failed or cancelled one may
    // already have), so rescan the catalog here, before QML's refreshProfiles(),
    // or the conversion snapshots the pre-import catalog and drops the
    // transferred recipes' temperature pins.
    connect(m_dataMigration, &DataMigrationClient::isImportingChanged, this,
            [this]() {
        if (m_dataMigration->isImporting())
            return;
        if (m_profileManager)
            m_profileManager->refreshProfiles();
        requestRecipeTempOffsetConversion();
    });
}

void MainController::checkForSoftwareUpdates(bool userInitiated) {
    if (userInitiated) {
        m_updateChecker->checkForUpdates();
    }
#if !defined(Q_OS_IOS)
    else if (m_settings->app()->autoCheckUpdates()) {
        m_updateChecker->checkForUpdates();
    } else {
        DIAG_DEBUG(APP, "MainController") << "Skipping app-update check: autoCheckUpdates is off";
    }
#else
    else {
        DIAG_DEBUG(APP, "MainController") << "Skipping app-update check: iOS updates come from the App Store";
    }
#endif
    m_hdsFirmwareUpdate->checkForUpdates();
    m_difluidFirmwareUpdate->checkForUpdates();
}

void MainController::requestRecipeTempOffsetConversion() {
    if (!m_recipeStorage || !m_profileManager)
        return;
    QHash<QString, double> tempsByTitle;
    const QList<ProfileInfo>& all = m_profileManager->allProfiles();
    tempsByTitle.reserve(all.size());
    for (const ProfileInfo& info : all) {
        if (info.espressoTemperature > 0)
            tempsByTitle.insert(info.title, info.espressoTemperature);
    }
    m_recipeStorage->requestLegacyTempOffsetConversion(tempsByTitle);
}

void MainController::finishShotMetadataLoad(qint64 shotId, bool success,
                                             const QString& requestId)
{
    if (!requestId.isEmpty())
        emit shotMetadataLoadRequestCompleted(requestId, shotId, success);
}

void MainController::loadShotWithMetadataForRequest(const QString& requestId, qint64 shotId)
{
    if (!m_shotHistory) {
        DIAG_WARN(STORAGE, "MainController") << "loadShotWithMetadata: No shot history storage";
        finishShotMetadataLoad(shotId, false, requestId);
        return;
    }

    const QString dbPath = m_shotHistory->databasePath();
    QPointer<MainController> self(this);

    // QPointer is NOT thread-safe: the background thread captures `self` but MUST NOT
    // dereference it. Only the QueuedConnection callback, on the main thread, does.
    QThread* thread = QThread::create([self, dbPath, shotId, requestId]() {
        ShotRecord record;
        qint64 matchedBagId = -1;
        qint64 equipmentId = 0;
        bool sameGrinder = false;
        if (!withTempDb(dbPath, "load_meta", [&](QSqlDatabase& db) {
            record = ShotHistoryStorage::loadShotRecordStatic(db, shotId, nullptr, Q_FUNC_INFO);
            // The shot's bag is its bean values row's bag (bean-values).
            matchedBagId = record.bagId;
            if (record.equipmentId > 0)
                equipmentId = EquipmentStorage::currentPackageIdStatic(db, record.equipmentId);
            // A fork can change the grinder itself (burrs, or a different
            // model), and a grind number only means something on the grinder
            // it was dialed on.
            if (equipmentId > 0) {
                const EquipmentItem g = EquipmentStorage::loadGrinderItemStatic(db, equipmentId);
                auto same = [](const QString& a, const QString& b) {
                    return a.trimmed().compare(b.trimmed(), Qt::CaseInsensitive) == 0;
                };
                sameGrinder = equipmentId == record.equipmentId
                    || (same(g.brand, record.grinderBrand) && same(g.model, record.grinderModel)
                        && same(g.burrs, record.grinderBurrs));
            }
        })) {
            DIAG_WARN(STORAGE, "MainController") << "loadShotWithMetadata: Failed to open DB for shot" << shotId;
        }

        QMetaObject::invokeMethod(qApp, [self, shotId, matchedBagId, equipmentId, requestId,
                                         sameGrinder, ownedRecord = std::move(record)]() {
            if (self) self->applyLoadedShotMetadata(shotId, ownedRecord, matchedBagId,
                                                    equipmentId, sameGrinder, requestId);
        }, Qt::QueuedConnection);
    });

    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

void MainController::applyLoadedShotMetadata(qint64 shotId, const ShotRecord& shotRecord,
                                             qint64 matchedBagId, qint64 equipmentId, bool sameGrinder,
                                             const QString& requestId) {
    if (shotRecord.summary.id <= 0) {
        DIAG_WARN(STORAGE, "MainController") << "applyLoadedShotMetadata: Shot not found or DB open failed for id:" << shotId;
        finishShotMetadataLoad(shotId, false, requestId);
        return;
    }

    QString filename = m_profileManager->findProfileByTitle(shotRecord.summary.profileName);
    DIAG_DEBUG(STORAGE, "MainController") << "applyLoadedShotMetadata: profileTitle=" << shotRecord.summary.profileName
             << "filename=" << filename;
    if (!filename.isEmpty()) {
        m_profileManager->loadProfile(filename);
    } else if (!shotRecord.profileJson.isEmpty()) {
        m_profileManager->loadProfileFromJson(shotRecord.profileJson);
        // Persist to downloaded folder so the profile is available by name on next startup
        m_profileManager->persistCurrentProfile();
    } else {
        DIAG_WARN(STORAGE, "MainController") << "applyLoadedShotMetadata: No profile data available for shot";
    }

    if (m_settings) {
        // bean-values "Loading a shot's settings writes no bean value": the
        // shot's bag becomes active and its current values are the bean; a
        // bean-less shot clears the bag and the bean. Selected FIRST, keeping
        // the session fields, so the dial writes below land on the right bag.
        if (matchedBagId > 0) {
            m_settings->dye()->setActiveBagKeepFields(static_cast<int>(matchedBagId));
        } else {
            m_settings->dye()->setActiveBagId(-1);
            // Already bag-less: setActiveBagId(-1) returns early, and a typed
            // bean would survive. No bag is active, so nothing writes through.
            m_settings->dye()->setDyeBeanBrand(QString());
            m_settings->dye()->setDyeBeanType(QString());
            m_settings->dye()->setDyeRoastDate(QString());
            m_settings->dye()->setDyeRoastLevel(QString());
            m_settings->dye()->setDyeBeanBaseId(QString());
            m_settings->dye()->setDyeBeanBaseData(QString());
        }
        // The grinder is the active equipment package; the dye grinder
        // identity setters are only its display cache. Switch BEFORE the dial
        // writes, which also land on the active package's last dial. The dial
        // is restored only onto the grinder it was dialed on; a shot with no
        // package link predates packages and restores onto the current one.
        if (equipmentId > 0)
            m_settings->dye()->setActiveEquipmentId(equipmentId);
        if (sameGrinder || shotRecord.equipmentId <= 0) {
            m_settings->dye()->setDyeGrinderSetting(shotRecord.grinderSetting);
            if (shotRecord.rpm > 0)
                m_settings->dye()->setDyeGrinderRpm(static_cast<int>(shotRecord.rpm));
        } else {
            // One multi-arg call: the grind is free text, and chained .arg()
            // would substitute into a "%n" the user typed.
            const QString where = equipmentId > 0
                ? QStringLiteral("now package %1, a different grinder").arg(equipmentId)
                : QStringLiteral("no longer in inventory, so the equipment was not switched");
            EQUIP_INFO_STDERR("Load", QStringLiteral("shot %1: grind \"%2\" was dialed on package %3, %4 - dial left unchanged")
                                  .arg(QString::number(shotId), shotRecord.grinderSetting,
                                       QString::number(shotRecord.equipmentId), where));
        }
        m_settings->dye()->setDyeBarista(shotRecord.barista);

        // A shot replay does not CONSULT the dose ladder (dose-source-precedence)
        // — it restores what that shot was pulled with. It does MOVE it, as
        // intended: setDyeBeanWeight writes through to the bag selected above and
        // stamps the active recipe, so the replayed dose IS what those rows hold.
        queueDoseWrite(shotRecord.summary.doseWeight);
        // Don't copy finalWeight/TDS/EY - those are shot results, not inputs

        // A frozen historical value that matches the freshly-loaded profile's own
        // default is NOT an override (older shots saved the default here), so the
        // Shot Plan highlight can't latch on from a coincidental snapshot.
        bool hasOverrides = false;
        if (armTemperatureOverrideIfDiffers(shotRecord.temperatureOverride)) {
            hasOverrides = true;
        } else if (m_settings->brew()->hasTemperatureOverride()) {
            // The profile load or bag switch re-armed the active recipe's; the
            // replay brews what the shot was pulled with.
            m_settings->brew()->clearTemperatureOverride();
            hasOverrides = true;
        }

        // Yield restore is anchor-aware (add-yield-ratio-anchor): a shot that
        // carried a RATIO restores the ratio against today's dose. Absolute
        // shots — including every legacy shot, whose backfilled "absolute"
        // anchor may be a volume-profile fabrication — restore frozen grams,
        // with the matches-the-profile-default comparison below.
        if (shotRecord.yieldMode == QLatin1String("ratio")
            && shotRecord.yieldAnchorValue > 0) {
            m_settings->brew()->setBrewRatioAnchor(shotRecord.yieldAnchorValue);
            hasOverrides = true;
        } else if (shotRecord.targetWeight > 0
            && qAbs(shotRecord.targetWeight
                    - m_profileManager->currentProfile().targetWeight()) > 0.1) {
            m_settings->brew()->setBrewYieldOverride(shotRecord.targetWeight);
            hasOverrides = true;
        } else if (shotRecord.summary.finalWeight > 0 && m_profileManager->currentProfile().targetWeight() <= 0) {
            // Old shots from volume/timer-based profiles were saved with targetWeight=0.
            // Use the actual yield so the user gets a meaningful weight target.
            m_settings->brew()->setBrewYieldOverride(shotRecord.summary.finalWeight);
            hasOverrides = true;
        } else {
            // The shot had no yield override: clear what the profile load re-armed
            // from the recipe or bean, so the replay brews what it was pulled with.
            m_settings->brew()->setBrewYieldOverride(0);
        }

        DIAG_DEBUG(STORAGE, "MainController") << "Loaded shot metadata - brand:" << shotRecord.summary.beanBrand
                 << "type:" << shotRecord.summary.beanType
                 << "grinder:" << shotRecord.grinderModel << shotRecord.grinderSetting
                 << "matchedBagId:" << matchedBagId
                 << "equipmentId:" << shotRecord.equipmentId << "->" << equipmentId
                 << "brewOverrides - temp:" << (shotRecord.temperatureOverride > 0 ? QString::number(shotRecord.temperatureOverride) : "none")
                 << "target:" << (shotRecord.targetWeight > 0 ? QString::number(shotRecord.targetWeight)
                    : (shotRecord.summary.finalWeight > 0 && m_profileManager->currentProfile().targetWeight() <= 0
                       ? QString::number(shotRecord.summary.finalWeight) + " (from actual)"
                       : "none"));

        // loadProfile() already uploaded with profile defaults.
        if (hasOverrides) {
            m_profileManager->uploadCurrentProfile();
        }
    }

    // Queue the success signal so it fires after the queued setDyeBeanWeight above
    // (Qt drains queued events FIFO per-thread); otherwise the brew dialog
    // AutoFavoritesPage opens would briefly show the profile default dose.
    QMetaObject::invokeMethod(this, [this, shotId, requestId]() {
        finishShotMetadataLoad(shotId, true, requestId);
    }, Qt::QueuedConnection);
}

// Queued so it lands after loadProfile's own deferred setDyeBeanWeight(recommendedDose).
void MainController::queueDoseWrite(double grams)
{
    if (grams <= 0)
        return;
    QPointer<Settings> settings(m_settings);
    QMetaObject::invokeMethod(this, [settings, grams]() {
        if (settings) settings->dye()->setDyeBeanWeight(grams);
    }, Qt::QueuedConnection);
}

// A value matching the freshly-loaded profile's default is not an override.
// Call AFTER loadProfile, with m_settings non-null.
bool MainController::armTemperatureOverrideIfDiffers(double tempC)
{
    if (tempC > 0
        && qAbs(tempC - m_profileManager->currentProfile().espressoTemperature()) > 0.1) {
        m_settings->brew()->setTemperatureOverride(tempC);
        return true;
    }
    return false;
}

QString MainController::communityRecipeName(const QString& coffee, const QString& profileTitle)
{
    return CommunityHelpers::recipeName(coffee, profileTitle);
}

// A NEW recipe, because recipes are the single activation path: the user's
// existing recipe and bag are never rewritten. No profile installed or fetched
// means nothing is created. The suggestion's temperature IS that profile's; an
// explicitly empty grind (grinder mismatch) leaves your dial alone.
void MainController::applyCommunitySuggestion(const QVariantMap& s)
{
    const QString key = s.value(QStringLiteral("key")).toString();
    if (!m_settings || !m_profileManager || !m_recipeStorage) {
        emit communitySuggestionApplied(key, false, QString(), false);
        return;
    }
    const QString title = s.value(QStringLiteral("title")).toString();
    const QString profileJson = m_profileManager->findProfileByTitle(title).isEmpty()
        ? s.value(QStringLiteral("profileJson")).toString() : QString();
    if (title.isEmpty() || (m_profileManager->findProfileByTitle(title).isEmpty() && profileJson.isEmpty())) {
        emit communitySuggestionApplied(key, false, QString(), false);
        return;
    }

    SettingsDye* dye = m_settings->dye();
    const double ratio = s.value(QStringLiteral("ratio")).toDouble();
    // The card's bag (any bag on the Beans page); the active bag when none is given.
    const qint64 bagId = s.value(QStringLiteral("bagId")).toLongLong() > 0
        ? s.value(QStringLiteral("bagId")).toLongLong() : std::max<qint64>(dye->activeBagId(), 0);
    const bool fromCard = s.contains(QStringLiteral("coffee"));
    const QString coffee = fromCard ? s.value(QStringLiteral("coffee")).toString() : dye->dyeBeanType();
    QVariantMap fields{
        {QStringLiteral("name"), communityRecipeName(coffee, title)},
        {QStringLiteral("profileTitle"), title},
        {QStringLiteral("profileJson"), profileJson},
        {QStringLiteral("bagId"), bagId},
        {QStringLiteral("equipmentId"), dye->activeEquipmentId() > 0 ? dye->activeEquipmentId() : 0},
        {QStringLiteral("doseG"), s.value(QStringLiteral("doseG")).toDouble()},
        {QStringLiteral("yieldMode"), ratio > 0 ? QStringLiteral("ratio") : QStringLiteral("none")},
        {QStringLiteral("yieldValue"), ratio > 0 ? std::round(ratio * 10.0) / 10.0 : 0.0},
        {QStringLiteral("tempOffsetC"), 0.0},
        {QStringLiteral("grindPinned"), s.value(QStringLiteral("grinderMatched")).toBool()
                                            ? s.value(QStringLiteral("grind")).toString() : QString()},
        {QStringLiteral("numberNameIfTaken"), true},
    };
    const Recipe shaped = Recipe::fromVariantMap(fields);
    QString bev = profileJson.isEmpty()
        ? m_profileManager->beverageTypeForTitle(title)
        : QJsonDocument::fromJson(profileJson.toUtf8()).object().value(QStringLiteral("beverage_type")).toString();
    fields.insert(QStringLiteral("drinkType"), Recipe::deriveDrinkType(shaped, bev));

    // A new bag going into the freezer keeps the current bag; so does its recipe.
    const bool select = s.value(QStringLiteral("select"), true).toBool();
    const QString token = QUuid::createUuid().toString(QUuid::WithoutBraces);
    fields.insert(QStringLiteral("requestToken"), token);
    auto created = std::make_shared<QMetaObject::Connection>();
    *created = connect(m_recipeStorage, &RecipeStorage::recipeCreated, this,
        [this, created, token, key, select](qint64 recipeId, const QVariantMap& recipe) {
            if (recipe.value(QStringLiteral("requestToken")).toString() != token)
                return;   // another surface's create
            disconnect(*created);
            if (recipeId <= 0) {
                emit communitySuggestionApplied(key, false, QString(), false);
                return;
            }
            const QString name = recipe.value(QStringLiteral("name")).toString();
            if (!select) {
                emit communitySuggestionApplied(key, true, name, false);
                return;
            }
            auto activated = std::make_shared<QMetaObject::Connection>();
            *activated = connect(this, &MainController::recipeActivated, this,
                [this, activated, recipeId, key, name](qint64 id, bool ok) {
                    if (id != recipeId)
                        return;
                    disconnect(*activated);
                    emit communitySuggestionApplied(key, ok, name, ok);
                });
            activateRecipe(recipeId);
        });
    m_recipeStorage->requestCreateRecipe(fields);
}

// ---------------------------------------------------------------------------
// Recipes (add-recipes)
//
// The SINGLE activation path — QML, MCP recipe_activate and the web /activate
// route all land here, so activation semantics cannot drift between surfaces.
// ---------------------------------------------------------------------------

namespace {

QJsonObject parseHotWaterBlock(const QString& json) {
    if (json.isEmpty())
        return QJsonObject();
    return QJsonDocument::fromJson(json.toUtf8()).object();
}

QString compactJson(const QJsonObject& o) {
    return o.isEmpty() ? QString()
                       : QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

} // namespace

void MainController::setupRecipeConnections() {
    connect(m_recipeStorage, &RecipeStorage::recipeActivationReady, this,
            &MainController::applyActivatedRecipe);

    // recipe-auto-load: loadAutoLoadRecipeIfNeeded() requests the target
    // recipe by id to check existence/archived state before activating
    // (RecipeStorage has no synchronous accessor). The edit-time re-check
    // (m_pendingAutoLoadRecheckId) shares this slot but never activates.
    connect(m_recipeStorage, &RecipeStorage::recipeReady, this,
            [this](qint64 recipeId, const QVariantMap& recipe) {
        if (recipeId == m_pendingAutoLoadRecheckId) {
            m_pendingAutoLoadRecheckId = -1;
            // Only ever clears a newly-stale pin — activating would switch the
            // live session merely because the pinned recipe was edited.
            if (RecipeStorage::isRecipeStale(recipe)) {
                DIAG_DEBUG(AUTOLOAD, "MainController") << "auto-load recipe" << recipeId
                         << "no longer available - clearing";
                m_settings->dye()->setAutoLoadRecipeId(-1);
                emit autoLoadRecipeStaleCleared();
            }
            return;
        }
        if (recipeId != m_pendingAutoLoadRecipeId)
            return;
        m_pendingAutoLoadRecipeId = -1;
        if (RecipeStorage::isRecipeStale(recipe)) {
            DIAG_DEBUG(AUTOLOAD, "MainController") << "auto-load recipe" << recipeId
                     << "no longer available - clearing";
            m_settings->dye()->setAutoLoadRecipeId(-1);
            emit autoLoadRecipeStaleCleared();
            return;
        }
        DIAG_DEBUG(AUTOLOAD, "MainController") << "loading auto-load recipe" << recipeId;
        activateRecipe(recipeId);
    });
    // recipe-auto-load: on a DB-open failure recipeReady never fires, so clear
    // the pending flag here. The setting stays (a transient failure isn't proof
    // the row is stale); the next trigger or edit tries again.
    connect(m_recipeStorage, &RecipeStorage::recipeCheckFailed, this,
            [this](qint64 recipeId) {
        if (recipeId == m_pendingAutoLoadRecipeId) {
            m_pendingAutoLoadRecipeId = -1;
            DIAG_WARN(AUTOLOAD, "MainController") << "auto-load recipe" << recipeId
                       << "check failed - storage unavailable, will retry next trigger";
        }
        if (recipeId == m_pendingAutoLoadRecheckId) {
            m_pendingAutoLoadRecheckId = -1;
            DIAG_WARN(AUTOLOAD, "MainController") << "auto-load recipe" << recipeId
                       << "re-check failed - storage unavailable";
        }
    });

    // recipe-auto-load: re-check the auto-load target the moment IT is the row
    // that changed, rather than at the next trigger. Never activates — see the
    // recipeReady handler above.
    connect(m_recipeStorage, &RecipeStorage::recipeUpdated, this,
            [this](qint64 recipeId, bool success) {
        if (!success || !m_settings || recipeId != m_settings->dye()->autoLoadRecipeId())
            return;
        m_pendingAutoLoadRecheckId = recipeId;
        m_recipeStorage->requestRecipe(recipeId);
    });
    // Request-scoped HTTP updates do not emit recipeUpdated because that
    // broadcast is also used by one-shot request completions. Their committed
    // changes arrive here so auto-load still rechecks the stored row.
    connect(m_recipeStorage, &RecipeStorage::recipeChanged, this,
            [this](qint64 recipeId) {
        if (!m_settings || recipeId != m_settings->dye()->autoLoadRecipeId())
            return;
        m_pendingAutoLoadRecheckId = recipeId;
        m_recipeStorage->requestRecipe(recipeId);
    });
    // Deletion has no row left to re-read — clear directly, and cancel any
    // in-flight request for this id so a late reply can't double-fire the
    // signal below.
    connect(m_recipeStorage, &RecipeStorage::recipeRemoved, this,
            [this](qint64 recipeId) {
        if (!m_settings || recipeId != m_settings->dye()->autoLoadRecipeId())
            return;
        if (m_pendingAutoLoadRecipeId == recipeId)
            m_pendingAutoLoadRecipeId = -1;
        if (m_pendingAutoLoadRecheckId == recipeId)
            m_pendingAutoLoadRecheckId = -1;
        DIAG_DEBUG(AUTOLOAD, "MainController") << "auto-load recipe" << recipeId << "deleted - clearing";
        m_settings->dye()->setAutoLoadRecipeId(-1);
        emit autoLoadRecipeStaleCleared();
    });

    // --- Relink lifecycle (recipe-bag-lifecycle): silent and dup-guarded;
    // the courtesy toast lives in main.qml on recipesRelinked.
    m_bagStorage->setRecipeRollHandler([this](qint64 bagId, std::function<void()> done) {
        m_recipeStorage->relinkFinishedBag(bagId, std::move(done));
    });
    // Shots must not keep landing on a finished bag: the active selection moves
    // with the recipes, to the successor the roll chose, once they have moved.
    connect(m_recipeStorage, &RecipeStorage::finishedBagRolled, this,
            [this](qint64 finishedBagId, qint64 successorBagId, const QVariantList& movedRecipeIds) {
        if (finishedBagId != m_settings->dye()->activeBagId())
            return;  // not the bag in use, or the user picked another meanwhile
        // The active recipe moved onto the successor in the database; follow in
        // the cache before the switch, or the bag watcher reads the switch as a
        // swap away and deactivates it (the recipeReady re-read then confirms).
        const qint64 activeRecipeId = m_settings->dye()->activeRecipeId();
        if (activeRecipeId > 0 && movedRecipeIds.contains(QVariant(activeRecipeId))
            && m_recipeWiring.activeRecipe().value(QStringLiteral("resolvedBagId")).toLongLong() == finishedBagId) {
            m_recipeWiring.updateActiveRecipeBagLink(successorBagId);
        }
        DIAG_INFO(BEANBASE, "MainController") << "active bag" << finishedBagId << "finished - now"
            << (bagIdIsSet(successorBagId) ? QString::number(successorBagId) : QStringLiteral("no bag"));
        m_settings->dye()->setActiveBagId(bagIdIsSet(successorBagId) ? static_cast<int>(successorBagId) : -1);
    });
    connect(m_bagStorage, &CoffeeBagStorage::bagCreatedCommitted, this,
            [this](qint64 bagId, const QVariantMap&) {
        if (bagId > 0)
            m_recipeStorage->requestRelinkForRestockedBag(bagId);
    });
    // Deleting a bag unlinked its recipes in the same transaction: follow in
    // the active cache before any bag switch reads it, and refresh the lists.
    connect(m_bagStorage, &CoffeeBagStorage::bagRemoved, this, [this](qint64 bagId) {
        if (m_recipeWiring.clearActiveRecipeBagLink(bagId))
            emit activeRecipeChanged();
        emit m_recipeStorage->recipesChanged();
    });
    // A bag RETURNING to inventory (un-finished via MCP/web update) wakes
    // stale siblings exactly like a new bag — idempotent + dup-guarded.
    connect(m_bagStorage, &CoffeeBagStorage::bagRestocked, this, [this](qint64 bagId) {
        m_recipeStorage->requestRelinkForRestockedBag(bagId);
    });
    // When an automatic relink moved the ACTIVE recipe, refresh its cache so
    // the write-through stamps and the deactivate watchers see the new bag link.
    connect(m_recipeStorage, &RecipeStorage::recipesRelinked, this,
            [this](const QVariantList& movedRecipeIds, qint64, const QString&) {
        const qint64 activeId = m_settings->dye()->activeRecipeId();
        if (activeId <= 0)
            return;
        for (const QVariant& moved : movedRecipeIds) {
            if (moved.toLongLong() == activeId) {
                m_recipeStorage->requestRecipe(activeId);
                break;
            }
        }
    });

    // recipeUpdated fires for every update, success or not.
    connect(m_recipeStorage, &RecipeStorage::recipeUpdated, this,
            [this](qint64 recipeId, bool success) {
        m_recipeWiring.onRecipeUpdated(recipeId, success);
    });

    // Request-scoped web edits emit recipeChangedWithSnapshot then
    // recipeChanged instead of recipeUpdated, preserving request correlation.
    connect(m_recipeStorage, &RecipeStorage::recipeChangedWithSnapshot, this,
            [this](qint64 recipeId, const QVariantMap& recipe) {
        m_recipeWiring.onRecipeChangedWithSnapshot(recipeId, recipe);
    });
    connect(m_recipeStorage, &RecipeStorage::recipeChanged, this,
            [this](qint64 recipeId) {
        m_recipeWiring.onRecipeChanged(recipeId);
    });

    // Cache refresh + startup restore both land here.
    connect(m_recipeStorage, &RecipeStorage::recipeReady, this,
            [this](qint64 recipeId, const QVariantMap& recipe) {
        m_recipeWiring.onRecipeReady(recipeId, recipe);
    });

    // --- Deactivate on ingredient swaps (tweaks refine the recipe; swapping
    // an ingredient means the user has left it). Each watcher compares the
    // new value against the recipe's OWN ingredient, so re-selecting the
    // same thing (or the startup auto-load of the recipe's profile) never
    // deactivates, and a recipe without that rung doesn't own the choice
    // (the profile watcher gates on ownership via Recipe::profileDiverged).
    //
    // None of these can fire during startup: each needs the active-recipe
    // cache, filled by an async read, and the profile is loaded before then.
    // The restored-recipe reconcile in the recipeReady handler covers that
    // window.
    connect(m_settings->dye(), &SettingsDye::activeBagIdChanged, this, [this]() {
        if (m_recipeWiring.shouldDeactivateOnBagChange(m_applyingRecipe))
            deactivateRecipe();
    });
    connect(m_settings->dye(), &SettingsDye::activeEquipmentIdChanged, this, [this]() {
        if (m_recipeWiring.shouldDeactivateOnEquipmentChange(m_applyingRecipe))
            deactivateRecipe();
    });
    // Editing the active recipe's grinder forks its package and moves the recipe
    // row with it; follow in the cache too, or the watcher above reads the edit
    // as a switch away and deactivates. Arrives before the editor re-activates
    // the result id (see EquipmentStorage::packageSuperseded).
    connect(m_equipmentStorage, &EquipmentStorage::packageSuperseded, this,
            [this](qint64 fromId, qint64 toId) {
        if (m_recipeWiring.activeRecipe().value("equipmentId").toLongLong() == fromId)
            m_recipeWiring.updateActiveRecipeEquipmentId(toId);
    });
    // The steam pitcher and the water vessel are ingredients too (#1895): the
    // user picking a different one is making a different drink, not editing
    // this one. Only the SELECTION deactivates — a preset edit is not a swap,
    // and the milk weight is captured automatically at the end of steaming.
    connect(m_settings->brew(), &SettingsBrew::selectedSteamPitcherChanged, this, [this]() {
        if (!m_recipeWiring.shouldDeactivateOnPitcherChange(m_applyingRecipe))
            return;
        deactivateRecipe();
    });
    // Water deactivation follows the controller's explicit selection action.
    // Applying a retained drink plan must not deactivate the next setup.
    connect(m_profileManager, &ProfileManager::currentProfileChanged, this, [this]() {
        // Consume the load generation before any early return, or a load seen
        // during recipe activation would be mistaken for a later one.
        const quint64 loadGeneration = m_profileManager->brewLoadGeneration();
        const bool loaded = loadGeneration != m_seenBrewLoadGeneration;
        m_seenBrewLoadGeneration = loadGeneration;
        if (m_applyingRecipe)
            return;  // activation seeds the brew itself
        if (m_recipeWiring.shouldDeactivateOnProfileChange(
                m_profileManager->currentProfile().title()))
            deactivateRecipe();
        if (loaded) {
            // Reloading the recipe's own profile keeps the recipe active but
            // cleared its temperature with the other overrides.
            if (!m_settings->brew()->hasTemperatureOverride()
                && armTemperatureOverrideIfDiffers(activeBaselineTemperatureC()))
                m_profileManager->uploadCurrentProfile();
            restoreYieldAnchorAfterProfileLoad();
        }
    });
    // Deleting a profile is the one lifecycle event that changes what a title
    // resolves to without changing what is loaded, so currentProfileChanged
    // never fires for it. ProfileManager does not know recipes exist; this
    // decides what the deletion means.
    connect(m_profileManager, &ProfileManager::profileDeleted, this,
            [this](const QString& deletedTitle) {
        // Recipes OTHER than the active one are not touched; they simply show
        // as missing their profile wherever they are listed.
        if (m_recipeWiring.shouldDeactivateOnProfileDeleted(m_applyingRecipe, deletedTitle)) {
            // deactivateRecipe() logs nothing of its own.
            DIAG_WARN(RECIPES, "MainController") << "profile" << deletedTitle
                       << "was deleted and the active recipe names it - deactivating";
            deactivateRecipe();
        }
    });

    // --- Write-through stamps: tweaks while a recipe is active refine the
    // recipe (bag-style, no dirty state). All gated inside stampActiveRecipe
    // on active-recipe presence and the m_applyingRecipe guard.
    connect(m_settings->dye(), &SettingsDye::dyeBeanWeightChanged, this, [this]() {
        const double dose = m_settings->dye()->dyeBeanWeight();
        stampActiveRecipe(QStringLiteral("doseG"), dose);
        // Keep the dose ladder's rung in step with the stamp: a dose dialed
        // while a recipe is active BECOMES that recipe's dose, or the next
        // profile load would overwrite it (dose-source-precedence).
        //
        // The conditions MIRROR stampActiveRecipe's — the rung may only claim a
        // dose the stamp persisted — plus activation's profile-less exclusion:
        // a hot-water tea designs no shot dose.
        const int recipeId = m_settings->dye()->activeRecipeId();
        if (!m_applyingRecipe && !m_recipeWiring.activeRecipe().isEmpty() && m_recipeStorage && recipeId > 0
            && !m_recipeWiring.activeRecipe().value(QStringLiteral("profileTitle")).toString().trimmed().isEmpty())
            m_settings->dye()->setActiveRecipe(recipeId, dose);
    });
    // Yield/temp are per-brew OVERRIDES, never auto-stamped onto the recipe from
    // the live dial (recipe-aware-brew-settings); only explicit recipe edits
    // change the recipe's yieldG/tempOffsetC.
    // Grind/rpm edits stamp the active recipe's own grind. Grind-less drink
    // types skip the stamp (DrinkTypes::hasGrind, incl. its legacy-row caveat).
    connect(m_settings->dye(), &SettingsDye::dyeGrinderSettingChanged, this, [this]() {
        if (DrinkTypes::hasGrind(m_recipeWiring.activeRecipe().value("drinkType").toString()))
            stampActiveRecipe(QStringLiteral("grindPinned"), m_settings->dye()->dyeGrinderSetting());
    });
    connect(m_settings->dye(), &SettingsDye::dyeGrinderRpmChanged, this, [this]() {
        if (DrinkTypes::hasGrind(m_recipeWiring.activeRecipe().value("drinkType").toString()))
            stampActiveRecipe(QStringLiteral("rpmPinned"), m_settings->dye()->dyeGrinderRpm());
    });
    // The steam and hot-water blocks have NO write-through (#1895) — the
    // selection watchers above deactivate instead. tst_RecipeStorage's
    // onlyDialInValuesStampTheActiveRecipe holds the absence.

    // selectedRecipeId follows activeRecipeId in steady state: a successful
    // activation confirms activateRecipe()'s optimistic lead, and an external
    // deactivation clears it.
    connect(m_settings->dye(), &SettingsDye::activeRecipeIdChanged, this, [this]() {
        const qint64 activeId = m_settings->dye()->activeRecipeId();
        if (!m_pendingHomeRecipeStartRequestId.isEmpty()
            && activeId != m_pendingHomeRecipeStartRecipeId) {
            m_recipeSelection.cancelPendingStart();
            finishHomeRecipeStart(false, QStringLiteral("The selected recipe changed before the shot could start."));
        }
        if (m_recipeSelection.onActiveRecipeChanged(activeId))
            emit selectedRecipeIdChanged();
    });
    // A FAILED activation never changes activeRecipeId (the connect above won't
    // fire), so the model rolls the optimistic selection back. Correlated Home
    // starts are resolved here only after the deferred start is revalidated.
    connect(this, &MainController::recipeActivated, this, [this](qint64 recipeId, bool success) {
        const auto o = m_recipeSelection.onActivationResult(
            recipeId, success, m_settings->dye()->activeRecipeId());
        if (o.reverted)
            DIAG_WARN(RECIPES, "MainController") << "activation failed for" << recipeId
                       << "- reverting selection to active recipe"
                       << m_settings->dye()->activeRecipeId();
        if (o.selectedChanged)
            emit selectedRecipeIdChanged();
        if (!m_pendingHomeRecipeStartRequestId.isEmpty()
            && m_pendingHomeRecipeStartRecipeId == recipeId) {
            if (o.fireStart) {
                const QString requestId = m_pendingHomeRecipeStartRequestId;
                const QString contextId = m_pendingHomeRecipeStartContextId;
                dispatchHomeRecipeStart(requestId, recipeId, contextId);
            } else if (o.startDropped) {
                finishHomeRecipeStart(false, QStringLiteral("Recipe activation failed before the shot could start."));
            }
        } else if (o.fireStart || o.startDropped) {
            DIAG_WARN(RECIPES, "MainController") << "deferred shot not pulled for" << recipeId
                       << "(success=" << success << "device=" << (m_device != nullptr) << ")";
        }
    });

    if (m_machineState) {
        connect(m_machineState, &MachineState::controlContextIdChanged, this, [this] {
            if (m_pendingHomeRecipeStartRequestId.isEmpty())
                return;
            m_recipeSelection.cancelPendingStart();
            finishHomeRecipeStart(false, QStringLiteral("The machine state changed before the shot could start."));
        });
    }

    // Startup restore: only the pill highlight and the active-recipe cache;
    // the live settings persist on their own, so nothing is re-applied.
    const int savedRecipeId = m_settings->dye()->activeRecipeId();
    m_recipeSelection.reset(savedRecipeId);
    if (savedRecipeId > 0)
        m_recipeStorage->requestRecipe(savedRecipeId);
}

void MainController::activateRecipe(qint64 recipeId) {
    if (!m_pendingHomeRecipeStartRequestId.isEmpty()
        && recipeId != m_pendingHomeRecipeStartRecipeId) {
        m_recipeSelection.cancelPendingStart();
        finishHomeRecipeStart(false, QStringLiteral("A different recipe was selected before the shot could start."));
    }
    if (!m_recipeStorage) {
        DIAG_WARN(RECIPES, "MainController") << "activateRecipe" << recipeId << "- no recipe storage, activation failed";
        // Every recipeActivated(id, false) is paired with recipeActivationFailed.
        emit recipeActivationFailed(recipeId, QString(), QString());
        emit recipeActivated(recipeId, false);
        return;
    }
    // Optimistically select it NOW, before the async DB read + BLE upload, so
    // "tap the selected pill again to start" works on the very next tap. The
    // model also cancels any deferred start armed for a different recipe.
    DIAG_DEBUG(RECIPES, "MainController") << "activateRecipe" << recipeId << "- selecting + requesting activation";
    if (m_recipeSelection.onActivate(recipeId))
        emit selectedRecipeIdChanged();
    // Same-id re-activation (the #1466/#1471 flow): re-push the in-memory
    // cache instead of a fresh DB read, which can race an in-flight
    // write-through of the user's own edit and revert it
    // (fix-recipe-grind-integrity). The bag map is EMPTY on purpose, so a
    // stale cache never writes old bean fields through to the bag row. A
    // bag-link change since activation leaves bagId != resolvedBagId and falls
    // through to the fresh read.
    if (m_settings && recipeId == m_settings->dye()->activeRecipeId()
        && !m_recipeWiring.activeRecipe().isEmpty()
        && m_recipeWiring.activeRecipe().value(QStringLiteral("bagId")).toLongLong()
               == m_recipeWiring.activeRecipe().value(QStringLiteral("resolvedBagId")).toLongLong()) {
        applyActivatedRecipe(recipeId, m_recipeWiring.activeRecipe(),
                             m_recipeWiring.activeRecipe().value(QStringLiteral("resolvedBagId")).toLongLong(),
                             QVariantMap());
        return;
    }
    m_recipeStorage->requestRecipeForActivation(recipeId);
}

bool MainController::canStartHomeOperation() const
{
    return m_device && m_machineState
        && MachineControlStartPolicy::deviceCanStart(
            m_machineState->isReady(), m_device->isHeadless(), m_device->simulationMode());
}

void MainController::requestStartRecipeShotWhenApplied(const QString& requestId,
                                                       qint64 recipeId,
                                                       const QString& expectedContextId)
{
    if (requestId.isEmpty() || recipeId <= 0) {
        emit recipeShotStartRequestCompleted(requestId, recipeId, false,
                                             QStringLiteral("Invalid recipe-start request."));
        return;
    }
    if (!m_pendingHomeRecipeStartRequestId.isEmpty()) {
        emit recipeShotStartRequestCompleted(requestId, recipeId, false,
                                             QStringLiteral("Another recipe start is still pending."));
        return;
    }
    if (!m_machineState || !m_settings
        || m_recipeSelection.selected() != recipeId
        || expectedContextId.isEmpty()
        || m_machineState->controlContextId() != expectedContextId
        || !canStartHomeOperation()) {
        emit recipeShotStartRequestCompleted(requestId, recipeId, false,
            QStringLiteral("The machine or selected recipe changed. Review it before starting."));
        return;
    }

    const auto decision = m_recipeSelection.requestStart(m_settings->dye()->activeRecipeId());
    if (decision == RecipeSelectionModel::StartDecision::None) {
        emit recipeShotStartRequestCompleted(requestId, recipeId, false,
                                             QStringLiteral("No recipe is selected."));
        return;
    }
    if (decision == RecipeSelectionModel::StartDecision::StartNow) {
        dispatchHomeRecipeStart(requestId, recipeId, expectedContextId);
        return;
    }
    m_pendingHomeRecipeStartRequestId = requestId;
    m_pendingHomeRecipeStartRecipeId = recipeId;
    m_pendingHomeRecipeStartContextId = expectedContextId;
}

bool MainController::dispatchHomeRecipeStart(const QString& requestId, qint64 recipeId,
                                             const QString& expectedContextId)
{
    const bool current = m_machineState && m_settings && m_device
        && MachineControlStartPolicy::recipeCanStart(
            expectedContextId, m_machineState->controlContextId(), recipeId,
            m_recipeSelection.selected(), m_settings->dye()->activeRecipeId(),
            m_machineState->isReady(), m_device->isHeadless(), m_device->simulationMode());
    if (!current) {
        const QString reason = QStringLiteral("The machine or selected recipe changed before the shot could start.");
        if (m_pendingHomeRecipeStartRequestId == requestId)
            finishHomeRecipeStart(false, reason);
        else
            emit recipeShotStartRequestCompleted(requestId, recipeId, false, reason);
        return false;
    }
    const bool waterFirst = RecipeEditFields::drinkSequence(activeRecipe())
        == RecipeEditFields::DrinkSequence::WaterBefore;
    if (waterFirst) {
        const QString error = m_device->hotWaterStartError();
        if (!error.isEmpty()) {
            if (m_pendingHomeRecipeStartRequestId == requestId) finishHomeRecipeStart(false, error);
            else emit recipeShotStartRequestCompleted(requestId, recipeId, false, error);
            return false;
        }
    }
    // A start can synchronously change machine context. Consume a deferred
    // request before dispatch so its own state-change signals cannot report a
    // failure after the device has already accepted the start.
    if (m_pendingHomeRecipeStartRequestId == requestId) {
        m_pendingHomeRecipeStartRequestId.clear();
        m_pendingHomeRecipeStartRecipeId = -1;
        m_pendingHomeRecipeStartContextId.clear();
    }
    // A long black's first step is its hot water; DrinkSequenceController
    // requests the espresso when that ends.
    if (waterFirst) {
        if (m_drinkSequence)
            m_drinkSequence->expectRecipeWater();
        m_device->startHotWater();
    } else
        m_device->startEspresso();
    emit recipeShotStartRequestCompleted(requestId, recipeId, true, QString());
    return true;
}

void MainController::finishHomeRecipeStart(bool success, const QString& reason)
{
    if (m_pendingHomeRecipeStartRequestId.isEmpty())
        return;
    const QString requestId = std::exchange(m_pendingHomeRecipeStartRequestId, {});
    const qint64 recipeId = std::exchange(m_pendingHomeRecipeStartRecipeId, -1);
    m_pendingHomeRecipeStartContextId.clear();
    emit recipeShotStartRequestCompleted(requestId, recipeId, success, reason);
}

void MainController::applyActivatedRecipe(qint64 recipeId, const QVariantMap& recipe,
                                          qint64 linkedBagId, const QVariantMap& linkedBag) {
    if (recipe.isEmpty()) {
        DIAG_WARN(RECIPES, "MainController") << "applyActivatedRecipe: recipe" << recipeId << "not found";
        // No profile title to report — the row itself is gone.
        emit recipeActivationFailed(recipeId, QString(), QString());
        emit recipeActivated(recipeId, false);
        return;
    }

    // loadProfile resets brew overrides to the profile defaults; the recipe's
    // own overrides re-apply below.
    //
    // The profile IS the drink — if neither the titled profile is installed
    // nor a JSON fallback exists, activation must FAIL before any state
    // changes, not light up the pill on the previously loaded profile.
    //
    // Exception (add-recipe-wizard-tea): a PROFILE-LESS recipe — no title,
    // hot-water block present — is a valid hot-water drink (tea). It skips
    // every profile-coupled stage below and leaves the loaded espresso profile
    // untouched.
    const QString profileTitle = recipe.value("profileTitle").toString();
    const QString profileJson = recipe.value("profileJson").toString();
    const bool profileLess = profileTitle.trimmed().isEmpty()
        && Recipe::hotWaterActive(recipe.value("hotWaterJson").toString());
    const QString filename = profileLess ? QString()
                                         : m_profileManager->findProfileByTitle(profileTitle);
    if (filename.isEmpty() && profileJson.isEmpty() && !profileLess) {
        DIAG_WARN(RECIPES, "MainController") << "applyActivatedRecipe: no profile data for recipe" << recipeId
                   << "(title" << profileTitle << "not installed, no JSON) - activation failed";
        // Name the profile: it is the value the user must change in the editor.
        emit recipeActivationFailed(recipeId, recipe.value(QStringLiteral("name")).toString(),
                                    profileTitle);
        emit recipeActivated(recipeId, false);
        return;
    }

    const quint64 applyGeneration = m_recipeApplyQueue.begin();
    m_applyingRecipe = true;
    // Drop a leaked self-write count and edit-refresh flag from a prior
    // recipe, so neither swallows this recipe's first edit or pushes a stale
    // grind onto its first read.
    m_recipeWiring.onActivationStarting();

    if (!profileLess) {
        if (!filename.isEmpty()) {
            m_profileManager->loadProfile(filename);
        } else {
            m_profileManager->loadProfileFromJson(profileJson);
            m_profileManager->persistCurrentProfile();
        }
    }

    if (m_settings) {
        auto* dye = m_settings->dye();

        // Bag: select keep-fields. Its bagReady applies the bag's bean from
        // the row without writing it back; writing the bundle's snapshot
        // instead would revert any edit made since the bundle was read. A
        // bean-less recipe CLEARS the active bag, so the session is not
        // attributed to whatever bag was active (fix-recipe-grind-integrity).
        // m_applyingRecipe keeps the clear from self-deactivating us.
        if (linkedBagId > 0) {
            dye->setActiveBagKeepFields(static_cast<int>(linkedBagId));
        } else {
            dye->setActiveBagId(-1);
        }

        const qint64 equipmentId = recipe.value("equipmentId").toLongLong();
        if (equipmentId > 0)
            dye->setActiveEquipmentId(equipmentId);

        const QString grind = recipe.value("grindPinned").toString();
        if (!grind.isEmpty()) {
            dye->setDyeGrinderSetting(grind);
            const qint64 rpm = recipe.value("rpmPinned").toLongLong();
            if (rpm > 0)
                dye->setDyeGrinderRpm(static_cast<int>(rpm));
        }

        // Dose — the recipe is the top rung of the dose ladder
        // (dose-source-precedence). Profile-less recipes skip it: a hot-water
        // tea's leaf dose is not a shot dose.
        //
        // The rung is claimed at the bottom with the id (setActiveRecipe). The
        // LIVE dose stays QUEUED so it lands after the id is set and
        // m_applyingRecipe is cleared; inline, it would stamp the recipe we
        // are leaving.
        const double doseG = recipe.value("doseG").toDouble();
        if (doseG > 0 && !profileLess) {
            queueRecipeBrewWrite([doseG](Settings* settings) {
                settings->dye()->setDyeBeanWeight(doseG);
            });
        }

        if (!profileLess && applyRecipeBrewOverrides(recipe, linkedBag))
            m_profileManager->uploadCurrentProfile();

        // The pitcher preset IS the steam spec: duration/flow/temperature live on it.
        const QJsonObject steam = SteamHeaterPolicy::recipeSteam(recipe);
        {
            auto* brew = m_settings->brew();
            // In recipe mode a missing or unresolvable pitcher must not
            // inherit the previous drink's heat.
            int overrideIndex = SettingsBrew::NoStandingPitcher;
            const QString pitcherName = steam.value("pitcherName").toString().trimmed();
            if (m_steamHeaterPolicy->recipeRequiresHeaterOff(recipe)) {
                overrideIndex = SettingsBrew::HeaterOffPitcherIndex;
            } else if (!profileLess && !pitcherName.isEmpty()) {
                const QVariantList presets = brew->steamPitcherPresets();
                // The synthetic built-in is appended last and is not a name match.
                const int realCount = static_cast<int>(presets.size()) - 1;
                int index = SteamCalculations::indexOfName(presets.mid(0, realCount), pitcherName);
                if (index < 0) {
                    // The snapshotted pitcher was deleted — resurrect it from
                    // the recipe's own values (snapshot-not-reference). Never
                    // the built-in: that arrives as the marker above. With its
                    // rate, or the recreated pitcher steams for the fixed time;
                    // a recipe saved before pitchers had rates passes none.
                    std::optional<double> rate;
                    if (steam.contains("secondsPerGram"))
                        rate = steam.value("secondsPerGram").toDouble();
                    const auto added = brew->tryAddSteamPitcherPreset(
                        pitcherName, steam.value("durationSec").toInt(),
                        steam.value("flow").toInt(),
                        steam.value("temperatureC").toDouble(), rate);
                    if (added == SettingsBrew::PresetMutationResult::Applied) {
                        index = brew->steamPitcherCount() - 1;
                        // Without its empty weight, milk capture skips the pitcher and
                        // weight-timed steaming falls back to the fixed time (#2185).
                        const double pitcherWeightG = steam.value("pitcherWeightG").toDouble();
                        if (pitcherWeightG > 0)
                            brew->setSteamPitcherWeight(index, pitcherWeightG);
                        DIAG_INFO(RECIPES, "MainController")
                            << "applyActivatedRecipe: recreated deleted pitcher" << pitcherName;
                    } else {
                        DIAG_WARN(RECIPES, "MainController")
                            << "applyActivatedRecipe: could not recreate pitcher" << pitcherName
                            << "- using the no-pitcher setting";
                    }
                }
                // A refused recreate names no pitcher: never fall back to "the
                // last one", an unrelated pitcher.
                if (index >= 0)
                    overrideIndex = index;
                else if (brew->letRecipeDecide())
                    overrideIndex = SettingsBrew::HeaterOffPitcherIndex;
            }
            // Selects AND applies the pitcher's own duration/flow/temperature.
            setRecipeSteamPitcherOverride(overrideIndex);

            const double milkG = steam.value("milkWeightG").toDouble();
            if (milkG > 0)
                brew->setLastSteamMilkG(milkG);
        }

        m_recipeWiring.setActiveRecipeCache(recipe, linkedBagId);

        // Hot-water block (Americano): no heater hold, and not applied here —
        // refreshRecipeWater() publishes it after the queued dose/yield
        // generation completes.

        // Selection state last, so the watchers above never see a half-
        // applied recipe. Id and dose land in ONE call so the dose ladder never
        // names this recipe with the previous one's dose; a profile-less recipe
        // claims the rung with 0 so the ladder falls through to the bag
        // (dose-source-precedence).
        dye->setActiveRecipe(static_cast<int>(recipeId),
                             profileLess ? 0.0 : recipe.value("doseG").toDouble());
    } else {
        m_recipeWiring.setActiveRecipeCache(recipe, linkedBagId);
    }

    emit activeRecipeChanged();
    // The active recipe signal installs its delay before the first heater write.
    applySteamSettings();
    m_recipeStorage->requestTouchLastUsed(recipeId);
    m_applyingRecipe = false;

    // Queued after the dose write, so a UI navigating on this signal shows the
    // recipe's dose, not the profile default.
    m_recipeApplyQueue.finishLater(this, applyGeneration,
        [this, recipeId, name = recipe.value("name").toString()](bool current) {
        if (!current || activeRecipeId() != recipeId) {
            emit recipeActivationFailed(recipeId, name, QString());
            emit recipeActivated(recipeId, false);
            return;
        }
        refreshRecipeWater();
        emit recipeActivated(recipeId, true);
    });
}

void MainController::queueRecipeBrewWrite(std::function<void(Settings*)> write)
{
    QPointer<Settings> settings(m_settings);
    m_recipeApplyQueue.writeLater(this, [settings, operation = std::move(write)] {
        if (settings) operation(settings);
    });
}

// Replaces whatever was armed. Shared by activation and the active-recipe edit
// refresh, so an edited recipe never reads as an "override" of itself while the
// shot still targets the old value.
//
// `linkedBag` is the activation bundle's bag snapshot; an empty map resolves the
// bag rung from the live dye cache instead (the edit refresh and the same-id
// re-activation both do).
//
// Returns true when any override was armed; the caller re-uploads the profile
// so the temperature reaches the machine frames.
bool MainController::applyRecipeBrewOverrides(const QVariantMap& recipe,
                                              const QVariantMap& linkedBag)
{
    if (!m_settings || !m_profileManager)
        return false;
    bool hasOverrides = false;
    // Activation reflects ONLY this recipe's own overrides: clear
    // whatever session anchor was armed before, unconditionally. The
    // loadProfile reset keeps a ratio anchor within a beverage group, and
    // the bag-switch clear doesn't fire when the recipe's bag is already
    // active, so a stale ratio would leak into a yield-less recipe.
    m_settings->brew()->clearAllBrewOverrides();
    // The recipe's yield spec applies VERBATIM (add-yield-ratio-anchor). A
    // ratio is always a deliberate anchor, even when it derives exactly the
    // profile's target. Its write is QUEUED, like the dose write, so its
    // first resolution multiplies the recipe's own dose. An absolute yield
    // doesn't depend on the dose, so it stays synchronous, with the "a value
    // matching the profile default is not an override" rule. Mode "none"
    // falls through to the bag's spec, then the profile.
    const double yieldValue = recipe.value("yieldValue").toDouble();
    const QString yieldMode = YieldSpec::normalizedMode(recipe.value("yieldMode").toString());
    if (yieldMode == YieldSpec::modeRatio() && yieldValue > 0) {
        queueRecipeBrewWrite([yieldValue](Settings* settings) {
            settings->brew()->setBrewRatioAnchor(yieldValue);
        });
        hasOverrides = true;
    } else if (yieldMode == YieldSpec::modeAbsolute() && yieldValue > 0
               && qAbs(yieldValue - m_profileManager->currentProfile().targetWeight()) > 0.1) {
        m_settings->brew()->setBrewYieldOverride(yieldValue);
        hasOverrides = true;
    } else if (!YieldSpec::isSet(yieldMode) || yieldValue <= 0) {
        // The recipe designs no yield: fall through to its linked bag's
        // spec. The keep-fields bag selection does NOT re-arm the session
        // from the bag, so it is applied here from the bundle's bag snapshot
        // (or the dye cache when that map is empty). Armed like a manual
        // bean switch — verbatim, no profile-default comparison — and QUEUED
        // so a bag ratio resolves against the recipe's queued dose.
        double bagValue = linkedBag.value("yieldValue").toDouble();
        QString bagMode = YieldSpec::normalizedMode(
            linkedBag.value("yieldMode").toString());
        if (linkedBag.isEmpty() && m_settings) {
            bagValue = m_settings->dye()->activeBagYieldValue();
            bagMode = m_settings->dye()->activeBagYieldMode();
        }
        if (YieldSpec::isSet(bagMode) && bagValue > 0) {
            queueRecipeBrewWrite([bagValue, bagMode](Settings* settings) {
                settings->brew()->setBrewYieldAnchor(bagValue, bagMode);
            });
            hasOverrides = true;
        }
    }
    // Temperature is a stored OFFSET against the profile
    // (recipe-relative-temp-offset): the brew temperature is computed
    // profileTemp + offset at activation, so the recipe follows any
    // later profile temperature edit. Offset 0 is unambiguous "brew at
    // the profile's temperature" — no coincidental-default comparison.
    const double tempOffsetC = recipe.value("tempOffsetC").toDouble();
    const double profileTempC = m_profileManager->currentProfile().espressoTemperature();
    if (qAbs(tempOffsetC) > 0.05 && profileTempC > 0) {
        m_settings->brew()->setTemperatureOverride(profileTempC + tempOffsetC);
        hasOverrides = true;
    } else if (qAbs(tempOffsetC) > 0.05) {
        // A real offset with no profile temperature to anchor on: the
        // shot brews at whatever the machine holds, so say so.
        DIAG_WARN(RECIPES, "MainController") << "applyActivatedRecipe: recipe" << recipe.value("name").toString()
                   << "has temp offset" << tempOffsetC
                   << "but the loaded profile reports no espresso_temperature"
                   << "- skipping the temperature override";
    }

    return hasOverrides;
}

// Recipe-aware brew baseline (#1485): a recipe's own yield/temp are the
// baseline, not overrides. The ladders live in core/brewbaseline.h.
double MainController::activeBaselineTemperatureC() const {
    return BrewBaseline::temperatureC(
        m_recipeWiring.activeRecipe(), m_profileManager ? m_profileManager->profileTargetTemperature() : 0.0);
}

BrewBaseline::Yield MainController::resolveBaselineYield() const {
    const double profileTarget = m_profileManager ? m_profileManager->profileTargetWeight() : 0.0;
    if (!m_settings)
        return BrewBaseline::resolveYield(m_recipeWiring.activeRecipe(), YieldSpec::modeNone(), 0.0, profileTarget);
    return BrewBaseline::resolveYield(m_recipeWiring.activeRecipe(), m_settings->dye()->activeBagYieldMode(),
                                      m_settings->dye()->activeBagYieldValue(), profileTarget);
}

double MainController::activeBaselineYieldValue() const {
    return resolveBaselineYield().value;
}

QString MainController::activeBaselineYieldMode() const {
    return resolveBaselineYield().mode;
}

QString MainController::activeBaselineYieldSource() const {
    return resolveBaselineYield().source;
}

QString MainController::yieldPersistTarget() const {
    if (!m_settings)
        return QString();
    return BrewBaseline::persistTarget(resolveBaselineYield(), m_settings->dye()->activeRecipeId() >= 0,
                                       bagIdIsSet(m_settings->dye()->activeBagId()));
}

void MainController::restoreYieldAnchorAfterProfileLoad() {
    if (!m_settings || !m_profileManager || m_settings->brew()->hasBrewYieldOverride())
        return;
    m_yieldRestorePending = false;
    if (m_settings->dye()->activeRecipeId() >= 0 && m_recipeWiring.activeRecipe().isEmpty()) {
        // Startup restore: the recipe row hasn't arrived, so the ladder has no top
        // rung yet. recipeReady runs this again when it lands.
        m_yieldRestorePending = true;
        DIAG_INFO(PROFILES, "MainController") << "yield restore deferred until recipe"
                                               << m_settings->dye()->activeRecipeId() << "loads";
        return;
    }
    const Profile& profile = m_profileManager->currentProfile();
    if (Profile::isMaintenanceBeverageType(profile.beverageType()))
        return;  // a cleaning run has no weight stop to seed
    const BrewBaseline::Yield anchor =
        BrewBaseline::anchorToRestore(resolveBaselineYield(), profile.targetWeight());
    if (!YieldSpec::isSet(anchor.mode))
        return;
    m_settings->brew()->setBrewYieldAnchor(anchor.value, anchor.mode);
    DIAG_INFO(PROFILES, "MainController").noquote()
        << QString("restored the %1's %2 yield %3 after loading '%4'")
               .arg(anchor.source, anchor.mode, QString::number(anchor.value, 'f', 1), profile.title());
}

double MainController::activeBaselineYieldG() const {
    const BrewBaseline::Yield baseline = resolveBaselineYield();
    const double dose = m_profileManager ? m_profileManager->brewByRatioDose() : 0.0;
    const double profileTarget = m_profileManager ? m_profileManager->profileTargetWeight() : 0.0;
    return YieldSpec::resolveGrams(baseline.mode, baseline.value, dose, profileTarget);
}

bool MainController::temperatureIsRealOverride() const {
    if (!m_settings || !m_settings->brew()->hasTemperatureOverride())
        return false;
    return qAbs(m_settings->brew()->temperatureOverride() - activeBaselineTemperatureC()) > 0.1;
}

bool MainController::yieldIsRealOverride() const {
    // Compare like with like (add-yield-ratio-anchor): the session anchor
    // against the baseline spec in the SAME unit. A mode difference alone is
    // a real override (an armed ratio deviates from an absolute baseline
    // even when the derived grams coincide). Same-mode ratio deviations
    // convert through the dose so the tolerance is the single 0.1 g rule.
    if (!m_settings || !m_settings->brew()->hasBrewYieldOverride())
        return false;
    SettingsBrew* brew = m_settings->brew();
    const QString baselineMode = activeBaselineYieldMode();
    if (brew->brewYieldMode() != baselineMode)
        return true;
    const double delta = qAbs(brew->brewYieldOverride() - activeBaselineYieldValue());
    if (baselineMode == YieldSpec::modeRatio()) {
        const double dose = m_profileManager ? m_profileManager->brewByRatioDose() : 0.0;
        return dose > 0 ? delta * dose > 0.1 : delta > 0.005;
    }
    return delta > 0.1;
}

void MainController::deactivateRecipe() {
    // Drop any in-flight self-write count with the recipe it belonged to —
    // its echo would otherwise land with no active recipe and leak the count.
    m_recipeWiring.clearSelfWriteState();
    if (m_settings) {
        m_settings->dye()->setActiveRecipeId(-1);
    }
    if (m_recipeWiring.clearActiveRecipeCache()) {
        emit activeRecipeChanged();
    }
    // Leave the current pitcher selected when the recipe ends.
    setRecipeSteamPitcherOverride(SettingsBrew::NoStandingPitcher);
    applySteamSettings();
}

void MainController::loadAutoLoadRecipeIfNeeded() {
    if (!m_settings || !m_recipeStorage)
        return;

    const qint64 recipeId = m_settings->dye()->autoLoadRecipeId();
    if (recipeId < 0)
        return;

    if (recipeId == m_settings->dye()->activeRecipeId())
        return;

    // Existence/archived state is checked via the async recipeReady path
    // (see setupRecipeConnections).
    m_pendingAutoLoadRecipeId = recipeId;
    m_recipeStorage->requestRecipe(recipeId);
}

void MainController::stampActiveRecipe(const QString& field, const QVariant& value) {
    if (!m_recipeStorage || !m_settings)
        return;
    m_recipeWiring.stampActiveRecipe(m_applyingRecipe, field, value);
}

// --- RecipeWiringController ports. Only reached through the connections made
// in setupRecipeConnections(), by which point m_settings, m_recipeStorage and
// m_profileManager exist.

// DialPort
qint64 MainController::activeRecipeId() const { return m_settings->dye()->activeRecipeId(); }
qint64 MainController::activeBagId() const { return m_settings->dye()->activeBagId(); }
qint64 MainController::activeEquipmentId() const { return m_settings->dye()->activeEquipmentId(); }
void MainController::setGrinderSetting(const QString& value) { m_settings->dye()->setDyeGrinderSetting(value); }
void MainController::setGrinderRpm(int rpm) { m_settings->dye()->setDyeGrinderRpm(rpm); }
void MainController::setActiveRecipe(int recipeId, double doseG) {
    m_settings->dye()->setActiveRecipe(recipeId, doseG);
}

// RecipeStorePort
void MainController::requestUpdateRecipe(qint64 recipeId, const QVariantMap& fields) {
    m_recipeStorage->requestUpdateRecipe(recipeId, fields);
}
void MainController::requestRecipe(qint64 recipeId) { m_recipeStorage->requestRecipe(recipeId); }

// LiveStatePort
QString MainController::currentProfileTitle() const { return m_profileManager->currentProfile().title(); }
bool MainController::yieldRestorePending() const { return m_yieldRestorePending; }

bool MainController::steamPitcherDiverged(const QString& steamJson) const {
    auto* brew = m_settings->brew();
    const QVariantMap pitcher = brew->getSteamPitcherPreset(brew->selectedSteamPitcher());
    return Recipe::steamPitcherDiverged(steamJson,
                                        pitcher.value(QStringLiteral("name")).toString(),
                                        SettingsBrew::isHeaterOffPitcher(pitcher));
}

bool MainController::waterVesselDiverged(const QString& hotWaterJson) const {
    auto* brew = m_settings->brew();
    const QVariantMap vessel = brew->getWaterVesselPreset(brew->selectedWaterVessel());
    return Recipe::waterVesselDiverged(hotWaterJson,
                                       vessel.value(QStringLiteral("name")).toString());
}

// SideEffectPort
quint64 MainController::beginRecipeRefresh() {
    return m_recipeApplyQueue.begin();
}

void MainController::finishRecipeRefresh(quint64 generation) {
    m_recipeApplyQueue.finishLater(this, generation, [this](bool current) {
        if (current) refreshRecipeWater();
    });
}

void MainController::reconcileRecipeHeaterOff() {
    if (!m_steamHeaterPolicy->recipeRequiresHeaterOff(m_recipeWiring.activeRecipe())
        || m_settings->brew()->selectedSteamPitcher() == SettingsBrew::HeaterOffPitcherIndex)
        return;
    // Restore and external edits have their own final send, just like activation.
    const QScopedValueRollback<bool> guard(m_applyingRecipe, true);
    setRecipeSteamPitcherOverride(SettingsBrew::HeaterOffPitcherIndex);
}

void MainController::publishRefreshedRecipe(bool steamChanged) {
    if (steamChanged)
        reconcileRecipeHeaterOff();
    emit activeRecipeChanged();
    if (steamChanged)
        applySteamSettings();
}

void MainController::deactivate() { deactivateRecipe(); }

void MainController::deactivateForProfileDivergence(qint64 recipeId,
                                                    const QString& recipeProfileTitle,
                                                    const QString& loadedProfileTitle) {
    DIAG_WARN(RECIPES, "MainController") << "restored/refreshed recipe" << recipeId
               << "names profile" << recipeProfileTitle
               << "but" << loadedProfileTitle
               << "is loaded - deactivating";
    deactivateRecipe();
}

void MainController::deactivateForIngredientDivergence(qint64 recipeId, bool pitcherGone) {
    DIAG_WARN(RECIPES, "MainController") << "restored/refreshed recipe" << recipeId
               << "names a" << (pitcherGone ? "pitcher" : "water vessel")
               << "that is not the live selection - deactivating";
    deactivateRecipe();
}

void MainController::applyRecipeBrewOverridesAndUpload(const QVariantMap& recipe) {
    // Compared, not "was one armed": an edit back to offset 0 arms nothing and
    // still has to reach the machine.
    const double uploadedTemperatureC = m_profileManager->getGroupTemperature();
    applyRecipeBrewOverrides(recipe);
    if (qAbs(m_profileManager->getGroupTemperature() - uploadedTemperatureC) > 0.1)
        m_profileManager->uploadCurrentProfile();
}

QString MainController::currentSteamSpecJson() const {
    if (!m_settings)
        return QString();
    auto* brew = m_settings->brew();
    QJsonObject o;
    bool waitForShot = false;
    // hasMilk is declared intent (a recipe field), not derivable from live
    // settings — carry it over from the active recipe when one is set.
    if (!m_recipeWiring.activeRecipe().isEmpty()) {
        const QJsonObject active = SteamHeaterPolicy::recipeSteam(m_recipeWiring.activeRecipe());
        waitForShot = active.value("waitForShot").toBool();
        if (active.contains("hasMilk"))
            o.insert("hasMilk", active.value("hasMilk"));
    }
    const QVariantMap pitcher = brew->getSteamPitcherPreset(brew->selectedSteamPitcher());
    if (SettingsBrew::isHeaterOffPitcher(pitcher)) {
        // "Heater off" is a CHOICE and has to be recorded as one, or it reads
        // back as a recipe that names no pitcher.
        o.insert("heaterOff", true);
    } else if (!pitcher.isEmpty()) {
        if (waitForShot)
            o.insert("waitForShot", true);
        o.insert("pitcherName", pitcher.value("name").toString());
        o.insert("durationSec", pitcher.value("duration").toInt());
        o.insert("flow", pitcher.value("flow").toInt());
        o.insert("temperatureC", pitcher.value("temperature").toDouble());
        if (pitcher.value("pitcherWeightG").toDouble() > 0)
            o.insert("pitcherWeightG", pitcher.value("pitcherWeightG").toDouble());
        if (pitcher.value("secondsPerGram").toDouble() > 0)
            o.insert("secondsPerGram", pitcher.value("secondsPerGram").toDouble());
    }
    if (brew->lastSteamMilkG() > 0)
        o.insert("milkWeightG", brew->lastSteamMilkG());
    return compactJson(o);
}

QString MainController::currentHotWaterSpecJson() const {
    const auto snapshot = m_recipeWater ? m_recipeWater->historySnapshot() : QJsonObject();
    return snapshot.isEmpty() ? QString() : compactJson(snapshot);
}

ShotMetadata MainController::buildShotMetadataFromSettings() const {
    // Every field here is sticky DYE state that describes the SETUP — the bean,
    // the grinder, the bag, the recipe — and is identical for a real shot and a
    // simulated one. Per-shot measurements (beanWeight, drinkWeight) and
    // per-shot provenance (yieldMode, yieldAnchorValue) are deliberately absent:
    // each caller supplies them, so the reasoning about where a weight comes
    // from stays next to the assignment.
    ShotMetadata metadata;
    metadata.beanBrand = m_settings->dye()->dyeBeanBrand();
    metadata.beanType = m_settings->dye()->dyeBeanType();
    metadata.roastDate = m_settings->dye()->dyeRoastDate();
    metadata.roastLevel = m_settings->dye()->dyeRoastLevel();
    metadata.grinderBrand = m_settings->dye()->dyeGrinderBrand();
    metadata.grinderModel = m_settings->dye()->dyeGrinderModel();
    metadata.grinderBurrs = m_settings->dye()->dyeGrinderBurrs();
    metadata.grinderSetting = m_settings->dye()->dyeGrinderSetting();
    metadata.equipmentId = m_settings->dye()->activeEquipmentId();
    metadata.rpm = m_settings->dye()->dyeGrinderRpm();
    metadata.drinkTds = m_settings->dye()->dyeDrinkTds();
    metadata.drinkEy = m_settings->dye()->dyeDrinkEy();
    metadata.espressoNotes = m_settings->dye()->dyeShotNotes();
    metadata.barista = m_settings->dye()->dyeBarista();
    metadata.beanBaseJson = m_settings->dye()->dyeBeanBaseData();
    // Coffee bag snapshot: which bag this shot was pulled with, and the
    // beans' freeze lifecycle at shot time (bean-bag-inventory).
    metadata.bagId = m_settings->dye()->activeBagId();
    metadata.frozenDate = m_settings->dye()->activeBagFrozenDate();
    metadata.defrostDate = m_settings->dye()->activeBagDefrostDate();
    metadata.storageHint = m_settings->dye()->activeBagStorageHint();
    metadata.openedDate = m_settings->dye()->activeBagOpenedDate();
    // Recipe provenance (add-recipes): the recipe active at shot time and
    // the steam spec in effect, so promote-from-shot round-trips the drink.
    metadata.recipeId = m_settings->dye()->activeRecipeId();
    metadata.steamJson = currentSteamSpecJson();
    metadata.hotWaterJson = currentHotWaterSpecJson();
    return metadata;
}

void MainController::copyToClipboard(const QString& text) {
    auto* cb = QGuiApplication::clipboard();
    if (cb) {
        cb->setText(text, QClipboard::Clipboard);
        DIAG_DEBUG(APP, "MainController") << "Copied to clipboard:" << text;
    }
}

void MainController::onShotSettingsReported(double deviceSteamTargetC, int deviceSteamDurationSec,
                                             double deviceHotWaterTempC, int deviceHotWaterVolMl,
                                             double deviceGroupTargetC) {
    // A drift episode that ends by the link going away must still produce a
    // terminal line. Nothing below pumps the event loop, so this is the only
    // connected check the resend needs.
    if (!m_device || !m_device->isConnected() || !m_settings) {
        if (m_shotSettingsDriftResendCount > 0) {
            logDriftEnd(m_driftGiveUpLog, QStringLiteral(
                "device gone with a resend outstanding — ladder abandoned, drift unresolved"));
            m_shotSettingsDriftResendCount = 0;
            flushDriftGiveUpLog();
        }
        return;
    }

    // What THIS report was expected to carry, not the newest write, or a burst
    // of writes reads as a dropped write. See DE1Device::m_pendingShotSettings.
    const double expectedSteam = m_device->expectedSteamTargetC();
    const int expectedDuration = m_device->expectedSteamDurationSec();
    const double expectedHotWaterTemp = m_device->expectedHotWaterTempC();
    const int expectedHotWaterVol = m_device->expectedHotWaterVolMl();
    const double expectedGroup = m_device->expectedGroupTargetC();
    const bool haveExpected = (expectedSteam >= 0.0 && expectedDuration >= 0
                               && expectedHotWaterTemp >= 0.0 && expectedHotWaterVol >= 0
                               && expectedGroup >= 0.0);

    // Sentinel values emitted by DE1Device on disconnect — skip, there's
    // nothing to compare against.
    if (deviceSteamTargetC < 0.0 || deviceGroupTargetC < 0.0
        || deviceSteamDurationSec < 0 || deviceHotWaterTempC < 0.0
        || deviceHotWaterVolMl < 0) {
        return;
    }

    // Same tolerance DE1Device matches in-flight echoes with.
    constexpr double kTempToleranceC = DE1Device::kShotSettingsTempToleranceC;

    // Compare reported against what WE WROTE — "did the DE1 honor this write?"
    // — never against a Settings-derived value. Several paths deliberately
    // write values diverging from Settings (startSteamHeating forces the heater
    // on regardless of the resolved heater policy, softStopSteam writes a 1s
    // timeout), and re-deriving would make the drift handler clobber them.
    // #746.
    const bool steamDrift = haveExpected &&
        std::abs(deviceSteamTargetC - expectedSteam) > kTempToleranceC;
    const bool durationDrift = haveExpected &&
        deviceSteamDurationSec != expectedDuration;
    const bool hotWaterTempDrift = haveExpected &&
        std::abs(deviceHotWaterTempC - expectedHotWaterTemp) > kTempToleranceC;
    const bool hotWaterVolDrift = haveExpected &&
        deviceHotWaterVolMl != expectedHotWaterVol;
    const bool groupDrift = haveExpected &&
        std::abs(deviceGroupTargetC - expectedGroup) > kTempToleranceC;

    // Skip before we've ever written — DE1's initial indication on subscribe
    // reflects its power-on state, not ours, and racing against that would
    // log a bogus drift on every connect.
    if (!haveExpected) {
        DRIFT_LOG(QString(
            "pre-commanded report ignored: "
            "reported(steam=%1C dur=%2s hw=%3C vol=%4ml group=%5C) — waiting for first write")
            .arg(deviceSteamTargetC, 0, 'f', 1)
            .arg(deviceSteamDurationSec)
            .arg(deviceHotWaterTempC, 0, 'f', 1)
            .arg(deviceHotWaterVolMl)
            .arg(deviceGroupTargetC, 0, 'f', 2));
        return;
    }

    if (!steamDrift && !durationDrift && !hotWaterTempDrift && !hotWaterVolDrift && !groupDrift) {
        if (m_shotSettingsDriftResendCount > 0) {
            logDriftEnd(m_driftGiveUpLog, QString(
                "resolved after %1 resend(s) — DE1 stored "
                "steam=%2C dur=%3s hw=%4C vol=%5ml group=%6C")
                .arg(m_shotSettingsDriftResendCount)
                .arg(deviceSteamTargetC, 0, 'f', 1)
                .arg(deviceSteamDurationSec)
                .arg(deviceHotWaterTempC, 0, 'f', 1)
                .arg(deviceHotWaterVolMl)
                .arg(deviceGroupTargetC, 0, 'f', 2));
            m_shotSettingsDriftResendCount = 0;
        }
        // Outside the count>0 guard on purpose: the flush's precondition is "a
        // tally exists", which flush() itself tests, not the counter.
        flushDriftGiveUpLog();
        return;
    }

    // Drift: the report matched no write still awaiting confirmation, so it is
    // the DE1's answer to our newest one and it does not carry what we sent.

    QString summary;
    if (steamDrift) {
        if (expectedSteam == 0.0 && deviceSteamTargetC > 0.0) {
            summary = QStringLiteral("steam heater ON at %1C but we commanded OFF")
                          .arg(deviceSteamTargetC, 0, 'f', 0);
        } else if (expectedSteam > 0.0 && deviceSteamTargetC == 0.0) {
            summary = QStringLiteral("steam heater OFF but we commanded %1C")
                          .arg(expectedSteam, 0, 'f', 0);
        } else {
            summary = QStringLiteral("steam target %1C but we commanded %2C")
                          .arg(deviceSteamTargetC, 0, 'f', 0)
                          .arg(expectedSteam, 0, 'f', 0);
        }
    }
    if (durationDrift) {
        QString note = QStringLiteral("steam duration %1s but we commanded %2s")
                           .arg(deviceSteamDurationSec).arg(expectedDuration);
        summary = summary.isEmpty() ? note : summary + QStringLiteral("; ") + note;
    }
    if (hotWaterTempDrift) {
        QString note = QStringLiteral("hot water temp %1C but we commanded %2C")
                           .arg(deviceHotWaterTempC, 0, 'f', 1)
                           .arg(expectedHotWaterTemp, 0, 'f', 1);
        summary = summary.isEmpty() ? note : summary + QStringLiteral("; ") + note;
    }
    if (hotWaterVolDrift) {
        QString note = QStringLiteral("hot water vol %1ml but we commanded %2ml")
                           .arg(deviceHotWaterVolMl).arg(expectedHotWaterVol);
        summary = summary.isEmpty() ? note : summary + QStringLiteral("; ") + note;
    }
    if (groupDrift) {
        QString note = QStringLiteral("group target %1C but we commanded %2C")
                           .arg(deviceGroupTargetC, 0, 'f', 2)
                           .arg(expectedGroup, 0, 'f', 2);
        summary = summary.isEmpty() ? note : summary + QStringLiteral("; ") + note;
    }

    DRIFT_LOG(QString(
        "DE1 reported settings other than the last write: %1 | "
        "reported(steam=%2C dur=%3s hw=%4C vol=%5ml group=%6C) "
        "commanded(steam=%7C dur=%8s hw=%9C vol=%10ml group=%11C)")
        .arg(summary)
        .arg(deviceSteamTargetC, 0, 'f', 1)
        .arg(deviceSteamDurationSec)
        .arg(deviceHotWaterTempC, 0, 'f', 1)
        .arg(deviceHotWaterVolMl)
        .arg(deviceGroupTargetC, 0, 'f', 2)
        .arg(expectedSteam, 0, 'f', 1)
        .arg(expectedDuration)
        .arg(expectedHotWaterTemp, 0, 'f', 1)
        .arg(expectedHotWaterVol)
        .arg(expectedGroup, 0, 'f', 2));

    // No rate limiter here. Each resend queues its own read-back
    // (DE1Device::resendLastShotSettings), so a still-drifting report is that
    // resend's answer and must advance the ladder; an "in flight" gate would
    // swallow it and stall the ladder at attempt 1. It cannot spin: it advances
    // only on a report.
    if (m_shotSettingsDriftResendCount >= kMaxDriftResendAttempts) {
        // Collapsed — see m_driftGiveUpLog. The first one warns; the rest are
        // counted and reported by whichever reset ends the episode.
        const QString text = QString(
            "giving up after %1 resend attempts — DE1 not honoring ShotSettings")
            .arg(m_shotSettingsDriftResendCount);
        LogCollapse::Collapsed collapsed;
        if (m_driftGiveUpLog.shouldLog(kDriftGiveUpLogKey, text,
                                       QDateTime::currentMSecsSinceEpoch(), &collapsed)) {
            DRIFT_WARN(text + LogCollapse::suffix(collapsed));
        }
        return;
    }

    m_shotSettingsDriftResendCount++;
    DRIFT_LOG(QString(
        "resending last ShotSettings payload (attempt %1 of %2)")
        .arg(m_shotSettingsDriftResendCount).arg(kMaxDriftResendAttempts));
    // Not sendMachineSettings(): re-deriving would clobber the deliberate
    // divergences described above (#746).
    m_device->resendLastShotSettings();
}

// Called right after each of the three ladder resets' resolution lines. Without
// it the tally would surface on the NEXT episode's first WARN — logcollapse.h's
// documented misattribution.
void MainController::flushDriftGiveUpLog()
{
    const LogCollapse::Collapsed collapsed =
        m_driftGiveUpLog.flush(kDriftGiveUpLogKey, QDateTime::currentMSecsSinceEpoch());
    if (collapsed.suppressed > 0) {
        DRIFT_INFO(QStringLiteral("ladder had already given up; %1 further drifting "
                                  "report(s) arrived over %2 s before this")
                       .arg(collapsed.suppressed)
                       .arg(collapsed.spanMs / 1000));
    }
}

void MainController::sendMachineSettings(const QString& reason) {
    if (!m_device || !m_device->isConnected() || !m_settings) return;

    const QString mmrReason = reason.isEmpty()
        ? QStringLiteral("sendMachineSettings") : reason;

    // Resolved, never derived here — SteamHeaterPolicy is the only place the
    // rule lives, and this SEND path must not mutate the inputs it reads.
    pushShotSettings(m_steamHeaterPolicy->commandedTemperatureC(), mmrReason);

    m_device->writeMMR(DE1::MMR::STEAM_FLOW, m_settings->brew()->steamFlow(), mmrReason);

    int flowValue = static_cast<int>(m_settings->brew()->flushFlow() * 10);
    m_device->writeMMR(DE1::MMR::FLUSH_FLOW_RATE, flowValue, mmrReason);

    int secondsValue = static_cast<int>(m_settings->brew()->flushSeconds() * 10);
    m_device->writeMMR(DE1::MMR::FLUSH_TIMEOUT, secondsValue, mmrReason);
}

void MainController::selectSteamPitcher(int index) {
    if (!m_settings) return;
    auto* brew = m_settings->brew();

    brew->setSelectedSteamCup(index);

    // Read after the selection: a different pitcher has just cleared the capture.
    // Only captured milk scales the time, never a load resting on the scale.
    const double milk = m_preparation ? m_preparation->sessionMeasuredMilkG() : 0.0;

    // Deliberately no `default`: -Wswitch makes a new state a build error.
    const SettingsBrew::PitcherApply applied = brew->applySteamPitcherValues(index, milk);
    switch (applied) {
    case SettingsBrew::PitcherApply::Missing:
        // A stale index wrote NOTHING, so steaming now would use parameters
        // nobody chose. Fail safe to cold.
        DIAG_WARN(STEAM, "MainController") << "steam pitcher" << index
                   << "no longer exists — leaving the heater cold rather than"
                      " steaming with stale values";
        m_steamHeaterPolicy->setEventPermission(false);
        break;
    case SettingsBrew::PitcherApply::HeaterOff:
        // A recipe change only controls idle heat during a live pour.
        if (!m_machineState || m_machineState->phase() != MachineState::Phase::Steaming)
            m_steamHeaterPolicy->setEventPermission(false);
        break;
    case SettingsBrew::PitcherApply::Applied:
        // Wake may auto-load a recipe during the descaling cooldown.
        if (!m_descaleHeaterHold)
            brew->setSteamDisabled(false);
        break;
    }
    if (!m_applyingRecipe)
        applySteamSettings();
}

bool MainController::selectWaterVessel(int index) {
    return m_recipeWater && m_recipeWater->selectVessel(index);
}

bool MainController::selectFlushPreset(int index) {
    if (!m_settings || !m_settings->brew())
        return false;
    return MachineControlPresets::selectFlushPreset(
        m_settings->brew(), index, [this] { applyFlushSettings(); });
}

void MainController::failSteamPageAction(const QString& action, const QString& message)
{
    emit steamPageActionFailed(action, message);
}

bool MainController::steamPageServicesAvailable(const QString& action)
{
    if (m_settings && m_settings->brew() && m_machineState && m_preparation
        && m_steamHeaterPolicy) {
        return true;
    }
    failSteamPageAction(action, QStringLiteral("Steam controls are unavailable right now."));
    return false;
}

bool MainController::steamPageOperationAllowed(const QString& action)
{
    if (!m_machineState->isOperating()
        || m_machineState->phase() == MachineState::Phase::Steaming) {
        return true;
    }
    failSteamPageAction(action,
                        QStringLiteral("Steam controls are unavailable during another machine operation."));
    return false;
}

bool MainController::prepareSteamPage()
{
    const QString action = QStringLiteral("steam-prepare");
    if (!steamPageServicesAvailable(action) || !steamPageOperationAllowed(action))
        return false;

    // Re-entering an already-running steam page must not reapply a pitcher or
    // send another heater command while the user is mid-session.
    if (m_machineState->phase() == MachineState::Phase::Steaming)
        return true;

    auto* brew = m_settings->brew();
    const int index = brew->selectedSteamPitcher();
    const QVariantMap preset = brew->getSteamPitcherPreset(index);
    if (preset.isEmpty()) {
        failSteamPageAction(action, QStringLiteral("The selected steam pitcher is no longer available."));
        return false;
    }

    if (!m_preparation->selectMode(QStringLiteral("steam"))) {
        failSteamPageAction(action, QStringLiteral("Steam preparation is unavailable right now."));
        return false;
    }

    selectSteamPitcher(index);
    if (!preset.value(QStringLiteral("disabled")).toBool())
        startSteamHeating(QStringLiteral("steampage-activated"));
    return true;
}

bool MainController::selectSteamPagePitcher(int index)
{
    const QString action = QStringLiteral("steam-select-pitcher");
    if (!steamPageServicesAvailable(action) || !steamPageOperationAllowed(action))
        return false;

    auto* brew = m_settings->brew();
    const QVariantMap preset = brew->getSteamPitcherPreset(index);
    if (preset.isEmpty()) {
        failSteamPageAction(action, QStringLiteral("That steam pitcher is no longer available."));
        return false;
    }
    const bool heaterOff = preset.value(QStringLiteral("disabled")).toBool();
    const bool steaming = m_machineState->phase() == MachineState::Phase::Steaming;
    if (steaming && heaterOff) {
        failSteamPageAction(action, QStringLiteral("The heater cannot be turned off from the live pitcher row."));
        return false;
    }

    selectSteamPitcher(index);
    if (heaterOff)
        return true;

    if (steaming) {
        // Keep a live selection coherent as one host operation: selection first
        // applies the preset to Settings, then both machine targets are pushed.
        setSteamTimeoutImmediate(brew->steamTimeout());
        setSteamFlowImmediate(brew->steamFlow());
    } else {
        startSteamHeating(QStringLiteral("steam-pitcher-selected"));
    }
    return true;
}

bool MainController::adjustSteamPageTimeout(int delta)
{
    const QString action = QStringLiteral("steam-adjust-time");
    if (!steamPageServicesAvailable(action) || !steamPageOperationAllowed(action))
        return false;
    if (delta != -5 && delta != 5) {
        failSteamPageAction(action, QStringLiteral("Steam time can only be adjusted in five-second steps."));
        return false;
    }

    auto* brew = m_settings->brew();
    const QVariantMap preset = brew->getSteamPitcherPreset(brew->selectedSteamPitcher());
    if (preset.isEmpty() || preset.value(QStringLiteral("disabled")).toBool()) {
        failSteamPageAction(action, QStringLiteral("A steam time is not available for the selected pitcher."));
        return false;
    }

    const qint64 adjustedTimeout = static_cast<qint64>(brew->steamTimeout()) + delta;
    const int newTimeout = static_cast<int>(qBound(qint64{5}, adjustedTimeout, qint64{SteamCalculations::MaximumSteamSeconds}));
    brew->setSteamTimeout(newTimeout);
    m_preparation->setMilkTimeLocked(false);
    if (m_machineState->phase() == MachineState::Phase::Steaming) {
        setSteamTimeoutImmediate(newTimeout);
    } else {
        startSteamHeating(delta < 0 ? QStringLiteral("decrease-5s")
                                   : QStringLiteral("increase-5s"));
    }
    return true;
}

void MainController::refreshSteamStopState()
{
    const bool wasSoftStopped = m_steamStopState.softStopped();
    const bool connected = m_device && m_device->isConnected();
    const bool rawSteam = connected && m_device->state() == DE1::State::Steam;
    m_steamStopState.observeMachine(connected, rawSteam);
    if (wasSoftStopped != m_steamStopState.softStopped())
        emit steamSoftStoppedChanged();
}

bool MainController::stopSteamPage(bool expectedSoftStopped)
{
    const QString action = QStringLiteral("steam-stop");
    if (!m_settings || !m_settings->hardware() || !m_device) {
        failSteamPageAction(action, QStringLiteral("Steam stop is unavailable right now."));
        return false;
    }

    refreshSteamStopState();
    const bool connected = m_device->isConnected();
    const bool rawSteam = connected && m_device->state() == DE1::State::Steam;
    if (!connected || !rawSteam || !m_device->isHeadless()) {
        failSteamPageAction(action, QStringLiteral("The machine is no longer in a stoppable steam state."));
        return false;
    }

    const bool wasSoftStopped = m_steamStopState.softStopped();
    const SteamStopState::Decision decision = m_steamStopState.request(
        connected, rawSteam, m_settings->hardware()->steamTwoTapStop(), expectedSoftStopped);
    if (decision == SteamStopState::Decision::Rejected) {
        failSteamPageAction(action, QStringLiteral("Steam stop state changed; refresh before stopping."));
        return false;
    }

    if (decision == SteamStopState::Decision::SoftStop) {
        // The host publishes the shared Purge state after dispatching soft stop.
        softStopSteam();
        if (wasSoftStopped != m_steamStopState.softStopped())
            emit steamSoftStoppedChanged();
        emit steamPageActionSucceeded(action, false);
        return true;
    }

    // Keep the soft-stop state latched through the purge transition.
    m_device->requestIdle();
    emit steamPageActionSucceeded(action, true);
    return true;
}

bool MainController::leaveSteamPage()
{
    const QString action = QStringLiteral("steam-back");
    const bool connected = m_device && m_device->isConnected();
    const bool rawSteam = connected && m_device->state() == DE1::State::Steam;
    if (rawSteam || (connected && m_machineState && m_machineState->isOperating())) {
        failSteamPageAction(action, QStringLiteral("The steam page cannot close during a machine operation."));
        return false;
    }

    // Settings remain navigable while the machine is disconnected.
    releaseSteamEventPermission();
    emit steamPageActionSucceeded(action, true);
    return true;
}

void MainController::setRecipeSteamPitcherOverride(int index) {
    if (!m_settings) return;
    // NoStandingPitcher leaves the existing selection untouched.
    const int select = m_settings->brew()->resolveRecipePitcherOverride(index);
    if (select != SettingsBrew::NoStandingPitcher)
        selectSteamPitcher(select);
}

void MainController::applySteamSettings() {
    sendMachineSettings(QStringLiteral("applySteamSettings"));
}

void MainController::applyHotWaterSettings() {
    sendMachineSettings(QStringLiteral("applyHotWaterSettings"));
    if (m_device && m_device->isConnected())
        m_device->writeMMR(DE1::MMR::HOT_WATER_FLOW_RATE,
                           m_settings->hardware()->hotWaterFlowRate(),
                           QStringLiteral("applyHotWaterSettings"));
}

void MainController::applySelectedWaterVessel()
{
    refreshRecipeWater();
    if (m_recipeWater) m_recipeWater->presetEdited();
}

QString MainController::recipeWaterStartError()
{
    refreshRecipeWater();
    return m_recipeWater ? m_recipeWater->startError(m_applyingRecipe || m_recipeApplyQueue.pending()) : QString();
}

void MainController::refreshRecipeWater(bool targetEdited)
{
    if (!m_recipeWater || m_applyingRecipe || m_recipeApplyQueue.pending()) return;
    m_recipeWater->recipeSetup(activeRecipeId(),
        parseHotWaterBlock(activeRecipe().value(QStringLiteral("hotWaterJson")).toString()),
        m_profileManager->configuredTargetWeight(), targetEdited);
}

void MainController::applyFlushSettings() {
    sendMachineSettings(QStringLiteral("applyFlushSettings"));
}

void MainController::drainDbWork(int timeoutMs, DrainReason reason) {
    // isDbWriteWorkIdle() on the shot history, not isDbWorkIdle(): the latter also
    // counts detached read/backup/import threads, which ~SerialDbWorker cannot
    // discard, so waiting on them would spend the budget for nothing. The other
    // three have no detached threads.
    const auto allIdle = [this]() {
        return (!m_shotHistory      || m_shotHistory->isDbWriteWorkIdle())
            && (!m_bagStorage       || m_bagStorage->isDbWorkIdle())
            && (!m_equipmentStorage || m_equipmentStorage->isDbWorkIdle())
            && (!m_recipeStorage    || m_recipeStorage->isDbWorkIdle());
    };

    const bool exiting = (reason == DrainReason::Exiting);

    // Log the quiet (common) path too, so "the drain ran and found nothing" is
    // distinguishable from "the drain never ran" — on Android this line is the
    // only evidence the suspend call site fires.
    if (allIdle()) {
        STORAGE_LOG_STDERR("Drain", exiting ? QStringLiteral("nothing queued at exit")
                                           : QStringLiteral("nothing queued at backgrounding"));
        return;
    }

    // Polled, not signalled: the workers count outstanding tasks in an atomic and
    // emit nothing when it reaches zero, so there is no edge to connect to.
    QEventLoop loop;
    QTimer poll;
    poll.setInterval(20);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&]() {
        if (allIdle())
            loop.quit();
    });
    QTimer::singleShot(timeoutMs, &loop, [&loop]() { loop.quit(); });
    poll.start();
    // ExcludeUserInputEvents is load-bearing: a second tap on Quit delivered inside
    // this loop reaches QCoreApplication::exit(), which exits EVERY loop in
    // data->eventLoops (qcoreapplication.cpp:1529-1533), abandoning the drain.
    loop.exec(QEventLoop::ExcludeUserInputEvents);

    if (allIdle()) {
        STORAGE_LOG_STDERR("Drain", exiting ? QStringLiteral("drained before exit")
                                           : QStringLiteral("drained before backgrounding"));
        return;
    }

    // Which storage is stuck is the only fact that makes this actionable.
    QStringList stuck;
    if (m_shotHistory      && !m_shotHistory->isDbWriteWorkIdle()) stuck << "shots";
    if (m_bagStorage       && !m_bagStorage->isDbWorkIdle())       stuck << "bags";
    if (m_equipmentStorage && !m_equipmentStorage->isDbWorkIdle()) stuck << "equipment";
    if (m_recipeStorage    && !m_recipeStorage->isDbWorkIdle())    stuck << "recipes";

    // Does NOT point at ~SerialDbWorker's "destroyed with N DB task(s) still
    // queued" line: that fires after AsyncLogger::uninstall() closed the log, so
    // it never reaches a submitted debug log. Nor does it claim the writes ARE
    // lost: ~SerialDbWorker quits and then WAITS, so a task in flight still
    // commits.
    // WARN only when exiting. Backgrounding fires on every app switch and the
    // app keeps running, so a timeout there is the ordinary outcome.
    if (exiting)
        STORAGE_WARN_STDERR("Drain", QString(
            "did not drain within %1 ms. Still busy: %2 - whether a queued write "
            "survives now depends on whether its worker reaches it before exit, and "
            "that outcome is not recorded in this log").arg(timeoutMs).arg(stuck.join(", ")));
    else
        STORAGE_LOG_STDERR("Drain", QString(
            "still pending after %1 ms at backgrounding. Still busy: %2 - the worker "
            "keeps running, so this is only a loss if the OS kills the process before "
            "it finishes").arg(timeoutMs).arg(stuck.join(", ")));
}

void MainController::applyAllSettings() {
    // Fresh connection — reset ShotSettings drift bookkeeping so a prior
    // session's exhausted retry budget doesn't permanently disable auto-heal.
    //
    // Say so when there was something to discard: zeroing the counter also
    // suppresses the next "resolved after N resend(s)" line.
    if (m_shotSettingsDriftResendCount > 0) {
        logDriftEnd(m_driftGiveUpLog,
                    QString("drift ladder reset by reconnect after %1 resend(s) — "
                            "the previous session's drift was never resolved")
                        .arg(m_shotSettingsDriftResendCount));
    }
    flushDriftGiveUpLog();
    m_shotSettingsDriftResendCount = 0;

    if (m_profileManager->currentProfile().mode() == Profile::Mode::FrameBased) {
        m_profileManager->uploadCurrentProfileOnConnect();
    }
    sendMachineSettings(QStringLiteral("applyAllSettings"));
    applyWaterRefillLevel();
    applyRefillKitOverride();
    applyFlowCalibration();

    // Note: heater tweaks are NOT sent here — matching de1app's save_settings_to_de1()
    // which does not call set_heater_tweaks(). They are sent on connection in
    // DE1Device::sendInitialSettings() and on user calibration changes via signal/slot.
}

void MainController::applyWaterRefillLevel() {
    if (!m_device || !m_device->isConnected() || !m_settings) return;

    // When the refill kit is active (forced on, or auto-detected), the kit keeps the
    // reservoir topped up — so suppress the firmware-side "Refill" phase by sending the
    // slider's floor value (3mm). If the reservoir does run nearly empty (e.g. kit
    // failure), the firmware will still raise Refill once raw level reaches 3mm.
    //
    // In auto-detect mode (override == 2), refillKitDetected starts at -1 until the
    // MMR read completes, so the first apply on connect uses the user's stored value;
    // a follow-up write fires from refillKitDetectedChanged once detection resolves.
    // Don't try to gate this on `detected != -1` — that would break the Force-Off path.
    const int kitOverride = m_settings->app()->refillKitOverride();
    const bool kitActive = (kitOverride == 1) ||
                           (kitOverride == 2 && m_device->refillKitDetected() == 1);
    const int effective = kitActive ? 3 : m_settings->app()->waterRefillPoint();

    m_device->setWaterRefillLevel(effective);
}

void MainController::applyRefillKitOverride() {
    if (!m_device || !m_device->isConnected() || !m_settings) return;

    // Values match de1app: 0=force off, 1=force on, 2=auto-detect
    int kitOverride = m_settings->app()->refillKitOverride();
    m_device->setRefillKitPresent(kitOverride);
}

void MainController::applyFlowCalibration() {
    m_profileManager->applyFlowCalibration();
}

void MainController::noteAutoFlowCalRejection(const QString& profileName,
                                              const QString& reason) {
    if (!m_settings || profileName.isEmpty())
        return;
    auto* cal = m_settings->calibration();
    cal->noteFlowCalRejection(profileName, reason);

    // Per-shot skips are logged at DEBUG where they happen. The CUMULATIVE case
    // — a profile that can never calibrate looks like one not yet pulled — is a
    // user-audience fact once a full batch has been rejected in a row, so INFO.
    // Repeated once per batch-worth of failures, not only at the first.
    const int rejected = cal->flowCalRejectedShots(profileName);
    const int batch = static_cast<int>(SettingsCalibration::kFlowCalBatchSize);
    if (rejected >= batch && rejected % batch == 0) {
        // Deliberately says "no measurement", not "no usable window": the
        // no-scale reason returns upstream of all window code, so naming a
        // window search would assert one that never ran.
        CAL_INFO("AutoFlow") << "no calibration measurement from the last" << rejected
                             << "shots of" << profileName << "—" << reason
                             << "; the multiplier will not move until this changes";
    }
}

void MainController::computeAutoFlowCalibration(double pouredMultiplier) {
    if (!m_settings || !m_shotDataModel || !m_profileManager || !m_device) {
        CAL_WARN("AutoFlow") << "skipped due to null pointer"
                   << "(settings:" << (m_settings != nullptr)
                   << "device:" << (m_device != nullptr)
                   << "shotDataModel:" << (m_shotDataModel != nullptr)
                   << "profileManager:" << (m_profileManager != nullptr) << ")";
        return;
    }
    if (!m_settings->calibration()->autoFlowCalibration()) {
        CAL_DETAIL("AutoFlow") << "disabled in settings";
        return;
    }

    const QString profileName = m_profileManager->baseProfileName();
    if (profileName.isEmpty()) {
        CAL_DETAIL("AutoFlow") << "skipped (no profile name set)";
        return;
    }
    // The multiplier currently in effect: the EMA baseline the batch median is
    // blended into, and the reference for the 3% deadband. NOT what the ideal is
    // computed from — that is the shot's own latched value.
    const double currentEffective =
        m_settings->calibration()->effectiveFlowCalibration(profileName);

    // FlowScale derives weight from the DE1's own pump model, so comparing machine flow
    // against it would be circular.
    const ScaleDevice* scale = m_machineState ? m_machineState->scale() : nullptr;
    if (!scale || !scale->realScaleConnected() || scale->isSimulated()) {
        // Counted (the MCP surface reads the count) but NOT logged: the [Scale]
        // lines already say no scale is connected, and noteAutoFlowCalRejection()'s
        // cumulative line carries the reason.
        noteAutoFlowCalRejection(profileName,
            QStringLiteral("no physical scale is connected — auto calibration needs real "
                           "weight data and cannot use the derived flow scale"));
        return;
    }

    const auto& weightFlowData = m_shotDataModel->weightFlowRateData();
    if (weightFlowData.isEmpty()) {
        CAL_DETAIL("AutoFlow") << "skipped (no scale weight data)";
        return;
    }

    // Reject shots where settled weight dropped significantly below the weight at SAW stop.
    // This indicates stream impact force was inflating scale readings during extraction,
    // which would produce an unreliable (too high) calibration multiplier.
    double weightAtStop = m_shotDataModel->weightAtStop();
    double finalWeight = m_shotDataModel->finalWeight();
    if (weightAtStop > 5.0 && finalWeight > 0 && finalWeight < weightAtStop - 3.0) {
        CAL_DETAIL("AutoFlow") << "skipped (weight dropped after stop:"
                 << weightAtStop << "g ->" << finalWeight << "g,"
                 << "delta:" << (weightAtStop - finalWeight) << "g — likely stream force artifact)";
        return;
    }

    const auto& flowData = m_shotDataModel->flowData();
    const auto& pressureData = m_shotDataModel->pressureData();
    if (flowData.size() < 10 || pressureData.size() < 10) {
        CAL_DETAIL("AutoFlow") << "skipped (insufficient data - flow:"
                 << flowData.size() << "pressure:" << pressureData.size() << ")";
        return;
    }

    // Algorithm thresholds
    constexpr double kMaxPressureChangeRate = 0.5;   // bar/sec - max dP/dt for "stable" pressure
    constexpr double kMinPressure = 1.5;             // bar - rejects empty-portafilter shots
    constexpr double kMinWeightFlow = 0.5;           // g/s - excludes dripping/dead time
    constexpr double kMinMachineFlow = 0.1;          // ml/s - excludes stalled flow
    constexpr double kMaxScaleDataGap = 1.0;         // seconds - max distance to nearest weight flow point
    constexpr double kMinWindowDuration = 1.5;       // seconds — shorter profiles (e.g. Adaptive v2) have brief steady phases
    constexpr int    kMinWindowSamples = 7;          // ~1.5s at 5Hz pressure sampling
    // Sanity lower bound, shared with the persistence bound that
    // setProfileFlowCalibration() enforces. (The UPPER bound is deliberately not
    // shared: it is firmware-dependent and tighter.)
    constexpr double kCalibrationMin = SettingsCalibration::kProfileFlowCalMin;
    // Sanity upper bound, set by the machine and its firmware. Values above the classic
    // 1.8 are legitimate on newer firmware but worth flagging to the user; on older
    // firmware they almost always indicate scale artefacts.
    const int fwBuild = m_device->firmwareBuildNumber();
    const double kCalibrationMax = m_device->model().maxAutoFlowCalibration(fwBuild);
    constexpr double kChangeThreshold = 0.03;        // 3% relative change required to update
    constexpr double kMaxSampleRatio = 2.5;          // per-sample machine/weight ratio — break window on extreme outliers
    constexpr double kMinSampleRatio = 0.4;          // (generous bounds: window-level check is tighter)
    constexpr double kMaxWindowRatio = 1.35;         // window-mean machine/weight ratio — reject if scale data is suspect
    constexpr double kMinWindowRatio = 0.75;         // (de1app GFC users get ~0.9-1.1 ratios on good data)
    constexpr double kMinWindowStartTime = 10.0;     // seconds — skip early extraction where LSLR weight flow
                                                     // lags behind actual flow, producing inflated ratios

    // 3-sample centered moving average on pressure for dpdt computation.
    // The DE1's PID causes rapid small pressure corrections (~0.1-0.2 bar per sample)
    // that exceed the dpdt threshold on flow profiles, producing artificially short
    // steady windows. Smoothing filters this PID jitter while preserving genuine
    // pressure transitions (frame changes, preinfusion→pour).
    QVector<double> smoothedPressure(pressureData.size());
    for (qsizetype i = 0; i < pressureData.size(); ++i) {
        if (i == 0 || i == pressureData.size() - 1) {
            smoothedPressure[i] = pressureData[i].y();
        } else {
            smoothedPressure[i] = (pressureData[i - 1].y()
                                   + pressureData[i].y()
                                   + pressureData[i + 1].y()) / 3.0;
        }
    }

    double bestStart = -1, bestEnd = -1;
    double bestSumMF = 0, bestSumWF = 0;
    qsizetype bestCount = 0;

    double winStart = -1;
    double winSumMF = 0, winSumWF = 0;
    qsizetype winCount = 0;
    double winLastT = -1;

    auto finishWindow = [&]() {
        if (winStart >= 0 && (winLastT - winStart) > (bestEnd - bestStart)) {
            bestStart = winStart;
            bestEnd = winLastT;
            bestSumMF = winSumMF;
            bestSumWF = winSumWF;
            bestCount = winCount;
        }
        winStart = -1;
        winCount = 0;
        winSumMF = 0;
        winSumWF = 0;
    };

    // Cursors for nearest-point/interpolation search (both arrays are time-sorted)
    qsizetype wfCursor = 0;
    qsizetype mfCursor = 1;
    int mfMissCount = 0;

    for (qsizetype i = 1; i < pressureData.size(); ++i) {
        double dt = pressureData[i].x() - pressureData[i - 1].x();
        if (dt <= 0) continue;
        double dpdt = qAbs(smoothedPressure[i] - smoothedPressure[i - 1]) / dt;
        // Use original pressure for minimum pressure check (smoothing could mask real drops)
        double pressure = pressureData[i].y();
        double t = pressureData[i].x();

        // Skip early extraction where LSLR weight flow hasn't converged yet.
        // The rolling regression lags behind actual flow for the first ~10-12s,
        // producing artificially low weight flow and inflated machine/weight ratios.
        if (t < kMinWindowStartTime) {
            continue;
        }

        // The minimum pressure rejects empty-portafilter / no-coffee shots where
        // water flows freely through the basket with near-zero back-pressure.
        if (dpdt > kMaxPressureChangeRate || pressure < kMinPressure) {
            finishWindow();
            continue;
        }

        // Find weight flow at this time (nearest point, using cursor since t increases monotonically)
        double wf = 0;
        double nearestDist = 1e9;
        for (qsizetype k = wfCursor; k < weightFlowData.size(); ++k) {
            double dist = qAbs(weightFlowData[k].x() - t);
            if (dist < nearestDist) {
                nearestDist = dist;
                wf = weightFlowData[k].y();
                wfCursor = k;
            } else {
                break;  // Past the nearest point, distances only increase from here
            }
        }

        if (nearestDist > kMaxScaleDataGap || wf < kMinWeightFlow) {
            finishWindow();
            continue;
        }

        double mf = 0;
        for (qsizetype j = mfCursor; j < flowData.size(); ++j) {
            if (flowData[j].x() >= t) {
                double t0 = flowData[j - 1].x();
                double t1 = flowData[j].x();
                double dt2 = t1 - t0;
                if (dt2 > 0) {
                    double frac = (t - t0) / dt2;
                    mf = flowData[j - 1].y() + frac * (flowData[j].y() - flowData[j - 1].y());
                } else {
                    mf = flowData[j].y();
                }
                mfCursor = j;
                break;
            }
        }

        if (mf < kMinMachineFlow) {
            if (mf == 0.0) mfMissCount++;  // Interpolation produced no match
            finishWindow();
            continue;
        }

        // Per-sample ratio guard: reject samples where machine/weight flow diverge
        // wildly, which indicates scale data hasn't caught up (smoothing delay) or
        // weight flow is from a stale/interpolated reading. Uses generous bounds
        // since individual samples are noisy; the tighter window-level check below
        // catches systematic issues.
        double sampleRatio = mf / wf;
        if (sampleRatio > kMaxSampleRatio || sampleRatio < kMinSampleRatio) {
            finishWindow();
            continue;
        }

        if (winStart < 0) {
            winStart = t;
        }
        winLastT = t;
        winSumMF += mf;
        winSumWF += wf;
        winCount++;
    }

    finishWindow();

    double windowDuration = bestEnd - bestStart;
    if (windowDuration < kMinWindowDuration || bestCount < kMinWindowSamples) {
        noteAutoFlowCalRejection(profileName,
            QStringLiteral("no stretch of the shot held pressure steady long enough to measure"));
        CAL_DETAIL("AutoFlow") << "no qualifying steady window found"
                 << "(duration:" << windowDuration << "samples:" << bestCount
                 << "flowInterpolationMisses:" << mfMissCount << ")";
        return;
    }

    double meanMachineFlow = bestSumMF / bestCount;
    double meanWeightFlow = bestSumWF / bestCount;
    double windowRatio = meanMachineFlow / meanWeightFlow;

    CAL_DETAIL("AutoFlow") << "steady window found"
             << "t=" << bestStart << "-" << bestEnd << "(" << windowDuration << "s,"
             << bestCount << "samples)"
             << "meanMachineFlow=" << meanMachineFlow
             << "meanWeightFlow=" << meanWeightFlow
             << "rawRatio=" << windowRatio
             << "currentFactor=" << currentEffective;

    // Guard against division by zero. Should be impossible since every sample
    // in the window passed the kMinWeightFlow (0.5 g/s) check.
    if (meanWeightFlow < 0.001) {
        CAL_WARN("AutoFlow") << "meanWeightFlow unexpectedly low ("
                   << meanWeightFlow << ") after qualifying window";
        return;
    }

    // Classify the pump-control mode active during the steady window. Since v6
    // this selects the off-target check (flow windows only), NOT the formula —
    // both modes compute the same ideal (docs/CLAUDE_MD/AUTO_FLOW_CALIBRATION.md,
    // "Why the pre-v6 formula converged on √e"). Hybrid profiles (e.g. ASL9-3 —
    // pressure declines + a flow-controlled tail) need window-level
    // classification: the steady window almost always lands in the pressure
    // declines, so anchoring to the tail's flow target produces false rejections.
    //
    // classifyAutoFlowCalWindow() uses the shot's PhaseMarker stream to find the
    // frames the window touched; with no markers (very short shots, legacy
    // data) it reports fallback to the profile-level scan.
    const auto& steps = m_profileManager->currentProfile().steps();
    QList<FrameTransition> transitions;
    {
        const auto& markers = m_shotDataModel->phaseMarkersList();
        transitions.reserve(markers.size());
        for (const auto& m : markers) {
            transitions.append({m.time, m.frameNumber});
        }
    }
    AutoFlowCalClassification cls = classifyAutoFlowCalWindow(
        steps, transitions, bestStart, bestEnd, meanMachineFlow);

    if (cls.mixedMode) {
        noteAutoFlowCalRejection(profileName,
            QStringLiteral("the steady part of the pour straddles a pressure-to-flow "
                           "transition, so there is no unambiguous anchor — a property of "
                           "the profile's shape, not of this shot"));
        CAL_DETAIL("AutoFlow") << "window spans mixed flow/pressure frames"
                 << "[" << cls.firstFrameInWindow << ".." << cls.lastFrameInWindow << "]"
                 << "— skipping (ambiguous target)";
        return;
    }

    double profileTargetFlow = 0;
    bool isFlowProfile = false;

    if (cls.fallbackToProfileScan) {
        // No phase markers — fall back to the profile-level scan. Skips
        // preinfusion frames, which are almost always flow-controlled even on
        // pressure profiles. Shares isActiveFlowFrame()/pickClosestFlowTarget()
        // with classifyAutoFlowCalWindow() so the two paths cannot drift.
        int preinfuseCount = m_profileManager->currentProfile().preinfuseFrameCount();
        QList<int> remainingIndices;
        for (qsizetype i = preinfuseCount; i < steps.size(); ++i) {
            remainingIndices.append(static_cast<int>(i));
            if (isActiveFlowFrame(steps[i])) {
                isFlowProfile = true;
            }
        }
        if (isFlowProfile) {
            profileTargetFlow = pickClosestFlowTarget(steps, remainingIndices, meanMachineFlow);
        }
        CAL_DETAIL("AutoFlow") << "no phase markers — profile-level scan"
                 << "mode:" << (isFlowProfile ? "flow" : "pressure");
    } else {
        isFlowProfile = cls.isFlowProfile;
        profileTargetFlow = cls.targetFlow;
        CAL_DETAIL("AutoFlow") << "window mode="
                 << (isFlowProfile ? "flow" : "pressure")
                 << "frames=[" << cls.firstFrameInWindow
                 << ".." << cls.lastFrameInWindow << "]"
                 << (isFlowProfile ? QString("target=%1 ml/s").arg(profileTargetFlow)
                                   : QString());
    }

    // Achieved-flow deviation check. A flow-controlled frame can carry a
    // pressure ceiling; when the puck needs more pressure than that to hold the
    // frame's target flow, the DE1 caps pressure instead and flow falls below
    // target for the rest of the frame. Such a window is SKIPPED — it measured
    // the pump model at a rate this profile does not pour at.
    //
    // Why skip rather than re-route through the other formula, and why the
    // check is undershoot-only: autoFlowCalWindowTargetCheck() in
    // autoflowcalclassifier.h, and docs/CLAUDE_MD/AUTO_FLOW_CALIBRATION.md.
    if (isFlowProfile) {
        AutoFlowCalTargetCheck targetCheck = autoFlowCalWindowTargetCheck(
            meanMachineFlow, profileTargetFlow, kAutoFlowCalDeviationThreshold);
        if (targetCheck.missedTarget) {
            CAL_DETAIL("AutoFlow") << "outcome=skipped reason=flow-below-target profile=" << profileName << "measured"
                     << meanMachineFlow << "ml/s vs target" << profileTargetFlow << "ml/s"
                     << "(" << (targetCheck.deviation * 100.0) << "% deviation, threshold"
                     << (kAutoFlowCalDeviationThreshold * 100.0) << "%)"
                     << "— skipping (window measured a flow rate this profile does not pour at)";
            noteAutoFlowCalRejection(profileName,
                QStringLiteral("every recent shot missed the frame's target flow — the pour is "
                               "capping before it reaches %1 ml/s").arg(profileTargetFlow));
            return;
        }
    }
    // Reports which control mode the window was in. Both modes now compute the
    // same ideal, so this is a diagnostic label, not a formula selector.
    const QString windowModeLabel = isFlowProfile
        ? QStringLiteral("flow")
        : QStringLiteral("pressure");

    // ONE ratio guard for both modes, on the two quantities the formula below
    // actually divides. Reject a window where reported flow and the scale's
    // weight flow disagree beyond [0.75, 1.35] — channeling, a slipping scale,
    // a cup knocked mid-pour. Since the off-target check above is
    // undershoot-only, an OVERSHOOTING window would otherwise drive the ideal
    // arbitrarily low.
    //
    // Guard the DENSITY-ADJUSTED ratio (density 0.963), not the raw one: `ideal`
    // is `C * weightFlow / (machineFlow * density)`, so `machineFlow * density /
    // weightFlow` is what bounds it. Guarding the raw ratio would move the band
    // to [0.722, 1.300] and newly reject an over-calibrated machine — precisely
    // the one that needs to come down.
    //
    // The band is a CAPTURE RANGE: it bounds `ideal` to `C * [0.741, 1.333]`, so
    // a batch cannot measure a pump-model error more than a third away from the
    // current multiplier. Two machines in AUTO_FLOW_CALIBRATION.md's table sit
    // near that edge at the default of 1.0, needing an extra batch or two.
    const double densityAdjustedRatio = windowRatio * kAutoFlowCalWaterDensity93C;
    if (densityAdjustedRatio > kMaxWindowRatio || densityAdjustedRatio < kMinWindowRatio) {
        // Both ratios, both named: the bound tests raw * density, so a reader
        // dividing the two raw flows gets a different number.
        CAL_DETAIL("AutoFlow") << windowModeLabel << "window density-adjusted ratio"
                 << densityAdjustedRatio << "(raw" << windowRatio << "x density"
                 << kAutoFlowCalWaterDensity93C << "; reported" << meanMachineFlow
                 << "ml/s vs weight" << meanWeightFlow
                 << "g/s) outside bounds [" << kMinWindowRatio << "," << kMaxWindowRatio
                 << "] - skipping (scale data or extraction suspect)";
        noteAutoFlowCalRejection(profileName,
            QStringLiteral("machine and scale disagreed on how much water was flowing"));
        return;
    }

    // One formula, both control modes:
    //
    //     ideal = pouredMultiplier * weightFlow / (reportedFlow * density)
    //
    // It evaluates to the DE1 pump model's error — water actually delivered
    // over water the model says was delivered — which is the number the stored
    // multiplier is meant to equal.
    //
    // Read docs/CLAUDE_MD/AUTO_FLOW_CALIBRATION.md, "Why the pre-v6 formula
    // converged on sqrt(e)", before changing this line: the target-anchored
    // expression it replaced rests on a plausible argument the data does not
    // support.
    //
    // pouredMultiplier is the shot-start latch rather than a live read:
    // reportedFlow carries the multiplier in effect DURING the pour, and the MCP
    // flow_calibration tool can write one mid-shot. A shot that never latched is
    // SKIPPED: a guessed multiplier would contaminate a median whose premise is
    // that every member was measured under the same one, and that shot saves
    // flow_calibration as NULL anyway.
    if (pouredMultiplier <= 0.0) {
        CAL_DETAIL("AutoFlow") << "no shot-start latch — skipping (cannot tell which"
                 << "multiplier this shot poured under, and guessing would contaminate"
                 << "the batch median)";
        noteAutoFlowCalRejection(profileName,
            QStringLiteral("the shot's start was not seen, so the multiplier it poured "
                           "under is unknown"));
        return;
    }
    const double rawIdeal = autoFlowCalIdeal(
        pouredMultiplier, meanWeightFlow, meanMachineFlow, kAutoFlowCalWaterDensity93C);

    if (!std::isfinite(rawIdeal)) {
        CAL_WARN("AutoFlow") << "computed non-finite value" << rawIdeal
                   << "(meanMachineFlow:" << meanMachineFlow
                   << "meanWeightFlow:" << meanWeightFlow
                   << "profileTargetFlow:" << profileTargetFlow
                   << "isFlowProfile:" << isFlowProfile << ")";
        return;
    }

    // The ideal scales with the current multiplier, so a legitimate window on an
    // already-high machine can exceed the bound. Report the clamp: a silently
    // clamped value in the batch median is a number nobody can explain later.
    double ideal = qBound(kCalibrationMin, rawIdeal, kCalibrationMax);
    if (!qFuzzyCompare(ideal, rawIdeal)) {
        CAL_WARN("AutoFlow") << "computed multiplier" << rawIdeal << "clamped to"
                   << ideal << "— outside sanity bounds [" << kCalibrationMin << ","
                   << kCalibrationMax << "]";
    }

    // On newer firmware, legitimate multipliers can exceed the classic 1.8 ceiling
    // (better pumps → higher genuine ratios). Warn so telemetry / user-visible UI can
    // flag shots where the computed value looks unusually high — helps catch scale bias
    // before it walks the calibration to absurd values.
    //
    // Tested against the RAW value, so the magnitude survives. Suppressed where
    // kCalibrationMax IS 1.8: the clamp warning above already reported the event.
    constexpr double kClassicCeiling = 1.8;
    if (rawIdeal > kClassicCeiling && kCalibrationMax > kClassicCeiling) {
        CAL_WARN("AutoFlow") << "computed multiplier" << rawIdeal
                   << "exceeds classic ceiling" << kClassicCeiling
                   << "— verify scale accuracy (firmware build:" << fwBuild << ")";
    }

    // Batched median accumulator: collect ideals across multiple shots at a constant C,
    // then update C using the batch median. This prevents the feedback loop where each
    // C update changes pump behavior, which changes puck dynamics, which changes the next
    // ideal — producing oscillation instead of convergence. The median also provides
    // natural outlier rejection (runaway shots, channeling anomalies).
    constexpr qsizetype kBatchSize = SettingsCalibration::kFlowCalBatchSize;

    m_settings->calibration()->appendFlowCalPendingIdeal(profileName, ideal);
    m_settings->calibration()->clearFlowCalRejections(profileName);
    QVector<double> pending = m_settings->calibration()->flowCalPendingIdeals(profileName);

    CAL_DETAIL("AutoFlow") << "outcome=accepted accumulated ideal" << ideal
             << "for" << profileName << "(" << pending.size() << "/" << kBatchSize << ")"
             << "window:" << windowDuration << "s," << bestCount << "samples"
             << "mode:" << windowModeLabel;

    if (pending.size() < kBatchSize) {
        return;
    }

    std::sort(pending.begin(), pending.end());
    qsizetype n = pending.size();
    double median = (n % 2 == 0)
        ? (pending[n / 2 - 1] + pending[n / 2]) / 2.0
        : pending[n / 2];

    m_settings->calibration()->clearFlowCalPendingIdeals(profileName);

    double computed = m_settings->calibration()->hasProfileFlowCalibration(profileName)
        ? kAutoFlowCalBatchEmaAlpha * median + (1.0 - kAutoFlowCalBatchEmaAlpha) * currentEffective
        : median;

    // Re-clamp after EMA. When the user has manually set the global multiplier above
    // kCalibrationMax (e.g. 3.0 via the manual UI vs. kCalibrationMax=2.7), currentEffective
    // falls back to that global for profiles without a per-profile value, and EMA can then
    // land outside [kCalibrationMin, kCalibrationMax]. Without this, setProfileFlowCalibration
    // would silently reject the write and auto-cal would stop converging for that profile.
    computed = qBound(kCalibrationMin, computed, kCalibrationMax);

    if (currentEffective > 0.01 && qAbs(computed - currentEffective) / currentEffective < kChangeThreshold) {
        CAL_INFO("AutoFlow") << "batch median" << median << "≈ current" << currentEffective
                 << "(computed" << computed << "< 3% change, skipping)";
        return;
    }

    double oldValue = currentEffective;
    if (!m_settings->calibration()->setProfileFlowCalibration(profileName, computed)) {
        CAL_WARN("AutoFlow") << "computed value" << computed
                   << "was rejected by settings for" << profileName;
        return;
    }
    applyFlowCalibration();

    CAL_INFO("AutoFlow") << "updated" << profileName
             << "from" << oldValue << "to" << computed
             << "(batch median:" << median << "from" << n << "ideals"
             << "alpha:" << kAutoFlowCalBatchEmaAlpha
             << "mode:" << windowModeLabel << ")";

    emit flowCalibrationAutoUpdated(m_profileManager->currentProfile().title(), oldValue, computed);

    // Helps new profiles converge faster.
    updateGlobalFromPerProfileMedian();
}

void MainController::updateGlobalFromPerProfileMedian() {
    QJsonObject map = m_settings->calibration()->allProfileFlowCalibrations();

    QVector<double> values;
    values.reserve(map.size());
    for (auto it = map.begin(); it != map.end(); ++it) {
        auto profileIt = std::find_if(m_profileManager->allProfiles().begin(), m_profileManager->allProfiles().end(),
            [&](const ProfileInfo& p) { return p.filename == it.key(); });
        if (profileIt != m_profileManager->allProfiles().end() && profileIt->beverageType == "espresso") {
            values.append(it.value().toDouble());
        }
    }

    if (values.isEmpty()) return;

    std::sort(values.begin(), values.end());

    // Remove outliers using IQR fence method (1.5x IQR from Q1/Q3)
    if (values.size() >= 4) {
        qsizetype n = values.size();
        double q1 = values[n / 4];
        double q3 = values[3 * n / 4];
        double iqr = q3 - q1;
        double lower = q1 - 1.5 * iqr;
        double upper = q3 + 1.5 * iqr;
        QVector<double> filtered;
        for (double v : values) {
            if (v >= lower && v <= upper) filtered.append(v);
        }
        if (filtered.size() >= 2) {
            values = filtered;
        }
        // If filtering leaves <2, keep unfiltered values (IQR unreliable with few data points)
    }

    qsizetype n = values.size();
    double median = (n % 2 == 0)
        ? (values[n/2 - 1] + values[n/2]) / 2.0
        : values[n/2];

    double current = m_settings->calibration()->flowCalibrationMultiplier();
    if (current > 0.01 && qAbs(median - current) / current < 0.02) return;

    m_settings->calibration()->setFlowCalibrationMultiplier(median);
    CAL_INFO("AutoFlow") << "updated global to espresso median" << median
             << "from" << values.size() << "espresso profiles"
             << "(" << map.size() << "total in map)";
}

void MainController::applyHeaterTweaks() {
    if (!m_device || !m_device->isConnected() || !m_settings) {
        DIAG_DEBUG(DE1, "MainController") << "applyHeaterTweaks: skipped (device connected:"
                 << (m_device && m_device->isConnected()) << ")";
        return;
    }

    const QString reason = QStringLiteral("applyHeaterTweaks");
    m_device->writeHeaterTweaks(reason);
    m_device->writeMMR(DE1::MMR::FAN_THRESHOLD, m_settings->hardware()->fanThreshold(), reason);
}

double MainController::getGroupTemperature() const {
    return m_profileManager->getGroupTemperature();
}

bool MainController::pushShotSettings(double steamTempC, const QString& reason,
                                      std::optional<int> steamSeconds) {
    if (!m_device || !m_device->isConnected() || !m_settings) {
        // Say so, so the log never claims a command that did not leave the app.
        DIAG_DEBUG(DE1, "MainController") << "pushShotSettings: skipped," << reason
                 << "(device connected:" << (m_device && m_device->isConnected()) << ")";
        return false;
    }

    // DE1Device records the write so onShotSettingsReported() can score the
    // machine's answer against it.
    sendShotSettings(*m_device, *m_settings->brew(), steamTempC, getGroupTemperature(),
                     reason, steamSeconds);
    return true;
}

double MainController::steamAutoFlushCountdown() const
{
    return m_steamAutoFlush ? m_steamAutoFlush->remainingSeconds() : 0.0;
}

void MainController::setTimingController(ShotTimingController* controller)
{
    m_timingController = controller;
    // shotProcessingReady is the shot's settled end: an americano's water waits for it.
    if (m_timingController && m_drinkSequence) {
        connect(m_timingController, &ShotTimingController::shotProcessingReady,
                m_drinkSequence, &DrinkSequenceController::onShotSettled);
    }
    // onShotEnded() waits for the scale to settle; a weight stop is known now.
    if (m_timingController)
        connect(m_timingController, &ShotTimingController::stoppedAtWeight, this, &MainController::markLiveShotStop);
}

void MainController::markLiveShotStop()
{
    if (!m_shotDataModel || !m_profileManager) return;
    const Profile& profile = m_profileManager->currentProfile();
    const double endSec = m_timingController && m_timingController->extractionDuration() > 0
        ? m_timingController->extractionDuration() : m_shotDataModel->rawTime();
    const double targetAtStop = m_timingController ? m_timingController->targetWeightAtStop() : 0.0;
    m_shotDataModel->markStepEndings(profile.steps(), FrameExit::ShotStop{
        shotStoppedBy(),
        targetAtStop > 0 ? targetAtStop
            : m_profileManager->hasShotSnapshot() ? m_profileManager->latchedTargetG() : profile.targetWeight(),
        profile.targetVolume(), endSec});
}

int MainController::pendingDrinkStep() const
{
    return static_cast<int>(m_drinkSequence ? m_drinkSequence->pendingStep()
                                            : DrinkSequenceController::Step::None);
}

bool MainController::drinkSequenceActive() const
{
    return m_drinkSequence && m_drinkSequence->isActive();
}

void MainController::skipPendingDrinkStep()
{
    if (m_drinkSequence)
        m_drinkSequence->skip();
}

void MainController::setSteamTemperatureImmediate(double temp) {
    if (!m_device || !m_device->isConnected() || !m_settings) return;

    m_settings->brew()->setSteamTemperature(temp);

    if (!m_descaleHeaterHold && m_settings->brew()->steamDisabled()) {
        m_settings->brew()->setSteamDisabled(false);
    }

    // Resolved, not `temp`: with the heater off, moving the target temperature
    // stores the new value without waking the boiler.
    pushShotSettings(m_steamHeaterPolicy->commandedTemperatureC(),
                     QStringLiteral("setSteamTemperatureImmediate"));

    DIAG_DEBUG(STEAM, "MainController") << "Steam temperature set to:" << temp;
}

void MainController::startSteamHeating(const QString& reason) {
    if (!m_settings) return;

    // The user asked for steam. Whatever the descale page captured is stale now.
    abandonDescaleHeaterHold();

    // An explicit steam action. Clear the transient veto and grant event
    // permission, then send what the policy resolves — which is now on, because
    // event permission outranks the remaining veto (a "Heater off" selection).
    m_settings->brew()->setSteamDisabled(false);
    m_steamHeaterPolicy->setEventPermission(true);

    const QString tag = reason.isEmpty() ? QStringLiteral("startSteamHeating") : reason;
    const double steamTemp = m_steamHeaterPolicy->commandedTemperatureC();
    // DE1's settings writer reports the actual write or elision, including this reason.
    (void)pushShotSettings(steamTemp, tag);

    // Steam flow rides along — it is part of the same steam spec.
    if (m_device && m_device->isConnected())
        m_device->writeMMR(DE1::MMR::STEAM_FLOW, m_settings->brew()->steamFlow(), tag);
}

void MainController::releaseSteamEventPermission() {
    if (!m_steamHeaterPolicy) return;
    m_steamHeaterPolicy->setEventPermission(false);
    // Re-resolve rather than sending 0: a user with Keep warm when idle on, or
    // a milk recipe still under way, keeps the boiler.
    pushShotSettings(m_steamHeaterPolicy->commandedTemperatureC(),
                     QStringLiteral("steam-event-ended"));
}

void MainController::turnOffSteamHeater() {
    if (!m_settings) return;

    // The transient veto, and the end of any steam event that was overriding it.
    m_settings->brew()->setSteamDisabled(true);
    m_steamHeaterPolicy->setEventPermission(false);

    if (pushShotSettings(m_steamHeaterPolicy->commandedTemperatureC(),
                         QStringLiteral("turnOffSteamHeater"))) {
        DIAG_DEBUG(STEAM, "MainController") << "Turned off steam heater (steamDisabled=true)";
    }
}

void MainController::beginDescaleHeaterHold() {
    if (!m_settings) return;

    // Snapshot ONCE, assert EVERY time: the veto can be cleared out from under a live hold
    // (selecting any pitcher does it deliberately, PitcherApply::Applied), so an early
    // return would leave the page claiming the heater is off over a heating boiler.
    if (!m_descaleHeaterHold) {
        snapshotForDescaleHeaterHold();
        m_descaleHeaterHold = true;
    }
    turnOffSteamHeater();
    DIAG_DEBUG(DE1, "MainController") << "Descale heater hold asserted (restoring steamDisabled ="
             << m_descaleHeaterHoldPrevSteamDisabled << "on release)";
}

void MainController::snapshotForDescaleHeaterHold() {
    // Snapshot the ONE input this hold disturbs and can legitimately put back: the
    // transient steamDisabled veto.
    //
    // Deliberately NOT the event permission: it means a steam action is under way RIGHT
    // NOW (steamheaterpolicy.h), and this hold routinely spans the hour the boiler takes to
    // reach 60 °C, so restoring a captured `true` would fabricate a grant that outranks
    // every veto.
    //
    // Deliberately NOT the selected pitcher either: turnOffSteamHeater() does not touch it,
    // and restoring it an hour later would override what the user has since chosen.
    m_descaleHeaterHoldPrevSteamDisabled = m_settings->brew()->steamDisabled();
}

void MainController::endDescaleHeaterHold() {
    if (!m_settings || !m_descaleHeaterHold) return;

    m_descaleHeaterHold = false;
    // Put the INPUT back and let the policy resolve, rather than asserting an on/off
    // outcome — and never via startSteamHeating(), which grants event permission that
    // short-circuits every veto and persists with nothing here to release it.
    m_settings->brew()->setSteamDisabled(m_descaleHeaterHoldPrevSteamDisabled);
    // One string with noquote(): streamed fragments get qDebug()'s separating spaces.
    DIAG_DEBUG(DE1, "MainController").noquote()
             << QStringLiteral("Descale heater hold released (steamDisabled restored to %1)")
                    .arg(m_descaleHeaterHoldPrevSteamDisabled ? QStringLiteral("true")
                                                              : QStringLiteral("false"));
}

// An explicit steam request outranks a descale hold: the user has asked for the boiler, so
// the snapshot taken when the descale page opened is no longer what they want restored.
// Abandoning the hold here stops a later release from re-applying a stale veto.
void MainController::abandonDescaleHeaterHold() {
    if (!m_descaleHeaterHold) return;
    m_descaleHeaterHold = false;
    DIAG_DEBUG(DE1, "MainController") << "Descale heater hold abandoned (explicit steam request)";
}

void MainController::toggleSteamHeater(const QString& reason) {
    if (steamHeaterOn())
        turnOffSteamHeater();
    else
        startSteamHeating(reason);
}

void MainController::setHotWaterFlowRateImmediate(int flow) {
    if (!m_device || !m_device->isConnected() || !m_recipeWater) return;

    m_recipeWater->adjustLiveFlow(flow);

    m_device->writeMMR(DE1::MMR::HOT_WATER_FLOW_RATE, flow,
                       QStringLiteral("setHotWaterFlowRateImmediate"));

    DIAG_DEBUG(DE1, "MainController") << "Hot water flow rate set to:" << flow;
}

void MainController::setSteamFlowImmediate(int flow) {
    if (!m_device || !m_device->isConnected() || !m_settings) return;

    m_settings->brew()->setSteamFlow(flow);

    // Unverified, like the other two sites that write 0x803828
    // (sendMachineSettings and startSteamHeating), so its assurance level does
    // not depend on which path touched it. On-device testing needed zero
    // retries across many slider drags; an MMR read is itself a write —
    // sendMMRReadRequest() writes 20 bytes to a005 (de1device.cpp:1009-1017); and
    // neither reference implementation verifies an MMR write (de1app's
    // mmr_write, de1_comms.tcl:1086; decaid's _mmrWriteRawPermitted,
    // unified_de1.mmr.dart:116), while both retry MMR reads.
    //
    // writeMMR's dedup cache (PR Kulitorum/Decenza#773) applies, so a slider
    // dragged back to its current value does not write at all.
    m_device->writeMMR(DE1::MMR::STEAM_FLOW, flow,
                       QStringLiteral("setSteamFlowImmediate"));

    DIAG_DEBUG(STEAM, "MainController") << "Steam flow set to:" << flow;
}

void MainController::setSteamTimeoutImmediate(int timeout) {
    if (!m_device || !m_device->isConnected() || !m_settings) return;

    m_settings->brew()->setSteamTimeout(timeout);

    pushShotSettings(m_settings->brew()->steamTemperature(),
                     QStringLiteral("setSteamTimeoutImmediate"));

    DIAG_DEBUG(STEAM, "MainController") << "Steam timeout set to:" << timeout;
}

void MainController::softStopSteam() {
    if (!m_device || !m_device->isConnected() || !m_settings) return;

    // This stops steam without triggering the purge sequence (which requestIdle() would do)
    // Does NOT save to settings - just sends the command
    pushShotSettings(m_settings->brew()->steamTemperature(), QStringLiteral("softStopSteam"),
                     1);  // 1 second - any elapsed time > 1 will trigger stop

    DIAG_DEBUG(STEAM, "MainController") << "Soft stop steam: sent 1-second timeout to trigger natural stop";
}

void MainController::reportShotStopReason(const QString& reason) {
    // #1161: only stored — the stop command itself is issued by the QML/device
    // path. shotStoppedBy() maps this to the persisted stoppedBy, with SAW/SAV
    // C++ state taking precedence.
    m_pendingStopReason = reason;
}

// #1161: classify why the shot ended so the dial-in advisor can discount
// manually-stopped shots. SAW and SAV are C++ ground truth and win, then QML
// "manual"; QML "weight" is a fallback for a weight stop the SAW flag missed. Anything
// else is "profileEnd": the profile ran its course OR the DE1's own button
// (BLE cannot distinguish them), so the consumer treats a sub-target
// "profileEnd" like "manual".
QString MainController::shotStoppedBy() const {
    if (m_timingController && m_timingController->wasSawTriggered())
        return QStringLiteral("weight");
    if (m_machineState && m_machineState->wasVolumeStopped())
        return QStringLiteral("volume");
    if (m_pendingStopReason == QStringLiteral("manual")
        || m_pendingStopReason == QStringLiteral("weight"))
        return m_pendingStopReason;
    return QStringLiteral("profileEnd");
}

QString MainController::shotStopReasonForPresentation() const {
    const QString stoppedBy = shotStoppedBy();
    return stoppedBy == QLatin1String("profileEnd") ? QStringLiteral("machine") : stoppedBy;
}

std::optional<ShotReviewSetup> MainController::currentShotReviewSetup() const {
    if (!m_settings || !m_profileManager) return std::nullopt;
    const auto* dye = m_settings->dye();
    ShotReviewSetup setup;
    setup.brew = m_profileManager->brewSettingsSnapshot();
    setup.beanBrand = dye->dyeBeanBrand();
    setup.beanType = dye->dyeBeanType();
    setup.roastDate = dye->dyeRoastDate();
    setup.roastLevel = dye->dyeRoastLevel();
    setup.beanBaseId = dye->dyeBeanBaseId();
    setup.beanBaseData = dye->dyeBeanBaseData();
    setup.barista = dye->dyeBarista();
    // targetWeight() can still expose a previous cycle's latch while an
    // asynchronous shot completion is settling. Resolve the live setup from
    // its inputs so this snapshot belongs to the cycle that just started.
    setup.targetG = m_profileManager->configuredTargetWeight();
    return setup;
}

bool MainController::reviewOperationInProgress() const {
    if (!m_machineState) return true;
    // The saved shot may still be finishing its own Ending phase when the
    // review opens. A later espresso cycle is checked independently by its ID.
    if (m_machineState->phase() == MachineState::Phase::Ending
        && m_lastSavedShotOperationId > 0
        && m_lastSavedShotOperationId == m_espressoOperationId)
        return false;
    return m_machineState->isOperating();
}

std::optional<ShotReviewSetup> MainController::shotReviewBaseline(qint64 shotId) const {
    if (shotId != m_lastSavedShotId) return std::nullopt;
    const auto current = currentShotReviewSetup();
    if (!current) return std::nullopt;
    return m_shotReviewBaselines.forReview(shotId, *current);
}

bool MainController::publishShotReviewPatch(const QVariantMap& patch,
                                             const QVariantMap& committedBag,
                                             const QVariantMap& committedRecipe) {
    if (!m_settings) return false;
    auto* dye = m_settings->dye();
    const qint64 recipeId = dye->activeRecipeId();
    if (recipeId > 0 && committedRecipe.value(QStringLiteral("id")).toLongLong() != recipeId)
        return false;
    const int bagId = patch.contains(QStringLiteral("bagId"))
        ? patch.value(QStringLiteral("bagId")).toInt() : dye->activeBagId();
    if (bagId > 0 && committedBag.value(QStringLiteral("id")).toInt() != bagId)
        return false;

    const QScopedValueRollback<bool> recipeGuard(m_applyingRecipe, true);
    const QScopedValueRollback<bool> reviewGuard(m_applyingShotReview, true);
    if (!dye->applyShotReviewPatch(patch, committedBag)) return false;
    if (recipeId > 0) {
        m_recipeWiring.setActiveRecipeCache(committedRecipe, bagId > 0 ? bagId : -1);
        const double recipeDose = committedRecipe.value(QStringLiteral("profileTitle")).toString().trimmed().isEmpty()
            ? 0.0 : committedRecipe.value(QStringLiteral("doseG")).toDouble();
        dye->setActiveRecipe(static_cast<int>(recipeId), recipeDose);
        emit activeRecipeChanged();
    }
    return true;
}

void MainController::onEspressoCycleStarted() {
    // Keep this exact per-cycle identity for async save completion. It is sent
    // over the paired UI service so an older database result cannot navigate
    // away from an operation that started while that save was still running.
    constexpr qint64 MaxSafeQmlInteger = 9007199254740991LL;
    m_espressoOperationId = m_espressoOperationId >= MaxSafeQmlInteger
        ? 1 : m_espressoOperationId + 1;
    m_recipeWater->bindEspresso(m_espressoOperationId);
    if (const auto setup = currentShotReviewSetup())
        m_shotReviewBaselines.started(m_espressoOperationId, *setup, currentHotWaterSpecJson());
    emit espressoOperationIdChanged();

    // #1161: clear the prior shot's QML-reported stop reason so it can't bleed
    // into this shot's stoppedBy, independent of QML/C++ signal ordering.
    m_pendingStopReason.clear();

    // The machine may have been started from the group head button, so we can only
    // abort here (during preheat) — before any water flows.
    // Gated on the SCALE simulator, not the DE1 one: DE1 simulation no longer
    // implies "no scale".
    //
    // savedScaleIsSimulated() excludes the simulator's synthetic primary, which
    // satisfies hasSavedScale() but is not a real scale.
    if (m_bleManager && !m_bleManager->isScaleSimulated()
        && m_bleManager->hasSavedScale() && !m_bleManager->savedScaleIsSimulated()) {
        const ScaleDevice* activeScale = m_machineState ? m_machineState->scale() : nullptr;
        if (!activeScale || !activeScale->realScaleConnected()) {
            bool profileNeedsScale = (m_profileManager->currentProfile().targetWeight() > 0);
            if (!profileNeedsScale) {
                for (const auto& step : m_profileManager->currentProfile().steps()) {
                    if (step.exitWeight > 0) {
                        profileNeedsScale = true;
                        break;
                    }
                }
            }
            if (profileNeedsScale) {
                DIAG_WARN(SHOT, "MainController") << "Shot aborted: saved scale is not connected and profile uses weight";
                if (m_device) {
                    m_device->requestState(DE1::State::Idle);
                }
                emit shotAbortedNoScale();
                return;
            }
            DIAG_DEBUG(SHOT, "MainController") << "Scale not connected but profile doesn't use weight - proceeding with shot";
        }
    }

    // Save previous shot if settling is still in progress — startShot() emits
    // shotProcessingReady synchronously, which triggers onShotEnded(). This must
    // happen BEFORE clearing the model or resetting m_extractionStarted, otherwise
    // the previous shot's data is lost.
    if (m_timingController) {
        m_timingController->setCurrentProfile(m_profileManager->currentProfilePtr());
        m_timingController->startShot();
    } else {
        DIAG_WARN(SHOT, "MainController") << "No timing controller!";
    }

    // Dispatch is queued, so stale profile commands go before anything this shot sends.
    // The tare counts: a built-in scale is zeroed through the machine's own queue.
    if (m_device)
        m_device->clearCommandQueue();
    if (m_timingController)
        m_timingController->tare();

    // Elapsed time comes from m_timingController->shotTime(), reset by
    // startShot() above, so there is no parallel anchor here.
    m_lastShotTime = 0;
    m_extractionStarted = false;
    m_lastFrameNumber = -1;
    m_lastSampleTime = 0;  // prior shot's last sample.timer would otherwise stale-out the inter-sample delta gate
    m_frameStartTime = 0;
    m_lastPressure = 0;
    m_prevPressure = 0;
    m_prevFlow = 0;
    m_prevValid = false;
    if (m_filteredGoalPressure != 0 || m_filteredGoalFlow != 0) {
        m_filteredGoalPressure = 0;
        m_filteredGoalFlow = 0;
        emit goalsChanged();
    }
    m_lastFlow = 0;
    if (m_shotDataModel) {
        m_shotDataModel->clear();
    }
    m_espressoStartedAt = QDateTime::currentSecsSinceEpoch();
    loadPriorShot();

    // The dose feeds puck absorption compensation.
    if (m_flowScale) {
        m_flowScale->tare();
        double dose = m_settings ? m_settings->dye()->dyeBeanWeight() : 0.0;
        m_flowScale->setDose(dose);
    }

    // First-shot heat, or a pitcher write lost in the clear above.
    if (m_device && (m_steamHeaterPolicy->espressoStarted() || m_device->shotSettingsNeedRetry()))
        pushShotSettings(m_steamHeaterPolicy->commandedTemperatureC(), QStringLiteral("espresso-start"));

    if (m_shotDebugLogger) {
        m_shotDebugLogger->startCapture();
        m_shotDebugLogger->logInfo(QString("Profile: %1").arg(m_profileManager->currentProfile().title()));
    }

    if (m_settings && m_settings->visualizer()->visualizerClearNotesOnStart()) {
        m_settings->dye()->setDyeShotNotes("");
    }
}

void MainController::onShotEnded() {
    const qint64 completedOperationId = m_processingEspressoOperations.isEmpty()
        ? 0 : m_processingEspressoOperations.dequeue().operationId;
    const QString waterSpec = m_shotReviewBaselines.waterSpec(completedOperationId);
    const auto reviewSetup = m_shotReviewBaselines.take(completedOperationId);
    bool waterSaveDispatched = false;
    const auto discardUnsavedWater = qScopeGuard([this, completedOperationId, &waterSaveDispatched] {
        if (waterSaveDispatched) return;
        m_waterResultJoin.discard(completedOperationId);
        m_drinkSequence->discardWaterForOperation(completedOperationId);
    });
    // Clear any mid-shot adjustment applied via bumpTargetWeight() so MachineState::targetWeight
    // matches the profile again before the next shot. Doing this at shot end (rather
    // than at next-shot start) avoids depending on signal-handler connection order.
    // Read first: the aborted-shot verdict judges against the target the shot
    // ended on, which a mid-shot bump moved away from the start-of-shot snapshot.
    const double liveStopTargetG = m_machineState ? m_machineState->targetWeight() : 0.0;
    if (m_machineState && m_profileManager) {
        m_machineState->setTargetWeight(m_profileManager->targetWeight());
    }

    // Clear filtered goals so CupFillView doesn't show stale tracking colors
    if (m_filteredGoalPressure != 0 || m_filteredGoalFlow != 0) {
        m_filteredGoalPressure = 0;
        m_filteredGoalFlow = 0;
        emit goalsChanged();
    }

    // Capture brew overrides before clearing temperature (used later when saving shot)
    // These ALWAYS have values - either user override or profile default
    double shotTemperatureOverride = 0.0;
    double shotTargetWeight = 0.0;
    QString shotYieldMode = YieldSpec::modeNone();
    double shotYieldAnchorValue = 0.0;

    if (m_settings) {
        if (m_settings->brew()->hasTemperatureOverride()) {
            shotTemperatureOverride = m_settings->brew()->temperatureOverride();
        } else {
            shotTemperatureOverride = m_profileManager->currentProfile().espressoTemperature();
        }

        // Yield: the shot's START-OF-SHOT snapshot — the resolved grams that
        // ran (yield_override stays the resolved-grams column every detector
        // reads) plus the anchor that produced them, stored as intent
        // (shots.yield_mode / yield_anchor_value) so a post-shot dose
        // correction cannot rewrite it.
        //
        // Read the SNAPSHOT, never the live session: this runs after SAW
        // settling, when the latch has released, so weighing the next dose
        // while the cup fills would turn a 1:2.5 shot that ran to 45 g into
        // a recorded 50 g.
        if (m_profileManager->hasShotSnapshot()) {
            shotTargetWeight = m_profileManager->latchedTargetG();
            shotYieldMode = m_profileManager->latchedYieldMode();
            shotYieldAnchorValue = m_profileManager->latchedYieldAnchorValue();
        } else if (m_profileManager->currentProfile().targetWeight() > 0) {
            // No snapshot (a shot that never signalled cycle-start): fall
            // back to the profile default.
            shotTargetWeight = m_profileManager->currentProfile().targetWeight();
        }
    }

    // Take the flow-cal latch NOW, before any early return below. It is armed
    // from espressoCycleStarted unconditionally (main.cpp), so a maintenance
    // rinse arms it too; left set, the NEXT shot whose cycle-start was missed
    // would stamp this cycle's multiplier.
    const double shotFlowCalibration =
        m_profileManager ? m_profileManager->takeFlowCalibrationLatch() : 0.0;

    if (!m_extractionStarted || !m_settings || !m_shotDataModel) {
        if (m_shotDebugLogger) {
            m_shotDebugLogger->stopCapture();
        }
        return;
    }

    // Machine maintenance cycles must not pollute shot history or post-shot review.
    // Shared tier (also gates the Visualizer and MCP uploads and the Shot Plan warning).
    if (m_profileManager) {
        const QString beverageType = m_profileManager->currentProfile().beverageType();
        if (Profile::isMaintenanceBeverageType(beverageType)) {
            // Log the skip — this gate has no other user-visible trace.
            DIAG_INFO(SHOT, "MainController") << "Skipping shot history for maintenance profile, beverage_type:" << beverageType;
            if (m_shotDebugLogger)
                m_shotDebugLogger->stopCapture();
            m_extractionStarted = false;
            return;
        }
    }

    // Use extraction end time (excludes SAW settling phase) for accurate duration.
    // extractionDuration() is set for all shots (SAW and non-SAW) in endShot().
    double duration = (m_timingController && m_timingController->extractionDuration() > 0)
        ? m_timingController->extractionDuration()
        : m_shotDataModel->rawTime();

    double doseWeight = m_settings->dye()->dyeBeanWeight();
    if (doseWeight <= 0 && m_profileManager->currentProfile().hasRecommendedDose())
        doseWeight = m_profileManager->currentProfile().recommendedDose();

    // Get final weight from timing controller (post-settling weight for SAW shots includes
    // drip after stop; for non-SAW shots this is the instantaneous weight at stop time).
    double finalWeight = 0;
    const auto& cumulativeWeight = m_shotDataModel->cumulativeWeightData();
    if (m_timingController && m_timingController->currentWeight() > 0) {
        finalWeight = m_timingController->currentWeight();
    } else if (!cumulativeWeight.isEmpty()) {
        finalWeight = cumulativeWeight.last().y();
    } else if (m_machineState) {
        // No scale data at all — estimate weight from volume: ml - 5 - dose*0.5
        // (5g waste tray loss + 50% of dose retained in wet puck)
        double cumulativeVolume = m_machineState->cumulativeVolume();
        double puckRetention = doseWeight > 0 ? doseWeight * 0.5 : 9.0;  // fallback 9g if no dose
        finalWeight = cumulativeVolume - 5.0 - puckRetention;
        if (finalWeight < 0) finalWeight = 0;
        DIAG_DEBUG(SHOT, "MainController") << "No scale weight recorded: estimated weight from" << cumulativeVolume << "ml ->" << finalWeight << "g";
    }

    // Record at the scale's real resolution (~0.1 g). The raw reading carries
    // float noise (e.g. 35.36518272805495 g); rounding once here, at the source,
    // covers every consumer.
    if (finalWeight > 0)
        finalWeight = std::round(finalWeight * 10.0) / 10.0;

    const double verdictTargetG = liveStopTargetG > 0.0 ? liveStopTargetG : shotTargetWeight;
    const decenza::ShotYield shotYield = decenza::resolveShotYield(
        duration, finalWeight, m_profileManager->currentProfile().targetWeight(),
        verdictTargetG);
    finalWeight = shotYield.recordedG;

    // Trim trailing zero-pressure samples from SAW settling period before saving.
    // During settling the DE1 reports 0 pressure/flow while the scale settles — these
    // cause a vertical drop to 0 at the end of the graph. Weight data is preserved.
    // NOTE: Must run before smoothWeightFlowRate() — smoothWeightFlowRate() snapshots
    // m_weightFlowRatePoints as the raw export copy before smoothing. Running trim first
    // ensures neither the smoothed nor raw copy includes trailing zeros.
    m_shotDataModel->trimSettlingData();

    // Smooth weight flow rate before saving (centered moving average, window=5, ≈ 2.2s at 5Hz).
    // The raw LSLR data from recording has staircase artifacts from 0.1g scale quantization;
    // this post-processing matches de1app's smoothing level for storage and visualizer export.
    m_shotDataModel->smoothWeightFlowRate();

    // Must run before stopCapture() so its debug output is included in the shot log.
    //
    // Gated on the aborted-shot verdict: an aborted shot (abortedshotclassifier.h)
    // is DISCARDED, so a rejection counted for it would point at a shot the user
    // cannot find anywhere.
    const bool shotWasAborted = shotYield.aborted;
    if (!shotWasAborted)
        computeAutoFlowCalibration(shotFlowCalibration);

    QString debugLog;
    if (m_shotDebugLogger) {
        m_shotDebugLogger->stopCapture();
        debugLog = m_shotDebugLogger->getCapturedLog();
    }

    ShotMetadata metadata = buildShotMetadataFromSettings();
    metadata.hotWaterJson = waterSpec;
    metadata.hotWaterResultJson = ShotWaterResult::fromMap(m_waterResultJoin.result(completedOperationId)).toJson();
    metadata.beanWeight = m_settings->dye()->dyeBeanWeight();
    // The yield is NOT set here: saveShot() takes it as the finalWeight
    // argument — see ShotMetadata in visualizeruploader.h for why the struct
    // deliberately has no drink-weight field.
    //
    // No enjoyment: a just-pulled shot has not been tasted, so it saves
    // unrated (ShotMetadata defaults to 0). See settings_dye.h.
    //
    // Yield anchor provenance (add-yield-ratio-anchor): what was MEANT,
    // alongside the resolved grams in shotTargetWeight (what ran).
    metadata.yieldMode = shotYieldMode;
    metadata.yieldAnchorValue = shotYieldAnchorValue;
    // The multiplier this shot POURED under — not a live read, which
    // computeAutoFlowCalibration() above may have just changed. 0 means the
    // shot never latched, and saves as NULL.
    metadata.flowCalibration = shotFlowCalibration;
    if (m_timingController)
        metadata.targetWeightAtStop = m_timingController->targetWeightAtStop();

    const QString stoppedBy = shotStoppedBy();
    markLiveShotStop();

    // For volume/timer-based profiles (targetWeight=0), use the actual final weight
    // so favorites can restore a meaningful yield target
    if (shotTargetWeight <= 0 && finalWeight > 0) {
        shotTargetWeight = finalWeight;
    }

    // Capture once so both the async callback and synchronous code use the same value
    bool showPostShot = m_settings->visualizer()->visualizerShowAfterShot();

    // Aborted-shot classifier: drop shots that did not start. Always on; the rule and its
    // evidence are in abortedshotclassifier.h.
    {
        const bool aborted = shotWasAborted;
        // The shot's one outcome line. Prefix deliberately NOT bracketed: a
        // leading "[token]" is the grammar of a registered subsystem marker.
        DIAG_INFO(SHOT, "MainController").noquote() << QStringLiteral("Shot save filter: extractionDurationSec=%1 finalWeightG=%2 "
                                                                     "targetWeightG=%3 stoppedBy=%4 verdict=%5 action=%6")
            .arg(QString::number(duration, 'f', 3),
                 // A discarded shot records nothing: report the weight that decided it.
                 QString::number(aborted ? shotYield.measuredG : finalWeight, 'f', 1),
                 verdictTargetG > 0 ? QString::number(verdictTargetG, 'f', 1) : QStringLiteral("none"),
                 stoppedBy,
                 aborted ? QStringLiteral("aborted") : QStringLiteral("kept"),
                 aborted ? QStringLiteral("discarded") : QStringLiteral("saved"));

        if (aborted) {
            emit shotDiscarded(duration, shotYield.measuredG);
            // Reset extraction flag so subsequent operations don't re-trigger shot logic.
            m_extractionStarted = false;
            return;
        }
    }

    if (m_shotHistory && m_shotHistory->isReady()) {
        if (m_savingShot) {
            DIAG_WARN(STORAGE, "MainController") << "Shot save already in progress, skipping";
        } else {
            m_savingShot = true;

            connect(m_shotHistory, &ShotHistoryStorage::shotSavedWithUuid, this,
                    [this, finalWeight, showPostShot, duration,
                     completedOperationId, reviewSetup, doseWeight, stampBagId = metadata.bagId,
                     waterResultIncluded = !metadata.hotWaterResultJson.isEmpty()](qint64 shotId, const QString& uuid) {
                // Stamp the actual dose onto the active bag ("last used with
                // this bag"), independent of save success. Sent after the save
                // so its committed row also carries the opened date the save
                // stamped. The yield is never stamped (add-yield-ratio-anchor):
                // it changes only through "Update Bag".
                if (m_bagStorage && bagIdIsSet(stampBagId)) {
                    QVariantMap stamp;
                    if (doseWeight > 0)
                        stamp.insert(QStringLiteral("doseWeightG"), doseWeight);
                    stamp.insert(QStringLiteral("lastUsedEpoch"), QDateTime::currentSecsSinceEpoch());
                    m_bagStorage->requestUpdateBag(stampBagId, stamp);
                }
                const auto waterWrite = m_waterResultJoin.saved(completedOperationId, shotId, uuid);
                if (!waterResultIncluded) persistWaterResult(waterWrite);
                if (shotId <= 0) m_drinkSequence->discardWaterForOperation(completedOperationId);
                m_savingShot = false;

                if (shotId > 0) {  // ShotHistoryStorage logs "Saved shot <id>"

                    m_lastSavedShotId = shotId;
                    m_lastSavedShotOperationId = completedOperationId;
                    m_shotReviewBaselines.saved(shotId, reviewSetup);
                    emit lastSavedShotIdChanged();

                    // `duration` and `finalWeight` are captured by value, so they
                    // describe THIS shot whatever the live models hold by now.
                    emit shotPersisted(shotId, duration, finalWeight);

                    // Uploaded from the saved row, so only a shot that saved is uploaded.
                    m_shotUploads->shotSaved(shotId);

                    m_settings->dye()->setDyeDrinkWeight(finalWeight);

                    // Bean/grinder info persists (sticky), but per-shot fields reset.
                    m_settings->dye()->setDyeShotNotes("");
                    m_settings->dye()->setDyeDrinkTds(0);
                    m_settings->dye()->setDyeDrinkEy(0);

                    m_settings->sync();

                    if (showPostShot) {
                        DIAG_DEBUG(SHOT, "MainController") << "Showing post-shot review page with shotId:" << shotId;
                        emit shotEndedShowMetadataForOperation(shotId, completedOperationId);
                    }
                } else {
                    DIAG_WARN(STORAGE, "MainController") << "Failed to save shot to history (returned" << shotId << ") - metadata preserved for next attempt";
                    // Deliberately NOT zeroing m_lastSavedShotId: a failed save
                    // does not change which stored shot is newest.

                    // Leave the espresso page either way; 0 tells the handler
                    // there is no shot to review (it must NOT open the prior
                    // shot via lastSavedShotId).
                    if (showPostShot) {
                        DIAG_WARN(STORAGE, "MainController") << "Shot save failed - leaving espresso page without a review target";
                        emit shotEndedShowMetadataForOperation(0, completedOperationId);
                    }
                }
            }, static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection));

            // Pulling a shot is what opens the bag: the save stamps the bag's
            // opened date before it records the bag's values.
            metadata.stampOpenedDate = true;

            waterSaveDispatched = true;
            m_shotHistory->saveShot(
                m_shotDataModel, m_profileManager->currentProfilePtr(),
                duration, finalWeight, doseWeight,
                metadata, debugLog,
                shotTemperatureOverride, shotTargetWeight, stoppedBy);

            // Pulling a shot with a recipe active bumps its MRU standing
            // (the idle pills order by last use, add-recipes).
            if (m_recipeStorage && metadata.recipeId > 0)
                m_recipeStorage->requestTouchLastUsed(metadata.recipeId);
        }
    } else {
        DIAG_WARN(STORAGE, "MainController") << "Could not save shot - history not ready!";

        // Leave the espresso page; 0 = no shot to review (see shotEndedShowMetadataForOperation).
        if (showPostShot) {
            emit shotEndedShowMetadataForOperation(0, completedOperationId);
        }
    }

    // The Shot Map is public: a simulated shot must not reach it.
    if (m_shotReporter && m_shotReporter->isEnabled() && !m_device->simulationMode()) {
        m_shotReporter->reportShot(m_profileManager->currentProfile().title(),
                                   QStringLiteral("Decent %1").arg(m_device->model().name()));
    }

    const auto& pressureData = m_shotDataModel->pressureData();
    const auto& flowData = m_shotDataModel->flowData();
    double finalPressure = pressureData.isEmpty() ? 0 : pressureData.last().y();
    double finalFlow = flowData.isEmpty() ? 0 : flowData.last().y();
    DIAG_DEBUG(SHOT, "MainController") << "Shot ended -"
             << "Duration:" << QString::number(duration, 'f', 1) << "s"
             << "Weight:" << QString::number(finalWeight, 'f', 1) << "g"
             << "Final P:" << QString::number(finalPressure, 'f', 2) << "bar"
             << "Final F:" << QString::number(finalFlow, 'f', 2) << "ml/s";

    // Auto-upload and shotEndedShowMetadataForOperation both happen in the
    // shotSaved callback above, once the row exists — never here.

    // Reset extraction flag so that subsequent Steam/HotWater/Flush operations
    // don't incorrectly trigger shot metadata page or upload
    m_extractionStarted = false;
}

void MainController::loadPriorShot()
{
    ++m_priorShotRequest;
    if (m_shotDataModel)
        m_shotDataModel->setPriorShot({});
    const QString choice = m_settings->graph()->priorShot();
    if (!m_shotHistory || m_espressoStartedAt == 0 || choice == QLatin1String("off"))
        return;
    // + 1: startShot() may have just saved the last shot, in this same second.
    m_shotHistory->requestPriorShotCurves(m_priorShotRequest,
                                          choice == QLatin1String("best") ? PriorShot::Best : PriorShot::Previous,
                                          m_profileManager->currentProfile(), buildShotMetadataFromSettings(),
                                          m_espressoStartedAt + 1);
}

void MainController::generateFakeShotData() {
    if (!m_shotDataModel) return;

    DIAG_DEBUG(SHOT, "DEV") << "Generating fake shot data for testing";

    m_shotDataModel->clear();

    const double sampleRate = 0.2;  // 5Hz = 0.2s between samples
    const double totalDuration = 30.0;
    const int numSamples = static_cast<int>(totalDuration / sampleRate);

    // Phase timings
    const double preinfusionEnd = 8.0;
    const double rampEnd = 12.0;
    const double steadyEnd = 25.0;

    auto noise = [](double range) {
        return (QRandomGenerator::global()->bounded(100) / 100.0) * range;
    };

    double prevWeight = 0.0;
    for (int i = 0; i < numSamples; i++) {
        double t = i * sampleRate;
        double temperature = 92.0 + noise(1.0);  // 92-93°C

        double pressure, flow, pressureGoal, flowGoal, weight;
        int frameNumber;

        if (t < preinfusionEnd) {
            // Preinfusion: low pressure, minimal flow
            double progress = t / preinfusionEnd;
            pressure = 2.0 + progress * 2.0 + noise(0.5);
            flow = 0.5 + progress * 1.0 + noise(0.5);
            pressureGoal = 4.0;
            flowGoal = 0.0;
            frameNumber = 0;
            weight = progress * 3.0;  // ~3g by end of preinfusion
        } else if (t < rampEnd) {
            // Ramp up: pressure rising to 9 bar
            double progress = (t - preinfusionEnd) / (rampEnd - preinfusionEnd);
            pressure = 4.0 + progress * 5.0 + noise(0.5);
            flow = 1.5 + progress * 1.5 + noise(0.5);
            pressureGoal = 9.0;
            flowGoal = 0.0;
            frameNumber = 1;
            weight = 3.0 + progress * 8.0;  // 3-11g
        } else if (t < steadyEnd) {
            // Steady extraction: ~9 bar, 2-2.5 ml/s flow
            double progress = (t - rampEnd) / (steadyEnd - rampEnd);
            pressure = 8.5 + noise(1.0);  // 8.5-9.5 bar
            flow = 2.0 + noise(0.5);  // 2.0-2.5 ml/s
            pressureGoal = 9.0;
            flowGoal = 0.0;
            frameNumber = 2;
            weight = 11.0 + progress * 25.0;  // 11-36g
        } else {
            // Taper/ending: pressure drops
            double progress = (t - steadyEnd) / (totalDuration - steadyEnd);
            pressure = 8.5 - progress * 6.0 + noise(0.5);
            flow = 2.0 - progress * 1.5 + noise(0.5);
            pressureGoal = 3.0;
            flowGoal = 0.0;
            frameNumber = 3;
            weight = 36.0 + progress * 4.0;  // 36-40g
        }

        double weightFlowRate = (i > 0) ? (weight - prevWeight) / sampleRate : 0.0;
        prevWeight = weight;

        // Simulation uses pressure mode (isFlowMode = false)
        m_shotDataModel->addSample(t, pressure, flow, temperature, temperature, pressureGoal, flowGoal, 92.0, 93.0, frameNumber, false);
        m_shotDataModel->addWeightSample(t, weight, weightFlowRate);
    }

    m_shotDataModel->addPhaseMarker(0.0, "Preinfusion", 0, false);
    m_shotDataModel->addPhaseMarker(preinfusionEnd, "Extraction", 1, false);
    m_shotDataModel->addPhaseMarker(steadyEnd, "Ending", 3, false);

    const double simulatedFinalWeight = 40.0;
    const double simulatedDoseWeight = 18.0;

    DIAG_DEBUG(SHOT, "DEV") << "Generated" << numSamples << "fake samples";

    if (m_shotHistory && m_shotHistory->isReady() && m_settings) {
        if (m_savingShot) {
            DIAG_WARN(SHOT, "DEV") << "Shot save already in progress, skipping simulated shot";
        } else {
            m_savingShot = true;

            // Same sticky DYE metadata a real shot records; only the dose is
            // per-shot here. The yield goes to saveShot() as an argument.
            ShotMetadata metadata = buildShotMetadataFromSettings();
            metadata.beanWeight = simulatedDoseWeight;

            double temperatureOverride = m_profileManager->currentProfile().espressoTemperature();
            double targetWeight = m_profileManager->currentProfile().targetWeight();

            connect(m_shotHistory, &ShotHistoryStorage::shotSaved, this, [this](qint64 shotId) {
                m_savingShot = false;
                const QString requestId = std::exchange(m_simulatedShotRequestId, {});

                if (shotId > 0) {
                    DIAG_DEBUG(SHOT, "DEV") << "Simulated shot saved to history with ID:" << shotId;
                    m_lastSavedShotId = shotId;
                    m_lastSavedShotOperationId = 0;
                    m_shotReviewBaselines.saved(shotId, std::nullopt);
                    emit lastSavedShotIdChanged();
                    if (!requestId.isEmpty())
                        emit simulatedShotRequestCompleted(requestId, true, shotId);

                    // Deliberately NOT setDyeDrinkWeight(): this shot's weight is
                    // invented, and that setting is real persisted user data.

                    m_settings->dye()->setDyeShotNotes("");
                    m_settings->dye()->setDyeDrinkTds(0);
                    m_settings->dye()->setDyeDrinkEy(0);
                    m_settings->sync();
                } else {
                    DIAG_WARN(SHOT, "DEV") << "Failed to save simulated shot to history";
                    if (!requestId.isEmpty())
                        emit simulatedShotRequestCompleted(requestId, false, 0);
                }
            }, static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection));

            // metadata.flowCalibration is deliberately left at 0 (= not
            // recorded): this shot's curves are invented, so no multiplier
            // produced them.
            m_shotHistory->saveShot(
                m_shotDataModel, m_profileManager->currentProfilePtr(),
                totalDuration, simulatedFinalWeight, simulatedDoseWeight,
                metadata, "[Simulated shot]",
                temperatureOverride, targetWeight);
        }
    }
}

bool MainController::requestSimulatedShotData(const QString& requestId)
{
    const bool simulationMode = m_device && m_device->simulationMode();
    const bool operating = m_machineState && m_machineState->isOperating();
    const bool flowing = m_machineState && m_machineState->isFlowing();
    const bool historyReady = m_shotHistory && m_shotHistory->isReady();
    const bool hasSettings = m_settings && m_settings->dye();
    const bool hasProfile = m_profileManager && m_profileManager->currentProfilePtr();
    if (requestId.isEmpty() || !MachineControlStartPolicy::simulatedShotCanRun(
            simulationMode, operating, flowing, m_savingShot || !m_simulatedShotRequestId.isEmpty(),
            historyReady, m_shotDataModel != nullptr, hasSettings, hasProfile))
        return false;

    m_simulatedShotRequestId = requestId;
    generateFakeShotData();
    if (m_savingShot)
        return true;
    if (m_simulatedShotRequestId == requestId)
        m_simulatedShotRequestId.clear();
    return false;
}

void MainController::clearCrashLog() {
    QString path = CrashHandler::crashLogPath();
    if (QFile::exists(path)) {
        QFile::remove(path);
        DIAG_DEBUG(APP, "MainController") << "Cleared crash log at" << path;
    }
}

void MainController::factoryResetAndQuit()
{
    DIAG_WARN(APP, "MainController") << "factoryResetAndQuit() - Starting factory reset";

    // So it can't serve during the wipe.
    if (m_shotServer) {
        m_shotServer->stop();
    }

    // So its files can be deleted.
    if (m_shotHistory) {
        m_shotHistory->close();
    }

    m_settings->factoryReset();

#ifdef Q_OS_ANDROID
    QJniObject::callStaticMethod<void>(
        "io/github/kulitorum/decenza_de1/StorageHelper",
        "requestUninstall",
        "()V");
#endif

    // QUEUED, not a direct call.
    //
    // This runs from a QML onClicked handler (SettingsHistoryDataTab.qml), and
    // QCoreApplication::quit() reaches aboutToQuit synchronously. aboutToQuit
    // pumps events (the BLE drain, drainDbWork()), and a nested event loop
    // beneath a live QML handler is the qFatal in qqmldata.cpp:415-441 that
    // aborted shipped iOS 2.0.0 (#1692). Posting it lands aboutToQuit on a
    // clean stack, as QQmlApplicationEngine does for Qt.quit()
    // (qqmlapplicationengine.cpp).
    QMetaObject::invokeMethod(qApp, &QCoreApplication::quit, Qt::QueuedConnection);
}

void MainController::bumpTargetWeight(double deltaG)
{
    if (!m_machineState) return;
    const double current = m_machineState->targetWeight();
    if (current <= 0.0) return;

    const auto phase = m_machineState->phase();
    if (phase != MachineState::Phase::Preinfusion && phase != MachineState::Phase::Pouring) {
        return;
    }

    // Zero disables stop-at-weight. Decreasing a live target must keep it armed,
    // and an unconditional clamp would do the opposite below the floor -- at
    // current 0.5 g a -5 g press would RAISE the target to 1.0 g.
    if (deltaG < 0.0 && !m_machineState->canDecreaseTargetWeight()) return;
    const double newTarget = std::max(MachineState::MinLiveTargetWeightG, current + deltaG);
    if (newTarget == current) return;
    DIAG_INFO(SHOT, "MainController").noquote() << "bumpTargetWeight: targetWeight"
                      << current << "->" << newTarget << "g (delta=" << deltaG << ")";
    m_machineState->setTargetWeight(newTarget);
    m_recipeWater->espressoTargetEdited(m_espressoOperationId, newTarget);
}

void MainController::bumpFlushSeconds(double deltaSec)
{
    if (!m_machineState || !m_settings) return;
    if (m_machineState->phase() != MachineState::Phase::Flushing) return;

    const double current = m_settings->brew()->flushSeconds();
    const double newSeconds = std::clamp(current + deltaSec, 1.0, 45.0);
    if (newSeconds == current) return;
    if (m_flushSecondsBeforeBump < 0.0)
        m_flushSecondsBeforeBump = current;
    DIAG_INFO(SHOT, "MainController").noquote() << "bumpFlushSeconds: flushSeconds"
                      << current << "->" << newSeconds << "s (delta=" << deltaSec << ")";
    // MachineState::checkStopAtTime() reads flushSeconds live, so a target already
    // behind the elapsed time ends the flush on the next sample.
    m_settings->brew()->setFlushSeconds(newSeconds);
    applyFlushSettings();
}

void MainController::onShotSampleReceived(const ShotSample& sample) {
    if (!m_shotDataModel || !m_machineState) {
        return;
    }

    MachineState::Phase phase = m_machineState->phase();

    bool isDispensingPhase = (phase == MachineState::Phase::Preinfusion ||
                              phase == MachineState::Phase::Pouring ||
                              phase == MachineState::Phase::Steaming ||
                              phase == MachineState::Phase::HotWater ||
                              phase == MachineState::Phase::Flushing);

    if (isDispensingPhase && m_lastSampleTime > 0) {
        // sample.timer is a 16-bit value (wraps at 65536/100 = 655.36 s);
        // a wrap during dispensing produces a hugely negative naive delta.
        // Unwrap before the bounded check so we don't drop a frame's worth
        // of FlowScale integration on every wrap.
        constexpr double kSampleTimerModSec = 65536.0 / 100.0;
        double deltaTime = sample.timer - m_lastSampleTime;
        if (deltaTime < 0) deltaTime += kSampleTimerModSec;
        if (deltaTime > 0 && deltaTime < 1.0) {
            m_machineState->onFlowSample(sample.groupFlow, deltaTime);

            // FlowScale is fed by MachineState only when it is the active scale (no physical
            // scale); no shadow feeding, to keep main-thread load down on slow devices.
        }
    }
    m_lastSampleTime = sample.timer;

    // Record steam data only while steam is actually flowing (isFlowing() is
    // true only for SubState::Steaming/Pouring). Purge/wind-down samples would
    // inflate rawTime() and skew SteamHealth's avg/peak metrics.
    bool steamFlowing = (phase == MachineState::Phase::Steaming
                         && m_machineState->isFlowing());
    if (steamFlowing && m_steamDataModel) {
        if (m_steamStartTimeMs == 0) {
            m_steamStartTimeMs = QDateTime::currentMSecsSinceEpoch();
            m_steamDataModel->clear();
            double flowGoal = m_settings->brew()->steamFlow() / 100.0;
            m_steamDataModel->addFlowGoalPoint(0, flowGoal);
            m_steamDataModel->addFlowGoalPoint(steamTimeLimit(*m_device, *m_settings->brew()), flowGoal);
            if (m_steamHealthTracker)
                m_steamHealthTracker->beginSession();
        }
        double t = (QDateTime::currentMSecsSinceEpoch() - m_steamStartTimeMs) / 1000.0;
        m_steamDataModel->addSample(t, sample.groupPressure, sample.groupFlow, sample.steamTemp);

        if (m_steamHealthTracker)
            m_steamHealthTracker->onSample(sample.groupPressure, sample.steamTemp);
    }

    // Settling samples are kept for the drip visualization.
    bool isEspressoPhase = (phase == MachineState::Phase::Preinfusion ||
                           phase == MachineState::Phase::Pouring);
    bool isSettling = m_timingController && m_timingController->isSawSettling();

    if (!isEspressoPhase && !isSettling) {
        return;
    }

    // Track the latest two sensor values for transition reason inference. The
    // previous sample is what gives FrameExit::inferReason its extrapolation
    // tolerance — see frameexitreason.h.
    m_prevPressure = m_lastPressure;
    m_prevFlow = m_lastFlow;
    m_prevValid = m_extractionStarted;
    m_lastPressure = sample.groupPressure;
    m_lastFlow = sample.groupFlow;

    // Determine active pump mode for current frame (to show only active goal
    // curve). Computed early so the values can be passed to ShotTimingController,
    // the single anchor for shot-elapsed time.
    double pressureGoal = sample.setPressureGoal;
    double flowGoal = sample.setFlowGoal;
    bool isFlowMode = false;
    {
        int fi = sample.frameNumber;
        const auto& steps = m_profileManager->currentProfile().steps();
        if (fi >= 0 && fi < steps.size()) {
            isFlowMode = steps[fi].isFlowControl();
            if (isFlowMode) {
                pressureGoal = 0;
            } else {
                flowGoal = 0;
            }
        }
    }

    // Forward to ShotTimingController FIRST so its m_displayTimeBase anchor
    // and its own m_extractionStarted are up to date before shotTime() is read
    // below. One anchor keeps phase markers and graph points on the same t=0;
    // otherwise the two could disagree by one inter-sample interval.
    if (m_timingController) {
        m_timingController->onShotSample(sample, pressureGoal, flowGoal, sample.setTempGoal,
                                          sample.frameNumber, isFlowMode);
    }

    double time = m_timingController ? m_timingController->shotTime() : 0.0;
    m_lastShotTime = time;

    bool isExtracting = (phase == MachineState::Phase::Preinfusion ||
                        phase == MachineState::Phase::Pouring ||
                        phase == MachineState::Phase::Ending);

    if (isExtracting && !m_extractionStarted) {
        m_extractionStarted = true;
        m_frameStartTime = time;
        m_shotDataModel->markExtractionStart(time);
    }

    if (m_filteredGoalPressure != pressureGoal || m_filteredGoalFlow != flowGoal) {
        m_filteredGoalPressure = pressureGoal;
        m_filteredGoalFlow = flowGoal;
        emit goalsChanged();
    }

    // Not during preheating: frame numbers are unreliable then.
    if (isExtracting && sample.frameNumber >= 0 && sample.frameNumber != m_lastFrameNumber) {
        QString frameName;
        int frameIndex = sample.frameNumber;

        const auto& steps = m_profileManager->currentProfile().steps();
        if (frameIndex >= 0 && frameIndex < steps.size()) {
            frameName = steps[frameIndex].name;
        }

        if (frameName.isEmpty()) {
            frameName = QString("F%1").arg(frameIndex);
        }

        // The machine reported a non-zero frame without the app ever having
        // seen frame 0 — the firmware skip ShotAnalysis' skip-first-frame
        // detector catches, observed live. Name the firmware build: it is
        // reported against specific builds (#1813 cites v1333 and v1352).
        if (m_lastFrameNumber < 0 && sample.frameNumber > 0) {
            DIAG_WARN(DE1, "MainController") << "extraction opened at frame" << sample.frameNumber
                       << "- frame 0 never reported by the machine (firmware skip)"
                       << "firmwareBuild:" << (m_device ? m_device->firmwareBuildNumber() : 0)
                       << "t:" << time;
        }

        QString transitionReason;
        int prevFrameIndex = m_lastFrameNumber;
        if (prevFrameIndex >= 0 && prevFrameIndex < steps.size()) {
            const ProfileFrame& prevFrame = steps[prevFrameIndex];
            const double frameElapsed = time - m_frameStartTime;

            FrameExit::Inputs in;
            in.exitIf = prevFrame.exitIf;
            in.exitType = prevFrame.exitType;
            in.exitPressureOver = prevFrame.exitPressureOver;
            in.exitPressureUnder = prevFrame.exitPressureUnder;
            in.exitFlowOver = prevFrame.exitFlowOver;
            in.exitFlowUnder = prevFrame.exitFlowUnder;
            in.configuredSeconds = prevFrame.seconds;
            in.pressure = m_lastPressure;
            in.flow = m_lastFlow;
            in.prevPressure = m_prevPressure;
            in.prevFlow = m_prevFlow;
            in.prevValid = m_prevValid;
            in.frameElapsedSec = frameElapsed;
            in.weightExit = m_timingController
                && m_timingController->wasWeightExit(prevFrameIndex);

            const FrameExit::Result exit = FrameExit::inferReason(in);
            transitionReason = exit.reason;

            if (exit.extrapolated) {
                DIAG_DEBUG(SHOT, "MainController") << "Frame" << prevFrameIndex
                         << "exit confirmed by extrapolation - exitType:" << prevFrame.exitType
                         << "pressure:" << m_lastPressure << "(prev" << m_prevPressure << ")"
                         << "flow:" << m_lastFlow << "(prev" << m_prevFlow << ")"
                         << "recorded as" << transitionReason;
            } else if (transitionReason.endsWith(QStringLiteral("_unconfirmed"))) {
                DIAG_DEBUG(SHOT, "MainController") << "Frame" << prevFrameIndex
                         << "exit reason unconfirmed - exitType:" << prevFrame.exitType
                         << "pressure:" << m_lastPressure << "(prev" << m_prevPressure << ")"
                         << "flow:" << m_lastFlow << "(prev" << m_prevFlow << ")"
                         << "recorded as" << transitionReason;
            }

            // Frame 0 ending unconfirmed and shorter than the detector's
            // cutoff is the exact shape that makes
            // ShotAnalysis::detectSkipFirstFrame badge the shot "First step
            // skipped". The cutoff comes from the detector's own helper, so
            // this line predicts the badge exactly. (The detector also requires
            // 2+ frames, which any frame change proves.)
            const double skipCutoffSec =
                ShotAnalysis::skipFirstFrameCutoffSec(prevFrame.seconds);
            if (prevFrameIndex == 0 && frameElapsed < skipCutoffSec
                && transitionReason.endsWith(QStringLiteral("_unconfirmed"))) {
                DIAG_WARN(DE1, "MainController") << "frame 0 ended at" << frameElapsed
                           << "s unconfirmed, under the" << skipCutoffSec
                           << "s skip cutoff - skip-first-frame badge will fire."
                           << "exitType:" << prevFrame.exitType
                           << "thresholds P>" << prevFrame.exitPressureOver
                           << "P<" << prevFrame.exitPressureUnder
                           << "F>" << prevFrame.exitFlowOver
                           << "F<" << prevFrame.exitFlowUnder
                           << "samples P:" << m_prevPressure << "->" << m_lastPressure
                           << "F:" << m_prevFlow << "->" << m_lastFlow
                           << "configuredSeconds:" << prevFrame.seconds
                           << "firmwareBuild:" << (m_device ? m_device->firmwareBuildNumber() : 0);
            }
        }

        m_shotDataModel->addPhaseMarker(time, frameName, frameIndex, isFlowMode, transitionReason);
        m_shotDataModel->markStepEndings(steps, std::nullopt);
        m_frameStartTime = time;
        m_lastFrameNumber = sample.frameNumber;
        m_currentFrameName = frameName;  // Store for accessibility QML binding

        emit frameChanged(frameIndex, frameName, transitionReason);
    }

    // Skip adding sensor data to graph during settling — DE1 reports 0 pressure/flow
    // while the scale settles, which draws a vertical drop to 0 on the live graph.
    // Weight data still flows — ShotTimingController::weightSampleReady connects
    // directly to ShotDataModel::addWeightSample in main.cpp, bypassing this function.
    if (isSettling) {
        return;
    }

    // Two transposable pairs of same-typed °C args: (headTemp, mixTemp) and
    // (setTempGoal, setMixTempGoal). A consistent swap of both stays plausible
    // — mix does run above basket — so label them at the call site.
    m_shotDataModel->addSample(time, sample.groupPressure,
                               sample.groupFlow,
                               /*temperature*/ sample.headTemp,
                               /*mixTemp*/ sample.mixTemp,
                               pressureGoal, flowGoal,
                               /*temperatureGoal*/ sample.setTempGoal,
                               /*temperatureMixGoal*/ sample.setMixTempGoal,
                               sample.frameNumber, isFlowMode);
}

void MainController::onScaleWeightChanged(double weight) {
    if (!m_machineState) {
        return;
    }

    // Weight processing (LSLR, SOW, per-frame exits) is handled by WeightProcessor
    // on a dedicated worker thread, feeding ShotTimingController via flowRatesReady.

    // FlowScale comparison logging, to validate the puck absorption model.
    // Disabled with a real scale (5Hz main-thread load on slow devices), and with the
    // simulated one, where FlowScale never receives flow samples.
    if (m_flowScale && m_extractionStarted && m_settings && m_settings->useFlowScale() &&
        m_machineState->scale() == m_flowScale) {
        MachineState::Phase phase = m_machineState->phase();
        if (phase == MachineState::Phase::Preinfusion ||
            phase == MachineState::Phase::Pouring ||
            phase == MachineState::Phase::Ending) {
            double rawFlow = m_flowScale->rawFlowIntegral();
            // Unbracketed: "[token]" is subsystem-marker grammar.
            DIAG_DEBUG(SHOT, "MainController").nospace() << "FlowScale Compare: "
                << "time=" << QString::number(m_lastShotTime, 'f', 1) << "s"
                << " est=" << QString::number(weight, 'f', 1) << "g"
                << " raw=" << QString::number(rawFlow, 'f', 1) << "g"
                << " phase=" << (phase == MachineState::Phase::Preinfusion ? "PI" : "Pour");
        }
    }
}

bool MainController::isSawSettling() const {
    return m_timingController ? m_timingController->isSawSettling() : false;
}

void MainController::processVisualizerBeanRepair()
{
    if (!m_visualizer || !m_shotHistory || !m_shotHistory->isReady())
        return;

    AppSettings s;
    if (s.value(QStringLiteral("visualizer/username")).toString().isEmpty()
        || s.value(QStringLiteral("visualizer/password")).toString().isEmpty()) {
        // Logged so a reader of the log can tell "no account" from "never ran".
        // Once per run without an account: every bag change re-enters here.
        if (!m_beanRepairSkipLogged) {
            m_beanRepairSkipLogged = true;
            DIAG_DEBUG(VISUALIZER, "MainController") << "Visualizer bean repair skipped (no credentials)";
        }
        return;
    }
    m_beanRepairSkipLogged = false;

    // No run-once flag and no library walk: the queue IS the state. Shots are
    // flagged where their bag's borrowed canonical link is dropped (migration 38
    // and the storage rule), and each flag is cleared once the server confirms
    // that shot needs nothing. The result handler is connected once, at setup.
    m_shotHistory->requestPendingBeanRepairs();
}

void MainController::persistWaterResult(const std::optional<ShotWaterJoin::Write>& write)
{
    if (write && m_shotHistory)
        m_shotHistory->requestUpdateShotWaterResult(write->shotId, write->uuid, write->result);
}
