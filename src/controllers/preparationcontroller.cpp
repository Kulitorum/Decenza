#include "preparationcontroller.h"

#include "core/diagnosticlogging.h"
#include "core/settings.h"
#include "core/settings_brew.h"
#include "core/settings_dye.h"
#include "core/steamcalculations.h"
#include "machine/machinestate.h"
#include "ble/scaledeviceproxy.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace {
constexpr qint64 MaxSafeSequence = 9007199254740991LL;

QString formatGrams(double value)
{
    return QString::number(value, 'f', 1);
}

bool isPreparationPhase(MachineState::Phase phase)
{
    return phase == MachineState::Phase::Idle
        || phase == MachineState::Phase::Heating
        || phase == MachineState::Phase::Ready;
}

QString modeForOperationPhase(MachineState::Phase phase)
{
    switch (phase) {
    case MachineState::Phase::EspressoPreheating:
    case MachineState::Phase::Preinfusion:
    case MachineState::Phase::Pouring:
    case MachineState::Phase::Ending:
        return QStringLiteral("espresso");
    case MachineState::Phase::Steaming:
        return QStringLiteral("steam");
    case MachineState::Phase::HotWater:
        return QStringLiteral("hotwater");
    case MachineState::Phase::Flushing:
        return QStringLiteral("flush");
    default:
        return {};
    }
}

WeightCaptureSnapshot makeWeightSnapshot(const StableWeightCapture::Result& result,
                                         bool active, double raw, double cup,
                                         double minNet, double maxNet)
{
    WeightCaptureSnapshot state;
    state.active = active;
    state.seeded = result.seeded;
    state.loadPresent = result.loadPresent;
    state.isCaptured = result.captured;
    state.rawWeight = raw;
    state.cupWeight = cup;
    state.minNet = minNet;
    state.maxNet = maxNet;
    state.virtualZero = result.virtualZero;
    state.netWeight = result.netWeight;
    return state;
}

} // namespace

PreparationController::PreparationController(Settings* settings, MachineState* machineState,
                                             QObject* parent)
    : PreparationState(parent), m_settings(settings), m_machineState(machineState),
      m_brew(settings ? settings->brew() : nullptr)
{
    StableWeightCapture::Config milkConfig;
    milkConfig.minNet = 50.0;
    milkConfig.maxNet = 1500.0;
    milkConfig.tolerance = 1.5;
    // Short because a top-up replaces a capture; at 2.5 s users lifted before it (#2258).
    milkConfig.stableMs = 1000;
    // A top-up re-captures once the net moves more than this from the capture.
    milkConfig.rearmDelta = 2.0;
    const bool configured = m_milkCapture.setConfig(milkConfig);
    Q_ASSERT(configured);
    Q_UNUSED(configured);

    m_clock.start();
    m_wakeTimer.setSingleShot(true);
    connect(&m_wakeTimer, &QTimer::timeout, this, [this] { refresh(); });

    if (m_machineState) {
        connect(m_machineState, &MachineState::phaseChanged,
                this, &PreparationController::onPhaseChanged);
        connect(m_machineState, &MachineState::shotTimeChanged,
                this, &PreparationController::onShotTimeChanged);
        connect(m_machineState, &MachineState::tareCompleted,
                this, &PreparationController::onTareCompleted);
        connect(m_machineState, &MachineState::scaleWeightChanged,
                this, &PreparationController::onScaleWeightChanged);
        connect(m_machineState, &QObject::destroyed, this, [this] {
            m_machineState = nullptr;
            refresh();
        });
        if (m_machineState->phase() == MachineState::Phase::Steaming) {
            m_wasSteaming = true;
            m_steamElapsedTracker = m_machineState->shotTime();
        }
    }

    if (m_brew) {
        // A capture scales only the session that took it; the saved timeout may be one.
        if (!m_wasSteaming)
            restorePitcherSteamDuration();
        m_fallbackPitcherIndex = m_brew->selectedSteamPitcher();
        m_fallbackPitcherEmptyWeightG = selectedPitcherWeight();
        connect(m_brew, &SettingsBrew::doseCupTareWeightChanged,
                this, [this] { refresh(); });
        connect(m_brew, &SettingsBrew::milkAutoCaptureEnabledChanged,
                this, [this] { refresh(); });
        connect(m_brew, &SettingsBrew::selectedSteamPitcherChanged,
                this, &PreparationController::onPitcherChanged);
        connect(m_brew, &SettingsBrew::steamPitcherPresetsChanged,
                this, &PreparationController::onPitcherPresetsChanged);
        connect(m_brew, &QObject::destroyed, this, [this] {
            m_brew = nullptr;
            refresh();
        });
    }
    if (m_settings) {
        connect(m_settings, &QObject::destroyed, this, [this] {
            m_settings = nullptr;
            refresh();
        });
    }

    applyModeFromPhase();
    refresh();
}

