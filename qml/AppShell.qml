// The contract between a page and the application shell, declared as a real type so
// qmllint, qmlcachegen and the language server can check every page's use of it. A page
// reaching main.qml's `root` by context lookup is invisible to all three.
//
// NAVIGATION IS SIGNALS, NOT FUNCTIONS. A page states what it wants; the shell
// (native or browser root) decides how to enter it.
//
// STATE IS OWNED HERE, NOT MIRRORED. main.qml reads and writes these properties
// rather than declaring its own copy.
//
// Do not let this file become the place everything global lands — that is the
// flat-`Settings` mistake the project already had to reverse.
pragma Singleton

import QtQuick

QtObject {
    id: shell

    // ---- Shell state ---------------------------------------------------------

    // Client-local modal ownership, written only by SharedDecenzaDialog. Opening
    // order, so Back consumes only the topmost dialog.
    property var _browserDialogs: []
    property bool browserDialogDraftsDirty: false
    // Client-local: an open firmware manager or reboot prompt must survive
    // inactivity even after a failed/completed flash stops counting as busy.
    readonly property bool screensaverInhibited: _browserDialogs.some(function(entry) {
        return entry.dialog.inhibitScreensaver === true
    })

    function registerBrowserDialog(dialog: var, dismissible: bool,
                                   dirty: bool, dismiss: var): void {
        var next = _browserDialogs.filter(function(entry) { return entry.dialog !== dialog })
        next.push({dialog: dialog, dismissible: dismissible, dirty: dirty, dismiss: dismiss})
        _browserDialogs = next
        updateBrowserDialogDraftsDirty()
    }

    function updateBrowserDialog(dialog: var, dismissible: bool, dirty: bool): void {
        var next = _browserDialogs.slice()
        for (let i = 0; i < next.length; ++i) {
            if (next[i].dialog === dialog) {
                next[i] = Object.assign({}, next[i], {dismissible: dismissible, dirty: dirty})
                _browserDialogs = next
                updateBrowserDialogDraftsDirty()
                return
            }
        }
    }

    function unregisterBrowserDialog(dialog: var): void {
        var next = _browserDialogs.filter(function(entry) { return entry.dialog !== dialog })
        if (next.length === _browserDialogs.length)
            return
        _browserDialogs = next
        updateBrowserDialogDraftsDirty()
    }

    function updateBrowserDialogDraftsDirty(): void {
        browserDialogDraftsDirty = _browserDialogs.some(function(entry) { return entry.dirty })
    }

    // True whenever a modal owns Back, including a non-dismissible one, which
    // simply stays on top.
    function consumeBrowserBack(): bool {
        if (_browserDialogs.length === 0)
            return false
        const top = _browserDialogs[_browserDialogs.length - 1]
        if (top.dismissible)
            top.dismiss()
        return true
    }

    // "manual", "weight", "machine", or "".
    property string stopReason: ""

    // An americano or long black with the cup view: the Espresso page shows both
    // steps (recipe-drink-sequence). Every page-for-phase decision passes this.
    readonly property bool drinkInCupView: MachineControlService.drinkSequenceActive
        && RecipeContext.preferences.espressoExtractionView === "cupFill"

    // Set by FlushPage's back-arrow / STOP handlers to suppress the 1.5 s "Flush
    // Complete" overlay. Cleared on the next Idle/Ready transition.
    property bool userExitedFlush: false

    // Development toggle: operation pages show their live view without a machine.
    property bool debugLiveView: false

    // A scale dialog wanted to open under the screensaver; held until wake.
    property bool scaleDialogDeferred: false

    // Open Brew Settings once the stack is back (an auto-favorite loaded with "open brew settings").
    property bool pendingBrewDialog: false

    // Published by SharedAppNavigation for widgets outside the page stack (the status bar), which
    // cannot find the page through their parent chain. Null before the first page.
    property Item currentPage: null

    // ---- Navigation ----------------------------------------------------------
    // Emitted by a page, handled by its local shell.

    signal backRequested()
    // A page's async leave guard declined the browser's pending route change.
    // Native navigation ignores it.
    signal browserBackCancelled()
    signal idleFromScreensaverRequested()
    signal profileEditorRequested()
    signal profileDraftEditorRequested(string filename, string editorType)
    signal newProfileDraftRequested(string editorType, string title)
    signal profileSelectorRequested()
    signal profileImportRequested()
    signal visualizerBrowserRequested()
    signal descalingRequested()
    signal transportRequested()
    signal pistonPurgeRequested()
    // sensor indexes the SensorCalibration table.
    signal sensorCalibrationRequested(int sensor)
    signal brewSettingsRequested()
    // A quit that asks first: Sleep's long-press with "Ask before quitting" on.
    signal quitRequested()
    // Browser shells ignore it.
    signal immediateQuitRequested()

    // One signal per destination, not a generic `pageRequested(url, props)`: a string
    // page name is checked by nothing. main.qml's handler names are not checked either (a
    // Connections function matching no signal only warns at runtime,
    // qqmlconnections.cpp:443), so tst_customwidgethtml pairs every signal with a handler.
    // They carry INTENT, not policy (QML_NAVIGATION.md).
    signal espressoRequested()
    signal steamRequested()
    signal steamSettingRequested(string title)
    signal operationSettingRequested(string route)
    signal brewSettingRequested(string title)
    signal autoFavoritesSettingsRequested()
    signal hotWaterRequested()
    signal flushRequested()
    signal settingsRequested(string tabId)
    signal dflowEditorRequested()
    signal recipesRequested()
    // options carries the wizard's own properties: promoteShotId, editRecipeId, prefill.
    signal recipeWizardRequested(string mode, var options)
    signal shotHistoryRequested(var filter)
    signal shotDetailRequested(int shotId, var shotIds)
    signal shotComparisonRequested()
    signal postShotReviewRequested(int shotId, bool autoClose)
    signal profileInfoRequested(string profileFilename, string profileName)
    signal beanInfoRequested()
    signal equipmentRequested()
    signal autoFavoritesRequested()
    signal autoFavoriteInfoRequested(var options)
    signal visualizerMultiImportRequested()
    signal flowCalibrationRequested()
    signal scaleCalibrationRequested()
    signal aiSettingsRequested()
    signal stringBrowserRequested()
    signal addLanguageRequested()

    // A pop, or home when nothing is underneath.
    signal dismissRequested()

    // ---- Operation-completion handshake --------------------------------------
    // A dialog over a finishing operation suspends the "complete" overlay and
    // releases it on close. Always pair them, or the suppression latches and every
    // later operation is silent.

    signal completionSuspendRequested()
    signal completionFinishRequested()
}
