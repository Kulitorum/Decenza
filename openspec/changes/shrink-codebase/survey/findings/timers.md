# One-shot timers: summary and the delay-guard, debounce and other entries

## Summary: counts by category

| group | PERIODIC | UI_AUTODISMISS | DEFER | TIMEOUT | DEBOUNCE | DELAY_GUARD | OTHER | total |
|---|---|---|---|---|---|---|---|---|
| A | 0 | 0 | 17 | 3 | 0 | 25 | 24 | 69 |
| B | 0 | 0 | 0 | 43 | 4 | 7 | 15 | 69 |
| C | 19 | 16 | 1 | 0 | 6 | 6 | 13 | 61 |
| all | 19 | 16 | 18 | 46 | 10 | 38 | 52 | 199 |

## DEBOUNCE + DELAY_GUARD + OTHER, by lines of machinery (desc)

| lines | grp | location | delay | cat | what it is |
|---|---|---|---|---|---|
| 36 | B | src/main.cpp:2649 | {5000,30000,60000} | OTHER | Scale reconnect retry ladder; cites #1207; has hunting/cadence logging flag. [scaleReconnectTimer] |
| 23 | B | src/main.cpp:2011 | retry ladder | OTHER | DE1 auto-reconnect backoff ladder; counter + edge-detection flag de1WasActive. [de1ReconnectTimer] |
| 18 | B | src/main.cpp:2718 | shares ladder | OTHER | Refractometer reconnect ladder, shares reconnectDelays with the scale. [refractometerReconnectTimer] |
| 16 | B | src/controllers/profilemanager.cpp:145 | exp. backoff, cap 8s | OTHER | Profile upload retry backoff; kMaxUploadRetryAttempts then DE1-communication-failure dialog. [m_profileUploadRetryTimer] |
| 14 | A | src/ble/scales/timemorescale.cpp:177 | delay (0..~2400, +150 each) | OTHER | 12 init commands paced 150ms apart with 300ms gap between rounds via chained singleShots in a loop; command pacing, not an event wait. |
| 13 | B | src/machine/machinestate.cpp:71 | 6000 | DELAY_GUARD | Waits 6s of continuous no-AC before declaring standby switch open; comment: "OUR estimate", observed spurious ~3s episode on one machine, fw v1363, #1893. Event wanted: not available (it is filtering a spurious firmware state). [m_noAcSettleTimer] |
| 12 | A | src/core/translationmanager.cpp:1086 | RETRY_DELAY_MS=10000 | OTHER | Retry backoff after server-busy (language list); bounded by MAX_RETRIES. |
| 12 | A | src/core/translationmanager.cpp:1380 | RETRY_DELAY_MS=10000 | OTHER | Retry backoff after server-busy (language download); bounded by MAX_RETRIES. |
| 12 | A | src/ble/scales/variaakuscale.cpp:120 | 200 | DELAY_GUARD | Enable notifications after discovery ("scale needs time to stabilize"); starts watchdog. de1app timing; no ready signal used; guard re-checks m_transport/m_characteristicsReady |
| 12 | A | src/network/shotuploads.cpp:252 | m_retryDelayMs*attempt | OTHER | Linear retry backoff for transient upload failures; lambda re-checks destination active. |
| 12 | A | src/machine/machinestate.cpp:786 | 200 | DELAY_GUARD | Auto-tare 200ms after hot-water timer cmds "to avoid BLE command contention - WriteWithoutResponse can silently drop packets". Event wanted: prior write complete (GATT queue/ack). Flag m_hotWaterTarePending cleared in lambda. |
| 12 | B | src/machine/machinestate.cpp:32 | 1500 | DELAY_GUARD | After hot water ends, waits for scale weight to settle before finishWaterCapture; Event wanted: scale weight stable (weight stream signal exists). No evidence cited. [m_waterSettle] |
| 11 | B | src/network/mqttclient.cpp:90 | backoff | OTHER | MQTT reconnect backoff. [m_reconnectTimer] |
| 10 | A | src/core/translationmanager.cpp:1889 | RETRY_DELAY_MS=10000 | OTHER | Retry backoff for upload on documented ordinary status; lambda abandons if pending language changed. |
| 10 | A | src/ble/scales/atomhearteclairscale.cpp:121 | 200 | DELAY_GUARD | Notification enable after discovery ("de1app timing"); then starts watchdog. de1app timing; no ready signal used; guard re-checks m_transport/m_characteristicsReady |
| 10 | A | src/simulator/firmwareflashsimulator.h:37 | m_ackMs (PreciseTimer) | OTHER | Simulated BLE write-ack latency in the dev simulator; generation counter guards stale. |
| 10 | B | src/network/relayclient.cpp:47 | kRemoteActivityTimeoutMs=30000 | OTHER | Idle expiry of remote capture session; restarted on activity. [m_remoteActivityTimer] |
| 10 | B | src/remote/importservicesource.cpp:26 | 5 min | OTHER | Idle TTL of an import transfer. [m_transferExpiry] |
| 9 | B | src/core/datamigrationclient.cpp:1767 | DISCOVERY_RETRANSMIT_SCHEDULE_MS | OTHER | UDP discovery retransmit schedule (UDP has no ack). [m_discoveryRetransmitTimer] |
| 9 | B | src/machine/machinestate.cpp:45 | 100 | DEBOUNCE | Trailing edge of a 10Hz QML emit throttle (m_weightEmitTimer elapsed). [m_weightTrailingTimer] |
| 9 | B | src/machine/machinestate.cpp:53 | 100 | DEBOUNCE | Trailing edge of 10Hz flow-rate throttle. [m_flowRateTrailingTimer] |
| 9 | C | qml/components/PresetPillRow.qml:206 | 1 | DEBOUNCE | restart() from 7 property-change handlers coalesces row recalculation (interval 1ms); comment: cached model populated by timer, not binding. [recalcTimer] |
| 8 | A | src/ble/blegattqueue.cpp:279 | policy.retryDelayMs | OTHER | Per-op retry delay policy in the GATT queue; generation counter guards stale firing. |
| 8 | A | src/ble/scales/timemorescale.cpp:129 | 200 | DELAY_GUARD | Enable notifications after discovery. de1app timing; no ready signal used; guard re-checks m_transport/m_characteristicsReady |
| 8 | A | src/ble/scales/eurekaprecisascale.cpp:105 | 200 | DELAY_GUARD | Enable notifications after discovery ("de1app uses 200ms"). de1app timing; no ready signal used; guard re-checks m_transport/m_characteristicsReady |
| 8 | A | src/ble/scales/difluidscale.cpp:155 | 100 | DELAY_GUARD | Enable notifications after discovery ("de1app uses 100ms"). Comment notes it covers link dropping inside the window. de1app timing; no ready signal used; guard re-checks m_transport/m_characteristicsReady |
| 8 | A | src/ble/scales/skalescale.cpp:125 | 3000 | DELAY_GUARD | LCD again + grams 3s into wake sequence. |
| 8 | A | src/network/shotuploads.cpp:533 | ms (server rate-limit wait) | OTHER | Wait between upload batches for rate limit; run id guards staleness. |
| 8 | A | src/ai/aiprovider.cpp:158 | delay (server-driven) | OTHER | Rate-limit/overload backoff; comment says intentional, server-driven delay, not a guard; generation counter. |
| 8 | A | src/controllers/maincontroller.cpp:1147 | startupDelayMs (30s or until a week since last check) | OTHER | Schedules firmware update check relative to lastCheckedAt (weekly cadence). Scheduled job, not a guard. |
| 8 | C | qml/pages/ScreensaverPage.qml:560 | imageDisplayDuration*1000 | OTHER | Slideshow advance per image (non-repeating, restarted each image). [imageDisplayTimer] |
| 7 | B | src/core/autowakemanager.cpp:12 | ms to next wake | OTHER | Single alarm armed for next scheduled wake time (schedule, not a guard). [m_checkTimer] |
| 7 | B | src/ble/bletransport.cpp:112 | RETRY_DELAY_MS=2000 | OTHER | Service-discovery retry backoff (m_retryCount/MAX_RETRIES). [m_retryTimer] |
| 7 | B | src/screensaver/screensavervideomanager.cpp:190 | min(msRemaining,60000) | OTHER | Waits out download rate limit then re-runs queue; time-based by nature (server limit). [m_rateLimitTimer] |
| 7 | B | src/controllers/firmwareupdater.cpp:64 | 10000 | DELAY_GUARD | Fallback for the erase-complete notification; comment: notification arrived at +1.31s on a captured DE1+/PCB 1.3 flash, can fail to arrive (A009 CCCD fragile). Event exists and is used; timer is fallback. [m_postEraseWaitTimer] |
| 7 | B | src/controllers/drinksequencecontroller.cpp:44 | IDLE_DELAY_MS=4000 | DELAY_GUARD | Wait 4s into DE1 Idle before next drink step (m_idleDelayDone flag). Event wanted: DE1 reaching/stable Idle; reason beyond header comment not stated. [m_idleDelay] |
| 7 | B | src/controllers/preparationcontroller.cpp:88 | until nearest expiry | OTHER | Schedules refresh at earliest bean/milk expiry; recomputed each refresh. [m_wakeTimer] |
| 6 | A | src/ble/scales/decentscale.cpp:236 | 200 | DELAY_GUARD | LCD wake command 200ms after discovery; skipped when displayHeldOff(). |
| 6 | A | src/network/visualizeruploader.cpp:130 | slot-now (kApiRequestIntervalMs=4000 spacing) | OTHER | Client-side request pacing/rate limit; slot arithmetic + rateLimitWait(). |
| 6 | A | src/controllers/firmwareupdater.cpp:858 | m_postUploadSettleMs=1500 | DELAY_GUARD | Wait after last chunk ACK before verify; cites Kal Freese reference Python (asyncio.sleep(1)) so DE1 BLE queue drains. Event wanted: queue drained. |
| 6 | B | src/ble/refractometers/difluidr1.cpp:40 | 100 | DELAY_GUARD | CCCD writes after characteristic discovery; comment: Qt BLE has no ready-after-discovery signal; settling needed on Android/iOS; mirrors R2/de1app. [m_initTimer] |
| 6 | B | src/ble/refractometers/difluidr2.cpp:161 | 100 | DELAY_GUARD | 100ms before first CCCD write; "device timing inherited from de1app, not a Qt limitation". [m_initTimer] |
| 6 | B | src/network/shotuploads.cpp:553 | m_rateLimitWaits | OTHER | Per-destination rate-limit wait then followRateLimit. [timer (local)] |
| 6 | B | src/network/relayclient.cpp:40 | delayMs backoff | OTHER | Relay websocket reconnect backoff. [m_reconnectTimer] |
| 6 | B | src/remote/opaquefilebundlestore.cpp:23 | 5 min | OTHER | Idle TTL of file bundle store -> clear(). [m_expiryTimer] |
| 5 | A | src/ble/scales/bookooscale.cpp:117 | 300 | DELAY_GUARD | Enable notifications after characteristic discovery; iOS CoreBluetooth CCCD "needs more time". de1app timing; no ready signal used; guard re-checks m_transport/m_characteristicsReady |
| 5 | A | src/ble/scales/bookooscale.cpp:124 | 500 | DELAY_GUARD | Second enableNotifications attempt as redundancy ("retry at 500ms", matches DecentScale pattern). Same event as above. |
| 5 | A | src/ble/scales/felicitascale.cpp:105 | 2000 | DELAY_GUARD | Enable notifications 2000ms after discovery ("de1app waits 2000ms"). de1app timing; no ready signal used; guard re-checks m_transport/m_characteristicsReady |
| 5 | A | src/ble/scales/acaiascale.cpp:241 | 1000 | DELAY_GUARD | First heartbeat 1s after scale responds; guarded by transport/ready checks. |
| 5 | A | src/ble/scales/acaiascale.cpp:279 | 200 | DELAY_GUARD | sendConfig 200ms after sendIdent ("config is sent after a short delay"); skipped once notifications arrive. |
| 5 | A | src/ble/scales/acaiascale.cpp:557 | 100 | OTHER | Repeated tare send for reliability (2nd of 3). |
| 5 | A | src/ble/scales/acaiascale.cpp:562 | 200 | OTHER | Repeated tare send for reliability (3rd of 3). |
| 5 | A | src/ble/scales/skalescale.cpp:113 | 1000 | DELAY_GUARD | Weight notifications 1s into de1app-style wake sequence. |
| 5 | A | src/ble/scales/skalescale.cpp:119 | 2000 | DELAY_GUARD | Button notifications 2s into wake sequence. |
| 5 | A | src/ble/scales/decentscale.cpp:243 | 300 | DELAY_GUARD | Enable weight notifications + arm watchdog fallback; notification issue state is tracked elsewhere (onNotificationsIssued). |
| 5 | A | src/ble/scales/decentscale.cpp:250 | 500 | DELAY_GUARD | LCD wake again "in case first was dropped" (redundant send). |
| 5 | A | src/ble/scales/decentscale.cpp:280 | 2000 | DELAY_GUARD | First heartbeat at 2000ms. |
| 5 | A | src/ble/scales/hiroiascale.cpp:105 | 200 | DELAY_GUARD | Enable notifications after discovery ("de1app uses 200ms"). de1app timing; no ready signal used; guard re-checks m_transport/m_characteristicsReady |
| 5 | A | src/ble/scales/smartchefscale.cpp:105 | 100 | DELAY_GUARD | Enable notifications after discovery ("de1app uses 100ms"). de1app timing; no ready signal used; guard re-checks m_transport/m_characteristicsReady |
| 5 | B | src/ble/de1device.cpp:108 | remainingMs since last profile upload | DELAY_GUARD | Defers startEspresso until settle window after profile upload elapses; cancelled on disconnect (comment explains why a member timer, not singleShot). Event wanted: profile upload fully applied/acked; m_lastProfileUploadCompleteMs already recorded. [m_espressoSettleTimer] |
| 5 | B | src/network/beanbaseclient.cpp:90 | kCanonicalDebounceMs=350 | DEBOUNCE | Debounces canonical search keystrokes; pending query string stored/cleared; comment explicitly calls it debounce. [m_canonicalDebounceTimer] |
| 5 | B | src/controllers/maincontroller.cpp:335 | 300 | DEBOUNCE | "Debounced to avoid BLE flood" when calibration settings change. [m_heaterTweaksTimer] |
| 5 | C | qml/components/AccessibleMouseArea.qml:88 | doubleClickInterval | DEBOUNCE | Delays single-tap until double-tap window passes (gesture disambiguation). [singleTapTimer] |
| 5 | C | qml/components/BackgroundPickerDialog.qml:701 | 250*2^(n-1), 3 tries | OTHER | Image load retry backoff on Image.Error. [retryTimer] |
| 5 | C | qml/components/EspressoCompletionCoordinator.qml:238 | 3000 | OTHER | Shows stop overlay for 3s then proceeds to leave/review navigation (also hides overlay). [stopOverlayTimer] |
| 5 | C | qml/pages/ScreensaverPage.qml:991 | dimDelayMinutes | OTHER | Idle-dim delay (setting-driven user timer). [dimTimer] |
| 4 | A | src/ble/scales/timemorescale.cpp:187 | delay+200 | OTHER | Poll after init sequence finishes (end of the paced chain). |
| 4 | C | qml/components/AccessibleMouseArea.qml:76 | longPressInterval | OTHER | Long-press gesture. [longPressTimer] |
| 4 | C | qml/components/AccessibleTapHandler.qml:79 | longPressInterval | OTHER | Long-press gesture. [longPressTimer] |
| 4 | C | qml/components/AccessibleTapHandler.qml:91 | doubleClickInterval | DEBOUNCE | Single/double-tap disambiguation. [singleTapTimer] |
| 4 | C | qml/components/SharedAccessibleTapArea.qml:42 | longPressInterval | OTHER | Long-press gesture. [longPressTimer] |
| 4 | C | qml/components/SharedAccessibleTapArea.qml:53 | doubleClickInterval | DEBOUNCE | Single/double-tap disambiguation. [singleTapTimer] |
| 4 | C | qml/components/layout/items/ScaleWeightItem.qml:294 | 600 | OTHER | Long-press gesture. [longPressTimer] |
| 4 | C | qml/pages/FlushPage.qml:622 | 500 | OTHER | Press-hold gesture to edit preset. [holdTimer] |
| 4 | C | qml/pages/HotWaterPage.qml:747 | 500 | OTHER | Press-hold gesture. [holdTimer] |
| 4 | C | qml/pages/IdlePage.qml:61 | 5000 | OTHER | Dev-only 5s hold easter egg to simulate a shot. [fakeShortHoldTimer] |
| 4 | C | qml/pages/ShotHistoryPage.qml:860 | 100 | DEBOUNCE | restart() on every contentY change near bottom; coalesces infinite-scroll loads; also stopped at two reset sites; isLoadingMore flag also guards. [loadMoreTimer] |
| 4 | C | qml/pages/SteamPage.qml:1445 | 500 | OTHER | Press-hold gesture. [holdTimer] |
| 3 | A | src/main.cpp:2045 | 500 | DELAY_GUARD | After DE1 wake, retry scale direct-connect. Waiting for: not stated (DE1 wake write / scale advertising). No evidence cited. |
| 3 | A | src/ble/scales/timemorescale.cpp:135 | 300 | DELAY_GUARD | Init sequence 300ms after notifications enabled ("official app sends twice"). Notify-enable ack not used. |
| 3 | A | src/ble/scales/timemorescale.cpp:196 | 100 | OTHER | Second keep-alive poll command 100ms after first (official app pattern). |
| 3 | A | src/ble/scales/acaiascale.cpp:204 | notifyDelay 500(Pyxis)/100 | DELAY_GUARD | Enable notifications after discovery, device-specific delay. No cited evidence beyond comment. |
| 3 | A | src/simulator/firmwareflashsimulator.h:78 | 100 | OTHER | Simulated map-notification latency in dev simulator. |
| 3 | C | qml/main.qml:1076 | 300 | DELAY_GUARD | Restarted on page change; "detect colors after page settles". Event wanted: StackView transition done. [pageColorTimer] |
| 3 | C | qml/main.qml:3914 | 200 | DELAY_GUARD | Waits for thumbnail container to render before grabToImage; event wanted: render complete. [libCaptureTimer] |
| 3 | C | qml/components/layout/items/ScaleWeightItem.qml:303 | 300 | DEBOUNCE | Single/double-tap disambiguation (tapCount). [singleTapTimer] |
| 3 | C | qml/pages/PostShotReviewPage.qml:744 | autoCloseTimeout minutes | OTHER | Inactivity auto-close of review page (setting-driven). [autoCloseTimer] |
| 2 | A | src/ble/scales/acaiascale.cpp:335 | 1000 | OTHER | Re-send config every 1s until first weight received (retry loop, only while !m_weightReceived). |
| 2 | C | qml/main.qml:343 | 150 | DELAY_GUARD | On app close: "give scale sleep command time to send", then DE1 sleep. Event wanted: BLE write ack. [scaleSleepTimer] |
| 2 | C | qml/main.qml:357 | 300 | DELAY_GUARD | "300ms to allow BLE commands to complete" before Qt.quit(). Event wanted: DE1 sleep write ack (cf. C++ drain loop at main.cpp:5025). [closeTimer] |
| 2 | C | qml/main.qml:2951 | 1000 | DELAY_GUARD | "Give direct connect time, then ensure scan is running". Event wanted: direct-connect outcome (BLEManager abort timer exists, issue #1303). [scanDelayTimer] |
| 1 | A | src/core/updatechecker.cpp:195 | 30000 | OTHER | Startup deferral of first update check ("shortly after startup"); reason not stated; no signal named. |
| 1 | A | src/ble/scales/acaiascale.cpp:205 | notifyDelay+500 | DELAY_GUARD | Start init sequence 500ms after notifications enable; notify-enable ack not used. |
| 1 | A | src/screensaver/screensavervideomanager.cpp:1468 | 100 | OTHER | Next queue item after failing to open the temp file (pacing between downloads). |
| 1 | A | src/screensaver/screensavervideomanager.cpp:1519 | 1000 | OTHER | Next video after download error (1s retry pacing). |
| 1 | A | src/screensaver/screensavervideomanager.cpp:1529 | 100 | OTHER | Next item after stale catalog index. |
| 1 | A | src/screensaver/screensavervideomanager.cpp:1545 | 1000 | OTHER | Next video after hash/validate failure (1s pacing). |
| 1 | A | src/screensaver/screensavervideomanager.cpp:1557 | 1000 | OTHER | Next video after rename failure (1s pacing). |
| 1 | A | src/screensaver/screensavervideomanager.cpp:1594 | 100 | OTHER | Continue queue after a successful download. |
| 1 | C | qml/main.qml:1176 | 100 | DELAY_GUARD | One-shot at startup running updateCurrentPageScale; reason not stated. [initPageScaleTimer] |
