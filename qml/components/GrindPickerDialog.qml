// The wheel-row Component reads `root` and `rpmTumbler`; its delegate declares
// both injected roles required, so Bound cannot break role injection.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

// Grind/RPM value picker (replace-grind-inputs-with-picker), opened by
// GrindField. Two modes over the same pending value:
//
//   WHEELS (default) — Tumblers fed by the host's GrindRowSource, fine -> coarse
//                      top to bottom.
//   TEXT             — two fields in the same slots. Grind is free text (notation
//                      is opaque: "C4", "3+2", "medium-fine"); RPM digits only.
//                      Switching back re-seeds the wheels centred on the typed
//                      value. Opens directly here when the wheel would offer
//                      fewer than two rows (the create-a-bag / recipe path).
//
// Done is the only commit path. In text mode an empty grind or RPM at Done is
// an explicit clear, and every host applies it.
DecenzaDialog {
    id: root
    parent: Overlay.overlay
    // Explicit x/y because a Popup's anchors group has only centerIn (assigning
    // verticalCenterOffset is a runtime load error qmlcachegen does not catch),
    // and the dialog must rise in mobile text entry so the soft keyboard does
    // not bury Done.
    x: parent ? (parent.width - width) / 2 : 0
    y: parent ? (root._mobileTyping ? Theme.scaled(12)
                                    : (parent.height - height) / 2) : 0
    width: Math.min(root._hasRpm ? Theme.scaled(420) : Theme.scaled(280),
                    parent ? parent.width * 0.95 : Theme.scaled(280))
    height: Math.min(Theme.scaled(480), parent ? parent.height * 0.92 : Theme.scaled(480))
    modal: true
    // A stray tap must not discard a half-made change.
    closePolicy: Popup.NoAutoClose
    padding: 0

    // GrindRowSource for the grinder that OWNS the value — required.
    property var rowSource: null
    property string currentGrind: ""
    property int currentRpm: 0

    // Pending state; nothing applies until Done.
    property bool textMode: false
    property string _pendingGrind: ""
    property string _pendingRpm: ""   // text form; "" = unset
    // Whether the user engaged the RPM half; gates the wheel commit in
    // _applyAndClose. Two signals, so a miss in either is still caught:
    //   _rpmTouched   — a user drag/flick (Tumbler.moving is user-driven only)
    //                   or an RPM text edit.
    //   _rpmSnapIndex — the row WE snapped to; a currentIndex that differs means
    //                   the user moved it by any means, keyboard included.
    //                   (Tumbler has no `moved` signal; onMoved is a runtime
    //                   load error qmlcachegen does not catch.)
    property bool _rpmTouched: false
    property int _rpmSnapIndex: -1

    // True exactly when Done will NOT write an RPM (wheel parked on the
    // synthetic anchor). The centred row then must not wear the accent styling
    // that means "this is what Done commits". Mirrors the gate in _applyAndClose.
    readonly property bool _rpmPlaceholder:
        root._hasRpm && root.currentRpm <= 0 && !root._rpmTouched
        && (root._rpmSnapIndex < 0 || rpmTumbler.currentIndex === root._rpmSnapIndex)

    readonly property bool _hasRpm: rowSource ? rowSource.rpmCapable : false
    readonly property bool _mobileTyping:
        (Qt.platform.os === "android" || Qt.platform.os === "ios")
        && root.textMode && (grindText.activeFocus || rpmText.activeFocus)

    // Wheel candidates, rebuilt as an explicit SNAPSHOT (open, text->wheel)
    // rather than a binding: a binding regenerates the model under the open
    // Tumbler when its inputs move, resetting the view and animating hundreds
    // of rows. Every rebuild is followed by a non-animated snap (_centerWheels).
    property var _grindRows: []
    property var _rpmRows: []
    property bool _rowsLoading: false
    property string _snapshotRequestId: ""

    // Strings travel verbatim; "" is an explicit clear.
    signal grindPicked(string value)
    signal rpmPicked(string value)
    // For hosts that persist both values under one revision. The rpm key is
    // omitted when its wheel is only parked on the neutral anchor.
    signal dialInPicked(var fields)

    function _rebuildRows() {
        if (!root.rowSource) {
            root._rowsLoading = false
            root._grindRows = []
            root._rpmRows = []
            root.textMode = true
            return
        }
        root._rowsLoading = true
        root._snapshotRequestId = RecipeContext.newRequestId()
        root.rowSource.requestSnapshot(root._snapshotRequestId, root._pendingGrind,
                                       parseInt(root._pendingRpm) || 0)
    }

    Connections {
        target: root.rowSource
        function onSnapshotReady(requestId, success, reason, grindRows, rpmRows) {
            if (requestId !== root._snapshotRequestId)
                return
            root._rowsLoading = false
            root._grindRows = grindRows
            root._rpmRows = rpmRows
            // A history read failure leaves free-text entry available.
            root.textMode = !success || root._grindRows.length < 2
            grindText.text = root._pendingGrind
            rpmText.text = root._pendingRpm
            if (!root.textMode)
                Qt.callLater(root._centerWheels)
            else if (root.visible)
                grindText.forceActiveFocus()
        }
    }

    function _currentIndex(rows) {
        for (let i = 0; i < rows.length; i++)
            if (rows[i].isCurrent === true)
                return i
        return -1
    }

    // tumbler.contentItem is NOT the ListView, despite the documented shape of
    // a non-wrap Tumbler: in Qt 6 it is a private TumblerView wrapper with none
    // of the view API (contentY=undefined), so calls aimed at it are silent
    // no-ops. The ListView is a child of that wrapper; find it by duck-typing.
    function _view(tumbler) {
        var ci = tumbler.contentItem
        if (!ci)
            return null
        if (ci.positionViewAtIndex !== undefined)
            return ci
        for (let i = 0; i < ci.children.length; ++i)
            if (ci.children[i].positionViewAtIndex !== undefined)
                return ci.children[i]
        return null
    }

    // Screen-reader swipe up/down on a wheel: the one-row move a sighted user
    // gets by tapping. QQuickTumbler implements no accessibility at all
    // (QTBUG-124263), so without these the hand-set Slider role is read-only.
    function _nudge(tumbler: Tumbler, delta: int): void {
        tumbler.currentIndex = Math.max(0, Math.min(tumbler.count - 1, tumbler.currentIndex + delta))
    }

    function _snapTo(tumbler: Tumbler, index: int): void {
        // An empty wheel has nothing to snap to (assigning would force -1).
        if (tumbler.count <= 0)
            return
        if (index < 0)
            index = 0
        // Kill the highlight animation BEFORE moving: a programmatic index
        // change is a highlight move at ListView's default 400 px/s, so jumping
        // hundreds of rows animates for minutes. User flicks are Flickable
        // physics and are unaffected.
        var lv = root._view(tumbler)
        if (!lv) {
            // Without the view the wheel animates for minutes (~801 rows at
            // 400 px/s); this line ties that regression to a Qt upgrade.
            WebDebugLogger.warn("App", "GrindPickerDialog", ["Tumbler internal view not found —"
                         + " snap disabled, wheel will animate (Qt internals changed?)"].map(String).join(" "))
        }
        if (lv) {
            if (lv.highlightMoveDuration !== undefined)
                lv.highlightMoveDuration = 0
            if (lv.highlightMoveVelocity !== undefined)
                lv.highlightMoveVelocity = -1
        }
        // Position FIRST, then set currentIndex: the other order starts the
        // highlight animation toward a far row, and StrictlyEnforceRange then
        // fights the reposition. Positioned first, the assignment is a
        // zero-distance move.
        //
        // The assignment cost 629-643 ms on a Samsung SM-X210 against 16 ms for
        // the traversal, building ~197 zero-height rows (see wheelDelegate's
        // implicitHeight); with rows sized, a Qt-only repro builds one. Not yet
        // re-timed on the tablet.
        if (lv)
            lv.positionViewAtIndex(index, ListView.Center)
        tumbler.currentIndex = index
        if (lv)
            lv.positionViewAtIndex(index, ListView.Center)
    }

    // An unset RPM centres on the anchor row, found by value: the window clamps
    // at zero, so the middle row is not the anchor.
    function _centerWheels() {
        var gi = root._currentIndex(root._grindRows)
        root._snapTo(grindTumbler, gi >= 0 ? gi : Math.floor(root._grindRows.length / 2))
        var ri = root._currentIndex(root._rpmRows)
        if (ri < 0 && root.rowSource) {
            let anchor = String(root.rowSource.rpmDefaultAnchor)
            for (let i = 0; i < root._rpmRows.length; i++)
                if (root._rpmRows[i].value === anchor) { ri = i; break }
        }
        const rpmIndex = ri >= 0 ? ri : Math.floor(root._rpmRows.length / 2)
        root._snapTo(rpmTumbler, rpmIndex)
        root._rpmSnapIndex = rpmTumbler.count > 0 ? rpmIndex : -1
    }

    // Setup runs before the dialog is visible so the first frame already sits
    // on the current value. onOpened repeats the idempotent snap in case the
    // ListView finished layout only after showing.
    onAboutToShow: {
        root._rpmTouched = false
        root._rpmSnapIndex = -1
        root._pendingGrind = root.currentGrind
        root._pendingRpm = root.currentRpm > 0 ? String(root.currentRpm) : ""
        root._rebuildRows()
        grindText.text = root._pendingGrind
        rpmText.text = root._pendingRpm
    }
    onOpened: {
        if (root._rowsLoading)
            return
        if (root.textMode)
            grindText.forceActiveFocus()
        else
            root._centerWheels()
    }

    function _toggleMode() {
        if (root._rowsLoading)
            return
        if (root.textMode) {
            Keyboard.commit()
            root._pendingGrind = grindText.text.trim()
            root._pendingRpm = rpmText.text.trim()
            Keyboard.hide()
            root._rebuildRows()
        } else {
            if (root._grindRows.length > 0 && grindTumbler.currentIndex >= 0
                    && grindTumbler.currentIndex < root._grindRows.length)
                root._pendingGrind = String(root._grindRows[grindTumbler.currentIndex].value)
            if (root._hasRpm && rpmTumbler.currentIndex >= 0
                    && rpmTumbler.currentIndex < root._rpmRows.length)
                root._pendingRpm = String(root._rpmRows[rpmTumbler.currentIndex].value)
            grindText.text = root._pendingGrind
            rpmText.text = root._pendingRpm
            root.textMode = true
            grindText.forceActiveFocus()
        }
    }

    function _applyAndClose() {
        if (root._rowsLoading)
            return
        const fields = ({})
        if (root.textMode) {
            Keyboard.commit()
            fields.grindSetting = grindText.text.trim()
            if (root._hasRpm) {
                const rpmTextValue = rpmText.text.trim()
                fields.rpm = rpmTextValue.length > 0
                    ? (parseInt(rpmTextValue, 10) || 0) : 0
            }
            root.grindPicked(fields.grindSetting)
            if (root._hasRpm)
                root.rpmPicked(rpmText.text.trim())
        } else {
            if (root._grindRows.length > 0 && grindTumbler.currentIndex >= 0
                    && grindTumbler.currentIndex < root._grindRows.length) {
                fields.grindSetting = String(root._grindRows[grindTumbler.currentIndex].value)
                root.grindPicked(fields.grindSetting)
            }
            // Commit RPM only if the record already had one or the user engaged
            // the wheel; otherwise it is parked on the synthetic anchor
            // (rpmDefaultAnchor), and committing would write an RPM that never
            // happened. Grind needs no gate: its parked value is always real
            // (the current value or one from the user's history).
            const rpmMoved = root._rpmTouched
                || (root._rpmSnapIndex >= 0 && rpmTumbler.currentIndex !== root._rpmSnapIndex)
            if (root._hasRpm && (root.currentRpm > 0 || rpmMoved)
                    && rpmTumbler.currentIndex >= 0
                    && rpmTumbler.currentIndex < root._rpmRows.length) {
                fields.rpm = Number(root._rpmRows[rpmTumbler.currentIndex].value)
                root.rpmPicked(String(root._rpmRows[rpmTumbler.currentIndex].value))
            }
        }
        if (Object.keys(fields).length > 0)
            root.dialInPicked(fields)
        Keyboard.hide()
        root.close()
    }

    background: Rectangle {
        color: Theme.dialogBackgroundColor
        radius: Theme.cardRadius
        border.width: 1
        border.color: Theme.borderColor
    }

    Component {
        id: wheelDelegate
        Item {
            id: wheelRow
            required property var modelData
            required property int index
            // Tumbler sizes its rows, except those created inside its own
            // currentIndex assignment (ignoreSignals, qquicktumbler.cpp:142,
            // :773-775). With _snapTo's highlightMoveDuration 0 and a fractional
            // row height (57.4 px on Mark's tablet) that call builds ~197 rows;
            // at height 0 they later grow under the finger and the selection
            // jumps ~197 rows (#2253, QTBUG-152903).
            implicitHeight: Tumbler.tumbler
                ? Tumbler.tumbler.availableHeight / Tumbler.tumbler.visibleItemCount : 0
            readonly property real _dist: Math.abs(Tumbler.displacement)
            readonly property bool _centered: _dist < 0.5
            readonly property bool _placeholder:
                Tumbler.tumbler === rpmTumbler && root._rpmPlaceholder
            // Tap a row to select it (#2254); a drag past the threshold cancels
            // the tap. Done's RPM gate sees the move through _rpmSnapIndex.
            TapHandler {
                onTapped: if (wheelRow.Tumbler.tumbler)
                              wheelRow.Tumbler.tumbler.currentIndex = wheelRow.index
            }
            Text {
                anchors.centerIn: parent
                text: String(wheelRow.modelData.value)
                color: (wheelRow._centered && !wheelRow._placeholder) ? Theme.primaryTextColor : Theme.textColor
                font.family: Theme.bodyFont.family
                font.pixelSize: Theme.bodyFont.pixelSize
                font.bold: wheelRow._centered && !wheelRow._placeholder
                opacity: (wheelRow._centered && wheelRow._placeholder ? 0.45 : 1.0)
                         - Math.min(0.72, wheelRow._dist * 0.36)
            }
        }
    }

    contentItem: ColumnLayout {
        spacing: Theme.spacingMedium

        // Header
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: Theme.spacingLarge
            Layout.leftMargin: Theme.spacingLarge
            Layout.rightMargin: Theme.spacingLarge
            spacing: Theme.spacingSmall

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.scaled(2)
                Text {
                    text: TranslationManager.translate("grind.picker.title", "Grind Setting")
                    color: Theme.textColor
                    font: Theme.titleFont
                }
                Text {
                    text: root.textMode
                        ? TranslationManager.translate("grind.picker.subtitleType", "Type a value, then Done")
                        : TranslationManager.translate("grind.picker.subtitle", "Spin to choose, then Done")
                    color: Theme.textSecondaryColor
                    font: Theme.labelFont
                }
            }

            // The global dismiss in main.qml sits behind the modal overlay.
            HideKeyboardButton {}

            // The icon names the destination mode.
            StyledIconButton {
                enabled: !root._rowsLoading
                icon.source: root.textMode ? "qrc:/icons/picker-wheel.svg" : "qrc:/icons/keyboard.svg"
                accessibleName: root.textMode
                    ? TranslationManager.translate("grind.picker.wheelMode", "Back to picker")
                    : TranslationManager.translate("grind.picker.keyboardMode", "Type a value")
                onClicked: root._toggleMode()
            }
        }

        // Column labels
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spacingLarge
            Layout.rightMargin: Theme.spacingLarge
            spacing: Theme.spacingMedium
            Text {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: TranslationManager.translate("grind.quickSelect.label", "Grind").toUpperCase()
                color: Theme.textColor
                font: Theme.subtitleFont
            }
            Text {
                visible: root._hasRpm
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                text: TranslationManager.translate("grind.quickSelect.rpmLabel", "RPM").toUpperCase()
                color: Theme.textColor
                font: Theme.subtitleFont
            }
        }

        Item {
            id: bodyArea
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: Theme.spacingLarge
            Layout.rightMargin: Theme.spacingLarge

            // Wheels under a shared selection band
            Item {
                anchors.fill: parent
                visible: !root.textMode

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    height: parent.height / grindTumbler.visibleItemCount
                    radius: Theme.buttonRadius
                    color: Theme.primaryColor
                    opacity: 0.14
                }

                RowLayout {
                    anchors.fill: parent
                    spacing: Theme.spacingMedium

                    Tumbler {
                        id: grindTumbler
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        model: root._grindRows
                        visibleItemCount: 5
                        wrap: false
                        delegate: wheelDelegate
                        Accessible.role: Accessible.Slider
                        Accessible.name: TranslationManager.translate("grind.quickSelect.label", "Grind")
                        Accessible.onIncreaseAction: root._nudge(grindTumbler, 1)
                        Accessible.onDecreaseAction: root._nudge(grindTumbler, -1)
                        Accessible.description: (root._grindRows.length > 0
                            && grindTumbler.currentIndex >= 0
                            && grindTumbler.currentIndex < root._grindRows.length)
                            ? String(root._grindRows[grindTumbler.currentIndex].value) : ""
                    }

                    Tumbler {
                        id: rpmTumbler
                        visible: root._hasRpm
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        model: root._rpmRows
                        visibleItemCount: 5
                        wrap: false
                        delegate: wheelDelegate
                        // Tumbler.moving is user-driven only, so the
                        // programmatic snap never sets it.
                        onMovingChanged: if (rpmTumbler.moving) root._rpmTouched = true
                        Accessible.role: Accessible.Slider
                        Accessible.name: TranslationManager.translate("grind.quickSelect.rpmLabel", "RPM")
                        Accessible.onIncreaseAction: root._nudge(rpmTumbler, 1)
                        Accessible.onDecreaseAction: root._nudge(rpmTumbler, -1)
                        Accessible.description: (root._rpmRows.length > 0
                            && rpmTumbler.currentIndex >= 0
                            && rpmTumbler.currentIndex < root._rpmRows.length)
                            ? String(root._rpmRows[rpmTumbler.currentIndex].value) : ""
                    }
                }
            }

            // Text mode. Grind is never validated: the wheel is an accelerator
            // over the text value, not a gate on it.
            RowLayout {
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.topMargin: Theme.spacingMedium
                spacing: Theme.spacingMedium
                visible: root.textMode

                StyledTextField {
                    id: grindText
                    Layout.fillWidth: true
                    horizontalAlignment: TextInput.AlignHCenter
                    accessibleName: TranslationManager.translate("grind.quickSelect.label", "Grind")
                    Keys.onReturnPressed: root._applyAndClose()
                    Keys.onEnterPressed: root._applyAndClose()
                }

                StyledTextField {
                    id: rpmText
                    visible: root._hasRpm
                    Layout.fillWidth: true
                    horizontalAlignment: TextInput.AlignHCenter
                    onTextEdited: root._rpmTouched = true
                    inputMethodHints: Qt.ImhDigitsOnly
                    validator: RegularExpressionValidator { regularExpression: /\d{0,5}/ }
                    accessibleName: TranslationManager.translate("grind.quickSelect.rpmLabel", "RPM")
                    Keys.onReturnPressed: root._applyAndClose()
                    Keys.onEnterPressed: root._applyAndClose()
                }
            }
        }

        // Footer
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spacingLarge
            Layout.rightMargin: Theme.spacingLarge
            Layout.bottomMargin: Theme.spacingLarge
            spacing: Theme.spacingMedium

            // Cancel
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(48)
                radius: Theme.buttonRadius
                color: cancelMa.pressed ? Qt.darker(Theme.surfaceColor, 1.1) : "transparent"
                border.width: 1
                border.color: Theme.borderColor
                Accessible.role: Accessible.Button
                Accessible.name: TranslationManager.translate("common.button.cancel", "Cancel")
                Accessible.focusable: true
                Accessible.onPressAction: cancelMa.clicked(null)
                Text {
                    anchors.centerIn: parent
                    text: TranslationManager.translate("common.button.cancel", "Cancel")
                    color: Theme.textColor
                    font: Theme.bodyFont
                }
                MouseArea {
                    id: cancelMa
                    anchors.fill: parent
                    onClicked: { Keyboard.hide(); root.close() }
                }
            }

            // Done
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Theme.scaled(48)
                radius: Theme.buttonRadius
                color: doneMa.pressed ? Qt.darker(Theme.primaryColor, 1.15) : Theme.primaryColor
                Accessible.role: Accessible.Button
                Accessible.name: TranslationManager.translate("common.button.done", "Done")
                Accessible.focusable: true
                Accessible.onPressAction: doneMa.clicked(null)
                Text {
                    anchors.centerIn: parent
                    text: TranslationManager.translate("common.button.done", "Done")
                    color: Theme.primaryContrastColor
                    font: Theme.bodyFont
                }
                MouseArea { id: doneMa; anchors.fill: parent; enabled: !root._rowsLoading; onClicked: root._applyAndClose() }
            }
        }
    }
}
