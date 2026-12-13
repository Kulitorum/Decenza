#pragma once

#include <QLatin1String>
#include <QList>
#include <QString>

// The registry of log subsystem markers.
//
// Every line in a registered subsystem starts with its marker, then a tag naming
// its source, so one search on the marker returns the subsystem's story from a
// submitted log:
//
//     [Scale][BLE AcaiaScale] tare sent
//     [DE1][USB] Probing cu.usbmodem1234
//
// Adding a subsystem is two edits, both here: a DECENZA_LOG_MARKER_<NAME> literal
// and a DECENZA_LOG_SUBSYSTEMS row. The MCP debug_get_log description is built from
// that table, so never restate the list elsewhere. scripts/check_log_markers.py
// parses these literals and runs per PR. A marker is a published name: renaming
// one breaks every saved query and filter built on it.
//
// ---- Tiers -----------------------------------------------------------------
//
// Pick a tier by WHO needs the line, not by how important it feels:
//
//   DEBUG  developer detail: protocol frames, per-poll state, parse internals
//   INFO   what a USER may need: lifecycle, discovery, connect/disconnect,
//          transport choice and fallback, scheduling, the outcome of a decision
//   WARN+  problems: failures, timeouts, unreachable peers, rejected data
//
// The connections views (SubsystemLogView.qml) and debug_get_log at minLevel INFO
// show INFO and above. Both mistakes are silent: a user-facing line left at DEBUG
// vanishes from its view, and chatter promoted to INFO buries it. A helper family
// missing a tier makes that choice for its callers, so add the tier instead.
//
// ---- Suffixes in the per-subsystem headers ---------------------------------
//
//   _TAGGED   writes the line and emits logMessage(QString), which must be in scope
//   _STDERR   writes the line only: free functions, static helpers, worker threads,
//             JNI shims, and const members (our logMessage signals are non-const)
//   _DYN      the tag is a runtime QString (see DECENZA_SUBSYS_LOG_STDERR_DYN)
//   _STREAM   a stream, for sites that interleave several values
//
// Every form reaches the log views, which read the system log by marker. Apply
// markers and tiers only inside a helper, and alias a helper per file rather than
// copying its body: #define ACAIA_LOG(msg) SCALE_LOG("AcaiaScale", msg).
// docs/CLAUDE_MD/LOGGING.md has the full guide.

// Marker literals. Usable inside string-literal concatenation, which is how
// the logging macros stamp them, so the token itself lives here exactly once.
#define DECENZA_LOG_MARKER_SCALE         "Scale"
#define DECENZA_LOG_MARKER_DE1           "DE1"
#define DECENZA_LOG_MARKER_REFRACTOMETER "Refractometer"
#define DECENZA_LOG_MARKER_PORTAL "PORTAL"
#define DECENZA_LOG_MARKER_BLUETOOTH     "Bluetooth"
#define DECENZA_LOG_MARKER_SAW           "SAW"
#define DECENZA_LOG_MARKER_FONT          "Font"
#define DECENZA_LOG_MARKER_NETWORK       "Network"
#define DECENZA_LOG_MARKER_SCREENSAVER   "Screensaver"
#define DECENZA_LOG_MARKER_THEME         "Theme"
#define DECENZA_LOG_MARKER_STORAGE       "Storage"
#define DECENZA_LOG_MARKER_EQUIPMENT     "Equipment"
#define DECENZA_LOG_MARKER_MCP           "MCP"
#define DECENZA_LOG_MARKER_CALIBRATION   "Calibration"
#define DECENZA_LOG_MARKER_AUTOSLEEP     "AutoSleep"
#define DECENZA_LOG_MARKER_AUTOLOAD      "AutoLoad"
#define DECENZA_LOG_MARKER_KEYBOARD      "Keyboard"
#define DECENZA_LOG_MARKER_APP           "App"
#define DECENZA_LOG_MARKER_ACCESSIBILITY "Accessibility"
#define DECENZA_LOG_MARKER_BEANBASE     "BeanBase"
#define DECENZA_LOG_MARKER_BATTERY      "Battery"
#define DECENZA_LOG_MARKER_MEMORY       "Memory"
#define DECENZA_LOG_MARKER_AI           "AI"
#define DECENZA_LOG_MARKER_SHOT         "Shot"
#define DECENZA_LOG_MARKER_STEAM        "Steam"
#define DECENZA_LOG_MARKER_PROFILES     "Profiles"
#define DECENZA_LOG_MARKER_RECIPES      "Recipes"
#define DECENZA_LOG_MARKER_VISUALIZER   "Visualizer"
#define DECENZA_LOG_MARKER_DECENT       "Decent"
#define DECENZA_LOG_MARKER_RUNTIME      "Runtime"

