# mcp-action-dispatch Specification

## Purpose
The verb-enum tool convention: how a merged MCP tool declares its actions, and how access level, rate limiting and confirmation resolve per action rather than per tool name.

## Requirements

### Requirement: Merged tools SHALL dispatch on a required `action` argument

A tool with several operations SHALL take a required `action` argument whose enum lists them. `action` SHALL have no default. A call with a missing or unrecognised `action`, or without an argument that action needs, SHALL fail with an error naming the valid actions or the missing argument, before any confirmation is asked.

#### Scenario: Action selects the behaviour
- **WHEN** a client calls `preset` with `action: "select"`, a kind and a valid index
- **THEN** that preset is selected

#### Scenario: Missing action
- **WHEN** a client calls a tool with several operations and no `action`
- **THEN** the response is an error listing the tool's valid actions
- **AND** no state changes

#### Scenario: Unknown action
- **WHEN** a client calls such a tool with `action: "frobnicate"`
- **THEN** the response is an error listing the tool's valid actions
- **AND** no state changes

#### Scenario: Missing argument on an action that confirms
- **WHEN** a client calls `recipe` with `action: "delete"` and no `recipeId`
- **THEN** the response is an error naming `recipeId`, and no confirmation is asked

### Requirement: Access level, rate limiting, and confirmation SHALL resolve per action

Each action SHALL declare its own category, which determines access level and whether the call counts against the control/settings rate limit, and whether it asks for confirmation, at which level, and in the chat or on the machine's screen. The server SHALL resolve all of these from the tool name and the call's arguments. Handlers SHALL NOT inspect the `confirmed` argument; the server strips it before dispatch.

#### Scenario: Read action is not rate-limited
- **WHEN** a client calls `preset` with `action: "list"`
- **THEN** the call does not increment the control-call counter and is not refused by the rate limiter

#### Scenario: Destructive action still confirms
- **WHEN** a client calls `recipe` with `action: "delete"`, a recipe and no `confirmed`
- **THEN** the server returns a `needs_confirmation` payload before the handler runs

#### Scenario: Confirmation names the action
- **WHEN** a confirmation is raised
- **THEN** the payload's `action` field is `<tool>.<action>` and its description names the operation

#### Scenario: Read action does not confirm
- **WHEN** a client calls `calibration` with `action: "get"`
- **THEN** no confirmation is raised

### Requirement: Gating SHALL fail closed on an unresolvable action

When `action` is absent or is not a declared value, the server SHALL rate-limit and gate the call as the most restrictive action the tool declares, and SHALL NOT run any handler.

#### Scenario: Omitted action cannot bypass confirmation
- **WHEN** a client calls a tool that has a confirmable action, with no `action` and no `confirmed`
- **THEN** the call is refused and no handler runs

#### Scenario: Omitted action cannot bypass access level
- **WHEN** a client at Monitor access calls a tool that has a settings-level action, with no `action`
- **THEN** the call is refused, not executed
