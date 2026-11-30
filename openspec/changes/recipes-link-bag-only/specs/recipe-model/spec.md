# Spec Delta

## MODIFIED Requirements

### Requirement: Recipes link a specific bag
A recipe SHALL link a specific bag via a `bag_id` column, riding transfer and backup import with id remapping like `equipment_id`. The bag link SHALL be the recipe's only bean data: a recipe SHALL NOT store its own bean identity, and every surface showing or matching a recipe's bean SHALL read the linked bag. Activation SHALL use the linked bag directly, never most-recently-used resolution. A recipe MAY have no bag.

#### Scenario: Two open bags of the same bean
- **WHEN** two recipes link two different open bags of the same bean and each is activated in turn
- **THEN** each activation selects exactly its own linked bag and applies its own grind

#### Scenario: Bean-less recipe unaffected
- **WHEN** a recipe with no bag link is activated
- **THEN** the active bag is cleared and recipe-local grind applies, as `recipe-activation` requires

#### Scenario: Renaming a bag renames it on its recipes
- **WHEN** the user renames a bag's roaster or coffee and opens the recipe list
- **THEN** every recipe linked to that bag shows the new name, and the recipes' own names are unchanged

#### Scenario: A bean named on a recipe write resolves to a bag
- **WHEN** an MCP or web client creates or updates a recipe naming a bean by Bean Base id or roaster and coffee, with no bag id
- **THEN** the recipe links that bean's most recently used open bag of the recipe's kind and the bean fields are not stored on the recipe; a create naming a bean with no open bag is bean-less and says so

#### Scenario: A partial bean edit keeps the link
- **WHEN** an MCP client updates only a linked recipe's coffee name
- **THEN** the name is merged over the recipe's current bag before resolving, and if no bag matches the recipe keeps its existing bag and the response says nothing matched

#### Scenario: Promoting a shot links the shot's bag
- **WHEN** the user promotes a shot that recorded a bag to a recipe
- **THEN** the recipe links that same bag

## ADDED Requirements

### Requirement: Existing recipes keep their bean when the copy is removed
On upgrade, each recipe that stored a bean identity but had no bag SHALL link a bag of the recipe's kind (tea for tea drink types, else coffee) with that identity, preferring an open bag, then the most recently used. When none matches, a finished bag of that kind and identity SHALL be created for the recipe to link.

#### Scenario: Identity-only recipe gains its bag
- **WHEN** the database migrates with a recipe that names roaster "Onyx" and coffee "Geometry" but has no bag, and a finished Onyx Geometry bag exists
- **THEN** the recipe links that bag and shows the bag-finished state

#### Scenario: Unmatched recipe still wakes on restock
- **WHEN** the database migrates with a recipe naming a bean no bag has, and the user later adds a bag of that bean
- **THEN** the recipe showed the bag-finished state until then, and relinks to the new bag

#### Scenario: Linked recipe is unchanged
- **WHEN** the database migrates with a recipe already linked to a bag
- **THEN** the recipe keeps that link and shows that bag's current name

#### Scenario: Tea recipe keeps a tea bag
- **WHEN** the database migrates with an identity-only tea recipe whose identity also matches a coffee bag
- **THEN** the recipe links a tea bag with that identity, created finished if none exists
