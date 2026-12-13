## MODIFIED Requirements

### Requirement: A package MAY own an optional puck-prep component
A package SHALL be able to own at most one `equipment_items` row of
`kind="puckprep"`, whose `attrs` is a checklist config of boolean flags
(`wdt`, `shaker`, `leveler`, `piercing`, `puckScreen`, `paperFilter`,
`topPaperFilter`, `rdt`). It SHALL have no brand/model.
A package with no puck-prep item SHALL remain valid (it is optional, like the
basket). Adding puck prep SHALL NOT require a DB schema migration — it is a new
row of an existing kind.

#### Scenario: Package with puck prep
- **WHEN** a package is created/edited with one or more puck-prep flags set
- **THEN** the package SHALL own one `kind="puckprep"` item carrying those flags

#### Scenario: All flags unchecked = no puck-prep item
- **WHEN** a package's puck prep has every flag cleared
- **THEN** the package SHALL own no `kind="puckprep"` item (the item is deleted / not created)
- **AND** the package SHALL remain valid

### Requirement: The distribution rollup SHALL be derived, not stored
The puck-prep item SHALL persist only its boolean flags. A `distribution` rollup
(`none` | `light` | `thorough`) SHALL be derived at read time as a pure function of
the flags (WDT or shaker → thorough; else RDT or leveler → light; else none — WDT
and shaker weighted equally, not ranked), never stored. Adjusting
the rollup logic SHALL NOT require any data change.

#### Scenario: Distribution derived from flags
- **WHEN** a package's puck prep has `wdt` set
- **THEN** resolving the package SHALL expose `distribution = "thorough"`

#### Scenario: Shaker without WDT
- **WHEN** a package's puck prep has `shaker` set and `wdt` cleared
- **THEN** resolving the package SHALL expose `distribution = "thorough"`

#### Scenario: Leveler alone
- **WHEN** a package's puck prep has only `leveler` set
- **THEN** resolving the package SHALL expose `distribution = "light"`

#### Scenario: Piercing alone
- **WHEN** a package's puck prep has only `piercing` set
- **THEN** resolving the package SHALL expose `distribution = "none"`
