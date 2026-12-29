// MCP tools for the app's settings, calibration, themes, MQTT and backups: tables naming the values
// the settings screens show, read from and written through the services behind those screens. Each
// service checks its own values, so nothing here repeats a limit except to describe it.

#include "mcptoolregistry.h"
#include "mcptools.h"
#include "../ble/de1device.h"
#include "../controllers/profilemanager.h"
#include "../core/settings.h"
#include "../core/settings_calibration.h"
#include "../core/settings_dye.h"
#include "../core/settings_theme.h"
#include "rep_aisettingsservice_source.h"
#include "rep_backupservice_source.h"
#include "rep_calibrationservice_source.h"
#include "rep_flowcalibrationservice_source.h"
#include "rep_historyservice_source.h"
#include "rep_languageservice_source.h"
#include "rep_mqttservice_source.h"
#include "../remote/mqttservicepolicy.h"
#include "rep_recipecontextservice_source.h"
#include "rep_settingspreferencesservice_source.h"
#include "rep_shotuploadservice_source.h"
#include "rep_steamservice_source.h"
#include "rep_thememanagementservice_source.h"

#include <QJsonArray>

namespace {

using Done = std::function<void(const QString& refusal)>;  // empty: accepted

// Where a group of settings lives: one service's current values, and its way of changing one.
struct Store {
    std::function<QVariantMap()> values;
    std::function<void(const QString& key, const QVariant& value, const Done& done)> write;
};

struct Setting {
    const char* name;
    const char* key;  // the service's
    const char* about;
    double scale = 1;  // the service's value = ours × scale
    const char* writeKey = nullptr;  // null: `key`; empty: read only
};

struct Group {
    QString category;
    Store store;
    QVector<Setting> settings;
};

Store preferenceStore(const McpServices& services)
{
    auto* preferences = services.preferences;
    return {[=] { return preferences->preferences(); },
            [=](const QString& key, const QVariant& value, const Done& done) {
                const QString domain = key.section('.', 0, 0);
                mcpCallService(preferences, &SettingsPreferencesStateSource::preferenceCompleted,
                    [=](const QString& id) {
                        preferences->setPreference(id, domain, key.section('.', 1), value,
                                                   preferences->revisions().value(domain).toULongLong());
                    },
                    [=](const QString&, const QString&, bool, quint64, const QString& reason) { done(reason); });
            }};
}

Store brewStore(const McpServices& services)
{
    auto* context = services.recipeContext;
    return {[=] { return context->preferences(); },
            [=](const QString& key, const QVariant& value, const Done& done) {
                mcpCallService(context, &RecipeContextStateSource::preferenceCompleted,
                    [=](const QString& id) { context->setPreference(id, key, value, context->revision()); },
                    [=](const QString&, bool, const QVariantMap&, const QString& reason) { done(reason); });
            }};
}

Store historyStore(const McpServices& services)
{
    auto* history = services.history;
    return {[=] {
                QVariantMap values = history->preferences();
                values.insert("sort", QVariantMap{{"field", values.value("sortField")},
                                                  {"direction", values.value("sortDirection")}});
                return values;
            },
            [=](const QString& key, const QVariant& value, const Done& done) {
                mcpCallService(history, &HistoryStateSource::operationCompleted,
                    [=](const QString& id) { history->setPreference(id, key, value, history->preferencesRevision()); },
                    [=](const QString&, bool, const QVariantMap&, const QString& reason) { done(reason); });
            }};
}

Store aiModelStore(const McpServices& services)
{
    auto* ai = services.aiSettings;
    const Store preferences = preferenceStore(services);
    return {[=] {
                const QVariantMap snapshot = ai->snapshot();
                return QVariantMap{{"model", snapshot.value("currentModelName")},
                                   {"models", snapshot.value("models." + snapshot.value("provider").toString())}};
            },
            [=](const QString&, const QVariant& value, const Done& done) {
                preferences.write("ai.providerModel",
                    QVariantMap{{"providerId", preferences.values().value("ai.aiProvider")}, {"modelId", value}}, done);
            }};
}

Store languageStore(const McpServices& services)
{
    auto* language = services.language;
    return {[=] { return language->snapshot(); },
            [=](const QString&, const QVariant& value, const Done& done) {
                mcpCallService(language, &LanguageStateSource::operationCompleted,
                    [=](const QString& id) { language->execute(id, "selectLanguage", {{"code", value}}); },
                    [=](const QString&, bool, const QVariantMap&, const QString& reason) { done(reason); });
            }};
}

// Three values no screen's service holds.
Store directStore(const McpServices& services)
{
    Settings* settings = services.settings;
    DE1Device* device = services.device;
    return {[=]() -> QVariantMap {
                return {{"brightness", settings->theme()->screenBrightness()},
                        {"notes", settings->dye()->dyeShotNotes()},
                        {"serial", device->simulatedSerialNumber()}};
            },
            [=](const QString& key, const QVariant& value, const Done& done) {
                const bool text = value.typeId() == QMetaType::QString;
                if (key == "brightness" && value.toDouble() >= 0 && value.toDouble() <= 1 && !text)
                    settings->theme()->setScreenBrightness(value.toDouble());
                else if (key == "notes" && text)
                    settings->dye()->setDyeShotNotes(value.toString());
                else if (key == "serial" && text)
                    device->setSimulatedSerialNumber(value.toString());
                else
                    return done(QStringLiteral("invalid"));
                done({});
            }};
}

Store milkStore(const McpServices& services)
{
    auto* steam = services.steam;
    return {[=]() -> QVariantMap {
                if (!steam->milkProbePresent())
                    return {};
                return {{"target", steam->milkTargetC()}};
            },
            [=](const QString&, const QVariant& value, const Done& done) {
                done(steam->execute("set-milk-target", {{"value", value}, {"expectedValue", steam->milkTargetC()}},
                                    {}).value("message").toString());
            }};
}

Store uploadAccountStore(const McpServices& services)
{
    auto* uploads = services.shotUploads;
    return {[=]() -> QVariantMap {
                const QVariantMap snapshot = uploads->snapshot();
                return {{"decentState", snapshot.value("decent").toMap().value("state")},
                        {"visualizerConnected", snapshot.value("visualizer").toMap().value("connected")}};
            },
            {}};
}

Store calibrationStore(const McpServices& services)
{
    auto* calibration = services.calibration;
    return {[=] { return calibration->snapshot(); },
            [=](const QString& key, const QVariant& value, const Done& done) {
                const bool isSwitch = key.startsWith("set");
                mcpCallService(calibration, &CalibrationStateSource::operationCompleted,
                    [=](const QString& id) {
                        calibration->execute(id, isSwitch ? key : QStringLiteral("setHeaterValue"),
                                             isSwitch ? QVariantMap{{"enabled", value}}
                                                      : QVariantMap{{"name", key}, {"value", value}},
                                             calibration->revision());
                    },
                    [=](const QString&, bool, const QVariantMap&, const QString& reason, qint64) { done(reason); });
            }};
}

Store flowMultiplierStore(const McpServices& services)
{
    auto* flow = services.flowCalibration;
    return {[=] { return QVariantMap{{"multiplier", flow->savedMultiplier()}}; },
            [=](const QString&, const QVariant& value, const Done& done) {
                mcpCallService(flow, &FlowCalibrationStateSource::operationCompleted,
                    [=](const QString& id) { flow->save(id, value.toDouble(), flow->calibrationRevision()); },
                    [=](const QString&, bool, const QVariantMap&, const QString& reason) { done(reason); });
            }};
}

Store themeStore(const McpServices& services)
{
    auto* themes = services.themes;
    return {[=] {
                QVariantMap values = themes->editorSettings();
                values.insert({{"themeMode", themes->themeMode()},
                               {"darkThemeName", themes->darkThemeName()},
                               {"lightThemeName", themes->lightThemeName()},
                               {"activeThemeName", themes->activeThemeName()},
                               {"darkMode", themes->darkMode()},
                               {"themeNames", themes->themeNames()},
                               {"glassChrome", themes->glassChrome()},
                               {"backgroundSource", themes->backgroundSource()},
                               {"backgroundPreset", themes->backgroundPreset()},
                               {"backgroundPresets", themes->backgroundPresets()},
                               {"backgroundPattern", themes->backgroundPattern()},
                               {"backgroundPatterns", themes->backgroundPatterns()},
                               {"activeColors", themes->activeColors()}});
                return values;
            },
            [=](const QString& operation, const QVariant& value, const Done& done) {
                mcpCallService(themes, &ThemeManagementStateSource::operationCompleted,
                    [=](const QString& id) {
                        themes->executeSetting(id, operation, {{"value", value}}, themes->revision());
                    },
                    [=](const QString&, bool, qint64, const QVariantMap&, const QString& reason) { done(reason); });
            }};
}

Store mqttStore(const McpServices& services)
{
    auto* mqtt = services.mqtt;
    return {[=] { return mqtt->snapshot(); },
            [=](const QString& key, const QVariant& value, const Done& done) {
                mcpCallService(mqtt, &MqttStateSource::operationCompleted,
                    [=](const QString& id) {
                        mqtt->execute(id, "setPreference", {{"name", key}, {"value", value}}, mqtt->revision());
                    },
                    [=](const QString&, bool, const QVariantMap&, const QString& reason, qint64) { done(reason); });
            }};
}

// The AI's own access and confirmation levels, passwords, keys and remote access are not here: only
// a person at the app may change those.
QVector<Group> settingGroups(const McpServices& services)
{
    const Store preferences = preferenceStore(services);
    const Store brew = brewStore(services);
    return {
        {"machine", preferences,
         {{"autoSleepMinutes", "screensaver.autoSleepMinutes", "idle time before sleep, 0-240 in steps of 5; 0 never"},
          {"autoWakeEnabled", "screensaver.autoWakeEnabled", "wake the machine on a schedule"},
          {"autoWakeSchedule", "screensaver.autoWakeSchedule",
           "7 rows, Monday first, each {enabled, hour, minute}; send all 7"},
          {"autoWakeStayAwakeEnabled", "screensaver.autoWakeStayAwakeEnabled", "stay awake after a scheduled wake"},
          {"autoWakeStayAwakeMinutes", "screensaver.autoWakeStayAwakeMinutes", "15-720 in steps of 15"},
          {"waterRefillPointMm", "app.waterRefillPoint", "water level that asks for a refill, 3-70"},
          {"waterLevelDisplayUnit", "app.waterLevelDisplayUnit", "percent or ml"},
          {"backflushReminderShots", "hardware.backflushReminderShots", "shots until a backflush reminder, 0-200; 0 never"},
          {"shotsSinceCleaning", "hardware.shotsSinceCleaning", "shots since the last cleaning run; set 0 to reset"},
          {"refillKitOverride", "app.refillKitOverride", "refill kit: 0 off, 1 on, 2 detected"},
          {"usbChargerEnabled", "battery.usbChargerEnabled", "charge this device from the machine's USB port"},
          {"chargingMode", "battery.chargingMode", "0 always on, 1 keep 55-65 %, 2 keep 90-95 %"}}},
        {"steam", preferences,
         {{"keepWarmWhenIdle", "brew.keepWarmWhenIdle", "keep the steam heater warm while idle"},
          {"letRecipeDecide", "brew.letRecipeDecide", "let the active recipe's pitcher decide the steam heater"},
          {"steamAutoFlushSeconds", "brew.steamAutoFlushSeconds", "purge the wand after steaming, 0-60; 0 off"},
          {"steamTwoTapStop", "hardware.steamTwoTapStop", "first tap stops steaming, second purges"}}},
        {"steam", milkStore(services),
         {{"milkTargetC", "target", "milk temperature that ends steaming, 30-85; 0 off"}}},
        {"brew", brew,
         {{"ratioPreset1", "ratioPreset1", "ratio button 1: yield as a multiple of the dose"},
          {"ratioPreset2", "ratioPreset2", "ratio button 2"},
          {"ratioPreset3", "ratioPreset3", "ratio button 3"},
          {"doseCupTareWeightG", "doseCupTareWeight", "empty dose cup, taken off a dose read from the scale, 0-1000"},
          {"doseCaptureSoundEnabled", "doseCaptureSoundEnabled", "a sound when a dose is read from the scale"},
          {"barista", "dyeBarista", "name saved with each shot"}}},
        {"scale", preferences,
         {{"keepScaleOn", "connections.keepScaleOn", "keep the scale on while the machine sleeps"},
          {"useFlowScale", "connections.useFlowScale", "estimate weight from flow when no scale is connected"},
          {"showScaleDialogs", "connections.showScaleDialogs", "alerts about the scale connection"},
          {"usbSerialEnabled", "connections.usbSerialEnabled", "look for the machine on USB"},
          {"refractometerAutoTest", "app.refractometerAutoTest", "refractometer measures by itself"}}},
        {"graph", preferences,
         {{"advancedCurves", "graph.advancedMode", "show the advanced curves"},
          {"showStepEndings", "graph.showStepEndings", "show what ended each step"},
          {"priorShot", "graph.priorShot", "earlier shot behind the live graph: off, best or previous"},
          {"flowMultiplier", "graph.flowMultiplier", "draw flow 1, 2 or 3 times as high"}}},
        {"graph", brew,
         {{"extractionView", "espressoExtractionView", "chart or cupFill"},
          {"showPhaseIndicator", "espressoShowPhaseIndicator", "step name during a shot"},
          {"showStats", "espressoShowStats", "numbers during a shot"},
          {"postShotReviewSeconds", "postShotReviewTimeout", "how long the review stays up, 0-3600; 0 until closed"}}},
        {"history", historyStore(services),
         {{"shotHistorySort", "sort", "{field, direction ASC or DESC}; field timestamp, profile_name, bean_brand, "
                                      "bean_type, enjoyment, ratio, duration_seconds, dose_weight or final_weight"},
          {"autoFavoritesGroupBy", "autoFavoritesGroupBy", "bean, profile, bean_profile, bean_profile_grinder or "
                                                           "bean_profile_grinder_weight"},
          {"autoFavoritesMaxItems", "autoFavoritesMaxItems", "5-50"},
          {"autoFavoritesHideUnrated", "autoFavoritesHideUnrated", "leave out shots with no rating"},
          {"autoFavoritesOpenBrewSettings", "autoFavoritesOpenBrewSettings", "open Brew Settings after choosing one"}}},
        {"upload", preferences,
         {{"visualizerEnabled", "upload.visualizerEnabled", "send shots to visualizer.coffee"},
          {"decentEnabled", "upload.decentEnabled", "send shots to the Decent account"},
          {"uploadAutomatically", "upload.autoUpload", "send each shot when it ends"},
          {"updateAutomatically", "upload.autoUpdate", "send later edits too"},
          {"uploadMinDurationSec", "upload.minDuration", "shorter shots are not sent, 0-30"},
          {"visualizerShowAfterShot", "visualizer.visualizerShowAfterShot", "open the review after a shot"},
          {"visualizerClearNotesOnStart", "visualizer.visualizerClearNotesOnStart", "clear the notes at each shot"},
          {"communitySearchEnabled", "visualizer.communitySearchEnabled", "suggest what others brewed with a bean"},
          {"communityMinEnjoyment", "visualizer.communityMinEnjoyment", "lowest rating to suggest, 0-100"},
          {"shotMapEnabled", "shotMap.enabled", "share shots on the public shot map"},
          {"shotMapCity", "shotMap.manualCity", "city used when there is no GPS"}}},
        {"upload", uploadAccountStore(services),
         {{"decentAccountState", "decentState", "linked, needsSignIn or notLinked", 1, ""},
          {"visualizerSignedIn", "visualizerConnected", "", 1, ""}}},
        {"ai", preferences,
         {{"aiProvider", "ai.aiProvider", "openai, anthropic, gemini, openrouter or ollama"},
          {"ollamaModel", "ai.ollamaModel", "model used with ollama"},
          {"ollamaEndpoint", "ai.ollamaEndpoint", "http(s) address"},
          // Read only: the saved key goes wherever these point.
          {"openaiEndpoint", "ai.openaiEndpoint", "", 1, ""},
          {"anthropicEndpoint", "ai.anthropicEndpoint", "", 1, ""},
          {"tasteIntakeOnAsk", "ai.tasteIntakeOnAsk", "ask how the shot tasted first"},
          {"remindNextShotChanges", "ai.remindNextShotChanges", "remind what to change by hand"},
          {"discussShotApp", "aiNetwork.discussShotApp", "0 Claude, 1 Claude web, 2 ChatGPT, 3 Gemini, 4 Grok, "
                                                         "5 custom, 6 none, 7 Claude desktop"},
          {"discussShotCustomUrl", "aiNetwork.discussShotCustomUrl", "address used by custom"}}},
        // After aiProvider, whose models these are.
        {"ai", aiModelStore(services),
         {{"aiModel", "model", "one of aiAvailableModels' ids; for ollama set ollamaModel"},
          {"aiAvailableModels", "models", "", 1, ""}}},
        {"screensaver", preferences,
         {{"screensaverEnabled", "screensaver.enabled", ""},
          {"screensaverType", "screensaver.screensaverType", "videos, pipes, flipclock, attractor, shotmap or disabled"},
          {"screensaverCategory", "screensaver.selectedCategoryId", "video category id, or personal"},
          {"screensaverCacheEnabled", "screensaver.cacheEnabled", "keep videos on this device"},
          {"screensaverStreaming", "screensaver.streamingFallbackEnabled", "stream a video not yet saved"},
          {"imageDisplaySeconds", "screensaver.imageDisplayDuration", "1-300"},
          {"showDateOnPersonal", "screensaver.showDateOnPersonal", "date on personal photos"},
          {"dimPercent", "screensaver.dimPercent", "0-100"},
          {"dimDelayMinutes", "screensaver.dimDelayMinutes", "0-45"},
          {"flipClockUse3D", "screensaver.flipClockUse3D", ""},
          {"pipesSpeed", "screensaver.pipesSpeed", "0.1-2"},
          {"pipesCameraSpeed", "screensaver.pipesCameraSpeed", "10-300"},
          {"videosShowClock", "screensaver.videosShowClock", ""},
          {"pipesShowClock", "screensaver.pipesShowClock", ""},
          {"attractorShowClock", "screensaver.attractorShowClock", ""},
          {"shotMapShowClock", "screensaver.shotMapShowClock", ""},
          {"shotMapShowProfiles", "screensaver.shotMapShowProfiles", ""},
          {"shotMapShowTerminator", "screensaver.shotMapShowTerminator", "day and night on the map"},
          {"shotMapShape", "screensaver.shotMapShape", "flat or globe"},
          {"shotMapTexture", "screensaver.shotMapTexture", "dark, bright or satellite"},
          {"overlayShowWaterLevel", "screensaver.overlayShowWaterLevel", ""},
          {"overlayShowShotPlan", "screensaver.overlayShowShotPlan", ""},
          {"overlayShowBattery", "screensaver.overlayShowBattery", ""},
          {"overlayLinkButtonEnabled", "screensaver.overlayLinkButtonEnabled", ""},
          {"overlayLinkButtonLabel", "screensaver.overlayLinkButtonLabel", "up to 80 characters"},
          {"overlayLinkButtonUrl", "screensaver.overlayLinkButtonUrl", ""}}},
        {"accessibility", preferences,
         {{"accessibilityEnabled", "accessibility.enabled", "spoken feedback and sounds"},
          {"ttsEnabled", "accessibility.ttsEnabled", "speak"},
          {"tickEnabled", "accessibility.tickEnabled", "tick at each step"},
          {"tickSoundIndex", "accessibility.tickSoundIndex", "1-4"},
          {"tickVolume", "accessibility.tickVolume", "0-100"},
          {"extractionAnnouncementsEnabled", "accessibility.extractionAnnouncementsEnabled", "speak during a shot"},
          {"extractionAnnouncementMode", "accessibility.extractionAnnouncementMode", "timed, milestones_only or both"},
          {"extractionAnnouncementSeconds", "accessibility.extractionAnnouncementInterval", "5-30"}}},
        {"app", preferences,
         {{"temperatureUnit", "app.temperatureUnit", "celsius or fahrenheit, on screen only"},
          {"configurePageScale", "app.configurePageScale", "show each page's size controls"},
          {"launcherMode", "app.launcherMode", "run as the tablet's home screen"},
          {"shotServerEnabled", "network.shotServerEnabled", "the app's web pages; turning it off ends this connection"},
          {"exportShotsToFile", "network.exportShotsToFile", "also save each shot as a file"},
          {"autoCheckUpdates", "app.autoCheckUpdates", ""},
          {"betaUpdatesEnabled", "app.betaUpdatesEnabled", ""},
          {"firmwareEarlyAccess", "app.firmwareEarlyAccess", "offer firmware before general release"}}},
        {"app", languageStore(services), {{"currentLanguage", "currentLanguage", "language code, such as de"}}},
        {"app", brew, {{"autoLoadRevertMinutes", "autoLoadRevertMinutes",
                        "idle time before going back to the auto-load profile or recipe, 0-60; 0 never"}}},
        {"app", directStore(services), {{"screenBrightness", "brightness", "0-1"}}},
        {"brew", directStore(services), {{"nextShotNotes", "notes", "notes the next shot starts with"}}},
        {"simulator", directStore(services),
         {{"simulatorSerialNumber", "serial", "serial number sent with simulated shots"}}},
        {"simulator", preferences,
         {{"simulatorAvailable", "app.simulatorAvailable", "false on tablet release builds", 1, ""},
          {"simulationMode", "app.simulationMode", "simulate a machine"},
          {"simulatedModel", "app.simulatedModel", "a number from simulatedModels"},
          {"simulatedModels", "app.simulatedModels", "", 1, ""},
          {"simulatedScaleEnabled", "app.simulatedScaleEnabled", ""},
          {"simulatedMilkProbe", "app.simulatedMilkProbe", ""},
          {"hideGhcSimulator", "app.hideGhcSimulator", "hide the simulated group head buttons"}}}};
}

QVector<Group> calibrationGroups(const McpServices& services)
{
    return {
        {"flow", calibrationStore(services),
         {{"autoFlowCalibration", "autoFlowCalibration", "learn each profile's flow calibration from the scale", 1,
           "setAutoFlowCalibration"}}},
        {"flow", flowMultiplierStore(services),
         {{"globalFlowMultiplier", "multiplier", "used where no profile calibration is in effect"}}},
        {"stopping", calibrationStore(services),
         {{"ignoreVolumeWithScale", "ignoreVolumeWithScale", "with a scale, ignore a profile's volume limit", 1,
           "setIgnoreVolumeWithScale"},
          {"machineStopsAtWeight", "machineStopsAtWeight", "the machine itself stops at weight", 1, ""},
          {"stopAtWeightLagSec", "sawLearnedLag", "learned for the current profile and scale", 1, ""}}},
        {"heater", calibrationStore(services),
         {{"heaterIdleTempC", "heaterIdleTemp", "0-99", 10},
          {"heaterWarmupFlowMlPerSec", "heaterWarmupFlow", "0.5-6", 10},
          {"heaterTestFlowMlPerSec", "heaterTestFlow", "0.5-8", 10},
          {"heaterWarmupTimeoutSec", "heaterWarmupTimeout", "1-30", 10},
          {"fanThresholdC", "fanThreshold", "0-60"}}}};
}

QVector<Group> themeGroups(const McpServices& services)
{
    return {
        {"theme", themeStore(services),
         {{"themeMode", "themeMode", "dark, light or system", 1, "setThemeMode"},
          {"darkTheme", "darkThemeName", "theme used in dark mode, from themeNames", 1, "applyDarkTheme"},
          {"lightTheme", "lightThemeName", "theme used in light mode, from themeNames", 1, "applyLightTheme"},
          {"glassChrome", "glassChrome", "see-through bars and cards", 1, "setGlassChrome"},
          {"shader", "shader", "screen effect: crt, or empty for none", 1, "setShader"},
          {"backgroundPreset", "backgroundPreset", "an id from backgroundPresets, or empty", 1, "setBackgroundPreset"},
          {"backgroundPattern", "backgroundPattern", "an id from backgroundPatterns, or empty", 1,
           "setBackgroundPattern"},
          {"activeTheme", "activeThemeName", "", 1, ""},
          {"darkMode", "darkMode", "", 1, ""},
          {"themeNames", "themeNames", "", 1, ""},
          {"backgroundSource", "backgroundSource", "", 1, ""},
          {"backgroundPresets", "backgroundPresets", "", 1, ""},
          {"backgroundPatterns", "backgroundPatterns", "", 1, ""},
          {"fontSizes", "fontSizes", "", 1, ""},
          {"colors", "activeColors", "", 1, ""}}}};
}

QVector<Group> mqttGroups(const McpServices& services)
{
    static const QByteArray intervals = [] {
        QStringList labels;
        for (int ms : MqttServicePolicy::publishIntervals())
            labels.append(QString::number(ms));
        return labels.join(", ").toUtf8();
    }();
    return {
        {"mqtt", mqttStore(services),
         {{"connected", "connected", "", 1, ""},
          {"status", "status", "", 1, ""},
          {"enabled", "mqttEnabled", ""},
          {"brokerHost", "mqttBrokerHost", ""},
          {"brokerPort", "mqttBrokerPort", "1-65535"},
          {"username", "mqttUsername", ""},
          {"passwordSet", "mqttPasswordConfigured", "", 1, ""},
          {"useTls", "mqttUseTls", "encrypt; the certificate is always checked"},
          {"caCertificate", "mqttCaCertificateSummary", "PEM text for a self-signed broker, or empty", 1,
           "mqttCaCertificate"},
          {"baseTopic", "mqttBaseTopic", ""},
          {"clientId", "mqttClientId", ""},
          {"publishIntervalMs", "mqttPublishInterval", intervals.constData()},
          {"retainMessages", "mqttRetainMessages", ""},
          {"homeAssistantDiscovery", "mqttHomeAssistantDiscovery", ""}}}};
}

QJsonValue currentValue(const Setting& setting, const QVariantMap& values)
{
    const QVariant value = values.value(setting.key);
    return setting.scale == 1 ? QJsonValue::fromVariant(value) : QJsonValue(value.toDouble() / setting.scale);
}

QJsonObject listSettings(const QVector<Group>& groups, const QString& category, const QJsonArray& names)
{
    QStringList categories;
    QStringList missing;
    for (const QJsonValue& name : names)
        missing << name.toString();
    QJsonArray settings;
    for (const Group& group : groups) {
        if (!categories.contains(group.category))
            categories << group.category;
        if (!category.isEmpty() && category != group.category)
            continue;
        const QVariantMap values = group.store.values();
        for (const Setting& setting : group.settings) {
            // A value the service does not hold belongs to something this device or machine lacks.
            if (!values.contains(setting.key)
                || (!names.isEmpty() && !missing.removeOne(QLatin1String(setting.name))))
                continue;
            QJsonObject row{{"name", setting.name}, {"category", group.category},
                            {"value", currentValue(setting, values)}};
            if (*setting.about)
                row["about"] = setting.about;
            if (setting.writeKey && !*setting.writeKey)
                row["readOnly"] = true;
            settings.append(row);
        }
    }
    if (!category.isEmpty() && !categories.contains(category))
        return {{"error", QStringLiteral("No category %1; use %2").arg(category, categories.join(", "))}};
    if (!missing.isEmpty())
        return {{"error", QStringLiteral("No setting named %1").arg(missing.join(", "))}};
    return {{"settings", settings}};
}

QString refusalText(const Setting& setting, const QString& reason)
{
    return QStringLiteral("%1 was not accepted (%2)%3").arg(setting.name, reason,
        *setting.about ? QStringLiteral("; it is ") + setting.about : QString());
}

struct Change {
    Store store;
    Setting setting;
    QVariant value;
};

// One at a time, because each service refuses a change made against an older revision of its values.
void applyChanges(QVector<Change> changes, QJsonArray changed, const McpRespond& respond)
{
    if (changes.isEmpty()) {
        respond({{"success", true}, {"changed", changed}});
        return;
    }
    const Change next = changes.takeFirst();
    next.store.write(next.setting.writeKey ? next.setting.writeKey : next.setting.key, next.value,
        [=](const QString& reason) mutable {
            if (!reason.isEmpty()) {
                respond({{"error", refusalText(next.setting, reason)}, {"changed", changed}});
                return;
            }
            changed.append(next.setting.name);
            applyChanges(changes, changed, respond);
        });
}

void changeSettings(const QVector<Group>& groups, const QJsonObject& values, const McpRespond& respond)
{
    QVector<Change> changes;
    QStringList unknown = values.keys();
    for (const Group& group : groups) {
        const QVariantMap current = group.store.values();
        for (const Setting& setting : group.settings) {
            const QString name = QLatin1String(setting.name);
            if (!values.contains(name) || !current.contains(setting.key) || (setting.writeKey && !*setting.writeKey))
                continue;
            unknown.removeOne(name);
            QVariant value = values[name].toVariant();
            if (setting.scale != 1 && values[name].isDouble())
                value = qRound(value.toDouble() * setting.scale);
            changes.append({group.store, setting, value});
        }
    }
    if (!unknown.isEmpty())
        respond({{"error", QStringLiteral("Nothing was changed: no setting named %1 can be set here; action=get "
                                          "lists them").arg(unknown.join(", "))}});
    else if (changes.isEmpty())
        respond({{"error", "values is empty"}});
    else
        applyChanges(changes, {}, respond);
}

QJsonObject valuesSchema(const QString& example)
{
    return {{"type", "object"}, {"additionalProperties", true},
            {"description", QStringLiteral("set: names from action=get and their new values, such as {%1}").arg(example)}};
}

McpToolAction getAction(const QVector<Group>& groups)
{
    return McpRegistryHelpers::syncAction("get", "read", [=](const QJsonObject& args) {
        return listSettings(groups, args["category"].toString(), args["names"].toArray());
    });
}

McpToolAction setAction(const QVector<Group>& groups)
{
    return McpRegistryHelpers::asyncAction("set", "settings", [=](const QJsonObject& args, McpRespond respond) {
        changeSettings(groups, args["values"].toObject(), respond);
    }).needs({"values"}).confirm(QStringLiteral("Change settings"));
}

// Reads one profile's flow calibration, or every stored one, and says which value is in effect: an AI
// working that out from the switches gets a stored but ignored value wrong.
QJsonObject profileFlow(const SettingsCalibration* calibration, const ProfileManager* profiles, const QString& filename)
{
    const double stored = calibration->profileFlowCalibration(filename);
    const bool automatic = calibration->autoFlowCalibration();
    QJsonObject flow{{"filename", filename},
                     {"profileExists", profiles->profileExists(filename)},
                     {"multiplierInEffect", calibration->effectiveFlowCalibration(filename)},
                     {"shotsTowardNextUpdate", calibration->flowCalPendingIdeals(filename).size()},
                     {"shotsPerUpdate", SettingsCalibration::kFlowCalBatchSize}};
    if (stored > 0) {
        flow["storedMultiplier"] = stored;
        flow["storedIsInEffect"] = automatic;
    }
    if (const int rejected = calibration->flowCalRejectedShots(filename); automatic && rejected > 0) {
        flow["shotsWithNoUsableMeasurement"] = rejected;
        flow["whyNotUsable"] = calibration->flowCalLastRejectionReason(filename);
    }
    return flow;
}

void registerCalibrationTool(McpToolRegistry* registry, const McpServices& services)
{
    SettingsCalibration* calibration = services.settings->calibration();
    ProfileManager* profiles = services.profileManager;
    const QVector<Group> groups = calibrationGroups(services);

    // The calibration store keeps whatever name it is given, so an unknown one is refused.
    const auto forProfile = [=](const QJsonObject& args, bool mustExist,
                                const std::function<QJsonObject(const QString&)>& run) -> QJsonObject {
        const QString filename = args.contains("filename") ? args["filename"].toString() : profiles->baseProfileName();
        if (filename.isEmpty() || (mustExist && !profiles->profileExists(filename)))
            return {{"error", QStringLiteral("No profile with the filename %1").arg(filename)}};
        return run(filename);
    };
    const auto calibrationAction = [=](const QString& action, const QString& operation) {
        auto* service = services.calibration;
        return McpRegistryHelpers::asyncAction(action, "settings", [=](const QJsonObject&, McpRespond respond) {
            mcpCallService(service, &CalibrationStateSource::operationCompleted,
                [=](const QString& id) { service->execute(id, operation, {}, service->revision()); },
                [=](const QString&, bool success, const QVariantMap&, const QString& reason, qint64) {
                    respond(success ? QJsonObject{{"success", true}} : QJsonObject{{"error", reason}});
                });
        });
    };

    const QVector<McpToolAction> calibrationActions{
        getAction(groups),
        setAction(groups),
        McpRegistryHelpers::syncAction("get_profile_flow", "read", [=](const QJsonObject& args) {
            return forProfile(args, true, [=](const QString& filename) {
                return profileFlow(calibration, profiles, filename);
            });
        }),
        McpRegistryHelpers::syncAction("list_profile_flow", "read", [=](const QJsonObject&) {
            QJsonArray rows;
            for (const QString& filename : calibration->allProfileFlowCalibrations().keys())
                rows.append(profileFlow(calibration, profiles, filename));
            return QJsonObject{{"profiles", rows}, {"autoFlowCalibration", calibration->autoFlowCalibration()}};
        }),
        McpRegistryHelpers::syncAction("set_profile_flow", "settings", [=](const QJsonObject& args) {
            return forProfile(args, true, [=](const QString& filename) -> QJsonObject {
                if (!calibration->setProfileFlowCalibration(filename, args["multiplier"].toDouble()))
                    return {{"error", "The multiplier was not stored"}};
                return profileFlow(calibration, profiles, filename);
            });
        }).needs({"multiplier"}).confirm("Overwrite the profile's flow calibration"),
        McpRegistryHelpers::syncAction("clear_profile_flow", "settings", [=](const QJsonObject& args) {
            return forProfile(args, false, [=](const QString& filename) {
                const bool stored = calibration->profileFlowCalibration(filename) > 0;
                calibration->clearProfileFlowCalibration(filename);
                return QJsonObject{{"success", true}, {"filename", filename}, {"hadCalibration", stored}};
            });
        }).confirm("Clear the profile's flow calibration (learned again over later shots)"),
        McpRegistryHelpers::syncAction("reset_profile_stop_at_weight", "settings", [=](const QJsonObject& args) {
            return forProfile(args, true, [=](const QString& filename) {
                const QString scale = args.contains("scaleType") ? args["scaleType"].toString()
                                                                 : calibration->currentScaleType();
                const bool learned = calibration->hasSawLearningForProfile(filename, scale);
                calibration->resetSawLearningForProfile(filename, scale);
                return QJsonObject{{"success", true}, {"filename", filename}, {"scaleType", scale},
                                   {"hadLearning", learned}};
            });
        }).confirm("Forget the stop-at-weight learning for this profile and scale"),
        calibrationAction("reset_all_stop_at_weight", "resetSawLearning")
            .confirm("Forget all stop-at-weight learning"),
        calibrationAction("reset_heater", "setHeaterDefaults").confirm("Reset the heater calibration to its defaults"),
        calibrationAction("clear_steam_history", "clearSteamHealthHistory").confirm("Clear the steam health history"),
    };
    registry->registerActionTool(
        "calibration",
        "Flow calibration, stop-at-weight learning and heater calibration, as on the Calibration settings tab. get "
        "and set cover its settings; the *_profile_* actions take one profile, the current one by default, and "
        "list_profile_flow shows every stored flow calibration. Which value is in effect: get_agent_file topic "
        "\"calibration\".",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"values", valuesSchema("\"heaterIdleTempC\": 90")},
            {"filename", QJsonObject{{"type", "string"}, {"description", "Profile filename, without .json"}}},
            {"multiplier", QJsonObject{{"type", "number"}, {"minimum", SettingsCalibration::kProfileFlowCalMin},
                {"maximum", SettingsCalibration::kProfileFlowCalMax},
                {"description", "set_profile_flow: above 1 means the machine reads flow too low"}}},
            {"scaleType", QJsonObject{{"type", "string"},
                {"description", "reset_profile_stop_at_weight: the scale in use by default"}}}}}},
        calibrationActions);
}

