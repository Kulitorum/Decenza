#pragma once

#include <QObject>
#include "appsettings.h"
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <optional>

// Forward-declared: settings.h includes this header.
class QJsonArray;
class QJsonObject;

class SettingsBrew : public QObject {
    Q_OBJECT

    // Espresso
    Q_PROPERTY(double targetWeight READ targetWeight WRITE setTargetWeight NOTIFY targetWeightChanged FINAL)
    Q_PROPERTY(double lastUsedRatio READ lastUsedRatio WRITE setLastUsedRatio NOTIFY lastUsedRatioChanged FINAL)
    // Ristretto / Normale / Lungo, for the ratioQuickSelect layout widget.
    Q_PROPERTY(double ratioPreset1 READ ratioPreset1 WRITE setRatioPreset1 NOTIFY ratioPreset1Changed FINAL)
    Q_PROPERTY(double ratioPreset2 READ ratioPreset2 WRITE setRatioPreset2 NOTIFY ratioPreset2Changed FINAL)
    Q_PROPERTY(double ratioPreset3 READ ratioPreset3 WRITE setRatioPreset3 NOTIFY ratioPreset3Changed FINAL)
    // YieldSpec::kMinRatio / kMaxRatio, so QML clamps to the C++ bound.
    Q_PROPERTY(double minRatio READ minRatio CONSTANT FINAL)
    Q_PROPERTY(double maxRatio READ maxRatio CONSTANT FINAL)
    // Empty dosing vessel, subtracted from the reading in "Get from scale".
    Q_PROPERTY(double doseCupTareWeight READ doseCupTareWeight WRITE setDoseCupTareWeight NOTIFY doseCupTareWeightChanged FINAL)
    // UI label "Weight-timed steaming". Calibrating a pitcher turns it on.
    Q_PROPERTY(bool milkAutoCaptureEnabled READ milkAutoCaptureEnabled WRITE setMilkAutoCaptureEnabled NOTIFY milkAutoCaptureEnabledChanged FINAL)
    Q_PROPERTY(bool doseCaptureSoundEnabled READ doseCaptureSoundEnabled WRITE setDoseCaptureSoundEnabled NOTIFY doseCaptureSoundEnabledChanged FINAL)
    // The milk weight a steam is planned for: a recipe's, or the last one measured.
    Q_PROPERTY(double lastSteamMilkG READ lastSteamMilkG WRITE setLastSteamMilkG NOTIFY lastSteamMilkGChanged FINAL)
    Q_PROPERTY(double lastSteamTimeS READ lastSteamTimeS WRITE setLastSteamTimeS NOTIFY lastSteamTimeSChanged FINAL)
    // The pitcher the last steam session was steamed with, so its pour can only
    // calibrate that pitcher. Empty = not a usable pour.
    Q_PROPERTY(QString lastSteamPitcherName READ lastSteamPitcherName WRITE setLastSteamPitcherName NOTIFY lastSteamPitcherNameChanged FINAL)
    // That pour's own milk weight. lastSteamMilkG cannot serve: recipe activation
    // overwrites it with the recipe's planned milk.
    Q_PROPERTY(double lastSteamPourMilkG READ lastSteamPourMilkG WRITE setLastSteamPourMilkG NOTIFY lastSteamPourMilkGChanged FINAL)

