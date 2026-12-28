#include <QSet>
#include <QCryptographicHash>
#include "core/diagnosticlogging.h"
#include <optional>
#include "core/settings_app.h"
#include "profilemanager.h"
#include "shotsettings.h"
#include "steamheaterpolicy.h"
#include "../core/drinktypes.h"
#include "../core/profilecataloglogic.h"
#include "../core/settings.h"
#include "../core/settings_brew.h"
#include "../core/settings_dye.h"
#include "../core/settings_calibration.h"
#include "../core/profilestorage.h"
#include "../history/coffeebagstorage.h"
#include "../core/yieldspec.h"
#include "../ble/de1device.h"
#include "../ble/protocol/de1characteristics.h"
#include "../machine/machinestate.h"
#include "../profile/profilegenerator.h"
#include "../profile/profileanalyzer.h"
#include "../profile/profileeditmodel.h"
#include "../profile/profilesavehelper.h"
#include "../profile/temperaturedisplay.h"
#include "../ai/shotsummarizer.h"
#include "../ai/profileshapeindex.h"
#include "../core/crashhandler.h"
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>
#include <QCoreApplication>
#include <QDebug>
#include <QTimer>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

// Auto-retry for failed profile uploads: backoff 1s, 2s, 4s, 8s between the 4
// retries, then the 5th failed attempt surfaces the communication failure. The
// 8s cap means ~15s of transient BLE trouble before the dialog; past that, the
// DE1 very likely needs to be power-cycled.
static constexpr int kUploadRetryBaseMs = 1000;
static constexpr int kUploadRetryMaxMs = 8000;
static constexpr int kMaxUploadRetryAttempts = 5;

// How a failed upload must be followed up, from the reason in
// DE1Device::profileUploaded(false, reason). startsWith() because a reason can
// carry details after a stable prefix ("frame sequence mismatch (expected
// [0x00, 0x01], got [0x00, 0x00])"). tst_profileupload.cpp's
// `.at(1).toString()` assertions lock the prefixes, so renaming a reason in
// finishProfileUpload() fails loudly instead of flipping classification here.
enum class UploadFailureFollowUp {
    Retry,    // Transient — arm the backoff timer.
    ReArm,    // What the DE1 now holds is unknown — re-upload at the next safe moment.
    Defer,    // Another path already owns the re-upload.
};

static UploadFailureFollowUp classifyUploadFailure(const QString& reason) {
    // Superseded: a newer upload is already in flight — let it own the outcome.
    if (reason.startsWith(QStringLiteral("superseded")))
        return UploadFailureFollowUp::Defer;
    // Queue cleared: flow started mid-upload. A timer retry would fight the
    // shot, and Defer is wrong too: nothing else re-uploads. Frames are indexed
    // slot writes with no commit step (ProfileWire::frames) under a header that
    // already declared the new frame COUNT (ProfileWire::header), so the machine
    // may now run a MIX of new and previous frames, which the group-head button
    // extracts without the app. ReArm re-uploads via phaseChanged once the
    // machine is Idle/Ready again, never during the flow.
    if (reason.startsWith(QStringLiteral("command queue cleared")))
        return UploadFailureFollowUp::ReArm;
    // BLE disconnect: the reconnect path (initialSettingsComplete ->
    // applyAllSettings -> uploadCurrentProfile) already re-uploads when the
    // link comes back. Retrying on a timer would race with that.
    if (reason.startsWith(QStringLiteral("BLE disconnect")))
        return UploadFailureFollowUp::Defer;
    // Firmware flash in progress: the reconnect path re-uploads once the flash
    // completes and the DE1 reconnects.
    if (reason.startsWith(QStringLiteral("firmware flash")))
        return UploadFailureFollowUp::Defer;
    return UploadFailureFollowUp::Retry;
}


ProfileManager::ProfileManager(Settings* settings, DE1Device* device,
                               MachineState* machineState,
                               ProfileStorage* profileStorage,
                               SteamHeaterPolicy* steamHeaterPolicy,
                               QObject* parent)
    : QObject(parent)
    , m_settings(settings)
    , m_device(device)
    , m_machineState(machineState)
    , m_steamHeaterPolicy(steamHeaterPolicy)
    , m_profileStorage(profileStorage)
{
    if (m_machineState) {
        connect(m_machineState, &MachineState::phaseChanged, this, [this]() {
            if (m_profileRestorePending) {
                if (m_machineState->phase() == MachineState::Phase::Disconnected)
                    m_profileRestorePending = false; // Reconnect uploads the selected profile.
                else
                    restoreCurrentProfile();
            }
            if (!m_profileUploadPending) return;
            auto phase = m_machineState->phase();
            if (phase == MachineState::Phase::Disconnected) {
                DIAG_DEBUG(PROFILES, "ProfileManager") << "Clearing pending profile upload: device disconnected";
                m_profileUploadPending = false;
                return;
            }
            // Not Sleep: uploadCurrentProfile() defers there, so listing it would only
            // bounce the pending upload straight back into deferral.
            if (phase == MachineState::Phase::Idle || phase == MachineState::Phase::Ready ||
                phase == MachineState::Phase::Heating) {
                DIAG_DEBUG(PROFILES, "ProfileManager") << "Retrying pending profile upload now that the app phase is" << m_machineState->phaseString();
                uploadCurrentProfile();
            }
        });
    }

    m_profileUploadRetryTimer.setSingleShot(true);
    connect(&m_profileUploadRetryTimer, &QTimer::timeout, this, [this]() {
        DIAG_DEBUG(PROFILES, "ProfileManager") << "retrying failed profile upload (attempt"
                 << m_profileUploadRetryAttempts << "of" << kMaxUploadRetryAttempts
                 << "— last failure:" << m_lastUploadFailureReason << ")";
        // The firing timer is inactive, so this clears the retry indicator
        // until a retryable failure re-arms it.
        updateProfileUploadRetrying();
        uploadCurrentProfile();
    });

    if (m_device) {
        connect(m_device, &DE1Device::profileUploaded, this,
                [this](bool success, const QString& reason) {
            m_uploadInFlight = false;
            bool hadPending = m_uploadPendingAfterInFlight;
            m_uploadPendingAfterInFlight = false;

            // Only success resets the counter; a non-retryable reason leaves it alone.
            if (success) {
                // A communication-failure dialog still up stays: the user
                // must acknowledge it.
                m_profileUploadRetryTimer.stop();
                m_profileUploadRetryAttempts = 0;
                m_lastUploadFailureReason.clear();
                updateProfileUploadRetrying();
                if (hadPending) {
                    uploadCurrentProfile();
                }
                return;
            }
            const UploadFailureFollowUp followUp = classifyUploadFailure(reason);
            if (followUp != UploadFailureFollowUp::Retry) {
                // A timer would race a shot, a newer upload, or a reconnect. A
                // deferred profile change rides the path that owns the re-upload.
                if (hadPending || followUp == UploadFailureFollowUp::ReArm) {
                    m_profileUploadPending = true;
                }
                if (followUp == UploadFailureFollowUp::ReArm) {
                    // Pairs DE1Device's "Profile upload FAILED" WARN; INFO so
                    // the connections views (minLevel INFO) show the recovery.
                    DIAG_INFO(PROFILES, "ProfileManager")
                        << "profile upload was cleared by the machine; "
                           "re-queued and will upload when it returns to idle";
                }
                return;
            }
            m_lastUploadFailureReason = reason;
            m_profileUploadRetryAttempts++;
            if (m_profileUploadRetryAttempts >= kMaxUploadRetryAttempts) {
                DIAG_WARN(PROFILES, "ProfileManager").noquote() << QStringLiteral(
                    "profile upload failed %1 consecutive times — "
                    "giving up and asking the user to power-cycle the DE1. "
                    "Last reason: %2")
                    .arg(m_profileUploadRetryAttempts)
                    .arg(m_lastUploadFailureReason);
                m_profileUploadRetryTimer.stop();
                if (hadPending) {
                    // Preserve intent so reconnect path re-uploads the latest profile.
                    m_profileUploadPending = true;
                }
                if (!m_de1CommunicationFailure) {
                    m_de1CommunicationFailure = true;
                    emit de1CommunicationFailureChanged();
                }
                updateProfileUploadRetrying();
                return;
            }
            const int shift = qMin(m_profileUploadRetryAttempts - 1, 20);
            const int delayMs = qMin(kUploadRetryBaseMs * (1 << shift), kUploadRetryMaxMs);
            DIAG_DEBUG(PROFILES, "ProfileManager").noquote() << QStringLiteral(
                "profile upload failed (%1); retrying in %2 ms "
                "(attempt %3 of %4)")
                .arg(reason)
                .arg(delayMs)
                .arg(m_profileUploadRetryAttempts)
                .arg(kMaxUploadRetryAttempts);
            m_profileUploadRetryTimer.start(delayMs);
            updateProfileUploadRetrying();
            // The retry re-reads m_currentProfile at fire time, so it uploads
            // the latest selection; hadPending needs no further handling.

            // A shot started from the group head before the new profile landed
            // is extracting a stale or half-uploaded profile: stop it, as when
            // the saved scale is not connected.
            if (m_machineState && m_device) {
                if (MachineState::isEspressoPhase(m_machineState->phase())) {
                    DIAG_WARN(PROFILES, "ProfileManager") << "aborting in-progress shot "
                                  "because profile upload is retrying (DE1 may "
                                  "be running stale frames). Phase was:"
                               << m_machineState->phaseString();
                    m_device->requestState(DE1::State::Idle);
                    emit shotAbortedProfileUploadRetrying();
                }
            }
        });

        // The reconnect path (initialSettingsComplete -> applyAllSettings ->
        // uploadCurrentProfile) re-uploads once the link is back, and that
        // fresh upload should start from attempt 1.
        connect(m_device, &DE1Device::connectedChanged, this, [this]() {
            if (m_device && !m_device->isConnected()) {
                // profileUploaded(false, "BLE disconnect") may fire after this
                // signal (ordering is not guaranteed).
                if (m_uploadPendingAfterInFlight) {
                    // Preserve the intent so the reconnect path re-uploads the latest profile.
                    m_profileUploadPending = true;
                }
                m_uploadInFlight = false;
                m_uploadPendingAfterInFlight = false;
                if (m_profileUploadRetryTimer.isActive()
                    || m_profileUploadRetryAttempts > 0) {
                    DIAG_DEBUG(PROFILES, "ProfileManager") << "resetting upload-retry state "
                                "because DE1 disconnected";
                    m_profileUploadRetryTimer.stop();
                    m_profileUploadRetryAttempts = 0;
                    m_lastUploadFailureReason.clear();
                    updateProfileUploadRetrying();
                }
            }
        });
    }

    // Refresh profiles when storage permission changes (Android)
    if (m_profileStorage) {
        connect(m_profileStorage, &ProfileStorage::configuredChanged, this, [this]() {
            if (m_profileStorage->isConfigured()) {
                DIAG_DEBUG(PROFILES, "ProfileManager") << "Storage configured, refreshing profiles";
                refreshProfiles();
            }
        });
    }

    ensureProfileFolders();

    refreshProfiles();

    // A modified profile from the previous session.
    QString tempPath = profilesPath() + "/_current.json";
    if (QFile::exists(tempPath)) {
        DIAG_DEBUG(PROFILES, "ProfileManager") << "Loading modified profile from temp file:" << tempPath;
        // Restored straight from disk without going through loadProfile(), and uploaded
        // below — the path upstream added its second call site for (de1plus/gui.tcl:2078).
        setCurrentProfile(Profile::loadFromFile(tempPath),
                          QStringLiteral("startup restore of _current.json"));
        m_profileModified = true;
        if (m_settings) {
            m_baseProfileName = m_settings->app()->currentProfile();
            // So the UI shows the correct pill.
            int favoriteIndex = m_settings->app()->findFavoriteIndexByFilename(m_baseProfileName);
            m_settings->app()->setSelectedFavoriteProfile(favoriteIndex);
        }
        // Persisted brew overrides survive the restart; same-as-default noise is dropped.
        resetBrewOverridesForLoadedProfile(QString());
        syncMachineStateToCurrentProfile();
        if (m_currentProfile.mode() == Profile::Mode::FrameBased) {
            uploadCurrentProfile();
        }
    } else if (m_settings) {
        loadProfile(m_settings->app()->currentProfile());
    } else {
        loadDefaultProfile();
    }
    m_profileJsonCache.clear();
    m_startupLoadDone = true;

    if (m_settings) {
        connect(m_settings->brew(), &SettingsBrew::brewOverridesChanged, this, [this]() {
            syncMachineStateToCurrentProfile();
            emit targetWeightChanged();
        });
        connect(m_settings->dye(), &SettingsDye::dyeBeanWeightChanged, this, [this]() {
            // Under a ratio anchor a dose write re-derives the gram target
            // (add-yield-ratio-anchor). Inert mid-shot, and under an absolute
            // or no anchor, which ignore the dose.
            syncMachineStateToCurrentProfile();
            emit targetWeightChanged();
        });

        // profile-favorites-order: a mode switch re-sorts immediately.
        m_settings->app()->persistFavoriteProfileOrderIfAbsent();
        connect(m_settings->app(), &SettingsApp::favoriteProfileOrderChanged, this, &ProfileManager::resortFavorites);
    }
}

// === Profile state ===

QString ProfileManager::currentProfileName() const {
    if (m_profileModified) {
        // Read-only profiles get "(modified)" suffix so Visualizer uploads
        // don't confuse people seeing an altered version of a stock profile.
        if (isCurrentProfileReadOnly())
            return m_currentProfile.title() + " (modified)";
        return "*" + m_currentProfile.title();
    }
    return m_currentProfile.title();
}

bool ProfileManager::isDFlowTitle(const QString& title) {
    // Matches de1app. Imports may carry the leading * modified marker.
    QString t = title.startsWith(QLatin1Char('*')) ? title.mid(1) : title;
    return t.startsWith(QStringLiteral("D-Flow"), Qt::CaseInsensitive);
}

bool ProfileManager::isAFlowTitle(const QString& title) {
    // Matches de1app. Imports may carry the leading * modified marker.
    QString t = title.startsWith(QLatin1Char('*')) ? title.mid(1) : title;
    return t.startsWith(QStringLiteral("A-Flow"), Qt::CaseInsensitive);
}

QString ProfileManager::currentEditorType() const {
    // Title overrides stored editorType for D-Flow/A-Flow (safety net for imports)
    if (isDFlowTitle(m_currentProfile.title())) return QStringLiteral("dflow");
    if (isAFlowTitle(m_currentProfile.title())) return QStringLiteral("aflow");

    return m_currentProfile.editorType();
}


// === Target weight / brew-by-ratio ===

double ProfileManager::targetWeight() const {
    // MID-SHOT THE RESOLVED TARGET IS FROZEN (add-yield-ratio-anchor
    // Decision 9). Every input to the resolution stays live during a shot (a
    // bean switch's reset, a recipe activation, an MCP/web anchor
    // write, a profile load), and each re-resolve reaches MachineState and,
    // through main.cpp's forwarder, the WeightProcessor with no phase gate: a
    // bean switch during a pour dropped a 45 g target to 36 g and cut the shot
    // short. A direct MachineState::setTargetWeight() bypasses the latch, which is
    // how the deliberate mid-shot +10 g bump works, and pushing this value mid-shot
    // would undo that bump: push with syncMachineStateToCurrentProfile().
    return m_shotLatched ? m_latchedTargetG : configuredTargetWeight();
}

double ProfileManager::configuredTargetWeight() const {
    if (!brewOverridesApply())
        return m_currentProfile.targetWeight();

    // The ladder's single evaluation point: resolve the session anchor
    // {value, mode} to grams. A ratio multiplies the effective dose; a ratio
    // with no dose — and mode "none" — fall back to the profile's own
    // target_weight. Nothing downstream (MachineState, WeightProcessor,
    // MQTT, shots.yield_override) ever sees a ratio.
    if (m_settings) {
        SettingsBrew* brew = m_settings->brew();
        return YieldSpec::resolveGrams(brew->brewYieldMode(), brew->brewYieldOverride(),
                                       m_settings->dye()->dyeBeanWeight(), m_currentProfile.targetWeight());
    }
    return m_currentProfile.targetWeight();
}

