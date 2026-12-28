#pragma once

#include <utility>

#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QMap>
#include <QHash>
#include <QSet>
#include "../profile/profile.h"
#include "../profile/profiledialintext.h"
#include "../profile/recipeprofiledisplay.h"
#include "../core/wateramount.h"

class Settings;
class DE1Device;
class MachineState;
class ProfileStorage;
class SteamHeaterPolicy;

enum class ProfileSource {
    BuiltIn,      // Shipped with app in :/profiles/
    Downloaded,   // Downloaded from visualizer.coffee
    UserCreated   // Created or edited by user
};

struct ProfileInfo {
    QString filename;
    QString title;
    QString beverageType;
    QString editorType;   // "dflow", "aflow", "pressure", "flow", "advanced"
    ProfileSource source;
    bool hasKnowledgeBase = false;
    // The KB entry's display name when the profile reached it by SHAPE ("Based
    // on Londinium"). Empty when it resolved by title, to nothing, or to SEVERAL
    // entries (resolve-profile-kb-by-shape).
    QString kbDerivedFrom;
    // Every candidate the resolution produced: one id for a title or unique
    // shape match, SEVERAL for an ambiguous shape match. An ambiguous match
    // still transfers suppression flags by union and agreed facts by
    // unanimity, so the indicator is driven by this, not by kbId; the
    // ambiguity withholds only the "Based on X" claim.
    QStringList kbIds;
    bool readOnly = false;  // From profile JSON read_only field or forced for BuiltIn source
    // Cached at catalog-scan time so list surfaces (the recipe wizard's
    // profile tiles) need no per-row file read. 0 = unstated.
    double espressoTemperature = 0;
    double targetWeight = 0;
    RecipeProfileDisplayNumbers recipeDisplayNumbers;
    bool hasRecommendedDose = false;
    double recommendedDose = 0;
    int stepCount = 0;
    double maximumPressure = 0;
    double maximumFlow = 0;
};

// Immutable local view used to guard a Brew Settings commit against another
// interface changing the selected coffee, dial-in, anchor, or loaded profile
// while the dialog was open. `revision` hashes these already-loaded values;
// building it never performs storage or filesystem I/O.
struct BrewSettingsSnapshot {
    QString revision;
    qint64 activeBagId = 0;
    quint64 beanReplacements = 0;
    qint64 activeRecipeId = 0;
    qint64 activeEquipmentId = 0;
    QString activeBagYieldMode;
    double activeBagYieldValue = 0.0;
    double activeRecipeDoseG = 0.0;
    bool doseLadderResolved = false;
    QString profileTitle;
    QString baseProfileName;
    quint64 profileLoadGeneration = 0;
    QString profileContentSha256;
    double doseG = 0.0;
    QString grindSetting;
    int grindRpm = 0;
    QString yieldMode;
    double yieldValue = 0.0;
    double lastUsedRatio = 0.0;
    bool hasTemperatureOverride = false;
    double temperatureC = 0.0;
    double profileTargetWeightG = 0.0;
    double profileTemperatureC = 0.0;
};

struct BrewSettingsValues {
    double doseG = 0.0;
    QString grindSetting;
    // -1 preserves the current RPM, matching activateBrewWithOverrides().
    int grindRpm = -1;
    QString yieldMode;
    double yieldValue = 0.0;
    double temperatureC = 0.0;
};

enum class BrewSettingsApplyStatus { Applied, Conflict, Invalid };

struct BrewSettingsApplyResult {
    BrewSettingsApplyStatus status = BrewSettingsApplyStatus::Invalid;
    QString error;
    // State observed at the compare-and-set decision point. On Applied this
    // is the pre-commit snapshot; callers can request a new one afterwards.
    BrewSettingsSnapshot current;
};

/**
 * ProfileManager owns the profile lifecycle: catalog, load, save, edit,
 * and BLE upload coordination.
 *
 * Does NOT depend on: MQTT, ShotServer, ShotHistory, Visualizer, Network
 */
class ProfileManager : public QObject {
    Q_OBJECT

    Q_PROPERTY(QString currentProfileName READ currentProfileName NOTIFY currentProfileChanged)
    // The UNDECORATED title, which `shots.profile_name` is written from
    // (ShotHistoryStorage::saveShot). currentProfileName is a DISPLAY string
    // that gains "*" or " (modified)" once edited, so it must never be a query
    // term. Use this for lookups, that one for labels.
    Q_PROPERTY(QString currentProfileTitle READ currentProfileTitle NOTIFY currentProfileChanged)
    Q_PROPERTY(QString baseProfileName READ baseProfileName NOTIFY currentProfileChanged)
    Q_PROPERTY(bool profileModified READ isProfileModified NOTIFY profileModifiedChanged)
    Q_PROPERTY(double targetWeight READ targetWeight NOTIFY targetWeightChanged)
    Q_PROPERTY(bool brewByRatioActive READ brewByRatioActive NOTIFY targetWeightChanged)
    Q_PROPERTY(double brewByRatioDose READ brewByRatioDose NOTIFY targetWeightChanged)
    Q_PROPERTY(double brewByRatio READ brewByRatio NOTIFY targetWeightChanged)

