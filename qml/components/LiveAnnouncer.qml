pragma Singleton
import QtQuick
import Decenza

// The one voice for values that change while the user listens. It has two
// sources and only one speaks at a time, so a value is never said twice:
//
//  1. The readout TalkBack has focused, re-read when its Accessible.name changes.
//     Qt did this itself until 6.12.1 (QTBUG-152907). TalkBack focus reaches QML
//     as activeFocus: Qt answers TalkBack's focus action with forceActiveFocus()
//     (qtdeclarative qaccessiblequickitem.cpp:556) for every focusable or
//     text-role item (:452). A readout opts in with
//     `onActiveFocusChanged: LiveAnnouncer.readoutFocusChanged(root)`.
//  2. A running LiveOperation: its summary every extractionAnnouncementInterval
//     seconds and its weight every 10 g (Extraction announcements). Silent while
//     a readout is focused.
QtObject {
    id: announcer

    property Item readout: null
    property LiveOperation operation: null
    property string _spokenReadoutText: ""
    property real _milestoneWeight: 0
    property int _ticksSinceSummary: 0

    // Android only: the regression is in Qt's Android bridge.
    readonly property bool readoutLive: Qt.platform.os === "android"
        && announcer.readout !== null && announcer.readout.activeFocus
    readonly property bool _extractionOn: AccessibilityManager.enabled
        && AccessibilityManager.extractionAnnouncementsEnabled
    readonly property bool _timed: AccessibilityManager.extractionAnnouncementMode === "timed"
        || AccessibilityManager.extractionAnnouncementMode === "both"
    readonly property bool _milestones: AccessibilityManager.extractionAnnouncementMode === "milestones_only"
        || AccessibilityManager.extractionAnnouncementMode === "both"

    function readoutFocusChanged(item: Item): void {
        if (item.activeFocus) {
            announcer.readout = item
            // TalkBack reads the value itself on focus.
            announcer._spokenReadoutText = item.Accessible.name
        } else if (announcer.readout === item) {
            announcer.readout = null
        }
    }

    function operationActiveChanged(op: LiveOperation): void {
        if (op.active) {
            announcer.operation = op
            announcer._milestoneWeight = 0
            announcer._ticksSinceSummary = 0
        } else if (announcer.operation === op) {
            announcer.operation = null
        }
    }

    function _onTick(): void {
        if (announcer.readoutLive) {
            const text = announcer.readout.Accessible.name
            if (text !== announcer._spokenReadoutText) {
                announcer._spokenReadoutText = text
                // Straight to the screen reader, as Qt did: not gated on Decenza's
                // own Accessibility switch, and never spoken by its TTS.
                announcer.readout.Accessible.announce(text)
            }
            return
        }
        // The interval counts from when there is something to say (preinfusion,
        // not preheating), so the first summary comes a full interval in.
        if (announcer.operation === null || announcer.operation.summary === "") {
            announcer._ticksSinceSummary = 0
            return
        }
        if (++announcer._ticksSinceSummary < AccessibilityManager.extractionAnnouncementInterval)
            return
        announcer._ticksSinceSummary = 0
        AccessibilityManager.announce(announcer.operation.summary)
    }

    function _onWeightChanged(): void {
        // Track milestones even while silent, so leaving a focused readout or
        // turning announcements on never speaks a stale catch-up value.
        const w = announcer.operation.weight
        if (w < 1) {  // tared
            announcer._milestoneWeight = 0
            return
        }
        if (Math.floor(w / 10) <= Math.floor(announcer._milestoneWeight / 10))
            return
        announcer._milestoneWeight = w
        if (!announcer.readoutLive && announcer._extractionOn && announcer._milestones)
            AccessibilityManager.announce(Math.floor(w) + " "
                + TranslationManager.translate("espresso.accessibility.grams", "grams"))
    }

    property Timer _tick: Timer {
        interval: 1000
        repeat: true
        running: announcer.readoutLive
            || (announcer.operation !== null && announcer._extractionOn && announcer._timed)
        onTriggered: announcer._onTick()
    }

    property Connections _weightWatch: Connections {
        target: announcer.operation
        function onWeightChanged() { announcer._onWeightChanged() }
    }
}
