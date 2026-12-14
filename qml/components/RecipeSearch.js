.pragma library

// Search and sort for the Recipes and Beans pages (RecipesPage.qml, BeanInfoPage.qml).
// A query splits on whitespace, `-` `/` `.` are DELETED from query and text, and
// an item matches when EVERY token is a substring of its text: so "Yirg Df" finds
// a Yirgacheffe recipe on a "D-Flow / Q" profile ("D-Flow" collapses to "dflow").
// Shot History's FTS search also ANDs tokens, but would not match a bare "df".
// Whitespace survives as the token separator, so " / " still splits its neighbours.
function normalize(s) {
    return String(s || "").toLowerCase().replace(/[-\/.]/g, "")
}

// An empty/whitespace query yields [], which matches() treats as "match everything".
function tokenize(query) {
    return normalize(query).split(/\s+/).filter(function(t) { return t.length > 0 })
}

// The drink label is passed in because each surface derives it its own way
// (the app localizes it via DrinkType).
function buildHaystack(r, drinkLabel) {
    var bag = r.bag || ({})
    return (r.name || "") + " " + (bag.roasterName || "") + " "
         + (bag.coffeeName || "") + " " + (r.profileTitle || "") + " "
         + (drinkLabel || "")
}

// Date fields arrive as epoch seconds, normalized by each host adapter.
function recipeSortKey(recipe, field) {
    if (field === "dateCreated")
        return Number(recipe.createdEpoch) || 0
    if (field === "coffee") {
        var bag = recipe.bag || ({})
        return ((bag.roasterName || "") + " " + (bag.coffeeName || "")).trim().toLowerCase()
    }
    if (field === "profile")
        return (recipe.profileTitle || "").toLowerCase()
    if (field === "name")
        return (recipe.name || "").toLowerCase()
    return Number(recipe.lastUsedEpoch) || 0   // dateUsed (default)
}

// Tokens are re-normalized, so a raw "d-flow" still matches.
function matches(haystack, tokens) {
    if (!tokens || tokens.length === 0)
        return true
    var hay = normalize(haystack)
    for (var i = 0; i < tokens.length; ++i) {
        if (hay.indexOf(normalize(tokens[i])) === -1)
            return false
    }
    return true
}

// Keys that are not text a user would search for, skipped at any depth:
// identifiers, links, enums, sync and cache bookkeeping, and the raw blob
// (searched parsed, below). `kind` is searched through its label instead.
var _bagSkipKeys = ["id", "kind", "beanBaseId", "beanBaseData", "equipmentId",
    "visualizerBagId", "visualizerRoasterId", "visualizerSeen", "visualizerSyncPending",
    "link", "source", "canonicalRoasterId", "visualizerCanonicalId",
    "linkChecked", "linkDead", "aiPageSearched", "yieldMode"]

// Includes the details blob's nested values, and kindLabel (localized by the
// caller) so "tea" finds every bag of tea.
function buildBagHaystack(bag, kindLabel) {
    var parts = [kindLabel || ""]
    function collect(o) {
        for (var key in o) {
            if (_bagSkipKeys.indexOf(key) !== -1)
                continue
            var v = o[key]
            if (typeof v === "string")
                parts.push(v)
            else if (v && typeof v === "object")
                collect(v)
        }
    }
    collect(bag || ({}))
    var blob = ({})
    try {
        blob = JSON.parse((bag && bag.beanBaseData) || "{}")
    } catch (e) {
        // Unreadable: the bag's own fields still match. BagCard logs it.
    }
    collect(blob)
    return parts.join(" ")
}

// A sorted copy of list by keyOf(item), a number or a lower-cased string. Blank
// keys (0 or "") go last in both directions; ties break by id, as Array.sort is
// not guaranteed stable. Anything but "ASC" sorts descending, as Shot History's
// query does.
function sortedCopy(list, keyOf, direction) {
    var asc = (direction === "ASC")
    function blank(k) { return (typeof k === "number") ? (k <= 0) : (String(k).length === 0) }
    return list.slice().sort(function(a, b) {
        var ka = keyOf(a), kb = keyOf(b)
        var ba = blank(ka), bb = blank(kb)
        if (ba !== bb) return ba ? 1 : -1
        var cmp = (typeof ka === "number") ? (ka - kb) : String(ka).localeCompare(String(kb))
        if (cmp === 0) cmp = (Number(a.id) || 0) - (Number(b.id) || 0)
        return asc ? cmp : -cmp
    })
}
