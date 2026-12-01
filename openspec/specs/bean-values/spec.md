# bean-values Specification

## Purpose

Keeps what each shot was pulled with exactly as it was while a coffee bag stays one stable thing that recipes, the active selection and history point at: a bag's shot-visible values live in their own rows, and a row a shot uses is never edited again.

## Requirements

### Requirement: Shot-visible values are defined once
A bag's shot-visible values SHALL be its roaster, coffee, roast date, roast level, Bean Base link and descriptive details, product link, and its freeze, defrost, opened and storage values. A bag's photo, link-check and AI-search markers, notes, dose, yield, remaining weight, inventory state, kind and sync state SHALL NOT be shot-visible. Every rule that compares or stores "shot-visible values" SHALL use this one definition.

#### Scenario: Notes are not shot-visible
- **WHEN** two bags differ only in their notes
- **THEN** they hold the same shot-visible values

### Requirement: Bag markers are not part of the bean values
Markers that record work done on a bag (link-check verdicts, AI page-search marks) SHALL be stored on the bag, not in its bean values, and SHALL never create a bean values row or affect a values comparison. A link check that changes the product link itself (recovering or archiving a dead link) is a bag edit under the edit rule.

#### Scenario: A link check on a bag with shots
- **WHEN** the link checker marks a bag's product link dead
- **THEN** no bean values row is created and the bag's shots are unchanged

### Requirement: Finding a bag for a bean
Where a bean must be placed in a bag (a typed bean on save, an import, an AI correction, a Bean Base re-link on a past shot, the upgrade), the system SHALL use the shot's own bag when it holds the same bean and roast date, else a bag of the same kind holding the same bean (`sameBean`, ordered as #2283 defines) and the same roast date, creating a finished bag when none exists, and within it the row holding exactly those values and bean notes, creating a row when none does.

#### Scenario: Correcting a roast level
- **WHEN** an AI correction says a shot from a bag was a dark roast, and the bag's current values say medium
- **THEN** the shot links a row of that same bag holding the dark roast, which need not be the bag's current row, and no new bag is created

### Requirement: Imported bean notes are kept with the shot's values
A bean values row SHALL also carry the bean notes an imported shot recorded; no bag edit sets them.

#### Scenario: A shot file with bean notes
- **WHEN** a `.shot` file whose bean has a description is imported
- **THEN** the shot's bean values row holds that description

### Requirement: Shot-visible values live in a bean values row
A bag's shot-visible values SHALL be stored in a bean values row that belongs to that bag, and the bag SHALL name its current row. A bean values row SHALL belong to exactly one bag.

#### Scenario: Reading a bag
- **WHEN** a bag is read for any surface
- **THEN** its roaster, coffee and other shot-visible values come from its current bean values row

### Requirement: A shot records the bean values it was pulled with
A shot SHALL record its bean only as a link to a bean values row; its bag is the bag that row belongs to. A shot with no bean has no row and no bag.

#### Scenario: Shot detail after a bag rename
- **WHEN** a shot was pulled from a bag that has since been renamed
- **THEN** the shot shows the name the bag had when the shot was pulled, and it still belongs to that bag

### Requirement: Editing a bag never changes a saved shot
Changing a bag's shot-visible values SHALL edit its current bean values row in place when no shot links that row, and otherwise SHALL create a new row for the bag holding the edited values and make it current. A row a shot links SHALL never change.

#### Scenario: Renaming a bag with shots
- **WHEN** the user renames a bag that has shots from "Peru Honey" to "Peru Honey V2"
- **THEN** past shots still show "Peru Honey", and the bag card, recipes and later shots show "Peru Honey V2", all as the same bag

#### Scenario: Thawing a portion
- **WHEN** the user thaws a portion of a frozen bag that has shots
- **THEN** later shots show the defrost date and earlier shots show none

#### Scenario: Several edits before the next shot
- **WHEN** the user changes a bag's roaster and then its roast date with no shot in between
- **THEN** one new row holds both changes

#### Scenario: Values no shot shows
- **WHEN** the user changes a bag's dose, notes, photo or remaining weight, or marks it finished
- **THEN** no bean values row is created

### Requirement: One action's bean edits land together
Bean field writes made by one action (an editor save, an MCP call, a write-through of several fields) SHALL reach the bag as one edit, so no shot records a row holding only part of the action.

#### Scenario: A shot saved during a bean edit
- **WHEN** an MCP call sets a bag's roaster and coffee while a shot is being saved
- **THEN** the shot records either both old values or both new ones

