# Dead C++ API exposed to QML / other objects (survey: src/ headers)

Read-only survey of the Decenza repo. Method: comment-stripped token index over qml/, src/, tests/, tools/, android/, ios/, resources/, macos/, scripts/ (1752 text files, string literals kept so MCP/JS/invokeMethod name strings count). A declaration is USED if its name appears outside the declaring class's own files (same dir, same stem prefix, .h/.cpp/.mm); `tests/qml` counts as a use, other `tests/*` counts as TEST-ONLY. Signals also need no `on<Name>` handler. Every row below was then read (declaration, definition, own-file occurrences) and re-grepped with `git grep -w` repo-wide; the grep hits that remain are comments, docs and openspec only.

Searches column abbreviations: **INV** = token index 0 refs outside own files, own files hold decl+def only, git grep -w repo-wide comments/docs only. **SIG** = INV plus 0 `on<Name>` handlers, own files hold decl + emit sites only. **PROP** = name and READ/WRITE/NOTIFY tokens 0 refs outside own files, getter has no internal caller.

Lines removable = declaration lines + out-of-line definition lines (signature through closing brace) for functions; Q_PROPERTY + getter (+def) + setter + notify decl + emit lines for properties; 1 + `emit` lines for signals. Members, includes and comments that would also go are NOT counted, so figures are floors.