void PreparationController::setScaleDeviceProxy(ScaleDeviceProxy* proxy)
{
    if (m_scaleDeviceProxy == proxy)
        return;
    disconnectScaleConnections();
    m_scaleDeviceProxy = proxy;
    m_scaleTargetAwaitingSample = true;
    m_realScaleSamplePending = false;
    m_scaleSamples.clear();
    m_lastScaleSample.reset();
    m_milkRemovalPending = false;
    m_milkAwaitingEmpty = false;
    if (proxy) {
        m_scaleConnections.emplace_back(connect(proxy, &ScaleDeviceProxy::connectedChanged,
                                                this, [this] {
            const bool connected = m_scaleDeviceProxy && m_scaleDeviceProxy->connected();
            if (!connected) {
                m_scaleTargetAwaitingSample = true;
                m_scaleSamples.clear();
                m_lastScaleSample.reset();
                m_milkRemovalPending = false;
                m_milkAwaitingEmpty = false;
            }
            DIAG_DEBUG(STEAM, "PreparationController")
                << QStringLiteral("Scale %1 — capture reset")
                       .arg(connected ? QStringLiteral("connected") : QStringLiteral("disconnected"));
            refresh(true);
        }));
        m_scaleConnections.emplace_back(connect(proxy, &ScaleDeviceProxy::targetChanged,
                                                this, [this] {
            // MachineState may have switched its scale immediately before the proxy
            // is re-pointed. Do not weigh with its current reading until the target
            // emits an actual sample.
            m_scaleTargetAwaitingSample = true;
            m_realScaleSamplePending = false;
            m_scaleSamples.clear();
            m_lastScaleSample.reset();
            m_milkRemovalPending = false;
            m_milkAwaitingEmpty = false;
            // Another scale's readings say nothing about the captured load.
            if (m_offerMilkG)
                closeMilkAttempt();
            DIAG_DEBUG(STEAM, "PreparationController")
                << "Scale target changed — capture reset, waiting for its first sample";
            refresh(true);
        }));
        m_scaleConnections.emplace_back(connect(proxy, &ScaleDeviceProxy::weightSampleReceived,
                                                this, &PreparationController::onScaleWeightSampleReceived));
        m_scaleConnections.emplace_back(connect(proxy, &ScaleDeviceProxy::weightChanged,
                                                this, [this] { refresh(); }));
        m_scaleConnections.emplace_back(connect(proxy, &QObject::destroyed, this, [this] {
            m_scaleDeviceProxy = nullptr;
            m_scaleTargetAwaitingSample = true;
            refresh();
        }));
    }
    refresh(true);
}

bool PreparationController::selectMode(const QString& mode)
{
    if (!PreparationSnapshot::isMode(mode) || !available()
        || (m_machineState && m_machineState->isOperating())) {
        return false;
    }
    if (m_snapshot.mode == mode) {
        refresh();
        return true;
    }

    // A milk sample cannot outlive steam mode: in espresso mode the bean detector
    // would weigh the same load.
    if (m_snapshot.mode == QLatin1String("steam") && mode != QLatin1String("steam"))
        closeMilkAttempt();

    m_snapshot.mode = mode;
    refresh();
    return true;
}

bool PreparationController::startMilkAttempt(const QString& owner)
{
    if (!available() || owner.isEmpty() || (m_machineState && m_machineState->isOperating())) {
        DIAG_WARN(STEAM, "PreparationController")
            << QStringLiteral("Milk sample refused for %1: %2")
                   .arg(owner, owner.isEmpty() ? QStringLiteral("no owner")
                                               : !available() ? QStringLiteral("unavailable")
                                                              : QStringLiteral("machine operating"));
        return false;
    }
    // The earlier capture stands until this sample replaces it.
    if (!m_snapshot.milkAttemptOpen) {
        m_snapshot.mode = QStringLiteral("steam");
        m_snapshot.milkAttemptOpen = true;
    }
    m_milkOwners.insert(owner);
    const char* blocker = milkSampleBlocker();
    DIAG_DEBUG(STEAM, "PreparationController")
        << QStringLiteral("Milk sample offered by %1%2")
               .arg(owner, blocker ? QStringLiteral(", waiting: ") + QLatin1String(blocker) : QString());
    refresh();
    return true;
}

bool PreparationController::cancelMilkAttempt(const QString& owner)
{
    // The host may already have closed the offer; withdrawing it then is not a failure.
    if (!m_milkOwners.remove(owner))
        return true;
    DIAG_DEBUG(STEAM, "PreparationController") << "Milk sample withdrawn by" << owner;
    if (m_milkOwners.isEmpty())
        closeMilkAttempt();
    refresh();
    return true;
}

void PreparationController::releaseMilkClient(const QString& clientId)
{
    const QString prefix = PreparationSnapshot::milkOwner(clientId, QString());
    const qsizetype before = m_milkOwners.size();
    m_milkOwners.removeIf([&prefix](const QString& owner) { return owner.startsWith(prefix); });
    if (m_milkOwners.size() == before)
        return;
    DIAG_DEBUG(STEAM, "PreparationController") << "Milk sample released: client closed" << clientId;
    if (m_milkOwners.isEmpty())
        closeMilkAttempt();
    refresh();
}

void PreparationController::closeMilkAttempt()
{
    m_milkOwners.clear();
    m_snapshot.milkAttemptOpen = false;
    m_offerMilkG.reset();
    m_offerBaselineLost = false;
}

bool PreparationController::setMilkTimeLocked(bool locked)
{
    if (!available())
        return false;
    if (m_snapshot.milkTimeLocked == locked)
        return true;
    m_snapshot.milkTimeLocked = locked;
    refresh();
    return true;
}

#ifdef DECENZA_TESTING
void PreparationController::setClockForTesting(std::function<qint64()> clock)
{
    m_testClock = std::move(clock);
    m_wakeTimer.stop();
    refresh(true);
}

