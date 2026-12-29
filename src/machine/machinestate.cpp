#include "core/diagnosticlogging.h"
#include "machinestate.h"

#include "core/logtags.h"
#include "models/machinemodel.h"
#include "sawlogging.h"
#include "../ble/de1logging.h"
#include "../ble/de1device.h"
#include "../ble/scaledevice.h"
#include "../ble/scales/scaletypeids.h"
#include "../ble/scales/scalelogging.h"
#include "../core/settings.h"
#include "../core/settings_calibration.h"  // currentScaleType()/setServingScale() — settings.h
                                           // only forward-declares the domain sub-objects
#include "../core/settings_brew.h"
#include "../controllers/shotsettings.h"
#include "../controllers/shottimingcontroller.h"
#include <algorithm>
#include <QDateTime>
#include <QDebug>
#include <QMetaEnum>
#include <QUuid>

// Aliased, never copied — see de1logging.h.
#define STANDBY_LOG(msg)  DE1_LOG_TAGGED("StandbySwitch", msg)
#define STANDBY_INFO(msg) DE1_INFO_TAGGED("StandbySwitch", msg)

MachineState::MachineState(DE1Device* device, QObject* parent)
    : QObject(parent)
    , m_device(device)
    , m_controlContextId(QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    m_weightEmitTimer.start();
    m_flowRateEmitTimer.start();

    // hotWaterTargetWeight() reads m_phase.
    connect(this, &MachineState::phaseChanged, this, &MachineState::hotWaterTargetWeightChanged);

    connect(this, &MachineState::phaseChanged, &m_warmupTimer,
            [this] { m_warmupTimer.onPhaseChanged(static_cast<MachinePhase>(m_phase)); });
    connect(&m_warmupTimer, &WarmupTimer::remainingSecChanged,
            this, &MachineState::warmupRemainingSecChanged);

    // Trailing-edge timers: on fire, QML re-reads the getter and gets the latest cached value.
    m_weightTrailingTimer = new QTimer(this);
    m_weightTrailingTimer->setSingleShot(true);
    m_weightTrailingTimer->setInterval(100);
    connect(m_weightTrailingTimer, &QTimer::timeout, this, [this]() {
        m_weightEmitTimer.restart();
        emit scaleWeightChanged();
    });

    m_flowRateTrailingTimer = new QTimer(this);
    m_flowRateTrailingTimer->setSingleShot(true);
    m_flowRateTrailingTimer->setInterval(100);
    connect(m_flowRateTrailingTimer, &QTimer::timeout, this, [this]() {
        m_flowRateEmitTimer.restart();
        emit scaleFlowRateChanged();
    });

    m_shotTimer = new QTimer(this);
    m_shotTimer->setInterval(100);
    connect(m_shotTimer, &QTimer::timeout, this, &MachineState::onShotTimerTick);

    // How long Error_NoAC must persist to count as the standby switch. 6 s is OUR estimate:
    // one field observation of a spurious episode of "about three seconds" (firmware
    // v1363, #1893), plus margin. de1app is NOT precedent — see the standbySwitchOpen note.
    m_noAcSettleTimer = new QTimer(this);
    m_noAcSettleTimer->setSingleShot(true);
    m_noAcSettleTimer->setInterval(6000);
    connect(m_noAcSettleTimer, &QTimer::timeout, this, [this]() {
        m_noAcSettled = true;
        updatePhase();
    });

    if (m_device) {
        connect(m_device, &DE1Device::stateChanged, this, &MachineState::onDE1StateChanged);
        connect(m_device, &DE1Device::subStateChanged, this, &MachineState::onDE1SubStateChanged);
        connect(m_device, &DE1Device::connectedChanged, this, &MachineState::updatePhase);
        connect(m_device, &DE1Device::woke, &m_warmupTimer, &WarmupTimer::onWoke);
        connect(m_device, &DE1Device::initialStateReported, this, [this] {
            // Steam can also report Heating, but its timing is unrelated to the group.
            const auto state = m_device->state();
            if (isHeating() && (state == DE1::State::Idle || state == DE1::State::SchedIdle))
                m_warmupTimer.onConnectedHeating();
        });
        connect(m_device, &DE1Device::shotSampleReceived, &m_warmupTimer, &WarmupTimer::onShotSample);
        // standbySwitchOpen's firmware gate: firmwareBuildNumber() is 0 until an MMR read lands,
        // after a STATE_INFO that may already report Error_NoAC. Error_NoAC latches, so nothing
        // else would re-evaluate it. de1app covers this gap with an `after 6000` timer
        // (de1_de1.tcl); this is the event-based equivalent.
        connect(m_device, &DE1Device::firmwareVersionChanged, this, &MachineState::updatePhase);
        connect(m_device, &DE1Device::initialSettingsComplete, this, &MachineState::syncStopWeight);
        connect(m_device, &DE1Device::idleRequested, this, [this]() { m_appStoppedShot = true; });

        // The device may already be connected (e.g. simulator mode).
        updatePhase();
    }
}

MachineState::~MachineState() {
    // Settings outlives MachineState in tests that build both on the stack, so a dangling
    // closure would make a later currentScaleType() a use-after-free.
    if (m_settings && m_settings->calibration())
        m_settings->calibration()->setServingScaleTypeProvider(nullptr);
}

bool MachineState::isFlowing() const {
    if (m_phase == Phase::Steaming && m_device) {
        DE1::SubState subState = m_device->subState();
        return subState == DE1::SubState::Steaming ||
               subState == DE1::SubState::Pouring;
    }

    // Transport (air purge) and PistonPurge are excluded: no scale participates and no UI
    // reads their shotTime.
    return m_phase == Phase::Preinfusion ||
           m_phase == Phase::Pouring ||
           m_phase == Phase::HotWater ||
           m_phase == Phase::Flushing ||
           m_phase == Phase::Descaling ||
           m_phase == Phase::Cleaning;
}

bool MachineState::isHeating() const {
    return m_phase == Phase::Heating;
}

bool MachineState::isReady() const {
    // Heating included: de1app does no state check and lets the firmware decide, so users
    // can queue operations while the machine warms up.
    return m_phase == Phase::Ready || m_phase == Phase::Idle ||
           m_phase == Phase::Sleep || m_phase == Phase::Heating;
}

bool MachineState::isOperating() const {
    return m_phase != Phase::Disconnected && m_phase != Phase::Sleep && m_phase != Phase::Idle
           && m_phase != Phase::Heating && m_phase != Phase::Ready && m_phase != Phase::Refill;
}

bool MachineState::isEspressoPhase(Phase phase) {
    return phase == Phase::EspressoPreheating || phase == Phase::Preinfusion
        || phase == Phase::Pouring || phase == Phase::Ending;
}

double MachineState::shotTime() const {
    if (m_timingController && isEspressoPhase(m_phase)) {
        return m_timingController->shotTime();
    }
    if (m_shotTimer->isActive() && m_shotStartTime > 0) {
        qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_shotStartTime;
        return elapsed / 1000.0;
    }
    return m_shotTime;
}

QString MachineState::phaseString() const {
    QMetaEnum metaEnum = QMetaEnum::fromType<Phase>();
    return QString::fromLatin1(metaEnum.valueToKey(static_cast<int>(m_phase)));
}

ScaleDevice* MachineState::scale() const {
    return m_scale;
}

