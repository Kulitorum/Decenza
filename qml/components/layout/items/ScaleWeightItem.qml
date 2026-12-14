import QtQuick
import QtQuick.Layouts
import Decenza

LayoutWidgetItem {
    id: root

    // composable-brew-bar: "" / "gross", "netBeans", "netMilk", "contextAware"
    // (net milk while steaming, else net beans), "expectedYield" (the stop-at-weight target).
    readonly property string dataMode: (modelData && modelData.dataMode) ? modelData.dataMode : ""

    // A derived value, not a measurement: needs no scale, no warning, no flow-scale "~".
    readonly property bool isComputedMode: dataMode === "expectedYield"

    // composable-status-bar: "text" (dot + value) or "icon".
    readonly property string displayMode: (modelData && modelData.displayMode) ? modelData.displayMode : "text"

    readonly property bool showRatio: (modelData && modelData.showRatio !== undefined) ? modelData.showRatio : true

    function _pitcherWeight() {
        var p = SteamService.getSteamPitcherPreset(SteamService.state.selectedSteamPitcher)
        return (p && !p.disabled) ? (p.pitcherWeightG ?? 0) : 0
    }

    function displayedWeight() {
        var w = MachineState.scaleWeight
        if (root.dataMode === "netBeans")
            return Math.max(0, w - RecipeContext.preferences.doseCupTareWeight)
        if (root.dataMode === "netMilk")
            return Math.max(0, SteamLabels.milkScaleLoad() - root._pitcherWeight())
        if (root.dataMode === "contextAware") {
            let steaming = MachineState.phase === MachineState.Phase.Steaming
            return Math.max(0, w - (steaming ? root._pitcherWeight() : RecipeContext.preferences.doseCupTareWeight))
        }
        if (root.dataMode === "expectedYield")
            return ProfileManager.targetWeight
        return w
    }

    property bool isFlowScale: ScaleDevice && ScaleDevice.isFlowScale
    property bool scaleConnected: ScaleDevice && ScaleDevice.connected
    property bool accessibilityEnabled: typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled

    // A connected USB scale (none on iOS) counts as a real scale.
    property bool showScaleWarning: !root.isComputedMode
        && (!root.scaleConnected || root.isFlowScale)
        && (BLEManager.scaleConnectionFailed || Settings.primaryScaleAddress !== "")
        && (Qt.platform.os === "ios" || !UsbScaleManager.scaleConnected)

    // targetWeight == 0 is the profile's "stop-at-weight off" sentinel, so a computed
    // mode shows "--" then, not a fake "0.0 g".
    readonly property bool showValue: !root.showScaleWarning
        && (root.isComputedMode ? ProfileManager.targetWeight > 0 : root.scaleConnected)

    implicitWidth: isCompact ? compactContent.implicitWidth : fullContent.implicitWidth
    implicitHeight: isCompact ? compactContent.implicitHeight : fullContent.implicitHeight

    readonly property string _accessibleName: {
        if (root.showScaleWarning)
            return BLEManager.scaleConnectionFailed
                ? TranslationManager.translate("statusbar.scale_not_found_tap", "Scale not found. Tap to scan")
                : TranslationManager.translate("statusbar.scale_connecting", "Scale connecting")
        if (root.isComputedMode)
            return TranslationManager.translate("idle.label.expectedOutput", "Expected output") + ": "
                   + (root.showValue ? root.weightText() : "--")
        if (root.scaleConnected)
            return TranslationManager.translate("idle.accessible.scale.weight", "Scale weight:") + " " + root.weightText() + ". " + TranslationManager.translate("idle.accessible.scale.tare", "Tap to tare")
        return TranslationManager.translate("idle.accessible.scale.none", "No scale connected")
    }

    // Re-read the value while TalkBack sits on it (LiveAnnouncer).
    onActiveFocusChanged: LiveAnnouncer.readoutFocusChanged(root)
    Accessible.role: Accessible.Button
    Accessible.name: root._accessibleName
    // Long-press exists only in compact mode, and only with accessibility enabled.
    Accessible.description: root.isCompact && root.scaleConnected
        ? TranslationManager.translate("idle.accessible.scale.hint", "Long-press for brew settings.")
        : ""
    Accessible.focusable: true
    Accessible.onPressAction: {
        if (root.showScaleWarning)
            HomePresetActions.scanForDevices()
        else if (root.isComputedMode)
            AppShell.brewSettingsRequested()
        else if (root.scaleConnected)
            SteamService.request("tare", {}, SteamService.state.controlContextId)
    }

    readonly property string colorChoice: (modelData && modelData.color) ? modelData.color : "default"

    function scaleColor(pressed) {
        var natural
        if (pressed) natural = Theme.accentColor
        else if (ProfileManager.brewByRatioActive) natural = Theme.weightColor
        else if (root.isFlowScale) natural = Theme.textSecondaryColor
        else natural = Theme.weightColor
        return WidgetColor.resolve(root.colorChoice, natural)
    }

    function weightText() {
        var weight = root.displayedWeight().toFixed(1)
        var suffix = (root.isFlowScale && !root.isComputedMode) ? "g~" : "g"
        if (root.showRatio && ProfileManager.brewByRatioActive) {
            return weight + suffix + " 1:" + ProfileManager.brewByRatio.toFixed(1)
        }
        return weight + suffix
    }

    // --- COMPACT MODE ---
    Item {
        id: compactContent
        visible: root.isCompact
        anchors.fill: parent
        implicitWidth: compactWarning.visible ? compactWarning.width : compactScaleRow.implicitWidth
        implicitHeight: compactWarning.visible ? compactWarning.implicitHeight : compactScaleRow.implicitHeight

        Rectangle {
            id: compactWarning
            visible: root.showScaleWarning
            Accessible.ignored: true
            anchors.centerIn: parent
            width: compactWarningRow.implicitWidth + Theme.spacingMedium
            height: Theme.touchTargetMin
            color: BLEManager.scaleConnectionFailed ? Theme.errorColor : "transparent"
            radius: Theme.scaled(4)

            Row {
                id: compactWarningRow
                anchors.centerIn: parent
                spacing: Theme.spacingSmall

                Tr {
                    key: "statusbar.scale_not_found"
                    fallback: "Scale not found"
                    visible: BLEManager.scaleConnectionFailed
                    color: Theme.primaryContrastColor
                    font: Theme.bodyFont
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }

                Tr {
                    key: "statusbar.scale_ellipsis"
                    fallback: "Scale..."
                    visible: !BLEManager.scaleConnectionFailed
                    color: Theme.textSecondaryColor
                    font: Theme.bodyFont
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.ignored: true
                }
            }

            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: HomePresetActions.scanForDevices()
            }
        }

        Row {
            id: compactScaleRow
            anchors.centerIn: parent
            spacing: Theme.spacingSmall
            visible: root.showValue

            ThemedIcon {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.displayMode === "icon"
                source: "qrc:/icons/scale.svg"
                iconSize: Theme.scaled(18)
                color: root.scaleColor(scaleMouseArea.pressed)
            }

            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                visible: root.displayMode !== "icon"
                width: Theme.scaled(8)
                height: Theme.scaled(8)
                radius: Theme.scaled(4)
                color: root.scaleColor(scaleMouseArea.pressed)
            }

            Text {
                text: root.weightText()
                color: root.scaleColor(scaleMouseArea.pressed)
                font: Theme.bodyFont
                Accessible.ignored: true
            }
        }

        Text {
            anchors.centerIn: parent
            visible: !root.showValue && !root.showScaleWarning && !root.isFlowScale
            text: "--"
            color: Theme.textSecondaryColor
            font: Theme.bodyFont
            Accessible.ignored: true
        }

        MouseArea {
            id: scaleMouseArea
            anchors.fill: parent
            anchors.margins: -Theme.spacingSmall
            visible: root.showValue
            cursorShape: Qt.PointingHandCursor

            property int tapCount: 0
            property var lastTapTime: 0
            property bool longPressTriggered: false

            onPressed: {
                longPressTriggered = false
                if (root.accessibilityEnabled && !MachineState.isFlowing) {
                    longPressTimer.start()
                }
            }

            onReleased: {
                longPressTimer.stop()
                if (longPressTriggered) {
                    longPressTriggered = false
                    return
                }
            }

            onCanceled: {
                longPressTimer.stop()
                longPressTriggered = false
            }

            onClicked: {
                if (longPressTriggered) return

                // Taring a computed target would no-op or mark a phantom tare complete.
                if (root.isComputedMode) {
                    AppShell.brewSettingsRequested()
                    return
                }

                if (MachineState.isFlowing) {
                    SteamService.request("tare", {}, SteamService.state.controlContextId)
                    return
                }

                var now = Date.now()
                var timeSinceLast = now - lastTapTime

                if (timeSinceLast < 300) {
                    tapCount++
                } else {
                    tapCount = 1
                }
                lastTapTime = now

                if (tapCount >= 2) {
                    tapCount = 0
                    singleTapTimer.stop()
                    AppShell.brewSettingsRequested()
                } else {
                    singleTapTimer.restart()
                }
            }
        }

        Timer {
            id: longPressTimer
            interval: 600
            onTriggered: {
                scaleMouseArea.longPressTriggered = true
                AppShell.brewSettingsRequested()
            }
        }

        Timer {
            id: singleTapTimer
            interval: 300
            onTriggered: {
                if (scaleMouseArea.tapCount === 1) {
                    SteamService.request("tare", {}, SteamService.state.controlContextId)
                }
                scaleMouseArea.tapCount = 0
            }
        }
    }

    // --- FULL MODE ---
    Item {
        id: fullContent
        visible: !root.isCompact
        anchors.fill: parent
        implicitWidth: fullColumn.implicitWidth
        implicitHeight: fullColumn.implicitHeight

        ColumnLayout {
            id: fullColumn
            anchors.centerIn: parent
            spacing: Theme.spacingSmall

            ThemedIcon {
                Layout.alignment: Qt.AlignHCenter
                visible: root.displayMode === "icon"
                source: "qrc:/icons/scale.svg"
                iconSize: Theme.scaled(26)
                color: root.scaleColor(fullTapArea.pressed)
            }

            Text {
                Layout.alignment: Qt.AlignHCenter
                visible: root.showValue
                text: root.weightText()
                color: root.scaleColor(fullTapArea.pressed)
                font: Theme.valueFont
                Accessible.ignored: true
            }

            Text {
                Layout.alignment: Qt.AlignHCenter
                visible: !root.showValue && !root.showScaleWarning
                text: "--"
                color: Theme.textSecondaryColor
                font: Theme.valueFont
                Accessible.ignored: true
            }

            Tr {
                Layout.alignment: Qt.AlignHCenter
                visible: root.showScaleWarning && BLEManager.scaleConnectionFailed
                key: "statusbar.scale_not_found_tap"
                fallback: "Scale not found. Tap to scan"
                color: Theme.errorColor
                font: Theme.labelFont
                Accessible.ignored: true
            }

            Tr {
                Layout.alignment: Qt.AlignHCenter
                visible: root.showScaleWarning && !BLEManager.scaleConnectionFailed
                key: "statusbar.scale_ellipsis"
                fallback: "Scale..."
                color: Theme.textSecondaryColor
                font: Theme.labelFont
                Accessible.ignored: true
            }

            Text {
                Layout.alignment: Qt.AlignHCenter
                text: root.isComputedMode
                      ? TranslationManager.translate("idle.label.expectedOutput", "Expected output")
                      : TranslationManager.translate("idle.label.scaleweight", "Scale Weight")
                color: Theme.textSecondaryColor
                font: Theme.labelFont
                Accessible.ignored: true
            }
        }

        MouseArea {
            id: fullTapArea
            anchors.fill: parent
            cursorShape: (root.showScaleWarning || root.isComputedMode) ? Qt.PointingHandCursor : Qt.ArrowCursor
            onClicked: {
                if (root.showScaleWarning)
                    HomePresetActions.scanForDevices()
                else if (root.isComputedMode)
                    AppShell.brewSettingsRequested()
                else if (root.scaleConnected)
                    SteamService.request("tare", {}, SteamService.state.controlContextId)
            }
        }
    }
}