    // Exposed so no QML file spells these numbers itself and drifts from the C++ that
    // enforces them.
    Q_PROPERTY(double defaultPressureFlowLimit READ defaultPressureFlowLimit CONSTANT)
    Q_PROPERTY(double maxSettableFlow READ maxSettableFlow CONSTANT)
    // {kind: {key, label}} for profileDialInDiff rows (ProfileDialInText).
    Q_PROPERTY(QVariantMap dialInLabels READ dialInLabels CONSTANT)
    Q_PROPERTY(QVariantList availableProfiles READ availableProfiles NOTIFY profilesChanged)
    Q_PROPERTY(QVariantList allProfilesList READ allProfilesList NOTIFY profilesChanged)

    // Every installed profile TITLE, for QML to test whether a recipe's stored
    // profileTitle still resolves. A PROPERTY, not a Q_INVOKABLE: calling
    // findProfileByTitle() from a binding records no dependency, so a card
    // would keep showing a deleted profile as fine. Reading this makes the
    // binding depend on profilesChanged (see TranslationManager::translate).
    Q_PROPERTY(QStringList installedProfileTitles READ installedProfileTitles NOTIFY profilesChanged)
    // No Q_PROPERTY for currentProfilePtr: `Profile` is neither Q_OBJECT nor
    // Q_GADGET, so QML cannot read through it, and registering it is an
    // `unresolved-type` diagnostic. The accessor is C++-only (maincontroller.cpp).
    Q_PROPERTY(QString currentEditorType READ currentEditorType NOTIFY currentProfileChanged)
    Q_PROPERTY(double profileTargetTemperature READ profileTargetTemperature NOTIFY currentProfileChanged)
    Q_PROPERTY(double profileTargetWeight READ profileTargetWeight NOTIFY currentProfileChanged)
    Q_PROPERTY(QString currentProfileBeverageType READ currentProfileBeverageType NOTIFY currentProfileChanged)
    Q_PROPERTY(bool currentProfileIsMaintenance READ currentProfileIsMaintenance NOTIFY currentProfileChanged)
    Q_PROPERTY(QString currentProfileBeverageGroup READ currentProfileBeverageGroup NOTIFY currentProfileChanged)
    // True after kMaxUploadRetryAttempts consecutive retryable upload failures,
    // until acknowledgeDe1CommunicationFailure().
    Q_PROPERTY(bool de1CommunicationFailure READ de1CommunicationFailure NOTIFY de1CommunicationFailureChanged)
    // True while a failed upload is queued to retry (attempts > 0 AND the retry
    // timer active), so QML can show "Reconnecting…" during the 15s backoff.
    // Cleared on success, exhaustion, disconnect, user profile switch and ack.
    Q_PROPERTY(bool profileUploadRetrying READ profileUploadRetrying NOTIFY profileUploadRetryingChanged)
    Q_PROPERTY(bool profileHasRecommendedDose READ profileHasRecommendedDose NOTIFY currentProfileChanged)
    Q_PROPERTY(double profileRecommendedDose READ profileRecommendedDose NOTIFY currentProfileChanged)
    Q_PROPERTY(bool isCurrentProfileReadOnly READ isCurrentProfileReadOnly NOTIFY currentProfileChanged)

    // title -> {lastTimestamp, count}, fed by MainController from
    // ShotHistoryStorage::profileUsageReady; this class has no history dependency.
    Q_PROPERTY(QVariantMap profileUsage READ profileUsage NOTIFY profileUsageChanged)

public:
    // `steamHeaterPolicy` is THE steam-target derivation (steamheaterpolicy.h),
    // so uploadCurrentProfile() never re-derives the steam temperature. No
    // fallback instance: a privately-built policy has no recipe-intent provider
    // or event permission and would resolve a DIFFERENT answer. With null,
    // uploadCurrentProfile() leaves the steam field alone.
    explicit ProfileManager(Settings* settings, DE1Device* device,
                           MachineState* machineState,
                           ProfileStorage* profileStorage = nullptr,
                           SteamHeaterPolicy* steamHeaterPolicy = nullptr,
                           QObject* parent = nullptr);

    // === Profile state ===
    QString currentProfileName() const;
    double defaultPressureFlowLimit() const { return Profile::kDefaultPressureFlowLimit; }
    double maxSettableFlow() const { return Profile::kMaxSettableFlow; }
    static QVariantMap dialInLabels() { return ProfileDialInText::labelMap(); }
    QString currentProfileTitle() const { return m_currentProfile.title(); }
    QString baseProfileName() const { return m_baseProfileName; }
    Q_INVOKABLE QString previousProfileName() const { return m_previousProfileName; }
    bool isProfileModified() const { return m_profileModified; }
    QString currentEditorType() const;
    static bool isDFlowTitle(const QString& title);
    static bool isAFlowTitle(const QString& title);