void registerThemeTool(McpToolRegistry* registry, const McpServices& services)
{
    auto* themes = services.themes;
    const QVector<Group> groups = themeGroups(services);
    const auto themeAction = [=](const QString& action,
                                 const std::function<void(const QString&, const QJsonObject&)>& send) {
        return McpRegistryHelpers::asyncAction(action, "settings", [=](const QJsonObject& args, McpRespond respond) {
            mcpCallService(themes, &ThemeManagementStateSource::operationCompleted,
                [=](const QString& id) { send(id, args); },
                [=](const QString&, bool success, qint64, const QVariantMap&, const QString& reason) {
                    respond(success ? QJsonObject{{"success", true}, {"activeTheme", themes->activeThemeName()}}
                                    : QJsonObject{{"error", QStringLiteral("The theme was not changed (%1); "
                                                                           "action=get lists the names").arg(reason)}});
                });
        });
    };
    const auto named = [=](const QString& operation) {
        return [=](const QString& id, const QJsonObject& args) {
            themes->execute(id, operation, args["name"].toString(), themes->revision());
        };
    };
    const QVector<McpToolAction> themeActions{
        getAction(groups),
        setAction(groups),
        themeAction("apply", named("apply")).needs({"name"}),
        themeAction("save", named("save")).needs({"name"}),
        themeAction("delete", named("delete")).needs({"name"}).confirm("Delete a saved theme"),
        themeAction("set_color", [=](const QString& id, const QJsonObject& args) {
            themes->setPaletteColor(id, args["palette"].toString(), args["name"].toString(), args["color"].toString(),
                                    themes->revision());
        }).needs({"palette", "name", "color"}),
        themeAction("set_font_size", [=](const QString& id, const QJsonObject& args) {
            themes->executeSetting(id, "setFontSize", {{"name", args["name"].toString()}, {"value", args["size"].toInt()}},
                                   themes->revision());
        }).needs({"name", "size"}),
        themeAction("reset", [=](const QString& id, const QJsonObject&) {
            themes->executeSetting(id, "resetTheme", {}, themes->revision());
        }).confirm("Reset the theme's colors and font sizes to the defaults"),
    };
    registry->registerActionTool(
        "theme",
        "The app's colors, fonts and background. get lists the settings, theme names, colors and font sizes; set "
        "changes settings; apply, save and delete take a theme name; set_color and set_font_size take a name from get.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"values", valuesSchema("\"themeMode\": \"dark\"")},
            {"name", QJsonObject{{"type", "string"}, {"description", "Theme, color or font name"}}},
            {"palette", QJsonObject{{"type", "string"}, {"enum", QJsonArray{"dark", "light"}},
                {"description", "set_color: which mode's color"}}},
            {"color", QJsonObject{{"type", "string"}, {"description", "set_color: such as #c0c5e3"}}},
            {"size", QJsonObject{{"type", "integer"}, {"description", "set_font_size: pixels"}}}}}},
        themeActions, McpTierNiche);
}

