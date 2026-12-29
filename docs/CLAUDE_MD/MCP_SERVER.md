# MCP server

[ShotServer](SHOTSERVER.md) routes local MCP traffic to
[McpServer](../../src/mcp/mcpserver.cpp). The remote listener uses the same
dispatcher. The server owns HTTP, JSON-RPC, sessions, permissions and response
framing. Tools adapt the [shared services](../../src/mcp/mcpservices.h).

## Tools

Use `tools/list` on the connected client for available actions and schemas.
[Registration](../../src/mcp/mcptools.cpp) points to each implementation.
Keep detailed examples and output fields in [the agent topics](../../resources/ai/tools/)
registered in [ai.qrc](../../resources/ai.qrc). Clients can use `get_agent_file`
or `decenza://tools/<topic>`. Keep discovery descriptions short because clients
can cache or truncate the list.

- Add an action to the existing subject where possible. Use
  [McpToolRegistry](../../src/mcp/mcptoolregistry.h) to declare schema, tier,
  category, required arguments, availability and confirmation beside the handler.
  `.needs` rejects empty strings, so omit fields where empty means clear.
- `.onlyWhile` gates machine capabilities in discovery and dispatch. Ask the
  [machine model](MACHINE_MODELS.md). Keep the setting allowlist and mutability
  in [settingGroups](../../src/mcp/mcptools_settings.cpp). Never expose a way
  to change the assistant’s own access, confirmation, credentials or remote access.
- On surface changes follow [the budget and fingerprint checker](../../scripts/check_mcp_tool_budget.py)
  and update `McpSurfaceVersion` in [mcpserver.h](../../src/mcp/mcpserver.h).
  Verify the actual listing and reconnect cached clients.
- For dialing, `context` describes stored history while `get_next_shot` reads
  live settings. Request full knowledge only when needed. See
  [advisor differences](AI_ADVISOR.md#what-differs-between-paths) and
  [the pending tasting fix](../plans/2026-12-28-audit-follow-ups.md#advisor-and-mcp-tasting-feedback).

## Access and confirmation

[The registry](../../src/mcp/mcptoolregistry.h) resolves the action before
dispatch. Its category determines the minimum access level and whether the
call consumes control quota. Unresolved actions take the strictest category.
An authorized action still needs valid arguments, device support and state.

| Mechanism | Behavior |
|---|---|
| Access | Monitor permits reads, Control adds operations and Full Automation adds settings. |
| Confirmation policy | None, Dangerous Only or All Control. Check the action’s declared threshold. Stop remains available without confirmation at sufficient access. |
| `.confirm` | Return a request to the client. Retry with `confirmed: true` only after actual user approval. |
| `.confirmAtMachine` | Hold the request pending a matching application response. Chat confirmation cannot replace this. |

[Global support](../../src/remote/globalsupportservicesource.cpp) handles the
deadline. The confirmation ID is independent of the session ID. A disconnect
abandons the pending call. Reject late replies. **Both native and Wasm can
answer.** Approval alone gives no evidence that anyone is beside the machine.
Follow [physical operation permissions](../../CLAUDE.md#safety-and-authorization).

## Connections

The shared listener binds beyond localhost to support LAN clients. Keep the
[request origin checks](SHOTSERVER.md#cross-site-requests), the MCP origin
allowlist and separate remote admission when changing the listener.

- Local `/mcp` has its own `mcpEnabled` switch. Plain HTTP can expose both
  request data and a configured key on the LAN. `/mcp/setup` handles the device
  certificate for supported clients. Browser trust does not configure Node.
- [RemoteAccess](../../src/network/remoteaccess.cpp) requires networking and
  the corresponding remote switch. **Disabling local MCP leaves remote MCP
  independently controlled.** Check both when disabling access.
- The remote connector uses `/mcp/<token>` through a configured proxy or
  supported Tailscale Funnel build. Treat the entire URL as a credential.
  Rotation revokes the old URL. The [web route](SHOTSERVER.md#remote-web-access)
  uses a separate token and switch. The app process must remain reachable.
- Diagnose listener and tunnel problems under Network. Check origin handling,
  path admission and client configuration before debugging the tool itself.

## Wire behavior

POST carries one JSON-RPC message. Notifications return 202 with no body.
For legacy clients, GET opens SSE and DELETE ends a session. Keep resource
registration and subscription behavior in [mcpresources.cpp](../../src/mcp/mcpresources.cpp).

Use `supportedProtocolVersions` and its modern and legacy subsets. Request
metadata `params._meta["io.modelcontextprotocol/protocolVersion"]` distinguishes
modern calls. Without it, ambiguous calls default to legacy even with a
version header. Without a live legacy session, modern-only methods still
require modern metadata. See `McpServer::isModernRequest`.

| Legacy | Modern |
|---|---|
| Initialize and negotiate. Retain session and subscription handling. | Stateless calls omit the handshake. The central response builder supplies modern framing. |
| Control quota applies per session. | Control quota applies per peer address. |
| Terminated session IDs return 404. Preserve compatibility for unknown IDs. | Reject legacy-only methods for this era. |

## Results and coverage

A tool failure returns a top-level `error` in the handler result. The server
marks the tool result as failed. Protocol errors use JSON-RPC errors instead.
Report missing dependencies, refused inputs and partial results explicitly.
Await the actual terminal operation. Distinguish a successful no-op from a
changed row.

Use [`mcpLocalTime`](../../src/mcp/mcptoolregistry.h) for ISO 8601 timestamps
with offsets. Identify shots by local date and time in prose. Return string
enums and name fields consistently with units or scales (`doseG`, `enjoyment0to100`).

Check [protocol](../../tests/tst_mcpserver_protocol.cpp),
[sessions](../../tests/tst_mcpserver_session.cpp) and
[tool behavior](../../tests/tst_mcptools.cpp). Exercise both protocol paths,
refused and successful actions, cancellation and the real serialized response.
