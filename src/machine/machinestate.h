#pragma once

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QElapsedTimer>
#include "../ble/protocol/de1characteristics.h"
#include "machinephase.h"
#include "warmuptimer.h"
#include "history/shotwaterresult.h"

class DE1Device;
class ScaleDevice;
class Profile;
class Settings;
class ShotTimingController;

class MachineState : public QObject {
    Q_OBJECT

    // Registered to QML as a singleton by MachineStateForeign (core/contextsingletons_qml.h).
    // Qt resolves a singleton's enums INSIDE
    // the instance guard (qqmltypewrapper.cpp:325; an uncreatable type takes the `else` at
    // :361), so every `MachineState.Phase.X` in qml/ needs the instance published. Missed,
    // `.Phase` throws, but the quiet damage is `Connections { target: MachineState }` never
    // connecting and `MachineState.isReady` reading falsy — debug the Connections, not the
    // enums. tst_qmlregistration asserts the publish call. QML_FOREIGN registers this
    // metaobject, so Q_ENUM(Phase) is still exported.

    Q_PROPERTY(Phase phase READ phase NOTIFY phaseChanged)
    Q_PROPERTY(bool isFlowing READ isFlowing NOTIFY phaseChanged)
    Q_PROPERTY(bool isHeating READ isHeating NOTIFY phaseChanged)
    Q_PROPERTY(bool isReady READ isReady NOTIFY phaseChanged)
    Q_PROPERTY(bool isOperating READ isOperating NOTIFY phaseChanged)
    Q_PROPERTY(QString controlContextId READ controlContextId NOTIFY controlContextIdChanged)
    Q_PROPERTY(double shotTime READ shotTime NOTIFY shotTimeChanged)
    Q_PROPERTY(double targetWeight READ targetWeight WRITE setTargetWeight NOTIFY targetWeightChanged)
    Q_PROPERTY(bool canDecreaseTargetWeight READ canDecreaseTargetWeight NOTIFY targetWeightChanged)
    Q_PROPERTY(double targetVolume READ targetVolume WRITE setTargetVolume NOTIFY targetVolumeChanged)
    // Saved water volume plus this pour's -/+ adjustment, which is discarded when the pour
    // ends or another vessel is picked.
    Q_PROPERTY(double hotWaterTargetWeight READ hotWaterTargetWeight NOTIFY hotWaterTargetWeightChanged)
    // The scale ACTUALLY serving, not always the saved primary: the WiFi→BLE fallback keeps
    // the WiFi primary on purpose, and a USB scale never occupies main()'s physicalScale.
    // Per-scale persistent state (SAW learning, the Calibration tab's model/reset) must key
    // on THIS, so the pool written is the pool shown. See docs/CLAUDE_MD/SAW_LEARNING.md.
    Q_PROPERTY(QString activeScaleType READ activeScaleType NOTIFY activeScaleTypeChanged)
    // Paired with activeScaleType so a UI cannot name one scale while showing the other's model.
    Q_PROPERTY(QString activeScaleName READ activeScaleName NOTIFY activeScaleTypeChanged)
    Q_PROPERTY(double scaleWeight READ scaleWeight NOTIFY scaleWeightChanged)
    Q_PROPERTY(double scaleFlowRate READ scaleFlowRate NOTIFY scaleFlowRateChanged)
    Q_PROPERTY(double smoothedScaleFlowRate READ smoothedScaleFlowRate NOTIFY scaleFlowRateChanged)
    Q_PROPERTY(double cumulativeVolume READ cumulativeVolume NOTIFY cumulativeVolumeChanged)
    Q_PROPERTY(double preinfusionVolume READ preinfusionVolume NOTIFY preinfusionVolumeChanged)
    Q_PROPERTY(double pourVolume READ pourVolume NOTIFY pourVolumeChanged)
    // The front standby switch is cutting AC power (Error_NoAC). False while disconnected
    // and for the first seconds of any Error_NoAC episode — the machine reports it briefly
    // while waking or heating — and on firmware that reports it unreliably.
    Q_PROPERTY(bool standbySwitchOpen READ standbySwitchOpen NOTIFY standbySwitchOpenChanged)
    Q_PROPERTY(int warmupRemainingSec READ warmupRemainingSec NOTIFY warmupRemainingSecChanged)
public:
    enum class Phase {
#define DECENZA_DECLARE_MACHINE_STATE_PHASE(name) name,
        DECENZA_MACHINE_PHASES(DECENZA_DECLARE_MACHINE_STATE_PHASE)
#undef DECENZA_DECLARE_MACHINE_STATE_PHASE
    };
    Q_ENUM(Phase)