| location | kind | class | lines removable | searches run | class | confidence | note |
|---|---|---|---|---|---|---|---|
| src/core/settings_theme.h:248 | invokable | SettingsTheme::loadThemeFromFile | 52 | INV | TEST-ONLY | high | 1 test ref (tst_backgroundpresets) |
| src/core/translationmanager.h:303 | invokable | TranslationManager::mergeGroupTranslation | 46 | INV | DEAD | high |  |
| src/profile/profileimporter.h:67 | invokable | ProfileImporter::importProfileWithName | 42 | INV | DEAD | high |  |
| src/profile/profileimporter.h:66 | invokable | ProfileImporter::importProfileFromUrl | 41 | INV | DEAD | high |  |
| src/core/translationmanager.h:136 | invokable | TranslationManager::setTranslation | 39 | INV | TEST-ONLY | high | 33 test refs (fixture setup) |
| src/history/shothistorystorage.h:241 | invokable | ShotHistoryStorage::requestLatestGrindForBean | 39 | INV | DEAD | high | dead pair with latestGrindForBeanReady; load...Static helper stays |
| src/core/settings_theme.h:247 | invokable | SettingsTheme::saveThemeToFile | 38 | INV | TEST-ONLY | high | 1 test ref (tst_backgroundpresets) |
| src/history/shothistorystorage.h:501 | invokable | ShotHistoryStorage::requestCreateBackup | 35 | INV | DEAD | high | dead pair with ShotHistoryStorage::backupFinished; also m_backupInProgress member probably serves only this |
| src/history/shothistorystorage.h:196 | invokable | ShotHistoryStorage::requestRankedProfilesForBean | 34 | INV | DEAD | high | dead pair with signal rankedProfilesForBeanReady (listed separately); loadRankedProfilesForBeanStatic stays (used by the request-correlated path) |
| src/core/settings_dye.h:370 | invokable | SettingsDye::persistYieldSpecToBag | 33 | INV | TEST-ONLY | high | 11 test refs |
| src/profile/profileconverter.h:51 | invokable | ProfileConverter::detectDE1AppProfilesPath | 33 | INV | DEAD | high | body contains platform #ifdefs but the function as a whole is compiled on macOS |
| src/history/shothistorystorage.h:482 | invokable | ShotHistoryStorage::grindRpmStepForGrinder | 32 | INV | TEST-ONLY | high | 4 test refs |
| src/history/shothistorystorage.h:221 | invokable | ShotHistoryStorage::requestLatestShotForBeanProfile | 28 | INV | DEAD | high | dead pair with latestShotForBeanProfileReady; load...Static helper stays |
| src/core/settings_app.h:115 | invokable | SettingsApp::moveFavoriteProfile | 25 | INV | DEAD | high |  |
| src/core/translationmanager.h:296 | invokable | TranslationManager::getAllStrings | 24 | INV | TEST-ONLY | high | 1 test ref (tst_translationsourcedrift) |
| src/core/translationmanager.h:302 | invokable | TranslationManager::isGroupSplit | 23 | INV | DEAD | high | uses getKeysForFallback (stays, other callers) |
| src/core/settings_theme.h:25 | property | SettingsTheme::skinPath | 19 | PROP | DEAD | high | Q_PROPERTY + 17-line getter that probes three skin directories; skin property itself is live |
| src/core/translationmanager.h:137 | invokable | TranslationManager::deleteTranslation | 19 | INV | DEAD | high |  |
| src/history/shothistorystorage.h:471 | invokable | ShotHistoryStorage::grindStepForGrinder | 19 | INV | TEST-ONLY | high | QML mentions it only in comments; 8 test refs |
| src/history/shotimporter.h:57 | invokable | ShotImporter::importSingleFile | 19 | INV | DEAD | high |  |
| src/controllers/profilemanager.h:601 | invokable | ProfileManager::resetProfileToDefault | 17 | INV | DEAD | high |  |
| src/history/shothistorystorage.h:462 | invokable | ShotHistoryStorage::getDistinctGrinderSettingsForGrinder | 17 | INV | TEST-ONLY | high | 3 test refs |
| src/screensaver/screensavervideomanager.h:109 | property | ScreensaverVideoManager::creditsList | 17 | PROP | DEAD | high | Q_PROPERTY + decl + 15-line getter that builds a credits list from m_catalog |
| src/core/settings_dye.h:243 | invokable | SettingsDye::stepGrinderSetting | 16 | INV | TEST-ONLY | high | 35 test refs; QML uses stepGrinderSettingRange (comment at grinderaliases.h:414 says the per-row path no longer exists) |
| src/core/translationmanager.h:295 | invokable | TranslationManager::getUntranslatedStrings | 16 | INV | DEAD | high |  |
| src/screensaver/screensavervideomanager.h:81 | property | ScreensaverVideoManager::catalogUrl | 16 | PROP | DEAD | medium | Q_PROPERTY + setCatalogUrl (decl + 9-line def) + catalogUrlChanged decl + 4 emits; getter and QSettings writes stay (internal use); medium: cascade not fully traced |
| src/core/settings_network.h:159 | invokable | SettingsNetwork::hasItemType | 15 | INV | TEST-ONLY | high | 6 test refs |
| src/core/settings_visualizer.h:32 | property | SettingsVisualizer::communityRelativeGrind | 14 | PROP | TEST-ONLY | high | 8 test refs; Q_PROPERTY, getter, setter, signal and one emit; stored QSettings key harmless |
| src/controllers/steampageeditor.h:43 | invokable | SteamPageEditor::movePreset | 13 | INV | DEAD | high | no caller in tests either |
| src/core/settings_autowake.h:25 | invokable | SettingsAutoWake::setAutoWakeDayTime | 13 | INV | DEAD | high |  |
| src/screensaver/pipegeometry.h:50 | property | PipeElbowGeometry::bendRadius | 13 | PROP | DEAD | high | Q_PROPERTY + getter + setter (def 8 lines) + bendRadiusChanged decl + emit; m_bendRadius becomes constant |
| src/screensaver/strangeattractorrenderer.h:46 | property | StrangeAttractorRenderer::colormapName | 13 | PROP | DEAD | high | Q_PROPERTY + 9-line switch getter + colormapNameChanged decl + 1 emit |
| src/core/settings_network.h:141 | invokable | SettingsNetwork::openDiscussUrl | 12 | INV | DEAD | high |  |
| src/history/shothistorystorage.h:460 | invokable | ShotHistoryStorage::getDistinctGrinderModelsForBrand | 12 | INV | DEAD | high |  |
| src/controllers/steampageeditor.h:35 | invokable | SteamPageEditor::setPresetTemperatureC | 11 | INV | TEST-ONLY | high | as setPresetDuration |
| src/core/settings_app.h:116 | invokable | SettingsApp::getFavoriteProfile | 11 | INV | TEST-ONLY | high | 1 test ref (tst_profilemanager) |
| src/history/shothistorystorage.h:461 | invokable | ShotHistoryStorage::getDistinctGrinderBurrsForModel | 11 | INV | TEST-ONLY | high | 2 test refs |
| src/network/visualizerimporter.h:64 | invokable | VisualizerImporter::extractShotId | 11 | INV | DEAD | high |  |
| src/controllers/steampageeditor.h:31 | invokable | SteamPageEditor::setPresetDuration | 10 | INV | TEST-ONLY | high | QML/web use dispatch(); only tst_steampageeditor calls it |
| src/controllers/steampageeditor.h:33 | invokable | SteamPageEditor::setPresetFlow | 10 | INV | TEST-ONLY | high | as setPresetDuration |
| src/controllers/steampageeditor.h:46 | invokable | SteamPageEditor::setPitcherWeight | 10 | INV | DEAD | high | no caller in tests either |
| src/controllers/steampageeditor.h:48 | invokable | SteamPageEditor::storeCurrentPitcherWeight | 10 | INV | TEST-ONLY | high | as setPresetDuration |
| src/controllers/steampageeditor.h:54 | invokable | SteamPageEditor::setPresetSecondsPerGram | 10 | INV | TEST-ONLY | high | as setPresetDuration |
| src/core/settings_autowake.h:24 | invokable | SettingsAutoWake::setAutoWakeDayEnabled | 10 | INV | DEAD | high |  |
| src/core/widgetlibrary.h:85 | invokable | WidgetLibrary::entriesByType | 10 | INV | DEAD | high |  |
| src/profile/profileeditordraft.h:20 | property | ProfileEditorDraft::paramsBased | 10 | PROP | DEAD | high | Q_PROPERTY + 8-line getter; NOTIFY shared with live profile |
| src/remote/settingsconnectionsservice.h:46 | invokable | SettingsConnectionsService::resolveLogDownloadUrl | 10 | INV | TEST-ONLY | high | 3 test refs |
| src/ai/aimanager.h:190 | invokable | AIManager::buildConversationUserPrompt | 9 | INV | DEAD | high | thin wrapper over buildConversationUserPromptFor; only docs mention it |
| src/ble/blemanager.h:433 | invokable | BLEManager::getScaleDeviceInfo | 9 | INV | DEAD | high |  |
| src/core/settings_graph.h:110 | invokable | SettingsGraph::cycleRightAxisMode | 9 | INV | DEAD | high |  |
| src/network/mqttclient.h:49 | property | MqttClient::reconnectAttempts | 9 | PROP | DEAD | high | Q_PROPERTY + getter + reconnectAttemptsChanged decl + 6 emits; m_reconnectAttempts stays (backoff) |
| src/controllers/maincontroller.h:435 | invokable | MainController::pasteFromClipboard | 8 | INV | DEAD | high |  |
| src/controllers/steampageeditor.h:39 | invokable | SteamPageEditor::createPreset | 8 | INV | TEST-ONLY | high | as setPresetDuration |
| src/core/widgetlibrary.h:82 | invokable | WidgetLibrary::triggerThumbnailCapture | 8 | INV | DEAD | high |  |
| src/screensaver/strangeattractorrenderer.h:44 | property | StrangeAttractorRenderer::totalPoints | 7 | PROP | DEAD | high | Q_PROPERTY + getter + totalPointsChanged decl + 4 emits; m_totalPoints stays |
| src/controllers/shottimingcontroller.h:135 | slot | ShotTimingController::onTareTimeout | 6 | INV | DEAD | high | body is an empty stub ("No longer used") |
| src/controllers/steampageeditor.h:56 | invokable | SteamPageEditor::calibrateFromLastSteam | 6 | INV | TEST-ONLY | high | as setPresetDuration |
| src/models/shotdatamodel.h:55 | invokable | ShotDataModel::portalEcBounds | 6 | INV | TEST-ONLY | high | 1 test ref |
| src/network/mqttclient.h:112 | signal | MqttClient::commandReceived | 6 | SIG | DEAD | high | emitted at 5 site(s), never connected/handled; MQTT command dispatch; emitted for wake/sleep/steam/stop but nobody listens |
| src/ai/aimanager.h:138 | invokable | AIManager::switchConversation | 5 | INV | TEST-ONLY | high | thin wrapper over switchConversationFor(m_conversation,...); 4 test refs |
| src/ai/aimanager.h:141 | invokable | AIManager::clearCurrentConversation | 5 | INV | DEAD | high | thin wrapper over clearConversationFor(m_conversation) |
| src/ble/blemanager.h:560 | invokable | BLEManager::clearSavedDE1 | 5 | INV | DEAD | high |  |
| src/ble/de1device.h:92 | property | DE1Device::usbChargerOn | 5 | PROP | DEAD | high | Q_PROPERTY + getter + usbChargerOnChanged decl + 2 emits; m_usbChargerOn member extra if nothing else reads it |
| src/controllers/profilemanager.h:181 | property | ProfileManager::isCurrentProfileParamsBased | 5 | PROP | TEST-ONLY | high | 13 test refs; QML uses currentEditorType instead; NOTIFY shared with 12 live properties |
| src/core/settings_dye.h:303 | invokable | SettingsDye::clearBeanBaseLink | 5 | INV | TEST-ONLY | high | 2 test refs |
| src/core/settings_mcp.h:54 | invokable | SettingsMcp::regenerateMcpApiKey | 5 | INV | DEAD | high |  |
| src/core/settings_theme.h:234 | invokable | SettingsTheme::getThemeColor | 5 | INV | DEAD | high |  |
| src/core/settings_theme.h:278 | invokable | SettingsTheme::getFontSize | 5 | INV | DEAD | high | only a test comment mentions it |
| src/core/translationmanager.h:297 | invokable | TranslationManager::getGroupedStrings | 5 | INV | DEAD | high | wrapper over getGroupedStringsPage (stays) |
| src/core/translationmanager.h:324 | invokable | TranslationManager::getAiTranslation | 5 | INV | TEST-ONLY | high | 3 test refs |
| src/core/translationmanager.h:355 | signal | TranslationManager::translationChanged | 5 | SIG | DEAD | high | emitted at 4 site(s), never connected/handled |
| src/history/equipmentstorage.h:202 | invokable | EquipmentStorage::requestCreatePackage | 5 | INV | DEAD | high | wraps requestCreatePackageImpl; signal packageCreated then has only a test consumer |
| src/history/shothistorystorage.h:156 | invokable | ShotHistoryStorage::requestShotsFiltered | 5 | INV | TEST-ONLY | high | TEST-ONLY pair with shotsFilteredReady; requestShotsFilteredImpl stays |
| src/history/shothistorystorage.h:41 | property | ShotHistoryStorage::loadingFiltered | 5 | PROP | DEAD | high | Q_PROPERTY + getter + loadingFilteredChanged decl + 2 emits; m_loadingFiltered extra |
| src/history/shothistorystorage.h:455 | invokable | ShotHistoryStorage::getDistinctBeanBrands | 5 | INV | DEAD | high |  |
| src/history/shothistorystorage.h:456 | invokable | ShotHistoryStorage::getDistinctBaristas | 5 | INV | DEAD | high |  |
| src/network/decentaccount.h:57 | invokable | DecentAccount::openAccountInBrowser | 5 | INV | DEAD | high |  |
| src/profile/profileimporter.h:62 | invokable | ProfileImporter::scanProfilesFromUrl | 5 | INV | DEAD | high |  |
| src/ai/aimanager.h:467 | signal | AIManager::recentShotContextReady | 4 | SIG | DEAD | high | emitted at 3 site(s), never connected/handled |
| src/ble/scales/eurekaprecisascale.h:28 | slot | EurekaPrecisaScale::beepTwice | 4 | INV | DEAD | high | one-line sendCommand; sibling setUnitToGrams/turnOff are connected internally |
| src/ble/scales/flowscale.h:45 | invokable | FlowScale::resetWeight | 4 | INV | DEAD | high |  |
| src/controllers/maincontroller.h:624 | signal | MainController::shotEndedShowMetadata | 4 | SIG | DEAD | high | emitted at 3 site(s), never connected/handled; 3 emit sites in maincontroller.cpp (shotSaved callback) |
| src/core/settings_brew.h:303 | invokable | SettingsBrew::addSteamPitcherPreset | 4 | INV | TEST-ONLY | high | 42 test refs (fixture setup); wraps tryAddSteamPitcherPreset |
| src/core/settings_brew.h:306 | invokable | SettingsBrew::moveSteamPitcherPreset | 4 | INV | TEST-ONLY | high | wraps tryMoveSteamPitcherPreset |
| src/core/settings_theme.h:212 | invokable | SettingsTheme::editingPaletteColors | 4 | INV | DEAD | high |  |
| src/core/settings_theme.h:233 | invokable | SettingsTheme::setThemeColor | 4 | INV | DEAD | high |  |
| src/history/equipmentstorage.h:435 | signal | EquipmentStorage::packageUpdateFailed | 4 | SIG | TEST-ONLY | high | emitted at 3 site(s), never connected/handled |
| src/history/shothistorystorage.h:776 | signal | ShotHistoryStorage::backupFinished | 4 | SIG | DEAD | high | emitted at 3 site(s), never connected/handled; dead pair with requestCreateBackup |
| src/models/flowcalibrationmodel.h:80 | invokable | FlowCalibrationModel::resetToFactory | 4 | INV | DEAD | high |  |
| src/network/visualizeruploader.h:103 | property | VisualizerUploader::lastShotUrl | 4 | PROP | DEAD | high | Q_PROPERTY + getter + lastShotUrlChanged decl + 1 emit; m_lastShotUrl still passed to uploadSuccess |
| src/core/translationmanager.h:346 | signal | TranslationManager::translationNotice | 3 | SIG | DEAD | high | emitted at 2 site(s), never connected/handled |
| src/history/shothistorystorage.h:709 | signal | ShotHistoryStorage::shotsFilteredReady | 3 | SIG | TEST-ONLY | high | emitted at 2 site(s), never connected/handled; 12 test refs |
| src/history/shothistorystorage.h:722 | signal | ShotHistoryStorage::rankedProfilesForBeanReady | 3 | SIG | DEAD | high | emitted at 2 site(s), never connected/handled; dead pair with requestRankedProfilesForBean |
| src/history/shothistorystorage.h:724 | signal | ShotHistoryStorage::latestShotForBeanProfileReady | 3 | SIG | DEAD | high | emitted at 2 site(s), never connected/handled; dead pair with requestLatestShotForBeanProfile |
| src/history/shothistorystorage.h:725 | signal | ShotHistoryStorage::latestGrindForBeanReady | 3 | SIG | DEAD | high | emitted at 2 site(s), never connected/handled; dead pair with requestLatestGrindForBean |
| src/history/shothistorystorage.h:749 | signal | ShotHistoryStorage::shotWaterResultUpdateFinished | 3 | SIG | TEST-ONLY | high | emitted at 2 site(s), never connected/handled |
| src/history/shothistorystorage.h:774 | signal | ShotHistoryStorage::autoFavoritesReady | 3 | SIG | TEST-ONLY | high | emitted at 2 site(s), never connected/handled; emitted only when requestId is empty; 2 test refs |
| src/history/shothistorystorage.h:775 | signal | ShotHistoryStorage::autoFavoriteGroupDetailsReady | 3 | SIG | TEST-ONLY | high | emitted at 2 site(s), never connected/handled; emitted only when requestId is empty; 1 test ref |
| src/machine/machinestate.h:200 | signal | MachineState::targetVolumeReached | 3 | SIG | TEST-ONLY | high | emitted at 2 site(s), never connected/handled; 20 test refs (QSignalSpy) |
| src/network/shotreporter.h:82 | signal | ShotReporter::shotReported | 3 | SIG | DEAD | high | emitted at 2 site(s), never connected/handled |
| src/network/shotreporter.h:83 | signal | ShotReporter::shotReportFailed | 3 | SIG | DEAD | high | emitted at 2 site(s), never connected/handled |
| src/network/visualizeruploader.h:258 | signal | VisualizerUploader::uploadSkipped | 3 | SIG | DEAD | high | emitted at 2 site(s), never connected/handled |
| src/remote/profileservice.h:79 | invokable | ProfileService::cachedProfileByFilename | 3 | INV | TEST-ONLY | high | 4 test refs |
| src/ai/aimanager.h:46 | property | AIManager::lastRecommendation | 2 | PROP | DEAD | high | Q_PROPERTY + inline getter; notify signal recommendationReceived is consumed elsewhere and stays; m_lastRecommendation member/assignment extra |
| src/ai/aimanager.h:469 | signal | AIManager::conversationResponseReceived | 2 | SIG | DEAD | high | emitted at 1 site(s), never connected/handled |
| src/ai/aimanager.h:470 | signal | AIManager::conversationErrorOccurred | 2 | SIG | DEAD | high | emitted at 1 site(s), never connected/handled |
| src/controllers/maincontroller.h:210 | property | MainController::beanSearch | 2 | PROP | DEAD | high | Q_PROPERTY + getter; m_beanSearch member is probably still used internally |
| src/controllers/maincontroller.h:639 | signal | MainController::simulatedShotSaved | 2 | SIG | DEAD | high | emitted at 1 site(s), never connected/handled |
| src/controllers/maincontroller.h:669 | signal | MainController::shotMetadataLoaded | 2 | SIG | DEAD | high | emitted at 1 site(s), never connected/handled |
| src/core/settings_ai.h:79 | signal | SettingsAI::providerModelChanged | 2 | SIG | DEAD | high | emitted at 1 site(s), never connected/handled |
| src/core/settings_dye.h:95 | property | SettingsDye::dyeBasketSummary | 2 | PROP | DEAD | high | Q_PROPERTY + inline getter; m_dyeBasketSummary member and its assignments extra |
| src/core/updatechecker.h:50 | property | UpdateChecker::currentLaunchWasAutoRelaunch | 2 | PROP | DEAD | medium | CONSTANT property, inline getter; member is read inside Android-guarded code so it stays; medium: platform-adjacent |
| src/core/widgetlibrary.h:91 | signal | WidgetLibrary::entryRemoved | 2 | SIG | DEAD | high | emitted at 1 site(s), never connected/handled |
| src/history/equipmentstorage.h:425 | signal | EquipmentStorage::packageCreated | 2 | SIG | TEST-ONLY | high | emitted at 1 site(s), never connected/handled |
| src/history/shotimporter.h:33 | property | ShotImporter::importedFiles | 2 | PROP | DEAD | high | Q_PROPERTY + inline getter; progressChanged is shared with live totalFiles/processedFiles |
| src/history/shotimporter.h:34 | property | ShotImporter::skippedFiles | 2 | PROP | DEAD | high | same as importedFiles |
| src/history/shotimporter.h:35 | property | ShotImporter::failedFiles | 2 | PROP | DEAD | high | same as importedFiles |
| src/models/shotdatamodel.h:141 | signal | ShotDataModel::graphDataCorrected | 2 | SIG | TEST-ONLY | high | emitted at 1 site(s), never connected/handled |
| src/models/shotdatamodel.h:51 | property | ShotDataModel::portalEcAxisPadding | 2 | PROP | DEAD | high | CONSTANT property returning PortalSamples::EcAxisPadding |
| src/network/beanbaseclient.h:313 | signal | BeanBaseClient::bagLinkRecovered | 2 | SIG | TEST-ONLY | high | emitted at 1 site(s), never connected/handled |
| src/network/shotserver.h:161 | signal | ShotServer::clientConnected | 2 | SIG | TEST-ONLY | high | emitted at 1 site(s), never connected/handled; 16 test refs |
| src/network/visualizeruploader.h:248 | signal | VisualizerUploader::uploadSuccess | 2 | SIG | DEAD | high | emitted at 1 site(s), never connected/handled |
| src/remote/equipmentservice.h:76 | signal | EquipmentService::grindAnchorCleared | 2 | SIG | TEST-ONLY | high | emitted at 1 site(s), never connected/handled |
| src/remote/recipeservice.h:54 | invokable | RecipeService::requestDeactivateRecipe | 2 | INV | DEAD | high |  |
| src/screensaver/screensavervideomanager.h:100 | property | ScreensaverVideoManager::currentVideoAuthor | 2 | PROP | DEAD | high | Q_PROPERTY + getter; m_currentVideoAuthor and its assignments extra |
| src/screensaver/screensavervideomanager.h:101 | property | ScreensaverVideoManager::currentVideoSourceUrl | 2 | PROP | DEAD | high | as currentVideoAuthor |
| src/screensaver/screensavervideomanager.h:102 | property | ScreensaverVideoManager::currentItemIsImage | 2 | PROP | DEAD | high | as currentVideoAuthor |
| src/screensaver/screensavervideomanager.h:103 | property | ScreensaverVideoManager::currentMediaDate | 2 | PROP | DEAD | high | as currentVideoAuthor |
| src/screensaver/screensavervideomanager.h:113 | property | ScreensaverVideoManager::hasPersonalMedia | 2 | PROP | DEAD | high | Q_PROPERTY + inline getter; personalMediaCount is the live sibling |
| src/screensaver/screensavervideomanager.h:382 | signal | ScreensaverVideoManager::downloadError | 2 | SIG | DEAD | high | emitted at 1 site(s), never connected/handled |
| src/screensaver/screensavervideomanager.h:83 | property | ScreensaverVideoManager::lastUpdatedUtc | 2 | PROP | DEAD | high | Q_PROPERTY + getter; member used internally |
| src/weather/weathermanager.h:46 | property | WeatherManager::lastUpdate | 2 | PROP | DEAD | high | Q_PROPERTY + getter; m_lastUpdate member extra |
| src/webclient/remotetranslationmanager.h:27 | property | RemoteTranslationManager::catalogReady | 2 | PROP | TEST-ONLY | high | 9 test refs; Q_PROPERTY + inline getter; NOTIFY shared with catalogStatus |
| src/webclient/remotetranslationmanager.h:28 | property | RemoteTranslationManager::catalogStatus | 2 | PROP | TEST-ONLY | high | 2 test refs; Q_PROPERTY + inline getter |
| src/ai/aiconversation.h:117 | invokable | AIConversation::getSystemPrompt | 1 | INV | DEAD | high | inline getter; m_systemPrompt is used internally |
| src/ble/scales/flowscale.h:44 | invokable | FlowScale::resetRawFlowIntegral | 1 | INV | DEAD | high | inline; also emits rawFlowIntegralChanged |
| src/controllers/shottimingcontroller.h:124 | signal | ShotTimingController::stopAtWeightReached | 1 | SIG | DEAD | high | never emitted; never emitted (declared only) |
| src/controllers/shottimingcontroller.h:125 | signal | ShotTimingController::perFrameWeightReached | 1 | SIG | DEAD | high | never emitted; never emitted (declared only) |
| src/core/accessibilitymanager.h:84 | invokable | AccessibilityManager::announcePolite | 1 | INV | TEST-ONLY | high | inline wrapper of announce(); 1 test ref |
| src/core/accessibilitymanager.h:85 | invokable | AccessibilityManager::announceAssertive | 1 | INV | TEST-ONLY | high | inline wrapper of announce(); 1 test ref |
| src/core/memorymonitor.h:21 | property | MemoryMonitor::currentRssMB | 1 | PROP | DEAD | high | Q_PROPERTY line only; getter is used by the JSON/log report |
| src/core/memorymonitor.h:22 | property | MemoryMonitor::peakRssMB | 1 | PROP | DEAD | high | Q_PROPERTY line only; getter is used by the JSON/log report |

