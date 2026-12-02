## MODIFIED Requirements

### Requirement: Restock SHALL create a new bag from an existing one

Restock SHALL be offered on finished bags and on bags in inventory. It SHALL open the new-bag form prefilled from that bag's identity, bean details, dose and yield, with roast date, freezer dates, opened date and notes left blank. Saving SHALL create a new bag, unless a bag of that roast already exists (see "A bag of an existing roast is reused, not duplicated"), and SHALL leave the original bag's state unchanged unless the original is that bag.

#### Scenario: Restock on a bag still in use keeps it in inventory

- **WHEN** the user taps Restock on a bag in inventory and saves a new roast date
- **THEN** a new bag of that coffee SHALL be added and the original SHALL stay in inventory

## ADDED Requirements

### Requirement: A bag of an existing roast is reused, not duplicated

Creating a bag from the Beans window, Restock, the Change Beans dialog (outside a historical shot) or MCP SHALL first look for a bag, in inventory or finished, of the same kind, the same bean (`sameBean`) and the same roast day. When one exists it SHALL be used instead of a new bag and the user SHALL be told. A finished one SHALL return to inventory unless the request asked for a finished bag; a reuse SHALL never finish a bag in inventory.

#### Scenario: Restock with the roast date of a finished bag

- **GIVEN** a finished bag of a coffee roasted on 2026-11-11
- **WHEN** the user restocks that coffee with roast date 2026-11-11
- **THEN** no new bag is created, the finished bag returns to inventory, and the dialog says the existing bag was used

#### Scenario: A different roast date makes a new bag

- **WHEN** the user adds a bag of a coffee they have, with a roast date no bag of it has
- **THEN** a new bag is created

#### Scenario: A finished-bag request leaves an open bag open

- **GIVEN** an open bag of a coffee roasted on 2026-11-11
- **WHEN** an MCP client creates a finished bag of that coffee and roast date
- **THEN** that open bag is returned and stays in inventory

#### Scenario: MCP create reports the reuse

- **WHEN** an MCP client creates a bag whose coffee and roast date match an existing bag
- **THEN** the reply returns that bag with `reused: true`

### Requirement: A reused bag keeps what the form left blank

The fields the form filled SHALL be applied to a reused bag under the bag edit rule; fields left blank SHALL keep the bag's values. A filled frozen date SHALL replace the bag's freezer dates as a pair, so an earlier thaw does not outlive a new freeze.

#### Scenario: Blank form fields keep the bag's values

- **GIVEN** an existing bag with notes and a dose
- **WHEN** the user adds that roast again with the notes blank and a new dose
- **THEN** the bag keeps its notes and takes the new dose

#### Scenario: Restock refreezes a thawed bag

- **GIVEN** a finished bag that was frozen and then thawed
- **WHEN** the user restocks that roast with Stored frozen on
- **THEN** the bag takes the new frozen date and no thaw date

### Requirement: A bag without a roast date is always new

A blank roast date SHALL never match an existing bag, so a bag saved without a roast date is always created.

#### Scenario: No roast date always makes a new bag

- **GIVEN** a bag of a coffee with no roast date
- **WHEN** the user adds that coffee again without a roast date
- **THEN** a new bag is created