void MachineState::setScale(ScaleDevice* scale) {
    if (m_scale == scale) {
        // Without this guard each call stacks connections that are never disconnected,
        // congesting the main thread over days.
        if (m_scale) {
            emit scaleWeightChanged();
            emit scaleFlowRateChanged();
        }
        return;
    }

    if (m_waterCapturing) {
        if (m_waterSettling) finishWaterCapture();
        else m_waterScaleValid = false;
    }
    if (m_scale) {
        disconnect(m_scale, nullptr, this, nullptr);
        m_weightTrailingTimer->stop();
        m_flowRateTrailingTimer->stop();
    }

    m_scale = scale;
    // The window describes ONE device's sample stream; carrying it across a swap
    // would mix two scales' readings into one stillness verdict.
    resetAutoTareWindow();

    if (m_scale) {
        connect(m_scale, &ScaleDevice::weightChanged,
                this, &MachineState::onScaleWeightChanged);
        // Separate slot: the settle window counts sample ARRIVALS, and weightChanged is
        // deduped on value, so a perfectly still cup would never fill it (#1176). Routing
        // samples into onScaleWeightChanged would run that slot twice per changed sample,
        // once per signal (scaledevice.cpp:126-130).
        connect(m_scale, &ScaleDevice::weightSampleReceived,
                this, &MachineState::onScaleWeightSample);
        connect(m_scale, &ScaleDevice::weightChanged, this, [this](double) {
            if (m_weightEmitTimer.elapsed() >= 100) {  // 10Hz cap
                m_weightEmitTimer.restart();
                m_weightTrailingTimer->stop();
                emit scaleWeightChanged();
            } else if (!m_weightTrailingTimer->isActive()) {
                m_weightTrailingTimer->start();
            }
        });
        // activeScaleType() changes when the link comes up or drops.
        connect(m_scale, &ScaleDevice::connectedChanged,
                this, &MachineState::activeScaleTypeChanged);
        connect(m_scale, &ScaleDevice::connectedChanged, this, [this] {
            if (m_waterCapturing && !m_scale->isConnected()) {
                m_waterSawLearningEligible = false;
                if (m_waterSettling) {
                    m_waterWeightClosed = true;
                    finishWaterCapture();  // no more samples are coming
                } else {
                    m_waterScaleValid = false;
                }
            }
        });
        emit scaleWeightChanged();
        emit scaleFlowRateChanged();
    }

    syncStopWeight();
    emit activeScaleTypeChanged();
}

// The machine keeps its stop weight across power cycles and other apps write it too, so it is
// set on every connection and at every shot start, and cleared whenever the app does the
// stopping.
void MachineState::syncStopWeight() {
    // Settled when the shot starts: a scale that arrives or drops out mid-shot must not leave
    // it with two stops, or with none.
    if (!isEspressoPhase(m_phase)) {
        m_machineStopsAtWeight = m_scale
            && m_scale->type() == ScaleTypeIds::scaleTypeId(ScaleType::Integrated);
    }
    if (m_device)
        m_device->setIntegratedScaleStopWeight(m_machineStopsAtWeight ? m_targetWeight : 0.0);
}

void MachineState::syncServingScale() {
    // A closure, not a pushed value: connectedChanged fires independently of a change of
    // scale, so a pushed value could go stale. Raw identity only; the fallback belongs to
    // SettingsCalibration.
    if (!m_settings || !m_settings->calibration())
        return;
    m_settings->calibration()->setServingScaleTypeProvider([this]() -> QString {
        return m_scale && m_scale->isConnected() ? m_scale->type() : QString();
    });
}

QString MachineState::activeScaleType() const {
    // QML-only forwarder; must never become a second implementation. The saved-type
    // fallback for a virtual scale is safe only for PREDICTION: the isFlowScale() guard in
    // ShotTimingController::onSettlingComplete() keeps flow-derived shots out of learning.
    return m_settings && m_settings->calibration()
               ? m_settings->calibration()->currentScaleType() : QString();
}

QString MachineState::activeScaleName() const {
    const QString saved = m_settings ? m_settings->scaleType() : QString();
    const QString active = activeScaleType();

    // The user's own label may be a custom name.
    if (active == saved)
        return m_settings ? m_settings->scaleName() : QString();

    const QString name = ScaleTypeIds::scaleTypeNameForId(active);
    return name.isEmpty() ? (m_settings ? m_settings->scaleName() : QString()) : name;
}


void MachineState::setSettings(Settings* settings) {
    if (m_settings == settings) return;
    if (m_settings) {
        disconnect(m_settings, nullptr, this, nullptr);
        disconnect(m_settings->brew(), nullptr, this, nullptr);
    }

    m_settings = settings;

    // activeScaleType() falls back to the SAVED scale whenever the serving one is virtual,
    // the common case. Without these, a primary-scale change would leave the Calibration
    // tab showing one pool while its reset button cleared another.
    if (m_settings) {
        connect(m_settings, &Settings::scaleTypeChanged,
                this, &MachineState::activeScaleTypeChanged);
        connect(m_settings, &Settings::scaleNameChanged,
                this, &MachineState::activeScaleTypeChanged);
        // A vessel picked mid-pour replaces the target the -/+ was relative to.
        connect(m_settings->brew(), &SettingsBrew::waterVolumeChanged, this, [this]() {
            m_hotWaterTargetAdjustG = 0.0;
            emit hotWaterTargetWeightChanged();
        });
    }

    syncServingScale();
    emit activeScaleTypeChanged();
}

void MachineState::setTimingController(ShotTimingController* controller) {
    m_timingController = controller;
    if (m_timingController) {
        connect(m_timingController, &ShotTimingController::shotTimeChanged,
                this, &MachineState::shotTimeChanged);
        connect(m_timingController, &ShotTimingController::tareCompleteChanged,
                this, &MachineState::onTimingControllerTareComplete);
    }
}

void MachineState::setTargetWeight(double weight) {
    if (m_targetWeight != weight) {
        m_targetWeight = weight;
        syncStopWeight();
        emit targetWeightChanged();
    }
}

void MachineState::setTargetVolume(double volume) {
    if (m_targetVolume != volume) {
        m_targetVolume = volume;
        emit targetVolumeChanged();
    }
}

double MachineState::hotWaterTargetWeight() const {
    const double saved = m_settings ? m_settings->brew()->waterVolume() : 0.0;
    return m_phase == Phase::HotWater ? saved + m_hotWaterTargetAdjustG : saved;
}

bool MachineState::adjustHotWaterTarget(double deltaG) {
    if (m_phase != Phase::HotWater || m_stopAtWeightTriggered || !m_settings
        || m_settings->brew()->waterVolumeMode() == QLatin1String("volume")
        || !m_scale || !m_scale->realScaleConnected())
        return false;

    // The saved volume itself is unbounded (MCP, settings import), so a range-only clamp
    // would turn +10 on a saved 600 g into a drop to 500 g.
    const double current = hotWaterTargetWeight();
    const double target = std::clamp(current + deltaG, std::min(MinHotWaterTargetG, current),
                                     std::max(MaxHotWaterTargetG, current));
    if (target == current) return true;
    m_hotWaterTargetAdjustG = target - m_settings->brew()->waterVolume();
    SAW_INFO_STDERR("HotWater", QStringLiteral("Target adjusted for this pour: %1 g -> %2 g (saved %3 g unchanged)")
        .arg(current, 0, 'f', 0).arg(target, 0, 'f', 0).arg(m_settings->brew()->waterVolume()));
    emit hotWaterTargetWeightChanged();
    return true;
}