void PreparationController::evaluateForTesting()
{
    refresh();
}
#endif

qint64 PreparationController::monotonicNowMs() const
{
#ifdef DECENZA_TESTING
    if (m_testClock)
        return m_testClock();
#endif
    return m_clock.elapsed();
}

void PreparationController::refresh(bool resetDetectors)
{
    if (m_refreshing) {
        m_refreshPending = true;
        m_resetPending = m_resetPending || resetDetectors;
        return;
    }
    m_refreshing = true;
    bool resetPass = resetDetectors || m_resetPending;
    m_resetPending = false;
    do {
        m_refreshPending = false;
        refreshPass(resetPass);
        resetPass = m_resetPending;
        m_resetPending = false;
    } while (m_refreshPending);
    m_refreshing = false;
}

void PreparationController::refreshPass(bool resetDetectors)
{
    const qint64 nowMs = monotonicNowMs();
    const bool stateAvailable = m_settings && m_brew && m_machineState;
    const bool scaleAvailable = scaleCanCapture();
    const double scaleWeight = scaleAvailable && m_machineState
        ? m_machineState->scaleWeight() : 0.0;
    const bool validWeight = std::isfinite(scaleWeight);
    const double rawWeight = validWeight ? scaleWeight : 0.0;
    const bool preparationPhase = canCaptureInPreparationPhase();
    const bool scaleUsable = stateAvailable && scaleAvailable && validWeight;
    const bool beanActive = scaleUsable
        && preparationPhase && m_snapshot.mode == QLatin1String("espresso");
    const char* milkBlocker = stateAvailable ? milkSampleBlocker() : nullptr;
    bool milkActive = scaleUsable && preparationPhase && !milkBlocker;
    using Arming = StableWeightCapture::Arming;
    const auto arming = [scaleUsable](bool active) {
        return active ? Arming::Armed : scaleUsable ? Arming::Tracking : Arming::Off;
    };
    const Arming beanArming = arming(beanActive);
    const Arming milkArming = arming(milkActive);
    const auto gateReason = [&](Arming a, const char* trackingReason) -> const char* {
        if (a == Arming::Off)
            return !stateAvailable ? "settings or machine state missing"
                : !scaleAvailable ? scaleCaptureBlocker()
                : "non-finite scale reading";
        if (a == Arming::Tracking)
            return !preparationPhase ? "machine not idle" : trackingReason;
        return nullptr;
    };
    const char* milkGateReason = gateReason(milkArming, milkBlocker);
    const double configuredBeanCupWeight = m_brew ? m_brew->doseCupTareWeight() : 0.0;
    const double beanCupWeight = std::isfinite(configuredBeanCupWeight)
        ? std::max(0.0, configuredBeanCupWeight) : 0.0;
    const double milkCupWeight = selectedPitcherWeight();

    StableWeightCapture::Result beanResult;
    StableWeightCapture::Result milkResult;
    if (m_dropMilkCapture) {
        // A Tracking pass forgets the standing capture and keeps the empty reading.
        m_milkCapture.update(rawWeight, milkCupWeight,
                             scaleUsable ? Arming::Tracking : Arming::Off, nowMs);
        m_dropMilkCapture = false;
    }
    if (resetDetectors) {
        // Disarm first so a tare/device swap cannot emit a capture from the old
        // baseline before the new input starts its baseline dwell.
        m_beanCapture.update(rawWeight, beanCupWeight, Arming::Off, nowMs);
        m_milkCapture.update(rawWeight, milkCupWeight, Arming::Off, nowMs);
    }
    beanResult = m_beanCapture.update(rawWeight, beanCupWeight, beanArming, nowMs);
    milkResult = m_milkCapture.update(rawWeight, milkCupWeight, milkArming, nowMs);

    if (!beanResult.valid || !milkResult.valid) {
        // A non-finite scale sample is never allowed to carry a previous load
        // into the published snapshot or the next capture.
        m_beanCapture.update(0.0, beanCupWeight, Arming::Off, nowMs);
        m_milkCapture.update(0.0, milkCupWeight, Arming::Off, nowMs);
        beanResult = m_beanCapture.update(0.0, beanCupWeight, Arming::Off, nowMs);
        milkResult = m_milkCapture.update(0.0, milkCupWeight, Arming::Off, nowMs);
    }

    // A reset with the captured pitcher still on makes the detector take it for the
    // empty scale, so a later top-up would be weighed as the added milk less the
    // pitcher. The capture stands; nothing more is weighed until the lift.
    if (m_offerMilkG && !m_offerBaselineLost
        && (resetDetectors || milkArming == Arming::Off || !milkResult.valid)) {
        m_offerBaselineLost = true;
        DIAG_DEBUG(STEAM, "PreparationController")
            << QStringLiteral("Milk top-ups off until the pitcher is lifted: scale reset, %1 g stands")
                   .arg(formatGrams(*m_offerMilkG));
    }
    for (const QString& line : captureTransitions(m_beanLog, beanResult, beanArming,
                                                  gateReason(beanArming, "not in espresso mode"),
                                                  rawWeight, beanCupWeight))
        DIAG_DEBUG(SHOT, "PreparationController") << line;
    for (const QString& line : captureTransitions(m_milkLog, milkResult, milkArming, milkGateReason,
                                                  rawWeight, milkCupWeight))
        DIAG_DEBUG(STEAM, "PreparationController") << line;
    const bool wasMilkLoadPresent = m_snapshot.milk.loadPresent;
    if (beanResult.baselineSettled)
        m_beanLog.baselineTareSequence = m_tareSequence;
    if (milkResult.baselineSettled)
        m_milkLog.baselineTareSequence = m_tareSequence;
    if (m_milkAwaitingEmpty && wasMilkLoadPresent && !milkResult.loadPresent)
        m_milkRemovalPending = true;
    // After a capture, the load leaving ends the offer, so a cup set down next is
    // not taken for milk (#2058). Judged from the raw reading, not the detector: a
    // tare or a scale dropout resets the detector with the pitcher still on, and it
    // would then never see the lift.
    if (m_offerMilkG && scaleUsable && rawWeight < m_offerRefRaw - m_offerGrossG / 2.0) {
        DIAG_INFO(STEAM, "PreparationController")
            << QStringLiteral("Milk sample ended: pitcher lifted, %1 g stands")
                   .arg(formatGrams(*m_offerMilkG));
        closeMilkAttempt();
        milkActive = false;
        // The relock below follows the detector's load, which a reset has cleared.
        if (!m_snapshot.milkTimeLocked && m_snapshot.mode == QLatin1String("steam") && preparationPhase) {
            DIAG_DEBUG(STEAM, "PreparationController") << "Manual steam time cleared: pitcher lifted";
            m_snapshot.milkTimeLocked = true;
        }
    }
    if (m_milkRemovalPending && milkResult.baselineSettled && !milkResult.loadPresent) {
        DIAG_DEBUG(STEAM, "PreparationController")
            << QStringLiteral("Milk unloaded settled %1")
                   .arg(sampleDiagnostics(m_milkLog, m_milkCapture, milkResult, rawWeight, milkCupWeight));
        m_milkRemovalPending = false;
        m_milkAwaitingEmpty = false;
    }
    handleBeanResult(beanResult, rawWeight, beanCupWeight);
    handleMilkResult(milkResult, rawWeight);

    if (!milkActive) {
        m_rejectedMilkRaw.reset();
        m_rejectedMilkNet.reset();
    }
    const bool realScaleSample = m_realScaleSamplePending;
    m_realScaleSamplePending = false;
    // Lifting the pitcher clears a manual ±5 override whether or not a sample is
    // being collected, so this follows the tracked load, not the capture arming.
    if (!resetDetectors && realScaleSample && milkArming != Arming::Off && validWeight
        && !m_snapshot.milkTimeLocked && wasMilkLoadPresent && !milkResult.loadPresent
        && m_snapshot.mode == QLatin1String("steam") && preparationPhase) {
        DIAG_DEBUG(STEAM, "PreparationController") << "Manual steam time cleared: pitcher lifted";
        m_snapshot.milkTimeLocked = true;
    }

    m_snapshot.bean = beanSnapshot(beanResult, beanActive, rawWeight, beanCupWeight);
    m_snapshot.milk = milkSnapshot(milkResult, milkActive, rawWeight, milkCupWeight);
    applySnapshot(m_snapshot, stateAvailable, true);
    scheduleWake(beanResult.nextWakeMs, milkResult.nextWakeMs);
}

