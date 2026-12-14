#include "core/diagnosticlogging.h"
#include "profileframe.h"
#include "profilejson.h"
#include "profile.h"
#include "../ble/protocol/de1frameflags.h"
#include <QRegularExpression>

// String-or-number parsing (profile.h) and the precision table (profilejson.h)
// each have one home — this file must not carry its own copy of either.
static double jsonToDouble(const QJsonValue& val, double defaultVal = 0.0) {
    return profileJsonToDouble(val, defaultVal);
}

QJsonObject ProfileFrame::toJson() const {
    // Canonical DE1 v2 serialization: numeric fields are string-encoded, matching
    // de1app / the tablet / Visualizer / Decaid. Decenza's own import stays
    // dual-tolerant via jsonToDouble(), so string output round-trips losslessly.
    QJsonObject obj;
    obj["name"] = name;
    obj["temperature"] = ProfileJson::enc(temperature, ProfileJson::Temperature);
    obj["sensor"] = sensor;
    obj["pump"] = pump;
    obj["transition"] = transition;
    obj["pressure"] = ProfileJson::enc(pressure, ProfileJson::Pressure);
    obj["flow"] = ProfileJson::enc(flow, ProfileJson::Flow);
    obj["seconds"] = ProfileJson::enc(seconds, ProfileJson::Seconds);
    obj["volume"] = ProfileJson::enc(volume, ProfileJson::Volume);

    // Weight is app-side only: never in the exit object, only the standalone "weight" key below
    if (exitIf && !exitType.isEmpty()) {
        QJsonObject exitObj;
        if (exitType == "pressure_over") {
            exitObj["type"] = QStringLiteral("pressure");
            exitObj["condition"] = QStringLiteral("over");
            exitObj["value"] = ProfileJson::enc(exitPressureOver, ProfileJson::Pressure);
        } else if (exitType == "pressure_under") {
            exitObj["type"] = QStringLiteral("pressure");
            exitObj["condition"] = QStringLiteral("under");
            exitObj["value"] = ProfileJson::enc(exitPressureUnder, ProfileJson::Pressure);
        } else if (exitType == "flow_over") {
            exitObj["type"] = QStringLiteral("flow");
            exitObj["condition"] = QStringLiteral("over");
            exitObj["value"] = ProfileJson::enc(exitFlowOver, ProfileJson::Flow);
        } else if (exitType == "flow_under") {
            exitObj["type"] = QStringLiteral("flow");
            exitObj["condition"] = QStringLiteral("under");
            exitObj["value"] = ProfileJson::enc(exitFlowUnder, ProfileJson::Flow);
        } else if (exitType != "weight") {
            DIAG_WARN(PROFILES, "ProfileFrame") << "toJson: unrecognized exitType" << exitType;
        }
        if (!exitObj.isEmpty()) obj["exit"] = exitObj;
    }

    // Omit when zero: Decaid reads an absent weight as "no weight exit"
    // (parseOptionalDouble → null), so omitting is the correct semantic.
    if (exitWeight > 0) obj["weight"] = ProfileJson::enc(exitWeight, ProfileJson::Weight);

    // Always saved for round-trip fidelity
    // (D-Flow profiles set range to 0.2 even when limiter value is 0)
    QJsonObject limiterObj;
    limiterObj["value"] = ProfileJson::enc(maxFlowOrPressure, ProfileJson::Limiter);
    limiterObj["range"] = ProfileJson::enc(maxFlowOrPressureRange, ProfileJson::Limiter);
    obj["limiter"] = limiterObj;

    if (!popup.isEmpty()) {
        obj["popup"] = popup;
    }

    return obj;
}