void MachineState::onDE1StateChanged() {
    updatePhase();
}

void MachineState::onDE1SubStateChanged() {
    updatePhase();
}

void MachineState::updateControlContextId()
{
    const bool connected = m_device && m_device->isConnected();
    const DE1::State state = m_device ? m_device->state() : DE1::State::Idle;
    const DE1::SubState subState = m_device ? m_device->subState() : DE1::SubState::Ready;
    if (!m_controlContextInitialized) {
        m_controlContextConnected = connected;
        m_controlContextState = state;
        m_controlContextSubState = subState;
        m_controlContextInitialized = true;
        return;
    }
    if (connected == m_controlContextConnected && state == m_controlContextState
        && subState == m_controlContextSubState) {
        return;
    }
    m_controlContextConnected = connected;
    m_controlContextState = state;
    m_controlContextSubState = subState;
    m_controlContextId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    emit controlContextIdChanged();
}

namespace {
// Heating, water not yet at the puck. Shared by updatePhase() and the auto-tare gate (which
// re-checks the substate because m_phase lags BLE).
bool isPreFlowSubState(DE1::SubState subState) {
    return subState == DE1::SubState::Heating ||
           subState == DE1::SubState::FinalHeating ||
           subState == DE1::SubState::Stabilising;
}
}  // namespace

