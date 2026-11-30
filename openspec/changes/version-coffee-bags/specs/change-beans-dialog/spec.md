# Spec Delta

## MODIFIED Requirements

### Requirement: Created bag added to inventory; activation follows context semantics
When the user confirms a bag in the details form (Tier 1–5 paths), the bag SHALL be created and added to inventory, except when the dialog was opened from a historical shot: then the confirmed bean is placed by "Finding a bag for a bean" (`bean-values`), so a bag it creates is finished and stays out of the live inventory. Whether it becomes the active bag, or is applied to a shot, follows the context-dependent selection semantics below — creation never unconditionally changes `activeBagId`.

#### Scenario: Bag creation from brew settings
- **WHEN** the user confirms a bag details form having opened the dialog from brew settings
- **THEN** the new bag SHALL appear in the inventory view
- **AND** `activeBagId` SHALL be set to the new bag
- **AND** the Change Beans dialog SHALL close

#### Scenario: Bag creation from a historical shot
- **WHEN** the user confirms a bag details form having opened the dialog from a historical shot's detail page
- **THEN** the bean SHALL be placed by "Finding a bag for a bean", creating a finished bag only when none matches, and that shot SHALL record its values
- **AND** `activeBagId` SHALL remain unchanged

### Requirement: Selection semantics depend on opening context
What happens when a bag is selected SHALL depend on where the dialog was opened:
- **Brew settings / Beans window / idle page**: set `activeBagId` (affects the next shot)
- **Post-shot review and historical shot detail**: point only that shot at the selected bag's current bean values (`bean-values`); the shot then shows that bag's bean and storage dates. A latest-shot correction can be offered for the next shot separately under `shot-review-carry-forward`.

#### Scenario: Fixing the wrong bag after a shot
- **WHEN** the user opens Change Beans from the post-shot review page and selects a different bag
- **THEN** the just-saved shot SHALL record the selected bag's current values
- **AND** the active bag and next-shot settings SHALL remain unchanged until a carry-forward offer is accepted

#### Scenario: Re-linking a historical shot
- **WHEN** the user opens Change Beans from a historical shot's detail page and selects a bag
- **THEN** that shot SHALL record the selected bag's current values
- **AND** `activeBagId` SHALL remain unchanged

