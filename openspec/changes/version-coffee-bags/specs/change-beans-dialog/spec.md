# Spec Delta

## MODIFIED Requirements

### Requirement: Created bag added to inventory; activation follows context semantics
When the user confirms a bag in the details form (Tier 1–5 paths), the bag SHALL be created and added to inventory. Whether it becomes the active bag, or is applied to a shot, follows the context-dependent selection semantics below — creation never unconditionally changes `activeBagId`.

#### Scenario: Bag creation from brew settings
- **WHEN** the user confirms a bag details form having opened the dialog from brew settings
- **THEN** the new bag SHALL appear in the inventory view
- **AND** `activeBagId` SHALL be set to the new bag
- **AND** the Change Beans dialog SHALL close

#### Scenario: Bag creation from a historical shot
- **WHEN** the user confirms a bag details form having opened the dialog from a historical shot's detail page
- **THEN** the new bag SHALL be created and that shot SHALL link it
- **AND** `activeBagId` SHALL remain unchanged

### Requirement: Selection semantics depend on opening context
What happens when a bag is selected SHALL depend on where the dialog was opened:
- **Brew settings / Beans window / idle page**: set `activeBagId` (affects the next shot)
- **Post-shot review and historical shot detail**: link only that shot to the selected bag; the shot then shows that bag's bean and storage dates. A latest-shot correction can be offered for the next shot separately under `shot-review-carry-forward`.

#### Scenario: Fixing the wrong bag after a shot
- **WHEN** the user opens Change Beans from the post-shot review page and selects a different bag
- **THEN** the just-saved shot SHALL link the selected bag and show its bean
- **AND** the active bag and next-shot settings SHALL remain unchanged until a carry-forward offer is accepted

#### Scenario: Re-linking a historical shot
- **WHEN** the user opens Change Beans from a historical shot's detail page and selects a bag
- **THEN** that shot SHALL link the selected bag
- **AND** `activeBagId` SHALL remain unchanged

## ADDED Requirements

### Requirement: A history pick for a shot links a bag
When the dialog changes the bean of a saved shot and the user picks a shot-history result, the shot SHALL link the bag that history result came from. A Bean Base result SHALL go through the bag details form, roast date user-entered, and the shot SHALL link the bag it creates. A shot SHALL never be left with a bean and no bag.

#### Scenario: Picking a past coffee for an old shot
- **WHEN** the user opens Change Beans on a past shot and picks a history result whose bag was finished
- **THEN** the shot links that finished bag

#### Scenario: Picking a Bean Base coffee for an old shot
- **WHEN** the user opens Change Beans on a past shot and picks a Bean Base result
- **THEN** the details form opens with roast date blank, and on confirm the shot links the bag created from it