void MachineState::updatePhase() {
    // Rotate before any phase notification is queued so delayed controls cannot
    // apply against a later raw DE1 state/substate or connection.
    updateControlContextId();
    if (!m_device || !m_device->isConnected()) {
        if (m_waterCapturing) finishWaterCapture(!m_waterSettling);
        // Disarm WITHOUT emitting: a drop is not a completion, and a stale flag would
        // ghost-fire on a later steam.
        m_steamFlowStopPending = false;
        if (m_phase != Phase::Disconnected) {
            // A drop leaves the espresso cycle, and this branch returns before the normal
            // exit detection, so espressoCycleEnded fires here or the shot latch leaks.
            const bool wasInEspresso = isEspressoPhase(m_phase);
            // The other stop sites sit past this early return, and the scale is a separate
            // link that keeps counting. Gated: a drop from Idle or Sleep must not stop a
            // scale the user is timing with by hand.
            if (m_shotTimer->isActive() || wasInEspresso)
                stopShotAndScaleTimers("DE1 disconnected");
            m_phase = Phase::Disconnected;
            m_lastEmittedPhase = m_phase;
            emit phaseChanged();
            if (wasInEspresso)
                emit espressoCycleEnded();
        }
        if (m_noAcEpisode.isValid()) {
            // Its length is the measurement the settle interval is tuned from.
            STANDBY_INFO(QStringLiteral("no-AC episode ended by a DE1 disconnect after "
                                        "%1 ms (the wait is %2 ms); %3")
                             .arg(m_noAcEpisode.elapsed())
                             .arg(m_noAcSettleTimer->interval())
                             .arg(m_standbySwitchOpen
                                      ? QStringLiteral("the warning was showing and is "
                                                       "now cleared")
                                      : QStringLiteral("no warning had shown")));
        }
        if (m_standbySwitchOpen) {
            m_standbySwitchOpen = false;
            emit standbySwitchOpenChanged();
        }
        m_noAcSettleTimer->stop();
        m_noAcSettled = false;
        m_noAcEpisode.invalidate();
        return;
    }

    Phase oldPhase = m_phase;
    DE1::State state = m_device->state();
    DE1::SubState subState = m_device->subState();
    DE1::SubState previousSubState = m_previousSubState;
    m_previousSubState = subState;

    // Standby switch (Error_NoAC). Older firmware reports it spuriously (see
    // MachineModel::reportsStandbySwitch); newer does too, briefly, while waking or heating
    // (field reports on v1363). Both read "Idle, Error_NoAC", so DURATION is the only
    // discriminator, whatever preceded it.
    //
    // de1app does NOT do this, and why is unexplained: it warns immediately
    // (machine.tcl:1354; commit 04d3b02e: "page appears ~1ms after the switch is flipped" on
    // firmware 1352), its only timer the `after 6000` on connect (de1_de1.tcl:946). So 6 s
    // works around an unidentified mechanism, and every episode-ending line logs its
    // length in ms to identify it.
    const bool noAc = (subState == DE1::SubState::Error_NoAC);
    if (!noAc) {
        if (m_noAcEpisode.isValid()) {
            // INFO only when the user saw the warning; a blip inside the wait is tuning data.
            const QString text = QStringLiteral("machine reported no AC for %1 ms then cleared "
                                                "it (substate is now %2); the wait is %3 ms, so "
                                                "%4")
                                     .arg(m_noAcEpisode.elapsed())
                                     .arg(DE1::subStateToString(state, subState))
                                     .arg(m_noAcSettleTimer->interval())
                                     .arg(m_standbySwitchOpen
                                              ? QStringLiteral("the warning had already shown")
                                              : QStringLiteral("no warning was shown"));
            if (m_standbySwitchOpen)
                STANDBY_INFO(text);
            else
                STANDBY_LOG(text);
            m_noAcEpisode.invalidate();
        }
        m_noAcSettleTimer->stop();
        m_noAcSettled = false;
    } else if (!m_noAcSettled && !m_noAcSettleTimer->isActive()) {
        m_noAcEpisode.start();
        m_noAcSettleTimer->start();
    }

    // m_noAcSettled, not the timer, is what the firmware-arrival re-run reads: the
    // build number can land after the wait has already elapsed.
    const bool standbySwitchOpen = noAc && m_noAcSettled
        && m_device->model().reportsStandbySwitch(m_device->firmwareBuildNumber());
    if (standbySwitchOpen != m_standbySwitchOpen) {
        m_standbySwitchOpen = standbySwitchOpen;
        if (standbySwitchOpen) {
            STANDBY_INFO(QStringLiteral("warning shown: machine has reported no AC for "
                                        "%1 ms, past the %2 ms wait (state=%3, firmware "
                                        "build %4)")
                             .arg(m_noAcEpisode.elapsed())
                             .arg(m_noAcSettleTimer->interval())
                             .arg(DE1::stateToString(state))
                             .arg(m_device->firmwareBuildNumber()));
        } else {
            STANDBY_INFO(QStringLiteral("warning cleared: substate is now %1")
                             .arg(DE1::subStateToString(state, subState)));
        }
        emit standbySwitchOpenChanged();
    }

    // Gated on oldPhase so the first entry into Steam doesn't log a transition from
    // m_previousSubState's init value.
    if (state == DE1::State::Steam && oldPhase == Phase::Steaming
        && subState != previousSubState) {
        DIAG_DEBUG(STEAM, "MachineState").noquote() << QString("steam substate: %1 -> %2")
            .arg(DE1::subStateToString(state, previousSubState),
                 DE1::subStateToString(state, subState));
    }

    switch (state) {
        case DE1::State::Sleep:
        case DE1::State::GoingToSleep:
            m_phase = Phase::Sleep;
            break;

        case DE1::State::Idle:
        case DE1::State::SchedIdle:
            if (subState == DE1::SubState::Heating ||
                subState == DE1::SubState::FinalHeating) {
                m_phase = Phase::Heating;
            } else if (subState == DE1::SubState::Ready ||
                       subState == DE1::SubState::Stabilising) {
                m_phase = Phase::Ready;
            } else {
                m_phase = Phase::Idle;
            }
            break;

        case DE1::State::Espresso:
            if (isPreFlowSubState(subState)) {
                m_phase = Phase::EspressoPreheating;
            } else if (subState == DE1::SubState::Preinfusion) {
                m_phase = Phase::Preinfusion;
            } else if (subState == DE1::SubState::Pouring) {
                m_phase = Phase::Pouring;
            } else if (subState == DE1::SubState::Ending) {
                m_phase = Phase::Ending;
            } else {
                m_phase = Phase::Preinfusion;
            }
            break;

        case DE1::State::Steam:
            // Group and steam preheating can both report Heating, with no phase change.
            m_warmupTimer.cancel();
            if (m_device->isSteamPurgeActive()) {
                m_phase = Phase::SteamPurge;
                break;
            }
            // Puffing and Ending stay Steaming: the live view stays up, and
            // PreparationController finalizes steam when the phase leaves Steaming, so
            // leaving early would reset settings while the DE1 is still finishing.
            if (subState == DE1::SubState::Steaming ||
                subState == DE1::SubState::Pouring ||
                subState == DE1::SubState::Puffing ||
                subState == DE1::SubState::Ending) {
                m_phase = Phase::Steaming;
            } else {
                m_phase = Phase::Heating;
            }
            break;

        case DE1::State::HotWater:
            m_phase = Phase::HotWater;
            break;

        case DE1::State::HotWaterRinse:
            m_phase = Phase::Flushing;
            break;

        case DE1::State::Refill:
            m_phase = Phase::Refill;
            break;

        case DE1::State::Descale:
            m_phase = Phase::Descaling;
            break;

        case DE1::State::Clean:
            m_phase = Phase::Cleaning;
            break;

        case DE1::State::AirPurge:
            m_phase = Phase::Transport;
            break;

        case DE1::State::PistonPurge:
            m_phase = Phase::PistonPurge;
            break;

        // A firmware steam-wand purge the firmware ends itself, not a steam session
        // (add-steam-purge).
        case DE1::State::SteamRinse:
            m_phase = Phase::SteamPurge;
            break;

        default:
            m_phase = Phase::Idle;
            break;
    }

    if (m_phase != oldPhase) {
        const bool wasInEspresso = isEspressoPhase(oldPhase);
        const bool isInEspresso = isEspressoPhase(m_phase);

        bool wasFlowing = (oldPhase == Phase::Preinfusion ||
                          oldPhase == Phase::Pouring ||
                          oldPhase == Phase::Steaming ||
                          oldPhase == Phase::HotWater ||
                          oldPhase == Phase::Flushing ||
                          oldPhase == Phase::Descaling ||
                          oldPhase == Phase::Cleaning);
        const bool flowStarted = isFlowing() && !wasFlowing;
        const bool flowEnded = !isFlowing() && wasFlowing;

        // Close the previous water measurement before any operation resets its scale.
        if (m_waterCapturing && oldPhase != Phase::HotWater
            && (isInEspresso || flowStarted || m_phase == Phase::Disconnected))
            finishWaterCapture(m_phase == Phase::Disconnected);

        if (oldPhase == Phase::HotWater && m_waterCapturing) {
            m_waterVolume = m_cumulativeVolume;
            if (m_phase == Phase::Idle || m_phase == Phase::Ready || m_phase == Phase::Heating)
                startWaterSettle();
            else
                finishWaterCapture(true);
        }

        if (flowStarted) {
            // Outside the !wasInEspresso guard: a hot-water SAW freeze would otherwise
            // leak into the next espresso shot's scaleWeight() (#529).
            m_hotWaterFrozenWeight = -1.0;

            if (m_phase == Phase::Steaming)
                m_steamFlowStopPending = true;

            // A brief BLE glitch to non-flowing and back must not restart an espresso timer.
            if (!wasInEspresso) {
                startShotTimer();
                m_stopAtWeightTriggered = false;
                m_stopAtVolumeTriggered = false;
                m_stopAtTimeTriggered = false;
                m_hotWaterTareBaseline = 0.0;
                m_hotWaterTareTimeMs = 0;
                m_hotWaterMaxEffectiveWeight = 0.0;
                m_hotWaterTargetAdjustG = 0.0;
                m_lastAutoTareTime = 0;
                m_preinfusionVolume = 0.0;
                m_pourVolume = 0.0;
                m_cumulativeVolume = 0.0;
                m_lastEmittedCumulativeVolumeMl = -1;
                m_lastEmittedPreinfusionVolumeMl = -1;
                m_lastEmittedPourVolumeMl = -1;

                // CRITICAL: clear pending BLE commands so a queued stale profile upload
                // cannot corrupt a running shot.
                if (m_device) {
                    m_device->clearCommandQueue();
                }

                m_tareCompleted = false;
                m_waitingForTare = false;
                m_lastHotWaterTareWarnMs = 0;
                if (m_tareTimeoutTimer)
                    m_tareTimeoutTimer->stop();

                // Espresso splits reset and start across preheating, below.
                if (m_scale && !isInEspresso) {
                    m_scale->resetTimer();
                    m_scale->startTimer();
                    DIAG_DEBUG(SCALE, "MachineState") << "SCALE TIMER: Reset + Started (flow began)";
                }

                if (m_phase == Phase::HotWater)
                    beginWaterCapture();

                // Espresso tares at cycle start via MainController.
                if (m_phase == Phase::HotWater) {
                    // An espresso may still be settling; end that before the tare zeroes it.
                    if (m_timingController)
                        m_timingController->endSettlingForHotWater();
                    tareScale();
                    DIAG_DEBUG(SCALE, "MachineState") << "TARE: Hot Water started";
                }
            } else {
                bool startingExtraction = (oldPhase == Phase::EspressoPreheating);

                if (startingExtraction) {
                    startShotTimer();
                    m_stopAtWeightTriggered = false;
                    m_stopAtVolumeTriggered = false;
                    m_stopAtTimeTriggered = false;
                        m_preinfusionVolume = 0.0;
                    m_pourVolume = 0.0;
                    m_cumulativeVolume = 0.0;
                    m_lastEmittedCumulativeVolumeMl = -1;
                    m_lastEmittedPreinfusionVolumeMl = -1;
                    m_lastEmittedPourVolumeMl = -1;

                    // Independent-reset scales were already reset at cycle start.
                    if (m_scale) {
                        if (!m_scale->hasIndependentTimerReset()) {
                            m_scale->resetTimer();
                        }
                        m_scale->startTimer();
                        DIAG_DEBUG(SCALE, "MachineState") << "SCALE TIMER: Started (espresso extraction began)";
                    }
                } else if (!m_shotTimer->isActive()) {
                    // Glitch recovery keeps the SAW triggers and volume tracking.
                    DIAG_DEBUG(SHOT, "MachineState") << "TIMER RESTART: recovering from mid-espresso phase glitch";
                    qint64 now = QDateTime::currentMSecsSinceEpoch();
                    if (m_shotStartTime <= 0 || m_shotStartTime > now) {
                        DIAG_WARN(SHOT, "MachineState") << "TIMER FIX: m_shotStartTime was invalid:" << m_shotStartTime << "- resetting to now";
                        m_shotStartTime = now;
                        m_shotTime = 0.0;
                    }
                    m_shotTimer->start();
                }
            }
        } else if (flowEnded) {
            // The espresso timer runs through Ending until the cycle ends.
            if (!isInEspresso) {
                stopShotAndScaleTimers("flow ended");
                // Reached by a manual stop and also by the Steaming->Idle exit seconds
                // after an auto-stop (wasFlowing derives from oldPhase alone); the
                // pending flag keeps the signal exactly-once.
                if (oldPhase == Phase::Steaming && m_steamFlowStopPending) {
                    m_steamFlowStopPending = false;
                    emit steamFlowStopped();
                }
            }

            // Before shotFlowEnded, whose listeners read why the shot stopped.
            if (wasInEspresso && m_machineStopsAtWeight && m_targetWeight > 0
                && !m_appStoppedShot && m_timingController)
                m_timingController->recordMachineStop(m_targetWeight);

            // A later update may start a new cycle before the queued shotEnded arrives.
            emit shotFlowEnded(wasInEspresso);
        }

        if (wasInEspresso && !isInEspresso) {
            syncStopWeight();
            if (m_scale) {
                m_scale->stopTimer();
                DIAG_DEBUG(SCALE, "MachineState") << "SCALE TIMER: Stopped (espresso cycle ended)";
            }
            emit espressoCycleEnded();
        }

        if (isInEspresso && !wasInEspresso) {
            // Otherwise m_shotStartTime still holds the PREVIOUS shot's timestamp and the
            // timer jumps when preinfusion starts.
            m_shotTime = 0.0;
            m_shotStartTime = 0;
            m_lastAutoTareTime = 0;
            m_appStoppedShot = false;
            emit shotTimeChanged();

            // Reset at cycle start (like de1app's on_major_state_change) and start at
            // extraction, so preheating separates the two commands (WriteWithoutResponse
            // drops back-to-back packets). Only for a true independent reset: DiFluid
            // sends the same bytes for both. Already flowing means preheat was skipped,
            // so send both now.
            if (m_scale && m_scale->hasIndependentTimerReset()) {
                m_scale->resetTimer();
                if (isFlowing()) {
                    m_scale->startTimer();
                    DIAG_DEBUG(SCALE, "MachineState") << "SCALE TIMER: Reset + Started (espresso cycle started, already flowing)";
                } else {
                    DIAG_DEBUG(SCALE, "MachineState") << "SCALE TIMER: Reset (espresso cycle started, waiting for extraction)";
                }
            } else if (m_scale && isFlowing()) {
                // Preheat skipped: these scales will not reach the startingExtraction path.
                m_scale->resetTimer();
                m_scale->startTimer();
                DIAG_DEBUG(SCALE, "MachineState") << "SCALE TIMER: Reset + Started (espresso cycle started, already flowing, non-independent reset)";
            }

            // NOT deferred: MainController must reset its m_shotStartTime before any shot
            // sample arrives.
            emit espressoCycleStarted();
            // After it: MainController clears the command queue there.
            syncStopWeight();
        }

        // After espressoCycleStarted, so a start that skipped preheating carries the new
        // operation token.
        if (flowStarted)
            emit shotFlowStarted(static_cast<int>(m_phase));

        // Deferred so QML binding updates do not block the BLE callback chain.
        QMetaObject::invokeMethod(this, [this, flowStarted, flowEnded, oldPhase]() {
            if (m_phase != m_lastEmittedPhase) {
                m_lastEmittedPhase = m_phase;
                emit phaseChanged();
            }

            if (flowStarted) {
                if (m_phase == Phase::Steaming)
                    DIAG_DEBUG(STEAM, "MachineState").noquote() << "steam flow started (phase entered Steaming)";
                emit shotStarted();
            } else if (flowEnded) {
                if (oldPhase == Phase::Steaming)
                    DIAG_DEBUG(STEAM, "MachineState").noquote() << "steam flow stopped (phase left Steaming)";
                emit shotEnded();
            }
        }, Qt::QueuedConnection);
    }

    // Steam stopping (Puffing/Ending) changes the substate but not the phase.
    if (!isFlowing() && m_shotTimer->isActive()) {
        if (m_device && m_device->state() == DE1::State::Steam) {
            DIAG_DEBUG(STEAM, "MachineState").noquote() << QString("steam flow stopped via substate change (substate=%1)")
                .arg(DE1::subStateToString(m_device->state(), m_device->subState()));
        } else {
            DIAG_DEBUG(SHOT, "MachineState") << "TIMER STOP: isFlowing() became false (substate change)";
        }
        stopShotAndScaleTimers("substate change");
        // The actual end of flow on auto-stop; consuming the flag keeps the later
        // Steaming->Idle path silent.
        if (m_phase == Phase::Steaming && m_steamFlowStopPending) {
            m_steamFlowStopPending = false;
            emit steamFlowStopped();
        }
    }
}