    // === Profile accessors ===
    const Profile& currentProfile() const { return m_currentProfile; }
    Profile currentProfileObject() const { return m_currentProfile; }
    Profile* currentProfilePtr() { return &m_currentProfile; }
    double profileTargetTemperature() const { return m_currentProfile.espressoTemperature(); }
    double profileTargetWeight() const { return m_currentProfile.targetWeight(); }
    // Profile JSON beverage_type: "espresso" (default), "filter", "pourover",
    // "tea_portafilter"…, "cleaning"/"descale"/"calibrate". Trimmed + lowercased so
    // an imported odd-cased value still matches the QML sentence's comparisons
    // instead of falling through to the generic "coffee" wording.
    QString currentProfileBeverageType() const {
        const QString t = m_currentProfile.beverageType().trimmed().toLower();
        return t.isEmpty() ? QStringLiteral("espresso") : t;
    }
    QString currentProfileBeverageGroup() const { return Profile::beverageGroup(m_currentProfile.beverageType()); }
    bool currentProfileIsMaintenance() const {
        return Profile::isMaintenanceBeverageType(m_currentProfile.beverageType());
    }
    bool profileHasRecommendedDose() const { return m_currentProfile.hasRecommendedDose(); }
    double profileRecommendedDose() const { return m_currentProfile.recommendedDose(); }

    // Sets the per-profile dose and enables it in one step: a dose stored without
    // enabling it is a number nothing reads. Passing 0 CLEARS the recommendation.
    Q_INVOKABLE void setCurrentProfileRecommendedDose(double doseG);

    // === Target weight / brew-by-ratio ===
    // The yield ladder's single evaluation point: the session anchor {value, mode}
    // against the effective dose, else the profile's target_weight. Always
    // grams — a ratio never crosses MachineState.
    double targetWeight() const;
    double configuredTargetWeight() const;
    // True iff the session anchor's mode is "ratio" — read from the stored
    // mode, never inferred by comparing grams against the profile target.
    bool brewByRatioActive() const;
    // Bumped when a runtime profile load, or an edit to the loaded profile,
    // resets the brew overrides: a currentProfileChanged listener then re-seeds
    // what the active recipe or bag designs. A temperature saved into the
    // profile (applyTemperatureToProfile) is the user's choice and does not bump it.
    quint64 brewLoadGeneration() const { return m_brewLoadGeneration; }
    // The canonical effective dose for ratio math and display: the latched
    // dose during a shot, else the live dyeBeanWeight. 0 = no dose known
    // (callers render a bare ratio and resolution falls back to the profile).
    double brewByRatioDose() const;
    double brewByRatio() const;
    // Call on ProfileManager's owning thread. The recipe-specific yield and
    // temperature baselines shown by BrewDialog are owned by MainController;
    // a transport guard must combine this revision with its recipe snapshot.
    BrewSettingsSnapshot brewSettingsSnapshot() const;
    // Why applyBrewSettings() would refuse these values as Invalid; empty when it would not.
    static QString brewSettingsError(const BrewSettingsValues& values);
    BrewSettingsApplyResult applyBrewSettings(const QString& expectedRevision,
                                              const BrewSettingsValues& values);
    // The Brew Settings temperature range; MCP writes are held to it too.
    static constexpr double kMinBrewTemperatureC = 70.0;
    static constexpr double kMaxBrewTemperatureC = 100.0;
    static bool isBrewTemperatureInRange(double c) { return c >= kMinBrewTemperatureC && c <= kMaxBrewTemperatureC; }
    // What the next shot brews at: the temperature override, except on a
    // cleaning/descale/calibrate profile, which never uses brew overrides.
    double getGroupTemperature() const;
    // False on a cleaning/descale/calibrate profile: it keeps the brew overrides
    // for the next drink but never brews with them.
    bool brewOverridesApply() const { return !Profile::isMaintenanceBeverageType(m_currentProfile.beverageType()); }
    // Arms the override, or clears it when `temperatureC` is unset or the
    // profile's own. Returns whether one is armed. Uploads nothing.
    bool armBrewTemperature(double temperatureC);
    // The machine frames carry the temperature: re-send them if it is no longer
    // the getGroupTemperature() read before the change.
    void uploadIfTemperatureChanged(double uploadedTemperatureC);
    // Arm the session overrides from Brew Settings OK. The yield arrives as a
    // spec: value + mode ("none" | "absolute" | "ratio"); the 4-arg form
    // (tests) anchors an absolute. Ratio mode also updates the ratio chooser's
    // last-used preset. `rpm` < 0 leaves the live RPM untouched; >= 0 saves it
    // with the grind dial-in.
    Q_INVOKABLE void activateBrewWithOverrides(double dose, double yieldValue,
                                               const QString& yieldMode,
                                               double temperature, const QString& grind,
                                               int rpm = -1);
    Q_INVOKABLE void activateBrewWithOverrides(double dose, double yield, double temperature, const QString& grind);

    // Arm (or clear) ONLY the brew-temperature override, then re-upload. The
    // profile's own temperature disarms rather than pins a redundant override.
    // For the Temp Quick-Select widget: a bare Settings.brew.temperatureOverride
    // write only takes effect on the next uploadCurrentProfile().
    Q_INVOKABLE void applyTemperatureOverride(double temperatureC);

    // Shot latch (add-yield-ratio-anchor Decision 9): the resolved target AND
    // the dose are frozen at espressoCycleStarted and released at shot end,
    // so NOTHING — a dose write, a bean switch, a recipe activation, an
    // MCP/web anchor write, a profile load — can move the live SAW target
    // mid-shot. Called from main.cpp's cycle handlers, never a timer.
    void latchForShot();
    void releaseShotLatch();

