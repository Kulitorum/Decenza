#pragma once

#include <QObject>
#include <QString>

#include "../machine/machinestate.h"

#include <QtQmlIntegration/qqmlintegration.h>
class Settings;
class TranslationManager;

// During-steam live coaching cues: a local, real-time layer (not the network AI
// advisor) that runs cheap checks on live steam telemetry and emits at most one
// short cue at a time, favouring silence.
//
// Cues follow elapsed steam time against the target duration
// (Settings.brew.steamTimeout): stretch at the start, roll in the middle,
// "almost" near the end. The "done" cue fires from
// MachineState::steamFlowStopped(), not a predicted time, so drift within
// COMPLETION_WINDOW_SEC cannot miss it. An early manual stop stays silent.
//
// Gating: two independent settings, both off by default.
//   - Settings.app.steamCoachVisualEnabled: the on-screen banner.
//   - Settings.app.steamCoachAudioEnabled: speakRequested(), wired in main.cpp to
//     AccessibilityManager::announceCoaching, so audio works with the banner off
//     and is independent of the accessibility master switch.
//
// Coaching needs a steam duration derived from the ACTUAL milk weight
// (durationMilkDerived, synchronized by MainController from PreparationState). A
// fixed preset says nothing about the milk in the pitcher: 200 mL against a 60 s
// preset is ruined long before "Almost there". Without it the coach shows and
// speaks one "milk weight not captured" pill, so an audio-only user is not left
// with unexplained silence, and otherwise behaves as if the feature were off.
//
// A steam the machine ends at a milk temperature has no known length, so it gets the
// stretch cue alone, whether or not the milk was weighed.
//
// Each milestone latches once per steam (at most four cues); that is the only
// rate control.
//
// Cues are individual QString/bool Q_PROPERTYs, never a struct return, so
// LiveCoachingBanner can bind directly. The banner does not speak.
class LiveSteamCoach : public QObject {
    Q_OBJECT

    QML_ELEMENT
    QML_UNCREATABLE("LiveSteamCoach is created in C++ and reached via MainController")

    // cueSeverity is one of the banner's "positive" | "info" | "caution".
    Q_PROPERTY(QString cueText READ cueText NOTIFY cueChanged)
    Q_PROPERTY(QString cueSeverity READ cueSeverity NOTIFY cueChanged)
    Q_PROPERTY(bool cueActive READ cueActive NOTIFY cueChanged)
    // Written by MainController from the host-owned PreparationState, so no page
    // instance owns this coach input.
    Q_PROPERTY(bool durationMilkDerived READ durationMilkDerived WRITE setDurationMilkDerived NOTIFY durationMilkDerivedChanged)

public:
    explicit LiveSteamCoach(MachineState* machineState, Settings* settings,
                            QObject* parent = nullptr);

    // Optional; without it cues stay in English.
    void setTranslationManager(TranslationManager* translationManager) {
        m_translationManager = translationManager;
    }

    QString cueText() const { return m_cueText; }
    QString cueSeverity() const { return m_cueSeverity; }
    bool cueActive() const { return m_cueActive; }
    bool durationMilkDerived() const { return m_durationMilkDerived; }
    void setDurationMilkDerived(bool derived) {
        if (m_durationMilkDerived == derived)
            return;
        m_durationMilkDerived = derived;
        emit durationMilkDerivedChanged();
    }

    // --- Milestone thresholds (fractions of the target steam duration) ---
    // Switch the barista from stretching (folding in air) to rolling (texturing).
    static constexpr double ROLL_FRACTION = 0.35;
    // "Almost there" heads-up: this far through, OR this many seconds from the end
    // (whichever comes first, so short steams still get a warning).
    static constexpr double ALMOST_FRACTION = 0.80;
    static constexpr double ALMOST_REMAINING_SEC = 3.0;
    // Below this target duration, skip the mid "roll" cue — too short to switch.
    static constexpr double MIN_DURATION_FOR_ROLL_SEC = 8.0;
    // Flow stopping with more than this left is a deliberate early stop (silent);
    // within it, natural completion, which absorbs the firmware stopping slightly
    // "early" by our clock. Same window as "almost", so both cues agree on what
    // counts as "the end".
    static constexpr double COMPLETION_WINDOW_SEC = ALMOST_REMAINING_SEC;

signals:
    void cueChanged();
    void durationMilkDerivedChanged();
    // Only while steamCoachAudioEnabled is on. `interrupt` = assertive (only the
    // completion cue).
    void speakRequested(const QString& text, bool interrupt);

private slots:
    void onPhaseChanged();
    void onShotTimeChanged();
    void onSteamFlowStopped();
    void refreshEnabledFlags();

private:
    bool coachingActive() const { return m_visualEnabled || m_audioEnabled; }
    // 0 when nothing says how long this steam will be.
    int targetSeconds() const;
    // Picks at most one cue, in priority order.
    void evaluate();
    // Deduped by `id` against the active cue. `speak` is honored only when the
    // audio setting is on.
    void emitCue(const QString& id, const QString& text,
                 const QString& severity, bool speak, bool interrupt = false);
    void resetState();
    void clearCue();

    MachineState* m_machineState = nullptr;
    Settings* m_settings = nullptr;
    TranslationManager* m_translationManager = nullptr;

    QString tr_(const char* key, const char* fallback) const;

    QString m_cueText;
    QString m_cueSeverity;
    bool m_cueActive = false;

    QString m_activeCueId;

    // Refreshed by the SettingsApp NOTIFY signals: no per-tick QSettings reads.
    bool m_visualEnabled = false;
    bool m_audioEnabled = false;

    // Deliberately NOT reset in resetState(); MainController keeps it
    // synchronized with host preparation state across page lifetimes.
    bool m_durationMilkDerived = false;

    bool m_steaming = false;

    bool m_firedStretch = false;
    bool m_firedRoll = false;
    bool m_firedAlmost = false;
    bool m_firedCompletion = false;
    // The phase may still linger in Steaming (Puffing/Ending) after the flow
    // stops; never coach a stopped flow.
    bool m_flowStopped = false;

    // The elapsed clock ticked during THIS operation. Until then shotTime()
    // may still hold the previous operation's final value (missed BLE substate
    // → shot timer never restarted), so duration-paced cues and the completion
    // classifier refuse to trust it.
    bool m_sawShotTick = false;

    // Once-per-steam latch for the not-milk-derived reaction: the
    // "No coaching — milk weight not captured" pill (shown + announced once)
    // when the session was never derived, or the silent cue-clear when the
    // gate flips false mid-steam (deliberate preset switch — no pill).
    bool m_firedNoCoaching = false;

    // Once-per-steam breadcrumb for the untimed-steam degradation path.
    bool m_loggedUntimed = false;
};