// The registry. Each row: (marker literal, what the subsystem covers).
// The description is user/assistant-facing — it reaches the MCP tool
// description verbatim, so write it for someone who has never read this code.
#define DECENZA_LOG_SUBSYSTEMS(X)                                              \
    X(DECENZA_LOG_MARKER_BATTERY, "Tablet charging: policy commands and observed power state") \
    X(DECENZA_LOG_MARKER_MEMORY, "Memory samples, object lifetimes and file descriptor dumps") \
    X(DECENZA_LOG_MARKER_AI, "AI advice and conversations: selected provider/model, request stages and usable outcomes. Bag operations belong to BeanBase") \
    X(DECENZA_LOG_MARKER_SHOT, "Shot lifecycle, frame transitions, timers and extraction display; weight-stop decisions remain under SAW") \
    X(DECENZA_LOG_MARKER_STEAM, "Steam sessions, pitcher capture and steam health") \
    X(DECENZA_LOG_MARKER_PROFILES, "Profile loading, saving, conversion and import") \
    X(DECENZA_LOG_MARKER_RECIPES, "Recipe storage, activation, overrides and start refusals; scheduled profile reload remains under AutoLoad") \
    X(DECENZA_LOG_MARKER_VISUALIZER, "Visualizer uploads, imports and coffee-management synchronization") \
    X(DECENZA_LOG_MARKER_DECENT, "Decent account (decentespresso.com): linking, sign-in state and shot uploads to the account. Separate from Visualizer, which is a different service") \
    X(DECENZA_LOG_MARKER_RUNTIME, "Framework and unattributed diagnostics, with supplied category and source location when available. Does not imply first-party source conformance") \
    X(DECENZA_LOG_MARKER_SCALE,                                                \
      "Scales: BLE, WiFi and USB drivers, their transports, and scale "         \
      "discovery")                                                             \
    X(DECENZA_LOG_MARKER_DE1,                                                  \
      "The espresso machine: its BLE and serial transports, USB discovery, "    \
      "permissions and connection lifecycle")                                  \
    X(DECENZA_LOG_MARKER_PORTAL, "Belka PORTAL connection and raw measurement diagnostics") \
    X(DECENZA_LOG_MARKER_REFRACTOMETER,                                        \
      "DiFluid R1/R2 refractometers. Separate from Scale because these are a "  \
      "different instrument answering different questions, even though they "    \
      "share the scale BLE transports and appear in the same connections view") \
    X(DECENZA_LOG_MARKER_BLUETOOTH,                                            \
      "The local Bluetooth radio itself: adapter power state, wedge detection "  \
      "and automatic recovery, and platform capability problems. Separate from " \
      "Scale and DE1 because it is BENEATH both — when the adapter is off or "   \
      "wedged, neither device can connect, and attributing that to one of them " \
      "sends a reader looking for a fault in the wrong place")                   \
    X(DECENZA_LOG_MARKER_SAW,                                                  \
      "Stop-at-weight: deciding when to stop a shot so it lands on the target "  \
      "weight, and learning each profile+scale pair's drip and lag from past "   \
      "shots. Answers \"why did my shot stop where it did\" and \"why is it "    \
      "consistently over or under\". Separate from Scale, which answers whether " \
      "the weight readings arrived at all — a correct reading the stop logic "   \
      "then acts on wrongly is a different fault from a reading that never came") \
    X(DECENZA_LOG_MARKER_FONT,                                                 \
      "Font loading and text rendering: which bundled families registered, "     \
      "which text fell back to a platform font, and glyph-coverage problems. "   \
      "Users report these as layout or language bugs, so this is the first "     \
      "thing to check for clipped or garbled text in a non-Latin locale")       \
    X(DECENZA_LOG_MARKER_NETWORK,                                              \
      "LAN reachability, ShotServer/REST, MQTT and relay transport, and the "      \
      "remote-access listener and Tailscale tunnel that serve the MCP connector "  \
      "and Remote Web Access. Device links retain Scale/DE1; Visualizer "          \
      "synchronization has its own owner")                                         \
    X(DECENZA_LOG_MARKER_SCREENSAVER,                                            \
      "The screensaver: when it engages and releases, screen dimming and "        \
      "brightness restore, the idle timer, and video playback. Users report "     \
      "these as \"the screen went dark mid-shot\" or \"it never woke up\", and "  \
      "the answer is usually which of several independent things (idle timer, "   \
      "brightness, video) did or did not fire")                                   \
    X(DECENZA_LOG_MARKER_STORAGE,                                              \
      "Database reads/writes, missing rows versus SQL failures, exports, backups, " \
      "restores, migrations and worker draining. Equipment identity decisions "  \
      "remain under Equipment; bag and recipe operations use their own owners") \
    X(DECENZA_LOG_MARKER_THEME,                                                  \
      "Appearance: theme selection and switching, custom colours, background "    \
      "images and presets, and per-role font-size overrides. Separate from Font, " \
      "which is about which typeface actually resolved — a size the user chose "  \
      "and a family the platform substituted are different faults with the same " \
      "symptom of text that looks wrong")                                          \
    X(DECENZA_LOG_MARKER_EQUIPMENT,                                                \
      "Equipment packages — the grinder, basket and puck prep a shot was pulled "  \
      "on. Answers \"why does the app think I have a new grinder\" and \"where "   \
      "did my grind history go\": whether an identity edit was applied in place, " \
      "forked a new package, or merged into an existing one, plus explicit "       \
      "package merges and the one-time repair of packages an older build split. "  \
      "A fork is what detaches a grinder's shot history, so the line naming that " \
      "decision is the first thing to read when history appears to have vanished") \
    X(DECENZA_LOG_MARKER_MCP,                                                      \
      "The MCP server an AI assistant connects through: sessions and their "       \
      "protocol-version negotiation, tool calls that were refused before they "     \
      "ran (rate limit, access level, a confirmation the user denied or that a "    \
      "newer request superseded), and responses "                                 \
      "dropped because the client went away. Answers \"my assistant says it "       \
      "can't see the machine\" and \"it claimed it started a shot and nothing "     \
      "happened\". Note a tool that RAN and failed reports that to the assistant "  \
      "in its own reply rather than here — this marker carries what the server "    \
      "decided, not what a tool computed")                                         \
    X(DECENZA_LOG_MARKER_CALIBRATION,                                              \
      "Auto flow calibration: the steady window each shot was measured over, the " \
      "ideal it produced, and every reason a shot produced none (window not "      \
      "steady, mixed pump modes, flow missed the frame's target, machine and "     \
      "scale disagreed). Then the batch: which shots accumulated, the median, "    \
      "and whether the multiplier moved or sat inside the deadband. Answers "      \
      "\"why did my flow calibration change\" and, more often, \"why does it "    \
      "never change\" — which for a profile that never reaches its target flow "   \
      "is permanent and not visible from any single shot. ALSO sensor "            \
      "calibration, tagged Wizard and Sensor: whether a run was measured, held "   \
      "or never held, and every correction written to the machine's pressure or "  \
      "temperature sensor with the pair it was computed from. Answers \"why "      \
      "can I not apply a correction\" and \"did my correction actually land\"")                                         \
    X(DECENZA_LOG_MARKER_ACCESSIBILITY,                                            \
      "Where a screen-reader announcement went, and why: the platform path when "  \
      "a reader is active, the app's own TTS when it is not, and the silent and "  \
      "dropped paths with the reason. Also TTS engine setup and the legacy "       \
      "settings-store migration. Answers \"TalkBack says nothing on this "         \
      "screen\" and \"it speaks twice\" — questions no other marker can, because " \
      "the announcement either reached the platform or it did not, and only "      \
      "these lines say which. Third-party readers matter here: #1300's reporter "  \
      "used TalkMan under TalkBack's class name, so the route a line reports is "  \
      "worth more than any assumption about which reader is installed")            \
    X(DECENZA_LOG_MARKER_BEANBASE,                                                 \
      "Where a coffee bag's details and photo came from, and why one of them is "  \
      "missing. The bag's product URL is the spine: whether it still resolves, "   \
      "whether a dead one was recovered from the Internet Archive, and what "      \
      "reading that page filled in or corrected. Answers \"why is there no "      \
      "picture on this bag\" and \"why did Get info do nothing\", usually the "    \
      "same fault seen twice - a URL that 404s takes the photo and the details "   \
      "with it. The automatic product-page search records which condition "        \
      "declined it, because a silent gate is indistinguishable from a broken "     \
      "button")                                                                    \
    X(DECENZA_LOG_MARKER_AUTOSLEEP,                                                \
      "Why the app did or did not put the machine to sleep on its own: the "       \
      "inactivity countdown starting and being reset, a scheduled stay-awake "     \
      "window holding sleep off, the auto-wake firing, and a sleep asked for "     \
      "remotely over MQTT or the REST API. Answers \"my machine went to sleep "    \
      "mid-session\" and \"it never sleeps any more\". The countdown reaching "   \
      "zero inside a stay-awake window is reported ONCE per window, not once a "   \
      "minute — a repeat there says nothing the first line did not. OUTCOMES are "\
      "INFO (slept, stayed awake, woke, remote request); the countdown's own "    \
      "bookkeeping stays DEBUG, because a line per phase change and per touch is "\
      "the firehose this tier exists to keep off the screen)")                    \
    X(DECENZA_LOG_MARKER_AUTOLOAD,                                                 \
      "Why the loaded profile changed without anyone choosing it: the idle "       \
      "countdown that reverts to the pinned profile, and the revert that runs "    \
      "when the machine wakes from sleep. Answers \"my profile changed by "        \
      "itself\", which is otherwise indistinguishable from a mis-tap")            \
    X(DECENZA_LOG_MARKER_KEYBOARD,                                                 \
      "Physical-keyboard shortcuts: which key was pressed, what it tried to "      \
      "start, and the reason a press did nothing (machine not ready, GHC "         \
      "active, wrong phase). Answers \"the E key stopped starting shots\", "      \
      "where the press itself is invisible and the refusal is the whole story")   \
    X(DECENZA_LOG_MARKER_APP,                                                      \
      "App startup/shutdown, settings, translations, location/weather, updates, "  \
      "widgets and general UI housekeeping. Machine operations use their own "   \
      "owners; Accessibility and Font remain separately searchable")