void registerMqttTool(McpToolRegistry* registry, const McpServices& services)
{
    auto* mqtt = services.mqtt;
    const QVector<Group> groups = mqttGroups(services);
    const auto brokerAction = [=](const QString& action, const QString& operation) {
        return McpRegistryHelpers::asyncAction(action, "control", [=](const QJsonObject&, McpRespond respond) {
            mcpCallService(mqtt, &MqttStateSource::operationCompleted,
                [=](const QString& id) { mqtt->execute(id, operation, {}, mqtt->revision()); },
                [=](const QString&, bool success, const QVariantMap&, const QString& reason, qint64) {
                    respond(success ? QJsonObject{{"success", true}, {"status", mqtt->snapshot().value("status").toString()}}
                                    : QJsonObject{{"error", QStringLiteral("The broker request failed (%1)").arg(reason)}});
                });
        });
    };
    const QVector<McpToolAction> mqttActions{
        getAction(groups),
        setAction(groups),
        brokerAction("connect", "connectToBroker"),
        brokerAction("disconnect", "disconnectFromBroker"),
        brokerAction("publish_discovery", "publishDiscovery"),
    };
    registry->registerActionTool(
        "mqtt",
        "The MQTT connection to a home automation system such as Home Assistant: its settings and status, connect, "
        "disconnect, and announcing the machine to Home Assistant, which needs a live connection. The password is set "
        "in the app.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{{"values", valuesSchema("\"brokerPort\": 1883")}}}},
        mqttActions, McpTierNiche);
}