    // Steam
    Q_PROPERTY(double steamTemperature READ steamTemperature WRITE setSteamTemperature NOTIFY steamTemperatureChanged FINAL)
    Q_PROPERTY(int steamTimeout READ steamTimeout WRITE setSteamTimeout NOTIFY steamTimeoutChanged FINAL)
    Q_PROPERTY(int steamFlow READ steamFlow WRITE setSteamFlow NOTIFY steamFlowChanged FINAL)
    // Session-only (no QSettings backing), set during descaling. The setter is
    // Q_INVOKABLE rather than WRITE so the API doesn't pretend it persists.
    Q_PROPERTY(bool steamDisabled READ steamDisabled NOTIFY steamDisabledChanged FINAL)
    // Two settings, not one three-way choice, because they compose:
    //   keepWarmWhenIdle — is the heater warm when nothing else has an opinion?
    //   letRecipeDecide  — may the active recipe's pitcher override that?
    // SteamHeaterPolicy is the one place they are resolved.
    Q_PROPERTY(bool keepWarmWhenIdle READ keepWarmWhenIdle WRITE setKeepWarmWhenIdle NOTIFY keepWarmWhenIdleChanged FINAL)
    Q_PROPERTY(bool letRecipeDecide READ letRecipeDecide WRITE setLetRecipeDecide NOTIFY letRecipeDecideChanged FINAL)
    // °C, for every pitcher. 0 = off. Used only while a milk probe reads.
    Q_PROPERTY(double milkTargetC READ milkTargetC WRITE setMilkTargetC NOTIFY milkTargetCChanged FINAL)
    Q_PROPERTY(int steamAutoFlushSeconds READ steamAutoFlushSeconds WRITE setSteamAutoFlushSeconds NOTIFY steamAutoFlushSecondsChanged FINAL)

    // Steam pitcher presets
    Q_PROPERTY(QVariantList steamPitcherPresets READ steamPitcherPresets NOTIFY steamPitcherPresetsChanged FINAL)
    Q_PROPERTY(int selectedSteamPitcher READ selectedSteamPitcher WRITE setSelectedSteamCup NOTIFY selectedSteamPitcherChanged FINAL)
    // Notified by the presets change too: the built-in's display position is one
    // past the last real preset, so it moves when the count does.
    Q_PROPERTY(int selectedSteamPitcherDisplayIndex READ selectedSteamPitcherDisplayIndex
               NOTIFY selectedSteamPitcherDisplayIndexChanged FINAL)

    // Hot water
    Q_PROPERTY(double waterTemperature READ waterTemperature WRITE setWaterTemperature NOTIFY waterTemperatureChanged FINAL)
    Q_PROPERTY(int waterVolume READ waterVolume WRITE setWaterVolume NOTIFY waterVolumeChanged FINAL)
    Q_PROPERTY(QString waterVolumeMode READ waterVolumeMode WRITE setWaterVolumeMode NOTIFY waterVolumeModeChanged FINAL)
    Q_PROPERTY(double hotWaterSawOffset READ hotWaterSawOffset WRITE setHotWaterSawOffset NOTIFY hotWaterSawOffsetChanged FINAL)
    Q_PROPERTY(int hotWaterSawSampleCount READ hotWaterSawSampleCount WRITE setHotWaterSawSampleCount NOTIFY hotWaterSawSampleCountChanged FINAL)

    // Hot water vessel presets
    Q_PROPERTY(QVariantList waterVesselPresets READ waterVesselPresets NOTIFY waterVesselPresetsChanged FINAL)
    Q_PROPERTY(int selectedWaterVessel READ selectedWaterVessel WRITE setSelectedWaterCup NOTIFY selectedWaterVesselChanged FINAL)

    // Flush presets
    Q_PROPERTY(QVariantList flushPresets READ flushPresets NOTIFY flushPresetsChanged FINAL)
    Q_PROPERTY(int selectedFlushPreset READ selectedFlushPreset WRITE setSelectedFlushPreset NOTIFY selectedFlushPresetChanged FINAL)
    Q_PROPERTY(double flushFlow READ flushFlow WRITE setFlushFlow NOTIFY flushFlowChanged FINAL)
    Q_PROPERTY(double flushSeconds READ flushSeconds WRITE setFlushSeconds NOTIFY flushSecondsChanged FINAL)

    // Temperature override (persistent)
    Q_PROPERTY(double temperatureOverride READ temperatureOverride WRITE setTemperatureOverride NOTIFY temperatureOverrideChanged FINAL)
    Q_PROPERTY(bool hasTemperatureOverride READ hasTemperatureOverride NOTIFY temperatureOverrideChanged FINAL)