// ---- The one place a log line's shape is built -------------------------
//
// Per-subsystem headers alias these. `marker` and `tag` are string LITERALS; `qFn`
// is qDebug, qInfo or qWarning. One call writes and emits, so a site cannot
// describe its event two ways (usbscalemanager.cpp drifted at 21 of 73 sites).
#define DECENZA_SUBSYS_LOG(marker, tag, msg, qFn) do { \
    QString _msg = DecenzaLog::prefix(QLatin1String(marker), QLatin1String(tag)) + QLatin1Char(' ') + (msg); \
    qFn().noquote() << _msg; \
    emit logMessage(_msg); \
} while(0)

#define DECENZA_SUBSYS_LOG_STDERR(marker, tag, msg, qFn) \
    qFn().noquote() << (DecenzaLog::prefix(QLatin1String(marker), QLatin1String(tag)) + QLatin1Char(' ') + (msg))

// Stream form, for sites that interleave several values apiece (mdnsresolver's
// per-packet traces). It cannot emit: a stream has no single QString to hand on.
#define DECENZA_SUBSYS_STREAM(marker, tag, qFn) \
    (qFn().noquote() << DecenzaLog::prefix(QLatin1String(marker), QLatin1String(tag)))

// For an operation whose registered owner is captured at dispatch (bag AI and
// advisor AI use the same provider implementation). The owner is never inferred
// from its response text.
#define DECENZA_SUBSYS_VALUE_STREAM(marker, tag, qFn) \
    (qFn().noquote() << DecenzaLog::prefix((marker), QLatin1String(tag)))

