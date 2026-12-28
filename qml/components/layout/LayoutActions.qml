// Dispatch for every layout-widget action string. A singleton, not on CustomItem, because
// the built-in action widgets (layout-widget-gesture-overrides) also render as their own
// items/<Type>Item.qml, which cannot reach a function on CustomItem.
//
// `ctx.idlePage` is needed by togglePreset to find the preset row; without it togglePreset warns.
pragma Singleton

import QtQuick
import Decenza

QtObject {
    id: layoutActions

    // One prefix for every diagnostic from this dispatch (docs/CLAUDE_MD/LOGGING.md).
    function _warn(msg) {
        WebDebugLogger.warn("App", "LayoutActions", ["" + msg].map(String).join(" "))
    }

    // "Recipes", not "Go to Recipes"; empty for an action the catalog does not have.
    function shortLabel(actionId) {
        // command:loadProfile:<filename> is listed without its filename.
        const entry = LayoutService.layoutActionLabels()[actionId.split(":", 2).join(":")]
        if (!entry) return ""
        const label = TranslationManager.translate(entry.key, entry.fallback)
        // Translations are stored without the trailing space.
        const goTo = TranslationManager.translate("customaction.prefix.goTo", "Go to ").trim() + " "
        return label.startsWith(goTo) ? label.substring(goTo.length) : label
    }

    // --- Context-filtered Shot History filters (custom-widget-history-actions).
    // Each returns the props AppShell.shotHistoryRequested expects, or `null` when there
    // is nothing to filter on. `null`, NOT `{}`: an empty props object reaching an
    // already-showing History reads as "show everything" and clears the user's filter and
    // search text; goToShotHistory() leaves a visible list alone on `null`.
    //
    // Recipe and bag match on an id so a rename cannot orphan the filter; recipeName/bagLabel
    // are banner labels only, never query terms. Shots store the bean as text, so the bean
    // filter matches bean_brand/bean_type — every bag of that coffee.
    function _recipeHistoryFilter() {
        var id = RecipeService.activeRecipeId
        if (!(id > 0)) {
            _warn("historyRecipe with no active recipe")
            return null
        }
        var name = ""
        for (let i = 0; i < RecipeService.recipes.length; ++i) {
            if (RecipeService.recipes[i].id === id) {
                name = RecipeService.recipes[i].name || ""
                break
            }
        }
        return { initialFilter: { recipeId: id, recipeName: name } }
    }

    function _beanHistoryFilter() {
        var f = {}
        // Omit rather than send "" — ShotHistoryPage drops empty fields anyway,
        // and omitting keeps a brand-only bean filtering on the brand.
        if (RecipeContext.preferences.dyeBeanBrand) f.beanBrand = RecipeContext.preferences.dyeBeanBrand
        if (RecipeContext.preferences.dyeBeanType) f.beanType = RecipeContext.preferences.dyeBeanType
        if (Object.keys(f).length === 0) {
            _warn("historyBean with no bean selected")
            return null
        }
        return { initialFilter: f }
    }

    function _bagHistoryFilter() {
        var id = BagService.activeBagId
        if (!(id > 0)) {
            _warn("historyBag with no active bag")
            return null
        }
        var label = RecipeContext.preferences.dyeBeanType || RecipeContext.preferences.dyeBeanBrand || ""
        return { initialFilter: { bagId: id, bagLabel: label } }
    }

    function _profileHistoryFilter() {
        // The bare title, NOT the display name: that becomes "*Londinium" (or
        // "Londinium (modified)") once the profile is edited, while shots store the
        // bare title, so filtering on it matches nothing.
        var title = ProfileService.currentProfileSummary.title || ""
        if (title === "") {
            _warn("historyProfile with no profile loaded")
            return null
        }
        return { initialFilter: { profileName: title } }
    }

    // The action list both editors offer, filtered to a page context.
    // `excludeSubmenu` drops actions that need a second selection step
    // (`command:loadProfile:<file>`): a surface without that sub-picker would store the
    // bare id, which the dispatch rejects.
    function pickerActions(pageContext, excludeSubmenu) {
        var ctx = pageContext || "idle"
        var out = []
        var catalog = LayoutService.layoutActionCatalog()
        // An empty catalog means the C++ table did not reach QML; a lone "None" row
        // would read like a context restriction rather than a fault.
        if (!catalog || catalog.length === 0) {
            _warn("layoutActionCatalog() returned nothing; the action picker will be empty")
            return out
        }
        for (let i = 0; i < catalog.length; ++i) {
            let a = catalog[i]
            if (a.contexts.indexOf(ctx) < 0 && a.contexts.indexOf("all") < 0)
                continue
            if (excludeSubmenu && a.expandsToSubmenu)
                continue
            let label = TranslationManager.translate(a.labelKey, a.label)
            // Marked in the catalog, not matched by id: an id comparison here would go
            // stale silently if the id were renamed.
            if (a.expandsToSubmenu)
                label += "..."
            out.push({ id: a.id, label: label, contexts: a.contexts })
        }
        return out
    }

    // Same list with the leading "None" entry ("None" is not in the catalog).
    // `defaultLabel` adds a restore-the-default row above "None" that names what it
    // restores ("Default (opens Bean Info)"). Pass it only where unset and "nothing"
    // differ, i.e. a widget that reserves a destination; elsewhere both rows would do the same.
    function pickerItems(pageContext, excludeSubmenu, defaultLabel) {
        var items = []
        if (defaultLabel)
            items.push({ id: "", label: defaultLabel })
        items.push({ id: defaultLabel ? layoutActions.kNoAction : "",
                     label: TranslationManager.translate("customeditor.action.none", "None") })
        var filtered = pickerActions(pageContext, excludeSubmenu)
        for (let i = 0; i < filtered.length; i++)
            items.push(filtered[i])
        return items
    }

    // What TalkBack/VoiceOver says after the widget's name when a gesture carries an
    // override. Labels stay generic: a stored action string has no human-readable label
    // here. AccessibleTapHandler disables double-tap in accessibility mode, so long press
    // is a screen-reader user's only secondary gesture. kNoAction announces nothing.
    function gestureHint(modelData) {
        var lp = modelData ? modelData.longPressAction : ""
        var dc = modelData ? modelData.doubleclickAction : ""
        var hasLP = !!lp && lp !== layoutActions.kNoAction
        var hasDC = !!dc && dc !== layoutActions.kNoAction
        if (hasLP && hasDC)
            return TranslationManager.translate("customitem.accessible.hint.both", "Long-press or double-tap for additional actions.")
        if (hasLP)
            return TranslationManager.translate("customitem.accessible.hint.longpress", "Long-press for additional action.")
        if (hasDC)
            return TranslationManager.translate("customitem.accessible.hint.doubletap", "Double-tap for additional action.")
        return ""
    }

    // Explicitly "do nothing on this gesture", distinct from unset (""), which means
    // the widget's default (on most action widgets, opening its page).
    readonly property string kNoAction: "none"

    // Returns true when the user's override consumed the gesture (ran it, or kNoAction),
    // so the caller's default is skipped.
    function runGesture(modelData, gestureKey, ctx) {
        if (!modelData) return false
        var stored = modelData[gestureKey]
        if (!stored) return false
        if (stored === layoutActions.kNoAction) return true
        execute(stored, ctx)
        return true
    }

    // Whether the gesture resolves to an action, by the same rule as runGestureOrReserved.
    // supportDoubleClick binds to it: double-tap detection holds every single tap for the
    // double-click interval (300 ms), which a widget whose double-tap does nothing should
    // not pay (#1976). A type absent from the reserved table (history, settings, a custom
    // widget) has no default, so only a stored action counts.
    function hasGesture(modelData, gestureKey) {
        if (!modelData) return false
        var stored = modelData[gestureKey]
        if (stored)
            return stored !== layoutActions.kNoAction
        return LayoutService.gestureReservedActionForType(modelData.type || "") !== ""
    }

    // The user's override if set, otherwise the widget type's reserved destination (the
    // action that keeps its page reachable), read only from the C++ table.
    function runGestureOrReserved(modelData, gestureKey, ctx) {
        if (runGesture(modelData, gestureKey, ctx))
            return
        var reserved = LayoutService.gestureReservedActionForType(modelData.type || "")
        if (reserved)
            execute(reserved, ctx)
    }

    // A Sleep widget's per-instance option (allowQuit / confirmQuit / showIcon), or the C++ default.
    function sleepOption(modelData, key) {
        if (modelData && modelData[key] !== undefined)
            return modelData[key]
        return LayoutService.sleepOptionDefaults()[key]
    }

    function machineIsAsleep() {
        return MachineState.phase === MachineState.Phase.Sleep
    }

    function sleepButtonAction() {
        return machineIsAsleep() ? "command:wake" : "command:sleep"
    }

    function sleepButtonLabel() {
        return machineIsAsleep()
            ? TranslationManager.translate("idle.button.wake", "Wake")
            : TranslationManager.translate("idle.button.sleep", "Sleep")
    }

    function sleepLongPressAction(modelData) {
        if (!sleepOption(modelData, "allowQuit"))
            return ""
        return sleepOption(modelData, "confirmQuit") ? "command:quitConfirm" : "command:quit"
    }

    // The CustomItem modelData an action-button type compiles to in a centre zone, or
    // null for a type that is not compiled. `tileFill` is the caller's tile fill.
    function compiledTile(type, modelData, tileFill) {
        switch (type) {
            case "espresso": return {
                emoji: "qrc:/icons/profile.svg",
                content: TranslationManager.translate("idle.button.profiles", "Profiles"),
                action: "togglePreset:espresso",
                backgroundColor: HomePresetActions.selectedFavoriteIndex === -1 ? Theme.highlightColor : tileFill
            }
            case "steam": return {
                emoji: "qrc:/icons/steam.svg",
                content: TranslationManager.translate("idle.button.steam", "Steam"),
                action: "togglePreset:steam",
                backgroundColor: tileFill
            }
            case "hotwater": return {
                emoji: "qrc:/icons/water.svg",
                content: TranslationManager.translate("idle.button.hotwater", "Hot Water"),
                action: "togglePreset:hotwater",
                backgroundColor: tileFill
            }
            case "flush": return {
                emoji: "qrc:/icons/flush.svg",
                content: TranslationManager.translate("idle.button.flush", "Flush"),
                action: "togglePreset:flush",
                backgroundColor: tileFill
            }
            case "beans": return {
                emoji: "qrc:/icons/coffeebeans.svg",
                content: TranslationManager.translate("idle.button.beaninfo", "Beans"),
                action: "togglePreset:beans",
                backgroundColor: BagService.activeBagId <= 0 ? Theme.highlightColor : tileFill
            }
            case "recipes": return {
                emoji: "qrc:/icons/espresso.svg",
                content: TranslationManager.translate("idle.button.recipes", "Recipes"),
                action: "togglePreset:recipes",
                backgroundColor: tileFill
            }
            case "equipment": return {
                emoji: "qrc:/icons/grind.svg",
                content: TranslationManager.translate("idle.button.equipment", "Equipment"),
                action: "togglePreset:equipment",
                backgroundColor: tileFill
            }
            case "history": return {
                emoji: "qrc:/icons/history.svg",
                content: TranslationManager.translate("idle.button.history", "History"),
                action: "navigate:history",
                longPressAction: "",
                doubleclickAction: "",
                backgroundColor: tileFill
            }
            case "settings": return {
                emoji: "qrc:/icons/settings.svg",
                content: TranslationManager.translate("idle.button.settings", "Settings"),
                action: "navigate:settings",
                longPressAction: "",
                doubleclickAction: "",
                backgroundColor: tileFill
            }
            case "autofavorites": return {
                emoji: "qrc:/icons/star.svg",
                content: TranslationManager.translate("idle.button.autofavorites", "Favorites"),
                action: "navigate:autofavorites",
                longPressAction: "",
                doubleclickAction: "",
                backgroundColor: tileFill
            }
            case "sleep": return {
                emoji: sleepOption(modelData, "showIcon") ? "qrc:/icons/sleep.svg" : "",
                content: sleepButtonLabel(),
                action: sleepButtonAction(),
                longPressAction: sleepLongPressAction(modelData),
                doubleclickAction: "",
                backgroundColor: Theme.buttonDisabled
            }
            case "quit": return {
                emoji: "qrc:/icons/quit.svg",
                content: TranslationManager.translate("idle.button.quit", "Quit"),
                action: "command:quit",
                longPressAction: "",
                doubleclickAction: "",
                backgroundColor: Theme.buttonDisabled
            }
            default: return null
        }
    }

    function execute(actionStr, ctx) {
        if (!actionStr) return
        var parts = actionStr.split(":")
        if (parts.length < 2) {
            _warn("malformed action '" + actionStr + "' (expected 'category:target')")
            return
        }
        var category = parts[0]
        var target = parts.slice(1).join(":")

        if (category === "togglePreset") {
            let p = ctx && ctx.idlePage ? ctx.idlePage : null
            if (p && typeof p.togglePresetFunction === "function") {
                p.togglePresetFunction(target)
            } else {
                _warn("togglePreset couldn't find IdlePage ancestor; preset '" + target + "' not toggled")
            }
        } else if (category === "navigate") {
            // `target` is user configuration, so it is a string key; it maps to a named
            // AppShell signal, not a page filename, so a bad key warns instead of 404ing.
            switch (target) {
            case "settings":        AppShell.settingsRequested(""); break
            case "history":         AppShell.shotHistoryRequested({}); break
            // Resolved from live state, so an exported layout filters by the
            // importing device's active recipe/bean/bag/profile.
            case "historyRecipe":   AppShell.shotHistoryRequested(_recipeHistoryFilter()); break
            case "historyBean":     AppShell.shotHistoryRequested(_beanHistoryFilter()); break
            case "historyBag":      AppShell.shotHistoryRequested(_bagHistoryFilter()); break
            case "historyProfile":  AppShell.shotHistoryRequested(_profileHistoryFilter()); break
            case "profiles":        AppShell.profileSelectorRequested(); break
            case "dflowEditor":
            case "profileEditor":   AppShell.profileEditorRequested(); break
            case "recipeList":      AppShell.recipesRequested(); break
            case "descaling":       AppShell.descalingRequested(); break
            case "ai":              AppShell.aiSettingsRequested(); break
            case "visualizer":      AppShell.visualizerBrowserRequested(); break
            case "autofavorites":   AppShell.autoFavoritesRequested(); break
            case "steam":           AppShell.steamRequested(); break
            case "hotwater":        AppShell.hotWaterRequested(); break
            case "flush":           AppShell.flushRequested(); break
            case "beaninfo":        AppShell.beanInfoRequested(); break
            case "equipment":       AppShell.equipmentRequested(); break
            case "espresso":        AppShell.espressoRequested(); break
            case "flowCalibration": AppShell.flowCalibrationRequested(); break
            case "profileImport":   AppShell.profileImportRequested(); break
            case "shotReview": {
                let shotId = HistoryService.lastSavedShotId
                if (shotId > 0)
                    AppShell.postShotReviewRequested(shotId, false)
                break
            }
            default:
                _warn("unknown or retired navigate target '" + target
                      + "'; reassign this widget's action in the Custom widget editor")
            }
        } else if (category === "command") {
            let canStart = typeof DE1Device !== "undefined" && DE1Device !== null
                    && DE1Device.guiEnabled
                    && MachineControlService.appCanStart
            switch (target) {
                case "sleep":
                    HomePresetActions.sleepMachine()
                    break
                case "wake":
                    HomePresetActions.wakeMachine()
                    break
                case "startEspresso":
                    if (canStart)
                        HomePresetActions.startEspresso()
                    break
                case "startSteam":
                    if (canStart)
                        HomePresetActions.startSteam()
                    break
                case "startHotWater":
                    if (canStart)
                        HomePresetActions.startHotWater()
                    break
                case "startFlush":
                    if (canStart)
                        HomePresetActions.startFlush()
                    break
                case "idle":
                    HomePresetActions.requestIdle()
                    break
                case "tare":
                    if (SteamService.ready)
                        SteamService.request("tare", {}, SteamService.state.controlContextId)
                    break
                case "scanDE1":
                case "scanScale":
                    HomePresetActions.scanForDevices()
                    break
                case "brewSettings":
                    AppShell.brewSettingsRequested()
                    break
                case "toggleCharging":
                    HomePresetActions.toggleCharging()
                    break
                case "tempToggleSteam":
                    HomePresetActions.toggleSteamHeater()
                    break
                case "uploadVisualizer": {
                    // Every active destination; a shot already uploaded is updated.
                    let lastId = HistoryService.lastSavedShotId
                    if (lastId > 0) {
                        ShotReviewActions.uploadShot(lastId)
                    } else {
                        _warn("uploadVisualizer — no saved shot this session, nothing to upload")
                    }
                    break
                }
                case "disconnectDE1":
                    HomePresetActions.disconnectMachine()
                    break
                case "previousProfile":
                    HomePresetActions.loadPreviousProfile()
                    break
                case "quit":
                    AppShell.immediateQuitRequested()
                    break
                case "quitConfirm":
                    AppShell.quitRequested()
                    break
                default:
                    if (target.indexOf("loadProfile:") === 0) {
                        let profileName = target.substring("loadProfile:".length)
                        if (profileName)
                            HomePresetActions.loadProfile(profileName)
                        else
                            _warn("loadProfile command with empty profile name")
                    } else {
                        _warn("unknown command '" + target + "'")
                    }
                    break
            }
        } else {
            _warn("unknown action category '" + category + "' in '" + actionStr + "'")
        }
    }
}