    explicit MachineState(DE1Device* device, QObject* parent = nullptr);
    // Clears the SAW scale-type provider syncServingScale() installed, which captures `this`.
    ~MachineState() override;

    Phase phase() const { return m_phase; }
    QString controlContextId() const { return m_controlContextId; }
    QString phaseString() const;
    bool isFlowing() const;
    bool isHeating() const;
    bool isReady() const;
    // From preheating until the machine has finished with the shot, flowing or not.
    static bool isEspressoPhase(Phase phase);
    // Refill is not an operation: it can stay latched while the user tops up the tank.
    bool isOperating() const;
    double shotTime() const;
    double targetWeight() const { return m_targetWeight; }
    // A target of zero disables stop-at-weight, so a live decrease must stop above it. The
    // extraction buttons and MainController::bumpTargetWeight() both gate on this one rule.
    static constexpr double MinLiveTargetWeightG = 1.0;
    bool canDecreaseTargetWeight() const { return m_targetWeight > MinLiveTargetWeightG; }
    // True when the machine ends the shot at the target weight by itself, from its own scale.
    bool machineStopsAtWeight() const { return m_machineStopsAtWeight; }
    // The weight the APP has to stop at: none when the machine does it.
    double appStopWeight() const { return m_machineStopsAtWeight ? 0.0 : m_targetWeight; }
    // True when the machine ends the steam at the user's milk temperature.
    bool steamEndsAtMilkTemperature() const;
    double targetVolume() const { return m_targetVolume; }
    double hotWaterTargetWeight() const;
    // The weight range of the vessel editor (HotWaterPage.qml volumeInput).
    static constexpr double MinHotWaterTargetG = 10.0;
    static constexpr double MaxHotWaterTargetG = 500.0;
    // Weight-mode pour with a physical scale only; clamps to the editor's range and leaves
    // the saved volume alone. False only when this pour cannot be adjusted; a press at the
    // limit is a no-op.
    bool adjustHotWaterTarget(double deltaG);
    double cumulativeVolume() const { return m_cumulativeVolume; }
    quint64 hotWaterCycleId() const { return m_waterCycleId; }
    double preinfusionVolume() const { return m_preinfusionVolume; }
    double pourVolume() const { return m_pourVolume; }
    bool standbySwitchOpen() const { return m_standbySwitchOpen; }
    int warmupRemainingSec() const { return m_warmupTimer.remainingSec(); }
    ScaleDevice* scale() const;
    void setScale(ScaleDevice* scale);
    QString activeScaleType() const;
    QString activeScaleName() const;
    void setSettings(Settings* settings);
    void setTimingController(ShotTimingController* controller);
    void setTargetWeight(double weight);
    void setTargetVolume(double volume);
    void setProfileType(const QString& type) { m_profileType = type; }
    double scaleWeight() const;
    double scaleFlowRate() const;
    double smoothedScaleFlowRate() const;

    // These two are public because main.cpp wires them from WeightProcessor across the
    // worker-thread boundary.
    void updateCachedFlowRates(double flowRate);
    void updatePreShotZeroOffset(double offsetG);

    void onFlowSample(double flowRate, double deltaTime);

    // Called by MainController when the first user frame starts.
    Q_INVOKABLE void tareScale();