const QSet<QString>& ProfileFrame::knownJsonKeys() {
    static const QSet<QString> k = {
        // The 13 canonical keys, as written by de1app, Decaid and ourselves.
        // `exit` and `limiter` are nested objects; their inner fields are read by
        // fromJson below and are not listed here.
        QStringLiteral("name"),        QStringLiteral("pump"),
        QStringLiteral("sensor"),      QStringLiteral("transition"),
        QStringLiteral("temperature"), QStringLiteral("pressure"),
        QStringLiteral("flow"),        QStringLiteral("seconds"),
        QStringLiteral("volume"),      QStringLiteral("weight"),
        QStringLiteral("exit"),        QStringLiteral("limiter"),
        QStringLiteral("popup"),

        // The flat de1app-style spellings of the same exit/limiter data. Our own
        // MCP surface and older files use these instead of the nested objects, so
        // they are equally "known" — same meaning, different encoding.
        QStringLiteral("exit_if"),             QStringLiteral("exit_type"),
        QStringLiteral("exit_pressure_over"),  QStringLiteral("exit_pressure_under"),
        QStringLiteral("exit_flow_over"),      QStringLiteral("exit_flow_under"),
        QStringLiteral("exit_weight"),
        QStringLiteral("max_flow_or_pressure"),
        QStringLiteral("max_flow_or_pressure_range"),
    };
    return k;
}

QStringList ProfileFrame::unknownJsonKeys(const QJsonObject& json) {
    QStringList unknown;
    const QSet<QString>& known = knownJsonKeys();
    for (auto it = json.constBegin(); it != json.constEnd(); ++it) {
        if (!known.contains(it.key()))
            unknown << it.key();
    }
    unknown.sort();
    return unknown;
}

namespace {

// knownJsonKeys() lists `exit` and `limiter` as whole keys, so unknownJsonKeys()
// never looks inside: an `exit: {type, value, condition, tolerance}` from a future
// app version would drop `tolerance` silently.
//
// Warns rather than invalidating, deliberately: no profile we have examined — 93
// shipped, 93 golden, 96 Decaid, 371 exit objects — carries such a key, so a
// refusal path would be written blind. The warning makes the case diagnosable in
// the field. Phrased for whoever reads the log, often a user's own AI over MCP.
void warnUnmodelledNestedKeys(const QJsonObject& nested, const char* which,
                              const QSet<QString>& read)
{
    QStringList unmodelled;
    for (auto it = nested.constBegin(); it != nested.constEnd(); ++it) {
        if (!read.contains(it.key()))
            unmodelled << it.key();
    }
    if (unmodelled.isEmpty())
        return;
    unmodelled.sort();
    DIAG_WARN(PROFILES, "ProfileFrame").noquote()
        << QStringLiteral("fromJson: the '%1' object in this step carries "
                          "setting(s) this build does not read: %2. They are being IGNORED, "
                          "so this frame may brew differently than the profile describes. "
                          "The profile was still loaded. Please report this with the profile "
                          "attached — it means another app writes a frame setting Decenza "
                          "does not implement yet.")
               .arg(QLatin1String(which), unmodelled.join(QStringLiteral(", ")));
}

// True for a value that is present but blank — de1app / Visualizer notation for
// "this frame does not use this setpoint". Distinct from absent (key missing)
// and from unparseable ("abc"), both of which must keep warning.
bool isBlankSetpoint(const QJsonValue& val) {
    return val.isString() && val.toString().trimmed().isEmpty();
}

}  // namespace

