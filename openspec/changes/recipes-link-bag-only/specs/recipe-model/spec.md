# Spec Delta

## MODIFIED Requirements

### Requirement: Recipes link a specific bag
A recipe SHALL link a specific bag via a `bag_id` column, riding transfer and backup import with id remapping like `equipment_id`. The bag link SHALL be the recipe's only bean data: a recipe SHALL NOT store its own bean identity, and every surface showing, searching or sorting a recipe's bean SHALL read the linked bag. Activation SHALL use the linked bag directly, never most-recently-used resolution. A recipe MAY have no bag.

#### Scenario: Two open bags of the same bean
- **WHEN** two recipes link two different open bags of the same bean and each is activated in turn
- **THEN** each activation selects exactly its own linked bag and applies its own grind

#### Scenario: Bean-less recipe unaffected
- **WHEN** a recipe with no bag link is activated
- **THEN** the active bag is cleared and recipe-local grind applies, as `recipe-activation` requires

#### Scenario: Renaming a bag renames it on its recipes
- **WHEN** the user renames a bag's roaster or coffee and opens the recipe list
- **THEN** every recipe linked to that bag shows the new name, and the recipes' own names are unchanged

#### Scenario: Promoting a shot links the shot's bag
- **WHEN** the user promotes a shot that recorded a bag to a recipe
- **THEN** the recipe links that same bag, and a shot with no bag promotes a bean-less recipe

## ADDED Requirements

### Requirement: Recipe writes name a bean only by bag
Recipe create, update and clone, from MCP, the web and the app, SHALL set a recipe's bean only through `bagId`. A write naming `beanBaseId`, `roasterName` or `coffeeName` SHALL be refused with the field's name and a pointer to the bag tools.

#### Scenario: An MCP client names a bean
- **WHEN** an MCP client calls `recipe_create` with `roasterName` and `coffeeName`
- **THEN** the call is refused, names those fields, and says to pick or create a bag and pass its `bagId`

### Requirement: Existing recipes keep their bean when the copy is removed
On upgrade, each recipe that stored a bean identity but had no bag SHALL link a bag of the recipe's kind holding that bean (`sameBean`: a same Bean Base id match first, then open before finished, then most recently used); when none does, a finished bag of that kind and bean SHALL be created for it.

#### Scenario: Identity-only recipe gains its bag
- **WHEN** the database migrates with a recipe that names roaster "Onyx" and coffee "Geometry" but has no bag, and a finished Onyx Geometry bag exists
- **THEN** the recipe links that bag and shows the bag-finished state

#### Scenario: Unmatched recipe still wakes on restock
- **WHEN** the database migrates with a recipe naming a bean no bag has, and the user later adds a bag of that bean
- **THEN** the recipe showed the bag-finished state until then, and relinks to the new bag

#### Scenario: Link to a deleted bag
- **WHEN** the database migrates with a recipe whose `bag_id` names a bag that no longer exists
- **THEN** it counts as having no bag: with a stored identity it is linked like any identity-only recipe, and without one it is left bean-less

#### Scenario: Hot-water tea recipe with no stored drink type
- **WHEN** the database migrates with an identity-only recipe with no stored drink type, no profile and a hot-water block
- **THEN** it links a tea bag of its bean, created finished if none exists

#### Scenario: Tea recipe with no stored drink type keeps a tea bag
- **WHEN** the database migrates with an identity-only recipe with no stored drink type whose shots used tea bags, and whose bean also matches a coffee bag
- **THEN** the recipe links a tea bag of that bean, created finished if none exists

### Requirement: A recipe's bag kind on upgrade
When the upgrade links or creates a bag for a recipe, the kind SHALL be tea when the recipe's stored drink type is a tea type, or, with none stored, when it has no profile and a hot-water block, when most of its shots' bags are tea, or when its embedded profile is a tea type; else coffee.

#### Scenario: Kind from the shots' bags
- **WHEN** a recipe with no stored drink type migrates and most of its shots used tea bags
- **THEN** its bag is a tea bag

### Requirement: Recipe import matches on name and profile
Importing recipes (device transfer, backup restore) SHALL treat a source recipe as already present when a destination recipe has the same name and profile title, case-insensitive, preferring the same archived state, then the highest id; only an active source recipe may match an archived one. A destination recipe the same import already inserted or matched SHALL never be matched again.

#### Scenario: Restoring a backup after a roll
- **WHEN** a backup is restored after one of its recipes rolled from its bag to the successor bag
- **THEN** the recipe is not duplicated, and its shots point at the existing recipe

#### Scenario: Archived and active recipes of one name
- **WHEN** a source with an archived "Daily" and an active "Daily" on the same profile is transferred to a device with no "Daily"
- **THEN** both are imported, each keeping its archived state, and each shot points at its own recipe

#### Scenario: An archived source recipe never takes an active match
- **WHEN** a source with an archived "Daily" and an active "Daily" is imported into a device whose only "Daily" is active
- **THEN** the active source recipe matches it and the archived one is imported as archived, so no two active recipes share the name

#### Scenario: A legacy source recipe with no bag
- **WHEN** a source from before this change holds a recipe with a stored bean identity and no mapped bag
- **THEN** it is given a bag by the upgrade's rule only if it is inserted, never when it matches an existing recipe

#### Scenario: Two devices share a recipe name
- **WHEN** a recipe named "Daily" on the same profile but a different bean is transferred to a device that already has "Daily"
- **THEN** the transferred shots point at the destination's "Daily"; each shot keeps its own bag