    // The SESSION YIELD ANCHOR (add-yield-ratio-anchor): {value, mode}, mode
    // "none" | "absolute" | "ratio" (src/core/yieldspec.h). The value is in its
    // mode's unit: grams, or a dose multiplier. The property setter anchors
    // grams; ratio writers use setBrewRatioAnchor(). hasBrewYieldOverride is
    // mode != none, never inferred by comparing grams against the profile target.
    Q_PROPERTY(double brewYieldOverride READ brewYieldOverride WRITE setBrewYieldOverride NOTIFY brewOverridesChanged FINAL)
    Q_PROPERTY(QString brewYieldMode READ brewYieldMode NOTIFY brewOverridesChanged FINAL)
    Q_PROPERTY(bool hasBrewYieldOverride READ hasBrewYieldOverride NOTIFY brewOverridesChanged FINAL)

    // Stop-at-volume gating when a BLE scale provides weight data
    Q_PROPERTY(bool ignoreVolumeWithScale READ ignoreVolumeWithScale WRITE setIgnoreVolumeWithScale NOTIFY ignoreVolumeWithScaleChanged FINAL)

public:
    enum class PresetMutationResult {
        Applied,
        NoChange,
        Invalid,
        Unreadable
    };
    Q_ENUM(PresetMutationResult)

    explicit SettingsBrew(QObject* parent = nullptr);

    // Espresso
    double targetWeight() const;
    void setTargetWeight(double weight);

    double lastUsedRatio() const;
    void setLastUsedRatio(double ratio);

    double ratioPreset1() const;
    void setRatioPreset1(double r);
    double ratioPreset2() const;
    void setRatioPreset2(double r);
    double ratioPreset3() const;
    void setRatioPreset3(double r);

    double doseCupTareWeight() const;
    void setDoseCupTareWeight(double weight);

    bool milkAutoCaptureEnabled() const;
    void setMilkAutoCaptureEnabled(bool enabled);
    bool doseCaptureSoundEnabled() const;
    void setDoseCaptureSoundEnabled(bool enabled);

    double lastSteamMilkG() const;
    void setLastSteamMilkG(double g);
    double lastSteamTimeS() const;
    void setLastSteamTimeS(double s);

    QString lastSteamPitcherName() const;
    void setLastSteamPitcherName(const QString& name);
    double lastSteamPourMilkG() const;
    void setLastSteamPourMilkG(double g);

    // Steam
    double steamTemperature() const;
    void setSteamTemperature(double temp);

    int steamTimeout() const;
    void setSteamTimeout(int timeout);

    int steamFlow() const;
    void setSteamFlow(int flow);

    bool steamDisabled() const;
    Q_INVOKABLE void setSteamDisabled(bool disabled);

    bool keepWarmWhenIdle() const;
    void setKeepWarmWhenIdle(bool keep);

    bool letRecipeDecide() const;
    void setLetRecipeDecide(bool let);

    // de1app's range (Streamline skin.tcl) and its default, 60 (machine.tcl).
    static constexpr double MinMilkTargetC = 30.0;
    static constexpr double MaxMilkTargetC = 85.0;
    double milkTargetC() const;
    void setMilkTargetC(double celsius);  // below the minimum is off
    void stepMilkTargetC(double delta);   // stops at the minimum, never turns it off

    int steamAutoFlushSeconds() const;
    void setSteamAutoFlushSeconds(int seconds);

    // The stored presets PLUS a synthetic "Heater off" entry, never written to
    // steam/pitcherPresets, so no mutator or backup touches it. It has no stored
    // name: the view translates its label, since a persisted name would go stale
    // on a language change and is what recipes would match on.
    //
    // Appended LAST so every stored index still addresses the same real preset;
    // first would create two index spaces (stored vs displayed).
    //
    // Selecting it stores HeaterOffPitcherIndex, so adding or removing a
    // pitcher cannot invalidate the selection.
    QVariantList steamPitcherPresets() const;
    int selectedSteamPitcher() const;
    void setSelectedSteamCup(int index);