double MachineState::SettleWindow::spread() const {
    if (count < kAutoTareSettleSamples)
        return -1.0;
    const auto [lo, hi] = std::minmax_element(samples, samples + kAutoTareSettleSamples);
    return *hi - *lo;
}

void MachineState::resetAutoTareWindow() {
    m_autoTareWindow.reset();
    m_settleWaitLogged = false;
}

// Every sample, including repeats of an identical reading, which the settle window needs.
void MachineState::onScaleWeightSample(double weight) {
    captureWaterWeight(weight);
    if (m_waterSettling) {
        m_waterSettleWindow.push(weight);
        if (!m_waterScaleValid || m_waterWeightClosed || m_waterSettleWindow.still())
            finishWaterCapture(false, true);
    }
    // Forgotten-cup auto-tare before water flows (like de1app), espresso and hot water.
    constexpr double AUTO_TARE_THRESHOLD = 2.0;  // grams (de1app uses 0.04g, 2g avoids noise)
    constexpr qint64 AUTO_TARE_HOLDOFF_MS = 1000;  // 1s between tares (matches de1app)

    // Substate, not m_phase: m_phase lags behind BLE state changes, and taring after
    // water has started flowing is the failure this guards.
    const bool isFlowBefore =
        (m_phase == Phase::EspressoPreheating || m_phase == Phase::HotWater) && m_device
        && isPreFlowSubState(m_device->subState());

    // Wait for stillness: a tare mid-disturbance bakes the transient in as the zero for
    // the whole shot, silently. Observed on the 2026-08-20 9:37 AM shot: zero at -20.6 g,
    // stop-at-weight 23 g late.
    //
    // Stillness is the window's SPREAD. Observed drift was ~0.47 g/sample (20.6 g over
    // ~4.4 s at 10 Hz), and N samples see N-1 steps, so (N-1) * 0.47 > band: N=3 gives
    // 0.94 g and passes that drift, N=4 gives 1.41 g and rejects it. Four samples span
    // 0.3 s at 10 Hz and 1.5 s at 2 Hz; the two constants are one pair.
    //
    // Deliberately NOT here: verifying the zero held, lifted-cup detection, a tare
    // interlock. Each only defended against a problem the previous one introduced.
    if (!isFlowBefore) {
        resetAutoTareWindow();
        return;
    }

    m_autoTareWindow.push(weight);

    if (!m_tareCompleted || weight <= AUTO_TARE_THRESHOLD)
        return;

    const double spread = autoTareSpread();
    if (spread < 0.0 || spread > kAutoTareSettleBandG) {
        // INFO because the connections views filter DEBUG: a scale whose noise never fits
        // the band would otherwise never auto-tare with nothing saying why.
        if (!m_settleWaitLogged) {
            m_settleWaitLogged = true;
            SCALE_INFO_TAGGED("AutoTare",
                QStringLiteral("Cup placed during %1 (weight %2 g) — holding tare until the "
                               "reading settles (spread %3, needs under %4 g across "
                               "%5 samples)")
                    .arg(phaseString()).arg(weight, 0, 'f', 1)
                    .arg(spread < 0.0 ? QStringLiteral("not yet measured")
                                      : QString::number(spread, 'f', 2) + QStringLiteral(" g"))
                    .arg(kAutoTareSettleBandG, 0, 'f', 1)
                    .arg(kAutoTareSettleSamples));
        }
        return;
    }

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // The holdoff is what retries a tare whose BLE packet was dropped.
    if (now - m_lastAutoTareTime < AUTO_TARE_HOLDOFF_MS)
        return;

    m_lastAutoTareTime = now;
    resetAutoTareWindow();  // the tare itself moves the reading
    // In-flight samples carry the pre-tare weight; a hold logged on them would be false.
    m_settleWaitLogged = true;
    SCALE_INFO_TAGGED("AutoTare",
        QStringLiteral("Cup placed during %1 (weight %2 g) — taring")
            .arg(phaseString()).arg(weight, 0, 'f', 1));
    tareScale();
    emit flowBeforeAutoTare();
}