void PreparationController::onPhaseChanged()
{
    if (!m_machineState)
        return;
    const MachineState::Phase phase = m_machineState->phase();
    if (phase == MachineState::Phase::Steaming) {
        if (!m_wasSteaming) {
            m_steamElapsedTracker = 0.0;
            beginSteamSession();
        }
        m_wasSteaming = true;
    } else {
        if (m_wasSteaming)
            finishSteamSession();
        m_wasSteaming = false;
    }
    applyModeFromPhase();
    refresh();
}

void PreparationController::onScaleWeightChanged()
{
    refresh();
}

void PreparationController::onScaleWeightSampleReceived(double weight)
{
    if (!m_scaleDeviceProxy || !m_scaleDeviceProxy->connected()
        || !m_machineState || m_scaleDeviceProxy->target() != m_machineState->scale()
        || !std::isfinite(weight)) {
        return;
    }
    m_scaleTargetAwaitingSample = false;
    m_realScaleSamplePending = true;
    const qint64 now = monotonicNowMs();
    m_lastScaleSample = ScaleSample{now, weight};
    m_scaleSamples.push_back(*m_lastScaleSample);
    const int keepMs = std::max(m_beanCapture.config().stableMs, m_milkCapture.config().stableMs);
    while (!m_scaleSamples.empty()
           && (m_scaleSamples.front().timeMs < now - keepMs || m_scaleSamples.size() > 256))
        m_scaleSamples.pop_front();
    refresh();
}

void PreparationController::onShotTimeChanged()
{
    if (m_machineState && m_machineState->phase() == MachineState::Phase::Steaming) {
        const double shotTime = m_machineState->shotTime();
        if (std::isfinite(shotTime) && shotTime >= 0.0)
            m_steamElapsedTracker = shotTime;
    }
}

void PreparationController::onTareCompleted()
{
    DIAG_DEBUG(STEAM, "PreparationController") << "Tare reported — capture reset";
    ++m_tareSequence;
    m_offerRefRaw = 0.0; // the captured load now reads zero
    m_scaleSamples.clear();
    m_lastScaleSample.reset();
    m_milkRemovalPending = false;
    m_milkAwaitingEmpty = false;
    m_rejectedMilkRaw.reset();
    m_rejectedMilkNet.reset();
    refresh(true);
}

