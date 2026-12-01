# Spec Delta

## MODIFIED Requirements

### Requirement: Bags are creatable via MCP with kind stamped at creation

The MCP server SHALL provide bag creation through the `bag` tool's `create` action at the write access level, with kind `coffee` (default) or `tea` and at least one of roasterName or coffeeName required. Kind-gated fields SHALL be rejected in both directions, and details SHALL land in the bag blob via the shared merge helper. The created bag SHALL enter the inventory unless created with `inInventory: false`, and SHALL NOT become the active bag; the `select` action activates it.

#### Scenario: Create a tea bag with brewing data
- **WHEN** an MCP client calls `bag action=create` with kind "tea", a brand/name, teaType, and brewTempC
- **THEN** the bag appears in `bag action=list` with kind "tea" and its brewing fields, and the active bag is unchanged

#### Scenario: Kind-gated create
- **WHEN** an MCP client calls `bag action=create` with kind "coffee" and a teaType
- **THEN** the create is rejected with an error naming the tea-only fields

#### Scenario: Coffee-only fields rejected on tea
- **WHEN** an MCP client calls `bag action=create` with kind "tea" and a roastLevel or grinderSetting
- **THEN** the create is rejected with an error naming the coffee-only fields

### Requirement: shots_update reaches every field the shot pages edit
`shots_update` SHALL accept every shot field the app and web shot pages can set, including a bag pick (`bagId`), the equipment package and the taste axes. A shot's bean, Bean Base link and storage dates SHALL be set only by `bagId` (the shot records that bag's current bean values); a `bagId` of 0 or less SHALL clear it. A request naming a bean field, `beanBase` or a storage date SHALL be refused with the field's name and a pointer to `bagId`.

#### Scenario: Correcting a shot's storage dates
- **WHEN** a client needs a shot to show different storage dates
- **THEN** it sends the `bagId` of a bag carrying those dates, and the shot records that bag's values

#### Scenario: A thaw before the freeze is refused
- **WHEN** a client sends `defrostDate` or any other storage date
- **THEN** the update is refused, names the field, and says to set the bean with `bagId`; nothing is written

#### Scenario: A bag pick refuses fields it would overwrite
- **WHEN** a client sends `bagId` together with `beanBrand` or a storage date
- **THEN** the update is refused and names the clashing fields

## ADDED Requirements

### Requirement: The bag tool links a Bean Base entry
The `bag` tool's create and update actions SHALL accept a Bean Base entry (`beanBase`, as `bean_search` returns it) and the storage dates, so an MCP client can link or correct a past shot's bean with a finished bag that stays out of live inventory. `bean_search` SHALL point clients at the `bag` tool for linking.

#### Scenario: Linking a past shot to a Bean Base entry
- **WHEN** a client creates a finished bag (`inInventory: false`) with a `beanBase` entry and then calls `shots_update` with that `bagId`
- **THEN** the shot shows the linked entry and the bag is not in the live inventory

