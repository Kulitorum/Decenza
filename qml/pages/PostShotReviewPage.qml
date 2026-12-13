pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Templates as T
import QtQuick.Layouts
import QtQuick.Effects
import Decenza
import "../components/BagName.js" as BagName
import "../components/DateUtils.js" as DateUtils
import "../components/layout/ShotPlanConfig.js" as ShotPlanConfig

T.Page {
    id: postShotReviewPage
    // Declarative so it re-evaluates on a language change. This used to be an
    // imperative assignment in onCompleted/onActivated, which ran once and left
    // page titles in the previous language until you navigated away and back.
    readonly property string pageTitle: TranslationManager.translate("postshotreview.title", "Shot Review")

    objectName: "postShotReviewPage"
    // suppressShotChart: this page draws its own graph, and the last-shot chart
    // background would put a second set of curves behind it.
    background: ThemedPageBackground { suppressShotChart: true }

    Component.onCompleted: {
        if (Settings.graph.advancedMode)
            _refreshBaristaHistory()
        if (editShotId > 0) {
            loadShotForEditing()
            // Edits here autosave field by field; they reach the upload
            // destinations once, when the page closes.
            _heldShotId = editShotId
            _ensureReviewLease()
        }
    }
    property int _heldShotId: 0
    property string _reviewSessionId: ShotReviewActions.newRequestId()
    property string _leasedClientId: ""
    property string _leaseRequestId: ""
    property string _leaseRequestClientId: ""
    property bool _reviewActive: false

    function _ensureReviewLease() {
        if (!ShotReviewActions.ready || _heldShotId <= 0
                || _leasedClientId === ShotReviewActions.clientId || _leaseRequestId !== "")
            return
        _leaseRequestClientId = ShotReviewActions.clientId
        _leaseRequestId = ShotReviewActions.holdShotEdits(_heldShotId, _reviewSessionId)
    }

    Connections {
        target: ShotReviewActions
        function onStateChanged() {
            if (!ShotReviewActions.ready) {
                postShotReviewPage._leasedClientId = ""
                postShotReviewPage._leaseRequestId = ""
            } else
                postShotReviewPage._ensureReviewLease()
        }
        function onActionCompleted(requestId, operation, success, result, reason) {
            if (operation === "updateReviewShot" && postShotReviewPage._pendingMetadataWrites[requestId] !== undefined) {
                postShotReviewPage.finishMetadata(requestId, success, result, reason)
                if (postShotReviewPage._carryLeaveIntent !== -1)
                    Qt.callLater(function() { postShotReviewPage._continueReviewLeave() })
                return
            }
            const ownLease = operation === "hold" && requestId === postShotReviewPage._leaseRequestId
            if (ownLease) {
                postShotReviewPage._leaseRequestId = ""
                if (success && ShotReviewActions.ready
                        && postShotReviewPage._leaseRequestClientId === ShotReviewActions.clientId) {
                    postShotReviewPage._leasedClientId = ShotReviewActions.clientId
                    if (postShotReviewPage._reviewActive)
                        ShotReviewActions.setRefractometerHunt(true, postShotReviewPage._reviewSessionId)
                }
            }
            if (!success && (ownLease || result.reviewId === postShotReviewPage._reviewSessionId))
                reviewActionError.show(reason)
        }
    }
    StatusToast { id: reviewActionError; error: true }
    function openExternal(url: string): void {
        if (!ShotReviewActions.openExternalUrl(url))
            reviewActionError.show(TranslationManager.translate("common.openLinkFailed", "Could not open this link."))
    }

    StatusToast { id: shotDownloadResult }

    property string _exportRequestId: ""
    property string _exportReviewId: ""
    readonly property bool _exportBusy: _exportRequestId !== "" || shotFileDownload.busy

    function saveShotFile(format: string): void {
        if (_exportBusy) return
        _exportReviewId = _reviewSessionId
        _exportRequestId = ShotReviewActions.executeFileOperation("prepareShotDownload", {
            reviewId: _exportReviewId, shotId: editShotId, format: format
        })
        if (_exportRequestId === "") finishShotExport(false, "unavailable")
    }

    function finishShotExport(success: bool, reason: string): void {
        _exportRequestId = ""
        _exportReviewId = ""
        if (success)
            shotDownloadResult.show(TranslationManager.translate("shotdetail.downloadComplete", "Download complete."))
        else if (reason !== "saveCancelled" && reason !== "cancelled")
            reviewActionError.show(TranslationManager.translate(
                "shotdetail.exportFailed", "The shot file could not be saved (%1).").arg(reason))
    }

    LocalFileDownload {
        id: shotFileDownload
        downloadDirectly: true
        executeOperation: function(operation, args) {
            return ShotReviewActions.executeFileOperation(operation,
                Object.assign({}, args, {reviewId: postShotReviewPage._exportReviewId}))
        }
        onFinished: function(success, reason) { postShotReviewPage.finishShotExport(success, reason) }
    }
    Connections {
        target: ShotReviewActions
        function onActionCompleted(requestId, operation, success, result, reason) {
            shotFileDownload.completeOperation(requestId, operation, success, result, reason)
            if (operation !== "prepareShotDownload" || requestId !== postShotReviewPage._exportRequestId) return
            postShotReviewPage._exportRequestId = ""
            if (!success) postShotReviewPage.finishShotExport(false, reason)
            else if (!shotFileDownload.start(result) && postShotReviewPage._exportReviewId !== "") {
                ShotReviewActions.executeFileOperation("releaseBundle", {
                    reviewId: postShotReviewPage._exportReviewId, bundleId: result.bundleId
                })
                postShotReviewPage.finishShotExport(false, "saveUnavailable")
            }
        }
    }

    // Barista names from history, read only when the advanced-only field is shown: at page
    // open in advanced mode, else when advanced mode is switched on. The query cost ~32 ms of
    // this page's open on a Galaxy Tab A9+ (#1976), and the page opens after every shot.
    // Refreshed on a write once read, never per keystroke: the suggestions binding below reads
    // `editBarista`, which onTextEdited rewrites on every character, and calling the getter
    // there ran a SELECT DISTINCT each time (1.1 ms median, 35 ms worst on a real database).
    property var _baristaHistory: []
    property bool _baristaHistoryLoaded: false
    property string _baristaRequestId: ""
    property string _shotLoadRequestId: ""
    property string _deleteRequestId: ""
    // A bean named by its values (a Bean Base link, a bean confirmed in Change
    // Beans) is placed in a bag by the host; this reads back which.
    property string _bagRefreshRequestId: ""
    function _refreshShotBag() {
        if (editShotId > 0) _bagRefreshRequestId = HistoryService.requestShot(editShotId)
    }
    // Correlated metadata acknowledgements keep an optimistically advanced
    // local baseline from making an outstanding save look clean to beforeunload.
    property var _pendingMetadataWrites: ({})
    function _refreshBaristaHistory() {
        _baristaHistoryLoaded = true
        if (!HistoryService.ready) {
            _baristaHistory = []
            return
        }
        _baristaRequestId = HistoryService.requestBaristas()
    }
    // The shot was deleted while another page covered this one: leave when uncovered.
    property bool _shotGone: false
    StackView.onActivated: {
        if (_shotGone) {
            AppShell.backRequested()
            return
        }
        // Hunt for the refractometer while this page is open: activation kicks
        // an immediate scan, and BLEManager keeps scans back-to-back until the
        // refractometer connects (C++ guards handle not-configured/connected).
        // After the page's first frame, not before it: starting the scan held up
        // the page's open by ~27 ms on a Galaxy Tab A9+ (#1976).
        _huntAfterFrame = true
    }
    property bool _huntAfterFrame: false
    Connections {
        target: postShotReviewPage._huntAfterFrame ? postShotReviewPage.Window.window : null
        function onFrameSwapped() {
            postShotReviewPage._huntAfterFrame = false
            postShotReviewPage._reviewActive = true
            postShotReviewPage._ensureReviewLease()
            if (postShotReviewPage._leasedClientId !== "")
                ShotReviewActions.setRefractometerHunt(true, postShotReviewPage._reviewSessionId)
        }
    }

    // Flush edits while the page is live; destruction only releases its leases.
    Component.onDestruction: {
        ShotReviewActions.setRefractometerHunt(false, _reviewSessionId)
        HomePresetActions.withdrawMilkSample("review")
        // Only queues network requests: no DB write or Keyboard.commit(), which are
        // unsafe during destruction. A failure is logged by the uploader.
        if (_heldShotId > 0) ShotReviewActions.releaseShotEdits(_heldShotId, _reviewSessionId)
    }

    // Flush whenever the page loses the foreground within the stack (back, a
    // child page pushed on top) so a deferred/in-progress edit is persisted.
    // Note this fires only on stack transitions — NOT on app backgrounding,
    // where the suspended event loop is what stops scan activity.
    // Also end the refractometer hunt — continuous scanning is scoped to this
    // page being the active page — and withdraw the milk sample offered here.
    StackView.onDeactivating: {
        // The host keeps hunting while another review still observes the device.
        _huntAfterFrame = false
        _reviewActive = false
        ShotReviewActions.setRefractometerHunt(false, _reviewSessionId)
        HomePresetActions.withdrawMilkSample("review")
        // Saves the latest refractometer reading even if it was still settling; accepted, since a
        // late reading is within measurement error. An early one reads high.
        autosave()
    }

    function handleBack() {
        requestReviewLeave(-2)
    }

    property int _carryLeaveIntent: -1
    property string _carryPreviewRequest: ""
    property string _carryApplyRequest: ""
    property var _carryProposal: ({})
    property bool _bagSelectionPending: false

    function requestReviewLeave(intent) {
        if (_carryLeaveIntent !== -1) return
        _carryLeaveIntent = intent
        autosave()
        _continueReviewLeave()
    }
    function _continueReviewLeave() {
        if (_carryLeaveIntent === -1 || _carryPreviewRequest !== "" || _carryApplyRequest !== ""
            || _carryProposal.proposalId || carryForwardDialog.opened
            || Object.keys(_pendingMetadataWrites).length > 0) return
        if (_bagSelectionPending || _bagRefreshRequestId !== "") return
        if (_saveFailed) {
            _carryLeaveIntent = -1
            reviewActionError.show(TranslationManager.translate("postshotreview.saveBeforeLeaving", "Could not save your shot changes. Please try again."))
            return
        }
        if (editShotId !== HistoryService.lastSavedShotId || !_editLoaded || !ShotReviewActions.ready
            || _leasedClientId === "" || Object.keys(_reviewOpeningValues).length === 0) {
            _finishReviewLeave()
            return
        }
        _carryPreviewRequest = ShotReviewActions.executeFileOperation("previewCarryForward", {
            reviewId: _reviewSessionId, shotId: editShotId,
            opening: _reviewOpeningValues, saved: captureCarryForwardState()
        })
        if (_carryPreviewRequest === "") _finishReviewLeave()
    }
    function _finishReviewLeave() {
        const intent = _carryLeaveIntent
        _carryLeaveIntent = -1
        _carryPreviewRequest = ""
        _carryProposal = ({})
        carryForwardDialog.close()
        // An operation or child page may have taken over while the host replied.
        if (!_reviewActive) return
        if (intent === -2) AppShell.backRequested()
        else if (intent >= 0) _performStep(intent)
    }
    function _abandonCarryForward() {
        _carryLeaveIntent = -1
        _carryPreviewRequest = ""
        _carryProposal = ({})
        carryForwardDialog.close()
    }
    Connections {
        target: ShotReviewActions
        function onCarryForwardInvalidated(reviewId) {
            if (reviewId === postShotReviewPage._reviewSessionId && postShotReviewPage._carryApplyRequest === "")
                postShotReviewPage._finishReviewLeave()
        }
        function onStateChanged() {
            if (!ShotReviewActions.ready) {
                postShotReviewPage._reviewOpeningValues = ({})
                postShotReviewPage._abandonCarryForward()
            }
        }
        function onActionCompleted(requestId, operation, success, result, reason) {
            if (operation === "previewCarryForward" && requestId === postShotReviewPage._carryPreviewRequest) {
                postShotReviewPage._carryPreviewRequest = ""
                if (postShotReviewPage._carryLeaveIntent === -1) return
                if (success && result.eligible) {
                    postShotReviewPage._carryProposal = result
                    carryForwardDialog.open()
                } else {
                    if (!success) {
                        postShotReviewPage._abandonCarryForward()
                        postShotReviewPage._reviewOpeningValues = ({})
                        reviewActionError.show(reason)
                    } else postShotReviewPage._finishReviewLeave()
                }
            } else if (operation === "applyCarryForward" && requestId === postShotReviewPage._carryApplyRequest) {
                postShotReviewPage._carryApplyRequest = ""
                if (success) postShotReviewPage._finishReviewLeave()
                else {
                    postShotReviewPage._abandonCarryForward()
                    reviewActionError.show(reason)
                }
            }
        }
    }
    Connections {
        target: MachineState
        function onPhaseChanged() {
            if (MachineState.phase === MachineState.Phase.EspressoPreheating
                || MachineState.phase === MachineState.Phase.Steaming
                || MachineState.phase === MachineState.Phase.HotWater
                || MachineState.phase === MachineState.Phase.Flushing
                || MachineState.phase === MachineState.Phase.Disconnected)
                postShotReviewPage._abandonCarryForward()
        }
    }

    function carryForwardValue(field, value) {
        if (field === "doseWeight" || field === "doseWeightG" || field === "doseG" || field === "targetWeight")
            return Number(value).toFixed(1).replace(/\.0$/, "") + " g"
        return String(value ?? "")
    }
    function carryForwardSummary() {
        const labels = {
            bagId: TranslationManager.translate("postshotreview.carry.beans", "Beans"),
            beanBrand: TranslationManager.translate("postshotreview.carry.roaster", "Roaster"),
            beanType: TranslationManager.translate("postshotreview.carry.coffee", "Coffee"),
            roastDate: TranslationManager.translate("postshotreview.carry.roasted", "Roast date"),
            roastLevel: TranslationManager.translate("postshotreview.carry.roast", "Roast level"),
            doseWeight: TranslationManager.translate("postshotreview.carry.dose", "Dose"),
            doseWeightG: TranslationManager.translate("postshotreview.carry.dose", "Dose"),
            doseG: TranslationManager.translate("postshotreview.carry.dose", "Dose"),
            grinderSetting: TranslationManager.translate("postshotreview.carry.grind", "Grind"),
            grindPinned: TranslationManager.translate("postshotreview.carry.grind", "Grind"),
            lastGrindSetting: TranslationManager.translate("postshotreview.carry.grind", "Grind"),
            rpm: "RPM", rpmPinned: "RPM", lastRpm: "RPM",
            equipmentId: TranslationManager.translate("postshotreview.carry.equipment", "Equipment"),
            barista: TranslationManager.translate("postshotreview.carry.barista", "Barista"),
            targetWeight: TranslationManager.translate("postshotreview.carry.target", "Stop at (ratio unchanged)")
        }
        const lines = []
        const changes = _carryProposal.changes || []
        for (let i = 0; i < changes.length; ++i) {
            const row = changes[i]
            if (row.field === "beanBaseId" || row.field === "beanBaseJson") continue
            let before = carryForwardValue(row.field, row.before), after = carryForwardValue(row.field, row.after)
            if (row.field === "bagId") {
                before = BagName.fullName({ roasterName: _carryProposal.previousBagRoaster, coffeeName: _carryProposal.previousBagName })
                after = BagName.fullName({ roasterName: _carryProposal.bagRoaster, coffeeName: _carryProposal.bagName })
            } else if (row.field === "equipmentId") {
                before = String(RecipeContext.preferences.dyeEquipmentName || before)
                after = editEquipmentName || after
            }
            lines.push((labels[row.field] || row.field) + ": " + before + " → " + after)
        }
        if (changes.some(function(row) { return row.field === "beanBaseId" || row.field === "beanBaseJson" }))
            lines.push(TranslationManager.translate("postshotreview.carry.beanDetails", "Bean details will also be updated."))
        const effects = _carryProposal.persistentEffects || []
        for (let j = 0; j < effects.length; ++j) {
            const effect = effects[j]
            const record = effect.record === "recipe"
                ? TranslationManager.translate("postshotreview.carry.recipe", "Saved recipe") + " “" + (_carryProposal.recipeName || "") + "”"
                : effect.record === "equipment"
                ? TranslationManager.translate("postshotreview.carry.savedEquipment", "Saved equipment") + " “" + (_carryProposal.equipmentName || "") + "”"
                : TranslationManager.translate("postshotreview.carry.bag", "Saved bag") + " “" + (_carryProposal.bagName || "") + "”"
            if (effect.field === "bagId" || effect.field === "beanValues")
                lines.push(record + ": " + TranslationManager.translate("postshotreview.carry.recipeBag", "use the corrected beans"))
            else lines.push(record + ": " + (labels[effect.field] || effect.field)
                            + " " + carryForwardValue(effect.field, effect.before) + " → " + carryForwardValue(effect.field, effect.after))
        }
        return lines.join("\n")
    }
    DecenzaDialog {
        id: carryForwardDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(Theme.scaled(540), parent ? parent.width * 0.9 : Theme.scaled(540))
        modal: true
        closePolicy: Popup.NoAutoClose
        title: TranslationManager.translate("postshotreview.carry.title", "Update the next shot with these changes?")
        background: Rectangle {
            color: Theme.surfaceColor
            radius: Theme.cardRadius
            border.width: 1
            border.color: Theme.borderColor
        }
        contentItem: ColumnLayout {
            spacing: Theme.scaled(16)
            Text {
                Layout.fillWidth: true
                text: TranslationManager.translate("postshotreview.carry.saved", "Your shot edits are saved. You can also update the next shot:")
                font: Theme.bodyFont
                color: Theme.textColor
                wrapMode: Text.WordWrap
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(summaryText.implicitHeight, Theme.scaled(280))
                contentWidth: availableWidth
                Text {
                    id: summaryText
                    width: parent.width
                    text: postShotReviewPage.carryForwardSummary()
                    font: Theme.bodyFont
                    color: Theme.textColor
                    wrapMode: Text.WordWrap
                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                }
            }
            RowLayout {
                Layout.fillWidth: true
                AccessibleButton {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("postshotreview.carry.keep", "Leave next shot unchanged")
                    accessibleName: text
                    enabled: postShotReviewPage._carryApplyRequest === ""
                    onClicked: postShotReviewPage._finishReviewLeave()
                }
                AccessibleButton {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("postshotreview.carry.apply", "Update next shot")
                    accessibleName: text
                    primary: true
                    enabled: postShotReviewPage._carryApplyRequest === ""
                    onClicked: {
                        postShotReviewPage._carryApplyRequest = ShotReviewActions.executeFileOperation("applyCarryForward", {
                            reviewId: postShotReviewPage._reviewSessionId,
                            proposalId: postShotReviewPage._carryProposal.proposalId
                        })
                    }
                }
            }
        }
    }

    // Intercept Android system back button / Escape key; reset auto-close on any key
    focus: true
    Keys.onPressed: function(event) { resetAutoCloseTimer() }
    Keys.onReleased: function(event) {
        if (event.key === Qt.Key_Back || event.key === Qt.Key_Escape) {
            event.accepted = true
            handleBack()
        } else if (Window.activeFocusItem instanceof TextInput || Window.activeFocusItem instanceof TextEdit) {
            // Text items never accept a key release (qquickitem.cpp:4197-4200), so it reaches the page.
            return
        } else if (event.key === Qt.Key_Left && canGoNewer) {
            // Same order as the Newer/Older buttons.
            event.accepted = true
            stepTo(currentIndex - 1)
        } else if (event.key === Qt.Key_Right && canGoOlder) {
            event.accepted = true
            stepTo(currentIndex + 1)
        }
    }

    property int editShotId: 0  // Shot ID to edit (always use edit mode now)
    property var editShotData: ({})  // Loaded shot data when editing
    property bool isEditMode: editShotId > 0
    readonly property bool hasCurves: !!(editShotData.pressure && editShotData.pressure.length > 0)

    // How the shot went and what changed since the previous shot on its profile:
    // ShotHistoryStorage::requestShotOutcome, re-read after each saved edit.
    property var shotOutcome: ({})
    property string _outcomeRequestId: ""

    // The list the page was opened from, newest first (ShotHistoryPage.getNavigableShotIds);
    // empty when opened for one shot.
    property var shotIds: []
    readonly property var navigationContext: ({editShotId: editShotId, shotIds: shotIds, autoClose: autoClose})
    readonly property int currentIndex: shotIds.indexOf(editShotId)
    readonly property bool canGoNewer: currentIndex > 0
    readonly property bool canGoOlder: currentIndex >= 0 && currentIndex < shotIds.length - 1
    readonly property string positionText: TranslationManager.translate("shotdetail.accessible.position", "Shot %1 of %2")
        .arg(currentIndex + 1).arg(shotIds.length)
    property int _swipeDirection: 0
    property bool _stepping: false
    property int _pendingStepShotId: 0

    // Step to another shot in the list: the edit in hand is saved to the shot it was
    // made on, and undo, the upload hold and auto-close end with it.
    function stepTo(index) {
        // Not while the previous step's shot is still loading: a second step would
        // drop both loads and leave the page faded out with nothing to save to.
        if (_stepping || index < 0 || index >= shotIds.length || index === currentIndex) return
        requestReviewLeave(index)
    }
    function _performStep(index) {
        autosave()
        reviewGraph.dismissInspect()
        autoClose = false
        _swipeDirection = index > currentIndex ? 1 : -1
        stepAnimation.targetId = shotIds[index]
        stepAnimation.restart()
    }
    function _loadSteppedShot(shotId) {
        // Only the unsent UI intent belongs to this page's previous shot.
        _pendingAnchorSide = ""
        _pendingAnchorShotId = -1
        _pendingAnchorPackageId = -1
        _pendingAnchorReplace = false
        // Retain the current shot, draft and lease until the replacement loads.
        _stepping = true
        _pendingStepShotId = shotId
        _shotLoadRequestId = HistoryService.requestShot(shotId)
    }

    function _acceptSteppedShot(shotId) {
        if (_heldShotId > 0) ShotReviewActions.releaseShotEdits(_heldShotId, _reviewSessionId)
        _undoStack = []
        _undoDepth = 0
        _lastEditKey = ""
        _committedState = ({})
        _editLoaded = false
        _saveFailed = false
        _uploadAfterSaveId = 0
        r2CommitPending = false
        pendingVisualizerUpdate = false
        pendingDecentUpdate = false
        _decentUploaded = false
        _decentState = ({})
        _visualizerId = ""
        // _applyLoadedShot keeps a non-zero TDS as a live reading for the shot it loads.
        editDrinkTds = 0
        editDrinkTdsTempC = 0
        editDrinkEy = 0
        shotOutcome = ({})
        editShotId = shotId
        _heldShotId = shotId
        _reviewSessionId = ShotReviewActions.newRequestId()
        _leasedClientId = ""
        _leaseRequestId = ""
        _ensureReviewLease()
    }

    SequentialAnimation {
        id: stepAnimation
        property int targetId: 0
        ParallelAnimation {
            NumberAnimation { target: pageColumn; property: "opacity"; to: 0; duration: 140; easing.type: Easing.InQuad }
            NumberAnimation { target: contentSlide; property: "x"; to: postShotReviewPage._swipeDirection * -Theme.scaled(50); duration: 140; easing.type: Easing.InQuad }
        }
        ScriptAction {
            script: {
                contentSlide.x = postShotReviewPage._swipeDirection * Theme.scaled(50)
                postShotReviewPage._loadSteppedShot(stepAnimation.targetId)
            }
        }
    }
    ParallelAnimation {
        id: enterAnimation
        NumberAnimation { target: pageColumn; property: "opacity"; from: 0; to: 1; duration: 180; easing.type: Easing.OutQuad }
        NumberAnimation { target: contentSlide; property: "x"; to: 0; duration: 180; easing.type: Easing.OutQuad }
    }

    function inspectGraphAt(x, y) {
        if (x > reviewGraph.plotArea.x + reviewGraph.plotArea.width) reviewGraph.toggleRightAxis()
        else reviewGraph.inspectAtPosition(x, y)
    }

    // Field selection + order for the snapshot line, taken from the user's first
    // idle-page Shot Plan widget so this line shows the fields they configured.
    // Reactive on layout edits. Only the item list is used — the snapshot is
    // always a plain fragment line (sentence/stacked toggles are ignored).
    readonly property var _shotPlanItemOrder:
        ShotPlanConfig.itemOrderFromLayoutJson(LayoutService.layoutConfiguration)

    // The shot-time profile's defaults (from the frozen profileJson snapshot),
    // for the override highlights — "was the recorded value a deviation from
    // the profile it ran?" 0 when the snapshot lacks the field, which disables
    // the highlight (a frozen shot must never borrow the live dial's override
    // state). The temperature comparison is essential, not cosmetic: the save
    // path records temperatureOverrideC for EVERY shot (user override or
    // profile default), so t > 0 alone does not mean "overridden".
    readonly property var _shotProfileDefaults: {
        if (!editShotData.profileJson) return ({ yield: 0, temp: 0 })
        try {
            let p = JSON.parse(editShotData.profileJson)
            return { yield: p.target_weight || 0, temp: p.espresso_temperature || 0 }
        } catch (e) { return ({ yield: 0, temp: 0 }) }
    }
    readonly property real _shotProfileYield: _shotProfileDefaults.yield
    readonly property bool _shotTempOverridden:
        (editShotData.temperatureOverrideC || 0) > 0 && _shotProfileDefaults.temp > 0
        && Math.abs(editShotData.temperatureOverrideC - _shotProfileDefaults.temp) > 0.1

    // Recipe identity for the recipe card, live-resolved by editShotData.recipeId
    // (follows renames). Grind/rpm on that card comes from this page's live edit
    // state, never this map's pin.
    RecipeResolver {
        id: recipeResolver
        sourceRecipeId: postShotReviewPage.editShotData.recipeId || -1
    }

    // --- Read-only recipe-component row text (from the page's live edit state) ---
    function recipeProfileText() {
        var parts = []
        if (editShotData.profileName) parts.push(editShotData.profileName)
        var t = editShotData.temperatureOverrideC || 0
        if (t > 0) parts.push(Math.round(Theme.cToDisplay(t)) + Theme.tempUnitSuffix())
        return parts.join(" · ")
    }
    function recipeDoseYieldText() {
        // The dial-in card states the PLAN, the shot's recorded target; the
        // achieved weight has its own editable field above. Falls back to the
        // achieved weight only when no target was recorded (volume/timer profiles).
        var dose = editDoseWeight || 0
        var yieldG = (editShotData.targetWeightG || 0) > 0 ? editShotData.targetWeightG
                                                           : (editDrinkWeight || 0)
        if (dose > 0 && yieldG > 0) return dose.toFixed(1) + "g → " + yieldG.toFixed(1) + "g"
        if (dose > 0) return dose.toFixed(1) + "g"
        return ""
    }
    // Read-only dial-in for the recipe card: dose → yield · grind · rpm (rpm
    // only for rpm-capable grinders). Grind itself is edited in the Dial-in row above.
    function recipeDialInText() {
        var _ = TranslationManager.translationVersion
        var parts = []
        var dy = recipeDoseYieldText()
        if (dy !== "") parts.push(dy)
        if (editGrinderSetting.length > 0)
            parts.push(TranslationManager.translate("equipment.card.lastGrind", "Grind %1").arg(editGrinderSetting))
        if (editRpm > 0 && editRpmCapable)
            parts.push(TranslationManager.translate("equipment.card.lastRpm", "%1 rpm").arg(editRpm))
        return parts.join(" · ")
    }
    function recipeSteamText() {
        if (!editShotData.steamJson) return ""
        try {
            let s = JSON.parse(editShotData.steamJson)
            if (!s.hasMilk) return ""
            let parts = []
            if (s.pitcherName) parts.push(s.pitcherName)
            if ((s.milkWeightG || 0) > 0)
                parts.push(TranslationManager.translate("recipes.list.milkWeight", "%1g milk").arg(Math.round(s.milkWeightG)))
            return parts.join(" · ")
        } catch (e) { WebDebugLogger.warn("Steam", "PostShotReviewPage", ["bad steamJson on shot", editShotData.id, e].map(String).join(" ")); return "" }
    }
    function recipeWaterText() {
        if (!editShotData.hotWaterJson) return ""
        try {
            let w = JSON.parse(editShotData.hotWaterJson)
            if (!w.hasWater) return ""
            let parts = []
            if (w.vesselName) parts.push(w.vesselName)
            return parts.join(" · ")
        } catch (e) { WebDebugLogger.warn("Shot", "PostShotReviewPage", ["bad hotWaterJson on shot", editShotData.id, e].map(String).join(" ")); return "" }
    }

    // RecipeField (labeled component row) is a shared component in
    // qml/components/RecipeField.qml.

    Tr { id: trRowProfile; key: "recipes.wizard.rowProfile"; fallback: "Profile"; visible: false }
    Tr { id: trRowBeans; key: "shotdetail.beaninfo"; fallback: "Beans"; visible: false }
    Tr { id: trRowDialIn; key: "shotdetail.recipe.dialIn"; fallback: "Dial-in"; visible: false }
    Tr { id: trRowSteam; key: "recipes.wizard.rowSteam"; fallback: "Steam / milk"; visible: false }
    Tr { id: trRowWater; key: "recipes.wizard.rowHotWater"; fallback: "Hot water"; visible: false }
    Tr { id: trRowEquipment; key: "shotdetail.equipment"; fallback: "Equipment"; visible: false }

    // Multi-reading refractometer runs. avgTotal > 0 means a run is in flight; both
    // reset when it finishes so the button returns to its resting label.
    //
    // These only ever populate for a run the DEVICE decided to make multi-reading:
    // a loop test on an unsettled prism, or an averaged run if the R2's own test
    // count was raised outside Decenza. Nothing here requests one.
    property int avgDone: 0
    property int avgTotal: 0
    // A reading has arrived that has not been committed yet. The driver delivers a
    // value per reading during a settling or averaged run, so committing on arrival
    // wrote the shot record once per reading — each one superseded by the next.
    property bool r2CommitPending: false

    Connections {
        // Deliberately NOT gated on ShotReviewActions.refractometerConnected, unlike the
        // tdsChanged block below. That block must re-attach when the R2 connects after
        // the page opens. This one must keep firing while it DISconnects: the driver
        // emits connectedChanged before measuringChanged, and connectedChanged drives
        // refractometerConnectedChanged synchronously — so the extra term would
        // re-evaluate this target to null and the measuringChanged that ends the run
        // would be delivered to nothing, stranding the progress label and the pending
        // commit. The device object itself stays non-null across a disconnect.
        target: ShotReviewActions

        function onRefractometerAverageProgress(reviewId, completed, total) {
            if (reviewId !== postShotReviewPage._reviewSessionId) return
            postShotReviewPage.avgDone = completed
            postShotReviewPage.avgTotal = total
        }
        // Native shows these in main.qml's dialog; the web client has only this page.
        // The owner is the review that holds the refractometer, measuring or not.
        function onRefractometerError(reviewId, message) {
            if (Qt.platform.os !== "wasm") return
            if (reviewId !== "" && reviewId !== postShotReviewPage._reviewSessionId) return
            reviewActionError.show(message)
            if (AccessibilityManager.enabled)
                AccessibilityManager.announce(TranslationManager.translate("common.accessibility.errorPrefix", "Error:")
                                              + " " + message, true)
        }
        // The end of a run is the commit point. measurementComplete fires exactly once
        // per run — the driver separates delivering a value from declaring the run
        // over — so this is where a reading becomes a saved reading.
        function onRefractometerMeasurementComplete(reviewId) {
            if (reviewId !== postShotReviewPage._reviewSessionId) return
            postShotReviewPage.avgDone = 0
            postShotReviewPage.avgTotal = 0
            postShotReviewPage.commitPendingR2Reading()
        }
        function onRefractometerMeasuringChanged() {
            if (!ShotReviewActions.refractometerMeasuring) {
                postShotReviewPage.avgDone = 0
                postShotReviewPage.avgTotal = 0
                // Covers a run that ends without a terminal status — the watchdog
                // clears the measuring state but emits no measurementComplete, and a
                // reading that arrived is still the user's reading.
                postShotReviewPage.commitPendingR2Reading()
            }
        }
    }

    function commitPendingR2Reading() {
        if (!r2CommitPending) return
        r2CommitPending = false
        autosave("r2", true)
    }

    property bool autoClose: true  // false when user opens manually (no auto-dismiss)
    property string uploadError: ""
    // Reason a policy-based skip rejected the upload (maintenance profile,
    // too-short shot). Surfaced as informational text — not red error styling —
    // because the system intentionally chose not to upload.
    property string uploadSkipReason: ""
    property bool pendingVisualizerUpdate: false  // set when a metadata edit has been saved locally but not yet PATCHed to visualizer
    property bool pendingDecentUpdate: false      // the same, for the Decent account
    // Whether this shot is in the Decent account (decentUploadStateReady), and the
    // whole state for the uploads card.
    property bool _decentUploaded: false
    property var _decentState: ({})
    // visualizerId from DB, captured before any Object.assign strips Q_GADGET fields. Captured in _applyLoadedShot
    // and refreshed in onUploadSucceededForShot (a fresh upload completed for THIS shot — from
    // this page or from the shot-completion background uploader) so the "Re-Upload" button label
    // and the Upload button's in-sync state see a stable value after saveEditedShot replaces
    // editShotData with a plain JS object.
    property string _visualizerId: ""

    // Auto-close timer: return to idle after configured timeout
    // 0 = instant (handled in main.qml, never reaches this page)
    // 1-30 = minutes, 31 = never
    property int autoCloseTimeout: Number(RecipeContext.preferences.postShotReviewTimeout ?? 31)

    Timer {
        id: autoCloseTimer
        interval: postShotReviewPage.autoCloseTimeout * 60000
        running: postShotReviewPage.autoClose
                 && postShotReviewPage._carryLeaveIntent === -1
                 && postShotReviewPage.autoCloseTimeout > 0
                 && postShotReviewPage.autoCloseTimeout < 31
                 && postShotReviewPage.StackView.status === StackView.Active
        onTriggered: {
            // Auto-close: flush any pending edit and exit
            postShotReviewPage.handleBack()
        }
    }

    // Reset timer on user interaction
    function resetAutoCloseTimer() {
        if (autoCloseTimer.running) {
            autoCloseTimer.restart()
        }
    }

    // Detect taps anywhere on the page
    TapHandler {
        onTapped: postShotReviewPage.resetAutoCloseTimer()
    }
    // One plot height for every way the page opens; the review page's old key is
    // the default until the handle writes the new one.
    property real graphHeight: {
        const current = Number(RecipeContext.preferences["shotPage/graphHeight"] || 0)
        if (current > 0) return current
        const legacy = Number(RecipeContext.preferences["postShotReview/graphHeight"] || 0)
        return legacy > 0 ? legacy : Theme.scaled(220)
    }
    property var _reviewPreferenceRequests: ({})
    function saveReviewPreference(name, value) {
        const requestId = RecipeContext.newRequestId()
        const pending = Object.assign({}, _reviewPreferenceRequests)
        pending[requestId] = name
        _reviewPreferenceRequests = pending
        RecipeContext.setPreference(requestId, name, value, RecipeContext.revision)
    }
    Connections {
        target: RecipeContext
        function onPreferenceCompleted(requestId, name, success, preferences, reason) {
            if (postShotReviewPage._reviewPreferenceRequests[requestId] === undefined) return
            const pending = Object.assign({}, postShotReviewPage._reviewPreferenceRequests)
            delete pending[requestId]
            postShotReviewPage._reviewPreferenceRequests = pending
            if (!success) {
                WebDebugLogger.warn("Shot", "PostShotReviewPage", ["Review preference not saved", name, reason].join(" "))
                RecipeContext.refresh()
            }
        }
    }

    // Load shot data for editing (async)
    function refreshShotOutcome(shotId) {
        _outcomeRequestId = HistoryService.requestShotOutcome(shotId)
    }

    function completeShotOutcome(requestId, success, result) {
        if (requestId !== _outcomeRequestId || Number(result.shotId) !== editShotId) return
        _outcomeRequestId = ""
        if (success) shotOutcome = result
    }

    function loadShotForEditing() {
        if (editShotId <= 0) return
        _shotLoadRequestId = HistoryService.requestShot(editShotId)
    }

    function _completeShotLoad(requestId, success, result, reason) {
        if (_shotLoadRequestId === "" || requestId !== _shotLoadRequestId) return
        _shotLoadRequestId = ""
        const targetId = _pendingStepShotId > 0 ? _pendingStepShotId : editShotId
        const shot = result.shot
        if (success && Number(result.shotId) === targetId && shot && Number(shot.id) === targetId) {
            if (_pendingStepShotId > 0) _acceptSteppedShot(targetId)
            _pendingStepShotId = 0
            _applyLoadedShot(targetId, shot)
            return
        }
        _pendingStepShotId = 0
        if (_stepping) {
            _stepping = false
            enterAnimation.start()
        }
        const message = TranslationManager.translate("postshotreview.loadFailed", "Could not load shot details")
        reviewActionError.show(message)
        WebDebugLogger.warn("Shot", "PostShotReviewPage", ["Could not load shot", targetId, reason].join(" "))
        if (AccessibilityManager.enabled) AccessibilityManager.announce(message)
    }

    function _applyLoadedShot(shotId, shot) {
        if (shotId !== postShotReviewPage.editShotId) return
        // Do not replace an in-progress edit when the same shot is reloaded.
        if (postShotReviewPage.editShotData && postShotReviewPage.editShotData.id === shotId)
            return
        postShotReviewPage._draftDetails = null
        postShotReviewPage.editShotData = shot
        postShotReviewPage._visualizerId = postShotReviewPage.editShotData.visualizerId || ""
        HistoryService.requestDecentUploadState(shotId)
        refreshShotOutcome(shotId)
        if (postShotReviewPage._stepping) {
            postShotReviewPage._stepping = false
            Qt.callLater(function() {
                flickable.returnToBounds()
                enterAnimation.start()
            })
        }
        // Reset upload status text when loading a new shot so stale
        // error/skip messages from a previous shot don't carry over.
        postShotReviewPage.uploadError = ""
        postShotReviewPage.uploadSkipReason = ""
        if (postShotReviewPage.editShotData.id) {
            // Populate editing fields
            postShotReviewPage.editBeanBrand = postShotReviewPage.editShotData.beanBrand || ""
            postShotReviewPage.editBeanType = postShotReviewPage.editShotData.beanType || ""
            postShotReviewPage.editRoastDate = DateUtils.normalizeDateString(postShotReviewPage.editShotData.roastDate || "")
            postShotReviewPage.editRoastLevel = postShotReviewPage.editShotData.roastLevel || ""
            postShotReviewPage.editGrinderBrand = postShotReviewPage.editShotData.grinderBrand || ""
            postShotReviewPage.editGrinderModel = postShotReviewPage.editShotData.grinderModel || ""
            postShotReviewPage.editGrinderBurrs = postShotReviewPage.editShotData.grinderBurrs || ""
            postShotReviewPage.editEquipmentId = postShotReviewPage.editShotData.equipmentId || -1
            postShotReviewPage.editEquipmentName = postShotReviewPage.editShotData.equipmentName || ""
            // Basket + puck prep are display-only here (owned by the package,
            // re-pointed via the picker) but shown in the equipment card.
            postShotReviewPage.editBasketBrand = postShotReviewPage.editShotData.basketBrand || ""
            postShotReviewPage.editBasketModel = postShotReviewPage.editShotData.basketModel || ""
            postShotReviewPage.editPuckPrep = postShotReviewPage.editShotData.puckPrep || ""
            postShotReviewPage.editGrinderSetting = postShotReviewPage.editShotData.grinderSetting || ""
            postShotReviewPage.editRpm = postShotReviewPage.editShotData.rpm || 0
            postShotReviewPage.editBarista = postShotReviewPage.editShotData.barista || ""
            // Fall back to last-used DYE dose when the shot has no stored dose,
            // so EY can be computed immediately when TDS arrives.
            postShotReviewPage.editDoseWeight = (postShotReviewPage.editShotData.doseWeightG > 0) ? postShotReviewPage.editShotData.doseWeightG : Number(RecipeContext.preferences.dyeBeanWeight || 0)
            postShotReviewPage.editDrinkWeight = postShotReviewPage.editShotData.finalWeightG ?? 0
            // Preserve any live R2 reading that arrived before the async DB load;
            // only take the DB value when no measurement has been received yet.
            if (postShotReviewPage.editDrinkTds === 0) {
                postShotReviewPage.editDrinkTds = postShotReviewPage.editShotData.drinkTdsPct ?? 0
                postShotReviewPage.editDrinkTdsTempC = postShotReviewPage.editShotData.drinkTdsTempC ?? 0
                postShotReviewPage.editDrinkEy = postShotReviewPage.editShotData.drinkEyPct ?? 0
            }
            postShotReviewPage.editEnjoyment = postShotReviewPage.editShotData.enjoyment0to100 ?? 0
            postShotReviewPage.editTasteBalance = postShotReviewPage.editShotData.tasteBalance || ""
            postShotReviewPage.editTasteBody = postShotReviewPage.editShotData.tasteBody || ""
            postShotReviewPage.editNotes = postShotReviewPage.editShotData.espressoNotes || ""
            postShotReviewPage.editBeverageType = postShotReviewPage.editShotData.beverageType || "espresso"
            postShotReviewPage.editBeanBaseJson = postShotReviewPage.editShotData.beanBaseJson || ""
            // A canonical pick persists identity immediately; if the page
            // closed (or the network blipped) before the attribute payload
            // arrived, the shot is stuck with a bare {id, roaster, name}
            // blob — fields don't lock, the advisor sees nothing. Complete
            // it: re-issue the best-effort fetch; the onCanonicalDetails
            // merge below finishes the job.
            if (postShotReviewPage.beanBaseLinked && postShotReviewPage.activeBeanBase.source === "visualizer"
                && postShotReviewPage.activeBeanBase.origin === undefined
                && postShotReviewPage.activeBeanBase.degree === undefined)
                BeanUiService.fetchCanonicalDetails(postShotReviewPage.activeBeanBase)
            // Recompute EY now that dose/weight are loaded (covers the case where TDS
            // arrived via R2 before the shot data was ready, or where the DB already
            // has a non-zero TDS from a previous session).
            postShotReviewPage.calculateEy()
            // Establish the autosave baseline now that every edit field
            // mirrors the loaded record. _editLoaded gates autosave so a
            // pre-load flush can't write empty metadata over the shot
            // (hasUnsavedChanges is transiently true before this point —
            // empty baseline vs. dose defaulted from Settings).
            postShotReviewPage._committedState = postShotReviewPage.captureEditState()
            postShotReviewPage._reviewOpeningValues = postShotReviewPage.captureCarryForwardState()
            postShotReviewPage._editLoaded = true
            // A control the user touched on the previous shot still shows that
            // shot's value until its binding is restored.
            postShotReviewPage.rebindInputs()
            // Show what Visualizer holds now, not as of the last sync pass.
            if (postShotReviewPage._visualizerId !== "")
                ShotReviewActions.refreshVisualizerShot(shotId)
            // Quality badges already arrived recomputed in `shot` via
            // loadShotRecordStatic, which also persists drift to the DB
            // and emits shotBadgesUpdated when it does. onShotBadgesUpdated
            // below catches the persist event.
        }
    }
    function conversationOverlayHasUnsavedChanges(): bool {
        const overlay = conversationOverlayLoader.item as ConversationOverlay
        return overlay !== null && overlay.browserHasUnsavedChanges
    }

    readonly property bool browserHasUnsavedChanges:
        (_editLoaded && hasUnsavedChanges)
        || Object.keys(_pendingMetadataWrites).length > 0
        || conversationOverlayHasUnsavedChanges()

    // Handle async shot data
    Connections {
        target: HistoryService
        function onDecentUploadStateReady(shotId, state) {
            if (shotId !== postShotReviewPage.editShotId) return
            postShotReviewPage._decentUploaded = !!state.uploaded
            postShotReviewPage._decentState = state
            // Decent kept an earlier copy (NotReplaced): the edit still has to reach it.
            if (state.replacePending) postShotReviewPage.pendingDecentUpdate = true
        }
        function onDecentUploadStateUpdated(shotId, success) {
            if (shotId === postShotReviewPage.editShotId) HistoryService.requestDecentUploadState(shotId)
        }
        function onShotWaterResultUpdated(shotId, result) {
            if (shotId !== postShotReviewPage.editShotId) return
            if (!postShotReviewPage._editLoaded) {
                postShotReviewPage.loadShotForEditing()
                return
            }
            const updated = postShotReviewPage.clonePersistedShot(postShotReviewPage.editShotData)
            updated.hotWaterResult = result
            postShotReviewPage.editShotData = updated
            postShotReviewPage.refreshShotOutcome(shotId)
        }
        function onShotBadgesUpdated(shotId, channeling, grindIssue, skipFirstFrame, pourTruncated) {
            if (shotId !== postShotReviewPage.editShotId) return
            var updated = postShotReviewPage.clonePersistedShot(postShotReviewPage.editShotData)
            updated.channelingDetected = channeling
            updated.grindIssueDetected = grindIssue
            updated.skipFirstFrameDetected = skipFirstFrame
            updated.pourTruncatedDetected = pourTruncated
            postShotReviewPage.editShotData = updated
        }
        function onShotDeleted(shotId) {
            if (shotId !== postShotReviewPage.editShotId) return
            // Nothing left to save to. Leave now if this page is on top; a page over
            // it (the comparison, the recipe wizard) must not be the one popped.
            postShotReviewPage._editLoaded = false
            postShotReviewPage._shotGone = true
            if (postShotReviewPage.StackView.status === StackView.Active)
                AppShell.backRequested()
        }
        function onOperationCompleted(requestId, operation, success, result, reason) {
            if (operation === "outcome") {
                postShotReviewPage.completeShotOutcome(requestId, success, result)
                return
            }
            if (postShotReviewPage._carryLeaveIntent !== -1)
                Qt.callLater(function() { postShotReviewPage._continueReviewLeave() })
            if (operation === "metadata") {
                postShotReviewPage.finishMetadata(requestId, success, result, reason)
                return
            }
            if (operation === "shot") {
                if (requestId === postShotReviewPage._beanRestoreRequestId) {
                    postShotReviewPage._beanRestoreRequestId = ""
                    if (success && result.shot && Number(result.shot.id) === postShotReviewPage.editShotId)
                        postShotReviewPage._restoreRefusedBean(result.shot)
                    return
                }
                if (requestId === postShotReviewPage._bagRefreshRequestId) {
                    postShotReviewPage._bagRefreshRequestId = ""
                    const shot = result.shot
                    if (success && shot && Number(shot.id) === postShotReviewPage.editShotId) {
                        const nb = postShotReviewPage.clonePersistedShot(postShotReviewPage.editShotData)
                        nb.bagId = shot.bagId
                        postShotReviewPage.editShotData = nb
                    }
                    return
                }
                postShotReviewPage._completeShotLoad(requestId, success, result, reason)
                return
            }
            if (requestId === postShotReviewPage._deleteRequestId && operation === "deleteShot") {
                postShotReviewPage._deleteRequestId = ""
                if (!success) {
                    WebDebugLogger.warn("Shot", "PostShotReviewPage", ["Could not delete shot", postShotReviewPage.editShotId, reason].join(" "))
                    if (AccessibilityManager.enabled)
                        AccessibilityManager.announce(TranslationManager.translate("shotdetail.deleteFailed", "Could not delete this shot"))
                }
                return
            }
            if (requestId === postShotReviewPage._baristaRequestId && operation === "baristas") {
                postShotReviewPage._baristaRequestId = ""
                if (success) postShotReviewPage._baristaHistory = (result.baristas || []).slice()
                else WebDebugLogger.warn("Shot", "PostShotReviewPage", ["Could not load barista history:", reason].join(" "))
            }
        }
        function onShotPulledFromVisualizer(shotId, previous, written) {
            if (shotId !== postShotReviewPage.editShotId || !postShotReviewPage._editLoaded) return
            postShotReviewPage.mergePulledChanges(previous, written)
            postShotReviewPage.refreshShotOutcome(shotId)
        }
        function onHistoryDataChanged() {
            if (postShotReviewPage._baristaHistoryLoaded)
                postShotReviewPage._refreshBaristaHistory()
        }
        function onVisualizerInfoUpdated(shotId, success) {
            if (shotId !== postShotReviewPage.editShotId) return
            // No reload: a full loadShotForEditing() here would re-run
            // _applyLoadedShot, clobber an in-progress edit, and orphan the undo
            // stack (same race the metadata path avoids). The visualizer id is
            // refreshed in place by onUploadSucceededForShot below.
            if (!success)
                WebDebugLogger.warn("Shot", "PostShotReviewPage", ["Failed to save visualizer info for shot", shotId].map(String).join(" "))
        }
    }

    // Editing fields (separate from Settings.dye* to avoid polluting current session)
    property string editBeanBrand: ""
    property string editBeanType: ""
    property string editRoastDate: ""
    property string editRoastLevel: ""
    // Grinder brand/model/burrs are READ-ONLY display, resolved from the shot's
    // equipment package; editEquipmentId is the re-point target the picker sets.
    property string editGrinderBrand: ""
    property string editGrinderModel: ""
    property string editGrinderBurrs: ""
    property string editEquipmentName: ""  // package display name (read-only label)
    property int editEquipmentId: -1
    property int _pendingEquipmentId: -1   // package id awaiting requestPackage resolution
    // Basket + puck prep: read-only display, resolved from the package like the
    // grinder identity; shown in the equipment card, never edited as free text.
    property string editBasketBrand: ""
    property string editBasketModel: ""
    property string editPuckPrep: ""       // canonical puck-prep flag string
    property string editGrinderSetting: ""
    property int editRpm: 0                // grinder rpm dial-in (shown when rpmCapable)
    function grinderCanReportRpm() {
        const storage = EquipmentService
        if (editEquipmentId > 0 && storage) {
            const rows = storage.packages || []
            for (let i = 0; i < rows.length; ++i) {
                const row = rows[i]
                if (Number(row.id) === editEquipmentId)
                    return row.rpmCapable === true
            }
        }
        return editShotData.rpmCapable === true
    }
    readonly property bool editRpmCapable: grinderCanReportRpm()
    property string editBarista: ""
    property double editDoseWeight: 0
    property double editDrinkWeight: 0
    property double editDrinkTds: 0
    // The refractometer's sample temperature for editDrinkTds; 0 when typed by hand.
    property double editDrinkTdsTempC: 0
    property double editDrinkEy: 0
    property int editEnjoyment: 0  // 0 = unrated
    // Structured taste axes (add-ai-taste-intake): "" = unset.
    property string editTasteBalance: ""
    property string editTasteBody: ""

    property string editNotes: ""
    property string editBeverageType: "espresso"
    // Bean Base snapshot stored with this shot. Searchable/correctable right
    // here (same flow as BeanInfoPage): picking a result rewrites THIS
    // shot's snapshot and the bean fields, autosaved like any other edit —
    // and undoable, since the blob rides the undo state.
    property string editBeanBaseJson: ""

    readonly property var activeBeanBase: {
        if (!editBeanBaseJson || editBeanBaseJson.length === 0) return ({})
        try { return JSON.parse(editBeanBaseJson) } catch (e) { return ({}) }
    }
    readonly property bool beanBaseLinked: activeBeanBase.id !== undefined && activeBeanBase.id !== ""

    // Real espresso TDS is 5–22%; below 3.0% is a calibration or empty cuvette.
    readonly property real kMinimumPlausibleTds: 3.0

    // Above the R2's physical measurement range it's a device error sentinel,
    // not a reading (the R2 emitted raw 0xFFE5 → 655.09% during a failed
    // measurement and it was autosaved onto a shot). Symmetric with
    // kMinimumPlausibleTds so the physical R2 Start button and the "Read TDS"
    // button — both of which arrive via onTdsChanged — are gated identically.
    readonly property real kMaximumPlausibleTds: 35.0

    // Gate by visibility so device-initiated readings between shots don't
    // land on whichever shot happens to be loaded.
    //
    // Measurement readings are forwarded through the host-owned ReviewActions
    // service; the browser never talks to the machine's local BLE stack.
    Connections {
        target: ShotReviewActions.refractometerConnected ? ShotReviewActions : null
        enabled: postShotReviewPage.visible
            && ShotReviewActions.refractometerOwnerReviewId === postShotReviewPage._reviewSessionId
        function onRefractometerReading(reviewId, tds) {
            if (reviewId !== postShotReviewPage._reviewSessionId) return
            if (!postShotReviewPage.isEditMode) return
            if (tds < postShotReviewPage.kMinimumPlausibleTds) {
                WebDebugLogger.debug("Refractometer", "PostShotReviewPage", ["TDS", tds.toFixed(2),
                    "dropped: below threshold", postShotReviewPage.kMinimumPlausibleTds,
                    "shotId=", postShotReviewPage.editShotId,
                    "wasMeasuring=", ShotReviewActions.refractometerMeasuring].map(String).join(" "))
                return
            }
            if (tds > postShotReviewPage.kMaximumPlausibleTds) {
                WebDebugLogger.debug("Refractometer", "PostShotReviewPage", ["TDS", tds.toFixed(2),
                    "dropped: above threshold", postShotReviewPage.kMaximumPlausibleTds,
                    "shotId=", postShotReviewPage.editShotId,
                    "wasMeasuring=", ShotReviewActions.refractometerMeasuring].map(String).join(" "))
                return
            }
            postShotReviewPage.editDrinkTds = tds
            // The service refreshes the temperature property just before it emits the reading.
            postShotReviewPage.editDrinkTdsTempC = ShotReviewActions.refractometerTemperature
            postShotReviewPage.calculateEy()
            // An R2 measurement is a committed value just like a user-entered one, and
            // without persisting it the value relied on a later manual Save and was
            // frequently lost on navigate-away. But it is committed when the RUN ends,
            // not when a value arrives: a settling or averaged run delivers a reading
            // every few seconds, and committing each one wrote the shot record five
            // times in a measured 16-second loop, every write but the last superseded.
            // Deferred unconditionally. An earlier version committed immediately when
            // `measuring` was false — but `measuring` is a REQUEST-side flag, set only
            // by requestMeasurement()/requestAveragedMeasurement(), so it is false
            // throughout a device-initiated run. Auto Test and the physical button are
            // exactly that, and an Auto Test loop is where the five-writes-in-16s
            // measurement came from, so the guard exempted the case it was written for.
            //
            // Nothing is lost by always deferring: finishMeasurement() emits
            // measurementComplete and measuringChanged on every terminal path
            // regardless of who started the run.
            postShotReviewPage.r2CommitPending = true
        }
    }

    // Auto-calculate EY from TDS, dose weight, and beverage weight
    // Formula: EY(%) = (beverageWeight × TDS%) / doseWeight
    function calculateEy() {
        if (editDoseWeight > 0 && editDrinkWeight > 0 && editDrinkTds > 0) {
            let ey = (editDrinkWeight * editDrinkTds) / editDoseWeight
            ey = Math.round(ey * 10) / 10  // Round to 1 decimal
            editDrinkEy = ey
        }
    }

    // Track if any edits were made
    property bool hasUnsavedChanges: isEditMode && (
        editBeanBrand !== (editShotData.beanBrand || "") ||
        editBeanType !== (editShotData.beanType || "") ||
        editRoastDate !== DateUtils.normalizeDateString(editShotData.roastDate || "") ||
        editRoastLevel !== (editShotData.roastLevel || "") ||
        editGrinderBrand !== (editShotData.grinderBrand || "") ||
        editGrinderModel !== (editShotData.grinderModel || "") ||
        editGrinderBurrs !== (editShotData.grinderBurrs || "") ||
        editGrinderSetting !== (editShotData.grinderSetting || "") ||
        editRpm !== (editShotData.rpm || 0) ||
        editEquipmentId !== (editShotData.equipmentId || -1) ||
        editBarista !== (editShotData.barista || "") ||
        editDoseWeight !== ((editShotData.doseWeightG > 0) ? editShotData.doseWeightG : Number(RecipeContext.preferences.dyeBeanWeight || 0)) ||
        editDrinkWeight !== (editShotData.finalWeightG ?? 0) ||
        editDrinkTds !== (editShotData.drinkTdsPct ?? 0) ||
        editDrinkTdsTempC !== (editShotData.drinkTdsTempC ?? 0) ||
        editDrinkEy !== (editShotData.drinkEyPct ?? 0) ||
        editEnjoyment !== (editShotData.enjoyment0to100 ?? 0) ||
        editTasteBalance !== (editShotData.tasteBalance || "") ||
        editTasteBody !== (editShotData.tasteBody || "") ||
        editNotes !== (editShotData.espressoNotes || "") ||
        editBeverageType !== (editShotData.beverageType || "espresso") ||
        editBeanBaseJson !== (editShotData.beanBaseJson || "") ||
        _saveFailed
    )

    // A failed metadata write must not be silently dropped: saveEditedShot()
    // advances the baseline optimistically, so on failure this flag forces
    // hasUnsavedChanges back on — the next commit point or lifecycle flush
    // retries the write. Cleared on the next successful save.
    property bool _saveFailed: false

    // ---- Autosave + undo ---------------------------------------------------
    // There is no manual Save button: every committed edit is persisted right
    // away and the prior committed state is pushed onto an undo stack, so the
    // last change (repeatable) can be reverted. The baseline (editShotData) is
    // advanced optimistically inside saveEditedShot() so hasUnsavedChanges
    // clears without a DB round-trip — reloading on save would clobber an edit
    // the user has already started in another field.
    readonly property int kMaxUndoDepth: 50
    property var _undoStack: []
    // INVARIANT: _undoDepth must be reassigned to _undoStack.length after every
    // push/pop/splice — in-place array mutation does not emit a QML change
    // signal, so this integer mirror is the only thing undoButton.visible can
    // bind to. Never mutate _undoStack without updating _undoDepth.
    property int _undoDepth: 0
    property var _committedState: ({})  // last persisted edit-field values
    // A pull can move the stored shot while the user is correcting its old bean.
    property var _draftDetails: null
    readonly property var _shownBeanDetails: _draftDetails || editShotData
    // Independent of the autosave/undo baseline, which advances after every save.
    property var _reviewOpeningValues: ({})
    property bool _editLoaded: false    // true once _applyLoadedShot has populated fields
    // Undo coalescing: a continuous interaction with one control (slider drag,
    // a burst of +/- stepper clicks, typing into one field) is ONE undoable
    // change. A new undo frame opens only when the edit key differs from the
    // previous one; coalescing ends (via finalizeEdit) when the control loses
    // focus or a discrete/terminal commit fires, so dragging the rating slider
    // 75→85 is a single Undo back to 75, while editing dose, leaving it, and
    // editing it again are two separate Undo frames.
    property string _lastEditKey: ""

    function captureEditState() {
        return {
            beanBrand: editBeanBrand, beanType: editBeanType,
            roastDate: editRoastDate, roastLevel: editRoastLevel,
            grinderBrand: editGrinderBrand, grinderModel: editGrinderModel,
            grinderBurrs: editGrinderBurrs, grinderSetting: editGrinderSetting,
            equipmentId: editEquipmentId, equipmentName: editEquipmentName, rpm: editRpm,
            basketBrand: editBasketBrand, basketModel: editBasketModel, puckPrep: editPuckPrep,
            barista: editBarista, doseWeight: editDoseWeight,
            drinkWeight: editDrinkWeight, drinkTds: editDrinkTds,
            drinkTdsTempC: editDrinkTdsTempC,
            drinkEy: editDrinkEy, enjoyment: editEnjoyment,
            tasteBalance: editTasteBalance, tasteBody: editTasteBody,
            notes: editNotes, beverageType: editBeverageType,
            beanBaseJson: editBeanBaseJson
        }
    }

    function captureCarryForwardState() {
        const values = captureEditState()
        values.bagId = editShotData.bagId > 0 ? editShotData.bagId : -1
        values.beanBaseId = beanBaseLinked ? String(activeBeanBase.id) : ""
        return values
    }

    function applyEditState(s) {
        editBeanBrand = s.beanBrand; editBeanType = s.beanType
        editRoastDate = s.roastDate; editRoastLevel = s.roastLevel
        editGrinderBrand = s.grinderBrand; editGrinderModel = s.grinderModel
        editGrinderBurrs = s.grinderBurrs; editGrinderSetting = s.grinderSetting
        editEquipmentId = s.equipmentId !== undefined ? s.equipmentId : -1
        editEquipmentName = s.equipmentName !== undefined ? s.equipmentName : ""
        editBasketBrand = s.basketBrand !== undefined ? s.basketBrand : ""
        editBasketModel = s.basketModel !== undefined ? s.basketModel : ""
        editPuckPrep = s.puckPrep !== undefined ? s.puckPrep : ""
        editRpm = s.rpm !== undefined ? s.rpm : 0
        editBarista = s.barista; editDoseWeight = s.doseWeight
        editDrinkWeight = s.drinkWeight; editDrinkTds = s.drinkTds
        editDrinkTdsTempC = s.drinkTdsTempC !== undefined ? s.drinkTdsTempC : 0
        editDrinkEy = s.drinkEy; editEnjoyment = s.enjoyment
        editTasteBalance = s.tasteBalance !== undefined ? s.tasteBalance : ""
        editTasteBody = s.tasteBody !== undefined ? s.tasteBody : ""
        editNotes = s.notes; editBeverageType = s.beverageType
        editBeanBaseJson = s.beanBaseJson !== undefined ? s.beanBaseJson : ""
        rebindInputs()
    }

    // RatingInput (internal `root.value = …`), the dose/out ValueInputs (handlers do
    // `xInput.value = …`) and the TastePicker chips imperatively assign their own
    // value during interaction, which severs the `value: editX` binding. Re-establish
    // it (not a bare assignment, which would sever it permanently) after Undo and
    // after a step to another shot, so the controls show editX again and keep
    // tracking it. The TDS/EY handlers do not self-assign, so their bindings stay
    // live and must NOT be touched here: re-asserting them would sever the binding
    // and break later R2 / calculateEy() updates.
    function rebindInputs() {
        ratingInput.value = Qt.binding(function() { return editEnjoyment })
        doseInput.value = Qt.binding(function() { return editDoseWeight })
        outInput.value = Qt.binding(function() { return editDrinkWeight })
        tastePicker.tasteBalance = Qt.binding(function() { return editTasteBalance })
        tastePicker.tasteBody = Qt.binding(function() { return editTasteBody })
    }

    // Persist current edits if dirty.
    //
    // `key`      — identifies the control being edited. A new undo frame opens
    //              when it differs from `_lastEditKey` (coalescing). Absent/""
    //              means a lifecycle flush (handleBack / deactivate / upload).
    // `finalize` — true for terminal/discrete/async commits (blur, suggestion
    //              pick, combo/date change, R2 reading) and focus-loss; ends
    //              coalescing so the next edit (even same control) is a new
    //              frame.
    //
    // DB-write coalescing: a same-control continuous tick (slider drag, held
    // stepper) neither opens a frame nor writes to the DB — it defers. The
    // value is persisted when the gesture boundary is reached (frame open on
    // first tick, finalize on focus-loss, or a lifecycle flush). This keeps
    // one drag to ~2 DB writes instead of one per emission.
    function autosave(key, finalize) {
        Keyboard.commit()
        var lifecycle = (key === undefined || key === "")
        if (!_editLoaded || !hasUnsavedChanges) {
            if (finalize || lifecycle) _lastEditKey = ""
            return
        }
        // Open a frame on a control change, or on a lifecycle flush that is
        // NOT mid-gesture (a gesture already opened its frame on first tick).
        var newFrame = (!lifecycle && key !== _lastEditKey)
                       || (lifecycle && _lastEditKey === "")
        if (newFrame) {
            // The edit controls omit storage dates. Keep those with the bean
            // being left, so Undo cannot pick them up from a later assignment.
            _undoStack.push(Object.assign({}, _committedState, {details: beanDetails(editShotData)}))
            // Cap depth but never drop index 0 — that is the loaded-record
            // baseline that makes Undo "repeatable down to the loaded record".
            if (_undoStack.length > kMaxUndoDepth) _undoStack.splice(1, 1)
            _undoDepth = _undoStack.length
            if (!lifecycle) _lastEditKey = key
        }
        // Persist only on a boundary: a freshly opened frame, an explicit
        // finalize, or a lifecycle flush. Coalesced continuous ticks defer.
        if (newFrame || finalize || lifecycle) {
            saveEditedShot()
            _committedState = captureEditState()
        }
        if (finalize || lifecycle) _lastEditKey = ""
    }

    // End an in-progress coalesced gesture: persist the deferred final value
    // and reset coalescing. Wired to focus-loss of the slider/steppers.
    function finalizeEdit() {
        autosave(_lastEditKey, true)
    }

    // Revert the most recent committed change. Repeatable down to the loaded
    // record; the reverted state is itself persisted.
    function undoLastChange() {
        if (_undoStack.length === 0) return
        Keyboard.commit()
        const frame = _undoStack.pop()
        _draftDetails = frame.details
        applyEditState(frame)
        _undoDepth = _undoStack.length
        // Force the next edit (even to the same control) to open a fresh
        // undo frame relative to this restored state.
        _lastEditKey = ""
        saveEditedShot()
        _committedState = captureEditState()
    }

    // A plain-JS copy of editShotData that carries every field the page still
    // reads after a save.
    //
    // QML cannot make one itself: `Object.assign({}, shot)` and spread copy own
    // properties, and a Q_GADGET's Q_PROPERTYs are accessors on the PROTOTYPE,
    // so enumeration silently drops durationSec, the sample arrays, dateTime,
    // profileName, debugLog, phases, badges and every other read-only field.
    // That broke the AI Advice / Discuss / Re-Upload button visibility
    // (predicate `editShotData.durationSec > 0`), the graph, the badges row,
    // the phase summary and the bottom-bar labels the moment the user made any
    // edit. (The `_visualizerId` cache in this file was added
    // in PR Kulitorum/Decenza#1241 as targeted band-aids for the same root cause.)
    //
    // This used to be a hand-written whitelist naming ~60 fields — a second
    // declaration of ShotProjection::toVariantMap's body, in another language,
    // with nothing to keep the two in step. It fell behind twice: `recipeId`
    // (the first autosave emptied it, the recipe card vanished and the "no
    // recipe" prompts took its place) and then the entire equipment package,
    // which left every conversation opened from this page keyed to the
    // unpackaged pool while the same shot opened from Shot History keyed to its
    // real basket. Ask C++ for the field list instead.
    //
    // `src` is the gadget wrapper on the first call and the plain clone from
    // the previous call after that — plain objects hold their fields as own
    // properties, so there a shallow copy is the whole job.
    function clonePersistedShot(src) {
        return src.toVariantMap ? src.toVariantMap() : Object.assign({}, src)
    }

    // The fields this page saves: the metadata key, the captureEditState()
    // key, and the shot-record property it mirrors. `pulled` marks the ones a
    // Visualizer pull can change underneath an open page; `bean` the ones that
    // re-point the shot's bag.
    readonly property var _fieldSpecs: [
        { meta: "beanBrand",      state: "beanBrand",      shot: "beanBrand",       def: "",  bean: true },
        { meta: "beanType",       state: "beanType",       shot: "beanType",        def: "",  bean: true },
        { meta: "roastDate",      state: "roastDate",      shot: "roastDate",       def: "",  date: true, bean: true },
        { meta: "roastLevel",     state: "roastLevel",     shot: "roastLevel",      def: "",  bean: true },
        { meta: "grinderSetting", state: "grinderSetting", shot: "grinderSetting",  def: "",  pulled: true },
        { meta: "rpm",            state: "rpm",            shot: "rpm",             def: 0,   pulled: true },
        { meta: "equipmentId",    state: "equipmentId",    shot: "equipmentId",     def: -1,  orDef: true },
        { meta: "barista",        state: "barista",        shot: "barista",         def: "",  pulled: true },
        { meta: "doseWeight",     state: "doseWeight",     shot: "doseWeightG",     def: 0,   pulled: true },
        { meta: "finalWeight",    state: "drinkWeight",    shot: "finalWeightG",    def: 0,   pulled: true },
        { meta: "drinkTds",       state: "drinkTds",       shot: "drinkTdsPct",     def: 0,   pulled: true },
        { meta: "drinkTdsTempC",  state: "drinkTdsTempC",  shot: "drinkTdsTempC",   def: 0,   pulled: true },
        { meta: "drinkEy",        state: "drinkEy",        shot: "drinkEyPct",      def: 0,   pulled: true },
        { meta: "espressoNotes",  state: "notes",          shot: "espressoNotes",   def: "",  pulled: true },
        { meta: "beverageType",   state: "beverageType",   shot: "beverageType",    def: "espresso" },
        { meta: "beanBaseJson",   state: "beanBaseJson",   shot: "beanBaseJson",    def: "",  bean: true },
        { meta: "enjoyment",      state: "enjoyment",      shot: "enjoyment0to100", def: 0,   pulled: true },
        { meta: "tasteBalance",   state: "tasteBalance",   shot: "tasteBalance",    def: "",  pulled: true },
        { meta: "tasteBody",      state: "tasteBody",      shot: "tasteBody",       def: "",  pulled: true }
    ]

    // A stored value in the form a spec's edit field holds.
    function _asField(spec, v) {
        v = (typeof spec.def === "string" || spec.orDef) ? (v || spec.def) : (v ?? spec.def)
        return spec.date ? DateUtils.normalizeDateString(v) : v
    }
    function _stored(spec, shot) { return _asField(spec, shot[spec.shot]) }

    function beanDetails(shot) {
        return { frozenDate: shot.frozenDate || "", defrostDate: shot.defrostDate || "",
                 openedDate: shot.openedDate || "", storageHint: shot.storageHint || "" }
    }

    // A Visualizer pull rewrote stored fields (`previous` -> `written`, keyed by
    // metadata key). Each field still showing its old value takes the new one;
    // a field edited here keeps the edit, which the next save sends. Undo frames
    // holding the old value move too, so Undo cannot write it back.
    function mergePulledChanges(previous, written) {
        var state = captureEditState()
        var nb = clonePersistedShot(editShotData)
        var shownChanged = false
        // A reassignment replaces one complete bean snapshot. Never combine a
        // locally edited name with the other bag's dates or canonical link.
        const moved = written.bagId !== undefined
        const matchesBean = function(frame) {
            return _fieldSpecs.every(function(field) {
                if (!field.bean) return true
                const oldValue = _asField(field, previous[field.meta])
                if (field.meta === "beanBaseJson")
                    return BeanUiService.beanValuesOnly(frame[field.state] || "") === BeanUiService.beanValuesOnly(oldValue)
                return frame[field.state] === oldValue
            })
        }
        const takeBean = moved && matchesBean(state)
        const advanceOpening = takeBean && matchesBean(_reviewOpeningValues)
        const frames = _undoStack.concat([_committedState])
        const beanFrames = moved ? frames.filter(matchesBean) : []
        if (moved) {
            _bagRefreshRequestId = ""
            _draftDetails = takeBean ? null : (_draftDetails || beanDetails(editShotData))
            nb.bagId = written.bagId
            nb.beanBaseId = written.beanBaseId || ""
            nb.beanNotes = written.beanNotes || ""
            const details = beanDetails(written)
            Object.assign(nb, details)
            for (const frame of beanFrames) frame.details = details
            if (advanceOpening) {
                _reviewOpeningValues.bagId = written.bagId
                _reviewOpeningValues.beanBaseId = written.beanBaseId || ""
            }
        }
        for (let i = 0; i < _fieldSpecs.length; ++i) {
            let spec = _fieldSpecs[i]
            if (!(spec.pulled || (moved && spec.bean)) || written[spec.meta] === undefined) continue
            let before = _asField(spec, previous[spec.meta])
            let after = _asField(spec, written[spec.meta])
            let baseline = _stored(spec, editShotData)
            // The dose field shows the DYE dose when the shot has none.
            let shown = (spec.meta === "doseWeight" && !(baseline > 0))
                ? Number(RecipeContext.preferences.dyeBeanWeight || 0) : baseline
            nb[spec.shot] = written[spec.meta]
            if (spec.bean ? takeBean : state[spec.state] === shown) {
                // A pull is not a correction made in this review. Advance the
                // opening value only while the user has left that field alone.
                if (spec.bean ? advanceOpening : _reviewOpeningValues[spec.state] === shown)
                    _reviewOpeningValues[spec.state] = after
                state[spec.state] = after
                shownChanged = true
            }
            const targets = spec.bean ? beanFrames : frames
            for (let f = 0; f < targets.length; ++f)
                if (spec.bean || targets[f][spec.state] === before) targets[f][spec.state] = after
        }
        editShotData = nb
        if (!shownChanged) return
        applyEditState(state)
        _committedState = captureEditState()
    }

    // A grind-calibration mark is judged against the SAVED shot. The baseline advances
    // when a save is sent, not when it lands, so the mark waits until every save this
    // page sent has reported back.
    property string _pendingAnchorSide: ""
    property int _pendingAnchorShotId: -1
    property int _pendingAnchorPackageId: -1
    property bool _pendingAnchorReplace: false
    // A recreate question was answered by the service for the saved shot. Editing any
    // input the pair is judged on (unsaved, so the section cannot see it) withdraws it.
    onEditEquipmentIdChanged: grindCalibrationSection.dropRecreate()
    onEditBeanBrandChanged: grindCalibrationSection.dropRecreate()
    onEditBeanTypeChanged: grindCalibrationSection.dropRecreate()
    onEditRoastDateChanged: grindCalibrationSection.dropRecreate()
    onEditRpmChanged: grindCalibrationSection.dropRecreate()
    function markGrindAnchor(side, replacePair) {
        if (hasUnsavedChanges)
            saveEditedShot()
        if (Object.keys(_pendingMetadataWrites).length > 0) {
            _pendingAnchorSide = side
            _pendingAnchorShotId = editShotId
            _pendingAnchorPackageId = editEquipmentId
            _pendingAnchorReplace = replacePair
            return
        }
        if (!_saveFailed)
            EquipmentService.requestSetGrindAnchor(editShotId, side, editEquipmentId, replacePair)
    }
    function _sendPendingGrindAnchor() {
        if (_pendingAnchorSide === "") return
        var side = _pendingAnchorSide
        var shotId = _pendingAnchorShotId
        var packageId = _pendingAnchorPackageId
        var replacePair = _pendingAnchorReplace
        _pendingAnchorSide = ""
        _pendingAnchorShotId = -1
        _pendingAnchorPackageId = -1
        _pendingAnchorReplace = false
        if (!_saveFailed && shotId === editShotId)
            EquipmentService.requestSetGrindAnchor(shotId, side, packageId, replacePair)
    }

    Connections {
        target: EquipmentService
        function onGrindAnchorMarked(shotId, side, error, replaced, sentPackageId) {
            if (shotId !== postShotReviewPage.editShotId) return
            // A pair refusal of a plain mark becomes the in-place question, unless the
            // shot's equipment changed while the mark was in flight.
            if (!replaced && sentPackageId === postShotReviewPage.editEquipmentId
                    && grindCalibrationSection.offerRecreate(side, error))
                return
            var msg = error === "" && replaced
                ? (side === "fine"
                   ? TranslationManager.translate("grindcalibration.markedFineNew",
                       "Fine anchor set. Now mark a shot on a coarser profile as the coarse anchor.")
                   : TranslationManager.translate("grindcalibration.markedCoarseNew",
                       "Coarse anchor set. Now mark a shot on a finer profile as the fine anchor."))
                : error === ""
                ? (side === "fine"
                   ? TranslationManager.translate("grindcalibration.markedFine", "Marked as the fine anchor")
                   : TranslationManager.translate("grindcalibration.markedCoarse", "Marked as the coarse anchor"))
                : TranslationManager.translate("grindcalibration.markRefused", "Not marked: %1")
                      .arg(grindCalibrationSection.reasonText(error))
            grindAnchorToast.error = error !== ""
            grindAnchorToast.show(msg)
            if (AccessibilityManager.enabled)
                AccessibilityManager.announce(msg)
        }
    }

    function finishMetadata(requestId, success, result, reason) {
        const pendingMetadata = postShotReviewPage._pendingMetadataWrites[requestId]
        const pendingMetadataShotId = pendingMetadata !== undefined
            ? pendingMetadata.shotId : undefined
        if (pendingMetadata !== undefined) {
            const pending = Object.assign({}, postShotReviewPage._pendingMetadataWrites)
            delete pending[requestId]
            postShotReviewPage._pendingMetadataWrites = pending
        }
        const metadataShotId = Number(result.shotId ?? pendingMetadataShotId ?? 0)
        if (metadataShotId === postShotReviewPage.editShotId) {
            if (!success) _uploadAfterSaveId = 0
            // This correlated acknowledgement is the commit boundary.
            // The local shot baseline is still advanced optimistically
            // so an in-progress edit is never overwritten by a reload.
            if (success) {
                // Only a successful full-state retry can clear an
                // earlier failure: another in-flight patch may have
                // succeeded without including the failed fields.
                const retryMetadata = pendingMetadata !== undefined
                    ? pendingMetadata.metadata : ({})
                if (pendingMetadata !== undefined && pendingMetadata.fullRetry)
                    postShotReviewPage._saveFailed = false
                if (postShotReviewPage._fieldSpecs.some(
                        function(spec) { return spec.bean && retryMetadata[spec.meta] !== undefined }))
                    postShotReviewPage._refreshShotBag()
                postShotReviewPage.refreshShotOutcome(metadataShotId)
                if (Object.keys(postShotReviewPage._pendingMetadataWrites).length === 0
                    && !postShotReviewPage._saveFailed)
                    postShotReviewPage._sendPendingGrindAnchor()
            } else if (result.refused && pendingMetadata !== undefined) {
                postShotReviewPage._beanRefused(pendingMetadata)
                if (Object.keys(postShotReviewPage._pendingMetadataWrites).length === 0
                    && !postShotReviewPage._saveFailed)
                    postShotReviewPage._sendPendingGrindAnchor()
            } else {
                postShotReviewPage._pendingAnchorSide = ""
                postShotReviewPage._pendingAnchorShotId = -1
                postShotReviewPage._pendingAnchorPackageId = -1
                postShotReviewPage._pendingAnchorReplace = false
                WebDebugLogger.warn("Shot", "PostShotReviewPage", ["Failed to save metadata for shot", metadataShotId, reason].map(String).join(" "))
                postShotReviewPage._saveFailed = true
                if (AccessibilityManager.enabled)
                    AccessibilityManager.announce(TranslationManager.translate(
                        "postshotreview.saveFailed", "Saving shot changes failed — will retry"))
            }
            if (success && pendingMetadata !== undefined) _flushUpload()
        }
    }

    // `fullRetry`: the write carries every field, so its success clears _saveFailed.
    function _sendShotMetadata(metadata, fullRetry): bool {
        // The host validates the lease and the metadata before registering a
        // pending save. A rejected request cannot leave an unmatched hold.
        const requestId = _heldShotId === editShotId
            ? ShotReviewActions.executeFileOperation("updateReviewShot", {
                reviewId: _reviewSessionId, shotId: editShotId, metadata: metadata
            })
            : HistoryService.requestUpdateShotMetadata(editShotId, metadata)
        if (requestId.length === 0) {
            _saveFailed = true
            return false
        }
        pendingVisualizerUpdate = true
        pendingDecentUpdate = true
        const pending = Object.assign({}, _pendingMetadataWrites)
        pending[requestId] = { shotId: editShotId, metadata: Object.assign({}, metadata), fullRetry: fullRetry }
        _pendingMetadataWrites = pending
        return true
    }

    // The host refused the bean a save carried (a frozen date before the roast,
    // ...): no retry can save it. The rest of that save goes again without it,
    // and each bean field still showing the refused value takes the stored one back.
    property var _refusedBean: ({})
    property string _beanRestoreRequestId: ""
    function _beanRefused(sent) {
        const message = TranslationManager.translate("changebeans.selection.shotUpdateRefusedDates",
            "These bean details can't be saved: the roast, frozen, defrost and opened dates must be in order and not in the future.")
        reviewActionError.show(message)
        if (AccessibilityManager.enabled) AccessibilityManager.announce(message)
        var rest = {}
        var bean = {}
        const details = beanDetails({})
        for (const key in sent.metadata) {
            const spec = _fieldSpecs.find(function(s) { return s.meta === key })
            if ((spec && spec.bean) || key === "beanBaseId" || key in details) bean[key] = sent.metadata[key]
            else rest[key] = sent.metadata[key]
        }
        _refusedBean = bean
        _beanRestoreRequestId = HistoryService.requestShot(editShotId)
        if (Object.keys(rest).length > 0) _sendShotMetadata(rest, sent.fullRetry)
    }
    function _restoreRefusedBean(shot) {
        var state = captureEditState()
        var nb = clonePersistedShot(editShotData)
        nb.bagId = shot.bagId
        _draftDetails = null
        Object.assign(nb, beanDetails(shot))
        for (let i = 0; i < _fieldSpecs.length; ++i) {
            const spec = _fieldSpecs[i]
            if (!spec.bean || _refusedBean[spec.meta] === undefined) continue
            nb[spec.shot] = shot[spec.shot]
            if (state[spec.state] === _asField(spec, _refusedBean[spec.meta]))
                state[spec.state] = _stored(spec, shot)
        }
        _refusedBean = ({})
        editShotData = nb
        applyEditState(state)
        _committedState = captureEditState()
    }

    function saveEditedShot() {
        Keyboard.commit()
        if (editShotId <= 0) return
        // Only the fields that differ from the stored record, so a value pulled
        // from Visualizer while this page was open is not written back over by
        // the page's older copy. A retry after a failed write cannot tell what
        // that write carried (the baseline already advanced), so it sends all.
        var state = captureEditState()
        var metadata = {}
        for (let i = 0; i < _fieldSpecs.length; ++i) {
            let spec = _fieldSpecs[i]
            if (_saveFailed || state[spec.state] !== _stored(spec, editShotData))
                metadata[spec.meta] = state[spec.state]
        }
        if (_draftDetails && !_fieldSpecs.some(spec => spec.bean && metadata[spec.meta] !== undefined))
            _draftDetails = null
        if (_draftDetails || _saveFailed) Object.assign(metadata, beanDetails(_shownBeanDetails))
        // A TDS sent alone reads as typed and clears the stored temperature, so a
        // re-read at the same temperature must carry it too.
        if (metadata.drinkTds !== undefined)
            metadata.drinkTdsTempC = state.drinkTdsTempC
        if (Object.keys(metadata).length === 0) return
        // Keep the indexed canonical id in lockstep with the blob — the
        // backend does NOT derive beanbase_id from beanbase_json on a
        // metadata update (updateShotMetadataStatic), so a link made here
        // (e.g. the lightweight LinkBeanBaseDialog path) would otherwise
        // leave beanbase_id stale and break the history search lane.
        if (metadata.beanBaseJson !== undefined)
            metadata["beanBaseId"] = beanBaseLinked ? String(activeBeanBase.id) : ""
        if (!_sendShotMetadata(metadata, _saveFailed)) return

        // Advance the in-memory baseline so hasUnsavedChanges clears at once.
        // We deliberately do NOT reload from the DB on save success — an async
        // reload would overwrite an edit the user has already started in
        // another field (autosave fires on every commit point).
        // clonePersistedShot (instead of Object.assign) preserves every
        // non-edited Q_GADGET field — see the helper's docstring for why.
        var nb = clonePersistedShot(editShotData)
        if (_draftDetails) Object.assign(nb, _draftDetails)
        _draftDetails = null
        nb.beanBrand = editBeanBrand
        nb.beanType = editBeanType
        nb.roastDate = editRoastDate
        nb.roastLevel = editRoastLevel
        nb.grinderBrand = editGrinderBrand
        nb.grinderModel = editGrinderModel
        nb.grinderBurrs = editGrinderBurrs
        nb.equipmentId = editEquipmentId
        nb.equipmentName = editEquipmentName
        // Basket + puck prep are display-only but kept in sync so editShotData
        // stays a faithful mirror after a re-point (resolved from equipmentId on
        // the next load; copied here for the in-memory clone's consistency).
        nb.basketBrand = editBasketBrand
        nb.basketModel = editBasketModel
        nb.puckPrep = editPuckPrep
        nb.grinderSetting = editGrinderSetting
        nb.rpm = editRpm
        nb.barista = editBarista
        nb.doseWeightG = editDoseWeight
        nb.finalWeightG = editDrinkWeight
        nb.drinkTdsPct = editDrinkTds
        nb.drinkTdsTempC = editDrinkTdsTempC
        nb.drinkEyPct = editDrinkEy
        nb.beanBaseJson = editBeanBaseJson
        nb.enjoyment0to100 = editEnjoyment
        nb.tasteBalance = editTasteBalance
        nb.tasteBody = editTasteBody
        nb.espressoNotes = editNotes
        nb.beverageType = editBeverageType
        editShotData = nb
    }

    // A rejected save must not upload the old row as a full replacement.
    property int _uploadAfterSaveId: 0
    function uploadNow() {
        autosave()
        _uploadAfterSaveId = editShotId
        _flushUpload()
    }
    function _flushUpload() {
        if (_uploadAfterSaveId <= 0 || _uploadAfterSaveId !== editShotId) return
        if (Object.keys(_pendingMetadataWrites).some(id => _pendingMetadataWrites[id].shotId === editShotId)) return
        _uploadAfterSaveId = 0
        if (_saveFailed) return
        if (ShotReviewActions.visualizerActive) {
            // Cleared before dispatching: an edit made after this goes on close.
            pendingVisualizerUpdate = false
            uploadError = ""
            uploadSkipReason = ""
        }
        if (ShotReviewActions.decentActive) pendingDecentUpdate = false
        ShotReviewActions.uploadShot(editShotId)
    }

    property string _proseRequestId: ""
    property string _prosePurpose: ""
    function requestShotProse(purpose) {
        _prosePurpose = purpose
        _proseRequestId = ShotReviewActions.requestShotProse(clonePersistedShot(editShotData))
    }
    Connections {
        target: ShotReviewActions
        function onActionCompleted(requestId, operation, success, result, reason) {
            if (requestId !== postShotReviewPage._proseRequestId || operation !== "prose") return
            postShotReviewPage._proseRequestId = ""
            if (!success) {
                WebDebugLogger.warn("Shot", "PostShotReviewPage", ["Could not prepare shot prose:", reason].join(" "))
                return
            }
            const prose = String(result.text || "")
            if (prose.length === 0) return
            if (postShotReviewPage._prosePurpose === "email") {
                postShotReviewPage.openExternal("mailto:?subject=" + encodeURIComponent("Espresso Shot Analysis")
                    + "&body=" + encodeURIComponent(prose))
            } else if (postShotReviewPage._prosePurpose === "discuss") {
                if (!ShotReviewActions.discussAppReadsShot) ShotReviewActions.copyToClipboard(prose)
                if (ShotReviewActions.discussShotUrl.length > 0)
                    postShotReviewPage.openExternal(ShotReviewActions.discussShotUrl)
            }
            postShotReviewPage._prosePurpose = ""
        }
    }

    // Anything short of a stored upload leaves the edit pending, so Upload stays lit.
    // Never cleared here: Upload clears it on tap, and an edit saved while the
    // upload ran did not go with it.
    Connections {
        target: ShotReviewActions
        function onDecentUploadFinished(shotId, result) {
            if (shotId !== postShotReviewPage.editShotId) return
            if (result !== ShotReviewActions.decentUploadedResult) postShotReviewPage.pendingDecentUpdate = true
            // Success is not shown, but is spoken, as Visualizer's is.
            const spoken = result === ShotReviewActions.decentUploadedResult
                ? TranslationManager.translate("decent.upload.done", "Uploaded to your Decent account")
                : decentUploadStatus.text
            if (AccessibilityManager.enabled && spoken.length > 0)
                AccessibilityManager.announce(spoken, true)
        }
    }

    // Handle upload status changes
    Connections {
        target: ShotReviewActions
        function onVisualizerUploadingChanged() {
            if (AccessibilityManager.enabled) {
                if (ShotReviewActions.visualizerUploading) {
                    AccessibilityManager.announce(TranslationManager.translate("postshotreview.accessible.uploadingtovisualizer", "Uploading to Visualizer"), true)
                }
            }
        }
        function onVisualizerLastUploadStatusChanged() {
            if (AccessibilityManager.enabled && ShotReviewActions.visualizerLastUploadStatus.length > 0) {
                AccessibilityManager.announce(ShotReviewActions.visualizerLastUploadStatus, true)
            }
        }
        function onVisualizerUploadSucceeded(dbShotId, visualizerId, url) {
            // Filter by local DB shot id so this page reacts only to uploads for the
            // shot it is currently editing. This covers both uploads dispatched from
            // this page (manual button) AND the shot-completion auto-upload that may
            // finish while the user is already on this page — without this handler
            // the new visualizer id would not be visible until the page reopens.
            if (dbShotId !== postShotReviewPage.editShotId) return
            postShotReviewPage.uploadError = ""
            postShotReviewPage.uploadSkipReason = ""
            if (url) {
                // clonePersistedShot (not Object.assign) so a first-time upload
                // on an unedited shot — where editShotData is still the raw
                // Q_GADGET wrapper from _applyLoadedShot — doesn't strip durationSec,
                // the frame arrays, dateTime, etc. See the helper's docstring.
                let nb = postShotReviewPage.clonePersistedShot(postShotReviewPage.editShotData)
                nb.visualizerId = visualizerId
                nb.visualizerUrl = url
                nb.hasVisualizerUpload = true
                postShotReviewPage.editShotData = nb
                postShotReviewPage._visualizerId = visualizerId
            }
        }
        // This shot's upload or update finished, from this page or any other trigger.
        function onSavedShotFinished(shotId, error, skipReason) {
            if (shotId !== postShotReviewPage.editShotId) return
            postShotReviewPage.uploadError = error
            postShotReviewPage.uploadSkipReason = skipReason
        }
    }

    KeyboardAwareContainer {
        id: keyboardContainer
        anchors.fill: parent
        targetFlickable: flickable
        textFields: [
            baristaField.textField,
            notesExpandable.textField
        ]

    Flickable {
        id: flickable
        anchors.fill: parent
        anchors.topMargin: Theme.pageTopMargin
        anchors.bottomMargin: Theme.bottomBarHeight
        anchors.leftMargin: Theme.standardMargin
        anchors.rightMargin: Theme.standardMargin
        contentHeight: pageColumn.implicitHeight + Theme.spacingMedium
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        onMovementStarted: postShotReviewPage.resetAutoCloseTimer()
        onContentYChanged: postShotReviewPage.resetAutoCloseTimer()

        // One column at every width, graph full width under the header. Side by side
        // was tried here, as on the comparison page, and left the plot too small to read.
        // What the user records right after a pull (rating, taste, notes, measurements)
        // comes straight after the graph; the outcome and comparison follow it.
        ColumnLayout {
            id: pageColumn
            width: flickable.width
            spacing: Theme.scaled(6)
            transform: Translate { id: contentSlide }

            // Header: Profile (Temp) + date + quality badges + sparkle + Read TDS + Basic/Advanced toggle
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingMedium
                visible: postShotReviewPage.hasCurves

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.scaled(2)

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacingSmall

                        Text {
                            // StyledText so elide works (Qt ignores elide on RichText); still
                            // renders the <font> highlight and emoji <img> tags.
                            textFormat: Text.StyledText
                            text: {
                                var name = Theme.escapeHtml(postShotReviewPage.editShotData.profileName || "")
                                var t = postShotReviewPage.editShotData.temperatureOverrideC
                                var result
                                if (t !== undefined && t !== null && t > 0) {
                                    // The recorded temp is the effective brew temperature (present
                                    // on every shot); highlight it only when it deviated from the
                                    // shot-time profile's own default.
                                    let tempStr = "(" + Math.round(Theme.cToDisplay(t)) + Theme.tempUnitSuffix() + ")"
                                    if (postShotReviewPage._shotTempOverridden)
                                        tempStr = "<font color=\"" + Theme.colorToHex(Theme.highlightColor) + "\">" + tempStr + "</font>"
                                    result = name + " " + tempStr
                                } else {
                                    result = name
                                }
                                // allowMarkup: `name` is escaped above and tempStr is a
                                // <font> span we build ourselves — escaping here would
                                // render the highlight as raw tags.
                                return Theme.replaceEmojiWithImg(result, Theme.titleFont.pixelSize, true)
                            }
                            font: Theme.titleFont
                            color: Theme.textColor
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }

                        Text {
                            text: postShotReviewPage.editShotData.dateTime || ""
                            font: Theme.labelFont
                            color: Theme.textSecondaryColor
                            elide: Text.ElideRight
                            Layout.maximumWidth: pageColumn.width * 0.35
                        }

                        QualityBadges {
                            // No `visible` gate. The row used to be hidden unless a flag
                            // fired OR the shot carried a profileKbId — which in practice
                            // gated only the CLEAN shot, and with it the Shot Summary chip,
                            // the one affordance that opens the analysis. The dialog's lines
                            // come from analyzeShot() over this shot's own curves; the KB
                            // contributes suppressions, not content, so an unresolved profile
                            // has MORE to report, not less. The id was the wrong proxy by
                            // then anyway — it is the persisted column, while the pipeline
                            // re-resolves on every load, and an ambiguous shape resolves to a
                            // candidate set that persists nothing. Chip conditions live
                            // inside QualityBadges and are untouched.
                            Layout.fillWidth: false
                            Layout.maximumWidth: pageColumn.width * 0.5
                            channelingDetected: postShotReviewPage.editShotData.channelingDetected ?? false
                            grindIssueDetected: postShotReviewPage.editShotData.grindIssueDetected ?? false
                            skipFirstFrameDetected: postShotReviewPage.editShotData.skipFirstFrameDetected ?? false
                            pourTruncatedDetected: postShotReviewPage.editShotData.pourTruncatedDetected ?? false
                            verdictCategory: (postShotReviewPage.editShotData && postShotReviewPage.editShotData.detectorResults)
                                ? (postShotReviewPage.editShotData.detectorResults.verdictCategory ?? "") : ""
                            onSummaryRequested: reviewAnalysisDialog.open()
                        }

                        // The SHOT's own derivation, recorded when its analysis
                        // ran — not ProfileManager's, which answers for whatever
                        // profile currently bears this title and diverges the
                        // moment the user edits or deletes it. The badges beside
                        // this line were computed under the entry named here.
                        KbDerivedFromLabel {
                            derivedFrom: postShotReviewPage.editShotData.profileKbDerivedFrom || ""
                            Layout.maximumWidth: pageColumn.width * 0.3
                        }

                        ShotAnalysisDialog {
                            id: reviewAnalysisDialog
                            shotData: postShotReviewPage.editShotData
                        }
                    }
                }

                // KB sparkle button — opens the profile knowledge base
                Image {
                    id: headerSparkle
                    visible: ProfileService.profileHasKnowledge(
                                 postShotReviewPage.editShotData.profileName || "")
                    source: "qrc:/icons/sparkle.svg"
                    sourceSize.width: Theme.scaled(18)
                    sourceSize.height: Theme.scaled(18)
                    Layout.alignment: Qt.AlignVCenter
                    opacity: headerSparkleArea.containsMouse ? 1.0 : 0.6
                    Accessible.ignored: true

                    layer.enabled: true
                    layer.smooth: true
                    layer.effect: MultiEffect {
                        colorization: 1.0
                        colorizationColor: Theme.textSecondaryColor
                    }

                    AccessibleMouseArea {
                        id: headerSparkleArea
                        anchors.fill: parent
                        anchors.margins: Theme.scaled(-8)
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        accessibleName: TranslationManager.translate("profileselector.accessible.view_knowledge", "View AI knowledge base")
                        accessibleItem: headerSparkle
                        onAccessibleClicked: {
                            // openForShot(), not openFor(): the dial-in difference
                            // block must compare against the profile this shot was
                            // PULLED with. Editing the catalog profile afterwards
                            // must not rewrite what an old shot appears to have
                            // been brewed with. Everything else the dialog needs
                            // still comes from the one function that knows every
                            // field — hand-setting properties leaves them stale.
                            (knowledgeDialogLoader.ensure() as ProfileKnowledgeDialog)?.openForShot(
                                postShotReviewPage.editShotData.profileName || "",
                                postShotReviewPage.editShotData.profileJson || "")
                        }
                    }
                }

                // Promote this shot to a recipe. Hidden when it came from one that still
                // resolves: a recipe's shot never offers to become a recipe.
                HeaderPillButton {
                    visible: !((postShotReviewPage.editShotData.recipeId || -1) > 0 && (recipeResolver.recipe.name || "") !== "")
                    text: TranslationManager.translate("shotpage.saveAsRecipe", "Save as recipe")
                    accessibleName: TranslationManager.translate("shotdetail.button.recipe", "Create recipe from this shot")
                    onClicked: AppShell.recipeWizardRequested("create", { promoteShotId: postShotReviewPage.editShotId })
                }

                // Milk weigh button: captures the milk for the next steam from this page,
                // where a group-head steam is often started. Tap weighs, long-press
                // changes pitcher. Only on the shot just pulled: an old shot opened from
                // history is not followed by a steam.
                HeaderPillButton {
                    id: milkWeighButton

                    // Usable = a real, enabled preset with a saved empty weight; net milk
                    // needs that weight. Read the shared preset sequence directly
                    // so renaming or recalibrating a pitcher updates this list.
                    readonly property var usablePitchers: {
                        if (!SteamService.ready) return []
                        const presets = SteamService.state.steamPitcherPresets
                        var out = []
                        for (let i = 0; i < presets.length; ++i) {
                            let p = presets[i]
                            if (p && !p.disabled && (p.pitcherWeightG ?? 0) > 0)
                                out.push(i)
                        }
                        return out
                    }
                    readonly property int selected: SteamService.state.selectedSteamPitcher
                    readonly property bool selectedUsable: usablePitchers.indexOf(selected) >= 0
                    readonly property var selectedPreset: {
                        void(SteamService.state.steamPitcherPresets)
                        return SteamService.getSteamPitcherPreset(selected)
                    }
                    readonly property string pitcherName: selectedUsable ? SteamLabels.pitcherName(selectedPreset) : ""
                    readonly property bool realScale: ScaleDevice && ScaleDevice.connected && !ScaleDevice.isFlowScale
                    readonly property real sessionMilk: PreparationService.state.sessionMeasuredMilkG

                    readonly property bool armed: PreparationService.state.milkAttemptOpen
                    // While weighing, a tap cycles the pitcher; its name replaces the step briefly.
                    property bool showPitcherName: false
                    onArmedChanged: showPitcherName = false

                    function arm() {
                        return HomePresetActions.offerMilkSample("review")
                    }
                    function selectNextPitcher() {
                        if (usablePitchers.length === 0)
                            return
                        var pos = usablePitchers.indexOf(selected)
                        HomePresetActions.selectSteamPitcher(usablePitchers[(pos + 1) % usablePitchers.length])
                        if (armed) {
                            showPitcherName = true
                            pitcherNameTimer.restart()
                        }
                        if (AccessibilityManager.enabled)
                            AccessibilityManager.announce(milkWeighButton.pitcherName)
                    }

                    readonly property string labelText: {
                        if (!selectedUsable)
                            return TranslationManager.translate("postshotreview.milk.choosePitcher", "Choose pitcher")
                        if (armed && !(milkCapture.isCaptured && sessionMilk > 0)) {
                            if (showPitcherName)
                                return pitcherName
                            if (!milkCapture.loadPresent)
                                return TranslationManager.translate("postshotreview.milk.placePitcher", "Place pitcher")
                            const hint = SteamLabels.captureHint(milkCapture)
                            return hint !== "" ? hint
                                : TranslationManager.translate("postshotreview.milk.weighing", "Weighing…")
                        }
                        if (sessionMilk > 0)
                            return TranslationManager.translate("postshotreview.milk.captured", "%1 · %2 g")
                                .arg(pitcherName).arg(sessionMilk.toFixed(0))
                        return pitcherName
                    }
                    // While weighing the label is an instruction, so a screen-reader user hears
                    // each step; the placement step gets the idle page's full prompt. A capture
                    // is announced by onMilkCaptured.
                    onLabelTextChanged: {
                        if (!armed || milkCapture.isCaptured || !AccessibilityManager.enabled)
                            return
                        AccessibilityManager.announce(milkCapture.loadPresent ? labelText
                            : TranslationManager.translate("idle.label.placeOrReplacePitcher", "Place (or lift and replace) the milk pitcher on the scale"))
                    }

                    visible: SteamService.state.milkAutoCaptureEnabled && usablePitchers.length > 0 && realScale
                             && postShotReviewPage.editShotId === HistoryService.lastSavedShotId
                    text: labelText
                    highlighted: armed
                    supportLongPress: true
                    accessibleName: {
                        var name = TranslationManager.translate("postshotreview.milk.weighAccessible", "Weigh milk")
                        return name + (selectedUsable ? ", " : ". ") + labelText
                    }
                    onClicked: {
                        if (!selectedUsable || armed)
                            selectNextPitcher()
                        else
                            arm()
                    }
                    onLongPressed: selectNextPitcher()
                    onIncreaseRequested: selectNextPitcher()

                    Timer {
                        id: pitcherNameTimer
                        interval: 2000
                        onTriggered: milkWeighButton.showPitcherName = false
                    }

                    MilkCapture {
                        id: milkCapture
                        onMilkCaptured: function(milk, t) {
                            if (postShotReviewPage.StackView.status !== StackView.Active
                                    || !milkWeighButton.visible)
                                return
                            if (AccessibilityManager.enabled) {
                                AccessibilityManager.announce(t > 0
                                    ? TranslationManager.translate("idle.steamCaptured", "Steam time: %1s for %2g milk").arg(t).arg(milk.toFixed(0))
                                    : TranslationManager.translate("postshotreview.milk.capturedAccessible", "%1 grams of milk").arg(milk.toFixed(0)))
                            }
                        }
                    }
                }

                // Read TDS button (DiFluid R1 / R2 / RS refractometer)
                HeaderPillButton {
                    id: readTdsButton
                    property bool refConnected: ShotReviewActions.refractometerConnected
                    property bool refMeasuring: refConnected && ShotReviewActions.refractometerMeasuring
                    property string refModel: ShotReviewActions.savedRefractometerModel
                    property real tdsValue: postShotReviewPage.editDrinkTds
                    // Only a plausible reading is worth showing here, against the
                    // same two constants that gate an incoming one — one definition
                    // of plausible, not a second. Those constants postdate readings
                    // already on disk: the R2's 655.09% error sentinel was autosaved
                    // onto a shot before they existed (see kMaximumPlausibleTds), and
                    // this button would otherwise be the most prominent place that
                    // value ever appeared — the only one in basic mode, where the TDS
                    // input is hidden and cannot correct it. A deliberately typed
                    // out-of-range value stays visible in that input.
                    property bool tdsPlausible: tdsValue >= postShotReviewPage.kMinimumPlausibleTds
                        && tdsValue <= postShotReviewPage.kMaximumPlausibleTds
                    visible: ShotReviewActions.refractometerConfigured
                    batteryLevel: refConnected ? ShotReviewActions.refractometerBatteryLevel : -1
                    batteryCharging: ShotReviewActions.refractometerBatteryCharging
                    enabled: !refMeasuring && postShotReviewPage._leasedClientId !== ""
                    opacity: refMeasuring ? 0.5 : 1.0
                    text: {
                        // Keep live readings visible during capture; an averaged
                        // run also shows which test of how many is in progress.
                        const reading = readTdsButton.tdsPlausible
                            ? readTdsButton.tdsValue.toFixed(2) + "%" : ""
                        if (postShotReviewPage.avgTotal > 0) {
                            const progress = postShotReviewPage.avgDone + "/" + postShotReviewPage.avgTotal
                            return reading ? reading + " · " + progress : progress
                        }
                        if (readTdsButton.refMeasuring)
                            return reading || TranslationManager.translate("postshotreview.refractometer.measuring", "...")
                        // Once this shot has a TDS — read here with this
                        // button, sent by the device's own Start button, or
                        // loaded from the saved shot — show the value rather
                        // than the invitation or the off state, so a reading
                        // stays readable even if the refractometer link drops
                        // afterwards. In basic mode the TDS input is hidden,
                        // so this is the only place the reading is visible.
                        // Tapping still re-reads (or reconnects); the
                        // connection state stays in the accessible name.
                        if (reading) return reading
                        if (!readTdsButton.refConnected) {
                            if (readTdsButton.refModel === "r1")
                                return TranslationManager.translate("postshotreview.refractometer.r1off", "R1 Off")
                            if (readTdsButton.refModel === "rs")
                                return TranslationManager.translate("postshotreview.refractometer.rsoff", "RS Off")
                            return TranslationManager.translate("postshotreview.refractometer.r2off", "R2 Off")
                        }
                        return TranslationManager.translate("postshotreview.refractometer.readTds", "Read TDS")
                    }
                    accessibleName: {
                        var action = readTdsButton.refConnected
                            ? TranslationManager.translate("postshotreview.readTdsFromRefractometer", "Read TDS from refractometer")
                            : TranslationManager.translate("postshotreview.reconnectRefractometer", "Reconnect refractometer")
                        if (readTdsButton.batterySpokenText)
                            action += ", " + readTdsButton.batterySpokenText
                        // The label text is Accessible.ignored, so a shown
                        // reading has to be spoken here or it is inaudible.
                        if (readTdsButton.tdsPlausible)
                            return TranslationManager.translate("postshotreview.label.tds", "TDS") + " "
                                + readTdsButton.tdsValue.toFixed(2) + " "
                                + TranslationManager.translate("postshotreview.unit.percent", "percent") + ". " + action
                        return action
                    }
                    onClicked: {
                        if (!readTdsButton.refConnected) {
                            ShotReviewActions.scanForDevices(postShotReviewPage._reviewSessionId)
                            return
                        }
                        postShotReviewPage.avgDone = 0
                        postShotReviewPage.avgTotal = 0
                        // A single test, deliberately — a judgement about magnitude,
                        // not about whether averaging works. Three runs on hardware
                        // (7.82/7.83/7.85, 8.04/8.05/8.05, 8.10/8.08/8.08) show
                        // genuine random scatter, sigma about 0.011% TDS, which
                        // averaging over three does reduce — to about 0.007%.
                        //
                        // But that 0.005% improvement is smaller than the 0.01% step
                        // the device reports in, so it cannot even be represented in
                        // the answer, and it is an order of magnitude under
                        // sample-prep variance. The cost is 12-22s against ~3.5s.
                        //
                        // Averaging is not used anywhere: setDeviceTestCount() exists
                        // as protocol coverage only and nothing calls it, so the
                        // device's own count stays at 1 and an Auto Test reading is a
                        // single reading too. See BLE_PROTOCOL.md, "Averaging is
                        // driver-level only".
                        ShotReviewActions.requestRefractometerMeasurement(postShotReviewPage._reviewSessionId)
                    }
                }

                // Graph display options (advanced curves, flow scale).
                GraphOptionsButton {}
            }

            // Shot Plan snapshot line — this shot's dial-in rendered as a
            // glanceable sentence beneath the title. Bound to the page's LIVE
            // edit state (the source of truth here), so it updates as the user
            // edits dose/grind/beans. Reuses the home-screen ShotPlanText
            // renderer so the format can't drift. Non-interactive.
            ShotPlanText {
                id: shotPlanSnapshot
                Layout.fillWidth: true
                visible: text !== ""
                sentence: false
                maxLines: 2
                // Fields + order come from the user's Shot Plan widget config;
                // profile + temperature are filtered out (already in the title),
                // so no temperature bindings are needed here.
                itemOrder: postShotReviewPage._shotPlanItemOrder
                profileName: postShotReviewPage.editShotData.profileName || ""
                dose: postShotReviewPage.editDoseWeight || 0
                // targetWeightG is the planned target (0 for volume/timer
                // profiles) — fall back to the edited output so a yield still shows.
                // Override state comes from THIS shot's frozen snapshot (recorded
                // target vs the profile snapshot's default), never the live dial.
                profileYield: postShotReviewPage._shotProfileYield
                targetWeight: (postShotReviewPage.editShotData.targetWeightG || 0) > 0
                    ? postShotReviewPage.editShotData.targetWeightG : (postShotReviewPage.editDrinkWeight || 0)
                // The shot is poured, so lead the yield segment with what came
                // out and keep the target behind it ("36.4g (target 36.0g)"). Bound to
                // the LIVE edit state like the rest of this line, so correcting
                // the out weight moves it. Collapses to one number on target,
                // and when targetWeightG is 0 the target above already IS this.
                actualYield: postShotReviewPage.editDrinkWeight || 0
                yieldOverridden: (postShotReviewPage.editShotData.targetWeightG || 0) > 0
                    && postShotReviewPage._shotProfileYield > 0
                    && Math.abs(postShotReviewPage.editShotData.targetWeightG - postShotReviewPage._shotProfileYield) > 0.1
                // THIS shot's recorded anchor, not the live dial's. These
                // default to Settings.brew reads, so leaving them unbound
                // would re-render the just-pulled shot against whatever the
                // user dials next while the review page is still open.
                yieldAnchorMode: postShotReviewPage.editShotData.yieldMode || "none"
                yieldAnchorRatio: postShotReviewPage.editShotData.yieldMode === "ratio"
                    ? (postShotReviewPage.editShotData.yieldAnchorValue || 0) : 0
                // Temperature is filtered out of the line (it lives in the title,
                // highlighted there when it deviated from the profile default);
                // pin the flag off the live dial regardless.
                tempOverridden: false
                yieldTargetOnly: true
                roasterBrand: postShotReviewPage.editBeanBrand
                coffeeName: postShotReviewPage.editBeanType
                roastDate: postShotReviewPage.editRoastDate
                // THIS shot's frozen recipe (resolved from editShotData.recipeId),
                // never the live active recipe — same resolver the recipe card
                // uses. Empty when the shot had no recipe.
                recipeName: recipeResolver.recipe.name || ""
                grindSize: postShotReviewPage.editGrinderSetting
                grindRpm: postShotReviewPage.editRpm
                // Only show RPM for grinders that actually report it (a Niche
                // Zero does not); a stale/spurious recorded RPM must not surface.
                rpmCapable: postShotReviewPage.editRpmCapable
                beverageType: postShotReviewPage.editBeverageType || "espresso"
                isCleaning: false
                Accessible.role: Accessible.StaticText
                Accessible.name: text
                Accessible.focusable: true
            }

            // Resizable graph, with the crosshair values under the plot so a tap never
            // covers a curve or moves the page.
            Rectangle {
                id: graphCard
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(Theme.scaled(100), Math.min(Theme.scaled(400), postShotReviewPage.graphHeight))
                    + graphReadout.implicitHeight + resizeHandle.height + Theme.spacingSmall
                color: Theme.cardBackgroundColor
                radius: Theme.cardRadius
                visible: postShotReviewPage.hasCurves
                Accessible.role: Accessible.Graphic
                Accessible.name: TranslationManager.translate("shot.graph.accessible.name", "Shot graph. Tap to inspect values")
                Accessible.focusable: true
                Accessible.onPressAction: reviewGraph.inspectAtPosition(reviewGraph.plotArea.x + reviewGraph.plotArea.width / 2, 0)

                HistoryShotGraph {
                    id: reviewGraph
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.bottom: graphReadout.top
                    anchors.margins: Theme.spacingSmall
                    showPhaseLabels: Settings.graph.advancedMode
                    pressureData: postShotReviewPage.editShotData.pressure || []
                    flowData: postShotReviewPage.editShotData.flow || []
                    temperatureData: postShotReviewPage.editShotData.temperature || []
                    weightData: postShotReviewPage.editShotData.weight || []
                    weightFlowRateData: postShotReviewPage.editShotData.weightFlowRate || []
                    resistanceData: postShotReviewPage.editShotData.resistance || []
                    conductanceData: postShotReviewPage.editShotData.conductance || []
                    darcyResistanceData: postShotReviewPage.editShotData.darcyResistance || []
                    conductanceDerivativeData: postShotReviewPage.editShotData.conductanceDerivative || []
                    temperatureMixData: postShotReviewPage.editShotData.temperatureMix || []
                    portalSamples: postShotReviewPage.editShotData.portalSamples || []
                    pressureGoalData: postShotReviewPage.editShotData.pressureGoal || []
                    flowGoalData: postShotReviewPage.editShotData.flowGoal || []
                    temperatureGoalData: postShotReviewPage.editShotData.temperatureGoal || []
                    temperatureMixGoalData: postShotReviewPage.editShotData.temperatureMixGoal || []
                    phaseMarkers: postShotReviewPage.editShotData.phases || []
                    maxTime: postShotReviewPage.editShotData.durationSec || 60
                }

                GraphReadout {
                    id: graphReadout
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: resizeHandle.top
                    anchors.leftMargin: Theme.spacingMedium
                    anchors.rightMargin: Theme.spacingMedium
                    graph: reviewGraph
                }

                // Tap or drag to inspect; from a list, a horizontal swipe steps to the
                // newer or older shot instead.
                SwipeableArea {
                    anchors.fill: reviewGraph
                    enabled: postShotReviewPage.shotIds.length > 1
                    canSwipeLeft: postShotReviewPage.canGoOlder
                    canSwipeRight: postShotReviewPage.canGoNewer
                    onSwipedLeft: postShotReviewPage.stepTo(postShotReviewPage.currentIndex + 1)
                    onSwipedRight: postShotReviewPage.stepTo(postShotReviewPage.currentIndex - 1)
                    onTapped: function(x, y) { postShotReviewPage.inspectGraphAt(x, y) }
                    onMoved: function(x, y) { reviewGraph.inspectAtPosition(x, y) }
                }
                MouseArea {
                    anchors.fill: reviewGraph
                    enabled: postShotReviewPage.shotIds.length <= 1
                    onClicked: function(mouse) { postShotReviewPage.inspectGraphAt(mouse.x, mouse.y) }
                    onPositionChanged: function(mouse) {
                        if (pressed) reviewGraph.inspectAtPosition(mouse.x, mouse.y)
                    }
                }

                Rectangle {
                    id: resizeHandle
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: Theme.scaled(16)
                    color: "transparent"
                    Accessible.ignored: true

                    Column {
                        anchors.centerIn: parent
                        spacing: Theme.scaled(2)
                        Repeater {
                            model: 3
                            Rectangle {
                                width: Theme.scaled(30)
                                height: 1
                                color: Theme.textSecondaryColor
                                opacity: resizeMouseArea.containsMouse || resizeMouseArea.pressed ? 0.8 : 0.4
                            }
                        }
                    }

                    MouseArea {
                        id: resizeMouseArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.SizeVerCursor
                        preventStealing: true

                        property real startY: 0
                        property real startHeight: 0

                        onPressed: function(mouse) {
                            startY = mouse.y + resizeHandle.mapToItem(postShotReviewPage, 0, 0).y
                            startHeight = Math.min(Theme.scaled(400), postShotReviewPage.graphHeight)
                        }
                        onPositionChanged: function(mouse) {
                            if (pressed) {
                                let currentY = mouse.y + resizeHandle.mapToItem(postShotReviewPage, 0, 0).y
                                postShotReviewPage.graphHeight = Math.max(Theme.scaled(100),
                                    Math.min(Theme.scaled(400), startHeight + currentY - startY))
                            }
                        }
                        onReleased: {
                        postShotReviewPage.saveReviewPreference("shotPage/graphHeight", postShotReviewPage.graphHeight)
                            flickable.returnToBounds()
                        }
                    }
                }
            }

            GraphChipRow {
                Layout.fillWidth: true
                visible: postShotReviewPage.hasCurves
                portalAvailable: (postShotReviewPage.editShotData.portalSamples || []).length > 0
                phaseEntries: reviewGraph.phaseEntries
                hiddenPhaseLabels: reviewGraph.hiddenPhaseLabels
                onPhaseToggled: label => reviewGraph.togglePhaseLabel(label)
            }

            // Newer / older in the list the page was opened from, newest first.
            RowLayout {
                visible: postShotReviewPage.shotIds.length > 1
                Layout.fillWidth: true
                spacing: Theme.spacingMedium

                AccessibleButton {
                    text: TranslationManager.translate("shotdetail.newershot", "Newer Shot")
                    accessibleName: TranslationManager.translate("shotdetail.accessible.newershot", "Newer shot")
                        + ", " + postShotReviewPage.positionText
                    Layout.fillWidth: true
                    Layout.preferredWidth: 10
                    enabled: postShotReviewPage.canGoNewer
                    onClicked: postShotReviewPage.stepTo(postShotReviewPage.currentIndex - 1)
                }
                Text {
                    text: (postShotReviewPage.currentIndex + 1) + " / " + postShotReviewPage.shotIds.length
                    font: Theme.labelFont
                    color: Theme.textSecondaryColor
                    Accessible.ignored: true
                }
                AccessibleButton {
                    text: TranslationManager.translate("shotdetail.oldershot", "Older Shot")
                    accessibleName: TranslationManager.translate("shotdetail.accessible.oldershot", "Older shot")
                        + ", " + postShotReviewPage.positionText
                    Layout.fillWidth: true
                    Layout.preferredWidth: 10
                    enabled: postShotReviewPage.canGoOlder
                    onClicked: postShotReviewPage.stepTo(postShotReviewPage.currentIndex + 1)
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingMedium

                Tr {
                    id: ratingLabel
                    key: "rating.quick.prompt"
                    fallback: "How was this shot?"
                    color: Theme.textColor
                    font: Theme.bodyFont
                    // Cap on an ancestor whose width does not depend on this label,
                    // not `parent.width`: the RowLayout's width depends on this child's
                    // preferred size, and that cycle tripped Qt Quick Layouts'
                    // "recursive rearrange" guard in production. The flickable's width
                    // does not; the cap is ~45% of the page.
                    Layout.maximumWidth: flickable.width * 0.45
                    Accessible.ignored: true
                }

                Rectangle {
                    id: ratingBox
                    Layout.fillWidth: true
                    Layout.preferredHeight: Theme.scaled(44)
                    radius: Theme.scaled(12)
                    color: Theme.cardBackgroundColor
                    border.width: 1
                    border.color: Theme.textSecondaryColor

                    RatingInput {
                        id: ratingInput
                        anchors.fill: parent
                        anchors.margins: Theme.scaled(4)
                        value: postShotReviewPage.editEnjoyment
                        accessibleName: TranslationManager.translate("rating.quick.prompt", "How was this shot?")
                        onValueModified: function(newValue) {
                            postShotReviewPage.editEnjoyment = newValue
                            postShotReviewPage.autosave("rating")
                        }
                        onActiveFocusChanged: if (!activeFocus) postShotReviewPage.finalizeEdit()
                    }
                }
            }

            // Structured taste axes (add-ai-taste-intake). Overall is hidden here
            // because the rating slider above already owns it — one rating widget,
            // no parallel UI. Same TastePicker component as the AI intake dialog,
            // writing the same shot columns.
            TastePicker {
                id: tastePicker
                Layout.fillWidth: true
                showOverall: false
                tasteBalance: postShotReviewPage.editTasteBalance
                tasteBody: postShotReviewPage.editTasteBody
                onTasteBalanceModified: function(value) {
                    keyboardContainer.dismissTextInput()
                    postShotReviewPage.editTasteBalance = value
                    postShotReviewPage.autosave("tasteBalance")
                }
                onTasteBodyModified: function(value) {
                    keyboardContainer.dismissTextInput()
                    postShotReviewPage.editTasteBody = value
                    postShotReviewPage.autosave("tasteBody")
                }
            }

            // Notes
            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(2)

                Tr {
                    id: notesLabel
                    key: "postshotreview.label.notes"
                    fallback: "Notes"
                    color: Theme.textColor
                    font.pixelSize: Theme.scaled(11)
                    Accessible.ignored: true
                }

                ExpandableTextArea {
                    id: notesExpandable
                    Layout.fillWidth: true
                    inlineHeight: Theme.scaled(100)
                    text: postShotReviewPage.editNotes
                    accessibleName: TranslationManager.translate("postshotreview.label.notes", "Notes")
                    textFont: Theme.bodyFont
                    onTextChanged: postShotReviewPage.editNotes = text
                    onEditingFinished: postShotReviewPage.autosave("notes", true)
                }
            }

            // === Measurements (Dose, Out, Grind, TDS, EY, Temp) ===
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: measurementsLabel.height + measurementsRow.height + 4

                Tr {
                    id: measurementsLabel
                    anchors.left: parent.left
                    anchors.top: parent.top
                    key: "postshotreview.section.measurements"
                    fallback: "Measurements"
                    color: Theme.textColor
                    font.pixelSize: Theme.scaled(11)
                    Accessible.ignored: true
                }

                RowLayout {
                    id: measurementsRow
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: measurementsLabel.bottom
                    anchors.topMargin: Theme.scaled(2)
                    spacing: Theme.scaled(6)

                    // Dose (bean weight)
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1   // equal share of the row
                        spacing: Theme.scaled(2)
                        Tr {
                            key: "postshotreview.label.dose"
                            fallback: "Dose"
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.scaled(10)
                            Accessible.ignored: true
                        }
                        ValueInput {
                            id: doseInput
                            Layout.fillWidth: true
                            Layout.preferredHeight: Theme.scaled(36)
                            from: 0
                            to: 40
                            stepSize: 0.1
                            decimals: 1
                            suffix: "g"
                            valueColor: Theme.dyeDoseColor
                            value: postShotReviewPage.editDoseWeight
                            accessibleName: TranslationManager.translate("postshotreview.label.dose", "Dose") + " " + value + " " + TranslationManager.translate("postshotreview.unit.grams", "grams")
                            onValueModified: function(newValue) {
                                doseInput.value = newValue
                                postShotReviewPage.editDoseWeight = newValue
                                postShotReviewPage.calculateEy()
                                postShotReviewPage.autosave("dose")
                            }
                            // valueCommitted is ValueInput's real end-of-
                            // interaction signal (drag release / +/- release /
                            // typed commit) — touch interactions never change
                            // active focus, so this is what flushes the
                            // deferred coalesced value. The focus-loss branch
                            // covers the keyboard/tab path.
                            onValueCommitted: postShotReviewPage.finalizeEdit()
                            onActiveFocusChanged: {
                                if (activeFocus) { Keyboard.commit(); Keyboard.hide() }
                                else postShotReviewPage.finalizeEdit()
                            }
                        }
                    }

                    // Out (drink weight)
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        spacing: Theme.scaled(2)
                        Tr {
                            key: "postshotreview.label.out"
                            fallback: "Out"
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.scaled(10)
                            Accessible.ignored: true
                        }
                        ValueInput {
                            id: outInput
                            Layout.fillWidth: true
                            Layout.preferredHeight: Theme.scaled(36)
                            from: 0
                            to: 500
                            stepSize: 0.1
                            decimals: 1
                            suffix: "g"
                            valueColor: Theme.dyeOutputColor
                            value: postShotReviewPage.editDrinkWeight
                            accessibleName: TranslationManager.translate("postshotreview.accessible.output", "Output") + " " + value + " " + TranslationManager.translate("postshotreview.unit.grams", "grams")
                            onValueModified: function(newValue) {
                                outInput.value = newValue
                                postShotReviewPage.editDrinkWeight = newValue
                                postShotReviewPage.calculateEy()
                                postShotReviewPage.autosave("out")
                            }
                            // valueCommitted is ValueInput's real end-of-
                            // interaction signal (drag release / +/- release /
                            // typed commit) — touch interactions never change
                            // active focus, so this is what flushes the
                            // deferred coalesced value. The focus-loss branch
                            // covers the keyboard/tab path.
                            onValueCommitted: postShotReviewPage.finalizeEdit()
                            onActiveFocusChanged: {
                                if (activeFocus) { Keyboard.commit(); Keyboard.hide() }
                                else postShotReviewPage.finalizeEdit()
                            }
                        }
                    }

                    // Grind + RPM (moved from the field grid — the most-adjusted
                    // dial-in, now beside Dose/Out). One tap-to-open control for
                    // both halves ("grind · rpm"): tapping opens the grind picker
                    // (wheels + keyboard entry). Grinder context is the SHOT's
                    // grinder (editGrinderBrand/Model, seeded from editShotData)
                    // — step, candidates and notation follow the grinder this
                    // shot was pulled on, not the currently active one. Commits
                    // autosave immediately: Done is the commit event (a
                    // tap-to-open control has no blur).
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        spacing: Theme.scaled(2)
                        Tr {
                            key: "shotdetail.grind"
                            fallback: "Grind"
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.scaled(10)
                            Accessible.ignored: true
                        }
                        GrindField {
                            Layout.fillWidth: true
                            Layout.preferredHeight: Theme.scaled(36)
                            presentation: "field"
                            fieldColor: Theme.cardBackgroundColor   // match the Dose/Out steppers
                            grinderBrand: postShotReviewPage.editGrinderBrand
                            grinderModel: postShotReviewPage.editGrinderModel
                            grindSetting: postShotReviewPage.editGrinderSetting
                            rpmValue: postShotReviewPage.editRpm
                            accessibleName: TranslationManager.translate("shotdetail.grind", "Grind")
                            onGrindCommitted: function(v) {
                                postShotReviewPage.editGrinderSetting = v
                                postShotReviewPage.autosave("grinderSetting", true)
                            }
                            onRpmCommitted: function(rpm) {
                                postShotReviewPage.editRpm = rpm
                                postShotReviewPage.autosave("rpm", true)
                            }
                        }
                    }

                    // TDS (advanced mode only)
                    ColumnLayout {
                        visible: Settings.graph.advancedMode
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        spacing: Theme.scaled(2)
                        RowLayout {
                            spacing: Theme.scaled(4)
                            Tr {
                                key: "postshotreview.label.tds"
                                fallback: "TDS"
                                color: Theme.textSecondaryColor
                                font.pixelSize: Theme.scaled(10)
                                Accessible.ignored: true
                            }
                            // Refractometer status dot (only when configured)
                            Rectangle {
                                Layout.preferredWidth: Theme.scaled(6)
                                Layout.preferredHeight: Theme.scaled(6)
                                radius: Theme.scaled(3)
                                visible: ShotReviewActions.refractometerConfigured
                                color: {
                                    if (!ShotReviewActions.refractometerConnected) return Theme.textSecondaryColor
                                    if (ShotReviewActions.refractometerTds > 0) return Theme.successColor
                                    return Theme.accentColor
                                }
                                Accessible.ignored: true
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.scaled(2)
                            ValueInput {
                                id: tdsInput
                                Layout.fillWidth: true
                                Layout.preferredHeight: Theme.scaled(36)
                                from: 0
                                to: 20
                                stepSize: 0.01
                                decimals: 2
                                suffix: ""
                                valueColor: Theme.dyeTdsColor
                                value: postShotReviewPage.editDrinkTds
                                accessibleName: TranslationManager.translate("postshotreview.label.tds", "TDS") + " " + value + " " + TranslationManager.translate("postshotreview.unit.percent", "percent")
                                onValueModified: function(newValue) {
                                    postShotReviewPage.editDrinkTds = newValue
                                    postShotReviewPage.editDrinkTdsTempC = 0
                                    postShotReviewPage.calculateEy()
                                    postShotReviewPage.autosave("tds")
                                }
                                // valueCommitted is ValueInput's real end-of-
                            // interaction signal (drag release / +/- release /
                            // typed commit) — touch interactions never change
                            // active focus, so this is what flushes the
                            // deferred coalesced value. The focus-loss branch
                            // covers the keyboard/tab path.
                            onValueCommitted: postShotReviewPage.finalizeEdit()
                            onActiveFocusChanged: {
                                if (activeFocus) { Keyboard.commit(); Keyboard.hide() }
                                else postShotReviewPage.finalizeEdit()
                            }
                            }
                        }
                    }

                    // EY (advanced mode only)
                    ColumnLayout {
                        visible: Settings.graph.advancedMode
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        spacing: Theme.scaled(2)
                        Tr {
                            key: "postshotreview.label.ey"
                            fallback: "EY%"
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.scaled(10)
                            Accessible.ignored: true
                        }
                        ValueInput {
                            id: eyInput
                            Layout.fillWidth: true
                            Layout.preferredHeight: Theme.scaled(36)
                            from: 0
                            to: 30
                            stepSize: 0.1
                            decimals: 1
                            suffix: ""
                            valueColor: Theme.dyeEyColor
                            value: postShotReviewPage.editDrinkEy
                            accessibleName: TranslationManager.translate("postshotreview.accessible.extractionyield", "Extraction yield") + " " + value + " " + TranslationManager.translate("postshotreview.unit.percent", "percent")
                            onValueModified: function(newValue) {
                                postShotReviewPage.editDrinkEy = newValue
                                postShotReviewPage.autosave("ey")
                            }
                            // valueCommitted is ValueInput's real end-of-
                            // interaction signal (drag release / +/- release /
                            // typed commit) — touch interactions never change
                            // active focus, so this is what flushes the
                            // deferred coalesced value. The focus-loss branch
                            // covers the keyboard/tab path.
                            onValueCommitted: postShotReviewPage.finalizeEdit()
                            onActiveFocusChanged: {
                                if (activeFocus) { Keyboard.commit(); Keyboard.hide() }
                                else postShotReviewPage.finalizeEdit()
                            }
                        }
                    }

                    // Sample temperature of the refractometer reading (advanced mode only)
                    ColumnLayout {
                        visible: Settings.graph.advancedMode
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        spacing: Theme.scaled(2)
                        Tr {
                            key: "postshotreview.label.tdsTemp"
                            fallback: "Temp"
                            color: Theme.textSecondaryColor
                            font.pixelSize: Theme.scaled(10)
                            Accessible.ignored: true
                        }
                        Rectangle {
                            id: tdsTempField
                            readonly property string valueText: postShotReviewPage.editDrinkTdsTempC > 0
                                ? Theme.formatTemperature(postShotReviewPage.editDrinkTdsTempC, 1) : "—"
                            Layout.fillWidth: true
                            Layout.preferredHeight: Theme.scaled(36)
                            radius: Theme.scaled(8)
                            color: Theme.cardBackgroundColor
                            border.width: 1
                            border.color: Theme.textSecondaryColor
                            Accessible.role: Accessible.StaticText
                            Accessible.name: TranslationManager.translate("postshotreview.accessible.tdsTemp", "Sample temperature")
                                + " " + (postShotReviewPage.editDrinkTdsTempC > 0
                                    ? valueText
                                    : TranslationManager.translate("postshotreview.accessible.notMeasured", "not measured"))
                            Text {
                                anchors.centerIn: parent
                                width: parent.width - Theme.scaled(8)
                                horizontalAlignment: Text.AlignHCenter
                                elide: Text.ElideRight
                                text: tdsTempField.valueText
                                color: Theme.textColor
                                font: Theme.bodyFont
                                Accessible.ignored: true
                            }
                        }
                    }
                }
            }

            // Belka PORTAL mass-weighted EC, integral, tail slopes, and refractometer-calibrated ~TDS% / ~EY%
            Rectangle {
                id: portalMetricsCard
                Layout.fillWidth: true
                readonly property var pa: postShotReviewPage.shotOutcome.portalAnalysis
                                          || postShotReviewPage.editShotData.portalAnalysis || ({})
                readonly property bool hasPortal: (pa.portalSampleCount || 0) > 0
                readonly property double meanEc: pa.meanRawEcPerG || 0
                readonly property double integralEcG: pa.integralRawEcG || 0
                readonly property double doseG: postShotReviewPage.editDoseWeight > 0
                                                ? postShotReviewPage.editDoseWeight
                                                : (postShotReviewPage.editShotData.doseWeightG || 0)
                readonly property bool isCalibrated: Boolean(pa.predictionAvailable)
                readonly property double estTdsPct: isCalibrated ? (pa.estimatedTdsPct || 0) : 0
                readonly property double estEyPct: isCalibrated ? (pa.estimatedEyPct || 0) : 0
                readonly property bool estimateReliable: Boolean(pa.estimateReliable)
                readonly property string uncertaintySummary: {
                    var text = {
                        "mid_shot_dip": TranslationManager.translate("postshotreview.portal.dipWarning", "EC dips detected (%1); this does not confirm channeling.").arg(pa.instabilityDipCount || 0),
                        "thermal_drift": TranslationManager.translate("postshotreview.portal.thermalWarning", "High outlet temperature (%1 °C); temperature effects on EC have not been validated.").arg(Number(pa.maxTempC || 0).toFixed(1)),
                        "incomplete_coverage": TranslationManager.translate("postshotreview.portal.coverageWarning", "Incomplete EC coverage."),
                        "cup_mass_mismatch": TranslationManager.translate("postshotreview.portal.cupMassWarning", "Cup weight differs from the recorded weight curve; full-cup EC is uncertain."),
                        "unknown_mounting": TranslationManager.translate("postshotreview.portal.mountingWarning", "Mounting geometry was not recorded."),
                        "preliminary_calibration": TranslationManager.translate("postshotreview.portal.preliminaryWarning", "Fewer than five independent refractometer shots: preliminary calibration."),
                        "unvalidated_calibration": TranslationManager.translate("postshotreview.portal.unvalidated", "TDS/EY withheld: independent prediction error cannot be checked from one reference."),
                        "inconsistent_calibration": TranslationManager.translate("postshotreview.portal.inconsistent", "TDS/EY withheld: EC does not predict the reference TDS better than their average."),
                        "outside_calibration_range": TranslationManager.translate("postshotreview.portal.rangeWarning", "Outside the measured EC or ratio range: TDS/EY withheld.")
                    }
                    return (pa.uncertaintyReasons || []).map(function(reason) { return text[reason] || "" })
                        .filter(function(warning) { return warning !== "" }).join(" ")
                }
                readonly property string completionSummary: (pa.massAt90PctIntegralG || 0) > 0
                    ? TranslationManager.translate("postshotreview.portal.completion", "90% of the recorded EC integral was reached at %1 g; the last 5 g contributed %2%. This is a relative EC proxy, not a measurement of coffee solids or taste.")
                        .arg(Number(pa.massAt90PctIntegralG).toFixed(1))
                        .arg(Number((pa.recentContributionShare5g || 0) * 100).toFixed(1)) : ""
                readonly property bool lowTailConcentration: Boolean(pa.lowTailConcentration)
                readonly property bool suggestsLongerRatio: pa.ratioAdvice === "try_longer"
                readonly property string ratioAdviceText: {
                    if (!pa.valid) return ""
                    if (pa.ratioAdvice === "uncertain")
                        return TranslationManager.translate("postshotreview.portal.ratioUncertain", "PORTAL data is uncertain. Use your taste and measured cup weight before changing the ratio.")
                    var advice = TranslationManager.translate("postshotreview.portal.tasteFirst", "Taste this cup before changing the ratio. EC alone cannot identify the best stopping point.")
                    if (pa.ratioAdvice === "try_longer")
                        advice = TranslationManager.translate("postshotreview.portal.tryLonger", "You marked this cup sour and its EC tail remains elevated. Try a slightly longer ratio with the same setup and compare the taste; under-extraction is not confirmed by EC.")
                    else if (pa.ratioAdvice === "try_shorter")
                        advice = TranslationManager.translate("postshotreview.portal.tryShorter", "You marked this cup bitter or thin and its EC tail is low. Try a slightly shorter ratio with the same setup and compare the taste.")
                    if ((pa.bestHistoricalWeightG || 0) > 0 && doseG > 0)
                        advice += " " + TranslationManager.translate("postshotreview.portal.ratedReference", "A comparable cup rated %1/100 finished at %2 g (1:%3); this is a reference, not a predicted optimum.")
                            .arg(pa.bestHistoricalEnjoyment || 0)
                            .arg(Number(pa.bestHistoricalWeightG).toFixed(1))
                            .arg(Number(pa.bestHistoricalRatio).toFixed(2))
                    return advice
                }
                readonly property string calSummaryText: {
                    if (pa.status === "missing_weight_provenance") return TranslationManager.translate(
                        "postshotreview.portal.missingWeightProvenance", "The serving weight source was not recorded for this shot; it cannot be a calibration reference.")
                    if (pa.status === "insufficient_weight_data") return TranslationManager.translate(
                        "postshotreview.portal.invalidWeightCurve", "PORTAL cannot use this shot's recorded weight curve. Check the weight graph.")
                    if (!pa.valid) return TranslationManager.translate(
                        "postshotreview.portal.unavailable", "PORTAL analysis needs a physical scale and complete EC/weight data.")
                    if (pa.calibrationError === "queryFailed") return TranslationManager.translate(
                        "postshotreview.portal.calibrationReadFailed", "Calibration references could not be read, so TDS/EY is unavailable. Reopen this shot to retry; details are in the log.")
                    if (!pa.measurementReliable) return TranslationManager.translate(
                        "postshotreview.portal.excludedCalibration", "Excluded from calibration: measurement warnings. Estimates, when available, are uncertain.")
                    if (pa.calibrated) {
                        let modelStr = pa.calibrationMode === "refractometer_affine"
                            ? TranslationManager.translate("portal.calibration.affineFormula", "TDS% ≈ %1 × EC %2 %3")
                                .arg(Number(pa.calibrationAffineA || 0).toFixed(4))
                                .arg((pa.calibrationAffineB || 0) >= 0 ? "+" : "−")
                                .arg(Math.abs(pa.calibrationAffineB || 0).toFixed(2))
                            : TranslationManager.translate("portal.calibration.factor", "k = %1")
                                .arg(Number(pa.calibrationSlopeK || 0).toFixed(4))
                        let scope = pa.calibrationScope === "bag"
                            ? TranslationManager.translate("postshotreview.portal.scopeBag", "bag")
                            : TranslationManager.translate("postshotreview.portal.scopeBean", "coffee")
                        let nStr = TranslationManager.translate("postshotreview.portal.referenceCount", "%1 shots (%2)")
                            .arg(pa.calibrationShotCount || 0).arg(scope)
                        let loocv = pa.calibrationHasCrossValidation
                            ? " · " + TranslationManager.translate("postshotreview.portal.loocv", "LOOCV MAE %1%")
                                .arg(Number(pa.calibrationLoocvMaeTdsPct).toFixed(2)) : ""
                        let resStr = ""
                        if (pa.validationResidualTdsPct !== undefined) {
                            let diff = pa.validationResidualTdsPct
                            resStr = " · " + TranslationManager.translate("postshotreview.portal.residual", "ΔTDS vs refr. %1%")
                                .arg((diff >= 0 ? "+" : "") + diff.toFixed(2))
                        }
                        return modelStr + " \u00b7 " + nStr + loocv + resStr
                    }
                    if ((pa.selfReferenceK || 0) > 0) {
                        return TranslationManager.translate("portal.calibration.factor", "k = %1").arg(Number(pa.selfReferenceK).toFixed(4)) + " "
                               + TranslationManager.translate("postshotreview.portal.selfAnchor",
                                     "(this shot only \u2014 collect independent refractometer shots to check prediction error)")
                    }
                    return TranslationManager.translate(
                        "postshotreview.portal.uncalibratedHint",
                        "Uncalibrated relative EC. Enter refractometer TDS% on shots to build an EC \u2192 TDS model")
                }

                visible: hasPortal
                implicitHeight: portalCardCol.implicitHeight + Theme.scaled(16)
                radius: Theme.cardRadius
                color: Theme.surfaceColor
                border.width: 1
                border.color: !estimateReliable ? Theme.warningColor : Theme.borderColor

                Accessible.role: Accessible.Grouping
                Accessible.focusable: true
                Accessible.name: {
                    if (!hasPortal) return ""
                    if (!pa.valid) return TranslationManager.translate("portal.device.title", "Belka PORTAL") + ". " + calSummaryText
                    var parts = [
                        TranslationManager.translate("portal.device.title", "Belka PORTAL"),
                        TranslationManager.translate("postshotreview.portal.meanEc", "Mass-weighted EC")
                            + " " + meanEc.toFixed(2),
                        TranslationManager.translate("postshotreview.portal.integralEc", "EC integral")
                            + " " + integralEcG.toFixed(1)
                    ]
                    if (isCalibrated && estEyPct > 0) {
                        parts.push(TranslationManager.translate("postshotreview.portal.estEy", "Approximated EY")
                                   + " " + TranslationManager.translate("postshotreview.portal.estimatePair", "%1% (~TDS %2%)")
                                       .arg(estEyPct.toFixed(1)).arg(estTdsPct.toFixed(2)))
                    }
                    parts.push(calSummaryText)
                    if (uncertaintySummary) parts.push(uncertaintySummary)
                    if (completionSummary) parts.push(completionSummary)
                    if (ratioAdviceText) parts.push(ratioAdviceText)
                    return parts.join(", ")
                }

                ColumnLayout {
                    id: portalCardCol
                    anchors.fill: parent
                    anchors.margins: Theme.scaled(8)
                    spacing: Theme.scaled(4)

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(8)

                        Text {
                            text: TranslationManager.translate("portal.device.title", "Belka PORTAL")
                            font: Theme.subtitleFont
                            color: Theme.portalEcColor
                            Accessible.ignored: true
                        }

                        Text {
                            text: (portalMetricsCard.pa.mountingMode === "independent")
                                  ? TranslationManager.translate("postshotreview.portal.mountIndependent", "Independent stand")
                                  : (portalMetricsCard.pa.mountingMode === "onScale")
                                    ? TranslationManager.translate("postshotreview.portal.mountOnScale", "On cup / scale")
                                    : TranslationManager.translate("postshotreview.portal.mountUnknown", "Mounting not recorded")
                            font: Theme.captionFont
                            color: Theme.textSecondaryColor
                            Accessible.ignored: true
                        }

                        Item { Layout.fillWidth: true }

                        Text {
                            visible: (portalMetricsCard.pa.meanTempC || 0) > 0
                            text: (portalMetricsCard.pa.meanTempC || 0).toFixed(1) + " \u00b0C"
                            font: Theme.labelFont
                            color: Theme.portalTemperatureColor
                            Accessible.ignored: true
                        }
                    }

                    component PortalMetric: ColumnLayout {
                        id: metric
                        property string label
                        property string value
                        property color valueColor: Theme.textColor
                        property font valueFont: Theme.subtitleFont
                        property int valueFormat: Text.PlainText
                        Layout.fillWidth: true
                        spacing: Theme.scaled(1)
                        Text {
                            text: metric.label
                            font: Theme.captionFont
                            color: Theme.textSecondaryColor
                            Accessible.ignored: true
                        }
                        Text {
                            text: metric.value
                            font: metric.valueFont
                            color: metric.valueColor
                            textFormat: metric.valueFormat
                            Accessible.ignored: true
                        }
                    }

                    GridLayout {
                        Layout.fillWidth: true
                        visible: Boolean(portalMetricsCard.pa.valid)
                        columns: width >= Theme.scaled(620) ? 4 : 2
                        columnSpacing: Theme.scaled(12)
                        rowSpacing: Theme.scaled(8)

                        PortalMetric {
                            label: TranslationManager.translate("postshotreview.portal.meanEc", "Mass-weighted EC")
                            value: portalMetricsCard.meanEc.toFixed(2)
                            valueColor: Theme.portalEcColor
                        }
                        PortalMetric {
                            label: TranslationManager.translate("postshotreview.portal.integralEcTotalDose", "\u222bEC dm (total / dose)")
                            value: portalMetricsCard.integralEcG.toFixed(1)
                                   + ((portalMetricsCard.pa.doseNormalizedIntegral || 0) > 0
                                      ? (" (" + Number(portalMetricsCard.pa.doseNormalizedIntegral).toFixed(2) + "/g)")
                                      : "")
                        }
                        PortalMetric {
                            label: TranslationManager.translate("postshotreview.portal.estEyTds", "Approx. EY% / ~TDS%")
                            value: portalMetricsCard.isCalibrated
                                   ? Theme.replaceEmojiWithImg((!portalMetricsCard.estimateReliable ? "\u26a0 " : "")
                                      + TranslationManager.translate("postshotreview.portal.estimateValues", "~%1% (~%2% TDS)")
                                          .arg(portalMetricsCard.estEyPct.toFixed(1))
                                          .arg(portalMetricsCard.estTdsPct.toFixed(2)), Theme.subtitleFont.pixelSize)
                                   : "\u2014"
                            valueColor: !portalMetricsCard.isCalibrated
                                        ? Theme.textSecondaryColor
                                        : (!portalMetricsCard.estimateReliable ? Theme.warningColor : Theme.dyeEyColor)
                            valueFormat: Text.StyledText
                        }
                        PortalMetric {
                            label: TranslationManager.translate("postshotreview.portal.tail5g", "Tail (last 5 g)")
                            value: TranslationManager.translate("postshotreview.portal.m5", "M5 %1").arg(Number(portalMetricsCard.pa.M5 || 0).toFixed(2))
                                   + " \u00b7 " + ((portalMetricsCard.pa.recentContributionShare5g || 0) * 100).toFixed(1) + "%"
                            valueFont: Theme.bodyFont
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        text: portalMetricsCard.calSummaryText
                        font: Theme.captionFont
                        color: Theme.textSecondaryColor
                        wrapMode: Text.WordWrap
                        Accessible.ignored: true
                    }

                    Text {
                        Layout.fillWidth: true
                        visible: portalMetricsCard.completionSummary !== ""
                        text: portalMetricsCard.completionSummary
                        font: Theme.captionFont
                        color: Theme.textSecondaryColor
                        wrapMode: Text.WordWrap
                        Accessible.ignored: true
                    }

                    Text {
                        Layout.fillWidth: true
                        visible: portalMetricsCard.ratioAdviceText !== ""
                        text: portalMetricsCard.ratioAdviceText
                        // `font.families:` is not assignable as a grouped property (fails at load).
                        font: Qt.font({
                            families: Theme.fontFamilies,
                            pixelSize: Theme.captionFont.pixelSize,
                            bold: portalMetricsCard.lowTailConcentration || portalMetricsCard.suggestsLongerRatio
                        })
                        color: (portalMetricsCard.lowTailConcentration || portalMetricsCard.suggestsLongerRatio)
                               ? Theme.warningColor : Theme.textColor
                        wrapMode: Text.WordWrap
                        Accessible.ignored: true
                    }

                    Text {
                        Layout.fillWidth: true
                        visible: !portalMetricsCard.estimateReliable && portalMetricsCard.uncertaintySummary !== ""
                        textFormat: Text.StyledText
                        text: Theme.replaceEmojiWithImg("\u26a0 " + portalMetricsCard.uncertaintySummary, font.pixelSize)
                        font: Qt.font({
                            families: Theme.fontFamilies,
                            pixelSize: Theme.captionFont.pixelSize,
                            bold: true
                        })
                        color: Theme.warningColor
                        wrapMode: Text.WordWrap
                        Accessible.ignored: true
                    }
                }
            }

            ShotResultsCard {
                Layout.fillWidth: true
                includeWaterResults: false
                comparison: postShotReviewPage.shotOutcome.comparison || ({})
                previousWhen: postShotReviewPage.shotOutcome.previousDateTime || ""
                onCompareRequested: {
                    ComparisonService.setShots([postShotReviewPage.shotOutcome.previousShotId,
                                                postShotReviewPage.editShotId])
                    AppShell.shotComparisonRequested()
                }
            }

            Rectangle {
                id: addedWaterCard
                readonly property var water: ComparisonText.waterForShot(postShotReviewPage.editShotData)
                readonly property string amountText: ComparisonText.waterAmountText(water)
                readonly property string temperatureText: ComparisonText.waterTemperatureText(water)
                Layout.fillWidth: true
                implicitHeight: waterColumn.implicitHeight + Theme.spacingMedium * 2
                visible: water.visible === true
                color: Theme.cardBackgroundColor
                radius: Theme.cardRadius
                Accessible.role: Accessible.StaticText
                Accessible.name: ComparisonText.txt("water.title") + ". " + amountText + ". " + temperatureText
                Accessible.focusable: true
                ColumnLayout {
                    id: waterColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: Theme.spacingMedium
                    spacing: Theme.spacingSmall
                    Text {
                        Layout.fillWidth: true
                        text: ComparisonText.txt("water.title")
                        font: Theme.subtitleFont
                        color: Theme.textColor
                        wrapMode: Text.WordWrap
                        Accessible.ignored: true
                    }
                    Text {
                        Layout.fillWidth: true
                        text: addedWaterCard.amountText
                        font: Theme.bodyFont
                        color: Theme.textColor
                        wrapMode: Text.WordWrap
                        Accessible.ignored: true
                    }
                    Text {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: addedWaterCard.temperatureText
                        font: Theme.bodyFont
                        color: Theme.textSecondaryColor
                        wrapMode: Text.WordWrap
                        Accessible.ignored: true
                    }
                }
            }

            // Phase summary panel (advanced mode only)
            PhaseSummaryPanel {
                Layout.fillWidth: true
                phaseSummaries: postShotReviewPage.editShotData.phaseSummaries || []
                visible: Settings.graph.advancedMode && (postShotReviewPage.editShotData.phaseSummaries || []).length > 0
            }



            // Standalone bean summary (+ Change Beans) — shown ONLY when the
            // shot used no recipe. With a recipe these fold into the recipe card
            // above, so it reads as one cohesive recipe. Bean dialog + equipment
            // picker live at page scope (shared with the recipe card).
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(8)
                visible: (postShotReviewPage.editShotData.recipeId || -1) <= 0

                BeanSummary {
                    id: reviewBeanSummary
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    useShotData: true
                    roasterName: postShotReviewPage.editBeanBrand
                    coffeeName: postShotReviewPage.editBeanType
                    roastDate: postShotReviewPage.editRoastDate
                    roastLevel: postShotReviewPage.editRoastLevel
                    beanBaseData: postShotReviewPage.editBeanBaseJson
                    frozenDate: postShotReviewPage._shownBeanDetails.frozenDate || ""
                    defrostDate: postShotReviewPage._shownBeanDetails.defrostDate || ""
                    openedDate: postShotReviewPage._shownBeanDetails.openedDate || ""
                    referenceDate: (postShotReviewPage.editShotData.timestampIso || "").substring(0, 10)
                    linkable: true
                    onLinkRequested: postShotReviewPage.requestBeanLink()
                }

                AccessibleButton {
                    Layout.preferredHeight: Theme.scaled(44)
                    Layout.alignment: Qt.AlignVCenter
                    text: reviewBeanSummary.hasBeans
                        ? TranslationManager.translate("beans.button.change", "Change Beans")
                        : TranslationManager.translate("beans.button.select", "Select Beans")
                    accessibleName: TranslationManager.translate("beans.button.accessible.change", "Change the selected beans")
                    onClicked: (changeBeansLoader.ensure() as ChangeBeansDialog)?.open()
                }
            }

            BeanBaseDetailsRow {
                Layout.fillWidth: true
                // Recipe-gate AND the bean-linked gate. This override replaces the
                // component's own `visible: hasData`, so without beanBaseLinked an
                // unlinked no-recipe shot forces the row visible: it then paints its
                // "Linked to Bean Base / Tap for bean details" fallback into a
                // zero-height box (implicitHeight is 0 when !hasData), overlapping
                // the Barista field below with a dead tap target.
                visible: (postShotReviewPage.editShotData.recipeId || -1) <= 0 && postShotReviewPage.beanBaseLinked
                beanBaseJson: postShotReviewPage.editBeanBaseJson
            }

            // Best-effort enrichment merge after a canonical pick (same
            // contract as BeanInfoPage, but into the SHOT's snapshot).
            Connections {
                target: BeanUiService
                function onCanonicalDetails(canonicalId, attrs) {
                    if (!postShotReviewPage.beanBaseLinked
                        || postShotReviewPage.activeBeanBase.id !== canonicalId) return
                    var merged
                    try { merged = JSON.parse(postShotReviewPage.editBeanBaseJson) } catch (e) {
                        WebDebugLogger.warn("Shot", "PostShotReviewPage", ["enrichment merge skipped — unparseable blob"].map(String).join(" "))
                        return
                    }
                    for (let k in attrs) merged[k] = attrs[k]
                    const previousJson = postShotReviewPage.editBeanBaseJson
                    const previousRoast = postShotReviewPage.editRoastLevel
                    postShotReviewPage.editBeanBaseJson = JSON.stringify(merged)
                    if (attrs.degree) postShotReviewPage.editRoastLevel = attrs.degree
                    // Enrichment of untouched fields is not a user correction.
                    if (postShotReviewPage._reviewOpeningValues.beanBaseJson === previousJson)
                        postShotReviewPage._reviewOpeningValues.beanBaseJson = postShotReviewPage.editBeanBaseJson
                    if (postShotReviewPage._reviewOpeningValues.roastLevel === previousRoast)
                        postShotReviewPage._reviewOpeningValues.roastLevel = postShotReviewPage.editRoastLevel
                    postShotReviewPage.autosave("beanBase", true)
                }
            }

            // Barista — advanced-only (most users are the sole barista).
            SuggestionField {
                id: baristaField
                visible: Settings.graph.advancedMode
                Layout.fillWidth: true
                label: TranslationManager.translate("postshotreview.label.barista", "Barista")
                text: postShotReviewPage.editBarista
                suggestions: {
                    var list = postShotReviewPage._baristaHistory.slice()
                    if (postShotReviewPage.editBarista.length > 0 && list.indexOf(postShotReviewPage.editBarista) === -1) list = [postShotReviewPage.editBarista].concat(list)
                    return list
                }
                onVisibleChanged: if (visible && !postShotReviewPage._baristaHistoryLoaded) postShotReviewPage._refreshBaristaHistory()
                onTextEdited: function(t) { postShotReviewPage.editBarista = t }
                onInputBlurred: postShotReviewPage.autosave("barista", true)
            }

            // Recipe card (recipeId > 0): the recipe AND its components in
            // one cohesive card, modelled on the recipe editor's summary.
            // Beans and equipment are edited right here; profile, dial-in
            // and steam/water are read-only echoes (grind/RPM are edited in
            // the Dial-in row at the top). Every value is this page's live
            // edit state. When a recipe is used this replaces the standalone
            // bean and equipment controls (which gate to the no-recipe case).
            Rectangle {
                id: recipeCard
                Layout.fillWidth: true
                Layout.preferredHeight: recipeColumn.implicitHeight + Theme.scaled(24)
                color: Theme.cardBackgroundColor
                radius: Theme.cardRadius
                border.width: 1
                border.color: Theme.borderColor
                visible: (postShotReviewPage.editShotData.recipeId || -1) > 0

                readonly property string recipeName: recipeResolver.recipe.name || ""
                readonly property string recipeDrinkLabel:
                    DrinkType.shortLabel(DrinkType.fromRecipeMap(recipeResolver.recipe))

                Accessible.role: Accessible.Grouping
                Accessible.name: {
                    var parts = [TranslationManager.translate("shotdetail.recipe", "Recipe")]
                    if (recipeName !== "") parts.push(recipeName)
                    if (recipeDrinkLabel !== "") parts.push(recipeDrinkLabel)
                    var p = postShotReviewPage.recipeProfileText(); if (p !== "") parts.push(p)
                    return parts.join(", ")
                }

                ColumnLayout {
                    id: recipeColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: Theme.scaled(12)
                    spacing: Theme.spacingSmall

                    // --- Hero: eyebrow + recipe name + drink type ---
                    Tr {
                        key: "shotdetail.recipe"
                        fallback: "Recipe"
                        font: Theme.captionFont
                        color: Theme.textSecondaryColor
                        Accessible.ignored: true
                    }
                    Text {
                        Layout.fillWidth: true
                        visible: recipeCard.recipeName !== ""
                        textFormat: Text.StyledText
                        text: Theme.replaceEmojiWithImg(recipeCard.recipeName, Theme.titleFont.pixelSize)
                        font: Theme.titleFont
                        color: Theme.textColor
                        wrapMode: Text.WordWrap
                        Accessible.ignored: true
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(6)
                        visible: recipeCard.recipeDrinkLabel !== ""
                        ColoredIcon {
                            Layout.alignment: Qt.AlignVCenter
                            source: DrinkType.icon(DrinkType.fromRecipeMap(recipeResolver.recipe))
                            iconWidth: Theme.scaled(16)
                            iconHeight: Theme.scaled(16)
                            iconColor: Theme.textSecondaryColor
                            Accessible.ignored: true
                        }
                        Text {
                            Layout.fillWidth: true
                            text: recipeCard.recipeDrinkLabel
                            font: Theme.bodyFont
                            color: Theme.textSecondaryColor
                            wrapMode: Text.WordWrap
                            Accessible.ignored: true
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        Layout.topMargin: Theme.scaled(2)
                        Layout.bottomMargin: Theme.scaled(2)
                        Layout.preferredHeight: Theme.scaled(1)
                        color: Theme.borderColor
                        Accessible.ignored: true
                    }

                    // Profile (read-only)
                    RecipeField {
                        fieldLabel: trRowProfile.text
                        value: postShotReviewPage.recipeProfileText()
                    }

                    // Beans (editable — Change Beans opens the shared dialog)
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(2)
                        Text {
                            text: trRowBeans.text
                            font: Theme.captionFont
                            color: Theme.textSecondaryColor
                            Accessible.ignored: true
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.scaled(8)
                            BeanSummary {
                                id: reviewRecipeBeanSummary
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignVCenter
                                useShotData: true
                                roasterName: postShotReviewPage.editBeanBrand
                                coffeeName: postShotReviewPage.editBeanType
                                roastDate: postShotReviewPage.editRoastDate
                                roastLevel: postShotReviewPage.editRoastLevel
                                beanBaseData: postShotReviewPage.editBeanBaseJson
                                frozenDate: postShotReviewPage._shownBeanDetails.frozenDate || ""
                                defrostDate: postShotReviewPage._shownBeanDetails.defrostDate || ""
                                openedDate: postShotReviewPage._shownBeanDetails.openedDate || ""
                                referenceDate: (postShotReviewPage.editShotData.timestampIso || "").substring(0, 10)
                                linkable: true
                                onLinkRequested: postShotReviewPage.requestBeanLink()
                            }
                            AccessibleButton {
                                Layout.preferredHeight: Theme.scaled(44)
                                Layout.alignment: Qt.AlignVCenter
                                text: reviewRecipeBeanSummary.hasBeans
                                    ? TranslationManager.translate("beans.button.change", "Change Beans")
                                    : TranslationManager.translate("beans.button.select", "Select Beans")
                                accessibleName: TranslationManager.translate("beans.button.accessible.change", "Change the selected beans")
                                onClicked: (changeBeansLoader.ensure() as ChangeBeansDialog)?.open()
                            }
                        }
                        BeanBaseDetailsRow {
                            Layout.fillWidth: true
                            beanBaseJson: postShotReviewPage.editBeanBaseJson
                        }
                    }

                    // Dial-in (read-only) — grind/RPM are edited in the
                    // Dial-in row above; echoed here as part of the overview.
                    RecipeField {
                        fieldLabel: trRowDialIn.text
                        value: postShotReviewPage.recipeDialInText()
                    }

                    // Steam / Hot water (read-only)
                    RecipeField {
                        fieldLabel: trRowSteam.text
                        value: postShotReviewPage.recipeSteamText()
                    }
                    RecipeField {
                        fieldLabel: trRowWater.text
                        value: postShotReviewPage.recipeWaterText()
                    }

                    // Equipment (editable — Change Equipment opens the picker)
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.scaled(2)
                        Text {
                            text: trRowEquipment.text
                            font: Theme.captionFont
                            color: Theme.textSecondaryColor
                            Accessible.ignored: true
                        }
                        EquipmentSummary {
                            id: reviewRecipeEquipment
                            Layout.fillWidth: true
                            visible: reviewRecipeEquipment.accessibleSummary !== ""
                            grinderName: postShotReviewPage.editEquipmentName || ""
                            grinderBrand: postShotReviewPage.editGrinderBrand
                            grinderModel: postShotReviewPage.editGrinderModel
                            grinderBurrs: postShotReviewPage.editGrinderBurrs
                            basketBrand: postShotReviewPage.editBasketBrand
                            basketModel: postShotReviewPage.editBasketModel
                            puckPrepCanonical: postShotReviewPage.editPuckPrep
                        }
                        AccessibleButton {
                            Layout.preferredHeight: Theme.scaled(36)
                            _customFontSize: Theme.captionFont.pixelSize
                            leftPadding: Theme.scaled(10)
                            rightPadding: Theme.scaled(10)
                            text: (postShotReviewPage.editEquipmentName.length > 0 || postShotReviewPage.editGrinderBrand.length > 0 || postShotReviewPage.editGrinderModel.length > 0)
                                  ? TranslationManager.translate("postshotreview.changeEquipment", "Change Equipment")
                                  : TranslationManager.translate("postshotreview.addEquipment", "Add Equipment")
                            accessibleName: text
                            onClicked: (equipmentDialogLoader.ensure() as SwitchEquipmentDialog)?.openPicker()
                        }
                    }
                }
            }

            // Equipment identity card (grinder + basket + puck prep), styled
            // like the inventory EquipmentCard and sharing its EquipmentSummary
            // renderer: hardware context, after the per-shot dial-in and metadata
            // it describes. Grind setting + RPM are omitted here — they are
            // the per-shot dial-in edited in the fields above, so echoing them
            // read-only would only duplicate. Re-point via the Change Equipment
            // button (occupying the same action-button row the inventory card
            // uses); all details live on the card, so there is no separate info
            // button.
            Rectangle {
                id: equipmentCard
                Layout.fillWidth: true
                Layout.preferredHeight: equipmentCardColumn.implicitHeight + Theme.scaled(24)
                // With a recipe, equipment folds into the recipe card above.
                visible: (postShotReviewPage.editShotData.recipeId || -1) <= 0
                readonly property bool hasEquipment: postShotReviewPage.editEquipmentName.length > 0
                                                     || postShotReviewPage.editGrinderBrand.length > 0 || postShotReviewPage.editGrinderModel.length > 0
                color: Theme.cardBackgroundColor
                radius: Theme.cardRadius
                border.width: 1
                border.color: Theme.borderColor
                Accessible.role: Accessible.Grouping
                Accessible.name: TranslationManager.translate("postshotreview.label.equipment", "Equipment:")
                    + " " + (hasEquipment ? equipmentSummary.accessibleSummary
                                          : TranslationManager.translate("postshotreview.equipmentNotSet", "Not set"))

                ColumnLayout {
                    id: equipmentCardColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: Theme.scaled(12)
                    spacing: Theme.scaled(6)

                    EquipmentSummary {
                        id: equipmentSummary
                        Layout.fillWidth: true
                        visible: equipmentCard.hasEquipment
                        grinderName: postShotReviewPage.editEquipmentName || ""
                        grinderBrand: postShotReviewPage.editGrinderBrand
                        grinderModel: postShotReviewPage.editGrinderModel
                        grinderBurrs: postShotReviewPage.editGrinderBurrs
                        basketBrand: postShotReviewPage.editBasketBrand
                        basketModel: postShotReviewPage.editBasketModel
                        puckPrepCanonical: postShotReviewPage.editPuckPrep
                    }
                    Text {
                        Layout.fillWidth: true
                        visible: !equipmentCard.hasEquipment
                        elide: Text.ElideRight
                        text: TranslationManager.translate("postshotreview.equipmentNotSet", "Not set")
                        font.family: Theme.bodyFont.family
                        font.pixelSize: Theme.subtitleFont.pixelSize
                        font.bold: true
                        color: Theme.textSecondaryColor
                        Accessible.ignored: true
                    }
                    AccessibleButton {
                        Layout.preferredHeight: Theme.scaled(36)
                        _customFontSize: Theme.captionFont.pixelSize
                        leftPadding: Theme.scaled(10)
                        rightPadding: Theme.scaled(10)
                        text: equipmentCard.hasEquipment
                              ? TranslationManager.translate("postshotreview.changeEquipment", "Change Equipment")
                              : TranslationManager.translate("postshotreview.addEquipment", "Add Equipment")
                        accessibleName: text
                        onClicked: (equipmentDialogLoader.ensure() as SwitchEquipmentDialog)?.openPicker()
                    }
                }
            }

            // Grind calibration (add-grinder-ugs-calibration): outside the equipment
            // and recipe cards, so recipe shots can be marked too.
            Rectangle {
                id: grindCalibrationCard
                readonly property string beverage: (postShotReviewPage.editShotData.beverageType || "espresso").toLowerCase()
                Layout.fillWidth: true
                visible: (postShotReviewPage.editShotData.equipmentId || -1) > 0 && beverage === "espresso"
                Layout.preferredHeight: grindCalibrationSection.implicitHeight + Theme.scaled(24)
                color: Theme.cardBackgroundColor
                radius: Theme.cardRadius
                border.width: 1
                border.color: Theme.borderColor

                GrindCalibrationSection {
                    id: grindCalibrationSection
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: Theme.scaled(12)
                    compact: true
                    packageId: postShotReviewPage.editShotData.equipmentId || -1
                    shotId: postShotReviewPage.editShotId
                    onMarkRequested: function(side, replacePair) { postShotReviewPage.markGrindAnchor(side, replacePair) }
                }
            }

            // Where this shot has been uploaded. Uploading itself is the bottom bar's.
            Rectangle {
                id: uploadsCard
                readonly property bool onVisualizer: postShotReviewPage._visualizerId !== ""
                readonly property string visualizerUrl: onVisualizer && postShotReviewPage.editShotData
                    ? (postShotReviewPage.editShotData.visualizerUrl || "") : ""
                readonly property bool decentUploaded: !!postShotReviewPage._decentState.uploaded
                readonly property bool decentRejected: !!postShotReviewPage._decentState.rejected
                readonly property string decentUrl: decentUploaded
                    ? ShotReviewActions.decentShotViewUrl(postShotReviewPage._decentState.serial,
                                                          postShotReviewPage._decentState.serverShotId)
                    : ""
                Layout.fillWidth: true
                Layout.preferredHeight: uploadsColumn.implicitHeight + Theme.spacingMedium * 2
                visible: onVisualizer || decentUploaded || decentRejected
                color: Theme.cardBackgroundColor
                radius: Theme.cardRadius

                ColumnLayout {
                    id: uploadsColumn
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.margins: Theme.spacingMedium
                    spacing: Theme.spacingSmall

                    RowLayout {
                        visible: uploadsCard.onVisualizer
                        Layout.fillWidth: true
                        spacing: Theme.scaled(6)
                        Accessible.role: Accessible.StaticText
                        Accessible.name: TranslationManager.translate("shotdetail.uploadedtovisualizer", "Uploaded to Visualizer")
                        ThemedIcon {
                            source: "qrc:/icons/CloudUpload.svg"
                            iconSize: Theme.labelFont.pixelSize
                            color: Theme.successColor
                            Accessible.ignored: true
                        }
                        Text {
                            Layout.fillWidth: true
                            text: TranslationManager.translate("shotdetail.uploadedtovisualizer", "Uploaded to Visualizer")
                            font: Theme.labelFont
                            color: Theme.successColor
                            elide: Text.ElideRight
                            Accessible.ignored: true
                        }
                        Text {
                            id: visualizerViewLink
                            visible: uploadsCard.visualizerUrl.length > 0
                            text: TranslationManager.translate("shotdetail.viewOnVisualizer", "View on Visualizer")
                            font: Theme.captionFont
                            color: Theme.primaryColor
                            Accessible.ignored: true
                            AccessibleMouseArea {
                                anchors.fill: parent
                                anchors.margins: -Theme.scaled(6)
                                accessibleName: TranslationManager.translate("shotdetail.viewOnVisualizerAccessible",
                                                                             "View this shot on Visualizer. Opens web browser")
                                accessibleItem: visualizerViewLink
                                onAccessibleClicked: postShotReviewPage.openExternal(uploadsCard.visualizerUrl)
                            }
                        }
                    }

                    RowLayout {
                        visible: uploadsCard.decentUploaded || uploadsCard.decentRejected
                        Layout.fillWidth: true
                        spacing: Theme.scaled(6)
                        ThemedIcon {
                            source: "qrc:/icons/CloudUpload.svg"
                            iconSize: Theme.labelFont.pixelSize
                            color: uploadsCard.decentUploaded ? Theme.successColor : Theme.errorColor
                            Accessible.ignored: true
                        }
                        Text {
                            Layout.fillWidth: true
                            text: uploadsCard.decentUploaded
                                  ? TranslationManager.translate("shotdetail.uploadedToDecent", "Uploaded to Decent")
                                  : TranslationManager.translate("shotdetail.rejectedByDecent", "Not accepted by Decent (HTTP %1)")
                                        .arg(postShotReviewPage._decentState.rejectedStatus || 0)
                            font: Theme.labelFont
                            color: uploadsCard.decentUploaded ? Theme.successColor : Theme.errorColor
                            elide: Text.ElideRight
                            Accessible.role: Accessible.StaticText
                            Accessible.name: text
                        }
                        Text {
                            id: decentViewLink
                            visible: uploadsCard.decentUrl.length > 0
                            text: TranslationManager.translate("shotdetail.viewOnDecent", "View on decentespresso.com")
                            font: Theme.captionFont
                            color: Theme.primaryColor
                            Accessible.ignored: true
                            AccessibleMouseArea {
                                anchors.fill: parent
                                anchors.margins: -Theme.scaled(6)
                                accessibleName: TranslationManager.translate("shotdetail.viewOnDecentAccessible",
                                                                             "View this shot on decentespresso.com. Opens web browser")
                                accessibleItem: decentViewLink
                                onAccessibleClicked: postShotReviewPage.openExternal(uploadsCard.decentUrl)
                            }
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingMedium

                AccessibleButton {
                    visible: Settings.graph.advancedMode
                    text: TranslationManager.translate("shotdetail.viewShotDebugLog", "View Shot Debug Log")
                    accessibleName: TranslationManager.translate("shotDetail.viewDebugLog", "View debug log for this shot")
                    Layout.fillWidth: true
                    onClicked: (debugLogLoader.ensure() as DecenzaDialog)?.open()
                }
                AccessibleButton {
                    text: TranslationManager.translate("shotdetail.deleteshot", "Delete Shot")
                    accessibleName: TranslationManager.translate("shotDetail.deleteShotPermanently", "Permanently delete this shot from history")
                    destructive: true
                    Layout.fillWidth: true
                    onClicked: (deleteDialogLoader.ensure() as DecenzaDialog)?.open()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.spacingMedium
                enabled: ShotReviewActions.ready && !postShotReviewPage._stepping
                    && postShotReviewPage._leasedClientId === ShotReviewActions.clientId
                    && !postShotReviewPage._saveFailed
                    && Object.keys(postShotReviewPage._pendingMetadataWrites).length === 0
                    && !postShotReviewPage._exportBusy
                AccessibleButton {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("shotdetail.downloadShotDataJson", "Download Shot Data (JSON)")
                    accessibleName: TranslationManager.translate("shotdetail.downloadShotJsonAccessible", "Download shot data JSON to this device")
                    onClicked: postShotReviewPage.saveShotFile("shot")
                }
                AccessibleButton {
                    Layout.fillWidth: true
                    text: TranslationManager.translate("shotdetail.downloadRecordedProfileJson", "Download Recorded Profile (JSON)")
                    accessibleName: TranslationManager.translate("shotdetail.downloadRecordedProfileAccessible", "Download the profile recorded with this shot as JSON")
                    enabled: Boolean(postShotReviewPage.editShotData.profileJson)
                    onClicked: postShotReviewPage.saveShotFile("profile")
                }
            }
        }
    }

    } // KeyboardAwareContainer

    // "Link to Bean Base" nudge action. A historical shot (anything but the
    // just-pulled one) attaches the canonical record to this shot only. The
    // latest shot uses Change Beans so a corrected bag can also be offered
    // for the next shot when leaving review.
    function requestBeanLink() {
        if (editShotId === HistoryService.lastSavedShotId) {
            (changeBeansLoader.ensure() as ChangeBeansDialog)?.open()
        } else {
            (linkBeanBaseLoader.ensure() as LinkBeanBaseDialog)?.openWith(
                [editBeanBrand, editBeanType].filter(function(s) { return s && s.length > 0 }).join(" "))
        }
    }

    // Apply a canonical Bean Base pick to this shot's snapshot only. Mirrors
    // the fields ChangeBeansDialog.onBagSelected writes (so the linked shot
    // looks identical) MINUS any bag: no inventory bag, activeBagId untouched.
    function applyCanonicalLinkToShot(entry) {
        editBeanBaseJson = JSON.stringify(entry)
        if (entry.roasterName) editBeanBrand = String(entry.roasterName)
        if (entry.roastName) editBeanType = String(entry.roastName)
        if (entry.degree) editRoastLevel = String(entry.degree)
        // autosave() -> saveEditedShot() persists the snapshot and already sets
        // pendingVisualizerUpdate, so the enriched bean info pushes to Visualizer.
        autosave("beanBase", true)
        // Best-effort attribute enrichment (origin/variety/process/...): the
        // onCanonicalDetails handler above merges it into editBeanBaseJson and
        // re-saves when it arrives.
        BeanUiService.fetchCanonicalDetails(entry)
    }

    // Link, Change Beans and Change Equipment dialogs — page-scoped so both the recipe card and
    // the standalone bean/equipment rows share one instance regardless of which
    // is visible. Built on first open, not with the page: eagerly they were ~14k
    // objects (ChangeBeansDialog alone carries date pickers, Bean Base details and an
    // equipment picker) created after every shot and destroyed again on Back (#1976).
    OnDemandLoader {
        id: linkBeanBaseLoader
        sourceComponent: Component {
            LinkBeanBaseDialog {
                onEntryPicked: function(entry) { postShotReviewPage.applyCanonicalLinkToShot(entry) }
            }
        }
    }

    OnDemandLoader {
        id: changeBeansLoader
        sourceComponent: Component {
            ChangeBeansDialog {
                id: reviewBeanPicker
                // Both contexts update only the completed shot.
                context: postShotReviewPage.editShotId === HistoryService.lastSavedShotId ? "postShot" : "historicalShot"
                shotId: postShotReviewPage.editShotId
                reviewSessionId: postShotReviewPage._reviewSessionId
                onSelectionPendingChanged: {
                    postShotReviewPage._bagSelectionPending = selectionPending
                    if (!selectionPending) Qt.callLater(function() {
                        if (reviewBeanPicker.errorMessage.length > 0) postShotReviewPage._abandonCarryForward()
                        else postShotReviewPage._continueReviewLeave()
                    })
                }
                selectedBagId: postShotReviewPage.editShotData.bagId || 0
                onBagSelected: function(bagId, bag) {
                    // The dialog already wrote the snapshot to the DB — mirror it into
                    // the edit fields and advance the autosave baseline so a later
                    // autosave doesn't clobber the new bag with stale values.
                    postShotReviewPage.editBeanBrand = bag.roasterName || ""
                    postShotReviewPage.editBeanType = bag.coffeeName || ""
                    postShotReviewPage.editRoastDate = bag.roastDate || ""
                    postShotReviewPage.editRoastLevel = bag.roastLevel || ""
                    postShotReviewPage.editBeanBaseJson = bag.beanBaseData || ""
                    var nb = postShotReviewPage.clonePersistedShot(postShotReviewPage.editShotData)
                    // A picked bag, or values the host placed in one it chose.
                    if (bagId > 0) nb.bagId = bagId
                    else postShotReviewPage._refreshShotBag()
                    nb.beanBrand = postShotReviewPage.editBeanBrand
                    nb.beanType = postShotReviewPage.editBeanType
                    nb.roastDate = postShotReviewPage.editRoastDate
                    nb.roastLevel = postShotReviewPage.editRoastLevel
                    nb.beanBaseJson = postShotReviewPage.editBeanBaseJson
                    postShotReviewPage._draftDetails = null
                    nb.frozenDate = bag.frozenDate || ""
                    nb.defrostDate = bag.defrostDate || ""
                    nb.storageHint = bag.storageHint || ""
                    nb.openedDate = bag.openedDate || ""
                    postShotReviewPage.editShotData = nb
                    postShotReviewPage._committedState = postShotReviewPage.captureEditState()
                    postShotReviewPage.pendingVisualizerUpdate = true
                    postShotReviewPage.pendingDecentUpdate = true
                    if (postShotReviewPage._carryLeaveIntent !== -1)
                        Qt.callLater(function() { postShotReviewPage._continueReviewLeave() })
                }
            }
        }
    }
    // Re-point this shot's grinder to a different/new package. The picker
    // doesn't change the active equipment (makeActive:false); we resolve
    // the chosen package and persist equipmentId here.
    OnDemandLoader {
        id: equipmentDialogLoader
        sourceComponent: Component {
            SwitchEquipmentDialog {
                makeActive: false
                onPackageSaved: function(packageId) {
                    postShotReviewPage._pendingEquipmentId = packageId
                    EquipmentService.requestPackage(packageId)
                }
            }
        }
    }
    Connections {
        target: EquipmentService
        function onPackageReady(packageId, pkg) {
            if (packageId !== postShotReviewPage._pendingEquipmentId) return
            postShotReviewPage._pendingEquipmentId = -1
            postShotReviewPage.editEquipmentId = packageId
            postShotReviewPage.editGrinderBrand = pkg.grinderBrand || ""
            postShotReviewPage.editGrinderModel = pkg.grinderModel || ""
            postShotReviewPage.editGrinderBurrs = pkg.grinderBurrs || ""
            postShotReviewPage.editBasketBrand = pkg.basketBrand || ""
            postShotReviewPage.editBasketModel = pkg.basketModel || ""
            postShotReviewPage.editPuckPrep = pkg.puckPrepCanonical || ""
            postShotReviewPage.editEquipmentName =
                (pkg.name && String(pkg.name).length > 0) ? String(pkg.name) : ""
            postShotReviewPage.autosave("equipment", true)
        }
    }

    // Built on first open, like the dialogs above.
    OnDemandLoader {
        id: debugLogLoader
        sourceComponent: Component {
            DecenzaDialog {
                id: debugLogDialog
                parent: Overlay.overlay
                anchors.centerIn: parent
                width: parent.width * 0.9
                height: parent.height * 0.8
                modal: true
                padding: 0
                background: Rectangle {
                    color: Theme.surfaceColor
                    radius: Theme.cardRadius
                    border.width: 1
                    border.color: Theme.borderColor
                }
                contentItem: ColumnLayout {
                    spacing: 0
                    Text {
                        text: TranslationManager.translate("shotdetail.shotDebugLog", "Shot Debug Log")
                        font: Theme.titleFont
                        color: Theme.textColor
                        Accessible.ignored: true
                        Layout.fillWidth: true
                        Layout.topMargin: Theme.scaled(20)
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                    }
                    ScrollView {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        Layout.margins: Theme.scaled(20)
                        Layout.topMargin: Theme.scaled(10)
                        contentWidth: availableWidth
                        TextArea {
                            text: postShotReviewPage.editShotData.debugLog
                                  || TranslationManager.translate("shotdetail.nodebuglog", "No debug log available")
                            font.family: Theme.monoFontFamily
                            font.pixelSize: Theme.scaled(12)
                            color: Theme.textColor
                            readOnly: true
                            selectByMouse: true
                            wrapMode: Text.Wrap
                            background: Rectangle { color: "transparent" }
                            Accessible.role: Accessible.EditableText
                            Accessible.name: TranslationManager.translate("shotdetail.shotDebugLog", "Shot Debug Log")
                            Accessible.description: text.substring(0, 200)
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                        Layout.bottomMargin: Theme.scaled(20)
                        spacing: Theme.scaled(12)
                        AccessibleButton {
                            text: TranslationManager.translate("shotdetail.downloadDebugLog", "Download Debug Log")
                            accessibleName: TranslationManager.translate("shotdetail.downloadShotLogAccessible", "Download the debug log for this shot")
                            Layout.fillWidth: true
                            enabled: !postShotReviewPage._exportBusy && ShotReviewActions.ready
                                && Boolean(postShotReviewPage.editShotData.debugLog)
                            onClicked: postShotReviewPage.saveShotFile("debugLog")
                        }
                        AccessibleButton {
                            text: TranslationManager.translate("shotdetail.close", "Close")
                            accessibleName: TranslationManager.translate("shotdetail.closeDebugLog", "Close debug log")
                            Layout.fillWidth: true
                            onClicked: debugLogDialog.close()
                        }
                    }
                }
            }
        }
    }

    OnDemandLoader {
        id: deleteDialogLoader
        sourceComponent: Component {
            DecenzaDialog {
                id: deleteConfirmDialog
                parent: Overlay.overlay
                anchors.centerIn: parent
                width: Theme.scaled(360)
                modal: true
                padding: 0
                background: Rectangle {
                    color: Theme.surfaceColor
                    radius: Theme.cardRadius
                    border.width: 1
                    border.color: Theme.borderColor
                }
                contentItem: ColumnLayout {
                    spacing: 0
                    Text {
                        text: TranslationManager.translate("shotdetail.deleteconfirmtitle", "Delete Shot?")
                        font: Theme.titleFont
                        color: Theme.textColor
                        Accessible.ignored: true
                        Layout.fillWidth: true
                        Layout.topMargin: Theme.scaled(20)
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                    }
                    Text {
                        text: TranslationManager.translate("shotdetail.deleteconfirmmessage", "This will permanently delete this shot from history.")
                        font: Theme.bodyFont
                        color: Theme.textSecondaryColor
                        wrapMode: Text.Wrap
                        Accessible.ignored: true
                        Layout.fillWidth: true
                        Layout.topMargin: Theme.scaled(10)
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                        Layout.bottomMargin: Theme.scaled(20)
                    }
                    RowLayout {
                        spacing: Theme.scaled(10)
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.scaled(20)
                        Layout.rightMargin: Theme.scaled(20)
                        Layout.bottomMargin: Theme.scaled(20)
                        AccessibleButton {
                            text: TranslationManager.translate("shotdetail.cancel", "Cancel")
                            accessibleName: TranslationManager.translate("shotdetail.cancelDelete", "Cancel delete")
                            Layout.fillWidth: true
                            onClicked: deleteConfirmDialog.close()
                        }
                        AccessibleButton {
                            text: TranslationManager.translate("shotdetail.delete", "Delete")
                            accessibleName: TranslationManager.translate("shotdetail.confirmDelete", "Confirm delete shot")
                            destructive: true
                            Layout.fillWidth: true
                            onClicked: {
                                deleteConfirmDialog.close()
                                // Editing stops in onShotDeleted, not here: a delete that
                                // fails leaves the page open, and its edits must still save.
                                postShotReviewPage._deleteRequestId = HistoryService.requestDeleteShot(postShotReviewPage.editShotId)
                            }
                        }
                    }
                }
            }
        }
    }

    // Bottom bar (stays visible under keyboard)
    BottomBar {
        id: bottomBar
        title: TranslationManager.translate("postshotreview.title", "Shot Review")
        onBackClicked: postShotReviewPage.handleBack()

        leftContent: BottomBarSubtitle {
            bar: bottomBar
            page: postShotReviewPage
            primaryText: postShotReviewPage.editShotData.profileName || ""
            secondaryText: postShotReviewPage.editShotData.dateTime || ""
        }

        // Undo button — edits autosave on every commit point; this reverts the
        // most recent committed change (repeatable). Visible only when there is
        // something on the undo stack.
        AccessibleButton {
            id: undoButton
            visible: postShotReviewPage._undoDepth > 0
            icon.source: "qrc:/icons/history.svg"
            tintIcon: true
            text: TranslationManager.translate("postshotreview.button.undo", "Undo")
            accessibleName: TranslationManager.translate("postshotreview.accessible.undo", "Undo last change")
            onClicked: postShotReviewPage.undoLastChange()
        }

        // The one Upload button: sends the shot to every destination switched on
        // and connected (Visualizer, the Decent account, or both).
        AccessibleButton {
            id: uploadButton
            readonly property bool toVisualizer: ShotReviewActions.visualizerActive
            readonly property bool toDecent: ShotReviewActions.decentActive
            visible: postShotReviewPage.editShotData.durationSec > 0 && (uploadButton.toVisualizer || uploadButton.toDecent)
                     && !ShotReviewActions.visualizerUploading && !ShotReviewActions.decentUploading

            // Every active destination already holds this shot as edited: nothing to
            // push. Otherwise a tap sends something, which the warning fill signals;
            // colour alone can't carry that, so the description flags any active
            // destination not yet holding the current version.
            readonly property bool uploadedSomewhere:
                (uploadButton.toVisualizer && !!postShotReviewPage._visualizerId) || (uploadButton.toDecent && postShotReviewPage._decentUploaded)
            readonly property bool inSync:
                (!uploadButton.toVisualizer || (!!postShotReviewPage._visualizerId && !postShotReviewPage.pendingVisualizerUpdate))
                && (!uploadButton.toDecent || (postShotReviewPage._decentUploaded && !postShotReviewPage.pendingDecentUpdate))
            primary: uploadButton.inSync
            warning: !uploadButton.inSync

            icon.source: "qrc:/icons/CloudUpload.svg"
            tintIcon: true
            text: TranslationManager.translate("postshotreview.button.uploadShot", "Upload")

            accessibleName: uploadButton.uploadedSomewhere
                ? TranslationManager.translate("postshotreview.button.reuploadShot", "Re-Upload shot")
                : TranslationManager.translate("postshotreview.button.uploadShotAccessible", "Upload shot")
            accessibleDescription: (uploadButton.uploadedSomewhere && !uploadButton.inSync)
                ? TranslationManager.translate("postshotreview.accessible.changespending", "Changes pending upload")
                : ""

            onClicked: postShotReviewPage.uploadNow()
        }

        // Uploading/Updating indicator
        Text {
            visible: ShotReviewActions.visualizerUploading
            // One translate() per branch: a Tr with a switched key passes through a
            // mismatched key/fallback pair, which rewrote the string registry every upload.
            text: postShotReviewPage._visualizerId
                  ? TranslationManager.translate("postshotreview.status.updating", "Updating...")
                  : TranslationManager.translate("postshotreview.status.uploading", "Uploading...")
            color: Theme.textSecondaryColor
            font: Theme.labelFont
        }

        Text {
            visible: postShotReviewPage.uploadError.length > 0 && !ShotReviewActions.visualizerUploading
            text: TranslationManager.translate("postshotreview.upload.failed", "Upload failed") + ": " + postShotReviewPage.uploadError
            color: Theme.errorColor
            font: Theme.labelFont
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            // Capped so a long server message doesn't inflate contentRow.implicitWidth
            // and starve BottomBar.leftContentMaxWidth: a fillWidth child is Preferred
            // policy, so the layout shrinks it, but its UNCAPPED implicit width is what
            // the row reports as preferred (qquicklayout.cpp:1279 clamps preferred to
            // maximum, which is what makes this cap register).
            Layout.maximumWidth: postShotReviewPage.width * 0.25
        }

        Text {
            visible: postShotReviewPage.uploadSkipReason.length > 0 && !ShotReviewActions.visualizerUploading
            text: TranslationManager.translate("postshotreview.upload.skipped", "Upload skipped") + ": " + postShotReviewPage.uploadSkipReason
            color: Theme.textSecondaryColor
            font: Theme.labelFont
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            // Capped so a long server message doesn't inflate contentRow.implicitWidth
            // and starve BottomBar.leftContentMaxWidth: a fillWidth child is Preferred
            // policy, so the layout shrinks it, but its UNCAPPED implicit width is what
            // the row reports as preferred (qquicklayout.cpp:1279 clamps preferred to
            // maximum, which is what makes this cap register).
            Layout.maximumWidth: postShotReviewPage.width * 0.25
        }

        DecentUploadStatus {
            id: decentUploadStatus
            shotId: postShotReviewPage.editShotId
            Layout.fillWidth: true
            // Same cap as the Visualizer status lines above, for the same reason.
            Layout.maximumWidth: postShotReviewPage.width * 0.25
        }

        // AI Advice button - visible when AI is configured and we have shot data
        AccessibleButton {
            id: aiAdviceButton
            visible: ShotReviewActions.aiConfigured && postShotReviewPage.editShotData.durationSec > 0
            enabled: ShotReviewActions.aiConfigured && !ShotReviewActions.aiAnalyzing
            primary: true
            icon.source: "qrc:/icons/sparkle.svg"
            tintIcon: true
            text: ShotReviewActions.aiAnalyzing
                  ? TranslationManager.translate("postshotreview.button.analyzing", "Analyzing...")
                  : TranslationManager.translate("postshotreview.button.aiadvice", "AI Advice")
            accessibleName: TranslationManager.translate("postshotreview.accessible.getaiadvice", "Get AI Advice")
            onClicked: {
                // editShotData is the DB-load snapshot and is NOT updated as
                // the user rates the shot on this page (or in the advisor's
                // own intake). Hand the advisor the LIVE taste so its per-shot
                // intake gate sees feedback the user already gave and doesn't
                // re-ask "how did this shot taste?".
                var shotForAdvisor = postShotReviewPage.clonePersistedShot(postShotReviewPage.editShotData)
                shotForAdvisor.tasteBalance = postShotReviewPage.editTasteBalance
                shotForAdvisor.tasteBody = postShotReviewPage.editTasteBody
                shotForAdvisor.enjoyment0to100 = postShotReviewPage.editEnjoyment
                // A local, not a bare `(…)` line: see scripts/check_qml_asi_hazards.py.
                const overlay = conversationOverlayLoader.ensure() as ConversationOverlay
                overlay?.openWithShot(shotForAdvisor, postShotReviewPage.editBeanBrand, postShotReviewPage.editBeanType, postShotReviewPage.editShotData.profileName, postShotReviewPage.editShotId)
            }
        }

        // Discuss button - opens external AI app
        AccessibleButton {
            id: discussButton
            visible: postShotReviewPage.editShotData.durationSec > 0 && ShotReviewActions.discussShotUrl.length > 0
            enabled: ShotReviewActions.discussReady
            primary: true
            icon.source: "qrc:/icons/sparkle.svg"
            tintIcon: true
            text: TranslationManager.translate("postshotreview.button.discuss", "Discuss")
            accessibleName: TranslationManager.translate("postshotreview.accessible.discuss", "Discuss shot with external AI app")
            onClicked: postShotReviewPage.requestShotProse("discuss")
        }

        // Email Prompt button - fallback for users without API keys
        AccessibleButton {
            id: emailPromptButton
            visible: !ShotReviewActions.aiConfigured && postShotReviewPage.editShotData.durationSec > 0
            icon.source: "qrc:/icons/sparkle.svg"
            tintIcon: true
            text: TranslationManager.translate("postshotreview.button.emailprompt", "Email Prompt")
            accessibleName: TranslationManager.translate("postshotreview.accessible.emailprompt", "Email AI prompt to yourself")
            onClicked: {
                // Prose, not the JSON envelope — the email body lands in the
                // user's mail client; the JSON shape double-shipped structured
                // fields (#1042).
                postShotReviewPage.requestShotProse("email")
            }
        }

    }

    // Profile AI knowledge base dialog
    // Shared KB popup (qml/components/ProfileKnowledgeDialog.qml).
    OnDemandLoader {
        id: knowledgeDialogLoader
        anchors.fill: parent  // the dialog centres on and sizes from its parent
        sourceComponent: Component {
            ProfileKnowledgeDialog {
            }
        }
    }

    // Built on first use: the advisor overlay was created with every open of this page
    // whether or not the advisor was opened (#1976).
    OnDemandLoader {
        id: conversationOverlayLoader
        anchors.fill: parent
        z: 200  // the overlay's own z only orders it inside this Loader
        sourceComponent: Component {
            ConversationOverlay {
                parent: conversationOverlayLoader
                width: parent.width
                height: parent.height
                overlayTitle: TranslationManager.translate("postshotreview.conversation.title", "Dialing Conversation")

                // Taste tapped in the advisor's intake flows back to this page at once so
                // the rating slider + taste chips reflect it. The overlay already
                // persisted the taps to the DB (requestUpdateShotMetadata, which the
                // upload destinations follow), so mirror them in without re-saving — the
                // same external-flow pattern as ChangeBeansDialog.onBagSelected. That
                // means advancing BOTH baselines: editShotData (what hasUnsavedChanges
                // compares against) as well as _committedState (the undo baseline). If we
                // only advanced _committedState, hasUnsavedChanges would stay stuck true
                // and the next lifecycle flush (backing out) would redundantly re-save,
                // re-send it to the upload destinations, and push a phantom undo frame.
                // Empty axes are left untouched.
                onTasteIntakeSubmitted: function(tasteBalance, tasteBody, overall) {
                    var s = postShotReviewPage.captureEditState()
                    if (tasteBalance.length > 0) s.tasteBalance = tasteBalance
                    if (tasteBody.length > 0) s.tasteBody = tasteBody
                    if (overall > 0) s.enjoyment = overall
                    postShotReviewPage.applyEditState(s)
                    var nb = postShotReviewPage.clonePersistedShot(postShotReviewPage.editShotData)
                    nb.tasteBalance = postShotReviewPage.editTasteBalance
                    nb.tasteBody = postShotReviewPage.editTasteBody
                    nb.enjoyment0to100 = postShotReviewPage.editEnjoyment
                    postShotReviewPage.editShotData = nb
                    postShotReviewPage._committedState = postShotReviewPage.captureEditState()
                }
            }
        }
    }


    StatusToast { id: grindAnchorToast }
}
