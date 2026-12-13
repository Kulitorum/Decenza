# Spec Delta

## MODIFIED Requirements

### Requirement: Shot edits made on Visualizer are pulled into Decenza

While Visualizer is connected and automatic update is on, the application SHALL
periodically list the shots changed on visualizer.coffee since the last complete
pass and read each one linked to a local shot. For each pulled field whose
remote value differs from the local value, the local value SHALL be replaced,
unless that field was edited locally and not yet sent. A missing or null remote
value SHALL NOT clear a local value.

#### Scenario: Journal edit comes back
- **GIVEN** a shot uploaded from Decenza
- **WHEN** the user changes its grind setting and rating in Visualizer's Journal and the next pass runs
- **THEN** the local shot carries the new grind setting and rating

#### Scenario: An unsent local edit wins
- **GIVEN** the user changed a shot's rating in Decenza with automatic update off
- **WHEN** a pass reads a different rating for that shot from Visualizer
- **THEN** the local rating is kept, and other fields that differ are taken from Visualizer

#### Scenario: Absence is not a clear
- **WHEN** a pulled shot has no barista or CVA scores on Visualizer
- **THEN** the local barista and taste are unchanged

#### Scenario: Bean fields rewritten by Visualizer
- **GIVEN** a shot whose Coffee Management bag assignment is unchanged and whose roast date Visualizer stores in the user's display format
- **WHEN** a pass reads the shot
- **THEN** the local bean brand, type, roast date and roast level are unchanged

#### Scenario: Pass fails part-way
- **WHEN** a pass stops on an offline network or a refused request
- **THEN** the cursor is not advanced and the next pass reads the same shots again, writing nothing already applied

#### Scenario: One shot will not read
- **WHEN** one changed shot's read fails with a response specific to that shot
- **THEN** the pass skips it, logs it, and reads the rest

### Requirement: Bean fields and grinder identity are not pulled from shots

The application SHALL ignore derived shot fields (brand, type, roast date, roast level), canonical bean links and grinder identity as sources of identity. It SHALL resolve a changed coffee bag assignment separately using the bag record.

#### Scenario: Bean link and grinder identity are not pulled
- **WHEN** only the shot's displayed bean details, canonical link or grinder identity differ
- **THEN** the recorded beans and equipment stay unchanged

## ADDED Requirements

### Requirement: Explicit Visualizer bag assignments reach linked shots

With automatic update enabled, scheduled and on-demand reads SHALL follow a valid new coffee_bag_id for an eligible shot on the connected Coffee Management account. The application SHALL use the exact bag ID and its bean values, preserve other shots and the next brew, and send no update in response. A pending local bean or link correction SHALL take precedence. Missing, null, malformed or ambiguous references SHALL leave the assignment intact.

#### Scenario: Journal moves one of two shots
- **GIVEN** two shots recorded with bag A
- **WHEN** Visualizer assigns the first to a known bag B
- **THEN** the first shows B and the second retains its original values from A

#### Scenario: Multiple shots use a previously unknown bag
- **WHEN** several linked shots refer to the same unseen bag and the account returns its details
- **THEN** one local bag serves all those shots and appears in Beans or Show finished according to archive state
- **AND** repeated reads create no duplicate and leave the active brew unchanged

#### Scenario: Local correction during lookup
- **WHEN** the user corrects beans before the remote lookup commits
- **THEN** the local correction survives and independent remote edits such as rating still apply

#### Scenario: Lookup fails
- **WHEN** a transient failure prevents reading the assigned bag
- **THEN** the previous beans remain intact and the assignment is retried without requiring another Journal edit

### Requirement: Personal bags and coffee names synchronize
With automatic update enabled and Coffee Management available, the application SHALL discover active personal bags by remote ID, even without local shots. A nonempty coffee name changed remotely SHALL follow the same seen-value conflict rules as other bag fields. Changing the name on an existing bag SHALL preserve recorded shot snapshots and recipe names.

#### Scenario: Active bag without shots
- **WHEN** a new active bag on Visualizer appears in successive inventory passes
- **THEN** it appears once in Beans without selecting it or changing a recipe

#### Scenario: Remote rename
- **WHEN** a linked bag is renamed remotely and the name is unchanged locally since last sync
- **THEN** the current bag takes the new name while a previous shot keeps its original name

### Requirement: Identity diagnostics stay bounded
Diagnostic output for assignment changes and conflicts SHALL identify the records involved without logging payloads or adding a line for every sync change.

#### Scenario: Bulk reassignment
- **WHEN** a pass moves many linked shots
- **THEN** the new diagnostics are bounded per pass and an unchanged pass adds no identity diagnostics
