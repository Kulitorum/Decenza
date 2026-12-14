.pragma library
.import Decenza 1.0 as Decenza

// Shared by ShotPlanItem.qml and ScreensaverEditorPopup.qml. The web layout editor
// (shotserver_layout.cpp, spItemsFromProps) mirrors the legacy-derivation rule in its
// embedded JS — keep the two in sync.

// Canonical order. roastDate and recipe default OFF; recipe has no legacy boolean, so it
// is off by absence from the derivation below.
var allKeys = ["doseYield", "profile", "temperature", "roaster", "coffee", "grind", "roastDate", "recipe"]

// A stored `shotPlanItems` wins by PRESENCE: an empty array means "show nothing" and must
// not resurrect the defaults. Only an absent, null (recovery for an old bug that stored
// null) or malformed value derives from the legacy shotPlanShow* booleans, which are read
// here, never written. The legacy "Profile & temperature" boolean expands to both items.
function itemsFor(props) {
    if (!props) props = {}
    var items = props.shotPlanItems
    // Not Array.isArray: a QVariantList from C++ can be a sequence, not a JS Array. But a
    // string must not char-split and an object must not read as empty — both would blank
    // the widget and disagree with the web editor.
    if (items !== undefined && items !== null) {
        if (typeof items !== "string" && typeof items.length === "number") {
            var out = []
            for (var i = 0; i < items.length; i++) out.push(String(items[i]))
            return out
        }
        Decenza.WebDebugLogger.warn("Shot", "ShotPlanConfig", ["malformed shotPlanItems (" + typeof items + "), using legacy derivation"].map(String).join(" "))
    }
    var order = []
    if (props.shotPlanShowDoseYield !== false) order.push("doseYield")
    if (props.shotPlanShowProfile !== false) { order.push("profile"); order.push("temperature") }
    if (props.shotPlanShowRoaster !== false) order.push("roaster")
    if (props.shotPlanShowCoffee !== false) order.push("coffee")
    if (props.shotPlanShowGrind !== false) order.push("grind")
    if (props.shotPlanShowRoastDate === true) order.push("roastDate")
    return order
}

// Lets the shot-page snapshot line mirror the widget the user placed. "First found" is
// the tie-break when a layout has several.
function firstShotPlanItem(layoutObj) {
    if (!layoutObj || !layoutObj.zones) return null
    var zones = layoutObj.zones
    for (var z in zones) {
        var arr = zones[z]
        if (!arr || typeof arr.length !== "number") continue
        for (var i = 0; i < arr.length; i++) {
            if (arr[i] && arr[i].type === "shotPlan") return arr[i]
        }
    }
    return null
}

// Selection and order only; the sentence/stacked toggles are ignored. `profile` and
// `temperature` are dropped: the title above the snapshot line already shows them.
function itemOrderFromLayout(layoutObj) {
    return itemsFor(firstShotPlanItem(layoutObj))
        .filter(function(k) { return k !== "profile" && k !== "temperature" })
}

// A malformed or empty string falls back to the canonical defaults.
function itemOrderFromLayoutJson(jsonStr) {
    var layout
    try { layout = JSON.parse(jsonStr) } catch (e) { layout = null }
    return itemOrderFromLayout(layout)
}