void MachineState::onScaleWeightChanged(double weight) {
    if (m_waitingForTare && qAbs(weight) < 1.0) {
        m_waitingForTare = false;
        m_tareCompleted = true;
        if (m_tareTimeoutTimer)
            m_tareTimeoutTimer->stop();
        emit tareCompleted();
    }

    // The BLE tare worked: drop the baseline. Within 2s of the request a zero is clearly
    // the tare response; after that, the < 3g guard protects against slow-tare scales
    // (e.g. Eureka Precisa) that tare after water has been dispensed.
    if (m_phase == Phase::HotWater && m_hotWaterTareBaseline != 0.0 && qAbs(weight) < 1.0) {
        bool inTareWindow = m_hotWaterTareTimeMs > 0
            && (QDateTime::currentMSecsSinceEpoch() - m_hotWaterTareTimeMs) < 2000;
        if (inTareWindow || m_hotWaterMaxEffectiveWeight < 3.0) {
            DIAG_DEBUG(SCALE, "MachineState") << "TARE: Scale zeroed, clearing hot water baseline";
            m_hotWaterTareBaseline = 0.0;
            m_hotWaterMaxEffectiveWeight = 0.0;
        }
    }

    if (m_phase == Phase::HotWater && m_hotWaterTareBaseline != 0.0) {
        double effective = weight - m_hotWaterTareBaseline;
        if (effective > m_hotWaterMaxEffectiveWeight) {
            m_hotWaterMaxEffectiveWeight = effective;
        }
    }

    // Burst log for 2s after the hot-water tare, for BLE tare reliability.
    if (m_phase == Phase::HotWater && m_hotWaterTareTimeMs > 0) {
        qint64 sinceMs = QDateTime::currentMSecsSinceEpoch() - m_hotWaterTareTimeMs;
        if (sinceMs < 2000) {
            DIAG_DEBUG(SCALE, "HotWaterTare") << "elapsedMs=" << sinceMs << "scale=" << weight
                     << "effective=" << (weight - m_hotWaterTareBaseline)
                     << "baseline=" << m_hotWaterTareBaseline;
        } else {
            SAW_LOG_STDERR("HotWater", QStringLiteral("Tare 2s summary: baseline=%1")
                .arg(m_hotWaterTareBaseline == 0.0
                         ? QStringLiteral("cleared (tare OK)")
                         : QString::number(m_hotWaterTareBaseline, 'f', 1)
                               + QStringLiteral("g (tare FAILED, using baseline)")));
            m_hotWaterTareTimeMs = 0;
        }
    }

    if (!m_device) return;
    DE1::State state = m_device->state();

    // Espresso SAW runs in WeightProcessor; only hot water stops here.
    if (state == DE1::State::HotWater) {
        checkStopAtWeightHotWater(weight);
    }
}

void MachineState::beginWaterCapture()
{
    if (m_waterCapturing) finishWaterCapture(true);
    ++m_waterCycleId;
    m_waterCapturing = true;
    m_waterWeightClosed = false;
    m_waterTareAwaitingZero = false;
    m_waterScaleValid = m_scale && m_scale->realScaleConnected()
        && std::isfinite(m_scale->weight());
    m_waterWeightReference = m_waterScaleValid ? m_scale->weight() : 0;
    m_waterWeightOffset = 0;
    m_waterLastWeight.reset();
    m_waterTriggerWeight.reset();
    m_waterSawLearningEligible = true;
    m_waterVolume = 0;
    m_waterResult = ShotWaterResult();
    m_waterResult.status = QStringLiteral("dispensed");
    if (m_settings) {
        m_waterResult.temperatureC = m_settings->brew()->waterTemperature();
        if (m_settings->brew()->waterVolumeMode() == QLatin1String("weight"))
            m_waterResult.targetWeightG = m_settings->brew()->waterVolume();
    }
}

void MachineState::captureWaterWeight(double weight)
{
    if (!m_waterCapturing || !m_waterScaleValid || m_waterWeightClosed) return;
    if (!m_scale || !m_scale->realScaleConnected() || !std::isfinite(weight)) {
        m_waterScaleValid = false;
        return;
    }
    const double previousRaw = m_waterLastWeight.value_or(m_waterWeightOffset)
        - m_waterWeightOffset + m_waterWeightReference;
    if (m_waterTareAwaitingZero && qAbs(weight) < 1.0 && weight < previousRaw) {
        // Observe the reset, not an unchanged zero from an already tared cup.
        // Preserve water added before a late tare; the next readings have a new zero.
        m_waterWeightOffset = m_waterLastWeight.value_or(0);
        m_waterWeightReference = weight;
        m_waterTareAwaitingZero = false;
    }
    const double net = weight - m_waterWeightReference + m_waterWeightOffset;
    if (net < -2.0 || (m_waterLastWeight && net < *m_waterLastWeight - 2.0)) {
        m_waterSawLearningEligible = false;
        if (m_waterSettling) m_waterWeightClosed = true;
        else m_waterScaleValid = false;
        return;
    }
    m_waterLastWeight = qMax(0.0, net);
}

void MachineState::startWaterSettle()
{
    // Without a weight to watch there is nothing to wait for. The simulator stops its scale
    // feed with the pour, so its reading has no tail and must not teach the stop offset.
    if (!m_waterScaleValid || !m_scale || !m_scale->realScaleConnected()
        || m_scale->isSimulated()) {
        finishWaterCapture();
        return;
    }
    m_waterSettling = true;
    m_waterSettleWindow.reset();
}