    // For host operations that must tell a write from the void mutators' silent
    // rejections. `secondsPerGram` unset stores no rate (uncalibrated).
    PresetMutationResult tryAddSteamPitcherPreset(const QString& name, int duration,
                                                   int flow, double temperature,
                                                   std::optional<double> secondsPerGram = std::nullopt);
    // A pitcher's steam rate, seconds per gram of milk. 0 = uncalibrated; negative
    // stores 0. Callers taking user input bound it to kMaxSecondsPerGram.
    PresetMutationResult trySetSteamPitcherSecondsPerGram(int index, const QString& expectedName,
                                                           double secondsPerGram);
    // Rate = timeSec / milkG from one observed steam. Turns weight-timed steaming on.
    PresetMutationResult tryCalibrateSteamPitcher(int index, const QString& expectedName,
                                                   double milkG, double timeSec);
    double steamRateForNewPitcher() const;
    // Only pitchers with no rate of their own. False (nothing written) when the
    // stored presets could not be read.
    bool seedSteamPitcherRates(double secondsPerGram);
    PresetMutationResult tryUpdateSteamPitcherPreset(int index, const QString& name,
                                                      int duration, int flow, double temperature);
    PresetMutationResult trySetSteamPitcherDuration(int index, const QString& expectedName,
                                                     int duration);
    PresetMutationResult trySetSteamPitcherFlow(int index, const QString& expectedName,
                                                 int flow);
    PresetMutationResult trySetSteamPitcherTemperature(int index, const QString& expectedName,
                                                        double temperatureC);
    PresetMutationResult tryRenameSteamPitcherPreset(int index, const QString& expectedName,
                                                      const QString& newName);
    PresetMutationResult tryRemoveSteamPitcherPreset(int index, const QString& expectedName);
    PresetMutationResult tryMoveSteamPitcherPreset(int from, const QString& expectedFromName,
                                                    int to, const QString& expectedToName);
    PresetMutationResult trySetSteamPitcherWeight(int index, const QString& expectedName,
                                                   double weightG);

    // Sentinel selection value for the built-in entry. -1 is free: it is what
    // getSteamPitcherPreset() already treats as out of range.
    static constexpr int HeaterOffPitcherIndex = -1;
    Q_INVOKABLE bool isHeaterOffPitcher(int index) const;
    static bool isHeaterOffPitcher(const QVariantMap& preset);

    // Shared by the name reservation that stops a user pitcher rendering
    // identically to the built-in, and the MCP surface's synthetic row.
    static QString heaterOffEnglishLabel();

    // The row of steamPitcherPresets(), which pill rows, MCP `list` and screen
    // readers work in. The stored built-in is a positionless sentinel, so a
    // positional comparison against it silently matches nothing.
    //
    // A property, not an invokable: a binding calling an invokable records no
    // dependency and would freeze.
    int selectedSteamPitcherDisplayIndex() const;

    // Legacy parked selection, retained only to discard settings from older versions.
    static constexpr int NoStandingPitcher = -2;
    int standingSteamPitcher() const;
    void setStandingSteamPitcher(int index);
    // Keep selections on the same preset when the array changes.
    static int shiftedForRemoval(int index, int removedIndex);
    static int shiftedForMove(int index, int from, int to);
    // For lists with no "Heater off": a deleted selection passes to the preset that took its place.
    static int selectionAfterRemoval(int index, int removedIndex, qsizetype remaining);

    // A recipe with no pitcher leaves the current selection unchanged.
    int resolveRecipePitcherOverride(int recipeIndex);

    static QVariantMap heaterOffPitcherEntry();
    // REAL presets only; iterate the stored list with this, not
    // steamPitcherPresets().size().
    Q_INVOKABLE int steamPitcherCount() const;

    // THE definition of "apply this pitcher" to the live steam settings. Here
    // rather than in MainController so the MCP preset tests, which link no
    // MainController, can observe apply-on-select.
    //
    // `milkG`: the session's captured milk, or 0.
    enum class PitcherApply {
        Applied,
        HeaterOff,  // the built-in entry — nothing written, caller turns the heater off
        Missing     // stale index — nothing written
    };
    PitcherApply applySteamPitcherValues(int index, double milkG);

