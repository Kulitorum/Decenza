## REMOVED Requirements

### Requirement: MCP — clear auto-load
**Reason**: Clearing is setting none, as in the app.
**Migration**: `profile` action=auto_load with `filename: ""`.

### Requirement: MCP — set auto-load
**Reason**: The tools were regrouped and answer differently.
**Migration**: See "MCP — choosing the auto-load profile".

### Requirement: MCP — get auto-load
**Reason**: The tools were regrouped and answer differently.
**Migration**: See "MCP — the auto-load profile is marked in the list".

## ADDED Requirements

### Requirement: MCP — choosing the auto-load profile

`profile` action=auto_load, at the settings access level, SHALL set the auto-load profile to a favorite's `filename`, or to none with `""`. Setting one clears recipe auto-load. The revert minutes SHALL be the `autoLoadRevertMinutes` setting, refused outside 0 to 60.

#### Scenario: Successful set
- **WHEN** the client sends the `filename` of a favorite
- **THEN** that profile is the auto-load profile and no recipe is

#### Scenario: Clearing it
- **WHEN** the client sends `filename: ""`
- **THEN** no profile is auto-loaded, and the revert minutes and any auto-load recipe are unchanged

#### Scenario: Not a favorite
- **WHEN** the client sends no `filename`, or one that is not a favorite's
- **THEN** the call returns an error saying what it needs and nothing changes

### Requirement: MCP — the auto-load profile is marked in the list

`profile` action=list SHALL mark the auto-load profile with `autoLoad: true`.

#### Scenario: Configured auto-load is reported
- **WHEN** a client lists the profiles and an auto-load profile is set
- **THEN** that row alone has `autoLoad: true`