void MachineState::finishWaterCapture(bool interrupted, bool allowLearning)
{
    if (!m_waterCapturing) return;
    const bool settled = m_waterSettling;
    m_waterSettling = false;
    m_waterCapturing = false;
    if (!settled && m_phase == Phase::HotWater) m_waterVolume = m_cumulativeVolume;
    m_waterResult.status = interrupted ? QStringLiteral("interrupted") : QStringLiteral("dispensed");
    if (m_waterScaleValid && m_waterLastWeight) {
        m_waterResult.weightG = m_waterLastWeight;
        m_waterResult.amountSource = QStringLiteral("scale");
    } else if (std::isfinite(m_waterVolume) && m_waterVolume > 0) {
        m_waterResult.volumeMl = m_waterVolume;
        m_waterResult.amountSource = QStringLiteral("flowEstimate");
    }
    if (allowLearning && !interrupted && m_waterSawLearningEligible && m_waterResult.weightG
        && m_waterTriggerWeight && m_settings) {
        const double overshoot = *m_waterResult.weightG - *m_waterTriggerWeight;
        if (overshoot >= -2.0 && overshoot <= 20.0) {
            const int n = m_settings->brew()->hotWaterSawSampleCount();
            const double alpha = n < 3 ? 0.5 : 0.3;
            const double oldOffset = m_settings->brew()->hotWaterSawOffset();
            m_settings->brew()->setHotWaterSawOffset(qBound(0.0,
                (1 - alpha) * oldOffset + alpha * qMax(0.0, overshoot), 10.0));
            m_settings->brew()->setHotWaterSawSampleCount(n + 1);
            SAW_LOG_STDERR("HotWaterLearn", QStringLiteral("overshoot=%1 g samples=%2")
                .arg(overshoot, 0, 'f', 2).arg(n + 1));
        }
    }
    emit hotWaterResultReady(m_waterCycleId, m_waterResult.toMap());
}

void MachineState::checkStopAtWeightHotWater(double weight) {
    if (m_stopAtWeightTriggered) return;
    if (!m_tareCompleted) {
        // Every 5s rather than at 5Hz. A member, not a function-local static, so one
        // test cannot silence another's expected warning.
        qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (nowMs - m_lastHotWaterTareWarnMs >= 5000) {
            SAW_WARN_STDERR("HotWater",
                QStringLiteral("Tare not completed — skipping stop-at-weight check, weight=%1 g")
                    .arg(weight, 0, 'f', 2));
            m_lastHotWaterTareWarnMs = nowMs;
        }
        return;
    }

    // Volume mode: the machine stops via its flowmeter.
    if (m_settings && m_settings->brew()->waterVolumeMode() == "volume") return;

    const double target = hotWaterTargetWeight();  // ml ≈ g for water
    if (target <= 0) return;

    double effectiveWeight = hotWaterNetWeight(weight);

    // Learned from each pour's measured overshoot (finishWaterCapture); 2g default.
    double sawOffset = m_settings ? m_settings->brew()->hotWaterSawOffset() : 2.0;
    double stopThreshold = target - sawOffset;

    if (effectiveWeight >= stopThreshold) {
        m_stopAtWeightTriggered = true;
        m_hotWaterFrozenWeight = effectiveWeight;
        m_waterTriggerWeight = qMax(0.0, weight - m_waterWeightReference + m_waterWeightOffset);
        // INFO: the user-facing answer to "why did my hot water stop there".
        SAW_INFO_STDERR("HotWater",
            QStringLiteral("Stop triggered: effectiveWeight=%1 g scaleWeight=%2 g baseline=%3 g "
                           "threshold=%4 g target=%5 g offset=%6 g")
                .arg(effectiveWeight, 0, 'f', 2).arg(weight, 0, 'f', 2)
                .arg(m_hotWaterTareBaseline, 0, 'f', 2).arg(stopThreshold, 0, 'f', 2)
                .arg(target, 0, 'f', 2).arg(sawOffset, 0, 'f', 2));
        emit targetWeightReached();

        if (m_device) {
            m_device->stopOperationUrgent();
        }
    }
}

void MachineState::checkStopAtVolume() {
    if (m_stopAtVolumeTriggered) return;
    if (!m_tareCompleted) return;

    // "Configured", not "connected", so a momentary BLE drop mid-shot doesn't re-enable SAV.
    if (m_settings && m_settings->brew()->ignoreVolumeWithScale()
        && !m_settings->scaleAddress().isEmpty()) return;

    // Basic profiles with a scale skip SAV (de1app's skip_sav_check): their volume (e.g.
    // 36ml in Default) is invisible to users and fires at ~15g in the cup. A simulated
    // scale may have no saved address, so the isConnected() term covers it.
    bool isBasicProfile = (m_profileType == QLatin1String("settings_2a")
                        || m_profileType == QLatin1String("settings_2b"));
    if (isBasicProfile && scaleConfigured()) return;

    double target = m_targetVolume;
    if (target <= 0) return;

    // No lag compensation, like de1app: flow-sensor volume is imprecise anyway.
    if (m_pourVolume >= target) {
        m_stopAtVolumeTriggered = true;

        DIAG_DEBUG(SHOT, "MachineState") << "Target pour volume reached -" << m_pourVolume
                 << "ml (preinfusion:" << m_preinfusionVolume << "ml, total:" << m_cumulativeVolume << "ml) /" << target << "ml";

        if (m_device) {
            m_device->stopOperation();
        }
    }
}

bool MachineState::scaleConfigured() const {
    return (m_settings && (!m_settings->scaleAddress().isEmpty() || m_settings->useFlowScale()))
        || (m_scale && m_scale->realScaleConnected());
}

void MachineState::checkStopAtVolumeHotWater() {
    if (m_stopAtVolumeTriggered) return;
    if (!m_settings) return;
    if (!m_tareCompleted) return;

    // With a scale configured, a safety net above the target so SAW stops first (de1app
    // hardcodes 250, too low for large volumes). Without one, volume is the primary stop.
    double target;
    if (scaleConfigured()) {
        target = qMax(hotWaterTargetWeight() + 50.0, 250.0);
    } else {
        target = m_settings->brew()->waterVolume();
    }
    if (target <= 0) return;

    if (m_pourVolume >= target) {
        m_stopAtVolumeTriggered = true;

        DIAG_DEBUG(DE1, "MachineState") << "Hot water volume stop -" << m_pourVolume
                 << "ml /" << target << "ml"
                 << (scaleConfigured() ? "(safety net)" : "(no scale)");

        if (m_device) {
            m_device->stopOperation();
        }
    }
}

