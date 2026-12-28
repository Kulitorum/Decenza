## REMOVED Requirements

### Requirement: MCP — clear auto-load
**Reason**: Clearing is setting none, as in the app.
**Migration**: `recipe` action=auto_load with `recipeId: 0`.

### Requirement: MCP — set auto-load
**Reason**: The tools were regrouped and answer differently.
**Migration**: See "MCP — choosing the auto-load recipe".

### Requirement: MCP — get auto-load
**Reason**: The tools were regrouped and answer differently.
**Migration**: See "MCP — the auto-load recipe is reported with the list".

## ADDED Requirements

### Requirement: MCP — choosing the auto-load recipe

`recipe` action=auto_load, at the settings access level, SHALL set the auto-load recipe to an unarchived recipe, or to none with `0`. Setting one clears profile auto-load.

#### Scenario: Successful set

- **WHEN** the client sends the `recipeId` of an unarchived recipe
- **THEN** that recipe is the auto-load recipe and no profile is

#### Scenario: Clearing it

- **WHEN** the client sends `recipeId: 0`
- **THEN** no recipe is auto-loaded and the revert minutes are unchanged

#### Scenario: A recipe that cannot be loaded

- **WHEN** the client sends no `recipeId`, or one that is archived or does not exist
- **THEN** the call returns an error saying which and nothing changes

### Requirement: MCP — the auto-load recipe is reported with the list

`recipe` action=list SHALL report the auto-load recipe as `autoLoadRecipeId`, or `null` when there is none.

#### Scenario: Configured auto-load is reported

- **WHEN** a client lists the recipes and an auto-load recipe is set
- **THEN** `autoLoadRecipeId` is its id
