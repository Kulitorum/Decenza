# MCP Server for Decenza

AI assistants (Claude, ChatGPT, Codex) read and control the app over the Model Context Protocol, on the
ShotServer's HTTP listener at `/mcp`. The user turns it on and picks its access and confirmation levels in
Settings → AI.

**A tool is a thin call to a service.** The app's screens and the web client work through the services in
`src/remote/` (contracts `*.rep`, host side `Native…Source`), and so do the tools: a tool names the service
operation, waits for its reply and words the answer. It holds no rule of its own. When a tool needs
something a service does not offer, add it to the service, where the screens get it too. What stays in
`src/mcp/`: tool descriptions, access and confirmation, and the reply's field names.

## Architecture

### Transport: Streamable HTTP

- **POST /mcp** — JSON-RPC 2.0 requests (initialize, tools/call, resources/read, etc.)
- **GET /mcp** — SSE stream for server-initiated notifications (resource changes)
- **DELETE /mcp** — terminate session
- Session tracked via `Mcp-Session` header (separate from auth cookies)

### Local HTTPS setup

The local listener serves the web app over HTTPS and redirects plain HTTP to it, except the JSON-RPC endpoint `/mcp`, which also answers plain HTTP: certificate-verifying MCP clients cannot follow a redirect to the self-signed port, so `http://<host>:8888/mcp` works without any trust setup. That traffic, including the API key when one is set, is unencrypted on the LAN; for a secure connection use the Tailscale HTTPS URL (`https://<node>.<tailnet>.ts.net`, see "Remote Access" below). `/mcp/setup` provides browser-downloadable installers that save the device certificate beside the client configuration and set `NODE_EXTRA_CA_CERTS` for `mcp-remote`; they do not modify system trust. Browser certificate approval alone does not configure Node. Reopen the guide and rerun setup after a host address/certificate change. The public MCP tunnel remains separate.

### Files

| File | Holds |
|---|---|
| `mcpserver.h/cpp` | JSON-RPC, sessions, SSE, rate limits, access and confirmation gates |
| `mcptoolregistry.h` | Tool definitions, action dispatch, argument checks |
| `mcpservices.h` | `McpServices`, everything a tool may call, and `mcpCallService()` / `mcpWhenLoaded()` / `mcpMachineControl()`, which send a request and wait for its own reply |
| `mcptools.h/cpp` | `registerMcpTools()`, the one registration `main.cpp` calls |
| `mcptools_*.cpp` | One file per subject |
| `mcpresources.cpp` | `decenza://` resources |

`main.cpp` fills one `McpServices` with the same service objects the screens are connected to. A test fills
only the fields its tool needs, usually with the real service over a temporary database, so a tool's test
lives in the test file of the service it calls.

## The tool surface is a budget

`tools/list` is sent in full to every client on every connection, and real clients **truncate it
silently**. ChatGPT exposed 87 of the app's 97 tools: `get_flow_calibration` and
`set_flow_calibration` simply did not exist for that user, while `clear_flow_calibration` from
the same trio did. Nothing in the app reported a problem, because nothing in the app had one.

Two causes, both now bounded by `scripts/check_mcp_tool_budget.py` in the per-PR
`text-invariants` job:

**Size.** The listing carried a base64 SVG icon per tool — 216 KB of a ~312 KB payload, measured — and 41 of 97 tools shipped the SAME 2292-byte generic fallback, because
`iconQrcForTool()` mapped a tool's NAME PREFIX to an icon and every `recipe_*`, `bag_*`,
`equipment_*`, `water_vessel_*`, `mqtt_*` and `ai_*` tool missed. Tools no longer emit `icons` at
any protocol version; resources still do (five records, five distinct icons). The check's
no-inline-`data:` rule is what stops it coming back, because nothing about 216 KB of base64 was
visible at the call site — it was one call to a helper.

**Count.** Every feature added tools; none folded them in. They are now 20, one per subject.

The four limits (30 tools, 500 chars per tool description, 120 per property description, 48 KB
estimated payload) live in `LIMITS` at the top of that script, so tightening them is one edit.

### The server version identifies the SURFACE, not the build

`initialize` returns `serverInfo.version` — `McpSurfaceVersion` in `src/mcp/mcpserver.h` — plus
`serverInfo.appVersion`, which carries the build. They are separate facts and neither substitutes
for the other: **2.0.2 shipped both a 97-tool server and a 66-tool one**, so a version that
followed the app version would have read identically across the change that halved the list.

**Bump `McpSurfaceVersion` whenever the tool surface changes** — a tool added, removed or renamed,
an action added to a merged tool, an argument whose meaning changes. `check_mcp_tool_budget.py`
fingerprints the registered tools and their actions and fails the PR when the surface moves
without the version moving, printing the fingerprint to paste into `McpSurfaceFingerprint`. So the
rule is enforced rather than remembered.

**Why it must be right, separately from what clients do with it.** `initialize` is where the
server states what it is. A server whose surface has changed while its version has not is putting
a false statement on the wire, and a client that keys on the version — today, or under the
2026-07-28 caching semantics — can only behave correctly if we tell the truth. Pinning `1.0.0`
forever defeated exactly the clients that would have done the right thing.

**What it does not do on its own is refresh an existing cache.** Clients cache the catalogue they
fetched at `initialize` and refresh only on reconnect — and some not even then. Reported,
repeatedly, and not by us:

