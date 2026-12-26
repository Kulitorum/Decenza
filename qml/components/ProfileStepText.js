.pragma library

// A profile's type and steps in words, for Profile Info, recipes and the shot graphs. `translate` is
// TranslationManager.translate, named so the string scan finds the calls; `temperature`
// formats Celsius in the user's unit.

function number(value) { return String(Number(Number(value || 0).toFixed(2))) }

function flow(value, translate) {
    return number(value) + " " + translate("espresso.unit.flowRate", "mL/s")
}

function pressure(value, translate) {
    return number(value) + " " + translate("espresso.unit.bar", "bar")
}

// The profile's editor type in words. D-Flow and A-Flow are proper nouns.
function typeName(editorType, translate) {
    switch (editorType) {
    case "dflow": return "D-Flow"
    case "aflow": return "A-Flow"
    case "pressure": return translate("recipes.wizard.profileType.pressure", "Pressure profile")
    case "flow": return translate("recipes.wizard.profileType.flow", "Flow profile")
    case "advanced": return translate("recipes.wizard.profileType.advanced", "Advanced profile")
    }
    return ""
}

// The drink a profile is for, or "" for espresso, the default.
function beverageName(beverageType, translate) {
    switch (String(beverageType || "").toLowerCase()) {
    case "filter": return translate("recipes.wizard.profileBeverage.filter", "Filter")
    case "pourover": return translate("recipes.wizard.profileBeverage.pourover", "Pour-over")
    case "tea_portafilter": return translate("recipes.wizard.profileBeverage.tea", "Tea")
    }
    return ""
}

// "2. preinfusion:"
function heading(stepNumber, name) {
    return ((stepNumber > 0 ? stepNumber + ". " : "") + (name ? name + ":" : "")).trim()
}

// "ramp to flow 2.2 mL/s · coffee 92 °C · max 8.6 bar (range 0.6)"
function goal(step, translate, temperature) {
    var isFlow = step.pump === "flow"
    var ramps = step.transition === "smooth"
    var text = isFlow
        ? (ramps ? translate("profileStep.rampToFlow", "ramp to flow %1")
                 : translate("profileStep.flow", "flow %1")).arg(flow(step.flow, translate))
        : (ramps ? translate("profileStep.rampToPressure", "ramp to pressure %1")
                 : translate("profileStep.pressure", "pressure %1")).arg(pressure(step.pressure, translate))
    // Which sensor holds the temperature: at the puck, or in the water before it.
    var sensed = step.sensor === "water" ? translate("profileStep.waterTemperature", "water %1")
                                         : translate("profileStep.coffeeTemperature", "coffee %1")
    var parts = [text, sensed.arg(temperature(step.temperature))]
    // The limiter is in the quantity the step does not control.
    if (step.max_flow_or_pressure > 0) {
        var limit = translate("profileStep.max", "max %1").arg(
            isFlow ? pressure(step.max_flow_or_pressure, translate)
                   : flow(step.max_flow_or_pressure, translate))
        if (step.max_flow_or_pressure_range > 0)
            limit += " " + translate("profileStep.range", "(range %1)").arg(number(step.max_flow_or_pressure_range))
        parts.push(limit)
    }
    return parts.join(" · ")
}

// "until pressure > 4 bar or 23 s", or "for 23 s" when only time ends the step.
function ending(step, translate) {
    var ends = []
    // An "under 0" exit can never be met.
    switch (step.exit_if ? step.exit_type : "") {
    case "pressure_over":
        ends.push(translate("profileStep.pressure", "pressure %1")
                  .arg("> " + pressure(step.exit_pressure_over, translate)))
        break
    case "pressure_under":
        if (step.exit_pressure_under > 0)
            ends.push(translate("profileStep.pressure", "pressure %1")
                      .arg("< " + pressure(step.exit_pressure_under, translate)))
        break
    case "flow_over":
        ends.push(translate("profileStep.flow", "flow %1")
                  .arg("> " + flow(step.exit_flow_over, translate)))
        break
    case "flow_under":
        if (step.exit_flow_under > 0)
            ends.push(translate("profileStep.flow", "flow %1")
                      .arg("< " + flow(step.exit_flow_under, translate)))
        break
    }
    if (step.exit_weight > 0)
        ends.push(translate("profileStep.weight", "weight %1").arg(
            number(step.exit_weight) + " " + translate("common.unit.grams", "g")))
    if (step.volume_can_end)
        ends.push(translate("profileStep.volume", "volume %1").arg(
            number(step.volume) + " " + translate("common.unit.milliliters", "mL")))
    var time = number(step.seconds) + " " + translate("common.unit.seconds", "s")
    return ends.length > 0
        ? translate("profileStep.until", "until %1 or %2").arg(ends.join(", ")).arg(time)
        : translate("profileStep.for", "for %1").arg(time)
}