void registerBackupTool(McpToolRegistry* registry, const McpServices& services)
{
    auto* backups = services.backups;
    const auto backupAction = [=](const QString& action, const QString& operation,
                                  const std::function<QVariantMap(const QJsonObject&)>& arguments) {
        return McpRegistryHelpers::asyncAction(action, "settings", [=](const QJsonObject& args, McpRespond respond) {
            mcpCallService(backups, &BackupStateSource::operationCompleted,
                [=](const QString& id) { backups->execute(id, operation, arguments(args)); },
                [=](const QString&, bool success, const QVariantMap& result, const QString& reason) {
                    const QString error = result.value("error").toString();
                    respond(success ? QJsonObject{{"success", true}}
                                    : QJsonObject{{"error", error.isEmpty() ? reason : error}});
                });
        });
    };
    const QVector<McpToolAction> backupActions{
        McpRegistryHelpers::syncAction("list", "read", [=](const QJsonObject&) {
            const QVariantMap snapshot = backups->snapshot();
            QJsonArray names;
            for (const QVariant& backup : snapshot.value("backups").toList())
                names.append(backup.toMap().value("displayName").toString());
            return QJsonObject{{"backups", names},
                               {"dailyBackupHour", snapshot.value("dailyBackupHour").toInt()},
                               {"canWriteBackups", snapshot.value("hasStoragePermission").toBool()}};
        }),
        backupAction("create", "createBackup", [](const QJsonObject&) { return QVariantMap(); }),
        backupAction("set_daily_hour", "setBackupHour", [=](const QJsonObject& args) {
            return QVariantMap{{"hour", args["hour"].toInt()},
                               {"expectedHour", backups->snapshot().value("dailyBackupHour")}};
        }).needs({"hour"}),
    };
    registry->registerActionTool(
        "backup",
        "Backups of the app's shots, settings and profiles: list them, make one now, or choose the hour of the daily "
        "one. Restoring is done in the app.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"hour", QJsonObject{{"type", "integer"}, {"minimum", -1}, {"maximum", 23},
                {"description", "set_daily_hour: 0-23, or -1 for no daily backup"}}}}}},
        backupActions, McpTierNiche);
}

}  // namespace