### Requirement: The next shot's bean is the active bag's
While a bag is active, the bean shown for the next shot SHALL be the bag's current values, and every change to it SHALL be an edit of that bag or a switch of bag. An edit the bag refuses, or stores differently, SHALL leave the bean showing what the bag holds.

#### Scenario: A refused bean edit
- **WHEN** the user sets the active bag's roast date to a day after its opened date
- **THEN** the edit is refused and the next shot's roast date shows the bag's own

### Requirement: Loading a shot's settings writes no bean value
Loading a saved shot's settings SHALL make the shot's bag the active bag, whose current values become the next shot's bean, and SHALL write no bean value to it; loading a shot with no bean SHALL clear the active bag and the bean.

#### Scenario: Loading an old shot's settings after a rename
- **WHEN** the user loads a shot's settings whose bag has since been renamed
- **THEN** that bag becomes active and keeps its new name

### Requirement: A shot saved with a typed bean gets a bag
Saving a shot while a bean is set but no bag is active SHALL place the bean by "Finding a bag for a bean", with the kind taken from the shot's profile.

#### Scenario: Typed bean
- **WHEN** the user types a bean with no bag selected and pulls a shot
- **THEN** the shot belongs to a bag with that bean

### Requirement: Imported shots get a bag
Importing a shot that names a bean (shot file, de1app history, Visualizer download) SHALL place them by "Finding a bag for a bean", the kind taken from the shot's profile. A bag SHALL keep one row per distinct set of values its shots recorded.

#### Scenario: Two shots of one coffee
- **WHEN** two imported shot files record the same bean values and no such bag exists
- **THEN** one finished bag is created and both shots link one row of it

#### Scenario: Two roast levels of one coffee
- **WHEN** two imported shot files name the same roaster, coffee and roast date but different roast levels
- **THEN** both belong to one bag and each links its own row

### Requirement: Correcting one shot's bean re-points it
Picking a bag for a single saved shot SHALL link the shot to that bag's current bean values row; a correction that names values instead (an AI correction, a Bean Base re-link) SHALL link the row "Finding a bag for a bean" returns. It SHALL NOT edit any bean values row or change any other shot.

#### Scenario: Wrong bag on one shot
- **WHEN** the user changes one past shot's bean to another bag
- **THEN** only that shot now belongs to the other bag

### Requirement: Existing shots keep the bean they recorded
On upgrade, every bag SHALL get a current bean values row from its own values, and every shot that recorded a bean SHALL link a row holding exactly what it recorded: its bag's row when they match, else another row of its bag, else a row placed by "Finding a bag for a bean", keeping any bean notes it recorded. Shots of one bag that recorded identical values and bean notes SHALL share a row. A shot whose bag no longer exists SHALL be treated as having no bag.

#### Scenario: Shots from before bags existed
- **WHEN** the database migrates with shots that recorded a bean but no bag
- **THEN** they are placed in finished bags, which are listed with the other finished bags

#### Scenario: Shot recorded before a rename
- **WHEN** the database migrates with a shot recording "Peru Honey" whose bag is now named "Peru Honey V2"
- **THEN** the shot links a row of that bag holding "Peru Honey", and the bag's current row holds "Peru Honey V2"

#### Scenario: Roast date written in another format
- **WHEN** a shot recorded its bag's roast date in a legacy format that names the same day, and its other values equal the bag's
- **THEN** the values are equal after normalising the roast date, and the shot links its bag's current row

### Requirement: Device transfer keeps each shot's values
Device transfer SHALL import bean values rows with their bag and shot links remapped; a source from before bean values rows SHALL have its rows built from its legacy bean columns by the upgrade's rule. It SHALL merge a source bag into a destination bag of the same kind holding the same bean (`sameBean`) and roast date, importing the source's differing values as rows of the merged bag.

#### Scenario: Transfer from a device on an older version
- **WHEN** a database from before bean values rows, whose shots still hold their own bean columns, is transferred in
- **THEN** each imported shot gets a bean values row holding what it recorded, by the same rule as the upgrade, and no bean history is lost

#### Scenario: Same coffee, different roast level on each device
- **WHEN** both devices have a bag with the same roaster, coffee and roast date but different roast levels, and one is transferred to the other
- **THEN** the transferred shots still show their own roast level, as rows of the matching bag

### Requirement: Deleting a bag deletes its bean values
Deleting a bag, which is allowed only while no shot links any of its rows, SHALL delete its bean values rows in the same write.

#### Scenario: Deleting an unused bag
- **WHEN** the user deletes a bag none of whose rows a shot links
- **THEN** the bag and all its bean values rows are gone