    // #1161: true iff stop-at-volume ended the current/just-ended shot. Reset at the start
    // of the next extraction (EspressoPreheating→Preinfusion), not at espressoCycleStarted,
    // so it is still valid when read from onEspressoCycleStarted.
    bool wasVolumeStopped() const { return m_stopAtVolumeTriggered; }

signals:
    void phaseChanged();
    void controlContextIdChanged();
    void shotTimeChanged();
    void targetWeightChanged();
    void targetVolumeChanged();
    void hotWaterTargetWeightChanged();
    void cumulativeVolumeChanged();
    void preinfusionVolumeChanged();
    void pourVolumeChanged();
    void standbySwitchOpenChanged();
    void warmupRemainingSecChanged();
    void scaleWeightChanged();
    void activeScaleTypeChanged();
    void scaleFlowRateChanged();
    void espressoCycleStarted();  // When entering espresso preheating (clear graph here)
    // The pair of espressoCycleStarted, whether or not flow happened. shotEnded is NOT: it
    // fires only when flow stops, so a cycle aborted in preheat never emits it. Release
    // anything armed on cycle-start here, not on shotEnded.
    void espressoCycleEnded();
    // Synchronous counterparts of the deferred signals below, so consumers keep ordering
    // and operation identity when several updates arrive in one event-loop turn.
    void shotFlowStarted(int phase);
    void shotStarted();           // When extraction actually begins (flow starts)
    // Emitted before shotEnded is posted, so async consumers can latch the espresso
    // operation token before another cycle.
    void shotFlowEnded(bool espressoFlow);
    void hotWaterResultReady(quint64 cycleId, const QVariantMap& result);
    void shotEnded();
    void targetWeightReached();
    void tareCompleted();         // Emitted when scale reports ~0g after tare command
    void flowBeforeAutoTare();    // Emitted when auto-tare fires during preheat (tells WeightProcessor to reset)
    void sawBypassed();           // Emitted when SAW is skipped due to untared cup
    // Steam flow ended (timeout or manual stop). Exactly once per steam whose flow was
    // observed: m_steamFlowStopPending arms at a flowing substate (Steaming or Pouring) and
    // the first stop site consumes it; a mid-steam disconnect disarms silently. A steam
    // first seen at Puffing/Ending never arms, so no stale-clock ghost event. Synchronous
    // from updatePhase() so LiveSteamCoach sees it BEFORE the deferred phaseChanged.
    void steamFlowStopped();

private slots:
    void onDE1StateChanged();
    void onDE1SubStateChanged();
    void onScaleWeightChanged(double weight);
    void onScaleWeightSample(double weight);
    void onShotTimerTick();
    void onTimingControllerTareComplete();

private:

    // Installs the SAW pool-key provider on SettingsCalibration. Called once, from
    // setSettings(): the provider closes over m_scale, so it follows every later setScale().
    void syncServingScale();
    void syncStopWeight();

    void updatePhase();
    void updateControlContextId();
    void startShotTimer();
    void stopShotTimer();
    void stopShotAndScaleTimers(const char* reason);
    void checkStopAtWeightHotWater(double weight);
    void checkStopAtVolume();
    void checkStopAtVolumeHotWater();
    // A scale is expected to end the pour, whether or not it is connected.
    bool scaleConfigured() const;
    void checkStopAtTime();

    DE1Device* m_device = nullptr;
    QPointer<ScaleDevice> m_scale;
    Settings* m_settings = nullptr;
    ShotTimingController* m_timingController = nullptr;

    Phase m_phase = Phase::Disconnected;
    // The deferred phaseChanged reads m_phase when it runs, so two changes inside one
    // event-loop turn would both report the second. Emit only when this differs.
    Phase m_lastEmittedPhase = Phase::Disconnected;
    QString m_controlContextId;
    DE1::State m_controlContextState = DE1::State::Idle;
    DE1::SubState m_controlContextSubState = DE1::SubState::Ready;
    bool m_controlContextConnected = false;
    bool m_controlContextInitialized = false;
    DE1::SubState m_previousSubState = DE1::SubState::Ready;
    double m_shotTime = 0.0;
    double m_targetWeight = 36.0;
    double m_targetVolume = 0.0;
    QString m_profileType = "settings_2c";
    double m_cumulativeVolume = 0.0;    // ml, preinfusion + pour
    int m_lastEmittedCumulativeVolumeMl = -1;
    double m_preinfusionVolume = 0.0;   // ml
    int m_lastEmittedPreinfusionVolumeMl = -1;
    double m_pourVolume = 0.0;          // ml
    int m_lastEmittedPourVolumeMl = -1;
    bool m_standbySwitchOpen = false;
    // This Error_NoAC episode outlasted m_noAcSettleTimer: the standby switch, not a brief
    // self-report.
    bool m_noAcSettled = false;
    QTimer* m_noAcSettleTimer = nullptr;
    // Logged on every exit: the settle interval is an estimate from one reported episode,
    // and only field logs can say whether it is right.
    QElapsedTimer m_noAcEpisode;
    WarmupTimer m_warmupTimer;

    QTimer* m_shotTimer = nullptr;
    qint64 m_shotStartTime = 0;
    bool m_steamFlowStopPending = false;
    bool m_machineStopsAtWeight = false;
    bool m_appStoppedShot = false;  // the app asked for this shot to end
    bool m_stopAtWeightTriggered = false;
    bool m_stopAtVolumeTriggered = false;
    bool m_stopAtTimeTriggered = false;
    bool m_tareCompleted = false;
    bool m_waitingForTare = false;
    QTimer* m_tareTimeoutTimer = nullptr;