void PreparationController::onPitcherChanged()
{
    // A captured net is the old pitcher's. An open attempt stays open, now waiting
    // for the new pitcher's sample.
    m_offerMilkG.reset();
    m_offerBaselineLost = false;
    m_dropMilkCapture = true;
    m_snapshot.sessionMeasuredMilkG = 0.0;
    m_snapshot.steamTimeoutScaled = false;
    m_snapshot.milkTimeLocked = true;
    m_fallbackPitcherIndex = m_brew ? m_brew->selectedSteamPitcher() : -1;
    m_fallbackPitcherEmptyWeightG = selectedPitcherWeight();
    m_rejectedMilkRaw.reset();
    m_rejectedMilkNet.reset();
    // A changed cup tare alters the captured net. Let the detector observe that
    // input change while retaining its seeded scale baseline.
    refresh();
}

void PreparationController::onPitcherPresetsChanged()
{
    const int index = m_brew ? m_brew->selectedSteamPitcher() : -1;
    const double emptyWeightG = selectedPitcherWeight();
    if (index != m_fallbackPitcherIndex
        || emptyWeightG != m_fallbackPitcherEmptyWeightG) {
        m_rejectedMilkRaw.reset();
        m_rejectedMilkNet.reset();
    }
    m_fallbackPitcherIndex = index;
    m_fallbackPitcherEmptyWeightG = emptyWeightG;
    refresh();
}

int PreparationController::scaledSteamDurationAtStart(QString* source) const
{
    if (!m_brew) {
        if (source) *source = QStringLiteral("not scaled: settings missing");
        return 0;
    }
    return scaledSteamDurationAtStart(m_brew->getSteamPitcherPreset(m_brew->selectedSteamPitcher()),
        m_brew->milkAutoCaptureEnabled(), source);
}

int PreparationController::scaledSteamDurationAtStart(const QVariantMap& pitcher,
    bool milkAutoCaptureEnabled, QString* source) const
{
    // Only a capture changes the time: a load on the scale at steam start (a cup
    // on the drip tray) is not milk.
    const double milk = m_snapshot.sessionMeasuredMilkG;
    const int seconds = m_snapshot.milkTimeLocked
        ? SteamCalculations::scaledSteamTime(pitcher, milkAutoCaptureEnabled, milk)
        : 0;
    if (source) {
        const char* blocker = SteamCalculations::steamScalingBlocker(
            pitcher, milkAutoCaptureEnabled);
        QString why;
        if (seconds > 0) {
            why = QStringLiteral("%1 g captured").arg(formatGrams(milk));
        } else if (!m_snapshot.milkTimeLocked) {
            why = QStringLiteral("not scaled: time unlocked");
        } else if (blocker) {
            why = QStringLiteral("not scaled: %1").arg(QLatin1String(blocker));
        } else {
            const char* sample = milkSampleBlocker();
            why = QStringLiteral("no milk captured (sample %1, %2)")
                .arg(sample ? QLatin1String(sample) : QLatin1String("offered, not settled"),
                     m_snapshot.milk.loadPresent ? QLatin1String("load on scale")
                                                 : QLatin1String("scale empty"));
        }
        *source = why + QStringLiteral(" [milk=%1 g weight-timed=%2 pitcher-rate=%3 s/g pitcher=%4 empty=%5 g]")
            .arg(formatGrams(milk), milkAutoCaptureEnabled ? QLatin1String("on") : QLatin1String("off"),
                 QString::number(SteamCalculations::presetSecondsPerGram(pitcher), 'g', 3),
                 pitcher.isEmpty() ? QStringLiteral("none")
                                   : pitcher.value(QStringLiteral("name")).toString(),
                 formatGrams(selectedPitcherWeight()));
    }
    return seconds;
}

int PreparationController::plannedSteamDurationSec() const
{
    if (!m_brew)
        return 0;
    if (m_machineState && m_machineState->phase() == MachineState::Phase::Steaming)
        return m_brew->steamTimeout();
    return plannedSteamDurationSec(m_brew->getSteamPitcherPreset(m_brew->selectedSteamPitcher()),
        m_brew->milkAutoCaptureEnabled(), m_brew->steamTimeout());
}

int PreparationController::plannedSteamDurationSec(const QVariantMap& pitcher,
    bool milkAutoCaptureEnabled, int timeoutSec) const
{
    if (!m_brew)
        return 0;
    if (m_machineState && m_machineState->phase() == MachineState::Phase::Steaming)
        return timeoutSec;
    const int scaled = scaledSteamDurationAtStart(pitcher, milkAutoCaptureEnabled);
    return scaled > 0 ? scaled : timeoutSec;
}

void PreparationController::beginSteamSession()
{
    m_snapshot.steamPourRecorded = false;
    QString source;
    const int seconds = scaledSteamDurationAtStart(&source);
    DIAG_INFO(STEAM, "PreparationController")
        << (seconds > 0 ? QStringLiteral("Steam start: %1 s scaled, %2").arg(seconds).arg(source)
                        : QStringLiteral("Steam start: preset duration %1 s, %2")
                              .arg(m_brew ? m_brew->steamTimeout() : 0).arg(source));
    if (seconds <= 0)
        return;

    m_brew->setSteamTimeout(seconds);
    m_snapshot.steamTimeoutScaled = true;
    emit steamTimeoutImmediateRequested(seconds);
}

