pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Decenza

Item {
    id: root

    property real value: 0

    // Nothing here assigns `value` (that would break the consumer's binding): an
    // adjustment emits valueModified and the consumer writes `value` back. A consumer
    // bound to non-notifying data cannot echo synchronously, so every drag step
    // overwrote the last and a drag of any length moved one step (#1894,
    // ProfileEditorPage frame fields). The widget carries the value until an echo
    // (or a clamped value) arrives in onValueChanged.
    property real _pendingValue: 0
    property bool _hasPending: false

    // For a consumer that saves to the host: bind this to "a save is in progress" and save
    // in onValueCommitted. Until the save ends the box shows and steps from the committed
    // number, and a newer commit waits, so only the latest is sent. Without it a quick tap
    // in the web client steps from a value that is about to change.
    property bool saving: false
    property bool _awaitingSave: false
    property bool _commitHeld: false
    property real _committedValue: 0
    property real _sentValue: 0

    readonly property real effectiveValue: _hasPending ? _pendingValue
                                         : _awaitingSave ? _committedValue : value

    onValueChanged: {
        // Any change but the echo of our own save means the box now shows something else
        // (another pitcher, another day), which a waiting number must not overwrite.
        if (_awaitingSave && Math.abs(value - _sentValue) < stepSize / 2)
            return
        _hasPending = false
        _awaitingSave = false
        _commitHeld = false
    }

    // Deferred: the next save sets `saving` again, which Qt refuses as a binding loop while
    // the binding that cleared it is still running (qqmlbinding.cpp:144, Qt 6.12.1).
    onSavingChanged: if (!saving) Qt.callLater(root._settleSave)

    function _settleSave() {
        if (saving)
            return
        if (_commitHeld)
            _sendCommit()
        else
            _awaitingSave = false
    }

    function _sendCommit() {
        _commitHeld = false
        _sentValue = _committedValue
        root.valueCommitted(_committedValue)
        _awaitingSave = saving
    }

    // No announce on value change: Qt already sends ValueChanged for `value`, the
    // bound starting value included (qtdeclarative/src/quick/items/qquickaccessibleattached.cpp:479,
    // helper :383-385). A second sender makes a screen reader repeat the value.

    // Called when an interaction starts or ends, and on every cancel. A cancel
    // neither commits nor rolls back: valueModified has no undo.
    function _dropPending() {
        _hasPending = false
    }

    property real from: 0
    property real to: 100
    property real stepSize: 1
    property real fineStepSize: 0  // Optional lower gear (e.g., 1 when stepSize is 10). 0 = disabled.
    // Where a TYPED 0 lands. Only the typed path needs it — every other path (+/-, drag,
    // scrubber) goes through adjustValueWithStep(), which already floors at `from`.
    property real snapZeroTo: 0
    property int decimals: stepSize >= 1 ? 0 : (stepSize >= 0.1 ? 1 : 2)
    readonly property bool hasFineGear: fineStepSize > 0 && fineStepSize < stepSize

    // Display
    property string suffix: ""
    // Optional override for value display (a unit conversion, or "off" at 0). Compute it from
    // effectiveValue: `value` is behind during a drag and while saving.
    property string displayText: ""
    property string rangeText: ""   // Optional override for range display in popup
    property string accessibleName: ""  // Optional override for accessibility announcement
    property color valueColor: Theme.textColor
    property color accentColor: Theme.primaryColor

    // When true, sizes use Theme.scaledBase() for a size consistent across pages
    property bool useBaseScale: false

    function sc(value) {
        return useBaseScale ? Theme.scaledBase(value) : Theme.scaled(value)
    }

    // Inline value text and +/- glyphs only; the popup keeps its own sizes.
    property int valueFontPixelSize: sc(16)

    // Set by valueModified, cleared by commitValue(), so a no-op interaction (+ at
    // max) fires no BLE-write commit.
    property bool _dirtySinceCommit: false

    // valueModified: every step (click, hold tick, drag step), for cheap reactions.
    // valueCommitted: once at the end of an interaction, for BLE writes and file saves.
    signal valueModified(real newValue)
    signal valueCommitted(real newValue)

    function _emitValueModified(newVal) {
        // Take the value BEFORE emitting, so an echoing consumer's write lands
        // on top of it (onValueChanged clears the flag) rather than racing it.
        _pendingValue = newVal
        _hasPending = true
        root.valueModified(newVal)
        _dirtySinceCommit = true
    }

    function commitValue() {
        if (_dirtySinceCommit) {
            _dirtySinceCommit = false
            _committedValue = root.effectiveValue
            if (saving) {
                _commitHeld = true
                _awaitingSave = true
            } else {
                _sendCommit()
            }
        }
        _dropPending()
    }

    // Keyboard focus without claiming it when the page opens.
    activeFocusOnTab: true

    Accessible.role: Accessible.Slider
    Accessible.name: (root.accessibleName ? root.accessibleName + " " : "") +
                     (root.displayText || (root.effectiveValue.toFixed(root.decimals) + root.suffix))
    Accessible.description: TranslationManager.translate("valueinput.accessibility.description", "Use plus and minus buttons to adjust. Tap center for full-screen editor. Double-tap value to type a number.")
    Accessible.focusable: true
    // Qt's default slider action writes value directly (qtdeclarative/src/quick/
    // accessible/qaccessiblequickitem.cpp:554–622,759–761); reuse request/commit.
    Accessible.onIncreaseAction: { root.adjustValue(1); root.commitValue() }
    Accessible.onDecreaseAction: { root.adjustValue(-1); root.commitValue() }

    // Release commits once per physical key lift, as the +/- buttons do.
    Keys.onUpPressed: adjustValue(1)
    Keys.onDownPressed: adjustValue(-1)
    Keys.onLeftPressed: adjustValue(-1)
    Keys.onRightPressed: adjustValue(1)

    Keys.onReturnPressed: root.openEditor()
    Keys.onEnterPressed: root.openEditor()
    Keys.onSpacePressed: root.openEditor()

    function openEditor() {
        (scrubberLoader.ensure() as DecenzaDialog)?.open()
    }

    Keys.onPressed: function(event) {
        if (event.key === Qt.Key_PageUp) {
            adjustValue(10)
            event.accepted = true
        } else if (event.key === Qt.Key_PageDown) {
            adjustValue(-10)
            event.accepted = true
        }
    }

    Keys.onReleased: function(event) {
        if (event.isAutoRepeat) return
        switch (event.key) {
            case Qt.Key_Up: case Qt.Key_Down: case Qt.Key_Left: case Qt.Key_Right:
            case Qt.Key_PageUp: case Qt.Key_PageDown:
                commitValue()
                event.accepted = true
                break
        }
    }

    onActiveFocusChanged: {
        if (activeFocus && typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
            let text = root.accessibleName || root.displayText || (root.effectiveValue.toFixed(root.decimals) + " " + root.suffix)
            AccessibilityManager.announce(text)
        }
    }

    // 56 = two 24 buttons + 2 margins and 2 spacing each side
    implicitWidth: sc(56) + textMetrics.width + sc(16)
    implicitHeight: sc(36)

    TextMetrics {
        id: textMetrics
        font.pixelSize: root.valueFontPixelSize
        font.bold: true
        text: root.displayText || (root.effectiveValue.toFixed(root.decimals) + root.suffix)
    }

    // Focus indicator
    Rectangle {
        anchors.fill: valueDisplay
        anchors.margins: -Theme.focusMargin
        visible: root.activeFocus
        color: "transparent"
        border.width: Theme.focusBorderWidth
        border.color: Theme.focusColor
        radius: valueDisplay.radius + Theme.focusMargin
        z: -1
    }

    Rectangle {
        id: valueDisplay
        anchors.fill: parent
        radius: root.sc(8)
        color: Theme.cardBackgroundColor
        border.width: 1
        border.color: Theme.textSecondaryColor

        RowLayout {
            anchors.fill: parent
            anchors.margins: root.sc(2)
            spacing: root.sc(2)

            // Minus button
            Rectangle {
                Layout.preferredWidth: root.sc(24)
                Layout.fillHeight: true
                radius: root.sc(6)
                color: minusArea.pressed ? Qt.darker(Theme.surfaceColor, 1.3) : "transparent"

                Accessible.role: Accessible.Button
                Accessible.name: TranslationManager.translate("valueinput.button.decrease", "Decrease")
                Accessible.focusable: true
                Accessible.onPressAction: minusArea.clicked(null)

                Text {
                    anchors.centerIn: parent
                    text: "\u2212"
                    font.pixelSize: root.valueFontPixelSize
                    font.bold: true
                    color: root.effectiveValue <= root.from ? Theme.textSecondaryColor : Theme.textColor
                    Accessible.ignored: true
                }

                MouseArea {
                    id: minusArea
                    anchors.fill: parent
                    // Cancel (dragged off the button) never commits the hold repeats.
                    onClicked: { root.adjustValue(-1); root.commitValue() }
                    onPressAndHold: decrementTimer.start()
                    onReleased: {
                        if (decrementTimer.running) {
                            decrementTimer.stop()
                            root.commitValue()
                        }
                    }
                    onCanceled: { decrementTimer.stop(); root._dropPending() }
                }

                Timer {
                    id: decrementTimer
                    interval: 80
                    repeat: true
                    onTriggered: root.adjustValue(-1)
                }
            }

            Item {
                id: valueContainer
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true

                Text {
                    id: valueText
                    anchors.centerIn: parent
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: root.displayText || (root.effectiveValue.toFixed(root.decimals) + root.suffix)
                    font.pixelSize: root.valueFontPixelSize
                    font.bold: true
                    color: root.valueColor
                    elide: Text.ElideRight
                }

                MouseArea {
                    id: valueDragArea
                    anchors.fill: parent
                    preventStealing: dragReady

                    property real startX: 0
                    property real startY: 0
                    property bool isDragging: false
                    // Set once horizontal movement dominates: a value drag, not a scroll.
                    property bool dragReady: false
                    // Any movement, so a swipe does not open the popup.
                    property bool hasMoved: false
                    property int currentGear: 0

                    onPressed: function(mouse) {
                        startX = mouse.x
                        startY = mouse.y
                        isDragging = false
                        dragReady = false
                        hasMoved = false
                        currentGear = 0
                        root._dropPending()

                        if (root.accessibleName && typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
                            let valueStr = root.displayText || (root.effectiveValue.toFixed(root.decimals) + " " + root.suffix.trim())
                            AccessibilityManager.announce(root.accessibleName + ": " + valueStr)
                        }
                    }

                    onPositionChanged: function(mouse) {
                        var deltaX = mouse.x - startX
                        var deltaY = mouse.y - startY

                        // Vertical-dominant movement passes through to the ScrollView
                        // (preventStealing is false until dragReady).
                        if (!dragReady) {
                            let absX = Math.abs(deltaX)
                            let absY = Math.abs(deltaY)
                            if (absX > root.sc(15) && absX > absY) {
                                dragReady = true
                                isDragging = true
                                startX = mouse.x
                                startY = mouse.y
                                return
                            } else {
                                if (absX > root.sc(5) || absY > root.sc(5)) {
                                    hasMoved = true
                                }
                                return
                            }
                        }

                        // Vertical distance from drag start selects the gear, 50 px per
                        // level: down for x10/x100, up for the fine gear.
                        var vertDist = mouse.y - startY
                        var gear
                        if (root.hasFineGear && vertDist < -root.sc(50)) {
                            gear = -1
                        } else {
                            gear = Math.min(2, Math.floor(Math.max(0, vertDist) / root.sc(50)))
                        }
                        if (gear !== currentGear) {
                            currentGear = gear
                            root.announceGearChange(gear)
                        }

                        var effectiveStep = root.gearToStep(gear)
                        var steps = Math.round(deltaX / root.sc(20))
                        if (steps !== 0) {
                            root.adjustValueWithStep(steps, effectiveStep)
                            startX = mouse.x
                            // Do NOT reset startY — it is the gear reference point
                        }
                    }

                    onReleased: {
                        // Vertical swipes leave isDragging false, hence hasMoved.
                        if (!isDragging && !hasMoved) {
                            root.openEditor()
                        }
                        // Drags owe valueCommitted too (contract from PR Kulitorum/Decenza#782).
                        if (isDragging) {
                            root.commitValue()
                        }
                        isDragging = false
                        dragReady = false
                        hasMoved = false
                    }

                    onCanceled: {
                        // Never commits, as on the +/- buttons.
                        isDragging = false
                        dragReady = false
                        hasMoved = false
                        root._dropPending()
                    }
                }

                Item {
                    id: bubbleAnchor
                    anchors.centerIn: parent
                    width: root.sc(1)
                    height: root.sc(1)
                }

                Loader {
                    id: bubbleLoader
                    active: valueDragArea.isDragging
                    sourceComponent: Item {
                        id: speechBubble
                        parent: Overlay.overlay
                        visible: valueDragArea.isDragging

                        property point anchorPos: bubbleAnchor.mapToItem(Overlay.overlay, 0, 0)
                        x: anchorPos.x - width / 2
                        y: anchorPos.y - height - root.sc(15)
                        width: bubbleRect.width
                        height: bubbleRect.height + bubbleTail.height - root.sc(3)

                        scale: valueDragArea.isDragging ? 1.0 : 0.5
                        opacity: valueDragArea.isDragging ? 1.0 : 0
                        transformOrigin: Item.Bottom
                        Behavior on scale { NumberAnimation { duration: 150; easing.type: Easing.OutBack; easing.overshoot: 2 } }
                        Behavior on opacity { NumberAnimation { duration: 100 } }

                        Rectangle {
                            id: bubbleRect
                            width: bubbleText.width + root.sc(36)
                            height: root.sc(66)
                            radius: height / 2
                            color: root.valueColor

                            // Subtle gradient shine
                            Rectangle {
                                anchors.fill: parent
                                anchors.margins: root.sc(3)
                                radius: parent.radius - root.sc(3)
                                gradient: Gradient {
                                    GradientStop { position: 0.0; color: Qt.rgba(1, 1, 1, 0.3) }
                                    GradientStop { position: 0.5; color: Qt.rgba(1, 1, 1, 0) }
                                }
                            }

                            Text {
                                id: bubbleText
                                anchors.centerIn: parent
                                text: root.displayText || (root.effectiveValue.toFixed(root.decimals) + root.suffix)
                                font.pixelSize: root.sc(30)
                                font.bold: true
                                color: Theme.contrastColorFor(root.valueColor)
                            }
                        }

                        Canvas {
                            id: bubbleTail
                            anchors.horizontalCenter: bubbleRect.horizontalCenter
                            anchors.top: bubbleRect.bottom
                            anchors.topMargin: -root.sc(3)
                            width: root.sc(30)
                            height: root.sc(21)

                            onPaint: {
                                var ctx = getContext("2d")
                                ctx.reset()
                                ctx.fillStyle = root.valueColor
                                ctx.beginPath()
                                ctx.moveTo(0, 0)
                                ctx.lineTo(width, 0)
                                ctx.lineTo(width / 2, height)
                                ctx.closePath()
                                ctx.fill()
                            }

                            Connections {
                                target: root
                                function onValueColorChanged() { bubbleTail.requestPaint() }
                            }
                            Component.onCompleted: requestPaint()
                        }
                    }
                }
            }

            // Gear selector, right of the widget while dragging
            Loader {
                active: valueDragArea.isDragging
                sourceComponent: Item {
                    parent: Overlay.overlay
                    visible: valueDragArea.isDragging

                    property point widgetPos: valueContainer.mapToItem(Overlay.overlay, valueContainer.width, valueContainer.height / 2)
                    x: widgetPos.x + root.sc(8)
                    y: widgetPos.y - height / 2
                    width: gearCol.width
                    height: gearCol.height

                    Column {
                        id: gearCol
                        spacing: root.sc(2)

                        Repeater {
                            model: root.gearLabels()
                            Text {
                                required property int index
                                required property string modelData
                                property int gear: root.labelIndexToGear(index)
                                text: modelData
                                font.pixelSize: root.sc(13)
                                font.bold: valueDragArea.currentGear === gear
                                color: valueDragArea.currentGear === gear ? Theme.primaryTextColor : Theme.textSecondaryColor
                                opacity: valueDragArea.currentGear === gear ? 1.0 : 0.35
                            }
                        }
                    }
                }
            }

            // Plus button
            Rectangle {
                Layout.preferredWidth: root.sc(24)
                Layout.fillHeight: true
                radius: root.sc(6)
                color: plusArea.pressed ? Qt.darker(Theme.surfaceColor, 1.3) : "transparent"

                Accessible.role: Accessible.Button
                Accessible.name: TranslationManager.translate("valueinput.button.increase", "Increase")
                Accessible.focusable: true
                Accessible.onPressAction: plusArea.clicked(null)

                Text {
                    anchors.centerIn: parent
                    text: "+"
                    font.pixelSize: root.valueFontPixelSize
                    font.bold: true
                    color: root.effectiveValue >= root.to ? Theme.textSecondaryColor : Theme.textColor
                    Accessible.ignored: true
                }

                MouseArea {
                    id: plusArea
                    anchors.fill: parent
                    onClicked: { root.adjustValue(1); root.commitValue() }
                    onPressAndHold: incrementTimer.start()
                    onReleased: {
                        if (incrementTimer.running) {
                            incrementTimer.stop()
                            root.commitValue()
                        }
                    }
                    onCanceled: { incrementTimer.stop(); root._dropPending() }
                }

                Timer {
                    id: incrementTimer
                    interval: 80
                    repeat: true
                    onTriggered: root.adjustValue(1)
                }
            }
        }
    }

    // Full-screen editor, built on first open rather than with every ValueInput on the page (#1976).
    OnDemandLoader {
        id: scrubberLoader
        sourceComponent: Component {
            DecenzaDialog {
                id: scrubberPopup
                parent: Overlay.overlay
                anchors.centerIn: parent
                width: parent.width
                height: parent.height
                modal: true
                dim: false
                closePolicy: Dialog.CloseOnPressOutside
                header: null
                footer: null
                padding: 0

                onOpened: {
                    root._dropPending()
                    popupContent.currentGear = 0
                    popupContent.editMode = false
                    popupValueContainer.forceActiveFocus()
                    if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
                        let announcement = root.accessibleName ? root.accessibleName + ". " : ""
                        let valueStr = root.displayText || (root.effectiveValue.toFixed(root.decimals) + " " + root.suffix.trim())
                        announcement += TranslationManager.translate("valueinput.editor.announce", "Value editor. Current value:") + " " + valueStr
                        AccessibilityManager.announce(announcement, true)
                    }
                }

                background: Rectangle {
                    color: Theme.dialogDimColor
                }

                Item {
                    id: popupContent
                    anchors.fill: parent
                    property int currentGear: 0
                    property bool editMode: false
                    // Steps in the persisted gear.
                    function adjust(steps) {
                        root.adjustValueWithStep(steps, root.gearToStep(currentGear))
                    }

                    Accessible.name: TranslationManager.translate("valueinput.editor.title", "Value editor")

                    // Tapping outside while typing commits (a common tablet "done"
                    // gesture); Escape is the discard.
                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            if (popupContent.editMode) {
                                popupTextInput.commitText()
                            } else {
                                scrubberPopup.close()
                            }
                        }
                    }

                    Rectangle {
                        id: popupControl
                        anchors.centerIn: parent
                        width: parent.width - root.sc(40)
                        height: root.sc(80)
                        radius: root.sc(16)
                        color: Theme.surfaceColor
                        border.width: 1
                        border.color: Theme.textSecondaryColor

                        RowLayout {
                            anchors.fill: parent
                            anchors.margins: root.sc(6)
                            spacing: root.sc(4)

                            // Minus button
                            Rectangle {
                                Layout.preferredWidth: root.sc(70)
                                Layout.fillHeight: true
                                radius: root.sc(12)
                                color: popupMinusArea.pressed ? Qt.darker(Theme.surfaceColor, 1.3) : "transparent"

                                Accessible.role: Accessible.Button
                                Accessible.name: TranslationManager.translate("valueinput.button.decrease", "Decrease")
                                Accessible.focusable: true
                                Accessible.onPressAction: popupMinusArea.clicked(null)

                                Text {
                                    anchors.centerIn: parent
                                    text: "\u2212"
                                    font.pixelSize: root.sc(32)
                                    font.bold: true
                                    color: root.effectiveValue <= root.from ? Theme.textSecondaryColor : Theme.textColor
                                    Accessible.ignored: true
                                }

                                MouseArea {
                                    id: popupMinusArea
                                    anchors.fill: parent
                                    onClicked: { popupContent.adjust(-1); root.commitValue() }
                                    onPressAndHold: popupDecrementTimer.start()
                                    onReleased: {
                                        if (popupDecrementTimer.running) {
                                            popupDecrementTimer.stop()
                                            root.commitValue()
                                        }
                                    }
                                    onCanceled: { popupDecrementTimer.stop(); root._dropPending() }
                                }

                                Timer {
                                    id: popupDecrementTimer
                                    interval: 80
                                    repeat: true
                                    onTriggered: popupContent.adjust(-1)
                                }
                            }

                            Item {
                                id: popupValueContainer
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                focus: !popupContent.editMode

                                Accessible.role: Accessible.Slider
                                Accessible.name: root.accessibleName || (root.displayText || (root.effectiveValue.toFixed(root.decimals) + root.suffix))
                                Accessible.description: TranslationManager.translate("valueinput.popup.hint", "Double-tap to type a number.")
                                Accessible.focusable: true

                                // Expose the authoritative value, as on the inline control.
                                readonly property real value: root.value
                                readonly property real from: root.from
                                readonly property real to: root.to
                                readonly property real stepSize: root.gearToStep(popupContent.currentGear)
                                Accessible.onIncreaseAction: { popupContent.adjust(1); root.commitValue() }
                                Accessible.onDecreaseAction: { popupContent.adjust(-1); root.commitValue() }

                                // Release commits once per key lift, as the +/- buttons do.
                                Keys.onEscapePressed: scrubberPopup.close()
                                Keys.onUpPressed: popupContent.adjust(1)
                                Keys.onDownPressed: popupContent.adjust(-1)
                                Keys.onLeftPressed: popupContent.adjust(-1)
                                Keys.onRightPressed: popupContent.adjust(1)
                                Keys.onReturnPressed: scrubberPopup.close()
                                Keys.onEnterPressed: scrubberPopup.close()
                                Keys.onReleased: function(event) {
                                    if (event.isAutoRepeat) return
                                    switch (event.key) {
                                        case Qt.Key_Up: case Qt.Key_Down: case Qt.Key_Left: case Qt.Key_Right:
                                            root.commitValue()
                                            event.accepted = true
                                            break
                                    }
                                }

                                Text {
                                    anchors.centerIn: parent
                                    visible: !popupContent.editMode
                                    text: root.displayText || (root.effectiveValue.toFixed(root.decimals) + root.suffix)
                                    font.pixelSize: root.sc(40)
                                    font.bold: true
                                    color: root.valueColor
                                }

                                TextInput {
                                    id: popupTextInput
                                    anchors.centerIn: parent
                                    width: parent.width - root.sc(12)
                                    visible: popupContent.editMode
                                    font.pixelSize: root.sc(40)
                                    font.bold: true
                                    color: root.valueColor
                                    horizontalAlignment: Text.AlignHCenter
                                    inputMethodHints: Qt.ImhFormattedNumbersOnly
                                    selectByMouse: true

                                    // Not commitValue, which would shadow root.commitValue().
                                    function commitText() {
                                        Keyboard.commit()
                                        // The editor displays ungrouped numbers. Accept either
                                        // decimal key, but never commit just a numeric prefix.
                                        const input = text.trim().replace(",", ".")
                                        let parsed = Number(input)
                                        if (/^[+-]?(?:\d+\.?\d*|\.\d+)$/.test(input) && Number.isFinite(parsed)) {
                                            if (parsed === 0 && root.snapZeroTo > 0) parsed = root.snapZeroTo
                                            parsed = Math.max(root.from, Math.min(root.to, parsed))
                                            let roundTo = root.hasFineGear ? root.fineStepSize : root.stepSize
                                            parsed = Math.round(parsed / roundTo) * roundTo
                                            if (parsed !== root.effectiveValue) {
                                                root._emitValueModified(parsed)
                                            }
                                            root.commitValue()
                                            if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
                                                AccessibilityManager.announce(root.displayText || (parsed.toFixed(root.decimals) + (root.suffix.trim() ? " " + root.suffix.trim() : "")))
                                            }
                                        }
                                        popupContent.editMode = false
                                        popupValueContainer.forceActiveFocus()
                                    }

                                    Keys.onReturnPressed: commitText()
                                    Keys.onEnterPressed: commitText()
                                    Keys.onEscapePressed: {
                                        popupContent.editMode = false
                                        popupValueContainer.forceActiveFocus()
                                    }

                                    Accessible.role: Accessible.EditableText
                                    Accessible.name: root.accessibleName || TranslationManager.translate("valueinput.editor.title", "Value editor")
                                    Accessible.description: text
                                    Accessible.focusable: true
                                }

                                // Underline cursor
                                Rectangle {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    anchors.top: popupTextInput.bottom
                                    anchors.topMargin: root.sc(2)
                                    width: popupTextInput.contentWidth + root.sc(20)
                                    height: root.sc(2)
                                    color: root.valueColor
                                    visible: popupContent.editMode
                                }

                                MouseArea {
                                    id: popupDragArea
                                    anchors.fill: parent
                                    visible: !popupContent.editMode
                                    preventStealing: isDragging

                                    property real startX: 0
                                    property real startY: 0
                                    property bool isDragging: false

                                    onPressed: function(mouse) {
                                        startX = mouse.x
                                        // Offset startY so the drag begins in the current gear.
                                        startY = mouse.y - popupContent.currentGear * root.sc(50)
                                        isDragging = false
                                        root._dropPending()

                                        if (root.accessibleName && typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
                                            let valueStr = root.displayText || (root.effectiveValue.toFixed(root.decimals) + " " + root.suffix.trim())
                                            AccessibilityManager.announce(root.accessibleName + ": " + valueStr)
                                        }
                                    }

                                    onPositionChanged: function(mouse) {
                                        var deltaX = mouse.x - startX

                                        if (!isDragging && (Math.abs(deltaX) > root.sc(5) || Math.abs(mouse.y - startY) > root.sc(5))) {
                                            isDragging = true
                                        }

                                        if (isDragging) {
                                            let vertDist = mouse.y - startY
                                            let gear
                                            if (root.hasFineGear && vertDist < -root.sc(50)) {
                                                gear = -1
                                            } else {
                                                gear = Math.min(2, Math.floor(Math.max(0, vertDist) / root.sc(50)))
                                            }
                                            if (gear !== popupContent.currentGear) {
                                                popupContent.currentGear = gear
                                                root.announceGearChange(gear)
                                            }

                                            let effectiveStep = root.gearToStep(gear)
                                            let steps = Math.round(deltaX / root.sc(20))
                                            if (steps !== 0) {
                                                root.adjustValueWithStep(steps, effectiveStep)
                                                startX = mouse.x
                                                // Do NOT reset startY — it is the gear reference point
                                            }
                                        }
                                    }

                                    onReleased: {
                                        isDragging = false
                                        // currentGear persists for +/- and later drags.
                                        root.commitValue()
                                    }

                                    onCanceled: {
                                        isDragging = false
                                        root._dropPending()
                                    }

                                    onDoubleClicked: {
                                        popupContent.editMode = true
                                        popupTextInput.text = root.effectiveValue.toFixed(root.decimals)
                                        popupTextInput.forceActiveFocus()
                                        popupTextInput.selectAll()
                                    }
                                }

                                Item {
                                    id: popupBubbleAnchor
                                    anchors.centerIn: parent
                                    width: root.sc(1)
                                    height: root.sc(1)
                                }

                                // Speech bubble
                                Loader {
                                    active: popupDragArea.pressed
                                    sourceComponent: Item {
                                        id: dragBubble

                                        parent: Overlay.overlay
                                        visible: popupDragArea.pressed

                                        property point anchorPos: popupBubbleAnchor.mapToItem(Overlay.overlay, 0, 0)
                                        x: anchorPos.x - width / 2
                                        y: anchorPos.y - height - root.sc(15)
                                        width: popupBubbleRect.width
                                        height: popupBubbleRect.height + popupBubbleTail.height - root.sc(3)

                                        scale: popupDragArea.pressed ? 1.0 : 0.5
                                        opacity: popupDragArea.pressed ? 1.0 : 0
                                        transformOrigin: Item.Bottom
                                        Behavior on scale { NumberAnimation { duration: 150; easing.type: Easing.OutBack; easing.overshoot: 2 } }
                                        Behavior on opacity { NumberAnimation { duration: 100 } }

                                        Rectangle {
                                            id: popupBubbleRect
                                            width: popupBubbleText.width + root.sc(36)
                                            height: root.sc(66)
                                            radius: height / 2
                                            color: root.valueColor

                                            Rectangle {
                                                anchors.fill: parent
                                                anchors.margins: root.sc(3)
                                                radius: parent.radius - root.sc(3)
                                                gradient: Gradient {
                                                    GradientStop { position: 0.0; color: Qt.rgba(1, 1, 1, 0.3) }
                                                    GradientStop { position: 0.5; color: Qt.rgba(1, 1, 1, 0) }
                                                }
                                            }

                                            Text {
                                                id: popupBubbleText
                                                anchors.centerIn: parent
                                                text: root.displayText || (root.effectiveValue.toFixed(root.decimals) + root.suffix)
                                                font.pixelSize: root.sc(30)
                                                font.bold: true
                                                color: Theme.contrastColorFor(root.valueColor)
                                            }
                                        }

                                        Canvas {
                                            id: popupBubbleTail
                                            anchors.horizontalCenter: popupBubbleRect.horizontalCenter
                                            anchors.top: popupBubbleRect.bottom
                                            anchors.topMargin: -root.sc(3)
                                            width: root.sc(30)
                                            height: root.sc(21)

                                            onPaint: {
                                                var ctx = getContext("2d")
                                                ctx.reset()
                                                ctx.fillStyle = root.valueColor
                                                ctx.beginPath()
                                                ctx.moveTo(0, 0)
                                                ctx.lineTo(width, 0)
                                                ctx.lineTo(width / 2, height)
                                                ctx.closePath()
                                                ctx.fill()
                                            }

                                            Component.onCompleted: requestPaint()
                                            Connections {
                                                target: root
                                                function onValueColorChanged() { popupBubbleTail.requestPaint() }
                                            }
                                        }
                                    }
                                }
                            }

                            // Plus button
                            Rectangle {
                                Layout.preferredWidth: root.sc(70)
                                Layout.fillHeight: true
                                radius: root.sc(12)
                                color: popupPlusArea.pressed ? Qt.darker(Theme.surfaceColor, 1.3) : "transparent"

                                Accessible.role: Accessible.Button
                                Accessible.name: TranslationManager.translate("valueinput.button.increase", "Increase")
                                Accessible.focusable: true
                                Accessible.onPressAction: popupPlusArea.clicked(null)

                                Text {
                                    anchors.centerIn: parent
                                    text: "+"
                                    font.pixelSize: root.sc(32)
                                    font.bold: true
                                    color: root.effectiveValue >= root.to ? Theme.textSecondaryColor : Theme.textColor
                                    Accessible.ignored: true
                                }

                                MouseArea {
                                    id: popupPlusArea
                                    anchors.fill: parent
                                    onClicked: { popupContent.adjust(1); root.commitValue() }
                                    onPressAndHold: popupIncrementTimer.start()
                                    onReleased: {
                                        if (popupIncrementTimer.running) {
                                            popupIncrementTimer.stop()
                                            root.commitValue()
                                        }
                                    }
                                    onCanceled: { popupIncrementTimer.stop(); root._dropPending() }
                                }

                                Timer {
                                    id: popupIncrementTimer
                                    interval: 80
                                    repeat: true
                                    onTriggered: popupContent.adjust(1)
                                }
                            }
                        }
                    }

                    // Gear selector, left of the control
                    Column {
                        anchors.right: popupControl.left
                        anchors.rightMargin: root.sc(12)
                        anchors.verticalCenter: popupControl.verticalCenter
                        spacing: root.sc(8)

                        Repeater {
                            model: root.gearLabels()
                            Text {
                                id: gearLabel

                                required property int index
                                required property string modelData
                                property int gear: root.labelIndexToGear(gearLabel.index)
                                text: modelData
                                font.pixelSize: root.sc(16)
                                font.bold: popupContent.currentGear === gear
                                color: popupContent.currentGear === gear ? Theme.primaryTextColor : Theme.textSecondaryColor
                                opacity: popupContent.currentGear === gear ? 1.0 : 0.35

                                Accessible.role: Accessible.Button
                                Accessible.name: modelData + " " + TranslationManager.translate("valueinput.gear.label", "step multiplier")
                                Accessible.focusable: true
                                Accessible.onPressAction: gearArea.clicked(null)

                                MouseArea {
                                    id: gearArea
                                    anchors.fill: parent
                                    anchors.margins: -root.sc(4)
                                    onClicked: {
                                        popupContent.currentGear = gearLabel.gear
                                        root.announceGearChange(gearLabel.gear)
                                    }
                                }
                            }
                        }
                    }

                    // Step size indicator
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: popupControl.y + popupControl.height + root.sc(20)
                        visible: popupDragArea.isDragging || popupContent.currentGear !== 0
                        text: {
                            var effectiveStep = root.gearToStep(popupContent.currentGear)
                            var d = Math.max(0, -Math.floor(Math.log10(effectiveStep) + 0.0001))
                            return TranslationManager.translate("valueinput.step", "step") + ": " + effectiveStep.toFixed(d)
                        }
                        font.pixelSize: root.sc(24)
                        font.bold: true
                        color: Theme.primaryTextColor
                    }

                    // Usage hint
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: popupControl.y + popupControl.height + root.sc(20)
                        visible: !popupDragArea.isDragging && popupContent.currentGear === 0 && !popupContent.editMode
                        text: TranslationManager.translate("valueinput.hint.full", "← drag  ↕ gear  ×2 type")
                        font.pixelSize: root.sc(16)
                        color: Theme.textSecondaryColor
                    }

                    // Range. sc(56) clears the step/hint text (sc(20) below, up to sc(30) tall).
                    Text {
                        anchors.top: popupControl.bottom
                        anchors.topMargin: root.sc(56)
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: root.rangeText || (root.from.toFixed(root.decimals) + root.suffix + " \u2014 " + root.to.toFixed(root.decimals) + root.suffix)
                        font: Theme.bodyFont
                        color: Theme.textSecondaryColor
                    }
                }
            }
        }
    }

    function gearToStep(gear) {
        if (gear === -1 && root.hasFineGear)
            return root.fineStepSize
        return root.stepSize * Math.pow(10, Math.max(0, gear))
    }

    function gearLabels() {
        var labels = ["×1", "×10", "×100"]
        if (root.hasFineGear) {
            let ratio = root.fineStepSize / root.stepSize
            labels.unshift("×" + ratio.toFixed(ratio < 0.1 ? 2 : 1))
        }
        return labels
    }

    // With a fine gear, label index 0 is gear -1.
    function labelIndexToGear(index) {
        return root.hasFineGear ? index - 1 : index
    }

    function announceGearChange(gear) {
        if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
            let effectiveStep = gearToStep(gear)
            let d = Math.max(0, -Math.floor(Math.log10(effectiveStep) + 0.0001))
            AccessibilityManager.announce(TranslationManager.translate("valueinput.gear.step", "Step") + " " + effectiveStep.toFixed(d))
        }
    }

    function adjustValue(steps) {
        adjustValueWithStep(steps, root.stepSize)
    }

    function adjustValueWithStep(steps, effectiveStep) {
        var newVal = root.effectiveValue + (steps * effectiveStep)
        newVal = Math.max(root.from, Math.min(root.to, newVal))
        var roundTo = root.hasFineGear ? root.fineStepSize : root.stepSize
        newVal = Math.round(newVal / roundTo) * roundTo
        if (newVal !== root.effectiveValue) {
            _emitValueModified(newVal)
            if (typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled) {
                AccessibilityManager.announce(root.displayText || (newVal.toFixed(root.decimals) + (root.suffix.trim() ? " " + root.suffix.trim() : "")))
            }
        }
    }
}