// What ended a recorded step (a marker's `endedBy`), or null when it is not known.
function reached(endedBy, translate) {
    if (!endedBy) return null
    if (endedBy.pressureOverBar !== undefined)
        return { quantity: "pressure", text: "> " + pressure(endedBy.pressureOverBar, translate) }
    if (endedBy.pressureUnderBar !== undefined)
        return { quantity: "pressure", text: "< " + pressure(endedBy.pressureUnderBar, translate) }
    if (endedBy.flowOverMlPerSec !== undefined)
        return { quantity: "flow", text: "> " + flow(endedBy.flowOverMlPerSec, translate) }
    if (endedBy.flowUnderMlPerSec !== undefined)
        return { quantity: "flow", text: "< " + flow(endedBy.flowUnderMlPerSec, translate) }
    if (endedBy.weightG !== undefined)
        return { quantity: "weight", text: number(endedBy.weightG) + " " + translate("common.unit.grams", "g") }
    if (endedBy.volumeMl !== undefined)
        return { quantity: "volume", text: number(endedBy.volumeMl) + " " + translate("common.unit.milliliters", "mL") }
    if (endedBy.durationSec !== undefined)
        return { quantity: "time", text: translate("profileStep.after", "after %1").arg(
            number(endedBy.durationSec) + " " + translate("common.unit.seconds", "s")) }
    if (endedBy.stopped)
        return { quantity: "", text: translate("profileStep.stopped", "stopped") }
    return null
}

// A recorded step, from its phase summary: averages, weight gained, time and what ended it.
// "flow 3.9 mL/s · pressure 1.8 bar · coffee 92 °C · weight +4.2 g for 8.2 s, until pressure > 4 bar"
function measured(summary, translate, temperature) {
    var flowText = translate("profileStep.flow", "flow %1").arg(flow(summary.avgFlow, translate))
    var pressureText = translate("profileStep.pressure", "pressure %1").arg(pressure(summary.avgPressure, translate))
    // The quantity the step controlled comes first, as in goal().
    var parts = summary.isFlowMode ? [flowText, pressureText] : [pressureText, flowText]
    if (summary.avgTemperature > 0)
        parts.push(translate("profileStep.coffeeTemperature", "coffee %1").arg(temperature(summary.avgTemperature)))
    if (summary.weightGained > 0)
        parts.push(translate("profileStep.weight", "weight %1").arg(
            "+" + number(summary.weightGained) + " " + translate("common.unit.grams", "g")))
    var text = parts.join(" · ") + " " + translate("profileStep.for", "for %1").arg(
        number(summary.duration) + " " + translate("common.unit.seconds", "s"))

    var end = reached(summary.endedBy, translate)
    if (!end) return text
    var limit = ""
    switch (end.quantity) {
    case "pressure": limit = translate("profileStep.pressure", "pressure %1").arg(end.text); break
    case "flow": limit = translate("profileStep.flow", "flow %1").arg(end.text); break
    case "weight": limit = translate("profileStep.weight", "weight %1").arg(end.text); break
    case "volume": limit = translate("profileStep.volume", "volume %1").arg(end.text); break
    case "time": return text + ", " + translate("profileStep.fullTime", "its full time")
    default: return text + ", " + end.text
    }
    return text + ", " + translate("profileStep.untilLimit", "until %1").arg(limit)
}

// The curve colour for a reached() quantity. `style` is Theme or a ShotGraphStyle.
function quantityColor(quantity, style) {
    switch (quantity) {
    case "pressure": return style.pressureColor
    case "flow": return style.flowColor
    case "weight": return style.weightColor
    default: return style.textSecondaryColor
    }
}

// What a step's label sits on. A light theme's surface stays as it is: darkened, it is a mid grey
// that the curve colours barely show on.
function labelPlate(style) {
    return style.textColor.hslLightness > 0.5 ? Qt.darker(style.surfaceColor, 1.5) : style.surfaceColor
}