void registerSettingsTools(McpToolRegistry* registry, const McpServices& services)
{
    const QVector<Group> groups = settingGroups(services);
    const QVector<McpToolAction> settingsActions{
        getAction(groups),
        setAction(groups),
    };
    registry->registerActionTool(
        "settings",
        "The app's settings, as on its settings screens. get lists each setting's value and what it accepts, by "
        "category or by name; set changes them. Categories: machine (sleep, wake schedule, water), steam, brew, scale, "
        "graph, history, upload, ai, screensaver, accessibility, app, simulator. The next shot's dose, grind, yield and "
        "temperature are in dialing; pitchers, cups and flushes in preset. Passwords, keys and AI access are changed "
        "only in the app.",
        QJsonObject{{"type", "object"}, {"properties", QJsonObject{
            {"category", QJsonObject{{"type", "string"}, {"description", "get: only this category"}}},
            {"names", QJsonObject{{"type", "array"}, {"items", QJsonObject{{"type", "string"}}},
                {"description", "get: only these settings"}}},
            {"values", valuesSchema("\"dimPercent\": 20")}}}},
        settingsActions, McpTierCore);

    registerCalibrationTool(registry, services);
    registerThemeTool(registry, services);
    registerMqttTool(registry, services);
    registerBackupTool(registry, services);
}