bool ProfileManager::brewByRatioActive() const {
    // The stored mode is the only definition of "ratio-anchored": inferring it
    // from grams drops a ratio whose derived target equals the profile's.
    return m_settings
        && m_settings->brew()->brewYieldMode() == YieldSpec::modeRatio();
}

double ProfileManager::brewByRatioDose() const {
    if (m_shotLatched)
        return m_latchedDoseG;
    return m_settings ? m_settings->dye()->dyeBeanWeight() : 0.0;
}

double ProfileManager::brewByRatio() const {
    // Ratio mode: the stored anchor, verbatim — never re-derived through the
    // dose (deriving would drift the displayed ratio the moment the resolved
    // grams round). Absolute mode: the derived display ratio. None: 0.
    if (!m_settings) return 0.0;
    SettingsBrew* brew = m_settings->brew();
    if (brew->brewYieldMode() == YieldSpec::modeRatio())
        return brew->brewYieldOverride();
    if (brew->brewYieldMode() == YieldSpec::modeAbsolute()) {
        const double dose = brewByRatioDose();
        return dose > 0 ? brew->brewYieldOverride() / dose : 0.0;
    }
    return 0.0;
}

void ProfileManager::latchForShot() {
    // Snapshot the dose (keeps the ratio display stable), the resolved target
    // (the load-bearing one, see targetWeight()) and the anchor the shot record
    // stores as intent (see hasShotSnapshot()). Clear the flag and resolve
    // BEFORE re-arming: resolving through a still-armed latch would
    // self-assign, so a never-released latch would re-latch its stale target
    // on every shot.
    m_shotLatched = false;
    m_latchedDoseG = m_settings ? m_settings->dye()->dyeBeanWeight() : 0.0;
    m_latchedTargetG = targetWeight();
    // Unconditional, so the previous shot's value can never survive into this latch.
    m_latchedFlowCalibration = 0.0;
    if (m_settings) {
        m_latchedYieldMode = m_settings->brew()->brewYieldMode();
        m_latchedYieldAnchorValue = m_settings->brew()->brewYieldOverride();
        // See takeFlowCalibrationLatch(): auto flow calibration rewrites the
        // per-profile value at shot END, before the save.
        m_latchedFlowCalibration =
            m_settings->calibration()->effectiveFlowCalibration(m_baseProfileName);
    }
    m_shotProfile = m_currentProfile;
    m_shotBaseProfileName = m_baseProfileName;
    m_latchedTemperatureC = getGroupTemperature();
    m_shotSnapshotValid = true;
    // main.cpp configures the WeightProcessor from machineState.targetWeight()
    // while the shot record reads latchedTargetG(); pushing here makes them
    // agree by construction rather than by the ladder's pushes.
    syncMachineStateToCurrentProfile();
    m_shotLatched = true;
    const QString anchor = m_latchedYieldMode == YieldSpec::modeRatio()
        ? QStringLiteral("ratio 1:%1").arg(m_latchedYieldAnchorValue, 0, 'f', 2)
        : m_latchedYieldMode == YieldSpec::modeAbsolute()
            ? QStringLiteral("absolute %1 g").arg(m_latchedYieldAnchorValue, 0, 'f', 1)
            : m_latchedYieldMode;  // verbatim: an unexpected mode is what this line exists to show
    DIAG_DEBUG(PROFILES, "ProfileManager").noquote()
        << QString("Shot target latched until shot end: stop at %1 g, dose %2 g, yield anchor %3")
               .arg(m_latchedTargetG, 0, 'f', 1).arg(m_latchedDoseG, 0, 'f', 1).arg(anchor);
}

void ProfileManager::releaseShotLatch() {
    if (!m_shotLatched)
        return;
    m_shotLatched = false;
    // Re-resolve against the live state so the NEXT shot picks up anything
    // written while the latch held (a dose capture, a bean switch, an anchor
    // edit) — all of which were deliberately inert on the running shot.
    const double resolved = targetWeight();
    // This write reaches the WeightProcessor through main.cpp's ungated
    // forwarder, so an EARLY release (a BLE glitch bouncing the phase mid-pour)
    // would move the live SAW target. Logging only on change makes that
    // visible at no cost on a normal shot end.
    if (!qFuzzyCompare(resolved, m_latchedTargetG))
        DIAG_DEBUG(PROFILES, "ProfileManager").noquote() << QString("latch released, re-resolved %1g -> %2g")
            .arg(m_latchedTargetG, 0, 'f', 1).arg(resolved, 0, 'f', 1);
    syncMachineStateToCurrentProfile();
    emit targetWeightChanged();
}

BrewSettingsSnapshot ProfileManager::brewSettingsSnapshot() const {
    BrewSettingsSnapshot snapshot;
    snapshot.profileTitle = m_currentProfile.title();
    snapshot.baseProfileName = m_baseProfileName;
    snapshot.profileLoadGeneration = m_brewLoadGeneration;
    snapshot.profileTargetWeightG = m_currentProfile.targetWeight();
    snapshot.profileTemperatureC = m_currentProfile.espressoTemperature();

    const QByteArray profileJson = QJsonDocument(m_currentProfile.toJsonObject())
                                       .toJson(QJsonDocument::Compact);
    snapshot.profileContentSha256 = QString::fromLatin1(
        QCryptographicHash::hash(profileJson, QCryptographicHash::Sha256).toHex());

    if (m_settings) {
        const auto* dye = m_settings->dye();
        const auto* brew = m_settings->brew();
        snapshot.activeBagId = dye->activeBagId();
        snapshot.beanReplacements = dye->beanReplacements();
        snapshot.activeRecipeId = dye->activeRecipeId();
        snapshot.activeEquipmentId = dye->activeEquipmentId();
        snapshot.activeBagYieldMode = dye->activeBagYieldMode();
        snapshot.activeBagYieldValue = dye->activeBagYieldValue();
        snapshot.activeRecipeDoseG = dye->activeRecipeDose();
        snapshot.doseLadderResolved = dye->doseLadderResolved();
        snapshot.doseG = dye->dyeBeanWeight();
        snapshot.grindSetting = dye->dyeGrinderSetting();
        snapshot.grindRpm = dye->dyeGrinderRpm();
        snapshot.yieldMode = brew->brewYieldMode();
        snapshot.yieldValue = brew->brewYieldOverride();
        snapshot.lastUsedRatio = brew->lastUsedRatio();
        snapshot.hasTemperatureOverride = brew->hasTemperatureOverride();
        snapshot.temperatureC = brew->temperatureOverride();
    }

    QJsonObject revisionInput;
    revisionInput.insert(QStringLiteral("activeBagId"), snapshot.activeBagId);
    revisionInput.insert(QStringLiteral("activeRecipeId"), snapshot.activeRecipeId);
    revisionInput.insert(QStringLiteral("activeEquipmentId"), snapshot.activeEquipmentId);
    revisionInput.insert(QStringLiteral("activeBagYieldMode"), snapshot.activeBagYieldMode);
    revisionInput.insert(QStringLiteral("activeBagYieldValue"), snapshot.activeBagYieldValue);
    revisionInput.insert(QStringLiteral("activeRecipeDoseG"), snapshot.activeRecipeDoseG);
    revisionInput.insert(QStringLiteral("doseLadderResolved"), snapshot.doseLadderResolved);
    revisionInput.insert(QStringLiteral("profileTitle"), snapshot.profileTitle);
    revisionInput.insert(QStringLiteral("baseProfileName"), snapshot.baseProfileName);
    revisionInput.insert(QStringLiteral("profileLoadGeneration"),
                         QString::number(snapshot.profileLoadGeneration));
    revisionInput.insert(QStringLiteral("profileContentSha256"), snapshot.profileContentSha256);
    revisionInput.insert(QStringLiteral("doseG"), snapshot.doseG);
    revisionInput.insert(QStringLiteral("grindSetting"), snapshot.grindSetting);
    revisionInput.insert(QStringLiteral("grindRpm"), snapshot.grindRpm);
    revisionInput.insert(QStringLiteral("yieldMode"), snapshot.yieldMode);
    revisionInput.insert(QStringLiteral("yieldValue"), snapshot.yieldValue);
    revisionInput.insert(QStringLiteral("lastUsedRatio"), snapshot.lastUsedRatio);
    revisionInput.insert(QStringLiteral("hasTemperatureOverride"), snapshot.hasTemperatureOverride);
    revisionInput.insert(QStringLiteral("temperatureC"), snapshot.temperatureC);
    revisionInput.insert(QStringLiteral("profileTargetWeightG"), snapshot.profileTargetWeightG);
    revisionInput.insert(QStringLiteral("profileTemperatureC"), snapshot.profileTemperatureC);
    snapshot.revision = QString::fromLatin1(QCryptographicHash::hash(
        QJsonDocument(revisionInput).toJson(QJsonDocument::Compact),
        QCryptographicHash::Sha256).toHex());
    return snapshot;
}

QString ProfileManager::brewSettingsError(const BrewSettingsValues& values) {
    const auto finite = [](double value) { return std::isfinite(value); };
    if (!finite(values.doseG) || values.doseG < 1.0 || values.doseG > 50.0) {
        return QStringLiteral("Dose must be between 1 and 50 g");
    }
    if (values.grindSetting.toUtf8().size() > 128 || values.grindSetting.contains(QChar::Null)) {
        return QStringLiteral("Grind setting is too long or invalid");
    }
    if (values.grindRpm < -1) {
        return QStringLiteral("Grinder RPM is outside the supported range");
    }
    if (!finite(values.yieldValue)) {
        return QStringLiteral("Yield value must be finite");
    }
    if (values.yieldMode == YieldSpec::modeAbsolute()) {
        if (values.yieldValue < 1.0 || values.yieldValue > 500.0) {
            return QStringLiteral("Absolute yield must be between 1 and 500 g");
        }
    } else if (values.yieldMode == YieldSpec::modeRatio()) {
        if (values.yieldValue < YieldSpec::kMinRatio || values.yieldValue > YieldSpec::kMaxRatio) {
            return QStringLiteral("Yield ratio is outside the supported range");
        }
    } else if (values.yieldMode != YieldSpec::modeNone()) {
        return QStringLiteral("Yield mode is invalid");
    }
    if (!finite(values.temperatureC) || !isBrewTemperatureInRange(values.temperatureC)) {
        return QStringLiteral("Brew temperature must be between 70 and 100 °C");
    }
    return {};
}

BrewSettingsApplyResult ProfileManager::applyBrewSettings(
    const QString& expectedRevision, const BrewSettingsValues& values) {
    BrewSettingsApplyResult result;
    if (QThread::currentThread() != thread()) {
        result.error = QStringLiteral("Brew settings must be applied on the ProfileManager thread");
        return result;
    }
    if (!m_settings) {
        result.error = QStringLiteral("Brew settings are unavailable");
        return result;
    }

    result.error = brewSettingsError(values);
    if (!result.error.isEmpty())
        return result;

    // Validation above is pure. Read one current snapshot afterwards, then
    // compare and commit without entering the event loop between the two.
    result.current = brewSettingsSnapshot();
    if (expectedRevision.isEmpty() || expectedRevision != result.current.revision) {
        result.status = BrewSettingsApplyStatus::Conflict;
        result.error = QStringLiteral("Brew settings changed; review the current values before saving");
        return result;
    }

    activateBrewWithOverrides(values.doseG, values.yieldValue, values.yieldMode,
                              values.temperatureC, values.grindSetting, values.grindRpm);
    result.status = BrewSettingsApplyStatus::Applied;
    return result;
}

void ProfileManager::activateBrewWithOverrides(double dose, double yieldValue,
                                               const QString& yieldMode,
                                               double temperature, const QString& grind,
                                               int rpm) {
    if (m_settings) {
        // No profile write here (dose-source-precedence): the recipe stamp and
        // bag write-through ride on setDyeBeanWeight, and writing the profile
        // would go through setCurrentProfileRecommendedDose, marking it MODIFIED
        // for a 0.2 g dial-in nudge. Brew Settings dials the session; the
        // profile's dose is edited in the profile editors.
        m_settings->dye()->setDyeBeanWeight(dose);
        m_settings->dye()->setDyeGrinderSetting(grind);
        if (rpm >= 0)
            m_settings->dye()->setDyeGrinderRpm(rpm);
        const QString mode = YieldSpec::normalizedMode(yieldMode);
        if (mode == YieldSpec::modeRatio()) {
            // A ratio is always a deliberate anchor, even when it derives
            // exactly the profile's target.
            m_settings->brew()->setBrewRatioAnchor(yieldValue);
            // The ratio chooser's next-dialog seed; only ratio commits move it.
            m_settings->brew()->setLastUsedRatio(yieldValue);
        } else if (mode == YieldSpec::modeAbsolute()
                   && qAbs(yieldValue - m_currentProfile.targetWeight()) > 0.1) {
            m_settings->brew()->setBrewYieldOverride(yieldValue);
        } else {
            // Absolute matching the profile default is not an override (the
            // gram comparison applies to absolute only); mode "none" clears.
            m_settings->brew()->setBrewYieldOverride(0);
        }
        armBrewTemperature(temperature);

        // No bag yield write-through (add-yield-ratio-anchor): the bag's yield
        // spec changes only via "Update Bag" in Brew Settings.
    }

    DIAG_DEBUG(PROFILES, "ProfileManager") << "Brew overrides activated: dose=" << dose << "g, yield ="
             << yieldValue << YieldSpec::normalizedMode(yieldMode)
             << "-> target=" << targetWeight() << "g";

    // MachineState sync happens via brewOverridesChanged signal connection

    // The machine frames carry the temperature.
    uploadCurrentProfile();
}

void ProfileManager::activateBrewWithOverrides(double dose, double yield, double temperature, const QString& grind) {
    activateBrewWithOverrides(dose, yield, YieldSpec::modeAbsolute(), temperature, grind);
}

bool ProfileManager::armBrewTemperature(double temperatureC) {
    if (!m_settings)
        return false;
    if (temperatureC > 0 && qAbs(temperatureC - m_currentProfile.espressoTemperature()) > 0.1) {
        m_settings->brew()->setTemperatureOverride(temperatureC);
        return true;
    }
    m_settings->brew()->clearTemperatureOverride();
    return false;
}

void ProfileManager::uploadIfTemperatureChanged(double uploadedTemperatureC) {
    if (qAbs(getGroupTemperature() - uploadedTemperatureC) > 0.1)
        uploadCurrentProfile();
}

void ProfileManager::applyTemperatureOverride(double temperatureC) {
    armBrewTemperature(temperatureC);
    uploadCurrentProfile();
}

