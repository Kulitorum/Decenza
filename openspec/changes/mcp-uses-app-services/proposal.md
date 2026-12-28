## Why
The app and its AI tools reach the same answers by different code. A recipe made by an AI poured hot water at a fixed flow because the tool prepared recipes its own way; the drink a recipe makes was worked out in three places that disagreed on tea and filter; a profile's stored brew temperature can differ from what every step brews.

## What Changes
- A profile's brew temperature is its first step's temperature. Saved profiles no longer carry a number of their own; one in a file is ignored on read, except where a Pressure or Flow profile's steps are generated from it.
- Every AI tool calls the service the app's screens call. What stays in the MCP code is each tool's description, permissions and reply format.
- Rules worked out in more than one place get one version: the drink a recipe makes, the recipe a shot makes, the selected steam settings.
- **BREAKING (AI tools)**: the 66 tools become 20, one per subject, each with an `action`. Inputs and replies match the services, and an unknown argument or a value outside its range is refused.
- The tools reach more of what the screens can do: profile favorites, copies and Visualizer imports; the history screen's filters; deleting bags and retiring equipment; flush presets, lights and the steam wand purge; more settings; whether an update is available.
- The AI can no longer change its own access or confirmation level.
- What only some machines have is listed only while such a machine is connected.

## Capabilities
### New Capabilities
### Modified Capabilities
- `profile-editor-parity`: the brew temperature is the first step's
- `brew-overrides`: overrides are measured from the first step
- `profile-dial-in-diff`: no separate brew temperature is compared
- `recipe-activation`: the offset is against the first step
- `mcp-server`: twenty tools on the app's services, which refuse what they do not declare
- `mcp-action-dispatch`: a missing action or argument is refused before a confirmation is asked
- `mcp-tool-surface-budget`: 30 tools and 48 KB
- `mcp-tool-outcome-reporting`: a comparison needs every shot; a no-op reports the resulting state
- `profile-auto-load`, `recipe-auto-load`: set, cleared and read through the `profile` and `recipe` tools

## Impact
`src/mcp/`, `src/profile/`, `src/remote/`, `src/history/recipe*`, the recipe wizard, and the MCP surface version. No database or file migration.