// As DECENZA_SUBSYS_LOG_STDERR, but `tag` is a runtime QString. Only for a helper
// logging on behalf of SEVERAL sources: BLEManager's forwarders carry main.cpp's
// reconnect-ladder lines, and a hard-coded "BLEManager" tag would misattribute
// them. Prefer the literal form everywhere else.
#define DECENZA_SUBSYS_LOG_STDERR_DYN(marker, tag, msg, qFn) \
    qFn().noquote() << (DecenzaLog::prefix(QLatin1String(marker), (tag)) + QLatin1Char(' ') + (msg))

// ---- Canonical wording for the shared BLE device lifecycle ------------
//
// Every scale and refractometer driver reports these events in the same words, so
// comparing two models' logs does not start with deciding whether two sentences
// mean the same thing. Anything model-specific stays a literal at the call site.
#define DECENZA_BLE_MSG_TRANSPORT_CONNECTED \
    QStringLiteral("Transport connected, starting service discovery")
#define DECENZA_BLE_MSG_TRANSPORT_DISCONNECTED \
    QStringLiteral("Transport disconnected")
// A teardown the app asked for, logged by the transport itself (Qt and CoreBluetooth).
#define DECENZA_BLE_MSG_APP_DISCONNECT \
    QStringLiteral("Disconnecting (requested by the app)")