void ProfileManager::resetBrewOverridesForLoadedProfile(const QString& outgoingName) {
    if (!m_settings)
        return;
    SettingsBrew* brew = m_settings->brew();
    const QString previousGroup = m_brewBeverageGroup;
    const QString group = Profile::beverageGroup(m_currentProfile.beverageType());
    // A cleaning/descale/calibrate run uses none of the brew overrides
    // (brewOverridesApply), so it clears nothing and keeps the drink's group, and
    // reloading the drink profile from before it gets every override back.
    const bool maintenance = group == QLatin1String("maintenance");
    const bool returningFromMaintenance = !maintenance && m_maintenanceSinceBrewLoad
        && m_baseProfileName == m_brewProfileName;
    // By filename, which a rename keeps and a Save As has already moved.
    if (maintenance && !m_maintenanceSinceBrewLoad)
        m_brewProfileName = outgoingName;
    m_maintenanceSinceBrewLoad = maintenance;
    if (!maintenance)
        m_brewBeverageGroup = group;
    if (m_startupLoadDone) {
        if (maintenance || returningFromMaintenance)
            return;
        ++m_brewLoadGeneration;
        // Every normal runtime profile load takes this branch. Clear what
        // the outgoing profile owned — temperature and an ABSOLUTE yield
        // anchor. A ratio carries only within a beverage group (see
        // Profile::beverageGroup). MainController then re-seeds what the
        // recipe or bean designs (brewLoadGeneration).
        const bool sameGroup = previousGroup.isEmpty() || group == previousGroup;
        if (!sameGroup && brew->brewYieldMode() == YieldSpec::modeRatio())
            DIAG_INFO(PROFILES, "ProfileManager").noquote()
                << QString("ratio 1:%1 cleared: '%2' is in the %3 group, the previous profile was %4")
                       .arg(brew->brewYieldOverride(), 0, 'f', 1)
                       .arg(m_currentProfile.title(), group, previousGroup);
        brew->clearProfileScopedBrewOverrides(sameGroup);
        return;
    }
    // Startup only: persisted overrides survive the launch load, except a
    // value equal to the loaded profile's own default. The gram comparison
    // applies to ABSOLUTE anchors only; a persisted ratio is kept verbatim
    // (see brewByRatioActive()).
    if (brew->hasTemperatureOverride()
        && qAbs(brew->temperatureOverride() - m_currentProfile.espressoTemperature()) <= 0.1)
        brew->clearTemperatureOverride();
    if (brew->brewYieldMode() == YieldSpec::modeAbsolute()
        && qAbs(brew->brewYieldOverride() - m_currentProfile.targetWeight()) <= 0.1)
        brew->setBrewYieldOverride(0);
}

void ProfileManager::applyRecommendedDoseIfProfileOwnsIt() {
    if (!m_settings)
        return;
    if (!m_currentProfile.hasRecommendedDose() || m_currentProfile.recommendedDose() <= 0)
        return;
    // The profile is the LAST rung of the dose ladder (dose-source-precedence):
    // an active recipe or bag that supplies a dose outranks it, and a write
    // over a bag is destructive (setDyeBeanWeight rewrites its doseWeightG).
    // The ladder is read in the queued lambda, so it also runs AFTER
    // MainController's title-mismatch watcher may have deactivated the recipe
    // during currentProfileChanged.
    //
    // Startup is not a resolution point: the live dose is already persisted
    // while the bag and recipe rows are still loading, the same rule
    // resetBrewOverridesForLoadedProfile applies to the yield.
    if (!m_startupLoadDone)
        return;
    // Deferred to next event loop to avoid a QML signal cascade during load.
    const double dose = m_currentProfile.recommendedDose();
    const QString title = m_currentProfile.title();
    QMetaObject::invokeMethod(this, [this, dose, title]() {
        if (!m_settings)
            return;
        auto* dye = m_settings->dye();
        // Resolved HERE, at delivery: both higher rungs load their row on a
        // storage worker, and an arm-time check in the window before the row
        // arrives would read "nobody else supplies a dose" and then overwrite
        // the bag's doseWeightG and the recipe's doseG.
        if (!dye->doseLadderResolved()) {
            DIAG_DEBUG(PROFILES, "ProfileManager").noquote()
                << QStringLiteral("'%1' recommends %2 g but the bag/recipe rows have not "
                                  "arrived yet, so the dose ladder cannot be resolved "
                                  "(dose-source-precedence) — live dose stays %3 g. Re-select the "
                                  "profile once loading settles if you want its dose.")
                       .arg(title).arg(dose).arg(dye->dyeBeanWeight());
            return;
        }
        if (dye->doseOwner() != SettingsDye::DoseOwner::Profile) {
            // Surprising to a user ("I loaded the 18 g profile and the dose
            // stayed at 20"), so the log says the ladder ran.
            const bool recipeOwns = dye->doseOwner() == SettingsDye::DoseOwner::Recipe;
            DIAG_DEBUG(PROFILES, "ProfileManager").noquote()
                << QStringLiteral("'%1' recommends %2 g but the active %3 owns the dose "
                                  "and outranks the profile (dose-source-precedence) — live dose "
                                  "stays %4 g. Change it with MCP %5, or clear the %3; loading a "
                                  "profile will not override it.")
                       .arg(title).arg(dose)
                       .arg(recipeOwns ? QStringLiteral("recipe") : QStringLiteral("bag"))
                       .arg(dye->dyeBeanWeight())
                       .arg(recipeOwns ? QStringLiteral("recipe_update") : QStringLiteral("bag_update"));
            return;
        }
        dye->setDyeBeanWeight(dose);
    }, Qt::QueuedConnection);
}


// === Profile catalog ===

static QVariantMap profileInfoToVariantMap(const ProfileInfo& info)
{
    QVariantMap profile;
    profile["name"] = info.filename;
    profile["title"] = info.title;
    profile["editorType"] = info.editorType;
    profile["beverageType"] = info.beverageType;
    profile["espressoTemperature"] = info.espressoTemperature;
    profile["targetWeight"] = info.targetWeight;
    profile["hasRecommendedDose"] = info.hasRecommendedDose;
    profile["recommendedDose"] = info.recommendedDose;
    profile["stepCount"] = info.stepCount;
    profile["maximumPressure"] = info.maximumPressure;
    profile["maximumFlow"] = info.maximumFlow;
    profile["source"] = static_cast<int>(info.source);
    profile["hasKnowledgeBase"] = info.hasKnowledgeBase;
    profile["kbDerivedFrom"] = info.kbDerivedFrom;
    profile["readOnly"] = info.readOnly;
    return profile;
}

QVariantList ProfileManager::availableProfiles() const {
    QVariantList result;
    for (const ProfileInfo& info : m_allProfiles) {
        QVariantMap profile;
        profile["name"] = info.filename;
        profile["title"] = info.title;
        profile["editorType"] = info.editorType;
        result.append(profile);
    }

    std::sort(result.begin(), result.end(), [](const QVariant& a, const QVariant& b) {
        return a.toMap()["title"].toString().compare(
            b.toMap()["title"].toString(), Qt::CaseInsensitive) < 0;
    });

    return result;
}

QVariantList ProfileManager::allProfilesList() const {
    QVariantList result;

    for (const ProfileInfo& info : m_allProfiles) {
        result.append(profileInfoToVariantMap(info));
    }

    std::sort(result.begin(), result.end(), [](const QVariant& a, const QVariant& b) {
        return a.toMap()["title"].toString().compare(
            b.toMap()["title"].toString(), Qt::CaseInsensitive) < 0;
    });

    return result;
}

// === Shared picker (profile-picker, design D3) ==============================

QSet<QString> ProfileManager::favoriteFilenameSet() const
{
    QSet<QString> out;
    if (!m_settings) return out;
    const QVariantList favorites = m_settings->app()->favoriteProfiles();
    for (const QVariant& fav : favorites)
        out.insert(fav.toMap().value(QStringLiteral("filename")).toString());
    return out;
}

QVariantList ProfileManager::sortedByRecentUse(const QVariantList& entries,
                                               const QString& pinnedFilename) const
{
    return ProfileCatalogLogic::sortedByRecentUse(entries, pinnedFilename, m_profileUsage);
}

QStringList ProfileManager::titlesByRecentUse(const QString& pinnedFilename) const
{
    QVariantList entries;
    entries.reserve(m_allProfiles.size());
    for (const ProfileInfo& info : m_allProfiles)
        entries.append(QVariantMap{{"name", info.filename}, {"title", info.title}});
    QStringList titles;
    for (const QVariant& entry : sortedByRecentUse(entries, pinnedFilename))
        titles.append(entry.toMap().value("title").toString());
    return titles;
}

QVariantList ProfileManager::filterProfiles(const QVariantMap& chips, const QString& search,
                                            const QStringList& allowedBeverageTypes) const
{
    return ProfileCatalogLogic::filter(allProfilesList(), chips, search,
                                       allowedBeverageTypes, favoriteFilenameSet());
}

QVariantMap ProfileManager::facetCounts(const QVariantMap& chips, const QString& search,
                                        const QStringList& allowedBeverageTypes) const
{
    return ProfileCatalogLogic::facetCounts(allProfilesList(), chips, search,
                                            allowedBeverageTypes, favoriteFilenameSet());
}

// === Profile CRUD ===

QVariantMap ProfileManager::getCurrentProfile() const {
    return ProfileEditModel::toVariantMap(m_currentProfile);
}

void ProfileManager::markProfileClean() {
    if (m_profileModified) {
        m_profileModified = false;
        emit profileModifiedChanged();
        emit currentProfileChanged();  // Update the name (remove * prefix)

        QString tempPath = profilesPath() + "/_current.json";
        QFile::remove(tempPath);
        DIAG_DEBUG(PROFILES, "ProfileManager") << "Profile marked clean, removed temp file";
    }
}

QString ProfileManager::titleToFilename(const QString& title) const {
    // Implementation lives on Profile so the profile_sync tool and the parity
    // tests derive the same filename the app does.
    return Profile::titleToFilename(title);
}

QString ProfileManager::findProfileByTitle(const QString& title) const {
    for (const ProfileInfo& info : m_allProfiles) {
        if (info.title == title) {
            return info.filename;
        }
    }
    return QString();
}

QVariantMap ProfileManager::profileCatalogInfoForTitle(const QString& title) const {
    for (const ProfileInfo& info : m_allProfiles) {
        if (info.title != title)
            continue;
        QVariantMap m;
        m["filename"] = info.filename;
        m["title"] = info.title;
        m["editorType"] = info.editorType;
        m["beverageType"] = info.beverageType;
        m["hasKnowledgeBase"] = info.hasKnowledgeBase;
        m["kbDerivedFrom"] = info.kbDerivedFrom;
        m["espressoTemperatureC"] = info.espressoTemperature;
        m["targetWeightG"] = info.targetWeight;
        return m;
    }
    return QVariantMap();
}

QString ProfileManager::beverageBucketForTitle(const QString& title) const {
    for (const ProfileInfo& info : m_allProfiles) {
        if (info.title == title)
            return Profile::beverageBucket(info.beverageType);
    }
    return QString();
}

QString ProfileManager::profileKnowledgeContent(const QString& profileTitle) const {
    // Prefer the catalog's already-resolved id, which includes the shape
    // fallback; findProfileSection redoes only the title half, so the
    // indicator would light and the dialog open empty.
    if (const ProfileInfo* found = findProfileByTitleForKb(profileTitle)) {
        const ProfileInfo& info = *found;
        if (info.kbIds.isEmpty()) return QString();
        if (info.kbIds.size() == 1)
            return ShotSummarizer::profileKnowledgeForKbId(info.kbIds.first());

        // Ambiguous shape: show ALL candidates rather than assert one identity.
        // Each body is preceded only by its canonical name; any explanatory
        // sentence is UI text the dialog adds from profileKbCandidateNames().
        QStringList sections;
        sections.reserve(info.kbIds.size());
        for (const QString& id : info.kbIds) {
            const QString body = ShotSummarizer::profileKnowledgeForKbId(id);
            if (body.isEmpty()) continue;
            sections << ShotSummarizer::canonicalNameForKbId(id)
                            + QStringLiteral("\n") + body;
        }
        return sections.join(QStringLiteral("\n\n"));
    }
    // Not in the catalog — a shot's stored profile name, which may be a
    // profile the user has since deleted. Title resolution is all that is
    // available for it.
    return ShotSummarizer::findProfileSection(profileTitle);
}

// Catalog lookup by TITLE, for the four KB surfaces that only have a title to
// go on (a shot's stored profile name, a selector delegate's display title).
//
// Title is not a key: refreshProfiles de-duplicates by FILENAME, so a
// downloaded copy and a user "Save As" can share one. When same-titled entries
// disagree about their KB resolution there is no right answer, so return none
// rather than let the sparkle, "Based on X" and the dialog pick differently.
const ProfileInfo* ProfileManager::findProfileByTitleForKb(const QString& profileTitle) const
{
    const ProfileInfo* hit = nullptr;
    for (const ProfileInfo& info : m_allProfiles) {
        if (info.title != profileTitle) continue;
        if (!hit) { hit = &info; continue; }
        if (hit->kbIds != info.kbIds || hit->kbDerivedFrom != info.kbDerivedFrom) {
            DIAG_WARN(PROFILES, "ProfileManager") << "profiles" << hit->filename << "and"
                       << info.filename << "share the title" << profileTitle
                       << "but resolve to different KB entries - showing neither";
            return nullptr;
        }
    }
    return hit;
}

bool ProfileManager::profileHasKnowledge(const QString& profileTitle) const {
    return !profileKnowledgeContent(profileTitle).isEmpty();
}

QStringList ProfileManager::profileKbCandidateNames(const QString& profileTitle) const {
    const ProfileInfo* found = findProfileByTitleForKb(profileTitle);
    // Single match: the dialog is already titled with the profile, so naming
    // one entry beside it would be noise. Only ambiguity needs explaining.
    if (!found || found->kbIds.size() < 2) return {};
    QStringList names;
    names.reserve(found->kbIds.size());
    for (const QString& id : found->kbIds)
        names << ShotSummarizer::canonicalNameForKbId(id);
    return names;
}

QString ProfileManager::profileKbDerivedFrom(const QString& profileTitle) const {
    const ProfileInfo* found = findProfileByTitleForKb(profileTitle);
    return found ? found->kbDerivedFrom : QString();
}

QVariantMap ProfileManager::dialInDiffFor(const Profile& p) {
    QVariantMap out;
    out[QStringLiteral("hasBase")] = false;
    out[QStringLiteral("unchanged")] = false;
    out[QStringLiteral("rows")] = QVariantList();
    if (!p.isValid()) return out;

    const DialInComparison cmp = compareWithBundledBase(p, resolveProfileKb(p));
    if (!cmp.hasBase()) return out;

    QVariantList rows;
    rows.reserve(cmp.deltas.size());
    for (const ProfileFieldDelta& d : cmp.deltas)
        rows.append(d.toVariantMap());

    out[QStringLiteral("hasBase")]   = true;
    out[QStringLiteral("baseTitle")] = cmp.baseTitle;
    out[QStringLiteral("baseKbId")]  = cmp.baseKbId;
    out[QStringLiteral("unchanged")] = rows.isEmpty();
    out[QStringLiteral("rows")]      = rows;
    return out;
}

QVariantMap ProfileManager::profileDialInDiff(const QString& profileTitle) const {
    // Same catalog entry the sparkle and "Based on X" answer from: same-titled
    // profiles that disagree return nothing there, so nothing here either.
    const ProfileInfo* found = findProfileByTitleForKb(profileTitle);
    if (!found) return dialInDiffFor(Profile());

    // refreshProfiles() built this entry FROM a file, so no file is a
    // catalog/disk divergence, and Profile::loadFromFile's warnings sit behind
    // a QFile::exists() guard, so nothing else reports it.
    bool onDisk = false;
    const Profile catalogProfile = loadProfileByFilename(found->filename, &onDisk);
    if (!onDisk)
        DIAG_WARN(PROFILES, "ProfileManager") << "catalog holds" << found->filename
                   << "but no copy exists in storage, the user folder, the downloaded"
                   << "folder or :/profiles - the profile catalog is stale";

    // NOT MEASURED. One Profile load from disk plus up to SIX from the
    // in-memory resource system (the tea_portafilter shape bucket, counted in
    // FILES), each a linear field walk. Acceptable inline: it runs once per
    // knowledge-dialog OPEN, assigned to a plain property, never a binding.
    // A cold shape index adds the 48 ms documented in profileshapeindex.cpp
    // (measured), which the catalog scan normally pays first.
    return dialInDiffFor(catalogProfile);
}

QVariantMap ProfileManager::profileDialInDiffForJson(const QString& profileJson) const {
    // Parsed here rather than through Profile::loadFromJsonString, which warns:
    // unreadable shot profile JSON is already reported where it is READ
    // (profileFrameInfoFromJson in shothistorystorage_internal.cpp), and
    // re-warning on every knowledge-dialog open helps nobody. `|| !isObject()`
    // matches that reader's definition of "unparseable".
    QJsonParseError err{};
    const QJsonDocument doc = QJsonDocument::fromJson(profileJson.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject())
        return dialInDiffFor(Profile());

    return dialInDiffFor(Profile::fromJson(doc));
}