void PreparationController::finishSteamSession()
{
    m_snapshot.steamPourRecorded = m_steamElapsedTracker >= 1.0
        && m_snapshot.sessionMeasuredMilkG > 0.0 && m_brew;
    if (m_snapshot.steamPourRecorded) {
        m_brew->setLastSteamMilkG(m_snapshot.sessionMeasuredMilkG);
        m_brew->setLastSteamTimeS(m_steamElapsedTracker);
        m_brew->setLastSteamPourMilkG(m_snapshot.sessionMeasuredMilkG);
        const int selected = m_brew->selectedSteamPitcher();
        QString pitcherName = m_brew->getSteamPitcherPreset(selected)
                                  .value(QStringLiteral("name")).toString();
        // Duplicate names from before names had to be unique are left in
        // storage; a shared name cannot say which pitcher the pour was with.
        if (m_brew->steamPitcherNameTaken(pitcherName, selected))
            pitcherName.clear();
        m_brew->setLastSteamPitcherName(pitcherName);
        DIAG_INFO(STEAM, "PreparationController").noquote()
            << QStringLiteral("Steam pour recorded: %1 g milk, %2 s, pitcher=%3")
                   .arg(m_snapshot.sessionMeasuredMilkG, 0, 'f', 1)
                   .arg(m_steamElapsedTracker, 0, 'f', 1).arg(pitcherName);
    }
    m_steamElapsedTracker = 0.0;
    m_snapshot.sessionMeasuredMilkG = 0.0;
    m_snapshot.steamTimeoutScaled = false;
    m_snapshot.milkTimeLocked = true;

    if (m_brew) {
        const QVariantMap pitcher = restorePitcherSteamDuration();
        if (!pitcher.isEmpty())
            m_brew->setSteamFlow(pitcher.value(QStringLiteral("flow"), 150).toInt());
    }
    emit steamSessionEndedRequested();
}

QVariantMap PreparationController::restorePitcherSteamDuration()
{
    const int selected = m_brew->selectedSteamPitcher();
    const QVariantMap pitcher = m_brew->getSteamPitcherPreset(selected);
    if (pitcher.isEmpty() || pitcher.value(QStringLiteral("disabled")).toBool())
        return {};
    m_brew->setSteamTimeout(m_brew->effectiveSteamDurationSec(selected, 0.0));
    return pitcher;
}

void PreparationController::scheduleWake(std::optional<qint64> beanWake,
                                         std::optional<qint64> milkWake)
{
    std::optional<qint64> wake = beanWake;
    if (milkWake && (!wake || *milkWake < *wake))
        wake = milkWake;
    if (!wake) {
        m_wakeTimer.stop();
        return;
    }
#ifdef DECENZA_TESTING
    if (m_testClock) {
        m_wakeTimer.stop();
        return;
    }
#endif
    const qint64 remaining = std::max<qint64>(1, *wake - monotonicNowMs());
    const int interval = static_cast<int>(std::min<qint64>(remaining,
                                                           std::numeric_limits<int>::max()));
    m_wakeTimer.start(interval);
}

void PreparationController::disconnectScaleConnections()
{
    for (const QMetaObject::Connection& connection : m_scaleConnections)
        disconnect(connection);
    m_scaleConnections.clear();
}

void PreparationController::applyModeFromPhase()
{
    if (!m_machineState)
        return;
    // Any operation ends an offer except a wand purge, which readies the steam the
    // Steam row is still offering for. onPhaseChanged() runs a steam's start
    // decision first, so that decision still sees the offer it logs.
    if (m_machineState->isOperating() && m_machineState->phase() != MachineState::Phase::SteamPurge)
        closeMilkAttempt();
    const QString operationMode = modeForOperationPhase(m_machineState->phase());
    if (!operationMode.isEmpty())
        m_snapshot.mode = operationMode;
}

bool PreparationController::canCaptureInPreparationPhase() const
{
    if (!m_machineState || m_machineState->isOperating())
        return false;
    return isPreparationPhase(m_machineState->phase());
}

const char* PreparationController::steamTimeBlocker() const
{
    if (!m_brew)
        return "settings missing";
    if (!m_snapshot.milkTimeLocked)
        return "time unlocked";
    return SteamCalculations::steamScalingBlocker(
        m_brew->getSteamPitcherPreset(m_brew->selectedSteamPitcher()),
        m_brew->milkAutoCaptureEnabled());
}

const char* PreparationController::milkSampleBlocker() const
{
    if (!m_snapshot.milkAttemptOpen)
        return "no milk sample offered";
    if (!m_brew)
        return "settings missing";
    if (!m_brew->milkAutoCaptureEnabled())
        return "weight-timed steaming off";
    const QVariantMap pitcher = m_brew->getSteamPitcherPreset(m_brew->selectedSteamPitcher());
    if (pitcher.isEmpty())
        return "no pitcher preset selected";
    if (pitcher.value(QStringLiteral("disabled")).toBool())
        return "heater-off preset";
    if (!(selectedPitcherWeight() > 0.0))
        return "no empty-pitcher weight saved";
    return nullptr;
}