#define DECENZA_BLE_MSG_DUPLICATE_CHARACTERISTICS \
    QStringLiteral("Characteristics already set up, ignoring duplicate callback")
// The connect moment — the one INFO line a user looks for, so it reads the same
// for every model. `trigger` names what proved the scale live (a weight frame, a
// status frame), because that part legitimately differs.
#define DECENZA_BLE_MSG_CONNECTED(trigger) \
    QStringLiteral("Reporting connected (%1)").arg(trigger)
#define DECENZA_BLE_MSG_NOTIFY_SCHEDULED(ms) \
    QStringLiteral("Scheduling notification enable in %1 ms").arg(ms)
// For a disconnect/error callback that fires both on a link that worked and then
// dropped and on a connect attempt that never became usable: two diagnoses the
// canonical line cannot tell apart. Appends only when `ready` is false.
#define DECENZA_BLE_MSG_INCOMPLETE_SUFFIX(ready) \
    ((ready) ? QString() : QStringLiteral(" (connect attempt never reached ready)"))

namespace DecenzaLog {

struct Subsystem {
    const char* marker;       // bare token, e.g. "Scale"
    const char* description;  // what it covers, for humans and assistants
};

// The registered subsystems, in documentation order.
inline QList<Subsystem> subsystems()
{
#define DECENZA_LOG_SUBSYSTEM_ROW(marker, description) Subsystem{marker, description},
    return QList<Subsystem>{DECENZA_LOG_SUBSYSTEMS(DECENZA_LOG_SUBSYSTEM_ROW)};
#undef DECENZA_LOG_SUBSYSTEM_ROW
}

// The bracketed form to filter a log on: "Scale" -> "[Scale]".
// Callers filter with this rather than composing brackets themselves, so the
// view and the MCP tools cannot disagree about the shape of the token.
inline QString markerFilter(const char* marker)
{
    return QLatin1String("[") + QLatin1String(marker) + QLatin1String("]");
}

// Shared by the QML entry points and capture-boundary fallback. Never guesses an
// owner from message wording; callers must supply a registered identifier.
inline bool isRegistered(const QString& marker)
{
#define DECENZA_LOG_MATCH(markerToken, description) if (marker == QLatin1String(markerToken)) return true;
    DECENZA_LOG_SUBSYSTEMS(DECENZA_LOG_MATCH)
#undef DECENZA_LOG_MATCH
    return false;
}

inline QString prefix(const QString& marker, const QString& tag)
{
    return QLatin1String("[") + marker + QLatin1String("][") + tag + QLatin1Char(']');
}

} // namespace DecenzaLog