    double m_cachedFlowRate = 0.0;

    // Auto-tare when a cup is placed during preheat.
    qint64 m_lastAutoTareTime = 0;
    // Mirror of WeightProcessor::m_preShotZeroOffset, so scaleWeight() reports the
    // same number SAW stops on and the shot record saves. Without it the live readout,
    // MQTT and MCP would each be low by the drift while the saved yield was not.
    double m_preShotZeroOffset = 0.0;
    // Settle window: the tare waits until the last kAutoTareSettleSamples readings sit
    // inside kAutoTareSettleBandG. ONE PAIR bound by (N-1) * drift > band — never edit
    // either alone; the derivation is in onScaleWeightSample().
    static constexpr int kAutoTareSettleSamples = 4;
    static constexpr double kAutoTareSettleBandG = 1.0;
    // The last kAutoTareSettleSamples readings, for a stillness verdict.
    struct SettleWindow {
        double samples[kAutoTareSettleSamples] = {};
        int count = 0;  // total samples seen; index wraps via % kAutoTareSettleSamples
        void push(double w) { samples[count++ % kAutoTareSettleSamples] = w; }
        void reset() { count = 0; }
        // max-min across the window, or -1 while it is still filling.
        double spread() const;
        bool still() const { const double s = spread(); return s >= 0.0 && s <= kAutoTareSettleBandG; }
    };
    SettleWindow m_autoTareWindow;
    bool m_settleWaitLogged = false;
    double autoTareSpread() const { return m_autoTareWindow.spread(); }
    void resetAutoTareWindow();

    // Hot water fire-and-forget tare: SAW uses (scale_weight - baseline) so it works
    // whether or not the BLE tare executes.
    double m_hotWaterTareBaseline = 0.0;
    qint64 m_hotWaterTareTimeMs = 0;  // For burst logging first 2s after tare
    // Throttles checkStopAtWeightHotWater()'s untared-sample warning; reset per pour so
    // the pour's first such sample always gets a line.
    qint64 m_lastHotWaterTareWarnMs = 0;
    double m_hotWaterMaxEffectiveWeight = 0.0;  // Peak effective weight seen (guards baseline clearing)
    double m_hotWaterFrozenWeight = -1.0;       // Effective weight at SAW trigger (-1 = not frozen). Reset on every new flow cycle start.
    double m_hotWaterTargetAdjustG = 0.0;      // This pour's -/+ on the saved water volume. Reset on every new flow cycle start and on a vessel change.

    void beginWaterCapture();
    void captureWaterWeight(double weight);
    void finishWaterCapture(bool interrupted = false, bool allowLearning = false);
    double hotWaterNetWeight(double raw) const { return raw - m_hotWaterTareBaseline; }
    // After hot water stops: the result is taken once the scale reads still, so the last
    // drops are counted.
    bool m_waterSettling = false;
    SettleWindow m_waterSettleWindow;
    void startWaterSettle();
    quint64 m_waterCycleId = 0;
    bool m_waterCapturing = false;
    bool m_waterScaleValid = false;
    bool m_waterWeightClosed = false;
    bool m_waterTareAwaitingZero = false;
    bool m_waterSawLearningEligible = false;
    double m_waterWeightReference = 0;
    double m_waterWeightOffset = 0;
    std::optional<double> m_waterLastWeight;
    std::optional<double> m_waterTriggerWeight;
    ShotWaterResult m_waterResult;
    double m_waterVolume = 0;


    // scaleWeightChanged / scaleFlowRateChanged are capped at 10Hz to QML; the trailing-edge
    // timers ensure the last update is never dropped.
    QElapsedTimer m_weightEmitTimer;
    QTimer* m_weightTrailingTimer = nullptr;
    QElapsedTimer m_flowRateEmitTimer;
    QTimer* m_flowRateTrailingTimer = nullptr;

#ifdef DECENZA_TESTING
    friend class tst_BelkaPortal;
    friend class tst_SAV;
    friend class tst_MachineState;
    friend class tst_SensorCalibration;
    friend class tst_ProfileManager;
    friend class tst_MachineStatusSnapshot;
    friend class tst_MqttClient;
    friend class tst_LiveSteamCoach;
#endif
};

