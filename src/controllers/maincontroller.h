#pragma once

#include "recipeapplyqueue.h"
#include "history/shotwaterjoin.h"

#include <QHash>
#include <QSet>
#include <QObject>
#include <QVariantList>
#include <QMap>
#include <QQueue>
#include <QTimer>
#include <optional>
#include "profilemanager.h"
#include "preparationcontroller.h"
#include "steampageeditor.h"
#include "steamheaterpolicy.h"
#include "recipeselectionmodel.h"
#include "recipewiringcontroller.h"
#include "core/logcollapse.h"
#include "core/steamstopstate.h"
#include "core/yieldspec.h"
#include "core/brewbaseline.h"
#include "core/shotreviewbaseline.h"
#include "../profile/profile.h"
#include "../network/visualizeruploader.h"
#include "../network/visualizerimporter.h"
#include "../network/visualizershotsync.h"
#include "../network/decentaccount.h"
#include "../network/decentshotuploader.h"
#include "../network/shotuploads.h"
#include "../network/beanbaseclient.h"
#include "../network/communitysettingsclient.h"
#include "../ai/aimanager.h"
#include "../ai/livesteamcoach.h"
#include "../models/shotdatamodel.h"
#include "../models/steamdatamodel.h"
#include "../machine/steamhealthtracker.h"
#include "../history/shothistorystorage.h"
#include "../history/coffeebagstorage.h"
#include "../history/equipmentstorage.h"
#include "../history/recipestorage.h"
#include "../history/shotimporter.h"
#include "../profile/profileconverter.h"
#include "../profile/profileimporter.h"
#include "../models/shotcomparisonmodel.h"
#include "../network/shotserver.h"
#include "../network/shotreporter.h"
// A full include, not a forward declaration: `Q_PROPERTY(MqttClient* mqttClient ...)`
// needs the complete type, and Q_DECLARE_OPAQUE_POINTER would strip the members
// SettingsHomeAutomationTab.qml reads at 8 sites, failing at RUNTIME rather than
// compile time. (mqttclient.h forward-declares its Qt MQTT types, so no MQTT header
// leaks.) Cost: touching mqttclient.h rebuilds 26 objects.
#include "../network/mqttclient.h"
#include "../core/updatechecker.h"
#include "../core/hdsfirmwareupdatecontroller.h"
#include "../core/firmwareassetcache.h"
#include "firmwareupdater.h"
#include "../core/datamigrationclient.h"
#include "../core/databasebackupmanager.h"


class DiFluidFirmwareUpdateController;
class QNetworkAccessManager;
class Settings;
class DE1Device;
class MachineState;
class BLEManager;
class FlowScale;
class ProfileStorage;
class ShotDebugLogger;
class LocationProvider;
class ShotTimingController;
class RecipeWaterController;
class TranslationManager;
class ScaleDeviceProxy;
class SteamAutoFlushController;
class DrinkSequenceController;
struct ShotSample;