const char* PreparationController::scaleCaptureBlocker() const
{
    if (!m_scaleDeviceProxy)
        return "no scale proxy";
    if (!m_scaleDeviceProxy->connected())
        return "scale not connected";
    if (m_scaleDeviceProxy->isFlowScale())
        return "flow scale (no absolute weight)";
    if (m_scaleTargetAwaitingSample)
        return "waiting for the scale's first sample";
    if (!m_machineState || m_scaleDeviceProxy->target() != m_machineState->scale())
        return "scale proxy and machine state point at different scales";
    return nullptr;
}

QStringList PreparationController::captureTransitions(CaptureLog& log,
                                                     const StableWeightCapture::Result& result,
                                                     StableWeightCapture::Arming arming,
                                                     const char* reason, double raw,
                                                     double cup)
{
    // Runs on every scale sample; text is built only for a line that is written.
    QStringList lines;
    const QString label = QLatin1String(log.label);
    const auto values = [&] {
        return QStringLiteral("raw=%1 zero=%2 %3=%4")
            .arg(formatGrams(raw),
                 result.seeded ? formatGrams(result.virtualZero) : QStringLiteral("none"),
                 QLatin1String(log.cupName), formatGrams(cup));
    };
    if (!log.gateLogged || arming != log.arming || reason != log.reason) {
        log.gateLogged = true;
        log.arming = arming;
        log.reason = reason;
        using Arming = StableWeightCapture::Arming;
        const char* state = arming == Arming::Off ? "off" : arming == Arming::Tracking ? "tracking" : "armed";
        lines << QStringLiteral("%1 capture %2%3 mode=%4 %5")
                     .arg(label, QLatin1String(state),
                          reason ? QStringLiteral(": ") + QLatin1String(reason) : QString(),
                          m_snapshot.mode, values());
    }
    if (result.seeded != log.seeded) {
        log.seeded = result.seeded;
        log.zero = result.virtualZero;
        lines << label + (result.seeded ? QStringLiteral(" empty reading learned ")
                                        : QStringLiteral(" empty reading cleared "))
                     + values();
    } else if (result.seeded && std::abs(result.virtualZero - log.zero) >= 1.0) {
        // Noise re-adopts the empty reading on every settle; a gram is a real move.
        lines << QStringLiteral("%1 empty reading moved from %2 %3")
                     .arg(label, formatGrams(log.zero), values());
        log.zero = result.virtualZero;
    }
    if (result.loadPresent != log.load) {
        log.load = result.loadPresent;
        lines << label
                + (result.loadPresent
                       ? QStringLiteral(" load placed load=%1 net=%2 ")
                             .arg(formatGrams(raw - result.virtualZero), formatGrams(result.netWeight))
                       : QStringLiteral(" load removed after net=%1 ").arg(formatGrams(log.loadedNet)))
                + values();
    }
    // What the load settled at, if it moved after a capture (#2462).
    if (result.loadPresent)
        log.loadedNet = result.netWeight;
    return lines;
}

double PreparationController::selectedPitcherWeight() const
{
    if (!m_brew)
        return 0.0;
    const QVariantMap pitcher = m_brew->getSteamPitcherPreset(m_brew->selectedSteamPitcher());
    if (pitcher.isEmpty() || pitcher.value(QStringLiteral("disabled")).toBool())
        return 0.0;
    const double weight = pitcher.value(QStringLiteral("pitcherWeightG")).toDouble();
    return std::isfinite(weight) && weight > 0.0 ? weight : 0.0;
}

void PreparationController::handleBeanResult(const StableWeightCapture::Result& result,
                                             double rawWeight, double cupWeight)
{
    if (result.rejectedGrams) {
        const auto config = m_beanCapture.config();
        DIAG_DEBUG(SHOT, "PreparationController")
            << QStringLiteral("Dose load rejected net=%1 outside %2-%3 g %4")
                   .arg(formatGrams(*result.rejectedGrams), formatGrams(config.minNet),
                        formatGrams(config.maxNet),
                        sampleDiagnostics(m_beanLog, m_beanCapture, result, rawWeight, cupWeight));
    }
    if (!result.capturedGrams || !m_settings || !m_brew || !m_settings->dye())
        return;
    const double grams = *result.capturedGrams;
    DIAG_INFO(SHOT, "PreparationController")
        << QStringLiteral("Dose captured %1 g %2")
               .arg(formatGrams(grams),
                    sampleDiagnostics(m_beanLog, m_beanCapture, result, rawWeight, cupWeight));
    m_settings->dye()->setDyeBeanWeight(grams);
    m_snapshot.lastBeanGrams = grams;
    if (m_snapshot.beanCaptureSequence < MaxSafeSequence)
        ++m_snapshot.beanCaptureSequence;
    if (m_brew->doseCaptureSoundEnabled())
        emit captureDingRequested();
}