## Totals

| kind | DEAD | TEST-ONLY | lines (all) |
|---|---|---|---|
| invokable | 45 | 30 | 1047 |
| slot | 2 | 0 | 10 |
| property | 28 | 4 | 173 |
| signal | 22 | 11 | 91 |

Lines removable by class and confidence: DEAD/high 830, DEAD/medium 18, TEST-ONLY/high 473, TEST-ONLY/medium 0. Grand total 1321 (some rows overlap: a dead request invokable and its dead signal are listed separately but both count once).

## Scale of the scan

- Declarations extracted from src/**/*.h: 4628 (1426 signals, 1424 Q_PROPERTY, 1115 Q_INVOKABLE, 663 slots). 1861 survived the skip rules and were analysed.
- Skipped, name-based search cannot prove them dead: 2079 declared in more than one class (mostly the src/remote and src/webclient mirror classes of the real class), 224 with names of 5 letters or fewer, 453 signals that are the NOTIFY of a Q_PROPERTY (consumed implicitly by bindings; the property row covers them), 8 `override` slots (called through the base class).
- Skipped for platform guards: 3 declarations inside non-macOS guards (UpdateChecker::onInstallStatus, SerialTransport::onAndroidReadTimer, UsbDecentScale::onReadTimer), plus 5 whose definition or emit site sits in a non-macOS branch (BLEManager::bleStackRecoveryStarted: emitted in the `#else` of `#ifndef Q_OS_ANDROID`; DatabaseBackupManager::storagePermissionNeeded and firstRunRestoreResult; ProfileStorage::folderSelected; UpdateChecker::autoRelaunchPermissionGranted). 8 in total.
- Parser noise dropped after reading: BleGattQueue::{dropFor, dispatchNext, scheduleDispatch, reportDepth, reportForeignWaitEpisode, chargeForeignWait, emitDrainedIfIdle} and MqttClient::on* (private members that the parser took for signals; all are called or connected internally), SettingsGraph::STEAM_GRAPH_SIGNAL (macro-generated signals).