ProfileFrame ProfileFrame::fromJson(const QJsonObject& json) {
    ProfileFrame frame;
    frame.name = json["name"].toString();
    frame.temperature = jsonToDouble(json["temperature"], 93.0);
    frame.sensor = json["sensor"].toString("coffee");
    frame.pump = json["pump"].toString("pressure");
    frame.transition = json["transition"].toString("fast");
    // A frame drives EITHER pressure or flow, and de1app / the Visualizer write
    // the unused one as "" rather than omitting it. That blank is inapplicable,
    // not lost, so reading it must not warn — one reporter's log carried 128
    // "failed to parse string" lines from a single library browse (#1658).
    //
    // Scoped to the field the pump says is unused. Anything else blank — a FLOW
    // frame's empty `flow`, an empty `seconds` — still warns, because there a
    // real value was lost. The resulting value is the same default either way.
    const bool flowDriven = frame.pump == QStringLiteral("flow");
    frame.pressure = (flowDriven && isBlankSetpoint(json["pressure"]))
                         ? 9.0 : jsonToDouble(json["pressure"], 9.0);
    frame.flow = (!flowDriven && isBlankSetpoint(json["flow"]))
                     ? 2.0 : jsonToDouble(json["flow"], 2.0);
    frame.seconds = jsonToDouble(json["seconds"], 30.0);
    frame.volume = jsonToDouble(json["volume"], 0.0);

    QJsonObject exitObj = json["exit"].toObject();
    if (!exitObj.isEmpty()) {
        static const QSet<QString> exitRead = {QStringLiteral("type"),
                                               QStringLiteral("value"),
                                               QStringLiteral("condition")};
        warnUnmodelledNestedKeys(exitObj, "exit", exitRead);
        frame.exitIf = true;
        QString exitType = exitObj["type"].toString();
        double exitValue = jsonToDouble(exitObj["value"]);
        QString exitCondition = exitObj["condition"].toString("over");

        if (exitType == "pressure") {
            if (exitCondition == "over") {
                frame.exitType = "pressure_over";
                frame.exitPressureOver = exitValue;
            } else if (exitCondition == "under") {
                frame.exitType = "pressure_under";
                frame.exitPressureUnder = exitValue;
            } else {
                DIAG_WARN(PROFILES, "ProfileFrame").noquote()
                    << QStringLiteral("fromJson: exit condition '%1' (type '%2') is "
                                      "not one this build understands, so it is being treated as "
                                      "'over'. If the profile meant 'under', this frame will exit "
                                      "on the WRONG side of its threshold — ending early or not at "
                                      "all. The profile was still loaded. Please report this.")
                           .arg(exitCondition, exitType);
                frame.exitType = "pressure_over";
                frame.exitPressureOver = exitValue;
            }
        } else if (exitType == "flow") {
            if (exitCondition == "over") {
                frame.exitType = "flow_over";
                frame.exitFlowOver = exitValue;
            } else if (exitCondition == "under") {
                frame.exitType = "flow_under";
                frame.exitFlowUnder = exitValue;
            } else {
                DIAG_WARN(PROFILES, "ProfileFrame").noquote()
                    << QStringLiteral("fromJson: exit condition '%1' (type '%2') is "
                                      "not one this build understands, so it is being treated as "
                                      "'over'. If the profile meant 'under', this frame will exit "
                                      "on the WRONG side of its threshold — ending early or not at "
                                      "all. The profile was still loaded. Please report this.")
                           .arg(exitCondition, exitType);
                frame.exitType = "flow_over";
                frame.exitFlowOver = exitValue;
            }
        } else if (exitType == "weight") {
            frame.exitType = "weight";
            frame.exitWeight = exitValue;
        } else {
            DIAG_WARN(PROFILES, "ProfileFrame").noquote()
                << QStringLiteral("fromJson: exit type '%1' is not one this build "
                                  "understands (expected pressure, flow or weight), so this "
                                  "frame's exit condition is being DROPPED — it will run its full "
                                  "duration instead of ending early. The profile was still loaded. "
                                  "Please report this with the profile attached.")
                       .arg(exitType);
            frame.exitIf = false;
        }
    } else {
        // Legacy Decenza format, pre-migration
        frame.exitIf = json["exit_if"].toBool(false);
        frame.exitType = json["exit_type"].toString();
        if (frame.exitIf && !frame.exitType.isEmpty()
            && frame.exitType != "pressure_over" && frame.exitType != "pressure_under"
            && frame.exitType != "flow_over" && frame.exitType != "flow_under"
            && frame.exitType != "weight") {
            DIAG_WARN(PROFILES, "ProfileFrame").noquote()
                << QStringLiteral("fromJson: legacy exit_type '%1' is not one this "
                                  "build understands, so this frame's exit condition is being "
                                  "DROPPED — it will run its full duration instead of ending "
                                  "early. The profile was still loaded. Please report this with "
                                  "the profile attached.")
                       .arg(frame.exitType);
            frame.exitIf = false;
            frame.exitType.clear();
        }
        frame.exitPressureOver = jsonToDouble(json["exit_pressure_over"], 0.0);
        frame.exitPressureUnder = jsonToDouble(json["exit_pressure_under"], 0.0);
        frame.exitFlowOver = jsonToDouble(json["exit_flow_over"], 0.0);
        frame.exitFlowUnder = jsonToDouble(json["exit_flow_under"], 0.0);
    }

    // Weight exit is INDEPENDENT of exitIf — both can coexist on the same frame.
    // Never set exitIf/exitType here; weight is app-side only and must not override
    // the machine-side exit flag (e.g. exit_if=0 frames with weight exit would
    // otherwise round-trip as exitIf=true, causing perpetual "different" status).
    double weightExit = jsonToDouble(json["weight"], 0.0);
    if (weightExit <= 0) weightExit = jsonToDouble(json["exit_weight"], 0.0);
    if (weightExit > 0) {
        frame.exitWeight = weightExit;
    }

    QJsonObject limiterObj = json["limiter"].toObject();
    if (!limiterObj.isEmpty()) {
        static const QSet<QString> limiterRead = {QStringLiteral("value"),
                                                  QStringLiteral("range")};
        warnUnmodelledNestedKeys(limiterObj, "limiter", limiterRead);
        frame.maxFlowOrPressure = jsonToDouble(limiterObj["value"], 0.0);
        frame.maxFlowOrPressureRange = jsonToDouble(limiterObj["range"], 0.6);
    } else {
        frame.maxFlowOrPressure = jsonToDouble(json["max_flow_or_pressure"], 0.0);
        frame.maxFlowOrPressureRange = jsonToDouble(json["max_flow_or_pressure_range"], 0.6);
    }

    frame.popup = json["popup"].toString();

    return frame;
}