bool ProfileManager::profileExists(const QString& filename) const {
    if (m_availableProfiles.contains(filename))
        return true;
    // Profiles loaded after the initial scan.
    QString path = profilesPath() + "/" + filename + ".json";
    return QFile::exists(path);
}

bool ProfileManager::filenameTaken(const QString& filename) const {
    // The catalog can be stale, so every folder is asked too.
    return isBuiltInFilename(filename) || profileExists(filename)
        || (m_profileStorage && m_profileStorage->isConfigured() && m_profileStorage->profileExists(filename))
        || QFile::exists(userProfilesPath() + "/" + filename + ".json")
        || QFile::exists(downloadedProfilesPath() + "/" + filename + ".json");
}

void ProfileManager::loadAutoLoadProfileIfNeeded() {
    if (!m_settings) return;

    const QString filename = m_settings->app()->autoLoadProfileFilename();
    if (filename.isEmpty()) return;

    if (!m_settings->app()->isFavoriteProfile(filename)) {
        DIAG_DEBUG(PROFILES, "ProfileManager") << "auto-load filename" << filename
                 << "is no longer a favorite — clearing";
        m_settings->app()->setAutoLoadProfileFilename("");
        emit autoLoadStaleCleared();
        return;
    }

    if (filename == m_baseProfileName) {
        return;
    }

    DIAG_DEBUG(PROFILES, "ProfileManager") << "loading auto-load profile" << filename;
    loadProfile(filename);
}

bool ProfileManager::deleteProfile(const QString& filename) {
    // Capture the title HERE: references are by title, and after
    // refreshProfiles() nothing is left to resolve the filename against.
    ProfileSource source = ProfileSource::BuiltIn;
    QString deletedTitle;
    for (const ProfileInfo& info : m_allProfiles) {
        if (info.filename == filename) {
            source = info.source;
            deletedTitle = info.title;
            break;
        }
    }

    bool deleted = false;

    // Built-ins too: an imported copy can shadow the built-in version.
    if (m_profileStorage && m_profileStorage->isConfigured()) {
        if (m_profileStorage->deleteProfile(filename)) {
            DIAG_DEBUG(PROFILES, "ProfileManager") << "Deleted profile from ProfileStorage:" << filename;
            deleted = true;
        }
    }

    QString userPath = userProfilesPath() + "/" + filename + ".json";
    if (QFile::remove(userPath)) {
        DIAG_DEBUG(PROFILES, "ProfileManager") << "Deleted profile from user storage:" << userPath;
        deleted = true;
    }
    QString downloadedPath = downloadedProfilesPath() + "/" + filename + ".json";
    if (QFile::remove(downloadedPath)) {
        DIAG_DEBUG(PROFILES, "ProfileManager") << "Deleted profile from downloaded storage:" << downloadedPath;
        deleted = true;
    }

    // Built-ins still show from QRC; only their local overrides went.
    if (source == ProfileSource::BuiltIn) {
        if (deleted) {
            // `source` defaults to BuiltIn, so a filename NOT in the catalog
            // lands here too; say so rather than log it as an override cleanup.
            if (deletedTitle.isEmpty())
                DIAG_WARN(PROFILES, "ProfileManager") << "Deleted" << filename
                           << "but it was not in the profile catalog — cannot resolve its title,"
                           << "so nothing holding a title reference to it will be told";
            DIAG_DEBUG(PROFILES, "ProfileManager") << "Cleaned up local override for built-in profile:" << filename;
            refreshProfiles();
        }
        return false;
    }

    if (deleted) {
        if (m_settings && m_settings->app()->isFavoriteProfile(filename)) {
            QVariantList favorites = m_settings->app()->favoriteProfiles();
            for (qsizetype i = 0; i < favorites.size(); ++i) {
                if (favorites[i].toMap()["filename"].toString() == filename) {
                    m_settings->app()->removeFavoriteProfile(static_cast<int>(i));
                    break;
                }
            }
        }

        if (m_settings && m_settings->app()->autoLoadProfileFilename() == filename) {
            m_settings->app()->setAutoLoadProfileFilename("");
        }

        refreshProfiles();
        // Announce only once the rebuilt catalog no longer resolves the TITLE.
        // The re-resolve is the condition, not the built-in early return:
        // refreshProfiles() lists a ProfileStorage file that SHADOWS a built-in
        // as UserCreated, so deleting it never reaches that return while the
        // title still resolves to the built-in (likewise for any two rows sharing
        // a title). This keeps the signal in step with installedProfileTitles.
        // An empty title was never in the catalog, so nothing referenced it.
        if (!deletedTitle.isEmpty() && findProfileByTitle(deletedTitle).isEmpty())
            emit profileDeleted(deletedTitle);
        else if (!deletedTitle.isEmpty())
            DIAG_DEBUG(PROFILES, "ProfileManager") << "Deleted" << filename << "but title" << deletedTitle
                     << "still resolves — not announcing a deletion";
        return true;
    }

    DIAG_WARN(PROFILES, "ProfileManager") << "Failed to delete profile:" << filename;
    return false;
}

// === Read-only protection ===

bool ProfileManager::isCurrentProfileReadOnly() const {
    if (m_currentProfile.isReadOnly()) return true;
    for (const ProfileInfo& info : m_allProfiles) {
        if (info.filename == m_baseProfileName)
            return info.source == ProfileSource::BuiltIn;
    }
    return false;
}

bool ProfileManager::isBuiltInFilename(const QString& filename) const {
    return QFile::exists(QStringLiteral(":/profiles/") + filename + QStringLiteral(".json"));
}

Profile ProfileManager::loadProfileByFilename(const QString& filename, bool* found) const {
    if (found) *found = true;
    // SAF folder on Android. Does not consume m_profileJsonCache; see the
    // declaration for why loadProfile() keeps its own walk.
    if (m_profileStorage && m_profileStorage->isConfigured()) {
        const QString jsonContent = m_profileStorage->readProfile(filename);
        if (!jsonContent.isEmpty())
            return Profile::loadFromJsonString(jsonContent);
    }

    // Precedence order: a local copy shadows the bundled one of the same name.
    const QStringList paths{
        userProfilesPath() + "/" + filename + ".json",
        downloadedProfilesPath() + "/" + filename + ".json",
        ":/profiles/" + filename + ".json",
    };
    for (const QString& path : paths)
        if (QFile::exists(path))
            return Profile::loadFromFile(path);

    if (found) *found = false;
    return Profile();   // invalid: no steps
}

QVariantMap ProfileManager::getProfileByFilename(const QString& filename) const {
    // `found`, not isValid(): a file that parses to a step-less profile still
    // returns a (partly empty) map, which callers may rely on.
    bool found = false;
    Profile profile = loadProfileByFilename(filename, &found);
    if (!found) {
        return QVariantMap();
    }

    // Backfill empty notes from built-in profile (handles imported copies from before notes were added)
    if (profile.profileNotes().isEmpty()) {
        QString builtInPath = ":/profiles/" + filename + ".json";
        if (QFile::exists(builtInPath)) {
            Profile builtIn = Profile::loadFromFile(builtInPath);
            if (!builtIn.profileNotes().isEmpty()) {
                profile.setProfileNotes(builtIn.profileNotes());
            }
        }
    }

    return ProfileEditModel::toVariantMap(profile);
}

bool ProfileManager::teaProfileMatchesType(const QString& profileTitle, const QString& teaType) const {
    return DrinkTypes::teaProfileMatchesType(profileTitle, teaType);
}

double ProfileManager::defaultTeaTempC(const QString& teaType) const {
    return DrinkTypes::defaultTeaTempC(teaType);
}

QString ProfileManager::grindDirectionBetween(const QString& sourceProfileTitle,
                                              const QString& targetProfileTitle) const {
    if (sourceProfileTitle.isEmpty() || targetProfileTitle.isEmpty()) return {};
    return ShotSummarizer::grindDirectionBetweenKbIds(kbIdForTitle(sourceProfileTitle),
                                                      kbIdForTitle(targetProfileTitle));
}

QString ProfileManager::kbIdForTitle(const QString& profileTitle) const {
    if (const ProfileInfo* found = findProfileByTitleForKb(profileTitle))
        return found->kbIds.size() == 1 ? found->kbIds.first() : QString();
    return ShotSummarizer::computeProfileKbId(profileTitle);
}

QString ProfileManager::beverageTypeForTitle(const QString& profileTitle) const {
    const QString needle = profileTitle.trimmed().toLower();
    if (needle.isEmpty())
        return {};
    for (const ProfileInfo& info : m_allProfiles) {
        if (info.title.trimmed().toLower() == needle)
            return info.beverageType.trimmed().toLower();
    }
    return {};
}

QHash<QString, QString> ProfileManager::beverageTypeByTitleSnapshot() const {
    QHash<QString, QString> map;
    map.reserve(m_allProfiles.size());
    for (const ProfileInfo& info : m_allProfiles)
        map.insert(info.title.trimmed().toLower(), info.beverageType.trimmed().toLower());
    return map;
}

QHash<QString, WaterAmount::ProfileDefaults> ProfileManager::recipeBrewDefaultsSnapshot() const {
    QHash<QString, WaterAmount::ProfileDefaults> defaults;
    defaults.reserve(m_allProfiles.size());
    for (const auto& profile : m_allProfiles) {
        // First exact title wins, as in activation.
        if (!defaults.contains(profile.title)) defaults.insert(profile.title, {
            profile.targetWeight, profile.hasRecommendedDose ? profile.recommendedDose : 0.0});
    }
    return defaults;
}

QHash<QString, RecipeProfileDisplayNumbers> ProfileManager::recipeProfileDisplaySnapshot() const {
    QHash<QString, RecipeProfileDisplayNumbers> map;
    map.reserve(m_allProfiles.size());
    for (const ProfileInfo& info : m_allProfiles) {
        // findProfileByTitle() returns the first exact title match.
        if (!map.contains(info.title))
            map.insert(info.title, info.recipeDisplayNumbers);
    }
    return map;
}

bool ProfileManager::kbProfileSuitsRoast(const QString& profileTitle, const QString& roastLevel) const {
    const QString normalized = roastLevel.trimmed().toLower().replace(QLatin1Char(' '), QLatin1Char('-'));
    if (normalized.isEmpty())
        return false;
    return ShotSummarizer::roastAffinityForTitle(profileTitle).contains(normalized);
}


// === Profile loading ===

// Rewrite a stored profile in the canonical encoding, but only when doing so
// provably loses nothing (on load, not as a migration: see the declaration).
// DatabaseBackupManager copies the profile directory verbatim, so a
// legacy-encoded file travels into backups and onto other devices, where a
// stricter reader (Decaid) rejects it for the missing tank_temperature /
// target_volume_count_start.
//
// Synchronous on the main thread, deliberately: one read and at most one write
// of a few-KB profile, beside the synchronous loads loadProfile() already does.
// Moving only this write to a worker would race two loads of the same profile;
// move the whole resolve off-thread if it ever needs to change.
void ProfileManager::upgradeStoredEncoding(const QString& resolvedName,
                                           const QString& filePath,
                                           const Profile& loaded) {
    // Resolve ONE concrete file and both read and write it. ProfileStorage is
    // not a read/write pair: readProfile() falls back to app-internal, while
    // writeProfile() writes external FIRST, so a fallback-only profile would be
    // written to a new file in the shared de1plus/profiles folder. Both tiers
    // are plain filesystem paths, so resolve them here.
    QString target = filePath;
    if (target.isEmpty()) {
        if (!m_profileStorage)
            return;
        const QString ext = m_profileStorage->externalProfilesPath();
        if (!ext.isEmpty() && QFile::exists(ext + "/" + resolvedName + ".json"))
            target = ext + "/" + resolvedName + ".json";
        else if (QFile::exists(m_profileStorage->fallbackPath() + "/" + resolvedName + ".json"))
            target = m_profileStorage->fallbackPath() + "/" + resolvedName + ".json";
        else
            return;
    }

    // The parity check is only meaningful against what is actually on disk.
    QJsonObject original;
    {
        QFile f(target);
        if (!f.open(QIODevice::ReadOnly))
            return;
        original = QJsonDocument::fromJson(f.readAll()).object();
    }
    if (original.isEmpty())
        return;

    const QJsonObject canonical = loaded.toJsonObject();

    // Already canonical: the common case. Compare parsed objects, not bytes, or
    // whitespace would rewrite the file (and bump its mtime) on every activation.
    if (original == canonical)
        return;

    // Audit BEFORE writing, never after: this is the user's only copy.
    //
    // ONE-DIRECTIONAL by design: it reports what `original` lost or altered,
    // never what canonical ADDS (canonicalising legitimately adds
    // tank_temperature, target_volume_count_start and the simple-editor
    // scalars). Content the reader adds must be excluded by the caller; see the
    // espressoTemperatureHealed() guard at the call site.
    const QStringList parity = Profile::jsonParityErrors(original, canonical);
    if (!parity.isEmpty()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "leaving" << resolvedName
                   << "in its stored encoding — converting it would not be lossless:"
                   << parity.join(QStringLiteral("; "));
        return;
    }

    if (loaded.saveToFile(target))   // QSaveFile: temp + atomic rename
        DIAG_DEBUG(PROFILES, "ProfileManager") << "upgraded stored encoding for" << resolvedName;
    else
        DIAG_WARN(PROFILES, "ProfileManager") << "failed to upgrade stored encoding for" << resolvedName
                   << "- the profile loaded fine and is unchanged on disk";
}

