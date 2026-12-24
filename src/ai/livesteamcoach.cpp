#include "core/diagnosticlogging.h"
#include "livesteamcoach.h"

#include <QDebug>

#include "../core/settings.h"
#include "../core/settings_app.h"
#include "../core/settings_brew.h"
#include "../core/translationmanager.h"
#include "../machine/machinestate.h"

QString LiveSteamCoach::tr_(const char* key, const char* fallback) const {
    return translateOrFallback(m_translationManager, key, fallback);
}

LiveSteamCoach::LiveSteamCoach(MachineState* machineState, Settings* settings,
                               QObject* parent)
    : QObject(parent)
    , m_machineState(machineState)
    , m_settings(settings)
{
    if (m_machineState) {
        connect(m_machineState, &MachineState::phaseChanged,
                this, &LiveSteamCoach::onPhaseChanged);
        connect(m_machineState, &MachineState::shotTimeChanged,
                this, &LiveSteamCoach::onShotTimeChanged);
        connect(m_machineState, &MachineState::steamFlowStopped,
                this, &LiveSteamCoach::onSteamFlowStopped);
    } else {
        DIAG_DEBUG(STEAM, "LiveSteamCoach") << "no MachineState — coach inert";
    }

    if (m_settings && m_settings->app()) {
        connect(m_settings->app(), &SettingsApp::steamCoachVisualEnabledChanged,
                this, &LiveSteamCoach::refreshEnabledFlags);
        connect(m_settings->app(), &SettingsApp::steamCoachAudioEnabledChanged,
                this, &LiveSteamCoach::refreshEnabledFlags);
        refreshEnabledFlags();
    } else {
        DIAG_DEBUG(STEAM, "LiveSteamCoach") << "no Settings — coach disabled";
    }
}

int LiveSteamCoach::targetSeconds() const {
    if (m_machineState->steamEndsAtMilkTemperature() || !m_settings || !m_settings->brew())
        return 0;
    return m_settings->brew()->steamTimeout();
}

void LiveSteamCoach::refreshEnabledFlags() {
    if (!m_settings || !m_settings->app())
        return;
    m_visualEnabled = m_settings->app()->steamCoachVisualEnabled();
    m_audioEnabled = m_settings->app()->steamCoachAudioEnabled();
}

void LiveSteamCoach::onPhaseChanged() {
    if (!m_machineState)
        return;
    const bool nowSteaming = m_machineState->phase() == MachineState::Phase::Steaming;

    if (nowSteaming && !m_steaming) {
        // Deliberately NO evaluate() here: PreparationController applies any
        // weight-scaled duration and publishes durationMilkDerived from the host
        // phase transition. The first shot-time tick (~100ms) drives the opening
        // cue after that state has settled.
        resetState();
        m_steaming = true;
    } else if (!nowSteaming && m_steaming) {
        m_steaming = false;
        resetState();
    }
}

void LiveSteamCoach::onShotTimeChanged() {
    // During steaming, shotTime is the elapsed steam time.
    if (!m_steaming)
        return;
    m_sawShotTick = true;
    if (!coachingActive())
        return;
    evaluate();
}

void LiveSteamCoach::onSteamFlowStopped() {
    // Auto-stop at the target or a manual stop. Driving "done" from this event
    // means it cannot be missed when the local 100ms clock lags the firmware's
    // own countdown (the shot timer freezes the instant flow stops).
    if (!m_steaming || !m_machineState)
        return;
    // Latch even when no cue results: the flow has stopped and evaluate() keys
    // off this.
    const bool alreadyStopped = m_flowStopped;
    m_flowStopped = true;
    if (alreadyStopped || m_firedCompletion || !coachingActive())
        return;

    // Untimed/manual steam: there is no target to complete against, and the user
    // stopped it themselves — no announcement.
    const int timeout = targetSeconds();
    if (timeout <= 0)
        return;

    // A "done" for a fixed preset timer would bless a duration that may have
    // ruined the milk long before it fired.
    if (!m_durationMilkDerived)
        return;

    // Outside the window is a deliberate early abort. The m_sawShotTick guard is
    // belt-and-suspenders against a stale clock (the emitter already only fires
    // for observed flow).
    const double remaining = static_cast<double>(timeout) - m_machineState->shotTime();
    if (remaining > COMPLETION_WINDOW_SEC || !m_sawShotTick)
        return;

    m_firedCompletion = true;
    // Notification wording: the machine has already stopped. Spoken assertively
    // so it lands while eyes are on the pitcher. Known tradeoff: on a direct
    // Steaming->Idle change (Puffing/Ending notifications dropped), the queued
    // phaseChanged right after this clears the cue before QML paints, so the
    // pill is lost on that rare path; the spoken cue is synchronous and always
    // survives. On the normal auto-stop path the phase stays Steaming through
    // the purge and the pill shows until it exits (no auto-dismiss).
    emitCue(QStringLiteral("steam-done"),
            tr_("steamCoach.cue.done", "Steam done"),
            QStringLiteral("positive"), /*speak=*/true, /*interrupt=*/true);
}

