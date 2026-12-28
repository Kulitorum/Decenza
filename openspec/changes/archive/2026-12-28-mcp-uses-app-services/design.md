## Context
The web client's shared services (`src/remote/*.rep` with a `Native…Source` on the host) already hold the checks and storage calls the screens use. No MCP tool used them.

## Goals / Non-Goals
**Goals:** one path to each answer; less MCP code; the tools reach what the screens do, where that makes sense; no change to what the screens do.
**Non-Goals:** converting stored shots or profiles; handling a change of machine in the middle of a chat (most people have one).

## Decisions
- **Tools call the host-side sources, not the QML facades.** A facade runs one operation at a time and answers "busy"; a source takes concurrent requests by id. `mcpCallService` sends one request and returns the reply to its id.
- **Tools register after the services exist**: `main.cpp` fills one `McpServices` and calls `registerMcpTools()` once.
- **One tool per subject, with actions.** Clients cut long tool lists, and an assistant picks better from twenty subjects than from sixty verbs. The cost: a client's "always allow" covers the whole tool, so what an action needs, and whether and where it asks for confirmation, is declared per action and enforced by the server.
- **Left out on purpose.** Security: passwords, keys, sign-ins, remote access, the AI's own limits. Hard to undo: factory reset, restoring a backup, moving data between devices, firmware updates. Needs someone at the machine: descaling, transport mode. Better on screen: the home screen layout, translations.
- **Machine-specific actions ask the machine layer** whether the connected machine has them, for the listing and for the call. No list-changed notification.
- **Main specs keep some old tool names.** One requirement maps each to its replacement, instead of restating dozens of requirements whose behaviour did not change.
- **A shot reply carries the recipe it would make** (`recipeFields`), so the wizard and `recipe` action=create_from_shot share one rule.
- **The first step is the brew temperature.** Decaid has no profile-level temperature. A saved profile has no such field: nothing reads our files for it, and Visualizer drops it from its JSON download. A shot upload still sends it in the settings Visualizer builds its Tcl download from, and the built-ins keep what their de1app file declares. A shot's temperature change is measured from the profile stored with that shot, so old shots need no conversion.

## Risks / Trade-offs
- An AI client that kept the old tool list gets an error naming the unknown tool until it reconnects. → The surface version changes, and the changed inputs are listed in the PR.
- Eight bundled profiles show a different temperature than before. → The new number is the one that brews.
