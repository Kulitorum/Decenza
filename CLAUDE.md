# Decenza

Read the private `CLAUDE.local.md` at the start of work if present.

Qt/C++ controller for Decent espresso machines. Android tablets are the primary deployment platform. Consider their performance, hardware and usability while maintaining support for iOS, desktop and the Wasm web client. Choose implementation order to suit the task.

## Safety and authorization

- Before testing machine controls, [verify the live target](docs/simulation.md#enabling-simulation). Never initiate a physical operation without explicit authorization. Stop unintended operation immediately and inform the user.
- Ask the user to start or restart Decenza for live testing. Never launch or foreground it without permission. Verify which checkout, process and port you are driving. Never move or modify production data for testing without permission.
- Use only the paid AI provider and model the user selected. A configured key grants no spending authority. Report failures without silently substituting another provider or model. If the work requires additional providers or models, explain why and obtain approval first.
- Preserve functionality and agreed behavior. Explain any proposed removal, narrowing or material design change and get approval before proceeding. Make routine implementation decisions independently.

## Building

Use **Qt Creator MCP only** for local builds and tests. If blocked, stop and ask. Shell build commands in the guides are for humans and CI.

**Before every build and every test run**, confirm that Qt Creator's active project path matches this exact workspace and check for ongoing work. Qt Creator is shared. Ask before switching projects or sessions, changing configuration or interrupting work. Proceed on the correct idle project without extra permission. Use the connected tools' current descriptions for arguments and completion status.

See [CI/CD](docs/CLAUDE_MD/CI_CD.md) for requested CI builds and releases.

## Design and implementation

- **One source of truth.** Search for existing code before implementing new logic. Reuse or extend it. Never independently maintain two implementations, definitions, field lists, formats or policies that must agree. Derive variations from one definition. If a change would require remembering to update multiple places, consolidate the design. Remove existing duplication you encounter when practical.
- Choose the simplest design that meets the requirements. Additional complexity needs a meaningful improvement in functionality, reliability, performance or maintainability. Verify performance assumptions and reconsider optimizations when their premises change.
- Fix worthwhile defects encountered during development. Being pre-existing is never a reason to ignore a defect. Weigh likelihood, consequence, complexity and risk of the fix. Avoid extra complexity for improbable cases with little benefit. Document larger fixes that need a separate PR and remain outstanding in a durable task or issue so they are not forgotten.
- Document deliberate security tradeoffs near the implementation or in its design record. Revisit assessed findings when evidence, behavior or risk changes. Avoid repeating them under unchanged conditions.
- **Only introduce timers when hardware imposes a timing requirement.** Use events and state changes otherwise. When working on existing code, try to remove timers without that hardware justification.
- Keep database and disk work that could affect responsiveness or machine control off the main thread. Move unbounded, history-dependent and frequently repeated work to a worker. Small bounded operations on discrete user actions may run synchronously when their cost is understood. Trace binding frequency and measure when uncertain. Never delay telemetry, stop-at-weight or stop commands.
- Keep migrations simple and compatible with supported databases. Never advance the schema version after a required step fails.

### Qt and conventions

Use stock Qt at the version in [qt-version.txt](qt-version.txt). Verify non-obvious Qt behavior against the configured source (`~/Qt/<version>/Src` on macOS). API and enum names alone are insufficient. Cite source file and line in comments that depend on Qt internals.

Verify suspected Qt bugs in source or a minimal reproduction. Search Qt's issue tracker for a matching report. If none exists, prepare a report and obtain approval from the user whose account will submit it before filing. Cite the QTBUG in any workaround and register it in [Qt workarounds](docs/CLAUDE_MD/QT_WORKAROUNDS.md). Reevaluate the registry on Qt upgrades.

- C++17. Use `PascalCase` classes, `camelCase` methods and variables, `m_` members, `onEventName()` slots, `Q_PROPERTY` with `NOTIFY` for bindable values and `qsizetype` for container sizes. Handle `[[nodiscard]]` results. If deliberately discarding one, use `(void)call()` and briefly explain why that is safe.
- QML. Use `PascalCase.qml` files and `camelCase` IDs and properties. Use `Theme` for styling. Translate all visible text. Read the shared UI, QML Gotchas and accessibility guides before UI changes.
- Keep comments short and clear, usually one or two sentences. Explain non-obvious reasons and constraints. Preserve source citations. Skip implementation narration, development history and PR summaries. Link to documentation for longer explanations. Correct stale comments and shorten verbose ones in code you touch.

## Git Workflow

Follow [CONTRIBUTING](CONTRIBUTING.md) for PR scope, validation, manual updates and review gates. Use [audit-code](.claude/skills/audit-code/SKILL.md) for code reviews and audits. Use [merge-pr](.claude/skills/merge-pr/SKILL.md) for requested merges.

Never edit `openspec/specs/` by hand. Change requirements through a new OpenSpec delta. Only OpenSpec archive or an explicitly requested spec sync writes the main specs. Deltas cannot change an existing spec's `## Purpose`.

## Documentation and memory

Maintain each rule, procedure and technical fact in one authoritative location. Link to it elsewhere. Keep this file to essential cross-cutting guidance and an index. Update existing documentation when behavior changes and remove obsolete information. Keep history in Git, issues or design records unless it explains a current constraint.

Use memory only for useful personal context and facts unavailable elsewhere. Keep rules, project documentation, procedures, implementation details and temporary task status out of memory. Never turn a single user correction into a standing instruction without explicit agreement.

## Reference Documents

Use the index to read only the guides relevant to the change.

| Guide | When to read |
|---|---|
| [PROJECT_STRUCTURE.md](docs/CLAUDE_MD/PROJECT_STRUCTURE.md) | Source map and host data flow |
| [SHARED_UI.md](docs/CLAUDE_MD/SHARED_UI.md) | All UI changes, shared services, QML registration and Wasm |
| [QML_GOTCHAS.md](docs/CLAUDE_MD/QML_GOTCHAS.md) | QML Gotchas, type exposure, text, input, settings search and lint |
| [ACCESSIBILITY.md](docs/CLAUDE_MD/ACCESSIBILITY.md) | UI controls, TalkBack, VoiceOver and focus order |
| [QML_NAVIGATION.md](docs/CLAUDE_MD/QML_NAVIGATION.md) | StackView, phase changes and operation pages |
| [EMOJI_SYSTEM.md](docs/CLAUDE_MD/EMOJI_SYSTEM.md) | Emoji rendering, assets and icon choice |
| [SETTINGS.md](docs/CLAUDE_MD/SETTINGS.md) | Settings domains, properties and QML access |
| [LOGGING.md](docs/CLAUDE_MD/LOGGING.md) | Before adding any log line or subsystem |
| [TESTING.md](docs/CLAUDE_MD/TESTING.md) | Test design, failures, simulator coverage and shot replay |
| [PLATFORM_BUILD.md](docs/CLAUDE_MD/PLATFORM_BUILD.md) | Platform setup, signing and installer details |
| [CI_CD.md](docs/CLAUDE_MD/CI_CD.md) | CI checks, test builds, versions and publishing |
| [BUILD_PERFORMANCE.md](docs/CLAUDE_MD/BUILD_PERFORMANCE.md) | QML compiler, caching and rebuilds |
| [QT_WORKAROUNDS.md](docs/CLAUDE_MD/QT_WORKAROUNDS.md) | Qt upgrades and adding or removing workarounds |
| [IOS_CRASH_SYMBOLICATION.md](docs/CLAUDE_MD/IOS_CRASH_SYMBOLICATION.md) | iOS crash reports and symbols |
| [MACHINE_MODELS.md](docs/CLAUDE_MD/MACHINE_MODELS.md) | Any machine or firmware dependent behavior |
| [BLE_PROTOCOL.md](docs/CLAUDE_MD/BLE_PROTOCOL.md) | BLE transport, retries, priority and hardware controls |
| [FIRMWARE_UPDATE.md](docs/CLAUDE_MD/FIRMWARE_UPDATE.md) | Firmware sources, validation and recovery |
| [AUTO_FLOW_CALIBRATION.md](docs/CLAUDE_MD/AUTO_FLOW_CALIBRATION.md) | Flow calibration and convergence |
| [SAW_LEARNING.md](docs/CLAUDE_MD/SAW_LEARNING.md) | Stop-at-weight learning |
| [PROFILE_EDITORS.md](docs/CLAUDE_MD/PROFILE_EDITORS.md) | Editors, frames, serialization and built-in profiles |
| [RECIPES.md](docs/CLAUDE_MD/RECIPES.md) | Drink settings and activation |
| [BEAN_BASE.md](docs/CLAUDE_MD/BEAN_BASE.md) | Bean search, identity and API limits |
| [VISUALIZER.md](docs/CLAUDE_MD/VISUALIZER.md) | Visualizer sync, metadata and profile transfer |
| [DECENT_UPLOAD.md](docs/CLAUDE_MD/DECENT_UPLOAD.md) | Decent account uploads and test cleanup |
| [DATA_MIGRATION.md](docs/CLAUDE_MD/DATA_MIGRATION.md) | Transfer between devices |
| [MCP_SERVER.md](docs/CLAUDE_MD/MCP_SERVER.md) | MCP services, actions, permissions and wire format |
| [AI_ADVISOR.md](docs/CLAUDE_MD/AI_ADVISOR.md) | Advisor context, knowledge and conversations |
| [SHOTSERVER.md](docs/CLAUDE_MD/SHOTSERVER.md) | HTTP listener, endpoints and asynchronous responses |
| [WIDGET_SNAPSHOT.md](docs/CLAUDE_MD/WIDGET_SNAPSHOT.md) | Home Screen widget transport and display |
| [CUP_FILL_VIEW.md](docs/CLAUDE_MD/CUP_FILL_VIEW.md) | Cup rendering and shaders |
| [PERFORMANCE_BASELINE.md](docs/CLAUDE_MD/PERFORMANCE_BASELINE.md) | Chart performance measurements |
| [Shot history](docs/SHOT_HISTORY.md) | Before changing storage or migrations |
| [Shot review](docs/SHOT_REVIEW.md) | Detectors, summary, badges and persistence |
| [Layout](docs/layout.md) | Widgets, gestures and actions |
| [Simulation](docs/simulation.md) | Simulator capabilities and defaults |