    Q_INVOKABLE void updateSteamPitcherPreset(int index, const QString& name, int duration, int flow, double temperature = 160.0);
    Q_INVOKABLE void removeSteamPitcherPreset(int index);
    Q_INVOKABLE QVariantMap getSteamPitcherPreset(int index) const;
    // The selected pitcher and last milk weight as a recipe or shot stores them.
    QJsonObject selectedSteamBlock() const;
    // As waterVesselNameTaken: for a dialog to check before it calls a setter.
    Q_INVOKABLE bool steamPitcherNameTaken(const QString& name, int ignoreIndex = -1) const;
    Q_INVOKABLE void setSteamPitcherWeight(int index, double weightG);
    // Legacy reference milk weight. Stored and round-tripped; scales nothing.
    Q_INVOKABLE void setSteamPitcherCalibration(int index, double calibMilkG);
    // Single source of truth for weight-timed steam scaling: seconds clamped to
    // [5,120], or 0 ("use the preset's fixed duration") when weight-timing is
    // off, the preset is missing/disabled/uncalibrated, or an input is <= 0.
    Q_INVOKABLE int scaledSteamTime(int index, double milkG) const;
    // scaledSteamTime(), else the preset's fixed duration (0 for a missing or
    // disabled preset). Steam-start and milk auto-capture use scaledSteamTime()
    // only: they must never replace a manually-adjusted or already-scaled
    // timeout with the base duration.
    Q_INVOKABLE int effectiveSteamDurationSec(int index, double milkG) const;

    // Hot water
    double waterTemperature() const;
    void setWaterTemperature(double temp);

    int waterVolume() const;
    void setWaterVolume(int volume);

    QString waterVolumeMode() const;  // "weight" or "volume"
    void setWaterVolumeMode(const QString& mode);

    // 0 in "weight" mode, disabling the DE1 flowmeter auto-stop (the scale
    // stops it). Only sendShotSettings() (controllers/shotsettings.h) sends it.
    int effectiveHotWaterVolume() const;

    double hotWaterSawOffset() const;
    void setHotWaterSawOffset(double offset);
    int hotWaterSawSampleCount() const;
    void setHotWaterSawSampleCount(int count);

    // Hot water vessel presets
    QVariantList waterVesselPresets() const;
    int selectedWaterVessel() const;
    void setSelectedWaterCup(int index);

    Q_INVOKABLE void addWaterVesselPreset(const QString& name, int volume, const QString& mode = "weight", int flowRate = 40, double temperature = 85.0);
    Q_INVOKABLE void updateWaterVesselPreset(int index, const QString& name, int volume, const QString& mode = "weight", int flowRate = 40, double temperature = 85.0);
    Q_INVOKABLE void removeWaterVesselPreset(int index);
    Q_INVOKABLE void moveWaterVesselPreset(int from, int to);
    Q_INVOKABLE QVariantMap getWaterVesselPreset(int index) const;
    // For a dialog to check first: the setters above reject a clash silently.
    // ignoreIndex is the preset being renamed; -1 when adding.
    Q_INVOKABLE bool waterVesselNameTaken(const QString& name, int ignoreIndex = -1) const;

    // Flush
    QVariantList flushPresets() const;
    int selectedFlushPreset() const;
    void setSelectedFlushPreset(int index);

    double flushFlow() const;
    void setFlushFlow(double flow);

    double flushSeconds() const;
    void setFlushSeconds(double seconds);

    Q_INVOKABLE void addFlushPreset(const QString& name, double flow, double seconds);
    Q_INVOKABLE void updateFlushPreset(int index, const QString& name, double flow, double seconds);
    Q_INVOKABLE void removeFlushPreset(int index);
    Q_INVOKABLE void moveFlushPreset(int from, int to);
    Q_INVOKABLE QVariantMap getFlushPreset(int index) const;

    // Temperature override (persistent)
    double temperatureOverride() const;
    void setTemperatureOverride(double temp);
    bool hasTemperatureOverride() const;
    Q_INVOKABLE void clearTemperatureOverride();