void MachineState::onFlowSample(double flowRate, double deltaTime) {
    auto state = m_device->state();
    if (state != DE1::State::Espresso &&
        state != DE1::State::Steam &&
        state != DE1::State::HotWater &&
        state != DE1::State::HotWaterRinse) return;
    if (!isFlowing()) return;

    // FlowScale integrates these; physical scales ignore them.
    if (m_scale) {
        m_scale->addFlowSample(flowRate, deltaTime);
    }

    // Split by substate, like de1app's preinfusion_volume / pour_volume.
    double volumeDelta = flowRate * deltaTime;
    if (volumeDelta > 0) {
        if (m_phase == Phase::Preinfusion) {
            m_preinfusionVolume += volumeDelta;
            int roundedMl = static_cast<int>(m_preinfusionVolume);
            if (roundedMl != m_lastEmittedPreinfusionVolumeMl) {
                m_lastEmittedPreinfusionVolumeMl = roundedMl;
                emit preinfusionVolumeChanged();
            }
        } else {
            m_pourVolume += volumeDelta;
            int roundedMl = static_cast<int>(m_pourVolume);
            if (roundedMl != m_lastEmittedPourVolumeMl) {
                m_lastEmittedPourVolumeMl = roundedMl;
                emit pourVolumeChanged();
            }
        }
        m_cumulativeVolume = m_preinfusionVolume + m_pourVolume;
        // Per rounded ml: avoids ~206 samples/shot of QML binding churn at 5Hz.
        int roundedMl = static_cast<int>(m_cumulativeVolume);
        if (roundedMl != m_lastEmittedCumulativeVolumeMl) {
            m_lastEmittedCumulativeVolumeMl = roundedMl;
            emit cumulativeVolumeChanged();
        }

        if (state == DE1::State::Espresso) {
            checkStopAtVolume();
        } else if (state == DE1::State::HotWater) {
            checkStopAtVolumeHotWater();
        }
    }
}

void MachineState::startShotTimer() {
    m_shotTime = 0.0;
    m_shotStartTime = QDateTime::currentMSecsSinceEpoch();
    m_shotTimer->start();
    emit shotTimeChanged();
}

void MachineState::stopShotTimer() {
    m_shotTimer->stop();
}

void MachineState::stopShotAndScaleTimers(const char* reason) {
    stopShotTimer();
    if (m_scale) {
        m_scale->stopTimer();
        DIAG_DEBUG(SCALE, "MachineState").noquote()
            << QStringLiteral("SCALE TIMER: Stopped (%1)").arg(QLatin1String(reason));
    }
}

void MachineState::onShotTimerTick() {
    qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_shotStartTime;
    m_shotTime = elapsed / 1000.0;
    emit shotTimeChanged();

    // Firmware stops on time; this covers the simulator and is a fallback.
    checkStopAtTime();
}

bool MachineState::steamEndsAtMilkTemperature() const {
    return m_device && m_settings && ::steamEndsAtMilkTemperature(*m_device, *m_settings->brew());
}

void MachineState::checkStopAtTime() {
    if (m_stopAtTimeTriggered) return;
    if (!m_settings) return;

    double target = 0;
    if (m_phase == Phase::Steaming) {
        // Simulator only: the firmware's steamTimeout keeps the machine in Steaming so GHC
        // Stop can still purge, and an app-side stop would exit steaming and lose that.
        if (m_device && m_device->simulationMode()) {
            target = steamTimeLimit(*m_device, *m_settings->brew());
        }
    } else if (m_phase == Phase::Flushing) {
        target = m_settings->brew()->flushSeconds();
    } else {
        return;
    }
    if (target <= 0) return;

    if (m_shotTime >= target) {
        m_stopAtTimeTriggered = true;

        if (m_device) {
            m_device->stopOperation();
            // Steam or flush, never a shot: a [Shot] tag read as a shot that stopped on time.
            if (m_phase == Phase::Steaming)
                DIAG_DEBUG(STEAM, "MachineState") << QStringLiteral("Steam stopped at its %1 s limit").arg(target);
            else
                DIAG_DEBUG(DE1, "MachineState") << QStringLiteral("Flush stopped at its %1 s limit").arg(target);
        }
    }
}

double MachineState::scaleWeight() const {
    if (!m_scale) return 0.0;

    // Frozen at the hot-water SAW trigger so a late tare cannot show 0g. Outside the phase
    // guard: the completion overlay reads this after the phase is already Idle.
    if (m_hotWaterFrozenWeight >= 0.0)
        return m_hotWaterFrozenWeight;

    // WeightProcessor's correction applied to the OFFSET, not via its spike-filtered
    // series, where a rejected sample would freeze the readout mid-pour.
    if (m_phase == Phase::HotWater)
        return qMax(0.0, hotWaterNetWeight(m_scale->weight()));
    double raw = m_scale->weight() - m_preShotZeroOffset;

    return raw;
}

double MachineState::scaleFlowRate() const {
    return smoothedScaleFlowRate();
}

double MachineState::smoothedScaleFlowRate() const {
    return m_cachedFlowRate;
}

void MachineState::updatePreShotZeroOffset(double offsetG) {
    if (m_preShotZeroOffset == offsetG)
        return;
    m_preShotZeroOffset = offsetG;
    emit scaleWeightChanged();
}

void MachineState::updateCachedFlowRates(double flowRate) {
    m_cachedFlowRate = flowRate;
    if (m_flowRateEmitTimer.elapsed() >= 100) {  // 10Hz cap
        m_flowRateEmitTimer.restart();
        m_flowRateTrailingTimer->stop();
        emit scaleFlowRateChanged();
    } else if (!m_flowRateTrailingTimer->isActive()) {
        m_flowRateTrailingTimer->start();
    }
}

void MachineState::tareScale() {
    if (m_waterSettling) finishWaterCapture();
    if (m_timingController && m_phase != Phase::HotWater) {
        m_timingController->tare();
        return;
    }

    // Hot water: fire-and-forget, like de1app. onScaleWeightChanged clears the baseline if
    // the scale does tare.
    if (m_phase == Phase::HotWater && m_scale && m_scale->isConnected()) {
        m_hotWaterTareBaseline = m_scale->weight();
        if (m_waterCapturing) m_waterTareAwaitingZero = true;
        m_hotWaterTareTimeMs = QDateTime::currentMSecsSinceEpoch();
        m_scale->tare();
        m_scale->resetFlowCalculation();
        m_tareCompleted = true;
        m_waitingForTare = false;
        if (m_tareTimeoutTimer)
            m_tareTimeoutTimer->stop();
        DIAG_DEBUG(SCALE, "MachineState") << "=== TARE: Hot Water fire-and-forget, baseline=" << m_hotWaterTareBaseline << "g ===";
        emit tareCompleted();
        return;
    }

    // Legacy wait-for-zero tare, without a timing controller.
    if (m_scale && m_scale->isConnected()) {
        // A second tare while waiting confuses the scale into never reporting ~0g, ending
        // in the 6s timeout (#430).
        if (m_waitingForTare) {
            DIAG_DEBUG(SCALE, "MachineState") << "TARE: Skipped (already waiting for scale response)";
            return;
        }

        m_tareCompleted = false;
        m_waitingForTare = true;

        m_scale->tare();
        m_scale->resetFlowCalculation();

        if (!m_tareTimeoutTimer) {
            m_tareTimeoutTimer = new QTimer(this);
            m_tareTimeoutTimer->setSingleShot(true);
            m_tareTimeoutTimer->setInterval(6000);
            connect(m_tareTimeoutTimer, &QTimer::timeout, this, [this]() {
                if (m_waitingForTare) {
                    DIAG_WARN(SCALE, "MachineState") << "Tare timeout: scale didn't report ~0g within 6s";
                    m_waitingForTare = false;
                    m_tareCompleted = true;
                    emit tareCompleted();
                }
            });
        }
        m_tareTimeoutTimer->start();
    }
}

void MachineState::onTimingControllerTareComplete() {
    m_tareCompleted = true;
    m_waitingForTare = false;
    emit tareCompleted();
}