bool ProfileManager::loadProfile(const QString& profileName) {
    QString path;
    bool found = false;
    // Which tier satisfied the load; only writable ones may have their encoding
    // upgraded. Not inferred from `path`: the storage tier never sets it.
    enum class Origin { None, Storage, LocalFile, BuiltIn } origin = Origin::None;

    // A candidate, so the profile can be REFUSED without having already
    // replaced the active one.
    Profile candidate;

    // Legacy settings entries may include the .json extension.
    QString resolvedName = profileName;
    if (resolvedName.endsWith(QLatin1String(".json"), Qt::CaseInsensitive))
        resolvedName = resolvedName.chopped(5);

    // A title (MQTT publishes titles) or a filename.
    for (auto it = m_profileTitles.begin(); it != m_profileTitles.end(); ++it) {
        if (it.value() == profileName) {
            resolvedName = it.key();
            DIAG_DEBUG(PROFILES, "ProfileManager") << "loadProfile: Resolved title" << profileName << "to filename" << resolvedName;
            break;
        }
    }

    // 1. ProfileStorage (SAF folder on Android)
    if (m_profileStorage && m_profileStorage->isConfigured()) {
        // refreshProfiles()'s cache avoids a double read at startup.
        QString jsonContent = m_profileJsonCache.take(resolvedName);
        if (jsonContent.isEmpty()) {
            jsonContent = m_profileStorage->readProfile(resolvedName);
        }
        if (!jsonContent.isEmpty()) {
            candidate = Profile::loadFromJsonString(jsonContent);
            found = true;
            origin = Origin::Storage;
            DIAG_DEBUG(PROFILES, "ProfileManager") << "Loaded profile from ProfileStorage:" << resolvedName;
        }
    }

    if (!found) {
        path = userProfilesPath() + "/" + resolvedName + ".json";
        if (QFile::exists(path)) {
            candidate = Profile::loadFromFile(path);
            found = true;
            origin = Origin::LocalFile;
        }
    }

    if (!found) {
        path = downloadedProfilesPath() + "/" + resolvedName + ".json";
        if (QFile::exists(path)) {
            candidate = Profile::loadFromFile(path);
            found = true;
            origin = Origin::LocalFile;
        }
    }

    if (!found) {
        path = ":/profiles/" + resolvedName + ".json";
        if (QFile::exists(path)) {
            candidate = Profile::loadFromFile(path);
            found = true;
            origin = Origin::BuiltIn;
        }
    }

    // Should not happen: startup validation removes stale references from
    // favorites and currentProfile.
    if (!found) {
        DIAG_WARN(PROFILES, "ProfileManager") << "loadProfile: Profile not found:" << profileName
                   << "(resolved:" << resolvedName << ")";
        emit profileLoadFailed(resolvedName);
        loadDefaultProfile();
        resolvedName = QStringLiteral("default");  // Track real default, not stale name
    }

    // Import paths already refuse an invalid profile (ProfileImporter,
    // DataMigrationClient); this catches one already on disk (stored before the
    // strict-import rule, or dropped in by another app or a sync). Refusing keeps
    // the CURRENT profile rather than falling back to default, which would be
    // the same surprise as brewing the bad one. The dialog names what we could
    // not read so it can become a bug report.
    if (found && !candidate.isValid()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "loadProfile: refusing" << resolvedName
                   << "-" << candidate.validationErrors().join(QStringLiteral("; "));
        emit profileRefusedUnreadable(resolvedName, candidate.title(),
                                      candidate.unsupportedStepKeys(),
                                      candidate.malformedValues());
        return false;
    }

    // After the refusal, which leaves the current profile's retry to run.
    // So a stale retry from the previous profile doesn't count toward the new
    // profile's attempt budget. Not in uploadCurrentProfile(): the retry timer
    // calls it, so resetting there would make kMaxUploadRetryAttempts unreachable.
    m_profileUploadRetryTimer.stop();
    m_profileUploadRetryAttempts = 0;
    m_lastUploadFailureReason.clear();
    updateProfileUploadRetrying();

    // Upgrade the STORED encoding to canonical, if that is lossless. On
    // `candidate`, before the mutations below, with two exclusions the parity
    // check cannot make for itself:
    //
    //  - `espressoTemperatureHealed()`: fromJson DERIVES a missing or stale-default
    //    espresso_temperature, and an added key is invisible to jsonParityErrors.
    //    The repair below owns that case and logs it as a repair.
    //  - `isReadOnly()`: the repair below skips read-only profiles too.
    //
    // This pass converts ENCODING and must never change content (no
    // retro-rewriting of user-set data).
    if (found && origin != Origin::BuiltIn && origin != Origin::None
        && !candidate.isReadOnly() && !candidate.espressoTemperatureHealed()) {
        upgradeStoredEncoding(resolvedName,
                              origin == Origin::LocalFile ? path : QString(),
                              candidate);
    }

    // The two write-backs below serialize `candidate`, not m_currentProfile:
    // setCurrentProfile() caps unlimited pressure steps, and loading must never
    // write that cap to the user's file. The parity gate would not stop it: an
    // explicit limiter (every profile toJson() wrote) makes `0.00 -> 8.00` a
    // Refused write that re-warns on every load, and an absent one is an ADDED
    // key collectParityErrors() cannot see, so the cap would be written.
    if (found)
        setCurrentProfile(candidate, QStringLiteral("loadProfile ") + resolvedName);

    // Persist the removal of a stored `recipe` block (fromJson already dropped it
    // in memory and promoted any set dose). Like the espresso_temperature repair
    // below: write once, gated on losing nothing else. `recipe` must stay in
    // deliberatelyDroppedKeys(), or the parity check refuses this very write.
    if (found && m_currentProfile.recipeBlockStripped() && !m_currentProfile.isReadOnly()) {
        QStringList parity;
        // `candidate`, not m_currentProfile — see the hand-over above.
        switch (writeProfileBackIfLossless(resolvedName, path, origin == Origin::Storage,
                                           candidate, QString(), &parity)) {
        case WriteBack::Written:
            DIAG_INFO(PROFILES, "ProfileManager") << "loadProfile: removed stored recipe block from"
                    << resolvedName;
            break;
        case WriteBack::Refused:
            // INFO, not WARN: a non-canonical profile can never be rewritten
            // losslessly, so this fires on every load, and the block on disk is
            // harmless (nothing reads one).
            DIAG_INFO(PROFILES, "ProfileManager") << "loadProfile: leaving the recipe block on disk for"
                    << resolvedName << "-" << parity.join(QStringLiteral("; "))
                    << "- dropped in memory only";
            break;
        case WriteBack::Failed:
            // Loud: unlike a refusal this CAN succeed later, and a permanently
            // failing store (revoked SAF grant, full disk) would retry silently.
            DIAG_WARN(PROFILES, "ProfileManager") << "loadProfile: failed to persist the recipe-block"
                       << "removal for" << resolvedName
                       << "- dropped in memory only, will retry on next load";
            break;
        case WriteBack::NotWritable:
            break;   // qrc built-in or no store; in-memory removal is all there is
        }
        // Cleared either way: the retry driver is the block still being on disk, read
        // afresh by fromJson on the next load, not this transient flag.
        m_currentProfile.clearRecipeBlockStripped();
    }

    // One-time on-disk repair: if fromJson re-derived a missing or stale-default
    // espresso_temperature from the frames (e.g. the 93.0 default baked in by an
    // older Visualizer import, see Profile::fromJson), persist it once instead of
    // re-healing on every load. Skip read-only/built-in profiles.
    if (found && m_currentProfile.espressoTemperatureHealed() && !m_currentProfile.isReadOnly()) {
        // Gated: it re-serializes the WHOLE profile, so it could carry unrelated
        // losses (a value below the writer's precision) under the banner of a
        // temperature repair. Only espresso_temperature may change.
        QStringList parity;
        // `candidate`, not m_currentProfile — see the hand-over above.
        switch (writeProfileBackIfLossless(resolvedName, path, origin == Origin::Storage,
                                           candidate,
                                           QStringLiteral("espresso_temperature"), &parity)) {
        case WriteBack::Written:
            DIAG_INFO(PROFILES, "ProfileManager") << "loadProfile: repaired stale espresso_temperature"
                    << "on disk for" << resolvedName;
            break;
        case WriteBack::Refused:
            DIAG_WARN(PROFILES, "ProfileManager") << "loadProfile: NOT persisting the"
                       << "espresso_temperature repair for" << resolvedName << "-"
                       << parity.join(QStringLiteral("; ")) << "- corrected in memory only";
            break;
        case WriteBack::Failed:
            DIAG_WARN(PROFILES, "ProfileManager") << "loadProfile: failed to persist espresso_temperature"
                       << "repair for" << resolvedName
                       << "- corrected in memory only, will retry on next load";
            break;
        case WriteBack::NotWritable:
            break;
        }
    }

    // Backfill empty notes from the built-in (handles imported copies from before
    // notes were added). LAST and in memory only: it injects text the user's file
    // does not contain, which any write above would persist. New writes go ABOVE.
    if (found && m_currentProfile.profileNotes().isEmpty()) {
        QString builtInPath = ":/profiles/" + resolvedName + ".json";
        if (QFile::exists(builtInPath)) {
            Profile builtIn = Profile::loadFromFile(builtInPath);
            if (!builtIn.profileNotes().isEmpty()) {
                m_currentProfile.setProfileNotes(builtIn.profileNotes());
            }
        }
    }

    if (found && !m_baseProfileName.isEmpty() && m_baseProfileName != resolvedName)
        m_previousProfileName = m_baseProfileName;

    // Filename without extension.
    const QString outgoingName = std::exchange(m_baseProfileName, resolvedName);
    bool wasModified = m_profileModified;
    m_profileModified = false;

    // Remove stale temp file so next startup loads the correct profile
    if (wasModified) {
        QString tempPath = profilesPath() + "/_current.json";
        QFile::remove(tempPath);
    }

    if (m_settings) {
        m_settings->app()->setCurrentProfile(resolvedName);
        // So the UI shows the correct pill (-1: not a favorite).
        int favoriteIndex = m_settings->app()->findFavoriteIndexByFilename(resolvedName);
        DIAG_DEBUG(PROFILES, "ProfileManager") << "loadProfile:" << resolvedName << "favoriteIndex=" << favoriteIndex;
        m_settings->app()->setSelectedFavoriteProfile(favoriteIndex);
    }

    // A profile switch clears brew overrides; the startup load preserves
    // persisted ones.
    resetBrewOverridesForLoadedProfile(outgoingName);
    applyRecommendedDoseIfProfileOwnsIt();

    syncMachineStateToCurrentProfile();

    if (m_currentProfile.mode() == Profile::Mode::FrameBased) {
        uploadCurrentProfile();
    }

    applyFlowCalibration();

    emit currentProfileChanged();
    emit targetWeightChanged();
    if (wasModified) {
        emit profileModifiedChanged();
    }

    // Not found means the default was loaded instead: a load, but not the one asked for.
    return found;
}

bool ProfileManager::loadProfileFromJson(const QString& jsonContent) {
    if (jsonContent.isEmpty()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "loadProfileFromJson: Empty JSON content";
        return false;
    }

    // Fresh profile load = fresh retry budget (see loadProfile()).
    m_profileUploadRetryTimer.stop();
    m_profileUploadRetryAttempts = 0;
    m_lastUploadFailureReason.clear();
    updateProfileUploadRetrying();

    setCurrentProfile(Profile::loadFromJsonString(jsonContent),
                      QStringLiteral("loadProfileFromJson"));

    if (m_currentProfile.title().isEmpty() || m_currentProfile.steps().isEmpty()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "loadProfileFromJson: Failed to parse profile JSON";
        return false;
    }

    // Use title as base name since this profile isn't from a file
    const QString outgoingName = std::exchange(m_baseProfileName, m_currentProfile.title());
    m_profileModified = false;

    if (m_settings) {
        // Profiles loaded from JSON (e.g. shot history) are typically not favorites.
        m_settings->app()->setSelectedFavoriteProfile(-1);
    }
    // New profile, no overrides: the caller (e.g. shot load) re-applies its own.
    resetBrewOverridesForLoadedProfile(outgoingName);

    syncMachineStateToCurrentProfile();

    if (m_currentProfile.mode() == Profile::Mode::FrameBased) {
        uploadCurrentProfile();
    }

    DIAG_DEBUG(PROFILES, "ProfileManager") << "Loaded profile from JSON:" << m_currentProfile.title()
             << "with" << m_currentProfile.steps().size() << "steps";

    emit currentProfileChanged();
    emit targetWeightChanged();
    return true;
}

bool ProfileManager::loadProfileByTitleOrJson(const QString& title, const QString& json) {
    const QString installed = findProfileByTitle(title);
    if (!installed.isEmpty())
        return loadProfile(installed);
    if (json.isEmpty()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "loadProfileByTitleOrJson: no profile titled" << title
                   << "and no stored copy";
        return false;
    }

    const Profile stored = Profile::loadFromJsonString(json);
    QString filename = titleToFilename(stored.title());
    if (stored.title().isEmpty() || !stored.isValid()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "loadProfileByTitleOrJson: refusing the stored copy of" << title
                   << "-" << stored.validationErrors().join(QStringLiteral("; "));
        emit profileRefusedUnreadable(filename, title, stored.unsupportedStepKeys(), stored.malformedValues());
        return false;
    }
    // Installed first, so it is current by name and the next launch finds it.
    const QString own = findProfileByTitle(stored.title());
    if (!own.isEmpty())
        return loadProfile(own);
    // A renamed profile keeps its filename, so another profile can own this one.
    if (filename.isEmpty())
        filename = QStringLiteral("profile");
    const QString base = filename;
    for (int n = 2; filenameTaken(filename); ++n)
        filename = base + QStringLiteral("_%1").arg(n);
    if (!stored.saveToFile(downloadedProfilesPath() + "/" + filename + ".json")) {
        DIAG_WARN(PROFILES, "ProfileManager") << "loadProfileByTitleOrJson: could not install" << stored.title();
        return loadProfileFromJson(json);
    }
    refreshProfiles();
    return loadProfile(filename);
}

