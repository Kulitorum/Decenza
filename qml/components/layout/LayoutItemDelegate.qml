import QtQuick
import Decenza

Item {
    id: root

    required property var modelData
    required property string zoneName

    // Zone style propagation (composable-brew-bar).
    property color zoneTextColor: Theme.textColor
    // Set only by LayoutPreview, when previewing an unapplied background colour while
    // Theme still describes the CURRENT background. Transparent = unset, use Theme.
    property color zoneFillOverride: "transparent"
    property bool zoneValueBold: false
    // "standard" | "surface" | "accentBar". Chip widgets (Ratio/Grind pills) use the
    // light-capsule look only on accentBar; a bare zoneTextColor fill is white in dark mode.
    property string zoneStyle: "standard"

    readonly property string itemType: modelData.type || ""
    readonly property string itemId: modelData.id || ""

    // "auto" | "compact" | "large". "auto" = bar zones compact, center zones large.
    property string itemSize: "auto"

    readonly property bool isCompact: {
        if (root.itemSize === "large") return false
        if (root.itemSize === "compact") return true
        return zoneName.startsWith("top") || zoneName.startsWith("bottom") || zoneName === "statusBar" || zoneName === "lowerMidBar"
    }

    // Compiled to CustomItem in center zones; must list the types LayoutActions.compiledTile() builds.
    readonly property bool isCompiledType: {
        switch (itemType) {
            case "espresso":
            case "steam":
            case "hotwater":
            case "flush":
            case "beans":
            case "recipes":
            case "equipment":
            case "history":
            case "settings":
            case "autofavorites":
            case "sleep":
            case "quit":
                return true
            default:
                return false
        }
    }

    readonly property bool isCompiled: !isCompact && isCompiledType

    readonly property color _tileFill: zoneFillOverride.a > 0 ? zoneFillOverride
                                                              : Theme.actionTileColor

    // Children carry their own Accessible props; otherwise TalkBack sees the wrapper AND
    // the child as separate focus targets, a double-swipe per widget.
    Accessible.ignored: true

    // Tracks the loaded item's implicit size: the Loader alone doesn't re-propagate it after
    // onLoaded sets up bindings. Every widget under items/ roots at LayoutWidgetItem.
    readonly property LayoutWidgetItem widget: loader.item as LayoutWidgetItem

    // PORTAL accompanies the status-bar scale slot without rewriting the user's
    // saved layout or adding an unused widget to the palette for non-owners.
    readonly property PortalStatusIndicator portalStatus: portalStatusLoader.item as PortalStatusIndicator
    readonly property real portalStatusWidth: portalStatus ? portalStatus.implicitWidth + Theme.spacingMedium : 0
    implicitWidth: (root.widget ? root.widget.implicitWidth : 0) + portalStatusWidth
    implicitHeight: Math.max(root.widget ? root.widget.implicitHeight : 0,
                             portalStatus ? portalStatus.implicitHeight : 0)

    Loader {
        id: portalStatusLoader
        active: root.zoneName === "statusBar" && root.itemType === "scaleWeight"
            && BelkaPortal.owned
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        sourceComponent: Component { PortalStatusIndicator {} }
    }

    Loader {
        id: loader
        anchors.fill: parent
        anchors.rightMargin: root.portalStatusWidth

        source: {
            if (root.isCompiled)
                return Qt.resolvedUrl("items/CustomItem.qml")

            var src = ""
            switch (root.itemType) {
                case "espresso":         src = "items/EspressoItem.qml"; break
                case "steam":            src = "items/SteamItem.qml"; break
                case "hotwater":         src = "items/HotWaterItem.qml"; break
                case "flush":            src = "items/FlushItem.qml"; break
                case "beans":            src = "items/BeansItem.qml"; break
                case "recipes":          src = "items/RecipesItem.qml"; break
                case "equipment":        src = "items/EquipmentItem.qml"; break
                case "history":          src = "items/HistoryItem.qml"; break
                case "autofavorites":    src = "items/AutoFavoritesItem.qml"; break
                case "sleep":            src = "items/SleepItem.qml"; break
                case "settings":         src = "items/SettingsItem.qml"; break
                case "temperature":      src = "items/TemperatureItem.qml"; break
                case "waterLevel":       src = "items/WaterLevelItem.qml"; break
                case "clock":            src = "items/ClockItem.qml"; break
                // connectionStatus is a legacy alias for machineStatus.
                case "connectionStatus":
                case "machineStatus":    src = "items/MachineStatusItem.qml"; break
                case "scaleWeight":      src = "items/ScaleWeightItem.qml"; break
                case "profileName":      src = "items/ProfileNameItem.qml"; break
                case "doseWeight":       src = "items/DoseWeightItem.qml"; break
                case "milkWeight":       src = "items/MilkWeightItem.qml"; break
                case "ratioQuickSelect": src = "items/RatioQuickSelectItem.qml"; break
                case "grindQuickSelect": src = "items/GrindQuickSelectItem.qml"; break
                case "geniusGrind":      src = "items/GeniusGrindItem.qml"; break
                case "temperatureQuickSelect": src = "items/TempQuickSelectItem.qml"; break
                case "shotPlan":         src = "items/ShotPlanItem.qml"; break
                case "spacer":           src = "items/SpacerItem.qml"; break
                case "custom":           src = "items/CustomItem.qml"; break
                case "weather":          src = "items/WeatherItem.qml"; break
                case "pageTitle":        src = "items/PageTitleItem.qml"; break
                case "steamTemperature": src = "items/SteamTemperatureItem.qml"; break
                case "separator":        src = "items/SeparatorItem.qml"; break
                case "quit":             src = "items/QuitItem.qml"; break
                case "lastShot":         src = "items/LastShotItem.qml"; break
                case "batteryLevel":     src = "items/BatteryLevelItem.qml"; break
                case "scaleBattery":     src = "items/ScaleBatteryItem.qml"; break
                case "ghcSimulator":     src = "items/MiniGHCItem.qml"; break
                case "discuss":          src = "items/DiscussItem.qml"; break
                case "screensaverFlipClock":
                case "screensaverPipes":
                case "screensaverAttractor":
                case "screensaverShotMap":   src = "items/ScreensaverItem.qml"; break
                default:
                    // An empty source fires neither onLoaded nor Loader.Error, so this is the
                    // only diagnostic for an unrecognised type.
                    WebDebugLogger.warn("App", "LayoutItemDelegate", ["unknown widget type '" + root.itemType
                                 + "' (id '" + root.itemId + "') — not rendered"].map(String).join(" "))
                    src = ""
                    break
            }
            return src ? Qt.resolvedUrl(src) : ""
        }

        onLoaded: {
            // Cast the handler's own `item`, not root.widget — the binding that feeds
            // root.widget has no guaranteed ordering against this handler.
            var widget = item as LayoutWidgetItem
            if (!widget) {
                WebDebugLogger.warn("App", "LayoutItemDelegate", ["widget type '" + root.itemType + "' (id '"
                             + root.itemId + "') does not root at LayoutWidgetItem — "
                             + "it will not render"].map(String).join(" "))
                return
            }

            widget.isCompact = Qt.binding(function() { return root.isCompact })

            widget.zoneTextColor = Qt.binding(function() { return root.zoneTextColor })
            widget.zoneFillOverride = Qt.binding(function() { return root.zoneFillOverride })
            widget.zoneValueBold = Qt.binding(function() { return root.zoneValueBold })
            widget.zoneStyle = Qt.binding(function() { return root.zoneStyle })

            if (root.isCompiled) {
                widget.modelData = Qt.binding(function() {
                    var compiled = LayoutActions.compiledTile(root.itemType, root.modelData, root._tileFill)
                    if (!compiled) return root.modelData
                    var merged = { id: root.modelData.id, type: root.modelData.type }
                    for (let key in compiled) {
                        if (compiled.hasOwnProperty(key))
                            merged[key] = compiled[key]
                    }
                    // Gestures (layout-widget-gesture-overrides): the stored override,
                    // else the type's reserved destination from the C++ table.
                    // ONLY these two keys: the merge rebuilds the widget from its type so
                    // an old layout cannot resurrect a stale `content`, `emoji` or
                    // `backgroundColor`.
                    var reserved = LayoutService.gestureReservedActionForType(root.itemType)
                    var gestureKeys = ["longPressAction", "doubleclickAction"]
                    for (let g = 0; g < gestureKeys.length; ++g) {
                        let gk = gestureKeys[g]
                        let stored = root.modelData[gk]
                        if (stored !== undefined && stored !== "")
                            merged[gk] = stored
                        else if (reserved)
                            merged[gk] = reserved
                    }
                    return merged
                })
            } else {
                widget.modelData = Qt.binding(function() { return root.modelData })
            }
            // Implicit size flows up, actual size flows down from the parent Layout.
            widget.anchors.fill = loader
        }

        onStatusChanged: {
            if (status === Loader.Error)
                WebDebugLogger.warn("App", "LayoutItemDelegate", ["failed to load widget type '" + root.itemType
                             + "' (id '" + root.itemId + "') from " + source].map(String).join(" "))
        }
    }
}
