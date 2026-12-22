// The Loader sourceComponents below need this to resolve the page's ids. No delegates
// here, so no `required property` is needed.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtMultimedia
import Decenza

// "disabled" dims the backlight under a black overlay rather than blanking: the screen stays
// on to avoid EGL surface issues.

T.Page {
    id: screensaverPage
    objectName: "screensaverPage"
    background: Rectangle { color: "black" }

    // A disconnected replica can briefly expose an empty snapshot; an empty type
    // must not read as the disabled/black-screen mode.
    property string screensaverType: ScreensaverService.ready && ScreensaverService.state
                                     ? ScreensaverService.state.screensaverType : "videos"
    property bool isVideosMode: screensaverType === "videos"
    property bool isPipesMode: screensaverType === "pipes"
    property bool isFlipClockMode: screensaverType === "flipclock"
    property bool isAttractorMode: screensaverType === "attractor"
    property bool isDisabledMode: screensaverType === "disabled"
    property bool isShotMapMode: screensaverType === "shotmap"

    // Anti-burn-in for OLED tablets: drift the fixed overlays (clock, readout row,
    // link button) a few px on a slow cycle.
    property real driftX: 0
    property real driftY: 0
    Behavior on driftX { NumberAnimation { duration: 4000; easing.type: Easing.InOutQuad } }
    Behavior on driftY { NumberAnimation { duration: 4000; easing.type: Easing.InOutQuad } }
    Timer {
        interval: 4 * 60 * 1000  // slow enough to be imperceptible
        running: !screensaverPage.appSuspended
        repeat: true
        triggeredOnStart: true
        onTriggered: {
            screensaverPage.driftX = Math.random() * 8 - 4  // ±4px
            screensaverPage.driftY = Math.random() * 8 - 4
        }
    }

    property int videoFailCount: 0
    property bool mediaPlaying: false
    property bool isCurrentItemImage: false
    property string lastFailedSource: ""
    property string currentImageSource: ""
    property string currentMediaTicket: ""
    property var currentMedia: ({})
    property string pendingMediaRequestId: ""
    property bool screensaverServiceWasReady: ScreensaverService.ready
    property bool componentReady: false
    property bool useFirstImage: true  // which cross-fade slot is shown
    // No hardware video decoder (e.g. Android emulator) — skip all videos
    property bool videoDecoderBroken: !ScreensaverService.hasHardwareVideoDecoder

    Component.onCompleted: {
        componentReady = true
        WebDebugLogger.debug("Screensaver", "ScreensaverPage", ["Loaded, type:", screensaverType,
                    "videos:", isVideosMode, "pipes:", isPipesMode, "flipclock:", isFlipClockMode,
                    "disabled:", isDisabledMode].map(String).join(" "))
        refreshDimming(true)
        if (isVideosMode) {
            playNextMedia()
        }
    }

    onIsDisabledModeChanged: refreshDimming(true)

    function refreshDimming(resetDelay) {
        if (!componentReady)
            return
        const ready = ScreensaverService.ready
        if (resetDelay || !ready || isDisabledMode) {
            dimTimer.stop()
            dimBehavior.enabled = false
            dimOverlay.opacity = ready && isDisabledMode ? 1 : 0
            dimBehavior.enabled = true
        }
        // A disconnected snapshot can clear this display's overlay, but cannot
        // command host brightness. The facade keeps browser dimming local.
        if (!ready)
            return
        if (isDisabledMode) {
            ScreensaverService.setScreenDimming(100)
        } else if (ScreensaverService.state.dimPercent === 0) {
            dimTimer.stop()
            dimOverlay.opacity = 0
            ScreensaverService.setScreenDimming(0)
        } else {
            if (resetDelay)
                ScreensaverService.setScreenDimming(0)
            if (dimOverlay.opacity > 0)
                applyDim()
            else
                startDimming()
        }
    }

    function applyDim() {
        if (!ScreensaverService.ready)
            return
        WebDebugLogger.debug("Screensaver", "ScreensaverPage", ["Applying dim:", ScreensaverService.state.dimPercent + "% (delay was",
                    ScreensaverService.state.dimDelayMinutes, "min)"].map(String).join(" "))
        dimOverlay.opacity = ScreensaverService.state.dimPercent / 100.0
        ScreensaverService.setScreenDimming(ScreensaverService.state.dimPercent)
        // The gradient only runs in videos fallback mode
        gradientAnimation.running = false
    }

    function startDimming() {
        if (!ScreensaverService.ready)
            return
        if (ScreensaverService.state.dimDelayMinutes === 0) {
            applyDim()
        } else {
            dimTimer.restart()
        }
    }

    Connections {
        target: ScreensaverService
        function onStateChanged() {
            screensaverPage.handleScreensaverServiceReadiness()
        }
        function onMediaAvailable() {
            if (!screensaverPage.mediaPlaying)
                screensaverPage.playNextMedia()
        }
        function onCompleted(requestId, operation, success, result, reason) {
            if (operation !== "next-media" || requestId !== screensaverPage.pendingMediaRequestId)
                return
            screensaverPage.pendingMediaRequestId = ""
            if (!success || !result || !result.ticket) {
                if (screensaverPage.visible && screensaverPage.isVideosMode && !screensaverPage.appSuspended) {
                    screensaverPage.mediaPlaying = false
                    screensaverPage.currentMedia = ({})
                    screensaverPage.currentMediaTicket = ""
                }
                return
            }
            if (!screensaverPage.visible || !screensaverPage.isVideosMode || screensaverPage.appSuspended) {
                // Still correlated after a mode change mid-flight: release the
                // new host ticket rather than drop an unreachable lease.
                ScreensaverService.markPlayed(result.ticket)
                return
            }
            screensaverPage.acceptMedia(result)
        }
    }

    function handleScreensaverServiceReadiness() {
        var ready = ScreensaverService.ready
        if (ready === screensaverServiceWasReady)
            return

        screensaverServiceWasReady = ready
        refreshDimming(true)
        if (!ready) {
            // Tickets are host-owned and revoked with the connection: drop them
            // without reporting played or corrupt. Clearing the ID ignores any
            // queued completion.
            pendingMediaRequestId = ""
            stopVideoPlayer()
            mediaPlaying = false
            isCurrentItemImage = false
            currentMedia = ({})
            currentMediaTicket = ""
            currentImageSource = ""
            imageDisplay1.source = ""
            imageDisplay2.source = ""
            return
        }

        // Never replay a request or reuse the revoked ticket.
        if (visible && !appSuspended && isVideosMode)
            playNextMedia()
    }

    Connections {
        target: ScreensaverService.state
        function onItemCountChanged() {
            if (ScreensaverService.ready && !screensaverPage.mediaPlaying && ScreensaverService.state.itemCount > 0)
                screensaverPage.playNextMedia()
            screensaverPage.resumeImageRotation()
        }
        function onPersonalMediaCountChanged() {
            screensaverPage.resumeImageRotation()
        }
        function onDimPercentChanged() {
            screensaverPage.refreshDimming(false)
        }
        function onDimDelayMinutesChanged() {
            if (!ScreensaverService.ready) return
            if (dimOverlay.opacity === 0 && ScreensaverService.state.dimPercent > 0 && !screensaverPage.isDisabledMode) {
                screensaverPage.refreshDimming(false)
            }
        }
    }

    property int videoSkipCount: 0  // Guard against deep recursion when skipping broken videos
    property int videoTransitionCount: 0  // for leak monitoring

    // RSS (MB) at which video playback is abandoned. 500 MB suits Release, which
    // starts around 180 MB. ASan+UBSan Debug starts at ~463 MB on macOS and
    // plateaus near 1280 MB, so it would fire every session. Scaled, not
    // disabled: a real runaway is still caught before SIGBUS.
    readonly property real videoRssCeilingMB: ScreensaverService.instrumentedBuild() ? 2000 : 500
    property string pendingVideoSource: ""  // Source queued for next video after decoder teardown
    property bool currentVideoLoaded: false
    property real preDestroyRss: 0  // RSS at the last transition line PRINTED (for delta logging)
    property int videoTransitionsSinceLog: 0  // transitions folded into the next line that speaks

    // Stop playback while suspended: decoding to a screen that is off only spends
    // battery. (It also avoided an Android ANR, QTBUG-118231, fixed in Qt 6.9.)
    property bool appSuspended: false

    onVisibleChanged: {
        if (visible && ScreensaverService.ready && isVideosMode && !appSuspended
                && !mediaPlaying && pendingMediaRequestId.length === 0)
            playNextMedia()
    }

    // The page can stay mounted while another display changes the shared mode,
    // so entering Videos cannot rely on creation or visibility to start playback.
    onIsVideosModeChanged: {
        if (!componentReady)
            return

        if (isVideosMode) {
            if (visible && ScreensaverService.ready && !appSuspended)
                playNextMedia()
            return
        }

        // Keep an in-flight request correlated: its completion supplies media if
        // Videos is selected again, or releases the ticket otherwise.
        imageDisplayTimer.stop()
        if (ScreensaverService.ready && currentMediaTicket.length > 0)
            ScreensaverService.markPlayed(currentMediaTicket)
        currentMediaTicket = ""
        currentMedia = ({})
        mediaPlaying = false
        isCurrentItemImage = false
        currentImageSource = ""
        imageDisplay1.source = ""
        imageDisplay2.source = ""
        stopVideoPlayer()
    }

    Connections {
        target: Qt.application
        // qmllint disable missing-property
        // `state` exists: the object is a QQuickApplication
        // (qtdeclarative/src/quick/util/qquickglobal.cpp:239-241,
        // qtdeclarative/src/quick/util/qquickapplication_p.h:38). qmllint types it as
        // the base QQmlApplication, which lacks it.
        function onStateChanged() {
            if (Qt.application.state === Qt.ApplicationSuspended) {
                screensaverPage.appSuspended = true
                WebDebugLogger.debug("Screensaver", "ScreensaverPage", ["App suspended — pausing all rendering"].map(String).join(" "))
                // Stop rendering to the dead EGL surface
                if (mediaPlayerLoader.active) {
                    screensaverPage.stopVideoPlayer()
                }
                imageDisplayTimer.stop()
                gradientAnimation.running = false
            } else if (Qt.application.state === Qt.ApplicationActive && screensaverPage.appSuspended) {
                screensaverPage.appSuspended = false
                WebDebugLogger.debug("Screensaver", "ScreensaverPage", ["App resumed — restarting media"].map(String).join(" "))
                if (screensaverPage.isVideosMode && ScreensaverService.state.enabled) {
                    screensaverPage.playNextMedia()
                    // playNextMedia() may call wake() which navigates away —
                    // don't touch animation state on a page being torn down
                    if (!screensaverPage.visible) return
                }
                if (screensaverPage.isVideosMode && !screensaverPage.mediaPlaying) {
                    gradientAnimation.running = true
                }
                // onStatusChanged won't re-fire for an image loaded pre-suspend
                if (screensaverPage.isVideosMode && screensaverPage.isCurrentItemImage && screensaverPage.mediaPlaying) {
                    imageDisplayTimer.restart()
                }
            }
        }
        // qmllint enable missing-property
    }

    function playNextMedia() {
        if (!isVideosMode || !ScreensaverService.ready || !ScreensaverService.state || !visible
                || !ScreensaverService.state.enabled || appSuspended
                || pendingMediaRequestId.length > 0) {
            return
        }
        pendingMediaRequestId = ScreensaverService.nextMedia()
    }

    function stopVideoPlayer() {
        currentVideoLoaded = false
        pendingVideoSource = ""
        mediaPlayerLoader.active = false
    }

    function acceptMedia(media) {
        currentVideoLoaded = false
        currentMedia = media
        currentMediaTicket = media.ticket
        isCurrentItemImage = media.isImage === true
        var source = ScreensaverService.mediaSource(media.ticket)
        if (!source) {
            ScreensaverService.markPlayed(currentMediaTicket)
            currentMediaTicket = ""
            mediaPlaying = false
            return
        }

        if (isCurrentItemImage) {
            // Free the video decoder's memory while showing images
            stopVideoPlayer()
            mediaPlaying = true
            videoSkipCount = 0

            const slot = useFirstImage ? imageDisplay1 : imageDisplay2
            currentImageSource = source
            // A native source is the file's own URL, so a random pick can hand a
            // slot the image it already holds; an unchanged url emits no
            // statusChanged, so restart the countdown here.
            if (slot.source.toString() === source) {
                WebDebugLogger.debug("Screensaver", "ScreensaverPage", ["Image slot already holds the next pick, restarting its countdown:", source].map(String).join(" "))
                imageSlotSettled(slot)
            } else {
                slot.source = source
            }
        } else if (videoDecoderBroken) {
            // Decoder capability is host-local; a browser tries its own decoder.
            videoSkipCount++
            if (videoSkipCount > ScreensaverService.state.itemCount + 5) {
                WebDebugLogger.warn("Screensaver", "ScreensaverPage", ["No playable content (no hardware decoder) — auto-waking"].map(String).join(" "))
                videoSkipCount = 0
                mediaPlaying = false
                isCurrentItemImage = false
                wake()
                return
            }
            ScreensaverService.markPlayed(currentMediaTicket)
            currentMediaTicket = ""
            playNextMedia()
            return
        } else {
                videoTransitionCount++
                let liveRss = ScreensaverService.liveRssMB()

                // Speak only when RSS has MOVED 5 MB from the last line printed: flat
                // is expected, and the line exists to catch RSS climbing (the leak
                // below). Logging every transition put 116 and 84 lines into two
                // overnight runs (3,190 of a real tablet's 24,000-line buffer).
                // Hysteresis, not a Math.floor(rss/5) bucket: RSS sits at ~135 MB
                // and jitters ±3 MB across a bucket edge, which re-logged 36 of 116
                // transitions; this prints 2 per run. MemoryMonitor's buckets work
                // because it samples once a minute. Suppressed transitions are
                // counted into the next line, so cycling never looks stopped.
                if (liveRss >= 0)
                    videoTransitionsSinceLog++
                let movedMB = liveRss >= 0 ? liveRss - preDestroyRss : 0
                if (liveRss >= 0 && (videoTransitionCount === 1 || Math.abs(movedMB) >= 5)) {
                    let delta = videoTransitionCount > 1
                        ? " delta:" + movedMB.toFixed(1) + " MB" : ""
                    let folded = videoTransitionsSinceLog > 1
                        ? " (+" + (videoTransitionsSinceLog - 1) +
                          " transitions within 5 MB of the last line)" : ""
                    WebDebugLogger.debug("Screensaver", "ScreensaverPage", ["Video transition #" + videoTransitionCount +
                                " RSS:" + liveRss.toFixed(1) + " MB" + delta + folded +
                                " src:" + source.substring(source.lastIndexOf("/") + 1)].map(String).join(" "))
                    videoTransitionsSinceLog = 0
                    preDestroyRss = liveRss
                }

                // Qt's FFmpeg/VideoToolbox backend leaks ~5-10 MB per video transition
                // on macOS (CVPixelBufferPool not fully released). Stop video playback once RSS
                // passes the ceiling, before it reaches a SIGBUS crash.
                if (liveRss > screensaverPage.videoRssCeilingMB && screensaverPage.videoTransitionCount > 5) {
                    WebDebugLogger.warn("Screensaver", "ScreensaverPage", ["RSS ceiling exceeded (" + liveRss.toFixed(0) +
                                 " MB of " + screensaverPage.videoRssCeilingMB +
                                 " MB at transition #" + videoTransitionCount +
                                 ") — stopping video playback (Qt FFmpeg leak is unrecoverable)" +
                                 (ScreensaverService.instrumentedBuild()
                                    ? " [instrumented build: ceiling scaled up, so this is a real"
                                      + " runaway rather than sanitizer overhead]" : "")].map(String).join(" "))
                    // The leaked Metal/IOSurface memory survives Loader destruction
                    // and page teardown. The fallback gradient stays visible.
                    stopVideoPlayer()
                    mediaPlaying = false
                    return
                }

                imageDisplayTimer.stop()
                currentImageSource = ""
                useFirstImage = true
                imageDisplay1.source = ""
                imageDisplay2.source = ""
                mediaPlaying = true
                videoSkipCount = 0

                // active=false destroys the old decoder; onItemChanged re-activates
                // the Loader once item is null.
                pendingVideoSource = source
                mediaPlayerLoader.active = false
                // First play: no old item to wait for
                if (!mediaPlayerLoader.item) {
                    mediaPlayerLoader.active = true
                }
        }
    }

    function handleVideoFailure(failedPlayer, formatError) {
        // Ignore stale signals from a destroyed MediaPlayer
        if (!mediaPlayerLoader.item || currentMediaTicket.length === 0) return

        // The video surface is an inline sourceComponent, so `mediaPlayerLoader.item` is untyped
        // and its `player`/`output` reads are QObject member accesses. Extracting it is the real
        // fix, deferred: it reaches back into this page for seven members, so it is an interface
        // design, on a screen with a Qt FFmpeg leak history that makes untested change costly.
        // qmllint disable missing-property
        // An old decoder can finish an event after a replacement was requested.
        if (mediaPlayerLoader.item.player !== failedPlayer) return
        // Prevent handling the same failure twice.
        var playerSource = failedPlayer.source.toString()
        // qmllint enable missing-property
        if (playerSource === lastFailedSource) return
        lastFailedSource = playerSource

        videoFailCount++
        WebDebugLogger.warn("Screensaver", "ScreensaverPage", ["Media failed (" + videoFailCount + "/5):", playerSource].map(String).join(" "))

        // Only a native client can call a local host file corrupt. A browser
        // failure (codecs, network, access policy) must not evict the host's copy.
        if (!ScreensaverService.isRemoteClient && formatError === true
                && playerSource.indexOf("file://") === 0 && currentMediaTicket.length > 0) {
            ScreensaverService.markCorrupt(currentMediaTicket)
        } else if (currentMediaTicket.length > 0) {
            ScreensaverService.markPlayed(currentMediaTicket)
        }
        currentMediaTicket = ""

        if (videoFailCount >= 5) {
            mediaPlaying = false
            stopVideoPlayer()
            videoFailCount = 0  // Reset for when new media downloads
            return
        }

        playNextMedia()
    }

    // A lone image leaves the countdown stopped; a second one arriving while it
    // shows changes no image status, so nothing else would start it.
    function resumeImageRotation(): void {
        const slot = useFirstImage ? imageDisplay1 : imageDisplay2
        if (mediaPlaying && isCurrentItemImage && !imageDisplayTimer.running && slot.status === Image.Ready)
            imageSlotSettled(slot)
    }

    function imageSlotSettled(slot: Image): void {
        const url = slot.source.toString()
        if (url.length === 0)
            return
        if (slot.status === Image.Ready) {
            const active = slot === (useFirstImage ? imageDisplay1 : imageDisplay2)
            if (active && (ScreensaverService.state.itemCount > 1 || ScreensaverService.state.personalMediaCount > 1))
                imageDisplayTimer.restart()
        } else if (slot.status === Image.Error) {
            handleImageFailure(url)
        }
    }

    function handleImageFailure(source) {
        if (source !== currentImageSource || source === lastFailedSource)
            return
        lastFailedSource = source
        videoFailCount++
        WebDebugLogger.warn("Screensaver", "ScreensaverPage", ["Image failed:", source].map(String).join(" "))
        if (currentMediaTicket.length > 0)
            ScreensaverService.markPlayed(currentMediaTicket)
        currentMediaTicket = ""
        mediaPlaying = false
        if (videoFailCount >= 5) {
            videoFailCount = 0
            return
        }
        playNextMedia()
    }

    Timer {
        id: imageDisplayTimer
        interval: ScreensaverService.state.imageDisplayDuration * 1000
        repeat: false
        onTriggered: {
            // LRU tracking
            if (screensaverPage.currentMediaTicket.length > 0)
                ScreensaverService.markPlayed(screensaverPage.currentMediaTicket)
            screensaverPage.currentMediaTicket = ""
            screensaverPage.videoFailCount = 0
            screensaverPage.lastFailedSource = ""
            screensaverPage.useFirstImage = !screensaverPage.useFirstImage
            screensaverPage.playNextMedia()
        }
    }

    // Destroyed and recreated between videos to fully release FFmpeg decoder
    // resources (including the VideoToolbox CVPixelBufferPool on macOS). The
    // VideoOutput is inside so its retained last frame goes with the decoder.
    Loader {
        id: mediaPlayerLoader
        anchors.fill: parent
        active: false

        onItemChanged: {
            if (item === null && screensaverPage.pendingVideoSource.length > 0) {
                mediaPlayerLoader.active = true
            }
        }

        sourceComponent: Item {
            anchors.fill: parent

            property alias player: mediaPlayer
            property alias output: videoOut

            MediaPlayer {
                id: mediaPlayer
                audioOutput: AudioOutput {}

                onMediaStatusChanged: {
                    if (mediaStatus === MediaPlayer.LoadedMedia || mediaStatus === MediaPlayer.BufferedMedia) {
                        screensaverPage.currentVideoLoaded = true
                    } else if (mediaStatus === MediaPlayer.EndOfMedia) {
                        // Qt 6.12 Wasm maps HTML "emptied" to EndOfMedia, including on
                        // load (qwasmvideooutput.cpp:846-847; QTBUG-151769, fixed in 6.13).
                        // Do not consume the new host ticket before it has played.
                        if (ScreensaverService.isRemoteClient
                                && (!screensaverPage.currentVideoLoaded || duration <= 0 || position < duration))
                            return
                        if (!screensaverPage.currentMediaTicket.length) return
                        ScreensaverService.markPlayed(screensaverPage.currentMediaTicket)
                        screensaverPage.currentMediaTicket = ""
                        screensaverPage.videoFailCount = 0
                        screensaverPage.lastFailedSource = ""
                        screensaverPage.playNextMedia()
                    } else if (mediaStatus === MediaPlayer.InvalidMedia) {
                        // The parser's verdict on the bytes: a format error, so
                        // the cached file is evicted and re-fetched.
                        screensaverPage.handleVideoFailure(mediaPlayer, true)
                    }
                }

                onErrorOccurred: function(error, errorString) {
                    WebDebugLogger.warn("Screensaver", "ScreensaverPage", ["MediaPlayer error:", error, errorString].map(String).join(" "))
                    // Only FormatError implies bad on-disk bytes; the other
                    // codes are transient.
                    screensaverPage.handleVideoFailure(mediaPlayer, error === MediaPlayer.FormatError)
                }

                onPositionChanged: function(position) {
                    // A PlayingState notification alone does not prove that a
                    // frame played. Keep consecutive startup failures bounded.
                    if (screensaverPage.currentVideoLoaded && position > 0 && playbackState === MediaPlayer.PlayingState) {
                        screensaverPage.videoFailCount = 0
                        screensaverPage.lastFailedSource = ""
                    }
                }
            }

            VideoOutput {
                id: videoOut
                anchors.fill: parent
                fillMode: VideoOutput.PreserveAspectCrop
                visible: screensaverPage.isVideosMode && screensaverPage.mediaPlaying && !screensaverPage.isCurrentItemImage
            }
        }

        onLoaded: {
            // Inline sourceComponent — see handleVideoFailure for why this is not extracted.
            // qmllint disable missing-property
            item.player.videoOutput = item.output
            // Mute after attaching the video surface and before playback (QTBUG-152549). Qt 6.12's
            // Wasm backend binds its HTML element in qwasmmediaplayer.cpp:275-277;
            // qwasmaudiooutput.cpp:45-50 applies this change to that element.
            item.player.audioOutput.muted = true
            item.player.source = screensaverPage.pendingVideoSource
            item.player.play()
            // qmllint enable missing-property
        }
    }

    Item {
        id: imageContainer
        anchors.fill: parent
        visible: screensaverPage.isVideosMode && screensaverPage.mediaPlaying && screensaverPage.isCurrentItemImage

        Image {
            id: imageDisplay1
            anchors.fill: parent
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            opacity: screensaverPage.useFirstImage ? 1.0 : 0.0

            Behavior on opacity {
                NumberAnimation { duration: 2000; easing.type: Easing.InOutQuad }
            }

            onStatusChanged: screensaverPage.imageSlotSettled(imageDisplay1)
        }

        Image {
            id: imageDisplay2
            anchors.fill: parent
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            opacity: screensaverPage.useFirstImage ? 0.0 : 1.0

            Behavior on opacity {
                NumberAnimation { duration: 2000; easing.type: Easing.InOutQuad }
            }

            onStatusChanged: screensaverPage.imageSlotSettled(imageDisplay2)
        }
    }

    Loader {
        id: pipesLoader
        anchors.fill: parent
        active: Settings.app.hasQuick3D && screensaverPage.isPipesMode && !screensaverPage.appSuspended
        visible: screensaverPage.isPipesMode
        z: 0
        // By URL: PipesScreensaver is only in the module when Quick3D is.
        source: Qt.resolvedUrl("../components/PipesScreensaver.qml")
        Binding {
            target: pipesLoader.item
            property: "running"
            value: screensaverPage.isPipesMode && screensaverPage.visible && !screensaverPage.appSuspended
        }
    }

    Loader {
        id: flipClockLoader
        anchors.fill: parent
        active: screensaverPage.isFlipClockMode && !screensaverPage.appSuspended
        visible: screensaverPage.isFlipClockMode
        z: 0
        sourceComponent: FlipClockScreensaver {
            running: screensaverPage.isFlipClockMode && screensaverPage.visible && !screensaverPage.appSuspended
        }
    }

    Loader {
        id: attractorLoader
        anchors.fill: parent
        active: screensaverPage.isAttractorMode && !screensaverPage.appSuspended
        visible: screensaverPage.isAttractorMode
        z: 0
        sourceComponent: StrangeAttractorScreensaver {
            running: screensaverPage.isAttractorMode && screensaverPage.visible && !screensaverPage.appSuspended
        }
    }

    // The flat map works without Quick3D; the globe loads conditionally
    Loader {
        id: shotMapLoader
        anchors.fill: parent
        active: screensaverPage.isShotMapMode && !screensaverPage.appSuspended
        visible: screensaverPage.isShotMapMode
        z: 0
        sourceComponent: ShotMapScreensaver {
            running: screensaverPage.isShotMapMode && screensaverPage.visible && !screensaverPage.appSuspended
            topContentInset: overlayReadoutRow.visible ? overlayReadoutRow.y + overlayReadoutBackground.y + overlayReadoutBackground.height + Theme.spacingSmall : 0
        }
    }

    Rectangle {
        id: fallbackBackground
        anchors.fill: parent
        // Inline sourceComponent — see handleVideoFailure for why this is not extracted.
        // qmllint disable missing-property
        visible: screensaverPage.isVideosMode && (!screensaverPage.mediaPlaying || (!screensaverPage.isCurrentItemImage && (!mediaPlayerLoader.item || mediaPlayerLoader.item.player.playbackState !== MediaPlayer.PlayingState)))
        // qmllint enable missing-property
        z: 1

        Rectangle {
            id: gradientRect
            anchors.fill: parent
            // No initialiser: the animation's explicit `from: 0` would discard it. (A value
            // source with no `from` starts from the current value, qquickanimation.cpp:1324.)
            property real gradientHue

            gradient: Gradient {
                GradientStop {
                    position: 0.0
                    color: Qt.hsla(gradientRect.gradientHue, 0.4, 0.15, 1.0)
                }
                GradientStop {
                    position: 1.0
                    color: Qt.hsla((gradientRect.gradientHue + 0.5) % 1.0, 0.4, 0.08, 1.0)
                }
            }

            NumberAnimation on gradientHue {
                id: gradientAnimation
                from: 0
                to: 1
                duration: 30000
                loops: Animation.Infinite
            }
        }
    }

    // Credits bar
    Rectangle {
        z: 2
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: Theme.scaled(40)
        color: Qt.rgba(0, 0, 0, 0.5)

        property bool showDate: ScreensaverService.state.isPersonalCategory &&
                               ScreensaverService.state.showDateOnPersonal &&
                               (screensaverPage.currentMedia.mediaDate || "").length > 0

        // Inline sourceComponent — see handleVideoFailure for why this is not extracted.
        // qmllint disable missing-property
        visible: screensaverPage.isVideosMode &&
                 (showDate || (screensaverPage.currentMedia.author || "").length > 0) &&
                 ((mediaPlayerLoader.item && mediaPlayerLoader.item.player.playbackState === MediaPlayer.PlayingState) ||
                  (screensaverPage.isCurrentItemImage && screensaverPage.mediaPlaying))
        // qmllint enable missing-property

        Text {
            anchors.centerIn: parent
            textFormat: Text.StyledText
            text: {
                // Pexels usernames can contain emoji, which crash CoreText
                // (CopyEmojiImage) on the render thread
                var author = Theme.replaceEmojiWithImg(screensaverPage.currentMedia.author || "", Theme.scaled(14))
                if (parent.showDate) {
                    return Theme.replaceEmojiWithImg(screensaverPage.currentMedia.mediaDate || "", Theme.scaled(14))
                } else if (screensaverPage.isCurrentItemImage) {
                    return TranslationManager.translate("screensaver.photo_by", "Photo by %1 (Pexels)")
                           .arg(author)
                } else {
                    return TranslationManager.translate("screensaver.video_by", "Video by %1 (Pexels)")
                           .arg(author)
                }
            }
            color: Theme.contrastColorFor("black")
            opacity: 0.7
            font.pixelSize: Theme.scaled(14)
        }
    }

    Text {
        id: clockDisplay
        z: 2
        visible: (screensaverPage.isVideosMode && ScreensaverService.state.videosShowClock) ||
                 (screensaverPage.isPipesMode && ScreensaverService.state.pipesShowClock) ||
                 (screensaverPage.isAttractorMode && ScreensaverService.state.attractorShowClock)
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        anchors.rightMargin: Theme.scaled(50) + screensaverPage.driftX
        anchors.bottomMargin: Theme.chartMarginLarge + Theme.scaled(20) + screensaverPage.driftY  // Above credits bar
        text: Theme.clockTime(currentTime)
        color: Theme.contrastColorFor("black")
        opacity: 0.8
        font.pixelSize: Theme.scaled(80)
        font.weight: Font.Light

        property date currentTime: new Date()

        Timer {
            interval: 1000
            running: clockDisplay.visible
            repeat: true
            // clockDisplay, not `parent`: a Timer is not an Item, so `parent` resolves to
            // screensaverPage.parent and the clock never ticks. qmllint does not flag it.
            onTriggered: clockDisplay.currentTime = new Date()
        }
    }

    // Each readout is one global toggle shared across every background. The band
    // behind it keeps it legible over bright video.
    Item {
        id: overlayReadoutRow
        z: 2
        visible: !screensaverPage.isDisabledMode && overlayRow.implicitWidth > 0
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.topMargin: Theme.scaled(20) + screensaverPage.driftY
        anchors.rightMargin: Theme.scaled(50) + screensaverPage.driftX
        width: overlayRow.implicitWidth
        height: overlayRow.implicitHeight

        Rectangle {
            id: overlayReadoutBackground
            anchors.fill: overlayRow
            anchors.margins: -Theme.scaled(8)
            radius: Theme.scaled(8)
            color: Qt.rgba(0, 0, 0, 0.5)
        }

        Row {
            id: overlayRow
            spacing: Theme.scaled(16)

            WaterLevelItem {
                isCompact: true
                visible: ScreensaverService.state.overlayShowWaterLevel
                modelData: ({ displayMode: "icon" })
            }
            ShotPlanItem {
                isCompact: true
                visible: ScreensaverService.state.overlayShowShotPlan
            }
            BatteryLevelItem {
                isCompact: true
                visible: ScreensaverService.state.overlayShowBattery
                modelData: ({ displayMode: "icon" })
            }
        }
    }

    // Must NOT wake the machine on tap: stacked above the wake MouseArea so it
    // takes its own taps, and its handler never calls wake().
    Rectangle {
        id: linkButton
        z: 4
        visible: !screensaverPage.isDisabledMode && ScreensaverService.state.overlayLinkButtonEnabled
                 && ScreensaverService.state.overlayLinkButtonLabel !== ""
        // Above the dim overlay, so dim it by hand or it never dims (burn-in).
        opacity: 1.0 - dimOverlay.opacity
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.leftMargin: Theme.scaled(50) - screensaverPage.driftX
        anchors.bottomMargin: Theme.chartMarginLarge + Theme.scaled(20) + screensaverPage.driftY
        radius: Theme.scaled(8)
        color: Qt.rgba(0, 0, 0, 0.5)
        border.color: Qt.rgba(1, 1, 1, 0.4)
        border.width: 1
        width: linkButtonText.implicitWidth + Theme.scaled(32)
        height: Theme.scaled(44)

        Text {
            id: linkButtonText
            anchors.centerIn: parent
            text: ScreensaverService.state.overlayLinkButtonLabel
            color: Theme.contrastColorFor("black")
            font.pixelSize: Theme.scaled(16)
            Accessible.ignored: true
        }

        AccessibleMouseArea {
            id: linkButtonArea
            anchors.fill: parent
            accessibleName: ScreensaverService.state.overlayLinkButtonLabel
            onAccessibleClicked: Qt.openUrlExternally(screensaverPage.normalizedLinkUrl(ScreensaverService.state.overlayLinkButtonUrl))
        }
    }

    // Download progress
    Rectangle {
        z: 2
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: Theme.scaled(3)
        color: "transparent"
        visible: screensaverPage.isVideosMode && ScreensaverService.state.isDownloading

        Rectangle {
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
        width: parent.width * ScreensaverService.state.downloadProgress
            color: Theme.primaryColor
            opacity: 0.6

            Behavior on width {
                NumberAnimation { duration: 300 }
            }
        }
    }

    Timer {
        id: dimTimer
        interval: Math.max(1, ScreensaverService.state.dimDelayMinutes) * 60 * 1000
        repeat: false
        running: false
        onTriggered: screensaverPage.applyDim()
    }

    // Above clock/credits (z:2), below the touch MouseArea (z:3)
    Rectangle {
        id: dimOverlay
        anchors.fill: parent
        z: 2.5
        color: "black"
        opacity: 0

        Behavior on opacity {
            id: dimBehavior
            enabled: true
            NumberAnimation { duration: 2000; easing.type: Easing.InOutQuad }
        }
    }

    // Above dimOverlay (z:2.5), below the touch MouseArea (z:3)
    Tr {
        id: touchHint
        z: 2.75
        anchors.centerIn: parent
        key: "screensaver.touch_to_wake"
        fallback: "Touch to wake"
        color: Theme.contrastColorFor("black")
        opacity: 0.5
        font.pixelSize: Theme.scaled(24)

        OpacityAnimator {
            target: touchHint
            from: 0.5
            to: 0
            duration: 3000
            running: true
        }
    }

    // Touch anywhere to wake. Must stay below linkButton's z so that button
    // keeps its own taps.
    MouseArea {
        z: 3
        anchors.fill: parent
        Accessible.role: Accessible.Button
        Accessible.name: TranslationManager.translate("screensaver.touch_to_wake", "Touch to wake")
        Accessible.focusable: true
        Accessible.onPressAction: screensaverPage.wake()
        onPressed: screensaverPage.wake()
    }

    Keys.onPressed: wake()

    // Qt.openUrlExternally may not resolve a bare host ("example.com") on every
    // platform.
    function normalizedLinkUrl(url) {
        if (!url) return url
        return url.indexOf("://") === -1 ? "https://" + url : url
    }

    function wake() {
        HomePresetActions.wakeMachine()
    }

    StackView.onRemoved: {
        WebDebugLogger.debug("Screensaver", "ScreensaverPage", ["Waking: restoring brightness and cleaning up"].map(String).join(" "))
        stopVideoPlayer()
        mediaPlaying = false
        if (currentMediaTicket.length > 0) {
            ScreensaverService.markPlayed(currentMediaTicket)
            currentMediaTicket = ""
        }
        imageDisplayTimer.stop()
        dimTimer.stop()
        dimBehavior.enabled = false
        dimOverlay.opacity = 0
        dimBehavior.enabled = true
        ScreensaverService.restoreScreenBrightness()
        ScreensaverService.setKeepScreenOn(true)
    }

    // Auto-wake when the DE1 wakes externally (button on the machine). Scale
    // behaviour is native-only, behind the facade.
    Connections {
        target: DE1Device
        function onStateChanged() {
            if (ScreensaverService.isRemoteClient)
                return
            var state = DE1Device.stateString
            if (state !== "Sleep" && state !== "GoingToSleep") {
                ScreensaverService.wakeScale()
                AppShell.scaleDialogDeferred = true
                AppShell.idleFromScreensaverRequested()
            }
        }
    }

}