void ProfileManager::refreshProfiles() {
    m_availableProfiles.clear();
    m_profileTitles.clear();
    m_allProfiles.clear();
    m_profileJsonCache.clear();

    // Profile metadata extracted from a JSON object. Populated by NAME, never a
    // positional brace-literal: adjacent QStrings and doubles swap silently.
    struct ProfileMeta {
        QString title;
        QString beverageType;
        bool    hasKnowledgeBase = false;
        // The fallback editor, and what an unreadable file gets.
        QString editorType = QStringLiteral("advanced");
        bool    readOnly = false;
        double  espressoTemperature = 0;
        double  targetWeight = 0;
        RecipeProfileDisplayNumbers recipeDisplayNumbers;
        bool hasRecommendedDose = false;
        double recommendedDose = 0;
        int stepCount = 0;
        double maximumPressure = 0;
        double maximumFlow = 0;
        // See ProfileInfo::kbDerivedFrom.
        QString kbDerivedFrom;
        QStringList kbIds;
    };

    auto extractProfileMeta = [](const QJsonObject& obj) -> ProfileMeta {
        ProfileMeta meta;
        meta.title = obj["title"].toString();
        meta.beverageType = obj["beverage_type"].toString();
        meta.readOnly = (obj["read_only"].toInt(0) == 1);
        // Tolerant parse: Visualizer-format profile JSON stores these as
        // STRINGS — a raw toDouble() would cache 0 ("unstated") for them.
        meta.espressoTemperature = profileJsonToDouble(obj["espresso_temperature"]);
        meta.targetWeight = profileJsonToDouble(obj["target_weight"]);
        // Cache the fromJson-normalized numbers RecipeDrinkCard reads while
        // the scan is already reading each profile, instead of per-request IO.
        const Profile parsedProfile = Profile::fromJson(QJsonDocument(obj));
        meta.recipeDisplayNumbers = RecipeProfileDisplay::fromProfile(parsedProfile);
        meta.hasRecommendedDose = parsedProfile.hasRecommendedDose();
        meta.recommendedDose = parsedProfile.recommendedDose();
        meta.stepCount = static_cast<int>(parsedProfile.steps().size());
        meta.maximumPressure = parsedProfile.maximumPressure();
        meta.maximumFlow = parsedProfile.maximumFlow();

        // Matches Profile::editorType().
        const QString t = meta.title.startsWith(QLatin1Char('*'))
                              ? meta.title.mid(1) : meta.title;
        if (t.startsWith(QStringLiteral("D-Flow"), Qt::CaseInsensitive))
            meta.editorType = QStringLiteral("dflow");
        else if (t.startsWith(QStringLiteral("A-Flow"), Qt::CaseInsensitive))
            meta.editorType = QStringLiteral("aflow");
        else {
            QString profileType = obj["legacy_profile_type"].toString();
            if (profileType.isEmpty()) profileType = obj["profile_type"].toString();
            if (profileType == QLatin1String("settings_2a"))
                meta.editorType = QStringLiteral("pressure");
            else if (profileType == QLatin1String("settings_2b"))
                meta.editorType = QStringLiteral("flow");
            else
                meta.editorType = QStringLiteral("advanced");
        }

        // Title resolution first — cheap, and the answer for every built-in
        // and every profile whose name still carries its origin.
        const QString titleKbId =
            ShotSummarizer::computeProfileKbId(meta.title, meta.editorType);

        // Only a title miss needs knowledge-base shape resolution. Reuse the
        // profile already parsed for the recipe shot-plan snapshot above.
        if (!titleKbId.isEmpty()) {
            meta.kbIds << titleKbId;
        } else {
            if (!parsedProfile.steps().isEmpty()) {
                const KbResolution r = resolveProfileKb(parsedProfile);
                meta.kbIds = r.ids;
                // IDENTITY needs a single candidate; an ambiguous shape keeps
                // the whole SET but names no entry.
                if (r.hasIdentity() && r.origin == KbResolution::Origin::Shape)
                    meta.kbDerivedFrom =
                        ShotSummarizer::canonicalNameForKbId(r.ids.first());
            }
        }
        // Same set the content lookup uses, so the indicator and the dialog
        // agree, provided every KB entry carries prose (profileKnowledgeContent()
        // drops an empty body). All 47 shipped entries do: a data property, not
        // a structural guarantee.
        meta.hasKnowledgeBase = !meta.kbIds.isEmpty();
        return meta;
    };

    auto loadProfileMeta = [&extractProfileMeta](const QString& path) -> ProfileMeta {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly)) {
            QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
            return extractProfileMeta(doc.object());
        }
        return {};   // unreadable file: every field at its default
    };

    auto loadProfileMetaFromJson = [&extractProfileMeta](const QString& jsonContent) -> ProfileMeta {
        QJsonDocument doc = QJsonDocument::fromJson(jsonContent.toUtf8());
        return extractProfileMeta(doc.object());
    };

    auto makeProfileInfo = [](const QString& name, const ProfileMeta& meta,
                              ProfileSource source) {
        ProfileInfo info;
        info.filename = name;
        info.title = meta.title.isEmpty() ? name : meta.title;
        info.beverageType = meta.beverageType;
        info.editorType = meta.editorType;
        info.espressoTemperature = meta.espressoTemperature;
        info.targetWeight = meta.targetWeight;
        info.recipeDisplayNumbers = meta.recipeDisplayNumbers;
        info.hasRecommendedDose = meta.hasRecommendedDose;
        info.recommendedDose = meta.recommendedDose;
        info.stepCount = meta.stepCount;
        info.maximumPressure = meta.maximumPressure;
        info.maximumFlow = meta.maximumFlow;
        info.source = source;
        info.hasKnowledgeBase = meta.hasKnowledgeBase;
        info.kbDerivedFrom = meta.kbDerivedFrom;
        info.kbIds = meta.kbIds;
        info.readOnly = (source == ProfileSource::BuiltIn) ? true : meta.readOnly;
        return info;
    };

    QStringList filters;
    filters << "*.json";

    // 1. Built-in
    QDir builtInDir(":/profiles");
    QStringList files = builtInDir.entryList(filters, QDir::Files);
    for (const QString& file : files) {
        QString name = file.left(file.length() - 5);  // Remove .json
        const ProfileMeta meta = loadProfileMeta(":/profiles/" + file);

        const ProfileInfo info = makeProfileInfo(name, meta, ProfileSource::BuiltIn);
        m_allProfiles.append(info);

        m_availableProfiles.append(name);
        m_profileTitles[name] = info.title;
    }

    // 2. ProfileStorage (SAF folder or fallback). loadProfile() checks it
    // first, so a copy here replaces the built-in entry in the list too.
    if (m_profileStorage) {
        QStringList storageProfiles = m_profileStorage->listProfiles();
        for (const QString& name : storageProfiles) {
            QString jsonContent = m_profileStorage->readProfile(name);
            if (jsonContent.isEmpty()) {
                continue;
            }

            // Cache for loadProfile() to avoid re-reading from storage
            m_profileJsonCache[name] = jsonContent;

            const ProfileMeta meta = loadProfileMetaFromJson(jsonContent);

            const ProfileInfo info =
                makeProfileInfo(name, meta, ProfileSource::UserCreated);

            if (m_availableProfiles.contains(name)) {
                for (qsizetype i = 0; i < m_allProfiles.size(); ++i) {
                    if (m_allProfiles[i].filename == name) {
                        m_allProfiles[i] = info;
                        break;
                    }
                }
            } else {
                m_allProfiles.append(info);
                m_availableProfiles.append(name);
            }
            m_profileTitles[name] = info.title;
        }
    }

    // 3. Downloaded (legacy local folder)
    QDir downloadedDir(downloadedProfilesPath());
    files = downloadedDir.entryList(filters, QDir::Files);
    for (const QString& file : files) {
        QString name = file.left(file.length() - 5);
        if (m_availableProfiles.contains(name)) {
            continue;
        }

        const ProfileMeta meta = loadProfileMeta(downloadedDir.filePath(file));

        const ProfileInfo info = makeProfileInfo(name, meta, ProfileSource::Downloaded);
        m_allProfiles.append(info);

        m_availableProfiles.append(name);
        m_profileTitles[name] = info.title;
    }

    // 4. User-created (legacy local folder)
    QDir userDir(userProfilesPath());
    files = userDir.entryList(filters, QDir::Files);
    for (const QString& file : files) {
        QString name = file.left(file.length() - 5);
        if (m_availableProfiles.contains(name)) {
            continue;
        }

        const ProfileMeta meta = loadProfileMeta(userDir.filePath(file));

        const ProfileInfo info = makeProfileInfo(name, meta, ProfileSource::UserCreated);
        m_allProfiles.append(info);

        m_availableProfiles.append(name);
        m_profileTitles[name] = info.title;
    }

    if (m_settings) {
        QSet<QString> known(m_availableProfiles.begin(), m_availableProfiles.end());

        // Built-ins de1app replaced in place under a new title. de1app kept
        // the file (best_practice.tcl, "Adaptive v2" -> "Adaptive v3",
        // 2026-08-17); Decenza keys on filename, so the old name is retired
        // and references follow it here, ahead of the stale prune below,
        // which would otherwise drop them. A user copy under the old name is
        // still in `known` and is left alone.
        static const QHash<QString, QString> kSuccessor = {
            {QStringLiteral("adaptive_v2"), QStringLiteral("adaptive_v3")},
        };
        for (auto it = kSuccessor.cbegin(); it != kSuccessor.cend(); ++it) {
            const QString& oldName = it.key();
            const QString& newName = it.value();
            if (known.contains(oldName) || !known.contains(newName))
                continue;
            const QString newTitle = m_profileTitles.value(newName, newName);
            if (m_settings->app()->isFavoriteProfile(oldName)) {
                if (m_settings->app()->isFavoriteProfile(newName)) {
                    m_settings->app()->removeFavoriteProfile(
                        m_settings->app()->findFavoriteIndexByFilename(oldName));
                } else {
                    m_settings->app()->updateFavoriteProfile(oldName, newName, newTitle);
                }
                DIAG_INFO(PROFILES, "ProfileManager") << "favorite" << oldName << "now" << newName;
            }
            if (m_settings->app()->currentProfile() == oldName)
                m_settings->app()->setCurrentProfile(newName);
            if (m_settings->app()->autoLoadProfileFilename() == oldName)
                m_settings->app()->setAutoLoadProfileFilename(newName);
        }

        QVariantList favorites = m_settings->app()->favoriteProfiles();
        for (qsizetype i = favorites.size() - 1; i >= 0; --i) {
            QString fn = favorites.at(i).toMap()[QStringLiteral("filename")].toString();
            if (!known.contains(fn)) {
                DIAG_WARN(PROFILES, "ProfileManager") << "refreshProfiles: removing stale favorite" << fn << "(profile not found)";
                m_settings->app()->removeFavoriteProfile(static_cast<int>(i));
            }
        }

        QString cp = m_settings->app()->currentProfile();
        if (cp.endsWith(QLatin1String(".json"), Qt::CaseInsensitive))
            cp = cp.chopped(5);
        if (!cp.isEmpty() && !known.contains(cp)) {
            QString replacement = QStringLiteral("default");
            QVariantList updatedFavs = m_settings->app()->favoriteProfiles();
            if (!updatedFavs.isEmpty())
                replacement = updatedFavs.first().toMap()[QStringLiteral("filename")].toString();
            DIAG_WARN(PROFILES, "ProfileManager") << "refreshProfiles: stale currentProfile" << cp
                       << "-> replacing with" << replacement;
            m_settings->app()->setCurrentProfile(replacement);
        }
    }

    emit profilesChanged();
}


// === Profile upload ===

void ProfileManager::updateProfileUploadRetrying() {
    const bool retrying = m_profileUploadRetryAttempts > 0
                          && m_profileUploadRetryTimer.isActive();
    if (retrying == m_profileUploadRetrying) return;
    m_profileUploadRetrying = retrying;
    emit profileUploadRetryingChanged();
}

void ProfileManager::acknowledgeDe1CommunicationFailure() {
    // No upload here: the user is expected to power-cycle the DE1, after
    // which the reconnect path re-uploads from a clean attempt counter.
    if (m_de1CommunicationFailure) {
        m_de1CommunicationFailure = false;
        emit de1CommunicationFailureChanged();
    }
    m_profileUploadRetryTimer.stop();
    m_profileUploadRetryAttempts = 0;
    m_lastUploadFailureReason.clear();
    updateProfileUploadRetrying();
}

void ProfileManager::uploadCurrentProfileOnConnect() {
    // Sleep is not the hazard; writing INTO a wake we just triggered is.
    // DE1Device::onTransportConnected() can send requestState(Idle) and this
    // upload follows ~120 ms later, mid-transition: every frame ACKs, but the
    // GHC blinks red and never picks the profile up. Only the connect path
    // defers: picking a profile on a stably sleeping machine races nothing, so
    // uploadCurrentProfile() stays immediate. Waiting costs nothing; the machine
    // must heat first, and the firmware drops cold GHC start requests anyway.
    //
    // Hypothesis, not a reproduction: inferred from the weekly blink clearing
    // on app restart and on a manual profile change. If it recurs with the DE1
    // already AWAKE at app start, the queue depth at connect is the next suspect.
    if (m_machineState && m_machineState->phase() == MachineState::Phase::Sleep) {
        DIAG_DEBUG(PROFILES, "ProfileManager") << "uploadCurrentProfileOnConnect() deferred: machine asleep, "
                    "will upload when it wakes";
        m_profileUploadPending = true;
        return;
    }
    uploadCurrentProfile();
}

void ProfileManager::restoreCurrentProfile() {
    // Steam warm-up also maps to Heating. Require an idle device state as well
    // as a settled UI phase, so a replacement operation keeps its settings.
    const auto phase = m_machineState ? m_machineState->phase() : MachineState::Phase::Disconnected;
    const bool settled = phase == MachineState::Phase::Idle ||
                         phase == MachineState::Phase::Heating ||
                         phase == MachineState::Phase::Ready;
    const bool idleDevice = m_device && (m_device->state() == DE1::State::Idle ||
                                        m_device->state() == DE1::State::SchedIdle);
    if (!settled || !idleDevice) {
        m_profileRestorePending = phase != MachineState::Phase::Disconnected;
        return;
    }
    m_profileRestorePending = false;
    uploadCurrentProfile();
}

void ProfileManager::uploadCurrentProfile() {
    // Uploading during an active operation corrupts the running shot.
    if (m_machineState) {
        if (m_machineState->isOperating()) {
            const QString stackTrace = CrashHandler::currentBacktrace();
            DIAG_WARN(PROFILES, "ProfileManager")
                << QStringLiteral("uploadCurrentProfile() BLOCKED during active phase: %1\n%2")
                       .arg(m_machineState->phaseString(), stackTrace);
            emit profileUploadBlocked(m_machineState->phaseString(), stackTrace);
            m_profileUploadPending = true;
            return;
        }
    }

    // While the model is awaited, initialSettingsComplete uploads afterwards.
    if (m_device && m_device->isConnected() && !m_device->awaitingModel()) {
        // Deferred rather than flooding the Android BLE GATT write queue;
        // profileUploaded triggers the follow-up with the latest m_currentProfile.
        if (m_uploadInFlight) {
            DIAG_DEBUG(PROFILES, "ProfileManager") << "uploadCurrentProfile deferred — "
                        "upload in flight, will retry on profileUploaded";
            m_uploadPendingAfterInFlight = true;
            return;
        }

        m_profileUploadPending = false;
        m_uploadInFlight = true;
        double groupTemp;

        // Apply temperature override as delta offset (preserves per-frame differences)
        if (m_settings && m_settings->brew()->hasTemperatureOverride() && brewOverridesApply()) {
            Profile modifiedProfile = m_currentProfile;
            double overrideTemp = m_settings->brew()->temperatureOverride();
            modifiedProfile.setSteps(framesShiftedToTemperature(overrideTemp));
            modifiedProfile.setEspressoTemperature(overrideTemp);
            DIAG_DEBUG(PROFILES, "ProfileManager") << "Uploading profile with temperature override:" << overrideTemp
                     << "C (delta:" << (overrideTemp - m_currentProfile.espressoTemperature()) << "C)";
            m_device->uploadProfile(modifiedProfile);
            groupTemp = overrideTemp;
        } else {
            m_device->uploadProfile(m_currentProfile);
            groupTemp = m_currentProfile.espressoTemperature();
        }

        // groupTemp is what the machine heats to in Ready.
        if (m_settings) {
            // Resolved by SteamHeaterPolicy, never derived here: this upload can
            // land AFTER startSteamHeating() (deferred behind m_uploadInFlight),
            // so a rule that ignores the active recipe would turn a milk
            // recipe's heater back off. No policy: skip the write rather than
            // guess. Every production and test construction passes one.
            if (!m_steamHeaterPolicy) {
                DIAG_WARN(PROFILES, "ProfileManager") << "no steam heater policy — skipping the profile"
                              " upload's ShotSettings write rather than guessing a steam target";
                return;
            }
            sendShotSettings(*m_device, *m_settings->brew(),
                             m_steamHeaterPolicy->commandedTemperatureC(), groupTemp,
                             QStringLiteral("uploadCurrentProfile"));
            DIAG_DEBUG(PROFILES, "ProfileManager") << "Set group temp to" << groupTemp << "C for profile" << m_currentProfile.title();
        }
    } else if (m_profileUploadPending) {
        DIAG_DEBUG(PROFILES, "ProfileManager") << "uploadCurrentProfile: device not ready, keeping pending flag for later retry";
    }
}

ProfileManager::UploadState ProfileManager::uploadState() const {
    if (!m_device || !m_device->isConnected() || m_device->awaitingModel())
        return UploadState::NotConnected;
    return m_profileUploadPending ? UploadState::WaitingForMachine : UploadState::Sent;
}

void ProfileManager::clearOverridesReplacedByEdit(const Profile& before) {
    if (!m_settings)
        return;
    const auto differs = [](double a, double b) { return qAbs(a - b) > 0.001; };
    const QList<ProfileFrame>& steps = m_currentProfile.steps();
    const bool temperatureEdited = differs(m_currentProfile.espressoTemperature(), before.espressoTemperature())
        || !std::equal(steps.cbegin(), steps.cend(), before.steps().cbegin(), before.steps().cend(),
                       [&](const ProfileFrame& a, const ProfileFrame& b) { return !differs(a.temperature, b.temperature); });
    const bool weightEdited = differs(m_currentProfile.targetWeight(), before.targetWeight());
    if (temperatureEdited)
        m_settings->brew()->clearTemperatureOverride();
    if (weightEdited)
        m_settings->brew()->setBrewYieldOverride(0);
    if (temperatureEdited || weightEdited)
        ++m_brewLoadGeneration;
}