    // The snapshot the last shot STARTED with: its profile, its temperature, the
    // resolved grams that ran and the anchor that produced them. Survives
    // releaseShotLatch() because a weight-stopped shot saves after settling, well
    // after the latch releases, and must record what ran. Valid once any shot has
    // started this session.
    bool hasShotSnapshot() const { return m_shotSnapshotValid; }
    // What the machine is running (or last ran), whatever has been loaded or edited
    // since. The live profile until a first shot starts.
    const Profile& shotProfile() const { return m_shotSnapshotValid ? m_shotProfile : m_currentProfile; }
    QString shotBaseProfileName() const { return m_shotSnapshotValid ? m_shotBaseProfileName : m_baseProfileName; }
    double shotTemperatureC() const { return m_shotSnapshotValid ? m_latchedTemperatureC : getGroupTemperature(); }
    double latchedTargetG() const { return m_latchedTargetG; }
    QString latchedYieldMode() const { return m_latchedYieldMode; }
    bool isShotLatched() const { return m_shotLatched; }
    double latchedYieldAnchorValue() const { return m_latchedYieldAnchorValue; }
    // The effective flow calibration multiplier the shot was PULLED at, or 0.0
    // ("not recorded"; 1.0 is a real multiplier and never stands in for it).
    // Latched because MainController::computeAutoFlowCalibration() runs at shot
    // end BEFORE MainController::onShotEnded() reaches saveShot(), and can write
    // a new per-profile multiplier first.
    //
    // CONSUMABLE, unlike the yield snapshot: onShotEnded() takes it before any
    // early return, so only the shot that latched it can claim it. latchForShot()
    // arms on every espressoCycleStarted, including rinses and start-then-stop
    // cycles that never save. A cycle aborted in preheat never reaches
    // onShotEnded(); latchForShot() zeroing unconditionally covers that. Do not
    // clear in releaseShotLatch(): that can fire before the save.
    double takeFlowCalibrationLatch() {
        return std::exchange(m_latchedFlowCalibration, 0.0);
    }

    // === Profile catalog === (rebuild-profile-picker)
    QVariantList availableProfiles() const;
    QVariantList allProfilesList() const;

    // Exact titles as stored in the catalog — the same strings
    // findProfileByTitle() compares against, so a QML membership test agrees
    // with what activation will actually resolve.
    QStringList installedProfileTitles() const {
        QStringList titles;
        titles.reserve(m_allProfiles.size());
        for (const ProfileInfo& info : m_allProfiles)
            titles.append(info.title);
        return titles;
    }
    const QList<ProfileInfo>& allProfiles() const { return m_allProfiles; }

    // === Profile CRUD ===
    Q_INVOKABLE QVariantMap getCurrentProfile() const;
    Q_INVOKABLE void markProfileClean();
    Q_INVOKABLE QString titleToFilename(const QString& title) const;
    Q_INVOKABLE QString findProfileByTitle(const QString& title) const;
    // Without a file read. Empty map when the title isn't installed. Keys:
    // filename, title, editorType
    // ("dflow"/"aflow"/"pressure"/"flow"/"advanced"), beverageType,
    // hasKnowledgeBase (bool), espressoTemperatureC, targetWeightG.
    Q_INVOKABLE QVariantMap profileCatalogInfoForTitle(const QString& title) const;
    // The picker's beverage bucket (Profile::beverageBucket) for a profile by
    // TITLE; empty when not installed. Lets QML exclude tea/maintenance
    // profiles without copying the beverage mapping.
    Q_INVOKABLE QString beverageBucketForTitle(const QString& title) const;
    Q_INVOKABLE bool profileExists(const QString& filename) const;
    Q_INVOKABLE void loadAutoLoadProfileIfNeeded();
    Q_INVOKABLE QString profileKnowledgeContent(const QString& profileTitle) const;

    // Whether the sparkle indicator should light for this profile. Asks the
    // CONTENT path, so the indicator and the dialog it opens cannot disagree.
    // A shot's persisted profileKbId is a different question: it is empty for
    // old rows and ambiguous shape matches, and ignores whether the profile is
    // still in the catalog.
    Q_INVOKABLE bool profileHasKnowledge(const QString& profileTitle) const;

    // Display names of the KB entries this profile matched, ONLY when it
    // matched more than one. The explanatory line around them is UI text, so
    // QML builds it where TranslationManager can reach it.
    Q_INVOKABLE QStringList profileKbCandidateNames(const QString& profileTitle) const;

    // See ProfileInfo::kbDerivedFrom. Takes a title because that is what a shot
    // stores; a deleted profile returns empty.
    Q_INVOKABLE QString profileKbDerivedFrom(const QString& profileTitle) const;

    // The dial-in differences between a profile and the bundled profile whose
    // knowledge is being shown for it (summarize-profile-changes-from-builtin).
    //
    // Keys: hasBase (bool), unchanged (bool), rows (QVariantList), and — only
    // when hasBase is true — baseTitle and baseKbId. Each row carries
    // { kind, unit, frameIndex, frameName, numeric, oldValue, newValue,
    // oldText, newText }; `unit` is NOT inferable downstream (the frame
    // limiter is a max flow on a pressure frame and a max pressure on a flow
    // frame).
    //
    //   hasBase false            - no comparison was possible; show nothing.
    //   hasBase true, unchanged  - an unmodified copy; the knowledge applies
    //                              unqualified, so say so.
    //   hasBase true, rows       - the differences.
    //
    // No user-visible text: `kind` is a stable id QML translates, and values
    // are raw so QML applies the user's temperature unit.
    Q_INVOKABLE QVariantMap profileDialInDiff(const QString& profileTitle) const;

