// Delegates read this file's ids (`popup`, `planDragLayer`, `planVisualModel`); each
// declares its injected role, `modelData`, required.
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQml.Models
import Decenza
import "ShotPlanConfig.js" as ShotPlanConfig

DecenzaDialog {
    id: popup

    property string itemId: ""
    property string zoneName: ""
    property string itemType: ""
    property real clockScale: 1.0  // 0.0 = small (fit width), 1.0 = large (fit height)
    property real mapScale: 1.0    // 1.0 = standard width, 1.7 = wide
    property string mapTexture: "" // "" = use global, "dark", "bright", "satellite"
    property real shotScale: 1.0   // 1.0 = standard width, 2.5 = wide
    property bool shotShowLabels: false
    property bool shotShowPhaseLabels: true
    // Shot Plan working copy, written on Save only. Legacy shotPlanShow* booleans
    // only seed shotPlanItems (via ShotPlanConfig.itemsFor).
    property var shotPlanItems: []
    property bool shotPlanSentence: true
    property bool shotPlanStacked: false
    property bool shotPlanYieldTargetOnly: false
    property bool shotPlanShowSteamPlan: true
    readonly property bool _a11yEnabled: typeof AccessibilityManager !== "undefined" && AccessibilityManager !== null && AccessibilityManager.enabled
    // Gates the reorder commit on release and the DelegateModel rollback on cancel.
    property bool _planDragging: false
    property double editorRevision: -1
    property bool conflictNeedsReload: false
    property var _activeRecipe: ({})
    property int _requestedActiveRecipeId: -1
    property string _openedDraft: ""

    browserUnloadDirty: visible
        && (layoutWrite.busy || conflictNeedsReload || draftSnapshot() !== _openedDraft)

    readonly property var _planAvailable: {
        var avail = []
        for (let i = 0; i < ShotPlanConfig.allKeys.length; i++) {
            if (shotPlanItems.indexOf(ShotPlanConfig.allKeys[i]) === -1)
                avail.push(ShotPlanConfig.allKeys[i])
        }
        return avail
    }

    function planItemLabel(key) {
        var _ = TranslationManager.translationVersion
        switch (key) {
        // New keys so stale translations of the old combined profile/temperature
        // label can't mislabel them.
        case "profile":     return TranslationManager.translate("shotPlanEditor.itemProfile", "Profile")
        case "temperature": return TranslationManager.translate("shotPlanEditor.itemTemperature", "Temperature")
        case "roaster":     return TranslationManager.translate("shotPlanEditor.showRoaster", "Roaster")
        case "coffee":      return TranslationManager.translate("shotPlanEditor.showCoffee", "Coffee")
        case "grind":       return TranslationManager.translate("shotPlanEditor.showGrindRpm", "Grind")
        case "roastDate":   return TranslationManager.translate("shotPlanEditor.showRoastDate", "Roast date")
        case "recipe":      return TranslationManager.translate("shotPlanEditor.itemRecipe", "Recipe")
        case "doseYield":   return TranslationManager.translate("shotPlanEditor.showDoseYield", "Dose & yield")
        }
        return key
    }

    function planMoveItem(fromIndex, toIndex) {
        if (fromIndex === toIndex || fromIndex < 0 || toIndex < 0
                || fromIndex >= shotPlanItems.length || toIndex >= shotPlanItems.length)
            return
        var items = shotPlanItems.slice()
        items.splice(toIndex, 0, items.splice(fromIndex, 1)[0])
        shotPlanItems = items
    }

    function planRemoveItem(key) {
        shotPlanItems = shotPlanItems.filter(function(k) { return k !== key })
    }

    function planAddItem(key) {
        if (shotPlanItems.indexOf(key) === -1)
            shotPlanItems = shotPlanItems.concat([key])
    }

    readonly property bool hasSettings: itemType === "screensaverFlipClock" || itemType === "screensaverShotMap" || itemType === "lastShot" || itemType === "shotPlan"

    signal saved()

    function openForItem(id, zone, props) {
        itemId = id
        zoneName = zone
        editorRevision = LayoutService.revision
        conflictNeedsReload = false
        itemType = props.type || ""
        // Legacy fitMode string
        if (typeof props.clockScale === "number") {
            clockScale = props.clockScale
        } else if (props.fitMode === "width") {
            clockScale = 0.0
        } else {
            clockScale = 1.0
        }
        mapScale = typeof props.mapScale === "number" ? props.mapScale : 1.0
        mapTexture = typeof props.mapTexture === "string" ? props.mapTexture : ""
        shotScale = typeof props.shotScale === "number" ? props.shotScale : 1.0
        shotShowLabels = typeof props.shotShowLabels === "boolean" ? props.shotShowLabels : false
        shotShowPhaseLabels = typeof props.shotShowPhaseLabels === "boolean" ? props.shotShowPhaseLabels : true
        shotPlanItems = ShotPlanConfig.itemsFor(props)
        shotPlanSentence = typeof props.shotPlanSentence === "boolean" ? props.shotPlanSentence : true
        shotPlanStacked = props.shotPlanStacked === true
        shotPlanYieldTargetOnly = props.shotPlanYieldTargetOnly === true
        shotPlanShowSteamPlan = typeof props.shotPlanShowSteamPlan === "boolean" ? props.shotPlanShowSteamPlan : true
        syncActiveRecipe()
        _openedDraft = draftSnapshot()
        open()
    }

    function draftSnapshot() {
        return JSON.stringify({
            itemType: itemType,
            clockScale: clockScale,
            mapScale: mapScale,
            mapTexture: mapTexture,
            shotScale: shotScale,
            shotShowLabels: shotShowLabels,
            shotShowPhaseLabels: shotShowPhaseLabels,
            shotPlanItems: shotPlanItems,
            shotPlanSentence: shotPlanSentence,
            shotPlanStacked: shotPlanStacked,
            shotPlanYieldTargetOnly: shotPlanYieldTargetOnly,
            shotPlanShowSteamPlan: shotPlanShowSteamPlan
        })
    }

    function syncActiveRecipe() {
        const recipeId = RecipeService.activeRecipeId
        if (recipeId === _requestedActiveRecipeId) return
        _requestedActiveRecipeId = recipeId
        _activeRecipe = ({})
        if (recipeId >= 0) RecipeService.requestRecipe(recipeId)
    }

    Connections {
        target: RecipeService
        function onStateChanged() {
            if (popup.visible) popup.syncActiveRecipe()
        }
        function onRecipeReady(id, recipe) {
            if (id === RecipeService.activeRecipeId
                    && id === popup._requestedActiveRecipeId)
                popup._activeRecipe = recipe
        }
    }

    function reloadCurrentItem() {
        if (!conflictNeedsReload || layoutWrite.busy) return
        if (!LayoutService.itemIsConfigured(itemId)) {
            popup.close()
            return
        }
        openForItem(itemId, zoneName, LayoutService.getItemProperties(itemId))
    }

    modal: true
    closePolicy: layoutWrite.busy ? Dialog.NoAutoClose : (Dialog.CloseOnEscape | Dialog.CloseOnPressOutside)
    padding: Theme.spacingMedium

    parent: Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    y: Math.round((parent.height - height) / 2)
    width: Math.min(Theme.scaled(itemType === "shotPlan" ? 560 : 320), parent.width - Theme.spacingSmall * 2)
    // Cap to the window so Save/Cancel stay reachable; settingsFlick scrolls the rest.
    height: Math.min(content.implicitHeight + padding * 2, parent.height * 0.85)

    background: Rectangle {
        color: Theme.surfaceColor
        radius: Theme.cardRadius
        border.color: Theme.borderColor
        border.width: 1
    }

    function save() {
        if (layoutWrite.busy || conflictNeedsReload) return
        var properties = ({})
        if (itemType === "screensaverFlipClock")
            properties.clockScale = clockScale
        if (itemType === "screensaverShotMap") {
            properties.mapScale = mapScale
            properties.mapTexture = mapTexture
        }
        if (itemType === "lastShot") {
            properties.shotScale = shotScale
            properties.shotShowLabels = shotShowLabels
            properties.shotShowPhaseLabels = shotShowPhaseLabels
        }
        if (itemType === "shotPlan") {
            // The legacy shotPlanShow* item booleans are never written back
            // (shotPlanShowSteamPlan is a live key, not one of them).
            properties.shotPlanItems = shotPlanItems.slice()
            properties.shotPlanSentence = shotPlanSentence
            properties.shotPlanStacked = shotPlanStacked
            properties.shotPlanYieldTargetOnly = shotPlanYieldTargetOnly
            properties.shotPlanShowSteamPlan = shotPlanShowSteamPlan
        }
        layoutWrite.submit("setItemProperties", { itemId: itemId, properties: properties }, editorRevision)
    }

    LayoutWrite {
        id: layoutWrite
        onFailed: message => layoutToast.show(message)
        onFinished: function(requestId, operation, success, reason) {
            if (operation !== "setItemProperties") return
            if (success) {
                popup.saved()
                popup.close()
            } else if (reason === "conflict") {
                popup.conflictNeedsReload = true
            }
        }
    }
    StatusToast { id: layoutToast; error: true }

    // Hosts a shot-plan chip while dragged, above its siblings and outside the Flow.
    Item {
        id: planDragLayer
        anchors.fill: parent
        z: 100
    }

    ColumnLayout {
        id: content
        anchors.fill: parent
        enabled: !layoutWrite.busy
        spacing: Theme.spacingMedium

        // Title
        Text {
            text: {
                switch (popup.itemType) {
                    case "screensaverFlipClock": return TranslationManager.translate("screensaverEditor.title.flipClock", "Flip Clock Settings")
                    case "screensaverPipes": return TranslationManager.translate("screensaverEditor.title.pipes", "3D Pipes Settings")
                    case "screensaverAttractor": return TranslationManager.translate("screensaverEditor.title.attractor", "Attractors Settings")
                    case "screensaverShotMap": return TranslationManager.translate("screensaverEditor.title.shotMap", "Shot Map Settings")
                    case "lastShot": return TranslationManager.translate("screensaverEditor.title.lastShot", "Last Shot Settings")
                    case "shotPlan": return TranslationManager.translate("screensaverEditor.title.shotPlan", "Shot Plan Settings")
                    default: return TranslationManager.translate("screensaverEditor.title.default", "Screensaver Settings")
                }
            }
            font.family: Theme.titleFont.family
            font.pixelSize: Theme.titleFont.pixelSize
            font.bold: true
            color: Theme.textColor
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
        }

        Text {
            visible: popup.conflictNeedsReload
            Layout.fillWidth: true
            text: TranslationManager.translate("layoutEditor.reloadDiscardsDraft",
                "The layout changed elsewhere. Reloading will discard this draft.")
            font: Theme.captionFont
            color: Theme.errorColor
            wrapMode: Text.Wrap
            Accessible.role: Accessible.AlertMessage
        }

        // Separator
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: Theme.borderColor
        }

        Flickable {
            id: settingsFlick
            Layout.fillWidth: true
            Layout.fillHeight: true
            implicitHeight: settingsCol.implicitHeight
            contentWidth: width
            contentHeight: settingsCol.implicitHeight
            clip: true
            flickableDirection: Flickable.VerticalFlick
            boundsBehavior: Flickable.StopAtBounds

            ScrollBar.vertical: ScrollBar {
                policy: settingsFlick.contentHeight > settingsFlick.height
                    ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            }

            ColumnLayout {
                id: settingsCol
                width: settingsFlick.width - settingsFlick.ScrollBar.vertical.width
                spacing: Theme.spacingMedium

                // Size slider
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingSmall
                    visible: popup.itemType === "screensaverFlipClock"

                    Text {
                        text: TranslationManager.translate("screensaverEditor.label.size", "Size")
                        font: Theme.labelFont
                        color: Theme.textSecondaryColor
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacingSmall

                        Text {
                            text: TranslationManager.translate("screensaverEditor.size.small", "Small")
                            font: Theme.captionFont
                            color: Theme.textSecondaryColor
                        }

                        Slider {
                            id: sizeSlider
                            Accessible.name: TranslationManager.translate("screensaverEditor.label.size", "Size")
                            Layout.fillWidth: true
                            from: 0.0
                            to: 1.0
                            stepSize: 0.05
                            value: popup.clockScale
                            onMoved: popup.clockScale = value
                        }

                        Text {
                            text: TranslationManager.translate("screensaverEditor.size.large", "Large")
                            font: Theme.captionFont
                            color: Theme.textSecondaryColor
                        }
                    }
                }

                // Width slider
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingSmall
                    visible: popup.itemType === "screensaverShotMap"

                    Text {
                        text: TranslationManager.translate("screensaverEditor.label.width", "Width")
                        font: Theme.labelFont
                        color: Theme.textSecondaryColor
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacingSmall

                        Text {
                            text: TranslationManager.translate("screensaverEditor.width.narrow", "Narrow")
                            font: Theme.captionFont
                            color: Theme.textSecondaryColor
                        }

                        Slider {
                            id: mapWidthSlider
                            Accessible.name: TranslationManager.translate("screensaverEditor.label.width", "Width")
                            Layout.fillWidth: true
                            from: 1.0
                            to: 1.7
                            stepSize: 0.05
                            value: popup.mapScale
                            onMoved: popup.mapScale = value
                        }

                        Text {
                            text: TranslationManager.translate("screensaverEditor.width.wide", "Wide")
                            font: Theme.captionFont
                            color: Theme.textSecondaryColor
                        }
                    }
                }

                // Map texture picker
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingSmall
                    visible: popup.itemType === "screensaverShotMap"

                    Text {
                        text: TranslationManager.translate("screensaverEditor.label.background", "Background")
                        font: Theme.labelFont
                        color: Theme.textSecondaryColor
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacingSmall

                        Repeater {
                            model: [
                                { value: "",          label: TranslationManager.translate("screensaverEditor.textureGlobal", "Global") },
                                { value: "dark",      label: TranslationManager.translate("screensaverEditor.textureDark", "Dark") },
                                { value: "bright",    label: TranslationManager.translate("screensaverEditor.textureBright", "Bright") },
                                { value: "satellite", label: TranslationManager.translate("screensaverEditor.textureSatellite", "Satellite") }
                            ]

                            Rectangle {
                                id: textureOption
                                required property var modelData

                                Layout.fillWidth: true
                                height: Theme.scaled(32)
                                radius: Theme.scaled(6)
                                color: popup.mapTexture === textureOption.modelData.value
                                    ? Theme.primaryColor
                                    : "transparent"
                                border.color: popup.mapTexture === textureOption.modelData.value
                                    ? Theme.primaryColor
                                    : Theme.borderColor
                                border.width: 1

                                Accessible.role: Accessible.Button
                                Accessible.name: textureOption.modelData.label + (popup.mapTexture === textureOption.modelData.value ? ", selected" : "")
                                Accessible.focusable: true
                                Accessible.onPressAction: mapTextureArea.clicked(null)

                                Text {
                                    anchors.centerIn: parent
                                    text: textureOption.modelData.label
                                    font: Theme.captionFont
                                    color: popup.mapTexture === textureOption.modelData.value
                                        ? Theme.primaryContrastColor
                                        : Theme.textColor
                                    Accessible.ignored: true
                                }

                                MouseArea {
                                    id: mapTextureArea
                                    anchors.fill: parent
                                    onClicked: popup.mapTexture = textureOption.modelData.value
                                }
                            }
                        }
                    }
                }

                // Width slider
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingSmall
                    visible: popup.itemType === "lastShot"

                    Text {
                        text: TranslationManager.translate("screensaverEditor.label.width", "Width")
                        font: Theme.labelFont
                        color: Theme.textSecondaryColor
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacingSmall

                        Text {
                            text: "1x"
                            font: Theme.captionFont
                            color: Theme.textSecondaryColor
                        }

                        Slider {
                            id: shotWidthSlider
                            Accessible.name: TranslationManager.translate("screensaverEditor.label.width", "Width")
                            Layout.fillWidth: true
                            from: 1.0
                            to: 2.5
                            stepSize: 0.1
                            value: popup.shotScale
                            onMoved: popup.shotScale = value
                        }

                        Text {
                            text: "2.5x"
                            font: Theme.captionFont
                            color: Theme.textSecondaryColor
                        }
                    }
                }

                // Labels toggle
                StyledSwitch {
                    visible: popup.itemType === "lastShot"
                    text: TranslationManager.translate("screensaverEditor.label.showAxisLabels", "Show axis labels")
                    checked: popup.shotShowLabels
                    onToggled: popup.shotShowLabels = checked
                }

                // Frame labels toggle
                StyledSwitch {
                    visible: popup.itemType === "lastShot"
                    text: TranslationManager.translate("screensaverEditor.label.showFrameLabels", "Show frame labels")
                    checked: popup.shotShowPhaseLabels
                    onToggled: popup.shotShowPhaseLabels = checked
                }

                // Shot plan item chips: "Shown" (drag to reorder) and "Available" (tap to add)
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.spacingSmall
                    visible: popup.itemType === "shotPlan"

                    Text {
                        text: TranslationManager.translate("shotPlanEditor.shownItems", "Shown (drag to reorder)")
                        font: Theme.labelFont
                        color: Theme.textSecondaryColor
                    }

                    Flow {
                        id: shownFlow
                        Layout.fillWidth: true
                        spacing: Theme.spacingSmall

                        move: Transition {
                            NumberAnimation { properties: "x,y"; duration: 180; easing.type: Easing.OutQuad }
                        }

                        Repeater {
                            model: DelegateModel {
                                id: planVisualModel
                                model: popup.shotPlanItems

                                delegate: RepeaterDelegateItem {
                                    id: planChip
                                    // RepeaterDelegateItem's required `itemIndex` stops model roles arriving
                                    // as context properties, so `modelData` must be declared required.
                                    required property var modelData

                                    width: planChipBody.width
                                    height: planChipBody.height

                                    itemIndex: planChip.DelegateModel.itemsIndex
                                    readonly property string itemKey: modelData

                                    Rectangle {
                                        id: planChipBody
                                        width: planChipRow.implicitWidth + Theme.scaled(16)
                                        height: Theme.scaled(36)
                                        radius: Theme.scaled(8)
                                        color: Theme.backgroundColor
                                        border.color: planDragMa.drag.active ? Theme.primaryColor : Theme.borderColor
                                        border.width: planDragMa.drag.active ? 2 : 1
                                        scale: planDragMa.drag.active ? 1.05 : 1.0
                                        opacity: planDragMa.drag.active ? 0.95 : 1.0
                                        z: planDragMa.drag.active ? 100 : 1

                                        Behavior on scale { NumberAnimation { duration: 120; easing.type: Easing.OutQuad } }

                                        Drag.active: planDragMa.drag.active
                                        Drag.source: planChip
                                        Drag.hotSpot.x: width / 2
                                        Drag.hotSpot.y: height / 2

                                        states: State {
                                            when: planDragMa.drag.active
                                            ParentChange { target: planChipBody; parent: planDragLayer }
                                        }

                                        // No tap action of its own (the child buttons are), so not a Button.
                                        Accessible.role: Accessible.StaticText
                                        Accessible.name: TranslationManager.translate("shotPlanEditor.shownChip", "%1, shown, position %2 of %3")
                                            .arg(popup.planItemLabel(planChip.itemKey))
                                            .arg(planChip.itemIndex + 1)
                                            .arg(popup.shotPlanItems.length)
                                        Accessible.focusable: true

                                        RowLayout {
                                            id: planChipRow
                                            anchors.centerIn: parent
                                            spacing: Theme.scaled(4)

                                            // Screen-reader reorder fallback: drag has no assistive equivalent.
                                            StyledIconButton {
                                                visible: popup._a11yEnabled && planChip.itemIndex > 0
                                                implicitWidth: Theme.scaled(28)
                                                implicitHeight: Theme.scaled(28)
                                                icon.source: "qrc:/icons/ArrowLeft.svg"
                                                icon.width: Theme.scaled(14)
                                                icon.height: Theme.scaled(14)
                                                accessibleName: TranslationManager.translate("layoutEditor.moveToStart", "Move toward start")
                                                onClicked: popup.planMoveItem(planChip.itemIndex, planChip.itemIndex - 1)
                                            }

                                            Text {
                                                text: popup.planItemLabel(planChip.itemKey)
                                                color: Theme.textColor
                                                font: Theme.bodyFont
                                                Accessible.ignored: true
                                            }

                                            StyledIconButton {
                                                visible: popup._a11yEnabled && planChip.itemIndex < popup.shotPlanItems.length - 1
                                                implicitWidth: Theme.scaled(28)
                                                implicitHeight: Theme.scaled(28)
                                                icon.source: "qrc:/icons/ArrowLeft.svg"
                                                icon.width: Theme.scaled(14)
                                                icon.height: Theme.scaled(14)
                                                rotation: 180
                                                accessibleName: TranslationManager.translate("layoutEditor.moveToEnd", "Move toward end")
                                                onClicked: popup.planMoveItem(planChip.itemIndex, planChip.itemIndex + 1)
                                            }

                                            // Remove
                                            StyledIconButton {
                                                implicitWidth: Theme.scaled(28)
                                                implicitHeight: Theme.scaled(28)
                                                icon.source: "qrc:/icons/cross.svg"
                                                icon.width: Theme.scaled(14)
                                                icon.height: Theme.scaled(14)
                                                inactiveColor: Theme.errorColor
                                                activeColor: Theme.errorColor
                                                active: true
                                                opacity: planChipHover.hovered ? 1.0 : 0.4
                                                accessibleName: TranslationManager.translate("shotPlanEditor.removeItem", "Hide %1").arg(popup.planItemLabel(planChip.itemKey))
                                                onClicked: popup.planRemoveItem(planChip.itemKey)
                                                Behavior on opacity { NumberAnimation { duration: 100 } }
                                            }
                                        }

                                        HoverHandler { id: planChipHover }

                                        // preventStealing keeps the enclosing flickable from hijacking the drag.
                                        MouseArea {
                                            id: planDragMa
                                            anchors.fill: parent
                                            z: -1
                                            drag.target: planChipBody
                                            drag.threshold: Theme.scaled(8)
                                            preventStealing: true

                                            property int _startIndex: -1

                                            onPressed: _startIndex = planChip.itemIndex
                                            onPositionChanged: {
                                                if (drag.active) popup._planDragging = true
                                            }
                                            onReleased: {
                                                // planMoveItem() destroys this delegate (it rebuilds the
                                                // DelegateModel), so it must be the last statement.
                                                var from = _startIndex
                                                var to = popup._planDragging ? planChip.itemIndex : -1
                                                popup._planDragging = false
                                                _startIndex = -1
                                                if (from >= 0 && to >= 0 && to !== from)
                                                    popup.planMoveItem(from, to)
                                            }
                                            onCanceled: {
                                                // Roll back live swaps to match the unchanged working list.
                                                if (popup._planDragging) {
                                                    let cur = planChip.itemIndex
                                                    if (_startIndex >= 0 && cur !== _startIndex)
                                                        planVisualModel.items.move(cur, _startIndex, 1)
                                                }
                                                popup._planDragging = false
                                                _startIndex = -1
                                            }
                                        }
                                    }

                                    // Live swap so chips animate out of the way.
                                    DropArea {
                                        anchors.fill: parent
                                        onEntered: function(drag) {
                                            var src = drag.source as RepeaterDelegateItem
                                            if (!src || src === planChip) return
                                            var from = src.itemIndex
                                            var to = planChip.itemIndex
                                            if (from !== to) planVisualModel.items.move(from, to, 1)
                                        }
                                    }
                                }
                            }
                        }
                    }

                    Text {
                        visible: popup._planAvailable.length > 0
                        text: TranslationManager.translate("shotPlanEditor.availableItems", "Available")
                        font: Theme.labelFont
                        color: Theme.textSecondaryColor
                    }

                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.spacingSmall
                        visible: popup._planAvailable.length > 0

                        Repeater {
                            model: popup._planAvailable

                            Rectangle {
                                id: availableChip
                                required property var modelData

                                width: availChipRow.implicitWidth + Theme.scaled(16)
                                height: Theme.scaled(36)
                                radius: Theme.scaled(8)
                                color: "transparent"
                                border.color: Theme.borderColor
                                border.width: 1

                                Accessible.role: Accessible.Button
                                Accessible.name: TranslationManager.translate("shotPlanEditor.addItem", "Show %1").arg(popup.planItemLabel(availableChip.modelData))
                                Accessible.focusable: true
                                Accessible.onPressAction: popup.planAddItem(availableChip.modelData)

                                RowLayout {
                                    id: availChipRow
                                    anchors.centerIn: parent
                                    spacing: Theme.scaled(4)

                                    Text {
                                        text: popup.planItemLabel(availableChip.modelData)
                                        color: Theme.textSecondaryColor
                                        font: Theme.bodyFont
                                        Accessible.ignored: true
                                    }
                                    ColoredIcon {
                                        source: "qrc:/icons/plus.svg"
                                        iconWidth: Theme.scaled(14)
                                        iconHeight: Theme.scaled(14)
                                        iconColor: Theme.primaryColor
                                        Accessible.ignored: true
                                    }
                                }

                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: popup.planAddItem(availableChip.modelData)
                                }
                            }
                        }
                    }

                    // Switch group at spacingSmall, row heights pinned below (default is sc(28) plus
                    // padding for a 24px indicator): unpinned, four rows pushed Preview past the 85% cap.
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.spacingSmall

                    StyledSwitch {
                        Layout.preferredHeight: Theme.scaled(30)
                        // ON with a profile shown and loaded: the "Brew … of Espresso, using … at …"
                        // scaffold, other items trailing in chip order. ON without one: "Brew 40.0g of
                        // Espresso at 92°C from 18.0g of <Roaster> <Bean>". OFF: fragments in chip order.
                        text: TranslationManager.translate("shotPlanEditor.sentenceStyle", "Sentence style")
                        checked: popup.shotPlanSentence
                        onToggled: popup.shotPlanSentence = checked
                    }
                    StyledSwitch {
                        Layout.preferredHeight: Theme.scaled(30)
                        // Moves the detail tail below the sentence; fragments have no tail.
                        // Compact bar placements ignore it at render time.
                        text: TranslationManager.translate("shotPlanEditor.stackedDetails", "Stacked details")
                        enabled: popup.shotPlanSentence
                        checked: popup.shotPlanStacked
                        onToggled: popup.shotPlanStacked = checked
                    }
                    StyledSwitch {
                        Layout.preferredHeight: Theme.scaled(30)
                        // ON: "40.0g"; OFF: "36.0 → 40.0g". Only differs while a yield override is active.
                        text: TranslationManager.translate("shotPlanEditor.yieldTargetOnly", "Final yield only (hide profile default)")
                        enabled: popup.shotPlanItems.indexOf("doseYield") !== -1
                        checked: popup.shotPlanYieldTargetOnly
                        onToggled: popup.shotPlanYieldTargetOnly = checked
                    }
                    StyledSwitch {
                        Layout.preferredHeight: Theme.scaled(30)
                        // While steaming (or steam selected) the widget swaps to the steam sentence.
                        text: TranslationManager.translate("shotPlanEditor.showSteamPlan", "Steam plan (while steaming)")
                        checked: popup.shotPlanShowSteamPlan
                        onToggled: popup.shotPlanShowSteamPlan = checked
                    }
                    } // switch group

                    Text {
                        text: TranslationManager.translate("shotPlanEditor.preview", "Preview")
                        font: Theme.labelFont
                        color: Theme.textSecondaryColor
                    }

                    // Live preview of the working copy
                    Item {
                        Layout.fillWidth: true
                        implicitHeight: planPreview.implicitHeight + Theme.spacingSmall * 2

                        Rectangle {
                            anchors.fill: parent
                            color: Theme.backgroundColor
                            radius: Theme.scaled(8)
                            border.color: Theme.borderColor
                            border.width: 1
                        }

                        ShotPlanText {
                            id: planPreview
                            anchors.centerIn: parent
                            width: Math.min(implicitWidth, parent.width - Theme.spacingSmall * 2)
                            itemOrder: popup.shotPlanItems
                            sentence: popup.shotPlanSentence
                            yieldTargetOnly: popup.shotPlanYieldTargetOnly
                            stacked: popup.shotPlanStacked
                            // As ShotPlanItem: the active store's yield/temp are the
                            // baseline, not overrides (yield ladder: recipe -> bag -> profile).
                            baselineYieldG: MainController.activeBaselineYieldG
                            recipeBaselineTemp: (RecipeService.activeRecipeId >= 0
                                                 && ProfileManager.profileTargetTemperature > 0
                                                 && Math.abs(popup._activeRecipe.tempOffsetC || 0) > 0.05)
                                                ? ProfileManager.profileTargetTemperature + popup._activeRecipe.tempOffsetC : 0
                            // As ShotPlanItem: no 3-line budget for fragments with a stale stacked flag.
                            maxLines: popup.shotPlanStacked && popup.shotPlanSentence ? 3 : 2
                            Accessible.ignored: true
                        }
                    }
                }

                // No-settings message
                Text {
                    visible: !popup.hasSettings
                    text: TranslationManager.translate("screensaverEditor.noSettings", "No additional settings for this screensaver.")
                    font: Theme.bodyFont
                    color: Theme.textSecondaryColor
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }

        // Buttons outside the scroll area so they stay visible.
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacingSmall

            Item { Layout.fillWidth: true }

            Rectangle {
                Layout.preferredWidth: Theme.scaled(80)
                Layout.preferredHeight: Theme.scaled(36)
                radius: Theme.cardRadius
                color: Theme.surfaceColor
                border.color: Theme.borderColor
                border.width: 1

                Accessible.role: Accessible.Button
                Accessible.name: TranslationManager.translate("common.button.cancel", "Cancel")
                Accessible.focusable: true
                Accessible.onPressAction: cancelArea.clicked(null)

                Text {
                    anchors.centerIn: parent
                    text: TranslationManager.translate("common.button.cancel", "Cancel")
                    font: Theme.bodyFont
                    color: Theme.textColor
                    Accessible.ignored: true
                }
                MouseArea {
                    id: cancelArea
                    anchors.fill: parent
                    enabled: !layoutWrite.busy
                    onClicked: popup.close()
                }
            }

            AccessibleButton {
                visible: popup.conflictNeedsReload
                enabled: !layoutWrite.busy
                text: TranslationManager.translate("common.button.reload", "Reload")
                accessibleName: TranslationManager.translate("layoutEditor.reloadDiscard", "Reload current layout and discard draft")
                onClicked: popup.reloadCurrentItem()
            }

            Rectangle {
                Layout.preferredWidth: Theme.scaled(80)
                Layout.preferredHeight: Theme.scaled(36)
                radius: Theme.cardRadius
                enabled: !layoutWrite.busy && !popup.conflictNeedsReload
                color: Theme.primaryColor
                visible: popup.hasSettings
                opacity: popup.conflictNeedsReload ? 0.5 : 1.0

                Accessible.role: Accessible.Button
                Accessible.name: TranslationManager.translate("common.button.save", "Save")
                Accessible.focusable: true
                Accessible.onPressAction: saveArea.clicked(null)

                Text {
                    anchors.centerIn: parent
                    text: TranslationManager.translate("common.button.save", "Save")
                    font: Theme.bodyFont
                    color: Theme.primaryContrastColor
                    Accessible.ignored: true
                }
                MouseArea {
                    id: saveArea
                    anchors.fill: parent
                    onClicked: popup.save()
                }
            }
        }
    }
}