void ProfileManager::uploadProfile(const QVariantMap& profileData) {
    const Profile before = m_currentProfile;
    if (profileData.contains("title")) {
        m_currentProfile.setTitle(profileData["title"].toString());
    }
    // rebuild-profile-picker task 3.4: lets a user correct an inferred
    // beverage_type (profile-import-beverage-inference) from the editor.
    if (profileData.contains("beverage_type")) {
        m_currentProfile.setBeverageType(profileData["beverage_type"].toString());
    }
    if (profileData.contains("author")) {
        m_currentProfile.setAuthor(profileData["author"].toString());
    }
    if (profileData.contains("notes")) {
        m_currentProfile.setProfileNotes(profileData["notes"].toString());
    } else if (profileData.contains("profile_notes")) {
        m_currentProfile.setProfileNotes(profileData["profile_notes"].toString());
    }
    if (profileData.contains("espresso_temperature")) {
        const double temperatureC = profileData["espresso_temperature"].toDouble();
        // The machine brews the frames; without new ones the edit shifts those there are.
        if (!profileData.contains("steps"))
            m_currentProfile.setSteps(framesShiftedToTemperature(temperatureC));
        m_currentProfile.setEspressoTemperature(temperatureC);
    }
    if (profileData.contains("target_weight")) {
        m_currentProfile.setTargetWeight(profileData["target_weight"].toDouble());
    }
    if (profileData.contains("target_volume")) {
        m_currentProfile.setTargetVolume(profileData["target_volume"].toDouble());
    }
    if (profileData.contains("has_recommended_dose")) {
        m_currentProfile.setHasRecommendedDose(profileData["has_recommended_dose"].toBool());
    }
    if (profileData.contains("recommended_dose")) {
        m_currentProfile.setRecommendedDose(profileData["recommended_dose"].toDouble());
    }
    if (profileData.contains("tank_desired_water_temperature")) {
        m_currentProfile.setTankDesiredWaterTemperature(profileData["tank_desired_water_temperature"].toDouble());
    }
    if (profileData.contains("maximum_flow_range_advanced")) {
        m_currentProfile.setMaximumFlowRangeAdvanced(profileData["maximum_flow_range_advanced"].toDouble());
    }
    if (profileData.contains("maximum_pressure_range_advanced")) {
        m_currentProfile.setMaximumPressureRangeAdvanced(profileData["maximum_pressure_range_advanced"].toDouble());
    }
    if (profileData.contains("preinfuse_frame_count")) {
        m_currentProfile.setPreinfuseFrameCount(profileData["preinfuse_frame_count"].toInt());
    }

    // Built as a new list to avoid reference issues.
    if (profileData.contains("steps")) {
        QList<ProfileFrame> newSteps;
        QVariantList steps = profileData["steps"].toList();
        newSteps.reserve(steps.size());
        for (const QVariant& stepVar : steps) {
            QVariantMap step = stepVar.toMap();
            ProfileFrame frame;
            frame.name = step["name"].toString();
            frame.temperature = step["temperature"].toDouble();
            frame.sensor = step["sensor"].toString();
            frame.pump = step["pump"].toString();
            frame.transition = step["transition"].toString();
            frame.pressure = step["pressure"].toDouble();
            frame.flow = step["flow"].toDouble();
            frame.seconds = step["seconds"].toDouble();
            frame.volume = step["volume"].toDouble();
            frame.exitIf = step["exit_if"].toBool();
            frame.exitType = step["exit_type"].toString();
            frame.exitPressureOver = step["exit_pressure_over"].toDouble();
            frame.exitPressureUnder = step["exit_pressure_under"].toDouble();
            frame.exitFlowOver = step["exit_flow_over"].toDouble();
            frame.exitFlowUnder = step["exit_flow_under"].toDouble();
            frame.exitWeight = step["exit_weight"].toDouble();
            frame.popup = step["popup"].toString();
            frame.maxFlowOrPressure = step["max_flow_or_pressure"].toDouble();
            frame.maxFlowOrPressureRange = step["max_flow_or_pressure_range"].toDouble();
            newSteps.append(frame);
        }
        m_currentProfile.setSteps(newSteps);
    }

    clearOverridesReplacedByEdit(before);
    syncMachineStateToCurrentProfile();

    if (!m_profileModified) {
        m_profileModified = true;
        emit profileModifiedChanged();
    }

    // Save to temp file for persistence across restarts
    QString tempPath = profilesPath() + "/_current.json";
    if (!m_currentProfile.saveToFile(tempPath)) {
        DIAG_WARN(PROFILES, "ProfileManager") << "Failed to save modified profile to temp file:" << tempPath;
    }

    // The caller uploads, once its edits are done (#557).

    emit currentProfileChanged();
    emit targetWeightChanged();
}

bool ProfileManager::saveProfile(const QString& filename) {
    if (isCurrentProfileReadOnly()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "saveProfile: Cannot save read-only profile in place:" << filename;
        return false;
    }

    const bool success = persistUserProfile(filename, m_currentProfile);

    if (success) {
        if (m_settings) {
            bool wasBuiltIn = false;
            for (const ProfileInfo& info : m_allProfiles) {
                if (info.filename == m_baseProfileName && info.source == ProfileSource::BuiltIn) {
                    wasBuiltIn = true;
                    break;
                }
            }

            // The favorite now points at the user copy.
            if (wasBuiltIn && m_settings->app()->isFavoriteProfile(m_baseProfileName)) {
                m_settings->app()->updateFavoriteProfile(m_baseProfileName, filename, m_currentProfile.title());
            }
        }

        m_baseProfileName = filename;
        markProfileClean();
        refreshProfiles();

        if (m_currentProfile.mode() == Profile::Mode::FrameBased) {
            uploadCurrentProfile();
        }
    }
    return success;
}

bool ProfileManager::saveProfileAs(const QString& filename, const QString& title) {
    if (isBuiltInFilename(filename)) {
        DIAG_WARN(PROFILES, "ProfileManager") << "saveProfileAs: Cannot overwrite built-in profile filename:" << filename;
        return false;
    }

    QString oldFilename = m_baseProfileName;

    // A failed save must not rename the loaded profile. User copies are always editable.
    Profile copy = m_currentProfile;
    copy.setReadOnly(0);
    copy.setTitle(title);

    const bool success = persistUserProfile(filename, copy);

    if (success) {
        m_currentProfile.setReadOnly(0);
        m_currentProfile.setTitle(title);
        m_baseProfileName = filename;
        if (m_settings) {
            m_settings->app()->setCurrentProfile(filename);

            if (!oldFilename.isEmpty() && oldFilename != filename) {
                // True "Save As": the original favorite stays.
                m_settings->app()->addFavoriteProfile(title, filename);
            } else if (!oldFilename.isEmpty()) {
                m_settings->app()->updateFavoriteProfile(oldFilename, filename, title);
            } else {
                m_settings->app()->addFavoriteProfile(title, filename);
            }
        }
        markProfileClean();
        refreshProfiles();

        // Catches a previous upload that may not have completed.
        if (m_currentProfile.mode() == Profile::Mode::FrameBased) {
            uploadCurrentProfile();
        }

        emit currentProfileChanged();
    }
    return success;
}

bool ProfileManager::duplicateProfile(const QString& sourceFilename, const QString& newTitle) {
    QString newFilename = titleToFilename(newTitle);

    // titleToFilename transliterates accented Latin, then replaces remaining non-alphanumerics
    // with underscores. Only emoji/punctuation/symbol-only titles (no Unicode letters or digits)
    // reduce to an empty string; CJK and Cyrillic titles produce a non-empty Unicode filename.
    if (newFilename.isEmpty()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "duplicateProfile: title sanitises to empty filename:" << newTitle;
        return false;
    }

    if (isBuiltInFilename(newFilename)) {
        DIAG_WARN(PROFILES, "ProfileManager") << "duplicateProfile: Cannot use built-in profile filename:" << newFilename;
        return false;
    }

    if (filenameTaken(newFilename)) {
        DIAG_WARN(PROFILES, "ProfileManager") << "duplicateProfile: Profile already exists:" << newFilename;
        return false;
    }

    // Order mirrors loadProfile() so a user-edited copy of a built-in profile is
    // preferred over the pristine resource.
    QString jsonContent;

    // 1. ProfileStorage (SAF on Android)
    if (m_profileStorage && m_profileStorage->isConfigured()) {
        jsonContent = m_profileStorage->readProfile(sourceFilename);
    }

    if (jsonContent.isEmpty()) {
        QString userPath = userProfilesPath() + "/" + sourceFilename + ".json";
        QFile userFile(userPath);
        if (userFile.open(QIODevice::ReadOnly)) {
            jsonContent = QString::fromUtf8(userFile.readAll());
        }
    }

    if (jsonContent.isEmpty()) {
        QString downloadedPath = downloadedProfilesPath() + "/" + sourceFilename + ".json";
        QFile downloadedFile(downloadedPath);
        if (downloadedFile.open(QIODevice::ReadOnly)) {
            jsonContent = QString::fromUtf8(downloadedFile.readAll());
        }
    }

    if (jsonContent.isEmpty()) {
        QString builtInPath = ":/profiles/" + sourceFilename + ".json";
        QFile builtInFile(builtInPath);
        if (builtInFile.open(QIODevice::ReadOnly)) {
            jsonContent = QString::fromUtf8(builtInFile.readAll());
        }
    }

    if (jsonContent.isEmpty()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "duplicateProfile: Could not load source profile:" << sourceFilename;
        return false;
    }

    // Verify the JSON is well-formed before handing it to Profile::loadFromJsonString,
    // which returns a default-constructed Profile (title="Default") on parse failure —
    // so a checking-the-title guard alone would silently save a near-empty profile.
    QJsonParseError parseErr;
    QJsonDocument doc = QJsonDocument::fromJson(jsonContent.toUtf8(), &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "duplicateProfile: source JSON is malformed:" << parseErr.errorString();
        return false;
    }

    Profile duplicatedProfile = Profile::loadFromJsonString(jsonContent);

    // Editable even when duplicated from a built-in.
    duplicatedProfile.setTitle(newTitle);
    duplicatedProfile.setReadOnly(0);

    bool success = false;
    
    if (m_profileStorage && m_profileStorage->isConfigured()) {
        success = m_profileStorage->writeProfile(newFilename, duplicatedProfile.toJsonString());
        if (success) {
            DIAG_DEBUG(PROFILES, "ProfileManager") << "Duplicated profile to ProfileStorage:" << newFilename;
        }
    }

    if (!success) {
        QString path = userProfilesPath() + "/" + newFilename + ".json";
        success = duplicatedProfile.saveToFile(path);
        if (success) {
            DIAG_DEBUG(PROFILES, "ProfileManager") << "Duplicated profile to local file:" << path;
        } else {
            DIAG_WARN(PROFILES, "ProfileManager") << "Failed to save duplicated profile to:" << path;
        }
    }

    if (success) {
        refreshProfiles();
    }

    return success;
}

bool ProfileManager::renameProfile(const QString& filename, const QString& newTitle) {
    const QString trimmedTitle = newTitle.trimmed();
    if (trimmedTitle.isEmpty()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "renameProfile: empty title for" << filename;
        return false;
    }

    // Renaming changes only the title and keeps the filename (matching the
    // advanced editor's in-place rename), so all filename-keyed references stay
    // valid. Pure built-in profiles are read-only resources — refuse them here
    // and gate the menu item to non-built-in profiles, like Delete.
    ProfileSource source = ProfileSource::BuiltIn;
    bool found = false;
    for (const ProfileInfo& info : m_allProfiles) {
        if (info.filename == filename) {
            source = info.source;
            found = true;
            break;
        }
    }
    if (!found) {
        DIAG_WARN(PROFILES, "ProfileManager") << "renameProfile: unknown profile" << filename;
        return false;
    }
    if (source == ProfileSource::BuiltIn) {
        DIAG_WARN(PROFILES, "ProfileManager") << "renameProfile: cannot rename built-in profile" << filename;
        return false;
    }

    // Mirrors loadProfile()'s order.
    QString jsonContent;
    QString localPath;
    if (m_profileStorage && m_profileStorage->isConfigured()) {
        jsonContent = m_profileStorage->readProfile(filename);
    }
    if (jsonContent.isEmpty()) {
        QFile userFile(userProfilesPath() + "/" + filename + ".json");
        if (userFile.open(QIODevice::ReadOnly)) {
            jsonContent = QString::fromUtf8(userFile.readAll());
            localPath = userFile.fileName();
        }
    }
    if (jsonContent.isEmpty()) {
        QFile downloadedFile(downloadedProfilesPath() + "/" + filename + ".json");
        if (downloadedFile.open(QIODevice::ReadOnly)) {
            jsonContent = QString::fromUtf8(downloadedFile.readAll());
            localPath = downloadedFile.fileName();
        }
    }
    if (jsonContent.isEmpty()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "renameProfile: could not load profile" << filename;
        return false;
    }

    // Profile::loadFromJsonString returns a default profile on parse failure, so
    // verify the JSON is well-formed before trusting it (matches duplicateProfile).
    QJsonParseError parseErr;
    QJsonDocument doc = QJsonDocument::fromJson(jsonContent.toUtf8(), &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        DIAG_WARN(PROFILES, "ProfileManager") << "renameProfile: malformed JSON for" << filename
                   << parseErr.errorString();
        return false;
    }

    Profile renamed = Profile::loadFromJsonString(jsonContent);
    renamed.setTitle(trimmedTitle);

    // Rename a locally loaded profile in place. Writing a downloaded profile
    // through ProfileStorage would create a second file and leave its old title.
    const bool success = !localPath.isEmpty()
        ? renamed.saveToFile(localPath)
        : m_profileStorage && m_profileStorage->isConfigured()
            && m_profileStorage->writeProfile(filename, renamed.toJsonString());
    if (!success) {
        DIAG_WARN(PROFILES, "ProfileManager") << "renameProfile: failed to write" << filename;
        return false;
    }

    // Favorites store the display title too. The JSON is already written, so
    // log a sync miss rather than swallow it (near-unreachable after the guard).
    if (m_settings && m_settings->app()->isFavoriteProfile(filename)) {
        if (!m_settings->app()->updateFavoriteProfile(filename, filename, trimmedTitle)) {
            DIAG_WARN(PROFILES, "ProfileManager") << "renameProfile: favorite title sync failed for" << filename;
        }
        // profile-favorites-order: alpha mode re-sorts on rename (the title it
        // sorts by just changed); a no-op under usage/custom.
        resortFavorites();
    }

    if (m_baseProfileName == filename) {
        m_currentProfile.setTitle(trimmedTitle);
        emit currentProfileChanged();
    }

    refreshProfiles();
    return true;
}

// === Favorites: usage, order, toggle (profile-favorites-order, profile-usage-history) ==

void ProfileManager::setProfileUsage(const QVariantMap& usage) {
    m_profileUsage = usage;
    emit profileUsageChanged();
    // usage mode: the picker's Recently-used sort re-derives from m_profileUsage
    // on every read (no stored order to fix up); the FAVORITES order is the
    // only stored list this refresh needs to rewrite.
    resortFavorites();
}

bool ProfileManager::toggleFavoriteProfile(const QString& filename) {
    if (!m_settings)
        return false;

    if (m_settings->app()->isFavoriteProfile(filename)) {
        const int idx = m_settings->app()->findFavoriteIndexByFilename(filename);
        if (idx >= 0)
            m_settings->app()->removeFavoriteProfile(idx);
        return false;
    }

    QString title = filename;
    for (const ProfileInfo& info : m_allProfiles) {
        if (info.filename == filename) { title = info.title; break; }
    }
    m_settings->app()->addFavoriteProfile(title, filename);
    // profile-favorites-order: alpha mode re-sorts on add; a no-op under usage/custom.
    resortFavorites();
    return true;
}

void ProfileManager::resortFavorites() {
    if (!m_settings)
        return;

    const QString mode = m_settings->app()->favoriteProfileOrder();
    if (mode == QLatin1String("custom"))
        return;

    QVariantList favorites = m_settings->app()->favoriteProfiles();
    if (favorites.size() < 2)
        return;

    // The stored index is POSITIONAL; remember which profile it names so the
    // selection can follow it through the reorder (profile-favorites-order:
    // "The selected-favorite index SHALL keep pointing at the same profile").
    const int selectedIndex = m_settings->app()->selectedFavoriteProfile();
    const QString selectedFilename =
        (selectedIndex >= 0 && selectedIndex < favorites.size())
            ? favorites.at(selectedIndex).toMap().value(QStringLiteral("filename")).toString()
            : QString();

    if (mode == QLatin1String("alpha")) {
        std::sort(favorites.begin(), favorites.end(), [](const QVariant& a, const QVariant& b) {
            return QString::localeAwareCompare(
                       a.toMap().value(QStringLiteral("name")).toString(),
                       b.toMap().value(QStringLiteral("name")).toString()) < 0;
        });
    } else {  // "usage"
        std::sort(favorites.begin(), favorites.end(), [this](const QVariant& a, const QVariant& b) {
            const QString titleA = a.toMap().value(QStringLiteral("name")).toString();
            const QString titleB = b.toMap().value(QStringLiteral("name")).toString();
            const QVariantMap usageA = m_profileUsage.value(titleA).toMap();
            const QVariantMap usageB = m_profileUsage.value(titleB).toMap();
            const bool usedA = m_profileUsage.contains(titleA);
            const bool usedB = m_profileUsage.contains(titleB);
            if (usedA != usedB)
                return usedA;  // used favorites rank before never-used ones
            if (usedA && usedB) {
                const qint64 tsA = usageA.value(QStringLiteral("lastTimestamp")).toLongLong();
                const qint64 tsB = usageB.value(QStringLiteral("lastTimestamp")).toLongLong();
                if (tsA != tsB)
                    return tsA > tsB;
            }
            return QString::localeAwareCompare(titleA, titleB) < 0;
        });
    }

    QStringList orderedFilenames;
    orderedFilenames.reserve(favorites.size());
    for (const QVariant& fav : favorites)
        orderedFilenames << fav.toMap().value(QStringLiteral("filename")).toString();
    m_settings->app()->setFavoritesOrder(orderedFilenames);

    if (!selectedFilename.isEmpty()) {
        const int newIndex = m_settings->app()->findFavoriteIndexByFilename(selectedFilename);
        if (newIndex >= 0 && newIndex != selectedIndex)
            m_settings->app()->setSelectedFavoriteProfile(newIndex);
    }
}