    // Brew parameter overrides (persistent) — the session yield anchor.
    double brewYieldOverride() const;   // in its mode's unit
    QString brewYieldMode() const;      // "none" | "absolute" | "ratio"
    // <= 0 clears the anchor (mode -> "none"). Grams clamp to [1, 500].
    void setBrewYieldOverride(double yield);
    // <= 0 clears. Clamped by YieldSpec::clampRatio.
    Q_INVOKABLE void setBrewRatioAnchor(double ratio);
    double minRatio() const;
    double maxRatio() const;
    // Recipe/bag activation: mode normalized, value clamped per mode.
    void setBrewYieldAnchor(double value, const QString& mode);
    bool hasBrewYieldOverride() const;  // == mode != "none"
    Q_INVOKABLE void clearAllBrewOverrides();
    // Profile-load reset. `keepRatioAnchor` is false when the beverage group
    // changes (#1941). Explicit Clear, profile edit and new profile use
    // clearAllBrewOverrides().
    void clearProfileScopedBrewOverrides(bool keepRatioAnchor);

    // Stop-at-volume gating
    bool ignoreVolumeWithScale() const;
    void setIgnoreVolumeWithScale(bool enabled);

signals:
    void targetWeightChanged();
    void lastUsedRatioChanged();
    void ratioPreset1Changed();
    void ratioPreset2Changed();
    void ratioPreset3Changed();
    void doseCupTareWeightChanged();
    void milkAutoCaptureEnabledChanged();
    void doseCaptureSoundEnabledChanged();
    void lastSteamMilkGChanged();
    void lastSteamTimeSChanged();
    void lastSteamPitcherNameChanged();
    void lastSteamPourMilkGChanged();
    void steamTemperatureChanged();
    void steamTimeoutChanged();
    void steamFlowChanged();
    void steamDisabledChanged();
    void keepWarmWhenIdleChanged();
    void letRecipeDecideChanged();
    void milkTargetCChanged();
    void steamAutoFlushSecondsChanged();
    void steamPitcherPresetsChanged();
    void selectedSteamPitcherChanged();
    void selectedSteamPitcherDisplayIndexChanged();
    void waterTemperatureChanged();
    void waterVolumeChanged();
    void waterVolumeModeChanged();
    void hotWaterSawOffsetChanged();
    void hotWaterSawSampleCountChanged();
    void waterVesselPresetsChanged();
    void selectedWaterVesselChanged();
    void flushPresetsChanged();
    void selectedFlushPresetChanged();
    void flushFlowChanged();
    void flushSecondsChanged();
    void temperatureOverrideChanged();
    void brewOverridesChanged();
    void ignoreVolumeWithScaleChanged();

private:
    PresetMutationResult updateSteamPitcherPresetFields(int index,
                                                         const QString& expectedName,
                                                         const QJsonObject& fields,
                                                         bool allowNameChange);
    // `verb` completes "the built-in Heater off entry cannot be <verb>".
    bool rejectsBuiltInPitcher(int index, const char* verb) const;
    // Heater off, stale indexes, and legacy presets without a temperature leave
    // the global temperature untouched.
    void syncSelectedSteamPitcherTemperature();

    mutable AppSettings m_settings;

    bool m_steamDisabled = false;

    // Cached so getters don't hit QSettings.
    double m_temperatureOverride = 0.0;
    bool m_hasTemperatureOverride = false;
    double m_brewYieldOverride = 0.0;
    QString m_brewYieldMode;  // normalized; "none" when no anchor is armed

    // Emits brewOverridesChanged once.
    void writeBrewYieldAnchor(double value, const QString& mode);

    // `parseFailed` exists because unreadable bytes otherwise read as an absent
    // key (both an empty array), and the next writer SAVES OVER the bytes it
    // could not read. Mutators check it and refuse to write.
    QJsonArray readPresetArray(const QString& key, bool* parseFailed = nullptr) const;

    // Case-insensitive, trimmed. ignoreIndex is the entry being renamed; -1
    // when adding.
    static bool nameTakenIn(const QJsonArray& arr, const QString& name, int ignoreIndex);
};