    // Same, for a profile stored with a SHOT: a shot is compared against the
    // profile it was pulled with, not the catalog entry as edited since.
    // Unparseable JSON yields hasBase false.
    Q_INVOKABLE QVariantMap profileDialInDiffForJson(const QString& profileJson) const;
    Q_INVOKABLE bool deleteProfile(const QString& filename);
    Q_INVOKABLE QVariantMap getProfileByFilename(const QString& filename) const;

    // === Shared picker (profile-picker) ===================================
    //
    // ONE predicate, one facet counter, over the in-memory catalogue — see
    // design D3. `chips` is a plain map: favorites (bool),
    // sources (QStringList of "builtin"|"downloaded"|"mine"), beverages
    // (QStringList of "espresso"|"filter"|"tea"|"maintenance"). Groups combine
    // with OR internally and AND against each other and the search text;
    // an empty group matches everything. `allowedBeverageTypes` is the HOST
    // constraint (e.g. the wizard's drink type), separate from the beverages
    // chip group and applied even when that group is hidden. Entries are
    // shaped like allProfilesList()'s rows (profileInfoToVariantMap).
    Q_INVOKABLE QVariantList filterProfiles(const QVariantMap& chips, const QString& search,
                                            const QStringList& allowedBeverageTypes = {}) const;

    // The profile page's "Recently used" order, the one definition of it (the picker and
    // the Home Assistant profile select both use it): `pinnedFilename` first, then most
    // recent shot, then never-used A–Z. Entries are allProfilesList()-shaped rows.
    // QML callers must also read `profileUsage` in the binding: an invokable records no
    // dependency on it.
    Q_INVOKABLE QVariantList sortedByRecentUse(const QVariantList& entries,
                                               const QString& pinnedFilename) const;
    QStringList titlesByRecentUse(const QString& pinnedFilename) const;

    // Faceted count per chip id ("favorites", "builtin",
    // "downloaded", "mine", "espresso", "filter", "tea", "maintenance"): how many
    // profiles would match if THAT chip were also on, given the chips already
    // on and the search text (profile-picker "Faceted chip counts").
    Q_INVOKABLE QVariantMap facetCounts(const QVariantMap& chips, const QString& search,
                                        const QStringList& allowedBeverageTypes = {}) const;

    // The one favorite-toggle path. Adding also re-sorts under `alpha` mode;
    // removing moves nothing. Returns the new state.
    Q_INVOKABLE bool toggleFavoriteProfile(const QString& filename);

    // Views of src/core/drinktypes.h, the single source for the tea keyword
    // table and per-type default temps (add-recipe-wizard-tea).
    Q_INVOKABLE bool teaProfileMatchesType(const QString& profileTitle, const QString& teaType) const;
    Q_INVOKABLE double defaultTeaTempC(const QString& teaType) const;
    // Does the KB's roastAffinity say this profile suits the given roast level?
    // Same title/alias matching as the advisor's KB lookups. The roast level
    // is normalized ("Medium-Light" → "medium-light"); a localized string never
    // matches, so the tier just loses its KB chips.
    Q_INVOKABLE bool kbProfileSuitsRoast(const QString& profileTitle, const QString& roastLevel) const;
    // Relative grind direction between two profiles per the KB's UGS ordering
    // ("finer"/"coarser"/"same"; "" when either UGS is unknown). Direction
    // only — never a click count (the KB's own cross-profile rule).
    Q_INVOKABLE QString grindDirectionBetween(const QString& sourceProfileTitle,
                                              const QString& targetProfileTitle) const;
    // The KB id the catalog resolved for this title (title, editor type, then shape),
    // else the title alone. Empty when neither resolves or the shape is ambiguous.
    QString kbIdForTitle(const QString& profileTitle) const;
    // Installed-catalog lookup: profile title → normalized beverage_type
    // ("" when the title isn't installed). MCP/web recipe surfaces derive drink
    // type through this: a recipe referencing an INSTALLED profile carries no
    // profile JSON, so a tea profile would otherwise derive as espresso. The
    // snapshot is for background-thread closures: capture on the main thread,
    // pass by value (ProfileManager is main-thread-only).
    QString beverageTypeForTitle(const QString& profileTitle) const;
    QHash<QString, QString> beverageTypeByTitleSnapshot() const;
    // Exact-title snapshot used by ShotServer's recipe shot-plan projection.
    // Profile frames were already read during refreshProfiles(); request
    // handlers must not reopen profile files on the UI thread.
    QHash<QString, RecipeProfileDisplayNumbers> recipeProfileDisplaySnapshot() const;
    QHash<QString, WaterAmount::ProfileDefaults> recipeBrewDefaultsSnapshot() const;

    // === Read-only protection ===
    Q_INVOKABLE bool isCurrentProfileReadOnly() const;
    Q_INVOKABLE bool isBuiltInFilename(const QString& filename) const;

