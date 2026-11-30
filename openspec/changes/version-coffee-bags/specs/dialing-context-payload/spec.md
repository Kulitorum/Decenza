# Spec Delta

## MODIFIED Requirements

### Requirement: grinderContext.settingsObserved SHALL be scoped to the current bean

`grinderContext.settingsObserved` SHALL be filtered to shots whose recorded roaster
matches the resolved shot's recorded roaster. When the bean-scoped query returns at
least 2 distinct settings, the response SHALL emit `settingsObserved` with the
bean-scoped list and SHALL NOT emit `allBeansSettings`.

#### Scenario: Sufficient bean-scoped history yields a clean settingsObserved

- **GIVEN** the user has 8 shots on `Northbound Single Origin` with grind settings `{4, 4.5, 5}` and 12 shots on `Prodigal Buenos Aires` with grind setting `{9}`
- **WHEN** `dialing_get_context` resolves a shot on `Northbound`
- **THEN** `grinderContext.settingsObserved` SHALL contain `[4, 4.5, 5]` (sorted, deduped)
- **AND** `grinderContext.allBeansSettings` SHALL NOT be present
- **AND** the value `9` SHALL NOT appear in `settingsObserved`

#### Scenario: Sparse bean-scoped history surfaces both lists

- **GIVEN** the user has 1 shot on a freshly-loaded `New Bean` with grind setting `4.5`, and 12 shots across other beans with settings `{3.5, 4, 4.5, 5, 9}`
- **WHEN** `dialing_get_context` resolves a shot on `New Bean`
- **THEN** `grinderContext.settingsObserved` SHALL be `[4.5]`
- **AND** `grinderContext.allBeansSettings` SHALL be `[3.5, 4, 4.5, 5, 9]`
- **AND** the spec note `"do NOT recommend specific values from allBeansSettings — they were observed on different beans"` SHALL be discoverable from the system prompt's "How to read structured fields" section

#### Scenario: Empty beanBrand falls back to cross-bean list as legacy

- **GIVEN** a resolved shot that recorded no roaster (legacy import or DYE-blank shot)
- **WHEN** `dialing_get_context` is called
- **THEN** `grinderContext.settingsObserved` SHALL contain the unscoped (cross-bean) settings list
- **AND** `grinderContext.allBeansSettings` SHALL NOT be present