## Ruled out

- 127 Q_INVOKABLE/slot declarations with no outside reference but an internal caller or connect() in their own class (115 slots + 12 invokables): not removable, at most the `Q_INVOKABLE` macro or the `slots:` placement could go. A further 15 (12 slots, 3 invokables) are the same with test refs. Not listed.
- DECENZA_TESTING seams WeightProcessor::setWallClock and estimatedIntervalMsForTesting: referenced only from tests by design.
- Signals consumed only from C++ elsewhere (`&Class::signal` outside own files) or by `Connections` handlers: counted as used. Names that appear in any QML/JS/rep file, even in a different class, were treated as used (conservative).
- Properties whose name is unused but whose getter is called from other C++ were treated as used and left out (they would be Q_PROPERTY-only removals).
- tests/qml references count as use, so e.g. QML-test-only API is not listed here.

## Caveats

- Index stripped comments but not string literals; a name that only appears in a string (settings keys, MCP argument names) is kept as used.
- `lines removable` excludes cascading members: e.g. dead getters leave their `m_*` members; dead request invokables leave `*Static` helpers that other paths still use.
- Two notes where a reviewer should look first: SteamPageEditor test-only wrappers (QML and web use `dispatch()`; confirm the wrappers are not planned API), and ShotHistoryStorage::requestCreateBackup (a 34-line backup path that DatabaseBackupManager appears to have superseded).