// === Profile editing (params/frame) ===

void ProfileManager::uploadProfileFromParams(const QVariantMap& profileParams) {
    const Profile before = m_currentProfile;
    QStringList issues;
    const bool refusedFrameRegen = ProfileEditModel::applyParams(m_currentProfile, profileParams, &issues);
    if (!issues.isEmpty())
        DIAG_WARN(PROFILES, "ProfileManager") << "ProfileParams validation issues:" << issues.join("; ");
    if (refusedFrameRegen)
        DIAG_WARN(PROFILES, "ProfileManager") << "uploadProfileFromParams:" << m_currentProfile.title()
            << "has" << m_currentProfile.steps().size()
            << "frames, which its editor cannot read — keeping them rather than regenerating from parameters";

    clearOverridesReplacedByEdit(before);

    // So SAW/volume checks use the edited stop targets.
    syncMachineStateToCurrentProfile();

    if (!m_profileModified) {
        m_profileModified = true;
        emit profileModifiedChanged();
    }
    emit currentProfileChanged();
    emit targetWeightChanged();

    // The caller uploads, as in uploadProfile() (#557).

    DIAG_DEBUG(PROFILES, "ProfileManager") << "Params profile updated with" << m_currentProfile.steps().size() << "frames (BLE upload deferred)";
}

ProfileManager::WriteBack ProfileManager::writeProfileBackIfLossless(
    const QString& resolvedName, const QString& filePath, bool preferStorage,
    const Profile& profile, const QString& excludedKey, QStringList* parityOut)
{
    const bool toStorage = preferStorage && m_profileStorage
                           && m_profileStorage->isConfigured()
                           && m_profileStorage->profileExists(resolvedName);
    const bool toFile = !filePath.isEmpty() && !filePath.startsWith(QLatin1Char(':'));
    if (!toStorage && !toFile)
        return WriteBack::NotWritable;

    // Read from the destination, never from "wherever we happened to have a path".
    QString beforeJson;
    if (toStorage) {
        beforeJson = m_profileStorage->readProfile(resolvedName);
    } else {
        QFile before(filePath);
        if (before.open(QIODevice::ReadOnly))
            beforeJson = QString::fromUtf8(before.readAll());
    }

    // An unreadable destination is a refusal, or a transient SAF read error would
    // switch the audit off for exactly the old files that carry foreign keys.
    if (beforeJson.isEmpty()) {
        if (parityOut)
            *parityOut = QStringList{QStringLiteral("could not read the stored copy to compare against")};
        return WriteBack::Refused;
    }

    QJsonObject wasOnDisk = QJsonDocument::fromJson(beforeJson.toUtf8()).object();
    QJsonObject willWrite = profile.toJsonObject();
    if (!excludedKey.isEmpty()) {
        wasOnDisk.remove(excludedKey);
        willWrite.remove(excludedKey);
    }
    const QStringList parity = Profile::jsonParityErrors(wasOnDisk, willWrite);
    if (!parity.isEmpty()) {
        if (parityOut) *parityOut = parity;
        return WriteBack::Refused;
    }

    const bool ok = toStorage
        ? m_profileStorage->writeProfile(resolvedName, profile.toJsonString())
        : profile.saveToFile(filePath);   // QSaveFile: atomic, checks write + commit
    return ok ? WriteBack::Written : WriteBack::Failed;
}

void ProfileManager::setCurrentProfileRecommendedDose(double doseG) {
    // 0 CLEARS the recommendation: a zero-gram recommendation would reach
    // dialing_get_context, the AI advisor and ratio arithmetic, and the .tcl
    // importer reads de1app's 0 as "not set" (Profile::loadFromTclString).
    if (doseG <= 0.0) {
        m_currentProfile.setHasRecommendedDose(false);
    } else {
        m_currentProfile.setRecommendedDose(qMin(doseG, 100.0));
        m_currentProfile.setHasRecommendedDose(true);
    }
    m_profileModified = true;
    emit currentProfileChanged();
    emit profileModifiedChanged();
}

QVariantMap ProfileManager::getOrConvertProfileParams() {
    return ProfileEditModel::paramsForProfile(m_currentProfile);
}

void ProfileManager::createNewDFlowProfile(const QString& title) {
    createNewProfileWithEditorType(EditorType::DFlow, title);
}

void ProfileManager::createNewAFlowProfile(const QString& title) {
    createNewProfileWithEditorType(EditorType::AFlow, title);
}

void ProfileManager::createNewPressureProfile(const QString& title) {
    createNewProfileWithEditorType(EditorType::Pressure, title);
}

void ProfileManager::createNewFlowProfile(const QString& title) {
    createNewProfileWithEditorType(EditorType::Flow, title);
}

void ProfileManager::createNewProfileWithEditorType(EditorType type, const QString& title) {
    ProfileParams params;
    params.editorType = type;
    params.applyEditorDefaults();
    params.clamp();

    setCurrentProfile(ProfileGenerator::createProfile(params, title),
                      QStringLiteral("createNewProfileWithEditorType"));
    m_baseProfileName = "";
    m_profileModified = true;

    if (m_settings) {
        m_settings->app()->setSelectedFavoriteProfile(-1);
        m_settings->brew()->clearAllBrewOverrides();
        ++m_brewLoadGeneration;
    }
    syncMachineStateToCurrentProfile();

    emit currentProfileChanged();
    emit profileModifiedChanged();
    emit targetWeightChanged();
    emit profilesChanged();

    uploadCurrentProfile();
    DIAG_DEBUG(PROFILES, "ProfileManager") << "Created new" << editorTypeToString(type) << "profile:" << title;
}

void ProfileManager::createNewProfile(const QString& title) {
    // Built locally and handed over, because setCurrentProfile() owns the assignment —
    // and its cap matters here: the default frame is a PRESSURE frame with no limiter.
    Profile profile;
    profile.setTitle(title);
    profile.setAuthor("");
    profile.setProfileNotes("");
    profile.setBeverageType("espresso");
    profile.setProfileType("settings_2c");
    profile.setTargetWeight(36.0);
    profile.setTargetVolume(0.0);
    profile.setEspressoTemperature(93.0);

    ProfileFrame defaultFrame;
    defaultFrame.name = "Extraction";
    defaultFrame.temperature = 93.0;
    defaultFrame.sensor = "coffee";
    defaultFrame.pump = "pressure";
    defaultFrame.transition = "fast";
    defaultFrame.pressure = 9.0;
    defaultFrame.flow = 2.0;
    defaultFrame.seconds = 60.0;
    defaultFrame.volume = 0;
    defaultFrame.exitIf = false;
    if (!profile.addStep(defaultFrame)) {
        DIAG_WARN(PROFILES, "ProfileManager") << "createNewBlankProfile: failed to add default frame";
    }
    setCurrentProfile(std::move(profile), QStringLiteral("createNewProfile"));

    m_baseProfileName = "";
    m_profileModified = true;

    if (m_settings) {
        m_settings->app()->setSelectedFavoriteProfile(-1);
        m_settings->brew()->clearAllBrewOverrides();
        ++m_brewLoadGeneration;
    }
    syncMachineStateToCurrentProfile();

    emit currentProfileChanged();
    emit profileModifiedChanged();
    emit targetWeightChanged();

    uploadCurrentProfile();
    DIAG_DEBUG(PROFILES, "ProfileManager") << "Created new blank profile:" << title;
}


// === Frame operations (advanced editor) ===

void ProfileManager::addFrame(int afterIndex) {
    if (!ProfileEditModel::addFrame(m_currentProfile, afterIndex)) {
        DIAG_WARN(PROFILES, "ProfileManager") << "Cannot add frame: maximum or insertion limit reached";
        return;
    }
    if (!m_profileModified) { m_profileModified = true; emit profileModifiedChanged(); }
    emit currentProfileChanged();
    uploadCurrentProfile();
}

void ProfileManager::deleteFrame(int index) {
    if (!ProfileEditModel::deleteFrame(m_currentProfile, index)) {
        if (index >= 0 && static_cast<qsizetype>(index) < m_currentProfile.steps().size()
            && m_currentProfile.steps().size() <= 1) {
            DIAG_WARN(PROFILES, "ProfileManager") << "Cannot delete the last frame";
        } else {
            DIAG_WARN(PROFILES, "ProfileManager") << "Cannot delete frame: invalid index" << index;
        }
        return;
    }
    if (!m_profileModified) { m_profileModified = true; emit profileModifiedChanged(); }
    emit currentProfileChanged();
    uploadCurrentProfile();
}

void ProfileManager::moveFrameUp(int index) {
    if (!ProfileEditModel::moveFrame(m_currentProfile, index, -1)) return;
    if (!m_profileModified) { m_profileModified = true; emit profileModifiedChanged(); }
    emit currentProfileChanged();
    uploadCurrentProfile();
}

void ProfileManager::moveFrameDown(int index) {
    if (!ProfileEditModel::moveFrame(m_currentProfile, index, 1)) return;
    if (!m_profileModified) { m_profileModified = true; emit profileModifiedChanged(); }
    emit currentProfileChanged();
    uploadCurrentProfile();
}

void ProfileManager::duplicateFrame(int index) {
    if (!ProfileEditModel::duplicateFrame(m_currentProfile, index)) {
        DIAG_WARN(PROFILES, "ProfileManager") << "Cannot duplicate frame: invalid index or frame limit" << index;
        return;
    }
    if (!m_profileModified) { m_profileModified = true; emit profileModifiedChanged(); }
    emit currentProfileChanged();
    uploadCurrentProfile();
}

void ProfileManager::setFrameProperty(int index, const QString& property, const QVariant& value) {
    if (!ProfileEditModel::setFrameProperty(m_currentProfile, index, property, value)) {
        DIAG_WARN(PROFILES, "ProfileManager") << "setFrameProperty: invalid index or unknown property" << index << property;
        return;
    }
    if (!m_profileModified) { m_profileModified = true; emit profileModifiedChanged(); }
    emit currentProfileChanged();
    uploadCurrentProfile();
}

QVariantMap ProfileManager::getFrameAt(int index) const {
    return ProfileEditModel::frameAt(m_currentProfile, index);
}

int ProfileManager::frameCount() const {
    return static_cast<int>(m_currentProfile.steps().size());
}



// === Flow calibration ===

void ProfileManager::applyFlowCalibration() {
    if (!m_device || !m_device->isConnected() || !m_settings) return;

    double multiplier = m_settings->calibration()->effectiveFlowCalibration(m_baseProfileName);
    m_device->setFlowCalibrationMultiplier(multiplier);
}


// === Private helpers ===

void ProfileManager::setCurrentProfile(Profile profile, const QString& context) {
    const int capped = profile.applyDefaultPressureFlowLimit();
    m_currentProfile = std::move(profile);
    if (capped <= 0) return;
    // INFO: this changes how the shot pours and can reach the user's file on a
    // later save, so it belongs in the log a user reads.
    DIAG_INFO(PROFILES, "ProfileManager") << context << "- capped" << capped
            << "unlimited pressure step(s) in" << m_currentProfile.title()
            << "at" << Profile::kDefaultPressureFlowLimit
            << "mL/s (de1app default; not written to disk unless the profile is saved)";
}

void ProfileManager::syncMachineStateToCurrentProfile() {
    if (!m_machineState || m_shotLatched) return;
    m_machineState->setTargetWeight(targetWeight());
    m_machineState->setTargetVolume(m_currentProfile.targetVolume());
    m_machineState->setProfileType(m_currentProfile.profileType());
}

void ProfileManager::loadDefaultProfile() {
    setCurrentProfile(Profile::loadFromFile(QStringLiteral(":/profiles/default.json")),
                      QStringLiteral("loadDefaultProfile"));
    if (m_settings) {
        m_settings->app()->setSelectedFavoriteProfile(-1);
    }
    resetBrewOverridesForLoadedProfile(m_baseProfileName);
}

QString ProfileManager::profilesPath() const {
    QString path = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    path += "/profiles";

    QDir dir(path);
    if (!dir.exists()) {
        dir.mkpath(".");
    }

    return path;
}

QString ProfileManager::userProfilesPath() const {
    QString path = profilesPath() + "/user";
    QDir dir(path);
    if (!dir.exists()) {
        dir.mkpath(".");
    }
    return path;
}

QString ProfileManager::downloadedProfilesPath() const {
    QString path = profilesPath() + "/downloaded";
    QDir dir(path);
    if (!dir.exists()) {
        dir.mkpath(".");
    }
    return path;
}

double ProfileManager::getGroupTemperature() const {
    if (m_settings && m_settings->brew()->hasTemperatureOverride() && brewOverridesApply()) {
        return m_settings->brew()->temperatureOverride();
    }
    return m_currentProfile.espressoTemperature();
}

QList<ProfileFrame> ProfileManager::framesShiftedToTemperature(double targetTemp) const {
    const double delta = targetTemp - m_currentProfile.espressoTemperature();
    QList<ProfileFrame> steps = m_currentProfile.steps();
    for (int i = 0; i < steps.size(); ++i)
        steps[i].temperature += delta;
    return steps;
}

bool ProfileManager::applyTemperatureToProfile(double newTemperature) {
    // Bake the brew temperature into the profile using the SAME anchor as the
    // live-brew override path (espressoTemperature), so saving and brewing agree.
    m_currentProfile.setSteps(framesShiftedToTemperature(newTemperature));
    m_currentProfile.setEspressoTemperature(newTemperature);
    emit currentProfileChanged();
    // Clear the now-redundant override BEFORE re-uploading, or
    // uploadCurrentProfile would apply it as a second delta.
    if (m_settings && m_settings->brew()->hasTemperatureOverride()) {
        m_settings->brew()->clearTemperatureOverride();
    }
    uploadCurrentProfile();
    const bool saved = !m_baseProfileName.isEmpty() && saveProfile(m_baseProfileName);
    if (!saved && !m_profileModified) {
        // Unsaved, it must read as modified or the next load drops it silently.
        m_profileModified = true;
        emit profileModifiedChanged();
    }
    return saved;
}

QString ProfileManager::temperatureDisplay(double anchorTemp, bool hasOverride,
                                           double overrideTemp,
                                           double baselineShiftC) const {
    QVector<double> temps;
    temps.reserve(static_cast<qsizetype>(m_currentProfile.steps().size()));
    for (const ProfileFrame& f : m_currentProfile.steps())
        temps.append(f.temperature);
    const bool fahrenheit = m_settings && m_settings->app()
        && m_settings->app()->temperatureUnit() == QLatin1String("fahrenheit");
    return TemperatureDisplay::format(temps, anchorTemp, hasOverride, overrideTemp, fahrenheit, baselineShiftC);
}

QString ProfileManager::temperatureDisplayForSteps(const QVariantList& stepTempsC,
                                                   double anchorTemp, bool hasOverride,
                                                   double overrideTemp,
                                                   double baselineShiftC) const {
    const bool fahrenheit = m_settings && m_settings->app()
        && m_settings->app()->temperatureUnit() == QLatin1String("fahrenheit");
    return TemperatureDisplay::formatForSteps(stepTempsC, anchorTemp, hasOverride,
                                              overrideTemp, fahrenheit, baselineShiftC);
}

void ProfileManager::ensureProfileFolders() {
    QDir().mkpath(profilesPath() + QStringLiteral("/user"));
    QDir().mkpath(profilesPath() + QStringLiteral("/downloaded"));
}