    // === Profile editing ===
    Q_INVOKABLE void uploadProfileFromParams(const QVariantMap& profileParams);
    Q_INVOKABLE QVariantMap getOrConvertProfileParams();
    Q_INVOKABLE void createNewDFlowProfile(const QString& title = "New D-Flow Profile");
    Q_INVOKABLE void createNewAFlowProfile(const QString& title = "New A-Flow Profile");
    Q_INVOKABLE void createNewPressureProfile(const QString& title = "New Pressure Profile");
    Q_INVOKABLE void createNewFlowProfile(const QString& title = "New Flow Profile");
    Q_INVOKABLE void createNewProfile(const QString& title = "New Profile");

    // === Frame operations (advanced editor) ===
    Q_INVOKABLE void addFrame(int afterIndex = -1);
    Q_INVOKABLE void deleteFrame(int index);
    Q_INVOKABLE void moveFrameUp(int index);
    Q_INVOKABLE void moveFrameDown(int index);
    Q_INVOKABLE void duplicateFrame(int index);
    Q_INVOKABLE void setFrameProperty(int index, const QString& property, const QVariant& value);
    Q_INVOKABLE QVariantMap getFrameAt(int index) const;
    Q_INVOKABLE int frameCount() const;

    // === Flow calibration ===
    void applyFlowCalibration();

    // Where the last upload request left the profile.
    enum class UploadState { Sent, WaitingForMachine, NotConnected };
    UploadState uploadState() const;

public slots:
    // Returns whether the REQUESTED profile became the active one. False when it
    // was refused as unreadable (the previously active profile is kept), and when
    // no profile of that name was found (the default is loaded instead) — in both
    // cases the machine is not brewing what the caller asked for.
    //
    // Not [[nodiscard]]: QML call sites get no diagnostic anyway, and six C++
    // sites would need `(void)`. The value exists for MCP, which has no screen.
    //
    // Only the refusal is shown (profileRefusedUnreadable drives
    // ProfileRefusedDialog.qml). The not-found half emits profileLoadFailed,
    // which has no handlers, so the switch to default is silent: a known gap.
    bool loadProfile(const QString& profileName);
    Q_INVOKABLE bool loadProfileFromJson(const QString& jsonContent);
    // The profile a shot or recipe names: the installed one, else its stored copy, which
    // is installed. False: neither could be loaded, and the current profile stands.
    bool loadProfileByTitleOrJson(const QString& title, const QString& json);
    void refreshProfiles();
    Q_INVOKABLE void uploadCurrentProfile();
    // Restore after maintenance; defer quietly until the device is idle.
    Q_INVOKABLE void restoreCurrentProfile();

    // Connect/reconnect variant: defers while the DE1 is still asleep, because
    // the connect sequence wakes the machine and would otherwise upload into
    // the wake transition. See the definition for the failure it prevents.
    void uploadCurrentProfileOnConnect();
    Q_INVOKABLE void uploadProfile(const QVariantMap& profileData);
    Q_INVOKABLE bool saveProfile(const QString& filename);
    Q_INVOKABLE bool saveProfileAs(const QString& filename, const QString& title);
    QVariantMap editorProfileDetail(const QString& sourceFilename) const;
    QVariantMap commitEditorDraft(const QString& sourceFilename, const QVariantMap& draft,
                                 const QString& expectedRevision, const QString& saveAsTitle,
                                 bool tryOnly, QString* reason, const QString& overwriteRevision = {});

    // Frames shift by the delta from espressoTemperature, the same anchor as the
    // live-brew override path (uploadCurrentProfile). Saves only when the profile
    // has a file; returns whether it reached disk.
    Q_INVOKABLE bool applyTemperatureToProfile(double newTemperature);

    // Adaptive temperature string for the shot-plan widget / Brew Settings dialog.
    // anchorTemp is the reference the delta tag is measured from (the profile's
    // espressoTemperature normally; the active recipe's own temp in recipe mode).
    // When hasOverride, a signed delta tag (overrideTemp - anchorTemp) is appended.
    // baselineShiftC shifts the shown frame temps to a non-profile baseline: when a
    // recipe is active its own temps are the baseline, so pass the recipe temp as
    // anchorTemp AND (recipeTemp - espressoTemperature) as baselineShiftC to render
    // the recipe's actual temps (e.g. "81 · 91°C") with no profile-relative delta.
    Q_INVOKABLE QString temperatureDisplay(double anchorTemp, bool hasOverride,
                                           double overrideTemp,
                                           double baselineShiftC = 0.0) const;
    // Same adaptive string, but for an EXPLICIT frame-temperature list instead
    // of the currently loaded profile's frames (recipe-relative-temp-offset):
    // recipe cards render THEIR OWN profile's temps, which are unrelated to
    // whatever profile the machine holds. stepTempsC is a plain number list
    // (QML array); an empty list falls back to anchorTemp alone.
    Q_INVOKABLE QString temperatureDisplayForSteps(const QVariantList& stepTempsC,
                                                   double anchorTemp, bool hasOverride,
                                                   double overrideTemp,
                                                   double baselineShiftC = 0.0) const;
    // Fed at startup and on every shot save (profile-usage-history). Re-sorts
    // favorites under `usage` mode; a no-op under `alpha`/`custom`.
    QVariantMap profileUsage() const { return m_profileUsage; }
    Q_INVOKABLE void setProfileUsage(const QVariantMap& usage);