// Shared by fromTclList() and unknownTclKeys(), so the detector and the parser
// agree on what counts as a key.
static QList<QPair<QString, QString>> tclKeyValues(const QString& tclList) {
    QString cleaned = tclList.trimmed();

    if (cleaned.startsWith('{') && cleaned.endsWith('}')) {
        cleaned = cleaned.mid(1, cleaned.length() - 2);
    }

    // Pattern: word + whitespace + ({braced} OR "quoted" OR simple_word)
    static const QRegularExpression re(
        QStringLiteral("(\\w+)\\s+(?:\\{([^}]*)\\}|\"([^\"]*)\"|([^\\s]+))"));

    QList<QPair<QString, QString>> pairs;
    QRegularExpressionMatchIterator it = re.globalMatch(cleaned);
    while (it.hasNext()) {
        const QRegularExpressionMatch match = it.next();
        // Value is in capture group 2 (braced), 3 (quoted), or 4 (simple)
        QString value;
        if (!match.captured(2).isNull()) {
            value = match.captured(2);  // may be empty
        } else if (!match.captured(3).isEmpty()) {
            value = match.captured(3);
        } else {
            value = match.captured(4);
        }
        pairs.append({match.captured(1), value});
    }
    return pairs;
}

const QSet<QString>& ProfileFrame::knownTclKeys() {
    // EXACTLY the keys fromTclList's if/else chain reads — no more.
    //
    // This deliberately does NOT reuse knownJsonKeys(), a superset carrying
    // `exit`, `limiter` (nested JSON objects with no Tcl spelling) and
    // `exit_weight` (the JSON spelling; Tcl says `weight`). A .tcl frame carrying
    // `exit_weight 36` would pass as understood while fromTclList ignored it and
    // the shot ran past target weight.
    //
    // Every entry here must correspond to a branch in fromTclList;
    // tst_builtinprofileformat asserts that correspondence.
    static const QSet<QString> k = {
        QStringLiteral("name"),                QStringLiteral("temperature"),
        QStringLiteral("sensor"),              QStringLiteral("pump"),
        QStringLiteral("transition"),          QStringLiteral("pressure"),
        QStringLiteral("flow"),                QStringLiteral("seconds"),
        QStringLiteral("volume"),              QStringLiteral("weight"),
        QStringLiteral("popup"),               QStringLiteral("exit_if"),
        QStringLiteral("exit_type"),           QStringLiteral("exit_pressure_over"),
        QStringLiteral("exit_pressure_under"), QStringLiteral("exit_flow_over"),
        QStringLiteral("exit_flow_under"),     QStringLiteral("max_flow_or_pressure"),
        QStringLiteral("max_flow_or_pressure_range"),
    };
    return k;
}