- Claude Code caches by SERVER NAME and never invalidates; a server that went 5 → 15 tools kept
  showing 5 until the entry was renamed in `.mcp.json`
  ([claude-code#40025](https://github.com/anthropics/claude-code/issues/40025)).
- claude.ai keeps the list through disconnect/reconnect and even delete-and-re-add
  ([claude-ai-mcp#137](https://github.com/anthropics/claude-ai-mcp/issues/137),
  [claude-code#38324](https://github.com/anthropics/claude-code/issues/38324)).
- Codex fails to invalidate on an explicit `tools/list_changed`
  ([codex#33266](https://github.com/openai/codex/issues/33266)).

Observed here: after this app dropped to 66 tools, ChatGPT still reported 97 across a manual
disconnect and reconnect.

This server declares no `tools.listChanged`: the tools are fixed at startup, and only what a
connected machine offers (`onlyWhile`, below) changes after that. Most people have one machine, so a
chat that listed the tools before it connected gets a refusal that says so rather than a notification.

The actual fix is protocol-level. MCP 2026-07-28 adds `ttlMs` and `cacheScope` to list results
precisely because clients cache catalogues; adopting it here is real work (that revision also
makes the core stateless, and this server is session-based with held responses for in-app
confirmation), and whether the clients honour the hints is unverified.

### Adding a tool

1. **Does it belong to a noun that already has a tool?** Add an action to that tool, not a new
   one. One family, one name.
2. **Declare a tier** — `McpTierCore`, `McpTierStandard` (default) or `McpTierNiche`.
   `listTools()` emits in `(tier, name)` order, so a client that truncates loses the niche tail
   first, and the same build always presents the same order. It used to emit in `QHash` order,
   which is why WHICH tools went missing was arbitrary and changed between runs.
3. **Keep the description under 500 characters** — what a client needs to CHOOSE the tool and
   fill its arguments. Everything else (output fields, worked sequences, interaction rules) goes
   in `resources/ai/tools/<topic>.md`, is listed in `resources/ai.qrc`, and is served by
   `get_agent_file(topic)` and `decenza://tools/<topic>`. Both surfaces enumerate the resource
   directory (`src/mcp/mcpagentdocs.h`), so there is no topic list in code to update.

### `action` dispatch

`registerActionTool(name, description, schema, actions, tier)` takes a `QVector<McpToolAction>`
built with `McpRegistryHelpers::syncAction` / `asyncAction`. Each action declares its own
`category` and what it needs, beside its handler:

- `.needs({"recipeId"})`: refused by name when missing, null or `""`. Leave out an argument whose `""`
  means something, such as clearing the auto-load profile.
- `.confirm("Delete a recipe permanently")`: asked in the chat. The wording is the switch, so no bool can
  disagree with it. A second argument of 2 asks only at All Control.
- `.confirmAtMachine("Start steaming milk")`: asked in a dialog on the machine's own screen.
- `.onlyWhile(isOffered, {"color"})`: for what only some machines have. The action, and the arguments
  only it takes, are listed while the connected machine offers it and refused otherwise. Ask the machine
  layer ([MACHINE_MODELS.md](MACHINE_MODELS.md)); never name a machine.

The registry also checks arguments against the schema before any handler or confirmation: an argument the
tool does not declare is refused by name, as is a wrong type or a value outside `minimum`, `maximum` or
`enum`. Nothing is clamped or ignored silently.

- The `action` property is **injected by the registry**, with its enum built from the actions
  themselves, so the schema a client validates against cannot drift from what dispatch accepts.
- `action` is **required and has no default**. A default would let an omitted argument resolve to
  some behaviour, and the destructive verbs are exactly where that is worst.
- Dispatch is uniformly **async** even when every verb is synchronous, so a family that mixes the
  two needs no special case. A sync verb responds inline.
- `categoryFor(tool, args)` and `confirmationFor(tool, args)` **fail closed**: an `action` the
  registry cannot resolve is gated as the tool's strictest verb. `refusal()` and `accessRefusal()` run
  before the confirmation, so nobody is asked to approve a call that would then be refused.
- Handlers still **never** inspect `confirmed` — the server strips it before dispatch. A
  handler-side check is unreachable-true and was the bug shipped in PR Kulitorum/Decenza#1219.

## Access and confirmation

`mcpEnabled`, `mcpAccessLevel` and `mcpConfirmationLevel` are in `SettingsMcp`. No tool can change them:
an assistant that could would be approving itself. The same holds for passwords, API keys, sign-ins, web
security and remote access.

### Access Levels (mcpAccessLevel)
| Value | Name | Description |
|-------|------|-------------|
| 0 | Monitor Only | Read machine state, telemetry, shot history, profiles — no control |
| 1 | Control | Everything in Monitor + start/stop operations, skip frame, wake/sleep |
| 2 | Full Automation | Everything in Control + upload profiles, change settings, set active profile |

### Confirmation Levels (mcpConfirmationLevel)
| Value | Name | Description |
|-------|------|-------------|
| 0 | None | All allowed commands execute immediately |
| 1 | Dangerous Only | Machine starts ask on the machine; deletes, resets, profile and settings changes ask in the chat |
| 2 | All Control | The rest of the `machine` tool asks too, except `stop`, which never does |

An action's category (`read` 0, `control` 1, `settings` 2) is the lowest access level that may use it;
`McpToolRegistry::categoryFor(tool, args)` answers for the access check and the rate limiter both. Categories
and confirmations are written where each action is registered, and nowhere else.

**An `action` the server cannot resolve is gated as the tool's STRICTEST verb.** The alternative lets a
caller drop an argument to be gated as a read.

### On the machine: starting an operation

For operations that physically affect the machine, confirmation happens on the device screen where the user can see and control the machine:

1. `McpServer::handleToolsCall()` detects the tool needs in-app confirmation
2. The HTTP response is **held** — stored in `PendingConfirmation` with a `QPointer<QTcpSocket>`
3. McpServer emits `confirmationRequested(actionId, toolDescription, sessionId)` — `actionId` is `machine.start_espresso`
4. QML shows `McpConfirmDialog`: "An AI assistant wants to: Start pulling an espresso shot. Allow?"
5. The dialog has a **15-second auto-dismiss timer** (legitimate UI auto-dismiss per CLAUDE.md) that denies by default
6. The dialog's `onClosed` signal drives the C++ callback — not the raw timer. The timer only closes the dialog UI; `onClosed` then calls `McpServer::confirmationResolved(sessionId, accepted)`
7. `confirmationResolved` executes the tool (if accepted) or returns an error (if denied), sending the held HTTP response

**Edge cases**: If the socket disconnects while waiting, the response is dropped (logged). If a new confirmation arrives while one is pending, the old one is auto-denied first.

**McpConfirmDialog implementation notes**:
- Use `property string toolDescription` for the text — NOT `message` or `description`, which are FINAL on `Dialog` in Qt 6.10+
- Use `AccessibleButton` for Confirm/Deny buttons — not raw `Rectangle+MouseArea`
- Announce dialog text via `AccessibilityManager.announce()` when opened

### In the chat: everything else

For operations where the user is at their desk interacting with the AI remotely (not at the machine):

1. `McpServer::handleToolsCall()` checks if the tool needs chat confirmation and `"confirmed"` is not `true`
2. If not confirmed, returns immediately with: `{"needs_confirmation": true, "action": "settings.set", "description": "Change settings", "parameters": {...}}`. `action` is `<tool>.<verb>`
3. The AI sees this response and asks the user in chat: "I'd like to change the brew temperature to 94°C. Should I proceed?"
4. If the user approves, the AI re-calls the tool with `"confirmed": true` in the arguments
5. The tool executes normally (the `confirmed` key is stripped before passing to the handler)

This avoids holding HTTP connections and works naturally with the conversational AI flow. The `confirmed` parameter is declared in each tool's `inputSchema` so the AI knows to include it.

## Remote Access (Mobile Connectors)

The LAN transport above only works for clients that can reach the tablet's LAN
IP (Claude Desktop via `mcp-remote`, MCP Inspector, curl). **Claude and ChatGPT
mobile "custom connectors" dial the MCP endpoint from the vendor's cloud
backend, not from the phone**, so the endpoint must be reachable on the public
internet over HTTPS. `RemoteAccess` (`src/network/remoteaccess.{h,cpp}`)
provides that. Added by the `add-remote-mcp-connector` change; **opt-in,
defaults off**.

### Capability-URL authentication

A remote request is authorized by an unguessable path segment:

```
https://<host>/mcp/<token>        token = 128-bit CSPRNG, base64url (22 chars)
```

- Wrong or missing token → **bare `404`** (no body — indistinguishable from "no
  server here"). Comparison is constant-time; failed attempts are rate-limited
  per source (defense-in-depth + log hygiene; the attempted path is never
  echoed to the log).
- **Rotation is revocation.** Settings → *Rotate token* generates a new URL and
  immediately drops every live remote connection, so the old URL dies at once.
  The user must then update the connector on claude.ai.
- claude.ai custom connectors treat OAuth as optional — a server that never
  returns a `401` challenge connects unauthenticated. So there is **no OAuth**;
  the single principal is whoever holds the capability URL. Trade-off (token in
  URL lands in logs/proxies) is accepted for this single-owner threat model and
  bounded by the access-level + confirmation gates below.

### Isolated surface

The connector terminates at a **dedicated listener owned by `RemoteAccess`**,
separate from ShotServer. For MCP it serves **only** `POST/GET/DELETE /mcp/<token>`.
The same listener and Tailscale node also carry Remote Web Access
(`/web/<token>`, its own token and switch; see [SHOTSERVER.md](SHOTSERVER.md)).
Each token opens only its own route, and only while that route is on. Nothing
else of ShotServer is reachable through it.
Both routes need Enable Network (`shotServerEnabled`), the master switch, although
the MCP route itself would not need ShotServer running.
The MCP route does not need `mcpEnabled`: that switch opens only the local `/mcp`
endpoint, which any LAN device can reach. Matching requests are forwarded
in-process to the same `McpServer::handleHttpRequest` dispatch the LAN path uses,
with the session flagged remote (`McpSession::isRemote()` — informational; for
status UI/logging only).

### Access control is unchanged

`mcpAccessLevel` and `mcpConfirmationLevel` apply to remote sessions **exactly**
as to LAN sessions — same tool-dispatch gates, same in-app confirmation dialog
for machine-start operations. There are no remote-only bypasses. Remote sessions
count toward the same session and rate limits.

### Reachability modes (Settings → AI → MCP → Remote Access)

Lines from the listener and the node log as `[Network][RemoteAccess]` and
`[Network][Tunnel]`, not `[MCP]`.

| Mode | Status | How it reaches the public internet |
|---|---|---|
| **Custom URL (BYO)** | **Shipped (Phase 1)** | The user runs a reverse proxy / tunnel on any box (Tailscale Funnel, cloudflared named tunnel, nginx, …) that forwards to the tablet's LAN IP + the remote port. The listener binds a routable interface so an off-box proxy can reach it. |
| Embedded Tailscale (tsnet + Funnel) | Shipped (`ENABLE_TSNET` builds) | The embedded node joins the user's tailnet and Funnels `https://<node>.<tailnet>.ts.net` to the loopback listener. Its sign-in, setup and sign-out are in Settings → Connections → Network, because Remote Web Access uses the same node. |
| Embedded ngrok | Deferred | `ngrok-java` agent SDK; pending an interstitial-compatibility spike. |

### Settings (in `SettingsMcp`, addressed as `Settings.mcp.*`)

`remoteMcpEnabled` (default false), `remoteMcpMode` (`custom`|`tailscale`|
`ngrok`), `remoteMcpPort` (default 8890), `remoteMcpCustomBaseUrl`, and the
`remoteMcpToken` (128-bit, generated lazily on first read, stored in QSettings
alongside the existing `mcpApiKey`). QML reaches the connector through
`AISettingsService` (status in the snapshot; the connector URL and rotation only
by request), and the shared node through `ShotServerSettingsService`.

### Limitations

- No wake-from-doze: the tunnel/listener lives in the app process. Decenza
  tablets are typically plugged in and screen-on, so this is a corner case, but
  if Android kills connectivity the connector fails closed (vendor backend gets
  a timeout). No FCM wake-up is possible without a relay.
- Depends on the tunnel vendor's TLS/edge for the public hop.

## Tools

`tools/list` gives the descriptions and arguments. This is which service answers each tool.

| Tool | Actions | Service |
|---|---|---|
| `shot` | list, get, compare, debug_log, update, delete, upload | history, shot review |
| `recipe` | list, get, activate, create, create_from_shot, clone, update, auto_load, archive, restore, delete | recipe, recipe context |
| `profile` | list, get, edit, save, create, activate, auto_load, import, duplicate, rename, favorite, delete | profile, Visualizer import |
| `equipment` | list, select, create, update, retire, restore, merge, delete | equipment |
| `bag` | list, create, update, select, extract_details, delete | bag, bean UI |
| `bean_search` | search, community | bean search, bean UI |
| `preset` | list, add, update, move, delete, select, each for a `kind`: steam_pitcher, water_vessel, flush | steam, recipe context, machine control |
| `machine` | wake, sleep, stop, skip_frame, skip_drink_step, start_espresso, start_steam, start_hot_water, start_flush, purge_steam_wand; where the machine has them, cup_warmer_switch, cup_warmer_temperature, cup_warmer_warm_ahead, light_color | machine control, machine features |
| `machine_status` | state, telemetry, steam_health | live objects, steam |
| `scale` | weight, refractometer, tare, start_timer, stop_timer, reset_timer | live objects, connections |
| `devices` | status, scan, connect_machine, connect_scale, connect_wifi_scale, connect_refractometer, use_scale, forget_scale, forget_refractometer, reset_scale_priority, set_scale_priority_mode, browse_wifi, wifi_results | connections |
| `dialing` | context, grinder_calibration, get_next_shot, set_next_shot, clear_next_shot | machine control (Brew Settings), the advisor's own payload |
| `ai_advisor` | invoke, list_conversations, get_conversation | the in-app advisor |
| `settings` | get, set | preferences, recipe context, steam, calibration, AI, language, uploads |
| `calibration` | get, set, get_profile_flow, list_profile_flow, set_profile_flow, clear_profile_flow, reset_profile_stop_at_weight, reset_all_stop_at_weight, reset_heater, clear_steam_history | calibration, flow calibration |
| `theme` | get, set, apply, save, delete, set_color, set_font_size, reset | themes |
| `mqtt` | get, set, connect, disconnect, publish_discovery | MQTT |
| `backup` | list, create, set_daily_hour | backup |
| `app` | info, log, log_sessions, log_census, open_files, check_updates | log, host status, updates |
| `get_agent_file` | (none) | the bundled help topics |

**Left out on purpose.** Security: passwords, API keys, sign-ins, remote access and the assistant's own access
and confirmation levels. Hard to undo: factory reset, restoring a backup, moving data between devices,
firmware updates. Needs someone at the machine: descaling, transport mode. Better on screen: the home screen
layout and translations.

**`settings` is a table.** `settingGroups()` in `mcptools_settings.cpp` names each setting, its category and
the service value behind it. `get` and `set` both read it, so a setting is added in one row. Unknown names
refuse the whole call.

### Dialing in

`dialing` action=context is the one read an assistant needs before advising: the profile and its steps, the
shot, earlier shots with the same profile **and equipment package**, bean, grinder range and what the next
shot is set to. It is the same payload the in-app advisor sends, from the same builders in
`src/ai/dialing_blocks.*`, under the same system prompt; do not render any of it a second way.

An external client owns its own provider call, so the app cannot mark anything cacheable for it. What is
stable is therefore sent once, on request, and never repeated (#1164):

- `includeFullKnowledge: true` adds the full profile catalog and reference tables. Without it the reply holds
  only the current profile's entry.
- `action=grinder_calibration` is its own read: a table of about 33 rows that matters only when choosing
  another profile.
- Values every shot in a session shares are emitted once, on the session's `context`.

## AI-Friendly Data Conventions

MCP tool responses are consumed by LLMs (Claude, ChatGPT, etc.) which cannot reliably interpret raw numbers without context. All numeric fields in MCP responses follow these conventions:

- **Timestamps**: ISO 8601 with timezone offset (e.g., `"2026-03-21T11:20:41-06:00"`), never Unix epoch
- **Units in field names**: Numeric fields include their unit as a suffix — `doseG` (grams), `pressureBar` (bar), `temperatureC` (Celsius), `flowMlPerSec` (ml/s), `durationSec` (seconds), `weightG` (grams), `targetVolumeMl` (ml)
- **One name per value**: a value has the same name in every tool, in what it takes and what it returns — `grinderSetting`, `rpm`, `doseG`, `yieldG`, `notes`, `flowMlPerSec` — and they are the names the AI advisor's prompt uses
- **Scales in field names**: Bounded values indicate their range — `enjoyment0to100` (0-100 rating)
- **Human-readable enums**: Machine phases, editor types, and states are returned as strings (`"idle"`, `"pouring"`, `"dflow"`), not numeric codes
- **`stoppedBy` marks whether a yield is a real outcome** (#1161): shots in `dialing` action=context (`dialInSessions[].shots[]`, `bestRecentShot`) and `shot` action=list carry a sparse `stoppedBy` ∈ `"weight"` (stop-at-weight) / `"volume"` (stop-at-volume) / `"manual"` (user tapped Stop). It is **omitted** when the profile ran to completion or the DE1's own button was used (the BLE protocol can't distinguish those) — the AI then falls back to `yieldG` vs `targetWeightG`. A `"manual"` shot's yield/ratio/duration are user-chosen, not extraction outcomes, so the shared `shotAnalysisSystemPrompt` instructs the AI not to diagnose grind/ratio from them; an absent `stoppedBy` with `yieldG` well below `targetWeightG` is treated the same. Classified in `MainController::onShotEnded` (SAW/SAV C++ state is ground truth; QML's resolved `stopReason` supplies "manual" via `reportShotStopReason`), persisted in `shots.stopped_by` (migration 17).
- **Shot identity in prose is date/time, never the numeric `id`** (#1162): the per-shot `id` is an internal DB primary key with no user-facing counterpart — Shot History and every user surface key shots by date/time. The AI must cite shots to the user by their local `timestamp` ("your May 10, 9:04 AM shot"), using `id` only as an opaque argument to other tools. This rule is delivered to MCP clients via the server-level `instructions` string in the `initialize` result (retained for the whole session, beverage-agnostic, zero per-call cost) and reinforced in the shared `shotAnalysisSystemPrompt` (`## How to Read Structured Fields`). Two carriers because the full system prompt only reaches MCP clients that call `ai_advisor` action=invoke (always carries it) or `dialing` action=context with `includeFullKnowledge: true` (opt-in since #1164); for a client that does neither, the handshake `instructions` is the only carrier. The `instructions` field is emitted unconditionally, and the gate it used to carry rested on a false premise: `schema/2024-11-05/schema.ts` already declares `instructions?: string;` on `InitializeResult`, with the same docblock as every later revision. It was optional and present from the first revision, so it was never version-sensitive.

When adding new MCP tool responses, never return raw numbers that require domain knowledge to interpret. An AI seeing `"pressure": 9.0` doesn't know if that's bar, PSI, or kPa. Use `"pressureBar": 9.0` instead.

### `error` is a reserved key: it marks the tool call FAILED

**A tool reports failure by returning a top-level `error` key in its result object.** `buildToolCallResponse()` sees the tool's own `error` key on the payload it is wrapping and sets `isError: true` on the envelope. Every tool inherits this; a new tool needs no opt-in, and no call site may hand-roll the marking (the confirmation-denial path used to, and no longer does — one place decides what a failed tool call looks like).

**What is NOT marked: a failure signalled any other way.** The rule is "an `error` key is marked", not "every failure is marked". A payload carrying `success: false` with no `error`, a `warning`, an `available: false`, an empty result standing in for "unavailable", or a failure reported through the registry's `errorOut` out-parameter is invisible to this mechanism. If your failure does not put a top-level `error` in the payload, it ships as a successful call. Either give it one, or be sure it is a deliberate non-failure — several payloads here legitimately report a partial outcome on a successful call (`dialing` action=grinder_calibration's `available: false`), and each says so at its site.

The consequence is that **`error` cannot be used as an ordinary data field in a tool payload.** A tool wanting to report an error-shaped value that is not a failure has to name the field something else — `bag` action=extract_details is the worked example: a stage-1 failure inside an otherwise-successful call is named `stage1Error`, not `error` (`src/mcp/mcptools_bags.cpp`).

The error TEXT stays in `content[]`, which is what the model reads. `isError` is sparse — absent means success, and a successful call carries no `isError` key at all, never `isError: false`. Both follow MCP's `CallToolResult` (`isError?: boolean`, "If not set, this is assumed to be false"; schema 2025-11-25).

**A tool failure stays a JSON-RPC `result`. Never reach for `sendJsonRpcError()` from a tool.** MCP is explicit: errors originating from the tool "SHOULD be reported inside the result object, with `isError` set to true, _not_ as an MCP protocol-level error response. Otherwise, the LLM would not be able to see that an error occurred and self-correct" (schema 2025-11-25, `CallToolResult.isError`) — a JSON-RPC error delivers no `content[]`, so the error text never reaches the model.

JSON-RPC `error` is for protocol faults, and they reach the wire two different ways:

- **Directly via `sendJsonRpcError()`**, bypassing `sendJsonRpcResponse()` entirely: parse error, "Too many sessions", "Session not initialized".
- **As a raw `{error: {code, message}}` returned up through `sendJsonRpcResponse()`**: unknown method (`handleJsonRpc`), the `resources/*` handlers, and the `tools/call` faults that happen *before* dispatch — rate limit, async dispatch failure, tool-registry error.

That second group is why `sendJsonRpcResponse()`'s top-level `contains("error")` test exists and is correct. What it cannot see is a **wrapped tool payload**: once a tool has run, `buildToolCallResponse()` has moved its `error` one level down. Note the test is *not* unreachable for `tools/call` — a rate-limited call takes it — only for a payload that has been through the wrap step.

### `success` means the operation happened, not that the tool was called

The companion rule to the one above, and the half `isError` cannot reach. A tool
that writes no `error` key ships as a successful call — so a tool that *assumes*
its work succeeded reports success for something that did not happen, and nothing
on the wire contradicts it. Each bullet below shipped, as correct C++ that no
reviewer had reason to question.

- **Consult the operation; do not assume it.** `profile` action=activate called a
  `void` `loadProfile()` and reported "Profile activated" for a profile
  `ProfileManager` had **refused**, while the machine went on brewing the
  previous one. `theme` action=apply did the same for a theme name matching nothing.
  Both underlying calls now return `bool`. When an app-layer call cannot report
  its own outcome, **give it a way to** — do not paper over it in the tool.
- **A database call reports "the statement ran", not "a row changed."**
  `query.exec()` succeeds on an `UPDATE`/`DELETE` whose `WHERE` matches nothing.
  Check `numRowsAffected()`. Do **not** add a `SELECT` pre-check instead: it
  races the write (these run on a background thread) and adds a query to a
  one-query path.
- **An async tool must be wired to every terminal signal, not just the happy
  one.** `shot` action=delete waited on `shotDeleted`, which fires only on success, so
  a failed delete produced **no response at all** — the client hung, with no
  error and no timeout anywhere in the `_deferred` path. Storage now emits
  `shotDeleteFinished(id, success, reason)` for both outcomes. Prefer a
  request-specific completion signal over a general error signal: a storage-wide
  `errorOccurred` carries no id, so an unrelated failure would resolve your call.
- **An unavailable dependency is an error, not emptiness.** Returning a bare
  `{}`, a default-constructed payload, or `status: ""` gives the model nothing to
  act on and violates the human-readable-enum convention besides. Keep it
  distinct from a meaningful "no data yet" (`machine_status` action=steam_health has both:
  `hasData: false` means no steam sessions, an `error` means no tracker).
- **Name the inputs you dropped.** `shot` action=compare silently returned a shorter
  list; it now carries `unresolvedShotIds`, and errors when nothing resolves.
- **A no-op is a success, flagged as a no-op.** Connecting a connected machine and
  disconnecting a disconnected broker returned a bare `message` with neither `success` nor
  `error` — a third state nothing can classify. Report `success: true` and
  the state that resulted.
- **An empty virtual is not a capability.** `ScaleDevice`'s `startTimer` /
  `stopTimer` / `resetTimer` are virtual with empty default bodies, so every
  scale accepted a timer command and the timer actions reported
  success on all of them — including Acaia, whose header says in a comment that
  it has no remote timer control. `supportsTimer()` defaults to **false** so a
  driver whose override is forgotten fails in the safe direction.

### Two protocol eras, one endpoint

The server is **dual-era**: it speaks the handshake-based revisions (`2025-06-18`,
`2025-11-25`) and the handshake-less `2026-07-28` on the same endpoint, with the
era chosen per request.

**Which era a request gets, and how.** The discriminator is
`params._meta["io.modelcontextprotocol/protocolVersion"]`. The 2026-07-28 schema
makes it REQUIRED on every modern request and no legacy revision defines it, so
its presence is decisive on its own. It is deliberately NOT the `Mcp-Method` /
`Mcp-Name` headers, which are also required of a modern POST: requiring those
here would reject a modern request whose proxy stripped them. And it is NOT
`MCP-Protocol-Version`, which legacy has sent since 2025-06-18.

**An ambiguous request is served as legacy**, and that is not a neutral default.
Mis-routing a legacy request to the modern path breaks a client that works today
and gives it no recovery — the handshake that would have negotiated a fallback is
the thing 2026-07-28 removed. Mis-routing a modern request to legacy produces the
error a modern client's own detection is specified to fall back from.

**Version sets are accessors, never inline filters.** `supportedProtocolVersions()`
is everything servable; `legacyProtocolVersions()` and `modernProtocolVersions()`
are the two halves. Use them:

| Question | Accessor |
|---|---|
| What may `initialize` negotiate, or fall back to? | `legacyProtocolVersions()` |
| What may a legacy request's `MCP-Protocol-Version` header name? | `legacyProtocolVersions()` |
| What may a modern request's `_meta` name? | `modernProtocolVersions()` |
| What does `server/discover` advertise? | `modernProtocolVersions()` |

Treating "supported" as one set produced the same bug **four times** during this
work: a legacy request honouring a modern header; a modern request accepted under
a legacy version; `server/discover` advertising legacy versions to clients that
could not use them; and a modern subscription stream receiving legacy's
"everything" broadcast. Each was a hand-rolled filter that drifted from its
sibling. Hence accessors.

**`2025-03-26` is accepted as a header value** though not negotiable — it is what
the spec tells a client to send when it cannot identify the version. Treated as an
absent header: it selects nothing and the session's version stands. A supported
header selects *itself*. Do not collapse those two cases.

### Adding a tool so it works in both eras

Most tools need nothing — dispatch below `handleJsonRpc` is shared, and only the
envelope forks. Four things do differ:

1. **Category decides modern reachability.** `control` and `settings` tools are
   rate-limited per peer address in the modern era (`McpRateWindow`), because a
   stateless request has no session to count against. Read tools are not charged.
2. **Confirmation-gated tools work in both eras.** The gate carries its own
   `confirmationId`, not a session id. If you add one, do not reintroduce a
   session dependency.
3. **A method the modern era removed must be refused BY ERA, not deleted** —
   `ping`, `logging/setLevel`, `resources/subscribe`, `resources/unsubscribe` and
   `initialize` are all still correct for legacy.
4. **Modern results are framed centrally.** `resultType` and `serverInfo` are
   stamped where every modern result passes through, so a handler cannot forget
   them. Do not add them per handler.

**Error codes are era-dependent where the revision changed them.**
Resource-not-found is `-32602` for a modern caller and `-32002` for a legacy one —
both correct for the revision they are sent under.

### The session machinery is NOT deleted by dual-era support

Sessions, the reapers, the ceilings, the tombstone set and the auto-recovery
branch all remain, because **legacy needs every one of them**. The simplification
the modern era offers is only realised the day legacy is dropped.

Stated here so it is not re-litigated each time that code annoys someone: a
modern request creates no session and passes `nullptr`, and that is the whole of
its interaction with the pool.

**When does legacy get dropped?** When no client needs it. The revision's own
feature-lifecycle policy sets a twelve-month minimum deprecation window, and the
clients this server actually sees — `claude-code`, the claude.ai connector,
`codex-mcp-client` — are all legacy today. Not soon, and not a decision to take
because the session code is inconvenient.

### Supported protocol revisions

`supportedProtocolVersions()` (`src/mcp/mcpserver.cpp`) lists **`2025-11-25`
(preferred) and `2025-06-18`**, newest first. A client requesting anything else
is answered with the preferred version at `initialize`.

`2024-11-05` and `2025-03-26` were dropped. Measured from the device log across
50 handshakes — every real client this server has — nothing had ever requested
either: `claude-code` and the claude.ai connector negotiate `2025-11-25`,
`codex-mcp-client` negotiates `2025-06-18`. The protocol's own conformance suite
agrees: it rejects `2024-11-05` as an unknown spec version and has zero scenarios
for `2025-03-26`.

`2025-06-18` stays because Codex is on it. It is the one revision behind current
that a real client here actually uses.

Two consequences worth knowing before touching version-gated code:

- **`2025-03-26` is still ACCEPTED as a header value**, though it is not
  negotiable, and this is a **deliberate deviation from a MUST** — the transport
  spec says an unsupported `MCP-Protocol-Version` MUST get a 400. We accept it
  because it is the value the spec tells a *server* to assume when no header
  arrives, and clients emit it for the same reason; the conformance suite sends
  it on concurrent POSTs after negotiating 2025-11-25. Refusing it turns the
  ecosystem's own fallback into a hard 400. Note the spec defines no
  client-sent sentinel — that reading is ours, inferred from client behaviour.
  Accepting the header does not grant that revision's semantics, batching
  included, and it is logged at DEBUG rather than passing silently.
- **The header-absent assumption is `2025-06-18`, not the `2025-03-26` the spec
  names.** A version we refuse cannot be assumed. This is a deliberate deviation
  from a SHOULD and the safe direction — the floor emits strictly fewer optional
  fields, so a header-less client is under-served rather than sent fields its
  revision does not define. See `McpSession::protocolVersion()`.
- **`title`, `instructions`, `structuredContent` and `resource_link` are no
  longer gated.** All four are defined at or below the floor, so no negotiable
  revision lacks them. Only `$schema` dialect and `icons` (both 2025-11-25) are
  still gated — they are the *only* fields that distinguish the two surviving
  revisions. An earlier version of this section claimed `structuredContent` /
  `resource_link` distinguished them too; both are `>= 2025-06-18`, which is the
  floor, so they never did.

### Wire conformance: what the MCP spec requires that is easy to miss

Departures from the spec produce no symptom until a stricter client arrives, so
they accumulate silently. Six were found in one audit and fixed together;
`tests/tst_mcpserver_protocol.cpp` pins each.

- **A POST body that is a JSON array is REFUSED.** Batching is defined by the
  **2025-03-26** base protocol and by no other revision: it does not exist in
  2024-11-05, was removed in 2025-06-18, stays absent from 2025-11-25, and is
  absent again in 2026-07-28. Since 2025-03-26 is no longer served, no supported
  revision defines the shape and the dispatch for it has been deleted.
  An array is refused explicitly rather than ignored: it parses fine, so it would
  otherwise fall through and be answered "method not found", which tells the
  sender nothing true.
- **A session the server ended answers 404**, on every verb — POST, GET and
  DELETE. That is what tells a client to re-initialize, and the `GET` case is the
  one that matters most: an SSE stream opened on a dead session never carries an
  event for it, so serving it hangs the client instead.
  **Only an explicit `DELETE` is tombstoned.** The server ends sessions three
  other ways — idle expiry, the orphan reaper inside `findOrCreateSession`, and
  `MaxTotalSessions` eviction — and none of them records. Each targets a client
  that is expected to come back, which is exactly what the auto-recovery path
  exists for, and 404ing those is the "permanently broken until restart" outcome
  that path's own comment warns about. A knowing shortfall against the MUST,
  taken because none of it has been verified against a live `mcp-remote`, Claude
  Desktop or cloud connector.
  **The auto-recovery path for IDs we never issued must stay reachable** — cloud
  connectors re-initialize per request without echoing the session header, and
  the server cannot tell an ID from before a restart from one it never issued.
  `initialize` carrying a terminated ID is still accepted; 404ing the recovery
  move would strand the client.
- **`structuredContent` is not a `ResourceContents` field.** It exists on
  `CallToolResult` only. It was being emitted inside `resources/read` contents and
  version-gated as though it were a 2025-06-18 resources feature, with a test
  pinning that mistaken premise. Removed; the same JSON is already in `text`.
  The `tools/call` `structuredContent` **is** in the schema and is unchanged.
- **Error codes are per the spec's own examples**: `-32002` (+ `data.uri`) for a
  resource that is not found, `-32602` for an unregistered tool — a bad request,
  not a server fault. Registry failures that *are* server-side (wrong sync/async
  dispatch, access level) stay `-32603`. The caller picks the code from
  `McpRegistryFailure`, an out-param, **never by matching the error text** — a
  string comparison against a message is the thing that rots.
- **SSE streams prime the client for reconnection**: a `retry` interval and an
  opening event carrying an ID and **no `data` field** — both 2025-11-25
  `SHOULD`s. An ID on every subsequent event is a `MAY`, not a SHOULD; don't cite
  all three as one requirement. The opening event omits `data` deliberately: per
  the HTML SSE model a `data` field appends value+LF, so `data: ` followed by a
  blank line dispatches a real `message` event carrying the empty string — and
  every MCP client `JSON.parse`s `event.data`. `Last-Event-ID` replay is a `MAY`
  and is deliberately not implemented, which is also why the related SHOULD that
  event IDs encode their originating stream is knowingly unmet.

**One deliberate non-conformance, recorded so the next audit does not
re-litigate it:** the server binds all interfaces rather than localhost. The
spec's localhost `SHOULD` targets servers with no LAN requirement; Decenza's MCP
endpoint is served by ShotServer, whose entire purpose is LAN reachability. The
`Origin` allowlist and the capability-URL gate on the remote surface are the
mitigations, and both already exist.

### Shot detector outputs (`shot` action=get and compare)

They return two complementary views of the in-app Shot Summary detector pipeline:

- **`summaryLines`** — the same human-readable observation list rendered by the in-app Shot Summary dialog. Each entry is `{"text": "...", "type": "good" | "caution" | "warning" | "observation" | "verdict"}`. Useful when you want to surface the dialog's own framing.
- **`detectorResults`** — structured outputs of the detectors, intended as the primary signal for external agents. Avoids parsing prose, and the field shapes are stable across detector wording changes.

Both are populated by a single call to `ShotAnalysis::analyzeShot`, so they cannot drift: the prose lines are formatted FROM the same struct that becomes `detectorResults`. A detector flip moves both fields together.

`detectorResults` shape (fields are present only when their `checked` flag / `hasData` flag is true):

```json
{
  "channeling": { "checked": true, "severity": "none" | "transient" | "sustained", "spikeTimeSec": 18.2 },
  "flowTrend":  { "checked": true, "direction": "stable" | "rising" | "falling", "deltaMlPerSec": 0.3 },
  "preinfusion": { "observed": true, "dripWeightG": 1.4, "durationSec": 8.3 },
  "grind": {
    "checked": true, "hasData": true,
    "direction": "tooFine" | "tooCoarse" | "onTarget" | "chokedPuck" | "yieldOvershoot",
    "deltaMlPerSec": -0.6, "sampleCount": 142,
    "chokedPuck": false, "yieldOvershoot": false, "limiterPinned": false, "verifiedClean": false,
    "yieldRatio": 0.64,                                  // finalWeightG / targetWeightG; absent when either is 0
    "coverage": "verified" | "notAnalyzable" | "skipped",  // present unless pourTruncated cascade is active
  },
  "pourTruncated": false,
  "peakPressureBar": 9.1,        // present only when pourTruncated == true
  "pourStartSec": 6.2,           // phase-boundary window analyzeShot used to gate every other detector;
                                 //   stays 0.0 when no "preinfusion"/"pour" markers are present (whole-shot fallback)
  "pourEndSec": 32.8,            // defaults to shot duration when no "end" marker is present;
                                 //   both fields are 0.0 only on the insufficient-data early return (pressure.size() < 10)
  "skipFirstFrame": false,
  "verdictCategory": "minorIssuesGrindFine"
}
```

`verdictCategory` values:
- `"clean"` — no warnings or cautions; grind was verified or skipped
- `"cleanGrindNotAnalyzable"` — no warnings or cautions, but the grind detector could not analyze this profile shape (Arm 1 windows lay before pourStart and Arm 2's pressurized-duration gate didn't fire). Distinct from `"clean"` so consumers can differentiate "verified healthy" from "we silently had no data."
- `"insufficientData"` — pressure series had fewer than 10 samples; `analyzeShot` bailed without running any detectors (every `checked` flag stays false).
- `"puckTruncated"` — pour never pressurized; channeling / grind / temp signals are unreliable
- `"skipFirstFrame"` — DE1 firmware bug or first-step too short
- `"yieldOvershoot"` — gusher (yield ran > 20% over target)
- `"chokedPuck"` — pressurized but flow ~0
- `"puckIntegrityGrindFine"` / `"puckIntegrityGrindCoarse"` / `"puckIntegrity"` — channeling-class warning, with grind direction when known
- `"minorIssuesGrindFine"` / `"minorIssuesGrindCoarse"` / `"minorIssues"` — caution-only

`grind.coverage` values:
- `"verified"` — the choked-puck loop saw enough pressurized samples to evaluate. Set whenever any arm produced data, including the choked / overshoot / direction cases (the verdict already carries the diagnosis; coverage just acknowledges the detector ran).
- `"notAnalyzable"` — espresso shot, non-degenerate window, but neither arm produced data (most often a simple two-marker Preinfusion + Pour profile where Arm 1's flow-mode window lies entirely before pourStart and Arm 2's pressurized-duration gate isn't met).
- `"skipped"` — non-espresso beverage or `grind_check_skip` analysis flag.
- Field absent — the pourTruncated cascade is suppressing the grind block entirely, OR the pour window is degenerate (`pourEnd <= pourStart`).

The choked-puck arm's inputs and thresholds (`grind.gates`) stay in the app: see `docs/SHOT_REVIEW.md`. `limiterPinned` means flow stayed under goal with pressure at a flow step's limiter, so it reads as `"tooFine"` even when `deltaMlPerSec` is inside tolerance.

When a detector's `checked` (or `hasData`) flag is `false`, the detector was suppressed — most often by the `pourTruncated` cascade, but also by beverage-type skips (filter / pourover) or per-profile analysis flags (e.g. `flow_trend_ok`). Treat that as "no signal for this detector," not "clean signal."

The four legacy badge booleans (`channelingDetected`, `grindIssueDetected`, `skipFirstFrameDetected`, `pourTruncatedDetected`) remain available for backwards compatibility and are computed identically — `detectorResults` is a superset. The historical fifth (`temperatureUnstable`) and its `tempStability` block were removed end-to-end (see openspec change `remove-temperature-unstable-badge`).

## Resources (SSE Notifications)

The machine, profile and shot resources serve what the matching tool answers (`fromTool` in `mcpresources.cpp`).

| URI | Description | Notification Trigger |
|-----|-------------|---------------------|
| `decenza://machine/state` | Current phase + connection + water level | `MachineState::phaseChanged` |
| `decenza://machine/telemetry` | Live pressure/flow/temp/weight | Throttled 1Hz from shot samples |
| `decenza://profiles/active` | Active profile | `MainController::currentProfileChanged` |
| `decenza://shots/recent` | Last 10 shots | `ShotHistoryStorage::shotSaved` |
| `decenza://profiles/list` | All available profiles | `MainController::profilesChanged` |
| `decenza://debug/log` | Full persisted debug log with memory snapshot | On-demand (no SSE) |
| `decenza://debug/memory` | RSS, peak RSS, QObject count, memory samples | On-demand (no SSE) |

## Security

1. **Auth**: MCP routes go through existing ShotServer TOTP auth middleware
2. **Master switch**: `mcpEnabled` defaults to `false` — user must opt in
3. **Access levels**: Enforced server-side — tools not in scope return JSON-RPC error `-32603` with message "Access level insufficient"
4. **State validation**: Machine control tools verify machine is in valid state before executing (e.g., can't start espresso if not in Ready phase)
5. **Rate limiting**: Max 60 `control` + `settings` category calls/minute per session (per `RateLimitPerMinute` constant in `mcpserver.h`). Only successful calls count against the limit. Exceeded → JSON-RPC error `-32000` with message "Rate limit exceeded"
6. **Session expiry**: 30-minute inactivity timeout (per `SessionTimeoutMinutes`), cleaned during session creation
7. **SSE limits**: Max 4 concurrent MCP SSE connections
8. **Session limits**: Max 8 concurrent **stateful** sessions (per `MaxSessions`). A session is *stateful* only while it holds a live SSE stream — the transport that needs retained server state for push (`McpSession::isStateful()`); the cap is measured by `statefulSessionCount()`, not the total session count. **Ephemeral** POST-only sessions do **not** count. This matters because the cloud MCP connectors — ChatGPT (`client="openai-mcp"`) and claude.ai (`client="Anthropic/ClaudeAI"`) — re-run `initialize` on nearly every request and never hold an SSE stream open (ChatGPT opens one momentarily per exchange; claude.ai is pure POST), so before this rule a short burst from either connector, and especially both together, would fill the pool and reject every other client with `-32000 "Too many sessions"`. Counting only stateful sessions (themselves bounded by the 4-SSE cap) means such per-request re-initializing clients can never exhaust the pool. Ephemeral sessions are released by the orphan sweep (idle bound well below the 30-minute stateful timeout), which never reaps a session holding a pending machine-start confirmation. Because ephemeral sessions are no longer bounded by `MaxSessions` and `initialize` is not rate-limited, a separate absolute backstop `MaxTotalSessions` (128) bounds total retained sessions against a tight-loop `initialize` spammer: when the pool is full, `createSession()` **evicts** the least-recently-active ephemeral session (never a stateful one, never one holding a pending confirmation) rather than rejecting — so churn can never deny service to another client, and an evicted client simply re-initializes (its in-flight async responses are decoupled from the session object). A genuine persistent subscriber (LAN `mcp-remote` / Claude Desktop) holds its SSE open and keeps full stateful behavior.
9. **Uninitialized sessions**: Tool/resource calls before `initialize` handshake return JSON-RPC error `-32600` (Invalid Request) with message "Session not initialized"

## Beans and recipes

- A row's `beanBase` (from `bean_search`) is the entry the `bag` tool takes; `{}` unlinks. A shot gets one by
  pointing at a bag (`bagId`).
- A recipe's hot water is a fixed `volumeMl` or, with `amountMode: "ratio"`, `waterToEspressoRatio` grams of
  added water per gram of target espresso, never both. Ratio water needs an espresso target and resolves to
  10–500 g. `resolvedTargetG` is read-only.
