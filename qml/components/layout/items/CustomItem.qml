// `layer.effect` declares an inline component, so ids from this file are not statically
// resolvable inside it without this pragma. No delegates here, so no `required property`.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import Decenza

LayoutWidgetItem {
    id: root

    // %STEAM_TEMP% reads "Off" from the RESOLVED heater state, as SteamTemperatureItem
    // does, not from the measured temperature: a boiler switched off minutes ago still reads hot.
    readonly property bool _steamHeaterOff:
        typeof MainController !== "undefined" && MainController !== null && !MainController.steamHeaterOn

    readonly property string image: modelData.image || ""
    readonly property bool hasImage: image !== ""
    readonly property string content: modelData.content || (hasImage ? "" : "Text")
    readonly property string textAlign: modelData.align || "center"
    readonly property string action: modelData.action || ""
    readonly property string longPressAction: modelData.longPressAction || ""
    readonly property string doubleclickAction: modelData.doubleclickAction || ""
    readonly property string emoji: modelData.emoji || ""
    readonly property string bgColor: modelData.backgroundColor || ""
    readonly property bool hasAction: action !== "" || longPressAction !== "" || doubleclickAction !== ""
    readonly property bool hideBackground: modelData.hideBackground === true
    readonly property bool hasEmoji: emoji !== ""
    // The full rendering stacks an icon or image above the text.
    readonly property bool _stacked: hasEmoji || hasImage
    readonly property string _accessibleName: Theme.toAccessibleText(resolvedText)
        || TranslationManager.translate("customitem.image", "Image")

    // Built in LayoutActions so the dedicated action widgets share the same hint.
    readonly property string _accessibleHint: LayoutActions.gestureHint(root.modelData)

    readonly property color _themeTileColor: hasAction ? Theme.actionTileColor : Theme.surfaceColor
    readonly property color _parsedBgColor: bgColor !== "" ? bgColor
        : (zoneFillOverride.a > 0 ? zoneFillOverride : _themeTileColor)

    // Override means deviating from the ACTIVE baseline: with a recipe active that is the
    // recipe's own yield/temp, so its designed values don't light this up
    // (recipe-baseline-not-override, #1485).
    readonly property bool _isBrewSettingsWidget: action === "brewSettings"
        || longPressAction === "brewSettings" || doubleclickAction === "brewSettings"
    readonly property bool _brewOverrideActive:
        MainController.temperatureIsRealOverride || MainController.yieldIsRealOverride
    readonly property color _baseBackground:
        (_isBrewSettingsWidget && _brewOverrideActive) ? Theme.highlightColor : _parsedBgColor
    // The idle-screen action tiles compile to CustomItem too (LayoutActions.compiledTile).
    readonly property color _effectiveBackground: Theme.tileFill(_baseBackground)
    readonly property color _contentColor: hideBackground ? Theme.textColor
        : Theme.contentColorOn(_effectiveBackground, Theme.primaryContrastColor)

    // A togglePreset:<mode> tile rings while its preset row is expanded. Only compiled
    // action tiles use it: neither widget editor offers togglePreset.
    readonly property string _toggleMode:
        action.indexOf("togglePreset:") === 0 ? action.substring("togglePreset:".length) : ""
    property var idlePage: {
        var p = root.parent
        while (p) {
            if (p.objectName === "idlePage") return p
            p = p.parent
        }
        // Hosts outside IdlePage (the status bar beside the page stack in main.qml): use the
        // current page, so togglePreset works only while the home screen, and its preset row, shows.
        if (AppShell.currentPage && AppShell.currentPage.objectName === "idlePage")
            return AppShell.currentPage
        return null
    }
    readonly property bool isActive: _toggleMode !== ""
        && idlePage !== null && idlePage.activePresetFunction === _toggleMode
    // Ring must contrast with both the button fill and the page background: a darker
    // shade vanishes against a dark background, a lighter one against a light background.
    readonly property color _activeRingColor: Settings.theme.isDarkMode
        ? Qt.lighter(_effectiveBackground, 1.6) : Qt.darker(_effectiveBackground, 1.5)

    readonly property int qtAlignment: {
        switch (textAlign) {
            case "left": return Text.AlignLeft
            case "right": return Text.AlignRight
            default: return Text.AlignHCenter
        }
    }

    implicitWidth: isCompact ? compactContent.implicitWidth : fullContent.implicitWidth
    implicitHeight: isCompact ? compactContent.implicitHeight : fullContent.implicitHeight

    UiWorkProbe { id: workProbe }

    property int _refreshTick: 0

    // Reads made by the selected token helpers establish the binding dependencies.
    readonly property string resolvedText: {
        var _tick = _refreshTick
        workProbe.begin()
        return workProbe.finish(substituteVariables(content))
    }

    Timer {
        id: refreshTimer
        interval: 1000
        running: root.content.indexOf("%TIME%") >= 0 || root.content.indexOf("%DATE%") >= 0
        repeat: true
        onTriggered: root._refreshTick++
    }

    // Malformed HTML (a tag inside an attribute value) is stripped to plain text.
    function sanitizeHtml(html) {
        if (!html || html.indexOf("<") < 0) return html
        var inTag = false
        var inQuote = false
        for (let i = 0; i < html.length; i++) {
            let ch = html[i]
            if (inQuote) {
                if (ch === '"') inQuote = false
                else if (ch === '<') {
                    root._warn("Malformed HTML detected, stripping tags: " + html.substring(0, 80))
                    return html.replace(/<[^>]*>/g, "")
                }
            } else if (inTag) {
                if (ch === '"') inQuote = true
                else if (ch === '>') inTag = false
            } else {
                if (ch === '<') inTag = true
            }
        }
        return html
    }

    function substituteVariables(text) {
        if (!text) return ""
        var result = sanitizeHtml(text)
        // One pass, and a value is computed only for a token the text contains. This runs at
        // telemetry rate for a widget showing a live value; a replace() per known token cost
        // ~350 µs per evaluation on an M-series Mac debug build (#1976 profile).
        if (result.indexOf("%") < 0)
            return Theme.replaceEmojiWithImg(result, Theme.bodyFont.pixelSize, true)
        var hasDevice = typeof DE1Device !== "undefined" && DE1Device !== null
        var hasState = typeof MachineState !== "undefined" && MachineState !== null
        var hasProfiles = typeof ProfileManager !== "undefined" && ProfileManager !== null
        var hasSettings = typeof Settings !== "undefined" && Settings !== null
        var machineReady = function() { return hasState && MachineState.isReady }
        var machineOn = function() { return hasDevice && DE1Device.connected }
        var statusImg = function(connected) {
            var size = Theme.bodyFont.pixelSize
            // align="middle" centres the icon in Text.StyledText (which ignores the
            // CSS style= attribute); style keeps it centred under any RichText caller.
            return "<img src=\"" + (connected ? Theme.emojiToImage("\u2705") : "qrc:/icons/cross-filled.svg")
                + "\" width=\"" + size + "\" height=\"" + size + "\" align=\"middle\" style=\"vertical-align: middle\">"
        }
        var values = {
            TEMP: function() { return hasDevice ? Theme.cToDisplay(DE1Device.temperature).toFixed(1) : "—" },
            STEAM_TEMP: function() {
                return hasDevice ? (root._steamHeaterOff ? SteamLabels.offReadout
                                    : Theme.cToDisplay(DE1Device.steamTemperature).toFixed(0) + "\u00B0") : "—"
            },
            PRESSURE: function() { return hasDevice ? DE1Device.pressure.toFixed(1) : "—" },
            FLOW: function() { return hasDevice ? DE1Device.flow.toFixed(1) : "—" },
            WATER: function() { return hasDevice ? DE1Device.waterLevel.toFixed(0) : "—" },
            WATER_ML: function() { return hasDevice ? DE1Device.waterLevelMl.toFixed(0) : "—" },
            STATE: function() { return hasDevice ? DE1Device.stateString : "—" },
            WEIGHT: function() { return hasState ? MachineState.scaleWeight.toFixed(1) : "—" },
            SHOT_TIME: function() { return hasState ? MachineState.shotTime.toFixed(1) : "—" },
            VOLUME: function() { return hasState ? MachineState.cumulativeVolume.toFixed(0) : "—" },
            POUR_VOLUME: function() { return hasState ? MachineState.pourVolume.toFixed(0) : "—" },
            PREINFUSION_VOLUME: function() { return hasState ? MachineState.preinfusionVolume.toFixed(0) : "—" },
            TARGET_WEIGHT: function() { return hasProfiles ? ProfileManager.targetWeight.toFixed(1) : "—" },
            PROFILE: function() { return hasProfiles ? (ProfileService.currentProfileSummary.name || "—") : "—" },
            // The EFFECTIVE temp (the override, which with a recipe active is the recipe's own),
            // matching %TARGET_WEIGHT% (recipe-baseline-not-override, #1485).
            TARGET_TEMP: function() {
                return hasSettings ? Theme.cToDisplay(Settings.brew.hasTemperatureOverride
                    ? Settings.brew.temperatureOverride : ProfileManager.profileTargetTemperature).toFixed(1) : "—"
            },
            RATIO: function() { return hasProfiles ? ProfileManager.brewByRatio.toFixed(1) : "—" },
            DOSE: function() { return hasProfiles ? ProfileManager.brewByRatioDose.toFixed(1) : "—" },
            SCALE: function() { return ScaleDevice.name || "—" },
            GRIND: function() { return hasSettings && RecipeContext.preferences.dyeGrinderSetting ? RecipeContext.preferences.dyeGrinderSetting : "—" },
            RPM: function() { return hasSettings && RecipeContext.preferences.dyeGrinderRpm > 0 ? String(RecipeContext.preferences.dyeGrinderRpm) : "—" },
            GRINDER: function() { return hasSettings && RecipeContext.preferences.dyeGrinderModel ? RecipeContext.preferences.dyeGrinderModel : "—" },
            MACHINE_READY: function() {
                return machineReady() ? TranslationManager.translate("customitem.status.ready", "Ready")
                                      : TranslationManager.translate("customitem.status.notReady", "Not ready")
            },
            MACHINE_READY_COLOR: function() { return machineReady() ? Theme.successColor : Theme.errorColor },
            CONNECTED: function() {
                return machineOn() ? TranslationManager.translate("customitem.status.online", "Online")
                                   : TranslationManager.translate("customitem.status.offline", "Offline")
            },
            CONNECTED_COLOR: function() { return machineOn() ? Theme.successColor : Theme.errorColor },
            DEVICES: function() {
                if (machineOn() && ScaleDevice.connected && !ScaleDevice.isFlowScale)
                    return TranslationManager.translate("customitem.devices.machineScale", "Machine + Scale")
                if (machineOn() && ScaleDevice.isFlowScale)
                    return TranslationManager.translate("customitem.devices.machineSimScale", "Machine + Simulated Scale")
                return TranslationManager.translate("customitem.devices.machine", "Machine")
            },
            MACHINE_CONNECTED: function() { return statusImg(machineOn()) },
            SCALE_CONNECTED: function() { return statusImg(ScaleDevice.connected && !ScaleDevice.isFlowScale) },
            TIME: function() { return Theme.clockTime(new Date()) },
            DATE: function() { return Qt.formatDate(new Date(), "yyyy-MM-dd") }
        }
        result = result.replace(/%([A-Z_]+)%/g, function(token, name) {
            var value = values[name]
            return value ? value() : token
        })
        // Emoji go out as <img>: Apple Color Emoji decoding on the render thread crashes.
        // allowMarkup: user-authored templates may contain formatting.
        return Theme.replaceEmojiWithImg(result, Theme.bodyFont.pixelSize, true)
    }


    // Dispatch lives in LayoutActions so the built-in action widgets share it. "custom"
    // reserves no destination, so runGestureOrReserved just runs the stored action.
    function executeActionString(actionStr) {
        LayoutActions.execute(actionStr, { idlePage: root.idlePage })
    }

    function _runGesture(gestureKey) {
        LayoutActions.runGestureOrReserved(root.modelData, gestureKey, { idlePage: root.idlePage })
    }

    function _warn(msg) {
        WebDebugLogger.warn("App", "CustomItem", ["" + msg].map(String).join(" "))
    }

    // --- COMPACT MODE (bar rendering) ---
    Item {
        id: compactContent
        visible: root.isCompact
        anchors.fill: parent
        implicitWidth: compactRow.implicitWidth + (root.hasAction || root.bgColor !== "" ? Theme.scaled(16) : 0)
        implicitHeight: Theme.bottomBarHeight

        Rectangle {
            id: compactBgRect
            visible: !root.hideBackground && (root.hasAction || root.bgColor !== "")
            anchors.fill: parent
            anchors.topMargin: Theme.spacingSmall
            anchors.bottomMargin: Theme.spacingSmall
            color: compactTap.isPressed ? Qt.darker(root._effectiveBackground, 1.2) : root._effectiveBackground
            radius: Theme.cardRadius
            opacity: root.hasAction && typeof DE1Device !== "undefined" && DE1Device !== null && !DE1Device.guiEnabled ? 0.5 : 1.0
            // Hairline edge on a flat preset colour: the tile is a lifted shade of the colour
            // behind it and reads as a smudge on the lighter ones. Over an image the scrim shows the edge.
            border.width: root.isActive ? Theme.scaled(3) : (Theme.hasBackgroundPreset ? 1 : 0)
            border.color: root.isActive ? root._activeRingColor : Theme.borderColor
        }

        RowLayout {
            id: compactRow
            anchors.centerIn: parent
            spacing: Theme.spacingSmall

            ThemedIcon {
                visible: root.hasEmoji
                source: visible ? Theme.emojiToImage(root.emoji) : ""
                iconSize: Theme.scaled(28)
                color: compactText.color
                Layout.alignment: Qt.AlignVCenter
                Accessible.ignored: true
            }

            WidgetImage {
                visible: root.hasImage
                source: root.image
                imageHeight: Theme.bottomBarHeight - 2 * Theme.spacingSmall
                Layout.alignment: Qt.AlignVCenter
            }

            Text {
                id: compactText
                visible: text !== ""
                text: root.resolvedText
                // RichText, because the editor saves styling as CSS spans
                // (`<span style="color:…; font-size:…px">`, documentformatter.cpp:449-462) and
                // StyledText never reads a `style=` attribute: only `<font>` attributes reach
                // the character format (qquickstyledtext.cpp:450-451).
                //
                // Qt ignores BOTH `elide` and `maximumLineCount` on RichText: the rich path in
                // QQuickTextPrivate::updateSize() never reaches setupTextLayout(), the only place
                // either is read. `clip` bounds the paint; a line break grows the row.
                textFormat: Text.RichText
                clip: true
                color: compactBgRect.visible ? Theme.contentColorOn(root._effectiveBackground, Theme.textColor)
                                             : Theme.textColor
                font: Theme.bodyFont
                horizontalAlignment: root.qtAlignment
                Accessible.ignored: true
            }
        }

        AccessibleTapHandler {
            id: compactTap
            anchors.fill: parent
            accessibleName: root._accessibleName + (root.isActive ? ", " + TranslationManager.translate("accessibility.selected", "selected") : "")
            accessibleDescription: root._accessibleHint
            supportLongPress: root.longPressAction !== ""
            supportDoubleClick: LayoutActions.hasGesture(root.modelData, "doubleclickAction")
            onAccessibleClicked: root._runGesture("action")
            onAccessibleLongPressed: root._runGesture("longPressAction")
            onAccessibleDoubleClicked: root._runGesture("doubleclickAction")
        }
    }

    // --- FULL MODE (center rendering) ---
    Item {
        id: fullContent
        visible: !root.isCompact
        anchors.fill: parent
        implicitWidth: root._stacked ? Math.max(Theme.scaled(150), Math.max(emojiText.implicitWidth, fullImage.implicitWidth) + Theme.scaled(24)) : (fullText.implicitWidth + Theme.scaled(16) + (root.hasAction ? Theme.scaled(16) : 0))
        implicitHeight: root._stacked ? Theme.scaled(120) : (fullText.implicitHeight + Theme.scaled(16) + (root.hasAction ? Theme.scaled(8) : 0))

        Rectangle {
            id: fullBgRect
            visible: !root.hideBackground && (root.hasAction || root._stacked)
            anchors.fill: parent
            color: fullTap.isPressed ? Qt.darker(root._effectiveBackground, 1.2) : root._effectiveBackground
            radius: Theme.cardRadius
            opacity: root.hasAction && typeof DE1Device !== "undefined" && DE1Device !== null && !DE1Device.guiEnabled ? 0.5 : 1.0
            // Hairline edge: see the compact-mode background.
            border.width: root.isActive ? Theme.scaled(3) : (Theme.hasBackgroundPreset ? 1 : 0)
            border.color: root.isActive ? root._activeRingColor : Theme.borderColor
        }

        // Icon or image above text
        Column {
            visible: root._stacked
            anchors.centerIn: parent
            spacing: Theme.spacingSmall

            WidgetImage {
                id: fullImage
                visible: root.hasImage
                source: root.image
                imageHeight: root.resolvedText !== "" ? Theme.scaled(64) : Theme.scaled(96)
                width: Math.min(implicitWidth, fullContent.width - Theme.scaled(24))
                anchors.horizontalCenter: parent.horizontalCenter
                opacity: root.hasAction && typeof DE1Device !== "undefined" && DE1Device !== null && !DE1Device.guiEnabled ? 0.5 : 1.0
            }

            ThemedIcon {
                visible: root.hasEmoji
                source: visible ? Theme.emojiToImage(root.emoji) : ""
                iconSize: Theme.scaled(48)
                color: root._contentColor
                anchors.horizontalCenter: parent.horizontalCenter
                opacity: root.hasAction && typeof DE1Device !== "undefined" && DE1Device !== null && !DE1Device.guiEnabled ? 0.5 : 1.0
                Accessible.ignored: true
            }

            Text {
                id: emojiText
                visible: text !== ""
                text: root.resolvedText
                // RichText — see the compact-mode Text above.
                textFormat: Text.RichText
                color: root._contentColor
                font: Theme.bodyFont
                horizontalAlignment: Text.AlignHCenter
                anchors.horizontalCenter: parent.horizontalCenter
                Accessible.ignored: true
            }
        }

        Text {
            id: fullText
            visible: !root._stacked
            anchors.centerIn: parent
            width: Math.max(0, parent.width - (root.hasAction ? Theme.scaled(24) : 0))
            text: root.resolvedText
            textFormat: Text.RichText
            color: fullBgRect.visible ? root._contentColor : Theme.textColor
            font: Theme.bodyFont
            horizontalAlignment: root.qtAlignment
            wrapMode: Text.Wrap
            Accessible.ignored: true
        }

        AccessibleTapHandler {
            id: fullTap
            anchors.fill: parent
            accessibleName: root._accessibleName + (root.isActive ? ", " + TranslationManager.translate("accessibility.selected", "selected") : "")
            accessibleDescription: root._accessibleHint
            supportLongPress: root.longPressAction !== ""
            supportDoubleClick: LayoutActions.hasGesture(root.modelData, "doubleclickAction")
            onAccessibleClicked: root._runGesture("action")
            onAccessibleLongPressed: root._runGesture("longPressAction")
            onAccessibleDoubleClicked: root._runGesture("doubleclickAction")
        }

    }
}