QStringList ProfileFrame::malformedTclValues(const QString& tclList) {
    // `value.toDouble()` returns 0.0 for anything unparseable, and 0 is a legal
    // value for every one of these fields, so nothing downstream can tell the
    // difference. `pressure ninebar` becomes a 0-bar frame and `seconds 10s`
    // becomes a 0-second one, both silently. The likeliest real source is a
    // locale decimal comma ("9,5") from a European-authored profile.
    static const QSet<QString> numericKeys = {
        QStringLiteral("temperature"),         QStringLiteral("pressure"),
        QStringLiteral("flow"),                QStringLiteral("seconds"),
        QStringLiteral("volume"),              QStringLiteral("weight"),
        QStringLiteral("exit_pressure_over"),  QStringLiteral("exit_pressure_under"),
        QStringLiteral("exit_flow_over"),      QStringLiteral("exit_flow_under"),
        QStringLiteral("max_flow_or_pressure"),
        QStringLiteral("max_flow_or_pressure_range"),
    };

    QStringList bad;
    for (const auto& kv : tclKeyValues(tclList)) {
        if (!numericKeys.contains(kv.first))
            continue;
        // An empty value is ABSENT, not malformed — de1app omits the axis a
        // frame's pump does not drive, and `ifexists` yields "" for it.
        if (kv.second.trimmed().isEmpty())
            continue;
        bool ok = false;
        kv.second.toDouble(&ok);
        if (!ok)
            bad << kv.first + QStringLiteral("=") + kv.second;
    }
    bad.sort();
    return bad;
}

QStringList ProfileFrame::unknownTclKeys(const QString& tclList) {
    QStringList unknown;
    const QSet<QString>& known = knownTclKeys();
    for (const auto& kv : tclKeyValues(tclList)) {
        if (!known.contains(kv.first) && !unknown.contains(kv.first))
            unknown << kv.first;
    }
    unknown.sort();
    return unknown;
}

ProfileFrame ProfileFrame::fromTclList(const QString& tclList) {
    // Example: {exit_if 1 flow 2.0 volume 100 transition fast exit_flow_under 0.0
    //           temperature 93.0 name {preinfusion} pressure 1.0 sensor coffee
    //           pump pressure exit_type pressure_over popup {$weight} seconds 10}

    ProfileFrame frame;

    // A de1app frame omits the axis its pump does not drive — a pressure frame
    // carries no `flow` key at all. ProfileFrame's member defaults exist for the
    // EDITOR (a new frame starts at 9 bar / 2 mL/s) and must not stand in for an
    // absent key: 23 of the 89 stock .tcl files have such a frame, and 19 of the 93
    // built-ins had shipped the member default there. The DE1 ignores the inactive
    // axis, so only byte-level readers of our JSON saw the invented number.
    frame.pressure = 0.0;
    frame.flow = 0.0;

    for (const auto& kv : tclKeyValues(tclList)) {
        const QString& key = kv.first;
        const QString& value = kv.second;

        if (key == "name") {
            frame.name = value;
        } else if (key == "temperature") {
            frame.temperature = value.toDouble();
        } else if (key == "sensor") {
            frame.sensor = value;
        } else if (key == "pump") {
            frame.pump = value;
        } else if (key == "transition") {
            frame.transition = (value == "smooth" || value == "slow") ? "smooth" : "fast";
        } else if (key == "pressure") {
            frame.pressure = value.toDouble();
        } else if (key == "flow") {
            frame.flow = value.toDouble();
        } else if (key == "seconds") {
            frame.seconds = value.toDouble();
        } else if (key == "volume") {
            frame.volume = value.toDouble();
        } else if (key == "exit_if") {
            frame.exitIf = (value == "1" || value == "true");
        } else if (key == "exit_type") {
            frame.exitType = value;
        } else if (key == "exit_pressure_over") {
            frame.exitPressureOver = value.toDouble();
        } else if (key == "exit_pressure_under") {
            frame.exitPressureUnder = value.toDouble();
        } else if (key == "exit_flow_over") {
            frame.exitFlowOver = value.toDouble();
        } else if (key == "exit_flow_under") {
            frame.exitFlowUnder = value.toDouble();
        } else if (key == "max_flow_or_pressure") {
            frame.maxFlowOrPressure = value.toDouble();
        } else if (key == "max_flow_or_pressure_range") {
            frame.maxFlowOrPressureRange = value.toDouble();
        } else if (key == "weight") {
            // App-side weight exit, INDEPENDENT of exit_if (see fromJson): a de1app
            // frame can have exit_if 0 with weight > 0.
            double weightVal = value.toDouble();
            if (weightVal > 0) {
                frame.exitWeight = weightVal;
            }
        } else if (key == "popup") {
            if (!value.isEmpty()) {
                frame.popup = value;
            }
        }
    }

    return frame;
}

