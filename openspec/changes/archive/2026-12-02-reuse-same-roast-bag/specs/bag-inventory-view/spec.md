## MODIFIED Requirements

### Requirement: Restock SHALL create a new bag from an existing one

Restock SHALL be offered on finished bags and on bags in inventory. It SHALL open the new-bag form prefilled from that bag's identity, bean details, dose and yield, with roast date, freezer dates, opened date and notes left blank. Saving SHALL create a new bag, unless a bag of that roast already exists (see "A bag of an existing roast is reused, not duplicated"), and SHALL leave the original bag's state unchanged unless the original is that bag.

#### Scenario: Restock on a bag still in use keeps it in inventory

- **WHEN** the user taps Restock on a bag in inventory and saves a new roast date
- **THEN** a new bag of that coffee SHALL be added and the original SHALL stay in inventory

## ADDED Requirements

### Requirement: A bag of an existing roast is reused, not duplicated

Creating a bag from the Beans window, Restock, the Change Beans dialog (outside a historical shot) or MCP SHALL first look for a bag, in inventory or finished, of the same kind, the same bean (`sameBean`) and the same roast day. When one exists it SHALL be used instead of a new bag, a finished one SHALL return to inventory, and the user SHALL be told. A request for a finished bag (placing a past shot's bean) SHALL always get its own bag.

#### Scenario: Restock with the roast date of a finished bag

- **GIVEN** a finished bag of a coffee roasted on 2026-11-11
- **WHEN** the user restocks that coffee with roast date 2026-11-11
- **THEN** no new bag is created, the finished bag returns to inventory, and the dialog says the bag was reopened

#### Scenario: A different roast date makes a new bag

- **WHEN** the user adds a bag of a coffee they have, with a roast date no bag of it has
- **THEN** a new bag is created

#### Scenario: A finished-bag request gets its own bag

- **GIVEN** an open bag of a coffee roasted on 2026-11-11
- **WHEN** an MCP client creates a finished bag of that coffee and roast date
- **THEN** a new finished bag is created and the open bag is unchanged

#### Scenario: MCP create reports the reuse

- **WHEN** an MCP client creates a bag whose coffee and roast date match an existing bag
- **THEN** the reply returns that bag with `reused: true`

### Requirement: A reused bag keeps its own details

A reused bag SHALL take only its return to inventory and a freeze entered on the form; every other field on the form SHALL be left unapplied, and the user SHALL be told to change the bag's details with Edit.

#### Scenario: Form details are not applied

- **GIVEN** an existing bag with notes and a dose
- **WHEN** the user adds that roast again with other notes and another dose
- **THEN** the bag keeps its notes and dose, and the message points to Edit

### Requirement: A bag without a roast date is always new

A blank roast date SHALL never match an existing bag, so a bag saved without a roast date is always created.

#### Scenario: No roast date always makes a new bag

- **GIVEN** a bag of a coffee with no roast date
- **WHEN** the user adds that coffee again without a roast date
- **THEN** a new bag is created

### Requirement: Freezing part of an open bag keeps the portion in use

Freezing a bag in inventory that is not yet frozen and has an opened date, from the card's Freeze action, MCP or a reused bag, SHALL keep the frozen date given and record a thaw on that same day for the portion still in use. That portion SHALL keep its opened date, rest ages SHALL count from the frozen date given, and each later thaw SHALL be accepted.

#### Scenario: Freeze part of a bag already in use

- **GIVEN** an open bag roasted on 2026-11-01 and opened on 2026-11-15
- **WHEN** the user taps Freeze and picks 2026-12-01
- **THEN** the bag's frozen and thaw dates are both 2026-12-01, its opened date stays 2026-11-15, and a later Thaw is accepted

#### Scenario: Rest age after thawing the frozen portion

- **GIVEN** that bag, its frozen portion thawed on 2026-12-10
- **WHEN** a shot is pulled on 2026-12-12
- **THEN** the shot's rest age is 32 days, counted from the roast to the freeze and from the thaw

### Requirement: Other freezes are written as given

A bag never opened SHALL be frozen with no thaw, a write that names its own thaw date SHALL keep it, and a frozen date written from elsewhere (a Visualizer pull, undoing a review) SHALL be kept as given.

#### Scenario: A Visualizer freeze is kept as given

- **GIVEN** an open bag opened on 2026-11-15
- **WHEN** a Visualizer pull sets its frozen date to 2026-12-01
- **THEN** the bag is frozen on 2026-12-01 with no thaw, and nothing is pushed back changed

#### Scenario: Restock refreezes a thawed finished bag

- **GIVEN** a finished bag that was frozen and then thawed
- **WHEN** the user restocks that roast with Stored frozen on
- **THEN** the bag takes the new frozen date and no thaw date

#### Scenario: An open frozen bag keeps its freezer dates

- **GIVEN** an open bag frozen on 2026-11-15 and last thawed on 2026-11-28
- **WHEN** the user adds that roast again with Stored frozen on
- **THEN** its frozen and thaw dates are unchanged