    Q_INVOKABLE bool duplicateProfile(const QString& sourceFilename, const QString& newTitle);
    // Rename in place: changes only the profile's display title, keeping the same
    // filename (so favorites/auto-load/selected references stay valid). Built-in
    // profiles are read-only resources and cannot be renamed — use Copy instead.
    Q_INVOKABLE bool renameProfile(const QString& filename, const QString& newTitle);

    bool de1CommunicationFailure() const { return m_de1CommunicationFailure; }
    Q_INVOKABLE void acknowledgeDe1CommunicationFailure();

    bool profileUploadRetrying() const { return m_profileUploadRetrying; }

signals:
    void currentProfileChanged();
    void profileModifiedChanged();
    void targetWeightChanged();
    void profilesChanged();

    // uploadCurrentProfile() was blocked during an active phase.
    void profileUploadBlocked(const QString& phaseString, const QString& stackTrace);

    // No handlers; see loadProfile().
    void profileLoadFailed(const QString& filename);

    // Emitted when a profile was really deleted, carrying its TITLE: recipes
    // and shots reference profiles by title. Deletion changes what a title
    // resolves to without changing what is loaded, so currentProfileChanged
    // does not fire; owners decide (MainController deactivates a recipe pinned
    // to it). NOT emitted when deleteProfile() only removed a local override of
    // a built-in: the title still resolves, to the built-in.
    void profileDeleted(const QString& title);

    // Emitted when loadProfile() found the file but REFUSED it: this build
    // cannot promise the profile brews what it describes. The previous profile
    // stays active and main.qml opens ProfileRefusedDialog. The key lists are
    // raw because Profile::validationErrors() is untranslated English. Either
    // may be empty (no steps, or more than MAX_FRAMES), so the dialog must
    // handle "refused with no keys to name".
    void profileRefusedUnreadable(const QString& filename, const QString& title,
                                  const QStringList& unsupportedStepKeys,
                                  const QStringList& malformedValues);

    void de1CommunicationFailureChanged();
    void profileUploadRetryingChanged();

    // Emitted when an in-progress espresso shot is aborted because a profile
    // upload just failed with a retryable reason. The DE1 was running stale
    // frames; the UI should surface a toast/warning.
    void shotAbortedProfileUploadRetrying();

    // Emitted when loadAutoLoadProfileIfNeeded() finds the configured filename
    // no longer resolves to a favorite and clears it; QML shows a toast. Not
    // emitted by SettingsApp::removeFavoriteProfile / deleteProfile, where the
    // user's own UI already makes the change obvious.
    void autoLoadStaleCleared();

    void profileUsageChanged();

private:
    // favoriteProfiles() parses a JSON blob on every call; the filter and
    // facet passes read it once through this.
    QSet<QString> favoriteFilenameSet() const;

    // Re-sorts Settings.app.favoriteProfiles in place per the CURRENT
    // favoriteProfileOrder mode (profile-favorites-order): alpha sorts by
    // title, usage by m_profileUsage's lastTimestamp (never-used last, then
    // alpha), custom is a no-op. Re-syncs selectedFavoriteProfile by FILENAME
    // afterward — the resort is positional, identity must survive it.
    void resortFavorites();



    // Catalog lookup by title for the four KB surfaces. Returns nullptr when
    // no profile has that title, and also when two do and disagree about their
    // KB resolution — see the definition for why picking one is wrong.
    const ProfileInfo* findProfileByTitleForKb(const QString& profileTitle) const;

    // The non-consuming half of the four-step profile lookup: SAF storage, user
    // folder, downloaded folder, `:/profiles`. Returns an invalid Profile when
    // the filename is in none of them. loadProfile() keeps its own walk: it
    // CONSUMES m_profileJsonCache with take() and tracks an Origin, neither of
    // which a read-only query wants.
    Profile loadProfileByFilename(const QString& filename, bool* found = nullptr) const;
    bool persistUserProfile(const QString& filename, const Profile& profile);
    bool filenameTaken(const QString& filename) const;

    static QVariantMap dialInDiffFor(const Profile& p);


    // Current profile's frames with every temperature shifted so the reference
    // temperature (espressoTemperature) becomes targetTemp. Single source of truth
    // for the override delta, shared by the live-brew and save-to-profile paths.
    QList<ProfileFrame> framesShiftedToTemperature(double targetTemp) const;

    void loadDefaultProfile();

    // THE one place m_currentProfile is assigned. Every path that makes a profile current
    // goes through here, and `currentProfileAssignedOnlyBySetCurrentProfile`
    // (tst_profilemanager) fails the build if a new one does not. Wiring the load-time
    // pressure flow cap at de1app's two call sites alone left four others brewing uncapped.
    // `context` names the path in the log.
    void setCurrentProfile(Profile profile, const QString& context);

    // Pushes the stop targets. Inert while a shot is latched: MCP, MQTT and the web page
    // can load or edit a profile at any time, and the running shot keeps the weight and volume
    // it started with; releaseShotLatch() catches up. Settle brew overrides BEFORE calling
    // this, since targetWeight() reads them.
    void syncMachineStateToCurrentProfile();

    // Rewrite a just-loaded profile in the canonical encoding, but only where that
    // is provably lossless. Runs on load rather than as a one-time migration: the
    // user can drop a profile into the folder at any time, so a pass that completes
    // would miss every later arrival. `filePath` empty means the ProfileStorage
    // tier; its concrete file is resolved and written directly.
    // Built-in profiles are never passed here — `:/profiles/` is a read-only resource.
    void upgradeStoredEncoding(const QString& resolvedName,
                               const QString& filePath,
                               const Profile& loaded);