QString ProfileFrame::toTclList() const {
    auto tclVal = [](const QString& s) -> QString {
        if (s.isEmpty()) return QStringLiteral("{}");
        if (s.contains(' ') || s.contains('{') || s.contains('}'))
            return QStringLiteral("{%1}").arg(s);
        return s;
    };

    QStringList parts;
    parts << QStringLiteral("name") << tclVal(name);
    parts << QStringLiteral("temperature") << QString::number(temperature, 'f', 2);
    parts << QStringLiteral("sensor") << sensor;
    parts << QStringLiteral("pump") << pump;
    parts << QStringLiteral("transition") << transition;
    parts << QStringLiteral("pressure") << QString::number(pressure, 'f', 2);
    parts << QStringLiteral("flow") << QString::number(flow, 'f', 2);
    parts << QStringLiteral("seconds") << QString::number(seconds, 'f', 2);
    parts << QStringLiteral("volume") << QString::number(volume, 'f', 1);
    parts << QStringLiteral("exit_if") << (exitIf ? QStringLiteral("1") : QStringLiteral("0"));
    parts << QStringLiteral("exit_type") << tclVal(exitType);
    parts << QStringLiteral("exit_pressure_over") << ProfileJson::enc(exitPressureOver, ProfileJson::Pressure);
    parts << QStringLiteral("exit_pressure_under") << ProfileJson::enc(exitPressureUnder, ProfileJson::Pressure);
    parts << QStringLiteral("exit_flow_over") << ProfileJson::enc(exitFlowOver, ProfileJson::Flow);
    parts << QStringLiteral("exit_flow_under") << ProfileJson::enc(exitFlowUnder, ProfileJson::Flow);
    parts << QStringLiteral("max_flow_or_pressure") << ProfileJson::enc(maxFlowOrPressure, ProfileJson::Limiter);
    parts << QStringLiteral("max_flow_or_pressure_range") << ProfileJson::enc(maxFlowOrPressureRange, ProfileJson::Limiter);
    parts << QStringLiteral("weight") << ProfileJson::enc(exitWeight, ProfileJson::Weight);
    parts << QStringLiteral("popup") << tclVal(popup);

    return QStringLiteral("{%1}").arg(parts.join(' '));
}

uint8_t ProfileFrame::computeFlags() const {
    // IgnoreLimit controls the HEADER-level MinimumPressure/MaximumFlow limits,
    // NOT the per-frame extension frame limiters. De1app always sets this flag.
    // Extension frames (max_flow_or_pressure) work independently.
    uint8_t flags = DE1::FrameFlag::IgnoreLimit;

    if (pump == "flow") {
        flags |= DE1::FrameFlag::CtrlF;
    }

    if (sensor == "water") {
        flags |= DE1::FrameFlag::TMixTemp;
    }

    if (transition == "smooth") {
        flags |= DE1::FrameFlag::Interpolate;
    }

    if (exitIf) {
        if (exitType == "pressure_under") {
            flags |= DE1::FrameFlag::DoCompare;
            // DC_GT = 0 (less than), DC_CompF = 0 (pressure)
        } else if (exitType == "pressure_over") {
            flags |= DE1::FrameFlag::DoCompare | DE1::FrameFlag::DC_GT;
        } else if (exitType == "flow_under") {
            flags |= DE1::FrameFlag::DoCompare | DE1::FrameFlag::DC_CompF;
        } else if (exitType == "flow_over") {
            flags |= DE1::FrameFlag::DoCompare | DE1::FrameFlag::DC_GT | DE1::FrameFlag::DC_CompF;
        }
    }

    return flags;
}

double ProfileFrame::getSetVal() const {
    return (pump == "flow") ? flow : pressure;
}

double ProfileFrame::getTriggerVal() const {
    if (!exitIf) return 0.0;

    if (exitType == "pressure_under") return exitPressureUnder;
    if (exitType == "pressure_over") return exitPressureOver;
    if (exitType == "flow_under") return exitFlowUnder;
    if (exitType == "flow_over") return exitFlowOver;

    return 0.0;
}
