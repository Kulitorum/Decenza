.pragma library

// To 0.1, without a trailing ".0": "18", "18.5"
function oneDecimal(value) { return Number(value).toFixed(1).replace(/\.0$/, "") }

// A change from AdvisorNextShot ({field, before, after}): "5.0 → 4.75", "18 → 18.5 g", or only the
// new value when `before` is "" or 0.
function nextShotChange(change) {
    const shown = value => typeof value === "number" ? oneDecimal(value) : value
    const unit = change.field === "dose" || change.field === "target" ? " g" : ""
    return (change.before ? shown(change.before) + " → " : "") + shown(change.after) + unit
}