class MainController : public QObject,
                       private DialPort,
                       private RecipeStorePort,
                       private LiveStatePort,
                       private SideEffectPort {
    Q_OBJECT
    Q_PROPERTY(PreparationState* preparation READ preparation CONSTANT FINAL)

    // Registered to QML by MainControllerForeign (core/contextsingletons_qml.h), not by macros
    // on this class; that puts the type in Decenza.qmltypes, where qmllint, qmlcachegen and the
    // language server can see it. Direct QML_SINGLETON is unsafe: Qt tests
    // is_default_constructible BEFORE it looks for a create() factory (QTBUG-119369;
    // qqmlprivate.h:195-198), so a defaulted constructor parameter silently gets `new T`. See
    // docs/CLAUDE_MD/QML_GOTCHAS.md.
    //
    // A class registered directly needs a complete type for every pointer parameter of its
    // Q_INVOKABLE/signal/slot signatures, because moc builds a metatype for each. That forced
    // real #includes into visualizeruploader.h, and defers ShotDataModel/SteamDataModel (their
    // registerFastSeries would drag <QQuickItem> into every consumer of this header).

    // Non-profile QML properties (profile properties are on ProfileManager)
    //
    // FINAL is load-bearing on any property used as a lookup BASE: without it qmlcachegen
    // degrades the read to `var` (qqmljsshadowcheck.cpp:203-205) and the next lookup off it fails
    // with "Cannot use shadowable base type for further lookups" (:248); FINAL makes it
    // NotShadowable (:197-198). The scalar leaves (currentFrameName, filteredGoalPressure, …) are
    // non-final only because no QML chains off them today; a binding like
    // `MainController.currentFrameName.length` would need FINAL too.
    Q_PROPERTY(VisualizerUploader* visualizer READ visualizer CONSTANT FINAL)
    Q_PROPERTY(VisualizerShotSync* visualizerSync READ visualizerSync CONSTANT FINAL)
    Q_PROPERTY(VisualizerImporter* visualizerImporter READ visualizerImporter CONSTANT FINAL)
    Q_PROPERTY(DecentAccount* decentAccount READ decentAccount CONSTANT FINAL)
    Q_PROPERTY(DecentShotUploader* decentUploader READ decentUploader CONSTANT FINAL)
    Q_PROPERTY(ShotUploads* shotUploads READ shotUploads CONSTANT FINAL)
    Q_PROPERTY(BeanBaseClient* beanbase READ beanbase CONSTANT FINAL)
    Q_PROPERTY(CommunitySettingsClient* communitySettings READ communitySettings CONSTANT FINAL)
    Q_PROPERTY(AIManager* aiManager READ aiManager CONSTANT FINAL)
    Q_PROPERTY(LiveSteamCoach* liveSteamCoach READ liveSteamCoach CONSTANT FINAL)
    Q_PROPERTY(ShotDataModel* shotDataModel READ shotDataModel CONSTANT FINAL)
    Q_PROPERTY(SteamDataModel* steamDataModel READ steamDataModel CONSTANT FINAL)
    Q_PROPERTY(SteamHealthTracker* steamHealthTracker READ steamHealthTracker CONSTANT FINAL)
    Q_PROPERTY(QString currentFrameName READ currentFrameName NOTIFY frameChanged)
    Q_PROPERTY(double filteredGoalPressure READ filteredGoalPressure NOTIFY goalsChanged)
    Q_PROPERTY(double filteredGoalFlow READ filteredGoalFlow NOTIFY goalsChanged)
    Q_PROPERTY(ShotHistoryStorage* shotHistory READ shotHistory CONSTANT FINAL)
    Q_PROPERTY(CoffeeBagStorage* bagStorage READ bagStorage CONSTANT FINAL)
    Q_PROPERTY(EquipmentStorage* equipmentStorage READ equipmentStorage CONSTANT FINAL)
    Q_PROPERTY(RecipeStorage* recipeStorage READ recipeStorage CONSTANT FINAL)
    // The active recipe's full row (empty map = none); the id lives in
    // Settings.dye.activeRecipeId.
    Q_PROPERTY(QVariantMap activeRecipe READ activeRecipe NOTIFY activeRecipeChanged)
    Q_PROPERTY(double activeRecipeTempOffsetC READ activeRecipeTempOffsetC NOTIFY activeRecipeChanged)

    // Recipe-aware brew baseline (recipe-baseline-not-override, #1485): with a
    // recipe active, ITS yield/temp are the baseline, not overrides of the
    // profile. Ladders in core/brewbaseline.h; *IsRealOverride is true only for a
    // deviation FROM that baseline.
    Q_PROPERTY(double activeBaselineTemperatureC READ activeBaselineTemperatureC NOTIFY brewBaselineChanged)
    Q_PROPERTY(double activeBaselineYieldG READ activeBaselineYieldG NOTIFY brewBaselineChanged)
    // The yield baseline as a {value, mode} spec (add-yield-ratio-anchor): the
    // recipe's, else the bag's, else the profile's target_weight ("absolute").
    // activeBaselineYieldG is it resolved to grams through the current dose.
    Q_PROPERTY(double activeBaselineYieldValue READ activeBaselineYieldValue NOTIFY brewBaselineChanged)
    Q_PROPERTY(QString activeBaselineYieldMode READ activeBaselineYieldMode NOTIFY brewBaselineChanged)
    Q_PROPERTY(bool temperatureIsRealOverride READ temperatureIsRealOverride NOTIFY brewBaselineChanged)
    Q_PROPERTY(bool yieldIsRealOverride READ yieldIsRealOverride NOTIFY brewBaselineChanged)
    // The rung the yield baseline came from ("recipe" | "bag" | "profile"), and
    // the store Update Recipe / Update Bag writes ("recipe" | "bag" | "").
    Q_PROPERTY(QString activeBaselineYieldSource READ activeBaselineYieldSource NOTIFY brewBaselineChanged)
    Q_PROPERTY(QString yieldPersistTarget READ yieldPersistTarget NOTIFY brewBaselineChanged)
    // The recipe SELECTED in a pill row, set synchronously by activateRecipe() so
    // "select then start" works before the async activation echoes back through
    // Settings.dye.activeRecipeId; a failed or external deactivation rolls it back.
    // -1 = none. Under interleaved activations it tracks the last-COMPLETED one,
    // but always re-converges to activeRecipeId.
    Q_PROPERTY(qint64 selectedRecipeId READ selectedRecipeId NOTIFY selectedRecipeIdChanged)
    Q_PROPERTY(ShotImporter* shotImporter READ shotImporter CONSTANT FINAL)
    Q_PROPERTY(ProfileConverter* profileConverter READ profileConverter CONSTANT FINAL)
    Q_PROPERTY(ProfileImporter* profileImporter READ profileImporter CONSTANT FINAL)
    Q_PROPERTY(ShotComparisonModel* shotComparison READ shotComparison CONSTANT FINAL)
    Q_PROPERTY(ShotServer* shotServer READ shotServer CONSTANT FINAL)
    Q_PROPERTY(MqttClient* mqttClient READ mqttClient CONSTANT FINAL)
    Q_PROPERTY(UpdateChecker* updateChecker READ updateChecker CONSTANT FINAL)
    Q_PROPERTY(HdsFirmwareUpdateController* hdsFirmwareUpdate READ hdsFirmwareUpdate CONSTANT FINAL)
    Q_PROPERTY(FirmwareUpdater* firmwareUpdater READ firmwareUpdater CONSTANT FINAL)
    Q_PROPERTY(ShotReporter* shotReporter READ shotReporter CONSTANT FINAL)
    Q_PROPERTY(DataMigrationClient* dataMigration READ dataMigration CONSTANT FINAL)
    Q_PROPERTY(DatabaseBackupManager* backupManager READ backupManager CONSTANT FINAL)
    Q_PROPERTY(qint64 lastSavedShotId READ lastSavedShotId NOTIFY lastSavedShotIdChanged)
    Q_PROPERTY(qint64 espressoOperationId READ espressoOperationId
               NOTIFY espressoOperationIdChanged FINAL)
    Q_PROPERTY(bool sawSettling READ isSawSettling NOTIFY sawSettlingChanged)

    // Whether the heater is COMMANDED on. Never infer it from
    // DE1Device.steamTemperature: that is the MEASURED boiler
    // temperature, which keeps reporting 140, 130, 120 … for many minutes after
    // the heater is switched off.
    Q_PROPERTY(bool steamHeaterOn READ steamHeaterOn NOTIFY steamHeaterStateChanged)
    Q_PROPERTY(double steamAutoFlushCountdown READ steamAutoFlushCountdown
               NOTIFY steamAutoFlushCountdownChanged FINAL)
    Q_PROPERTY(bool steamSoftStopped READ steamSoftStopped NOTIFY steamSoftStoppedChanged FINAL)
    // A DrinkSequenceController::Step.
    Q_PROPERTY(int pendingDrinkStep READ pendingDrinkStep NOTIFY pendingDrinkStepChanged FINAL)
    // True from arming until the second step ends, or is skipped, dropped or
    // refused; the drink stays on screen meanwhile.
    Q_PROPERTY(bool drinkSequenceActive READ drinkSequenceActive NOTIFY drinkSequenceActiveChanged FINAL)

public:
    explicit MainController(QNetworkAccessManager* networkManager,
                           Settings* settings, DE1Device* device,
                           MachineState* machineState, ShotDataModel* shotDataModel,
                           ProfileStorage* profileStorage = nullptr,
                           QObject* parent = nullptr);

    ProfileManager* profileManager() const { return m_profileManager; }
    // THE steam-target derivation. Anything that needs to know whether the
    // steam heater should be warm asks this, and never re-derives it.
    SteamHeaterPolicy* steamHeaterPolicy() const { return m_steamHeaterPolicy; }
    bool steamHeaterOn() const { return m_steamHeaterPolicy && m_steamHeaterPolicy->resolve().on; }
    double steamAutoFlushCountdown() const;
    bool steamSoftStopped() const { return m_steamStopState.softStopped(); }
    int pendingDrinkStep() const;
    bool drinkSequenceActive() const;
    void skipPendingDrinkStep();

    // Non-profile accessors
    double filteredGoalPressure() const { return m_filteredGoalPressure; }
    double filteredGoalFlow() const { return m_filteredGoalFlow; }
    VisualizerUploader* visualizer() const { return m_visualizer; }
    VisualizerShotSync* visualizerSync() const { return m_visualizerSync; }
    VisualizerImporter* visualizerImporter() const { return m_visualizerImporter; }
    DecentAccount* decentAccount() const { return m_decentAccount; }
    DecentShotUploader* decentUploader() const { return m_decentUploader; }
    ShotUploads* shotUploads() const { return m_shotUploads; }
    DE1Device* de1Device() const { return m_device; }
    BeanBaseClient* beanbase() const { return m_beanbase; }
    CommunitySettingsClient* communitySettings() const { return m_communitySettings; }
    ProfileStorage* profileStorage() const { return m_profileStorage; }
    AIManager* aiManager() const { return m_aiManager; }
    LiveSteamCoach* liveSteamCoach() const { return m_liveSteamCoach; }
    void setTranslationManager(TranslationManager* tm) {
        if (m_liveSteamCoach) m_liveSteamCoach->setTranslationManager(tm);
        if (m_visualizerImporter) m_visualizerImporter->setTranslationManager(tm);
        if (m_visualizer) m_visualizer->setTranslationManager(tm);
        if (m_updateChecker) m_updateChecker->setTranslationManager(tm);
        if (m_dataMigration) m_dataMigration->setTranslationManager(tm);
        if (m_shotServer) m_shotServer->setTranslationManager(tm);
    }
    void setAiManager(AIManager* aiManager) {
        m_aiManager = aiManager;
        if (m_aiManager && m_shotHistory)
            m_aiManager->setShotHistoryStorage(m_shotHistory);
        if (m_aiManager && m_profileManager)
            m_aiManager->setProfileManager(m_profileManager);
        if (m_aiManager && m_dataMigration)
            m_dataMigration->setAIManager(m_aiManager);
    }
    void setBLEManager(BLEManager* bleManager);
    void setFlowScale(FlowScale* flowScale) { m_flowScale = flowScale; }
    void setTimingController(ShotTimingController* controller);
    void setBackupManager(DatabaseBackupManager* backupManager) { m_backupManager = backupManager; }
    ShotDataModel* shotDataModel() const { return m_shotDataModel; }
    SteamDataModel* steamDataModel() const { return m_steamDataModel; }
    SteamHealthTracker* steamHealthTracker() const { return m_steamHealthTracker; }
    void setSteamDataModel(SteamDataModel* model) { m_steamDataModel = model; }
    void setSteamHealthTracker(SteamHealthTracker* tracker) { m_steamHealthTracker = tracker; }
    bool isSawSettling() const;
    QString currentFrameName() const { return m_currentFrameName; }
    ShotHistoryStorage* shotHistory() const { return m_shotHistory; }
    CoffeeBagStorage* bagStorage() const { return m_bagStorage; }
    EquipmentStorage* equipmentStorage() const { return m_equipmentStorage; }
    RecipeStorage* recipeStorage() const { return m_recipeStorage; }
    QVariantMap activeRecipe() const { return m_recipeWiring.activeRecipe(); }
    double activeRecipeTempOffsetC() const { return activeBrewDesign().value(QStringLiteral("tempOffsetC")).toDouble(); }
    double activeBaselineTemperatureC() const;
    double activeBaselineYieldG() const;
    double activeBaselineYieldValue() const;
    QString activeBaselineYieldMode() const;
    QString activeBaselineYieldSource() const;
    QString yieldPersistTarget() const;
    bool temperatureIsRealOverride() const;
    bool yieldIsRealOverride() const;
    qint64 selectedRecipeId() const { return m_recipeSelection.selected(); }
    ShotImporter* shotImporter() const { return m_shotImporter; }
    ProfileConverter* profileConverter() const { return m_profileConverter; }
    ProfileImporter* profileImporter() const { return m_profileImporter; }
    ShotComparisonModel* shotComparison() const { return m_shotComparison; }
    ShotServer* shotServer() const { return m_shotServer; }
    MqttClient* mqttClient() const { return m_mqttClient; }
    UpdateChecker* updateChecker() const { return m_updateChecker; }
    HdsFirmwareUpdateController* hdsFirmwareUpdate() const { return m_hdsFirmwareUpdate; }
    DiFluidFirmwareUpdateController* difluidFirmwareUpdate() const { return m_difluidFirmwareUpdate; }
    // Covers both the app release and the HDS scale firmware; the periodic cadence
    // is UpdateChecker::periodicCheckTriggered() (non-iOS only).
    //
    // userInitiated=true (the "Check Now" button) always checks the app side.
    // userInitiated=false (app resume) honors Settings.app().autoCheckUpdates()
    // and skips the app side on iOS, like the periodic timer: iOS's
    // UpdateChecker treats ANY check as an immediate App-Store error message,
    // which a background resume must not manufacture. HDS's check is
    // unconditional either way.
    Q_INVOKABLE void checkForSoftwareUpdates(bool userInitiated = false);
    PreparationController* preparation() const { return m_preparation; }
    SteamPageEditor* steamPageEditor() const { return m_steamPageEditor; }
    void setScaleDeviceProxy(ScaleDeviceProxy* proxy);
    FirmwareUpdater* firmwareUpdater() const { return m_firmwareUpdater; }
    ShotReporter* shotReporter() const { return m_shotReporter; }
    DataMigrationClient* dataMigration() const { return m_dataMigration; }
    DatabaseBackupManager* backupManager() const { return m_backupManager; }
    LocationProvider* locationProvider() const { return m_locationProvider; }
    qint64 lastSavedShotId() const { return m_lastSavedShotId; }
    qint64 espressoOperationId() const { return m_espressoOperationId; }
    quint64 reviewOperationGeneration() const { return m_reviewOperationGeneration; }
    bool reviewOperationInProgress() const;
    bool reviewHasNewerEspressoOperation() const {
        return m_lastSavedShotOperationId > 0 && m_espressoOperationId != m_lastSavedShotOperationId;
    }
    std::optional<ShotReviewSetup> currentShotReviewSetup() const;
    std::optional<ShotReviewSetup> shotReviewBaseline(qint64 shotId) const;
    bool publishShotReviewPatch(const QVariantMap& patch, const QVariantMap& committedBag,
                                const QVariantMap& committedRecipe);
    QString shotStopReasonForPresentation() const;
    // The running or just-ended shot's ShotRecord::stoppedBy.
    QString shotStoppedBy() const;

    // Bean Search: save a community suggestion as a new recipe and activate it.
    Q_INVOKABLE void applyCommunitySuggestion(const QVariantMap& s);
    // The recipe name Apply gives a community suggestion (numbered on a clash).
    Q_INVOKABLE static QString communityRecipeName(const QString& coffee, const QString& profileTitle);
    // Loads a history shot's profile and setup.
    void loadShotWithMetadataForRequest(const QString& requestId, qint64 shotId);

    // --- Recipes (add-recipes) ---
    // Applies its profile, linked bag (even out of inventory — stale recipes
    // activate fully), equipment, dose/yield/temp, grind and steam block. The
    // single activation path for QML, MCP recipe_activate and the web /activate
    // route. Async; terminal status via recipeActivated().
    Q_INVOKABLE void activateRecipe(qint64 recipeId);
    // Correlated Home start. A deferred request is revalidated at the exact
    // activation-completion point before DE1Device receives the start.
    void requestStartRecipeShotWhenApplied(const QString& requestId, qint64 recipeId,
                                           const QString& expectedContextId);
    // The recipe row is unchanged and live settings stay as they are.
    Q_INVOKABLE void deactivateRecipe();
    // Mirrors ProfileManager::loadAutoLoadProfileIfNeeded(). Clears the setting and
    // emits autoLoadRecipeStaleCleared() when the id no longer resolves to a
    // non-archived recipe. The two auto-load settings are mutually exclusive, so
    // at most one does real work per trigger.
    Q_INVOKABLE void loadAutoLoadRecipeIfNeeded();
    // The recipe's hasMilk when one is active, plus live steam settings, pitcher
    // and milk weight. Stamped onto every saved shot; prefills promote-from-shot.
    QString currentSteamSpecJson() const;

    // Empty unless a hot-water recipe is active. Stamped onto every saved shot;
    // prefills promote-from-shot.
    QString currentHotWaterSpecJson() const;

    // Sticky DYE metadata shared by the real and simulated shot-save paths.
    // Callers add the per-shot fields (weights, yield provenance) themselves.
    ShotMetadata buildShotMetadataFromSettings() const;

    Q_INVOKABLE void copyToClipboard(const QString& text);


    // Wait until every storage's background DB WRITE worker has finished, or the
    // budget runs out. Logs both outcomes itself, so there is no result to check.
    //
    // Call this before the storages are destroyed: `~SerialDbWorker` discards
    // queued tasks, so a dose, note, rating or Visualizer id written just before
    // quit would vanish.
    //
    // Bounded on purpose: on the quit path Android kills a process that takes too
    // long, so a stuck worker must not hold the app open.
    //
    // Called from `aboutToQuit` and from `Qt::ApplicationSuspended` (main.cpp,
    // shorter budget) — backgrounding is the last hook that fires on Android
    // before an OS kill. NEITHER runs when the OS kills the process outright: an
    // Android low-memory kill or force-stop, an iOS SIGKILL (the NORMAL iOS
    // termination — Qt 6.11.2's qioseventdispatcher.mm:436-438; 6.12 dropped that
    // comment), a fatal signal reaching crashhandler.cpp's re-raise, or an ASan
    // abort. Those lose queued writes silently.
    enum class DrainReason { Exiting, Backgrounding };
    void drainDbWork(int timeoutMs = 750, DrainReason reason = DrainReason::Exiting);

public slots:
    // Select a steam pitcher AND apply its stored values (duration, flow,
    // temperature), then push them to the machine. THE one implementation of
    // "the user picked this pitcher": storing the index without applying the
    // values heats to the last global temperature instead of the pitcher's.
    Q_INVOKABLE void selectSteamPitcher(int index);
    // Apply ALL of the preset's settings, so Home and the settings pages never
    // load only part of one.
    Q_INVOKABLE bool selectWaterVessel(int index);
    Q_INVOKABLE bool selectFlushPreset(int index);

    // Shared SteamPage compound actions. Selection, dependent settings reads and
    // machine commands stay on the host instead of being sequenced by the UI.
    Q_INVOKABLE bool prepareSteamPage();
    Q_INVOKABLE bool selectSteamPagePitcher(int index);
    Q_INVOKABLE bool adjustSteamPageTimeout(int delta);
    Q_INVOKABLE bool stopSteamPage(bool expectedSoftStopped);
    Q_INVOKABLE bool leaveSteamPage();

    void applySteamSettings();
    void applyHotWaterSettings();
    void applySelectedWaterVessel();
    QString recipeWaterStartError();
    void applyFlushSettings();

    // Real-time hot water setting updates
    void setHotWaterFlowRateImmediate(int flow);

    // Real-time steam setting updates
    void setSteamTemperatureImmediate(double temp);
    void setSteamFlowImmediate(int flow);
    void setSteamTimeoutImmediate(int timeout);

    // Soft stop steam (sends 1-second timeout to trigger elapsed > target, no purge)
    Q_INVOKABLE void softStopSteam();

    // Grant event permission and push the resolved target: the user wants to
    // steam NOW, whatever the standing settings say. `reason` tags the
    // [ShotSettings] BLE log so redundant calls can be attributed; pass short
    // kebab-case like "steampage-activated".
    Q_INVOKABLE void startSteamHeating(const QString& reason = QString());

    // Revoke event permission and re-push the resolved target. Called on the
    // return to Idle: a user who steamed once has not thereby asked for a warm
    // boiler forever, but a user with Keep warm when idle on has — so this
    // re-resolves rather than sending 0.
    Q_INVOKABLE void releaseSteamEventPermission();

    // Apply the transient veto and push the resolved target (sends 0 C).
    Q_INVOKABLE void turnOffSteamHeater();

    // The descale page needs the steam heater off for the whole time it is preparing to
    // descale, which can be an hour of waiting for the boiler to reach 60 °C. That is far
    // longer than the page itself is guaranteed to live — auto-sleep replaces it with the
    // screensaver, and a descale started from the GHC replaces it with a fresh instance —
    // so the hold and the value to restore live here, not in the page.
    //
    // begin is idempotent: a second page instance taking over does not re-capture, so the
    // original pre-descale value survives. end is the only thing that restores, and is
    // called when the user actually leaves — never from destruction, which fires for
    // screensaver and page churn too.
    void snapshotForDescaleHeaterHold();
    Q_INVOKABLE void beginDescaleHeaterHold();
    Q_INVOKABLE void endDescaleHeaterHold();
    // Drops the hold WITHOUT restoring, for when an explicit steam request has made the
    // captured value stale. Called from startSteamHeating().
    void abandonDescaleHeaterHold();

    // Flip the heater from whatever it is now. Owns the DIRECTION rule (which of
    // the two calls above matches which resolved state) so no QML site copies it.
    Q_INVOKABLE void toggleSteamHeater(const QString& reason = QString());

    // #1161: QML pushes its overlay's stop reason ("manual" | "weight" |
    // "machine" | "") here so the saved shot records why it ended and the
    // dial-in advisor can discount manually-stopped yields. At save time
    // (onShotEnded) C++ SAW/SAV ground truth takes precedence; this value
    // supplies "manual", and "weight" only as a fallback when the C++ SAW
    // flag did not capture a weight stop.
    Q_INVOKABLE void reportShotStopReason(const QString& reason);

    void onEspressoCycleStarted();
    void onShotEnded();
    void onScaleWeightChanged(double weight);

    Q_INVOKABLE void generateFakeShotData();
    // The shared developer gesture's request: simulator-only, and reports its
    // persisted shot ID to the requesting client.
    bool requestSimulatedShotData(const QString& requestId);

    // Called after the user dismisses the crash report dialog.
    Q_INVOKABLE void clearCrashLog();

    Q_INVOKABLE void factoryResetAndQuit();

    // Clamped to at least 1 g so SAW stays enabled; no-op outside Preinfusion/
    // Pouring or with no SAW target. Mutates only MachineState, so the next shot
    // reverts to the user's normal target.
    Q_INVOKABLE void bumpTargetWeight(double deltaG);

    // Clamped to the flush editor's 1-45 s range. Lasts for this flush only: the
    // preset's duration is restored when the flush ends.
    Q_INVOKABLE void bumpFlushSeconds(double deltaSec);

signals:
    // A host-side user exit from the shared Flush page suppresses the native
    // phase-completion overlay before DE1Device stops the operation.
    void homeFlushStopRequested();
    void sawSettlingChanged();
    void recipeShotStartRequestCompleted(const QString& requestId, qint64 recipeId,
                                         bool success, const QString& reason);
    void steamHeaterStateChanged();
    void steamAutoFlushCountdownChanged();
    void pendingDrinkStepChanged();
    void drinkSequenceActiveChanged();
    void steamSoftStoppedChanged();
    void steamPageActionSucceeded(const QString& action, bool dismissPage);
    void steamPageActionFailed(const QString& action, const QString& message);

    // Filtered goal setpoints (zeroed for non-active mode, reset when extraction ends)
    void goalsChanged();

    // For accessibility announcements.
    void frameChanged(int frameIndex, const QString& frameName, const QString& transitionReason);

    // shotId is 0 when the save failed or history was unavailable; the handler
    // must not fall back to lastSavedShotId, which then still points at the
    // PREVIOUS shot (opening it would let its edits sticky-sync forward).
    // operationId is captured when this shot ends, so a delayed storage
    // callback cannot attach an old result to a new espresso cycle.
    void shotEndedShowMetadataForOperation(qint64 shotId, qint64 operationId);
    // The machine-state presentation events are queued. Capture flow identity
    // at their synchronous transition edges so delayed delivery cannot attach
    // to a later cycle. operationId is 0 for non-espresso flows.
    void shotFlowEndedForOperation(qint64 operationId, const QString& reason);
    void shotFlowStartedForOperation(qint64 operationId, int phase);
    void lastSavedShotIdChanged();
    void espressoOperationIdChanged();
    void reviewOperationGenerationChanged();
    void simulatedShotRequestCompleted(const QString& requestId, bool success, qint64 shotId);

    // A real espresso shot has been persisted, carrying the SAME finalized
    // duration and yield that went into the stored row. Summaries of the last
    // shot must use these, not ShotDataModel: the model's stopTime is written only
    // on the stop-at-weight path (else it stays -1), and its weight is the
    // unrounded last graph point, not the settled 0.1 g-rounded reading. The
    // duration is extractionDuration(), which excludes SAW settling.
    //
    // Emitted only for a successful save (shotId > 0); generateFakeShotData()
    // deliberately does NOT emit it.
    //
    // Parameter order (duration, yield) matches shotDiscarded() and
    // ShotHistoryStorage::saveShot(): both are doubles, so a transposed call
    // compiles and looks plausible. (#1658)
    void shotPersisted(qint64 shotId, double durationSec, double yieldG);

    // The saved scale is not connected.
    void shotAbortedNoScale();

    // recipeName: the recipe Apply saved ("" when none); selected: it was activated.
    void communitySuggestionApplied(const QString& key, bool ok, const QString& recipeName, bool selected);
    void shotMetadataLoadRequestCompleted(const QString& requestId, qint64 shotId,
                                          bool success);

    // success=false when the recipe id was not found or storage failed.
    void recipeActivated(qint64 recipeId, bool success);

    // Emitted with every recipeActivated(id, false), so a failed activation is
    // not just a pill that silently reverts. missingProfileTitle is set only when
    // the named profile is the cause (not installed and no stored JSON).
    void recipeActivationFailed(qint64 recipeId, const QString& recipeName,
                                const QString& missingProfileTitle);
    void activeRecipeChanged();
    void brewBaselineChanged();
    void selectedRecipeIdChanged();

    // Settings.dye.autoLoadRecipeId no longer resolves to a non-archived recipe,
    // found at a trigger or when the pinned recipe is edited or deleted. The
    // setting is already -1 when this fires.
    void autoLoadRecipeStaleCleared();


    // The scheduled wake time was reached.
    void autoWakeTriggered();

    void flowCalibrationAutoUpdated(const QString& profileTitle, double oldValue, double newValue);

    // The shot never started and was not saved to history. Informational only:
    // the shot is intentionally not recoverable.
    void shotDiscarded(double durationSec, double finalWeightG);

private slots:
    void onShotSampleReceived(const ShotSample& sample);
    // Re-sends ShotSettings on drift, within a retry budget, since the DE1 may
    // refuse a value.
    void onShotSettingsReported(double deviceSteamTargetC, int deviceSteamDurationSec,
                                double deviceHotWaterTempC, int deviceHotWaterVolMl,
                                double deviceGroupTargetC);

private:
    // Replaces the earlier shot behind the live graph with the one chosen in settings.
    void loadPriorShot();
    struct EndedEspressoOperation {
        qint64 operationId = 0;
        QString stopReason;
    };
    struct StartedFlow {
        qint64 operationId = 0;
        int phase = -1;
    };

    bool steamPageServicesAvailable(const QString& action);
    bool steamPageOperationAllowed(const QString& action);
    void failSteamPageAction(const QString& action, const QString& message);
    void refreshSteamStopState();
    void markLiveShotStop();  // names what ended the last step on the live graph

    void applyAllSettings();
    void applyLoadedShotMetadata(qint64 shotId, const ShotRecord& shotRecord, qint64 matchedBagId,
                                 qint64 equipmentId, bool sameGrinder, const QString& requestId);
    void finishShotMetadataLoad(qint64 shotId, bool success, const QString& requestId);
    void queueDoseWrite(double grams);
    void applyWaterRefillLevel();
    void applyRefillKitOverride();
    void applyHeaterTweaks();
    void applyFlowCalibration();
    /// Record that this shot produced no calibration ideal, and why. Counts
    /// consecutive rejections per profile so the permanent case (a profile whose
    /// pours never reach their target flow) can be told apart from not having
    /// enough shots yet.
    void noteAutoFlowCalRejection(const QString& profileName, const QString& reason);

    /// Compute and accumulate this shot's auto-flow-calibration ideal.
    /// `pouredMultiplier` is the multiplier the shot actually POURED under,
    /// from the shot-start latch; pass 0 when the shot never latched and a live
    /// read is the only option. The ideal divides reported flow by it, so a
    /// value written mid-shot (the MCP flow_calibration tool does this) must not
    /// be paired with samples recorded under the old one.
    void computeAutoFlowCalibration(double pouredMultiplier);
    void updateGlobalFromPerProfileMedian();
    double getGroupTemperature() const;
    // `reason` is a caller tag that flows into the [ShotSettings] BLE log.
    void sendMachineSettings(const QString& reason = QString());

    // The queue is the uploaded shots whose bag was unlinked from a borrowed
    // canonical record, flagged at the unlink. The flags are the state (no
    // run-once flag, no library scan); each clears once the server says that shot
    // needs nothing.
    void processVisualizerBeanRepair();

    ProfileManager* m_profileManager = nullptr;

    // Shared with ProfileManager.
    SteamHeaterPolicy* m_steamHeaterPolicy = nullptr;

    // See beginDescaleHeaterHold(). The captured value is the transient steamDisabled veto
    // as it stood before the descale page turned the heater off — the only input the hold
    // disturbs that can legitimately be put back. snapshotForDescaleHeaterHold() records why
    // event permission and the selected pitcher are deliberately not captured.
    bool m_descaleHeaterHold = false;
    bool m_descaleHeaterHoldPrevSteamDisabled = false;

    QNetworkAccessManager* m_networkManager = nullptr;
    Settings* m_settings = nullptr;
    DE1Device* m_device = nullptr;
    MachineState* m_machineState = nullptr;
    PreparationController* m_preparation = nullptr;
    SteamPageEditor* m_steamPageEditor = nullptr;
    SteamAutoFlushController* m_steamAutoFlush = nullptr;
    DrinkSequenceController* m_drinkSequence = nullptr;
    ShotWaterJoin m_waterResultJoin;
    RecipeApplyQueue m_recipeApplyQueue;
    RecipeWaterController* m_recipeWater = nullptr;
    void queueRecipeBrewWrite(std::function<void(Settings*)> write);
    void refreshRecipeWater(bool targetEdited = false);
    void persistWaterResult(const std::optional<ShotWaterJoin::Write>& write);
    SteamStopState m_steamStopState;
    ShotDataModel* m_shotDataModel = nullptr;
    ProfileStorage* m_profileStorage = nullptr;
    VisualizerUploader* m_visualizer = nullptr;
    VisualizerShotSync* m_visualizerSync = nullptr;
    VisualizerImporter* m_visualizerImporter = nullptr;
    DecentAccount* m_decentAccount = nullptr;
    DecentShotUploader* m_decentUploader = nullptr;
    ShotUploads* m_shotUploads = nullptr;
    BeanBaseClient* m_beanbase = nullptr;
    CommunitySettingsClient* m_communitySettings = nullptr;
    AIManager* m_aiManager = nullptr;
    LiveSteamCoach* m_liveSteamCoach = nullptr;
    ShotTimingController* m_timingController = nullptr;
    BLEManager* m_bleManager = nullptr;
    FlowScale* m_flowScale = nullptr;  // Shadow FlowScale for comparison logging

    SteamDataModel* m_steamDataModel = nullptr;
    SteamHealthTracker* m_steamHealthTracker = nullptr;
    // Steam doesn't go through ShotTimingController, so it carries its own
    // wall-clock anchor. The BLE sample.timer field is 16-bit and wraps every
    // ~655 s, so it must not be subtracted across persistent state without
    // explicit unwrap (only m_lastSampleTime touches it).
    qint64 m_steamStartTimeMs = 0;  // Wall-clock ms at first steam sample of session

    // Previous phase, for the steam-heater transitions that are edge-triggered
    // rather than level-triggered: waking from Sleep must re-assert the target
    // (the transient veto is cleared at sleep and nothing else re-sends it), and
    // shot start must grant the recipe its event permission exactly once.
    // int, not MachineState::Phase, so this header can keep forward-declaring
    // MachineState.
    int m_lastPhaseForSteam = -1;

    // flushSeconds before the first bumpFlushSeconds() of the current flush; < 0 when
    // the flush has not been adjusted. Fallback restore value if the preset is gone.
    double m_flushSecondsBeforeBump = -1.0;

    double m_lastSampleTime = 0;    // Previous sample.timer value, for inter-sample delta with explicit wrap handling
    double m_lastShotTime = 0;      // Last shot sample time relative to shot start (for weight sync)
    bool m_extractionStarted = false;
    int m_lastFrameNumber = -1;
    double m_filteredGoalPressure = 0.0;
    double m_filteredGoalFlow = 0.0;
    double m_frameStartTime = 0;     // Shot-relative time when current frame started

    // ShotSettings drift auto-heal tracking. The written values live on
    // DE1Device (so every call site — MainController, ProfileManager — feeds
    // the same tracker); only the retry bookkeeping is here. Reset in
    // applyAllSettings() so every reconnect starts with a fresh budget.
    int m_shotSettingsDriftResendCount = 0;
    // Closes a "giving up" episode and reports its tally — see m_driftGiveUpLog.
    void flushDriftGiveUpLog();
    // The "giving up after N resend attempts" WARN, collapsed. That branch
    // RETURNS without latching, so it re-warns on every drifting indication:
    // 60 byte-identical WARN lines in 6.7 seconds on a submitted log.
    //
    // kChangesOnly rather than a window: every repeat is the same fact, and the
    // tally carries that drift CONTINUED. EPISODIC, flushed at all three places
    // the ladder resets (device gone, drift resolved, applyAllSettings()'s
    // reconnect reset), each beside an INFO line.
    LogCollapse m_driftGiveUpLog{LogCollapse::kChangesOnly};
    double m_lastPressure = 0;       // Last sample pressure (for transition reason inference)
    double m_lastFlow = 0;           // Last sample flow (for transition reason inference)
    // The sample BEFORE m_lastPressure/m_lastFlow. The machine can cross a
    // frame's exit threshold between two BLE samples, so the per-sample delta
    // is the tolerance FrameExit::inferReason extrapolates with. m_prevValid is
    // false on the first sample of a shot, where there is nothing to
    // extrapolate from and no tolerance is given.
    double m_prevPressure = 0;
    double m_prevFlow = 0;
    bool m_prevValid = false;
    QString m_pendingStopReason;  // #1161: QML-reported stop reason for the in-flight shot

    QString m_currentFrameName;  // For accessibility announcements

    QTimer m_heaterTweaksTimer;  // Debounce slider changes before sending MMR writes

    qint64 m_lastSavedShotId = 0;  // For post-shot review
    ShotReviewBaselines m_shotReviewBaselines;
    qint64 m_espressoOperationId = 0; // Monotonic token for correlating shot completion saves
    qint64 m_espressoStartedAt = 0;  // Epoch seconds
    qint64 m_priorShotRequest = 0;   // Only the latest one's answer is drawn
    qint64 m_lastSavedShotOperationId = 0;
    quint64 m_reviewOperationGeneration = 0;
    int m_reviewOperationKind = 0;
    QQueue<EndedEspressoOperation> m_endedEspressoOperations;
    QQueue<EndedEspressoOperation> m_processingEspressoOperations;
    QQueue<StartedFlow> m_startedFlows;
    bool m_savingShot = false;     // Guard against overlapping async saves
    QString m_simulatedShotRequestId;
    bool m_beanRepairSkipLogged = false;

    // Shot history and comparison
    ShotHistoryStorage* m_shotHistory = nullptr;
    CoffeeBagStorage* m_bagStorage = nullptr;
    EquipmentStorage* m_equipmentStorage = nullptr;
    RecipeStorage* m_recipeStorage = nullptr;

    // --- Recipes (add-recipes) ---
    // Owns the active-recipe cache and the write-through decisions; this class
    // forwards the recipe/dial signals to it and implements its four ports.
    RecipeWiringController m_recipeWiring{*this, *this, *this, *this};
    // Event-based guard (never a timer): true while activation is applying
    // the recipe's values, so the deactivate-on-ingredient-swap watchers and
    // the write-through stamps ignore self-inflicted change signals. The
    // controller methods that need it take it as an argument.
    bool m_applyingRecipe = false;
    bool m_applyingShotReview = false;
    // recipe-auto-load: the id loadAutoLoadRecipeIfNeeded() is waiting on a
    // recipeReady()/recipeCheckFailed() for, filtering out every OTHER
    // recipeReady the app fires. The only pending flag that may lead to
    // activateRecipe(). -1 = not waiting.
    qint64 m_pendingAutoLoadRecipeId = -1;
    // recipe-auto-load: the id the edit-time re-check (setupRecipeConnections'
    // recipeUpdated hook) is waiting on. Separate so that editing the pinned
    // recipe can only clear a newly-stale pin, never activate it. -1 = not
    // waiting.
    qint64 m_pendingAutoLoadRecheckId = -1;
    // The policy behind selectedRecipeId and the deferred recipe-shot start,
    // header-only so it can be unit-tested without linking MainController.
    RecipeSelectionModel m_recipeSelection;
    QString m_pendingHomeRecipeStartRequestId;
    qint64 m_pendingHomeRecipeStartRecipeId = -1;
    QString m_pendingHomeRecipeStartContextId;
    // Apply the activation bundle on the main thread (recipeActivationReady).
    void applyActivatedRecipe(qint64 recipeId, const QVariantMap& recipe,
                              qint64 linkedBagId, const QVariantMap& linkedBag);
    QVariantMap activeBrewDesign() const { return BrewBaseline::brewDesign(m_recipeWiring.activeRecipe()); }
    // The single walk of the baseline ladder (BrewBaseline::resolveYield).
    BrewBaseline::Yield resolveBaselineYield() const;
    // After a runtime profile load left no yield anchor, arm the one the recipe
    // or bean designs (not on a cleaning/descale/calibrate profile). Also
    // satisfies SideEffectPort::restoreYieldAnchorAfterProfileLoad.
    void restoreYieldAnchorAfterProfileLoad() override;
    quint64 m_seenBrewLoadGeneration = 0;
    bool m_yieldRestorePending = false;  // a restore skipped before the recipe row arrived
    // Re-seed the SESSION yield/temperature overrides from a recipe's spec,
    // replacing whatever is armed. Shared by activation and the
    // active-recipe edit refresh. Pass an empty linkedBag to resolve the bag rung
    // from the live dye cache. Uploads the profile if its temperature changed.
    void applyRecipeBrewOverridesAndUpload(const QVariantMap& recipe,
                                           const QVariantMap& linkedBag);
    // No-op when no recipe is active or activation is applying.
    void stampActiveRecipe(const QString& field, const QVariant& value);
    bool canStartHomeOperation() const;
    bool dispatchHomeRecipeStart(const QString& requestId, qint64 recipeId,
                                 const QString& expectedContextId);
    void finishHomeRecipeStart(bool success, const QString& reason = {});

    // --- RecipeWiringController ports (two SideEffectPort methods are declared
    // above, marked as such).
    // DialPort:
    qint64 activeRecipeId() const override;
    qint64 activeBagId() const override;
    qint64 activeEquipmentId() const override;
    void setGrinderSetting(const QString& value) override;
    void setGrinderRpm(int rpm) override;
    void setActiveRecipe(int recipeId, double doseG) override;
    // RecipeStorePort:
    void requestUpdateRecipe(qint64 recipeId, const QVariantMap& fields) override;
    void requestRecipe(qint64 recipeId) override;
    // LiveStatePort:
    QString currentProfileTitle() const override;
    bool steamPitcherDiverged(const QString& steamJson) const override;
    bool waterVesselDiverged(const QString& hotWaterJson) const override;
    bool yieldRestorePending() const override;
    // SideEffectPort:
    quint64 beginRecipeRefresh() override;
    void finishRecipeRefresh(quint64 generation) override;
    void publishRefreshedRecipe(bool steamChanged) override;
    void deactivate() override;
    void deactivateForProfileDivergence(qint64 recipeId, const QString& recipeProfileTitle,
                                        const QString& loadedProfileTitle) override;
    void deactivateForIngredientDivergence(qint64 recipeId, bool pitcherGone) override;
    void applyRecipeBrewOverridesAndUpload(const QVariantMap& recipe) override;

    // THE single ShotSettings write for every steam entry point. The four
    // non-steam fields are read live from Settings here, so no caller can push
    // a half-stale payload. Returns false when the payload never left the app
    // (no device, or disconnected) so callers do not log success for a dropped
    // command; the return-from-dormant re-assert covers reconnect.
    bool pushShotSettings(double steamTempC, const QString& reason,
                          std::optional<int> steamSeconds = std::nullopt);

    void reconcileRecipeHeaterOff();
    void setRecipeSteamPitcherOverride(int index);
    // Called once from the constructor, after the storages exist.
    void setupRecipeConnections();
    // The deferred temp-offset conversion (recipe-relative-temp-offset): snapshot
    // the profile catalog's title→temperature map on the main thread and hand
    // it to RecipeStorage to convert legacy absolute temps into offsets. Run
    // at startup and re-run after imports that can land legacy-source rows.
    void requestRecipeTempOffsetConversion();
    ShotImporter* m_shotImporter = nullptr;
    ProfileConverter* m_profileConverter = nullptr;
    ProfileImporter* m_profileImporter = nullptr;
    ShotDebugLogger* m_shotDebugLogger = nullptr;
    ShotComparisonModel* m_shotComparison = nullptr;
    ShotServer* m_shotServer = nullptr;
    MqttClient* m_mqttClient = nullptr;
    // The MQTT last-shot reads, matched against ShotHistoryStorage's broadcast replies.
    qint64 m_mqttLastShotRequestId = 0;
    QHash<QString, qint64> m_mqttRecipeIds;   // recipe select: name -> id
    bool m_mqttWantsMostRecentShot = false;
    UpdateChecker* m_updateChecker = nullptr;
    HdsFirmwareUpdateController* m_hdsFirmwareUpdate = nullptr;
    DiFluidFirmwareUpdateController* m_difluidFirmwareUpdate = nullptr;
    DE1::Firmware::FirmwareAssetCache* m_firmwareAssetCache = nullptr;
    FirmwareUpdater* m_firmwareUpdater = nullptr;
    QTimer* m_firmwareCheckTimer = nullptr;   // weekly recurring check
    LocationProvider* m_locationProvider = nullptr;
    DataMigrationClient* m_dataMigration = nullptr;
    ShotReporter* m_shotReporter = nullptr;
    DatabaseBackupManager* m_backupManager = nullptr;
};