    // Reset brew overrides for a freshly loaded profile. After startup: clears the
    // temperature and an absolute yield, and a ratio when the beverage group
    // changes; a maintenance profile clears nothing. During startup, persisted
    // overrides survive unless they equal the incoming profile's own defaults.
    void resetBrewOverridesForLoadedProfile(const QString& outgoingName);
    // An edited temperature (any step's: the override shifts them all) or yield replaces
    // the override dialed over it; the other override stays. Call once the edit is in
    // m_currentProfile.
    void clearOverridesReplacedByEdit(const Profile& before);
    // Apply the loaded profile's recommended dose to the live dose — but only
    // when the dose ladder names the profile as the owner, i.e. no active
    // recipe or bag supplies one (dose-source-precedence). Also a no-op during
    // the startup load, where the ladder cannot yet be answered and the live
    // dose is already persisted.
    void applyRecommendedDoseIfProfileOwnsIt();
    void ensureProfileFolders();

    enum class WriteBack { Written, Refused, Failed, NotWritable };

    // Rewrites a profile over whichever stored copy it came from, but ONLY when
    // re-serializing it loses nothing. It reads the "before" bytes from the SAME
    // place the write will land, so the audit and the write cannot diverge. An
    // unreadable "before" is a REFUSAL, not a clean audit.
    //
    // `excludedKey` is dropped from both sides for a repair whose whole purpose is to
    // change one key. Refusal detail lands in *parityOut so each caller keeps its own
    // wording and log level.
    WriteBack writeProfileBackIfLossless(const QString& resolvedName, const QString& filePath,
                                         bool preferStorage, const Profile& profile,
                                         const QString& excludedKey, QStringList* parityOut);
    void createNewProfileWithEditorType(EditorType type, const QString& title);
    QString profilesPath() const;
    QString userProfilesPath() const;
    QString downloadedProfilesPath() const;

    Settings* m_settings = nullptr;
    DE1Device* m_device = nullptr;
    MachineState* m_machineState = nullptr;
    SteamHeaterPolicy* m_steamHeaterPolicy = nullptr;
    ProfileStorage* m_profileStorage = nullptr;

    Profile m_currentProfile;
    QStringList m_availableProfiles;
    QMap<QString, QString> m_profileTitles;      // filename -> display title
    QMap<QString, QString> m_profileJsonCache;   // populated by refreshProfiles, consumed by loadProfile
    QList<ProfileInfo> m_allProfiles;
    QVariantMap m_profileUsage;
    QString m_baseProfileName;
    QString m_previousProfileName;
    bool m_profileModified = false;
    bool m_profileUploadPending = false;
    bool m_profileRestorePending = false;
    bool m_uploadInFlight = false;
    bool m_uploadPendingAfterInFlight = false;  // True if a newer profile change arrived mid-upload
    bool m_startupLoadDone = false;

    // Shot latch state (add-yield-ratio-anchor Decision 9). While latched,
    // targetWeight() answers with m_latchedTargetG (the resolved grams the
    // shot started with) and brewByRatioDose() with m_latchedDoseG, so the
    // running shot's target is immune to every late write.
    bool m_shotLatched = false;
    double m_latchedDoseG = 0.0;
    double m_latchedTargetG = 0.0;
    // The anchor that produced m_latchedTargetG. Snapshot alongside it so the
    // shot record's intent and outcome can never disagree — see
    // hasShotSnapshot(). m_shotSnapshotValid is set on the first latch and
    // never cleared; m_shotLatched is the freeze flag and clears at shot end.
    bool m_shotSnapshotValid = false;
    Profile m_shotProfile;
    QString m_shotBaseProfileName;
    double m_latchedTemperatureC = 0.0;
    quint64 m_brewLoadGeneration = 0;
    QString m_brewBeverageGroup;  // Profile::beverageGroup of the last loaded drink profile
    QString m_brewProfileName;    // filename of the drink profile a cleaning run interrupted
    bool m_maintenanceSinceBrewLoad = false;  // the last load was cleaning/descale/calibrate
    QString m_latchedYieldMode = QStringLiteral("none");
    double m_latchedYieldAnchorValue = 0.0;
    // See takeFlowCalibrationLatch(). 0.0 = not recorded, never "1.0".
    double m_latchedFlowCalibration = 0.0;

    // A retryable upload failure (frame sequence mismatch, ACK timeout) arms the
    // timer with exponential backoff (constants in profilemanager.cpp). Success,
    // disconnect or supersede/queue-clear resets the counter.
    QTimer m_profileUploadRetryTimer;
    int m_profileUploadRetryAttempts = 0;
    QString m_lastUploadFailureReason;
    bool m_de1CommunicationFailure = false;
    // Cached (attempts > 0 && retry timer active) so NOTIFY fires exactly on change.
    bool m_profileUploadRetrying = false;
    void updateProfileUploadRetrying();

#ifdef DECENZA_TESTING
    friend class tst_ProfileManager;
    friend class tst_McpToolsProfiles;
    friend class tst_McpToolsWrite;
#endif
};