QString PreparationController::sampleDiagnostics(const CaptureLog& log,
                                                 const StableWeightCapture& capture,
                                                 const StableWeightCapture::Result& result,
                                                 double rawWeight, double cupWeight) const
{
    const qint64 now = monotonicNowMs();
    const int windowMs = capture.config().stableMs;
    const qint64 since = now - windowMs;
    int count = 0;
    double minimum = 0.0;
    double maximum = 0.0;
    for (const auto& sample : m_scaleSamples) {
        if (sample.timeMs < since)
            continue;
        if (count++ == 0)
            minimum = maximum = sample.weight;
        else {
            minimum = std::min(minimum, sample.weight);
            maximum = std::max(maximum, sample.weight);
        }
    }
    const QString last = m_lastScaleSample ? formatGrams(m_lastScaleSample->weight) : QStringLiteral("none");
    const QString age = m_lastScaleSample ? QString::number(now - m_lastScaleSample->timeMs) : QStringLiteral("none");
    const QString range = count ? formatGrams(minimum) + QStringLiteral("..") + formatGrams(maximum)
                                : QStringLiteral("none");
    return QStringLiteral("[scaleSample=%1 captureRaw=%2 zero=%3 %4=%5 net=%6 samples%7=%8 windowMs=%9 ageMs=%10 range=%11 tareBaseline=%12 tareNow=%13]")
        .arg(last).arg(formatGrams(rawWeight))
        .arg(result.seeded ? formatGrams(result.virtualZero) : QStringLiteral("none"))
        .arg(QLatin1String(log.cupName)).arg(formatGrams(cupWeight)).arg(formatGrams(result.netWeight))
        .arg(m_scaleSamples.size() == 256 ? QStringLiteral("AtLeast") : QString())
        .arg(count).arg(windowMs).arg(age).arg(range)
        .arg(log.baselineTareSequence).arg(m_tareSequence);
}

void PreparationController::handleMilkResult(const StableWeightCapture::Result& result,
                                             double rawWeight)
{
    if (m_offerBaselineLost)
        return;
    if (result.rejectedGrams) {
        // The event is raised for the current raw sample; retain that exact value
        // to match MilkCapture's rejected-load hold tolerance.
        m_rejectedMilkRaw = rawWeight;
        m_rejectedMilkNet = *result.rejectedGrams;
        const auto config = m_milkCapture.config();
        m_milkAwaitingEmpty = true;
        DIAG_DEBUG(STEAM, "PreparationController")
            << QStringLiteral("Milk load rejected net=%1 outside %2-%3 g %4")
                   .arg(formatGrams(*result.rejectedGrams), formatGrams(config.minNet),
                        formatGrams(config.maxNet),
                        sampleDiagnostics(m_milkLog, m_milkCapture, result, rawWeight,
                                          selectedPitcherWeight()));
    }
    if (!result.capturedGrams || !m_brew)
        return;

    const double grams = *result.capturedGrams;
    m_milkAwaitingEmpty = true;
    // The same milk settling again (after a wand purge, or scale noise) is not news.
    if (m_offerMilkG && std::abs(grams - *m_offerMilkG) <= m_milkCapture.config().rearmDelta)
        return;
    int seconds = 0;
    m_snapshot.sessionMeasuredMilkG = grams;
    QStringList owners(m_milkOwners.cbegin(), m_milkOwners.cend());
    owners.sort();
    m_offerMilkG = grams;
    m_offerRefRaw = rawWeight;
    m_offerGrossG = rawWeight - result.virtualZero;
    if (m_snapshot.milkTimeLocked) {
        seconds = m_brew->scaledSteamTime(m_brew->selectedSteamPitcher(), grams);
        if (seconds > 0) {
            m_brew->setSteamTimeout(seconds);
            m_snapshot.steamTimeoutScaled = true;
            emit applySteamSettingsRequested();
        }
    }
    const char* blocker = steamTimeBlocker();
    DIAG_INFO(STEAM, "PreparationController")
        << QStringLiteral("Milk captured %1 g for %2 -> %3 %4")
               .arg(formatGrams(grams), owners.join(QLatin1String(", ")),
                    seconds > 0 ? QStringLiteral("%1 s steam").arg(seconds)
                                : QStringLiteral("time not scaled: %1")
                                      .arg(QLatin1String(blocker ? blocker : "rate gave 0 s")),
                    sampleDiagnostics(m_milkLog, m_milkCapture, result, rawWeight,
                                      selectedPitcherWeight()));
    m_snapshot.lastMilkGrams = grams;
    m_snapshot.lastMilkSeconds = seconds;
    if (m_snapshot.milkCaptureSequence < MaxSafeSequence)
        ++m_snapshot.milkCaptureSequence;
    if (seconds > 0 && m_brew->doseCaptureSoundEnabled())
        emit captureDingRequested();
}

WeightCaptureSnapshot PreparationController::beanSnapshot(
    const StableWeightCapture::Result& result, bool active, double raw, double cup) const
{
    const auto config = m_beanCapture.config();
    return makeWeightSnapshot(result, active, raw, cup, config.minNet, config.maxNet);
}

WeightCaptureSnapshot PreparationController::milkSnapshot(
    const StableWeightCapture::Result& result, bool active, double raw, double cup) const
{
    const auto config = m_milkCapture.config();
    WeightCaptureSnapshot state = makeWeightSnapshot(result, active, raw, cup, config.minNet, config.maxNet);
    const bool rejectedHolds = m_rejectedMilkRaw && m_rejectedMilkNet && result.loadPresent
        && std::abs(raw - *m_rejectedMilkRaw) <= config.tolerance;
    state.lighterThanPitcher = rejectedHolds && *m_rejectedMilkNet < -5.0;
    state.belowMinimum = rejectedHolds && *m_rejectedMilkNet >= -5.0
        && *m_rejectedMilkNet < state.minNet;
    return state;
}