void LiveSteamCoach::evaluate() {
    if (!m_steaming || !m_machineState || !m_settings)
        return;
    // No roll/almost on a late or frozen-clock tick after steamFlowStopped, even
    // while the phase lingers in Steaming (Puffing/Ending).
    if (m_flowStopped)
        return;

    if (!m_durationMilkDerived && !m_machineState->steamEndsAtMilkTemperature()) {
        if (!m_firedNoCoaching) {
            m_firedNoCoaching = true;
            if (!m_firedStretch) {
                // Never derived this session: one pill explains the silence
                // (rest the pitcher on the scale next time).
                DIAG_DEBUG(STEAM, "LiveSteamCoach") << "duration not milk-derived — no coaching (pill shown)";
                emitCue(QStringLiteral("no-coaching"),
                        tr_("steamCoach.cue.noCoaching",
                            "No coaching — milk weight not captured"),
                        QStringLiteral("info"), /*speak=*/true);
            } else {
                // The gate flipped false MID-steam, e.g. the user tapped a
                // different pitcher preset during the pour, re-basing the
                // duration on the preset. The "not captured" pill would be
                // false (milk WAS captured) and the change deliberate, so go
                // quiet instead.
                DIAG_DEBUG(STEAM, "LiveSteamCoach") << "duration stopped being milk-derived mid-steam — coaching off (no pill)";
                clearCue();
            }
        }
        return;
    }

    const double elapsed = m_machineState->shotTime();

    // Not gated on the target duration, so it fires even for an untimed steam.
    if (!m_firedStretch) {
        m_firedStretch = true;
        emitCue(QStringLiteral("steam-stretch"),
                tr_("steamCoach.cue.stretch",
                    "Steaming — keep the tip near the surface to stretch"),
                QStringLiteral("info"), /*speak=*/true);
        return;
    }

    const int timeout = targetSeconds();
    if (timeout <= 0) {
        if (!m_loggedUntimed) {
            m_loggedUntimed = true;
            DIAG_DEBUG(STEAM, "LiveSteamCoach") << "no target duration — stretch cue only";
        }
        return;
    }
    // See m_sawShotTick. The stretch cue above is not time-paced.
    if (!m_sawShotTick)
        return;
    const double remaining = static_cast<double>(timeout) - elapsed;

    // Almost. The "done" cue itself is event-driven (onSteamFlowStopped).
    if (!m_firedAlmost
        && (remaining <= ALMOST_REMAINING_SEC
            || elapsed >= ALMOST_FRACTION * timeout)) {
        m_firedAlmost = true;
        emitCue(QStringLiteral("steam-almost"),
                tr_("steamCoach.cue.almost", "Almost there — get ready"),
                QStringLiteral("info"), /*speak=*/true);
        return;
    }

    if (!m_firedRoll && timeout >= MIN_DURATION_FOR_ROLL_SEC
        && elapsed >= ROLL_FRACTION * timeout) {
        m_firedRoll = true;
        emitCue(QStringLiteral("steam-roll"),
                tr_("steamCoach.cue.roll", "Submerge the tip — roll and texture"),
                QStringLiteral("info"), /*speak=*/true);
        return;
    }
}

void LiveSteamCoach::emitCue(const QString& id, const QString& text,
                             const QString& severity, bool speak, bool interrupt) {
    // Belt and suspenders: every caller is also one-shot latched.
    if (m_cueActive && id == m_activeCueId)
        return;

    m_activeCueId = id;
    m_cueText = text;
    m_cueSeverity = severity;
    m_cueActive = true;
    emit cueChanged();

    if (speak && m_audioEnabled)
        emit speakRequested(text, interrupt);
}

void LiveSteamCoach::clearCue() {
    if (!m_cueActive && m_cueText.isEmpty())
        return;
    m_cueActive = false;
    m_cueText.clear();
    m_cueSeverity.clear();
    m_activeCueId.clear();
    emit cueChanged();
}

void LiveSteamCoach::resetState() {
    m_firedStretch = false;
    m_firedRoll = false;
    m_firedAlmost = false;
    m_firedCompletion = false;
    m_flowStopped = false;
    m_sawShotTick = false;
    m_firedNoCoaching = false;
    m_loggedUntimed = false;
    clearCue();
}
