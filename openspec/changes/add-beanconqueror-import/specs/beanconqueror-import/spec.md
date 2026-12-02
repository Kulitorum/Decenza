# Spec Delta

## Purpose

Lets a user bring their coffee bags over from a Beanconqueror backup in one step. The import only adds coffees Decenza doesn't have, and never changes a bag, the bag in use, a recipe or anything on Visualizer.

## ADDED Requirements

### Requirement: The import reads a Beanconqueror backup
The system SHALL accept a Beanconqueror backup ZIP or a `Beanconqueror.json` file. From a ZIP it SHALL read `Beanconqueror.json` together with any split `Beanconqueror_<Kind>_<N>.json` files, combining their records in numeric order. A file with no `BEANS` array SHALL be refused with a message saying it is not a Beanconqueror backup.

#### Scenario: Backup ZIP with split bean files
- **GIVEN** a backup ZIP holding `Beanconqueror.json` and `Beanconqueror_Beans_0.json`
- **WHEN** the user picks the ZIP
- **THEN** the preview SHALL include the bean records from both files

#### Scenario: Not a Beanconqueror file
- **WHEN** the user picks a JSON file with no `BEANS` array
- **THEN** the import SHALL stop with a message that the file is not a Beanconqueror backup
- **AND** nothing SHALL be written

### Requirement: The import previews before it writes
The system SHALL show, before writing anything, the bags it would add and the coffees it would skip as already in Decenza, and SHALL list each field it would drop with the reason. Nothing SHALL be written until the user confirms. Cancelling SHALL leave the database unchanged.

#### Scenario: Cancel after preview
- **GIVEN** a preview showing 12 bags to add
- **WHEN** the user cancels
- **THEN** no bag SHALL be created

### Requirement: The import only creates bags
The import SHALL create new bags and SHALL NOT change any bag that already exists. A coffee SHALL be skipped as already in Decenza when a bag carries one of its Beanconqueror record or group ids, or when a bag of the same coffee and roaster has the same non-blank roast day.

#### Scenario: Same file imported twice
- **WHEN** the user imports the same backup a second time
- **THEN** no bag SHALL be created or changed, and the preview SHALL list every coffee as already in Decenza

#### Scenario: Coffee already typed in by hand
- **GIVEN** a hand-made bag of the same coffee and roaster with the same roast day
- **WHEN** the backup is imported
- **THEN** that coffee SHALL be skipped and the hand-made bag left exactly as it was

#### Scenario: A later backup with new coffees
- **GIVEN** a backup imported earlier
- **WHEN** a later backup with two more coffees is imported
- **THEN** only those two bags SHALL be created

#### Scenario: No roast date never counts as already in Decenza by roast
- **GIVEN** a bag of a coffee with no roast date, not imported from Beanconqueror
- **WHEN** a record of that coffee with no roast date is imported
- **THEN** a new bag SHALL be created

#### Scenario: A bag appears between preview and confirm
- **GIVEN** a preview listing a coffee to add
- **WHEN** another client adds a bag of that coffee and roast day before the user confirms
- **THEN** that coffee SHALL be skipped, and the result SHALL say so

### Requirement: Each Beanconqueror bean becomes one bag
Each Beanconqueror bean record SHALL become one coffee bag, except where the two combining rules below join records into one, carrying its roaster, coffee name, roast date, opened, frozen and thawed dates, start weight, notes and origin details. A finished record SHALL become a finished bag. Imported bags SHALL be coffee bags and SHALL NOT be linked to Bean Base.

#### Scenario: Finished bean arrives as a finished bag
- **WHEN** a record with `finished` true is imported
- **THEN** the bag SHALL be out of inventory and listed under "Show finished"

#### Scenario: Origin details are kept
- **WHEN** a record carries country, region, variety and processing
- **THEN** the bag's details SHALL show them as origin, region, variety and process

### Requirement: Frozen portions of one bag import as one bag
All Beanconqueror records sharing a `frozenGroupId` SHALL import as one frozen bag, including records with no frozen date (the part of the bag left unfrozen). Its start weight SHALL be the sum of the group's records, its frozen date the earliest one present, and its thawed date the latest among unfinished records (unset when all of those are still frozen). It SHALL be finished only when every record is.

#### Scenario: Three frozen portions
- **GIVEN** three records of 250 g sharing one `frozenGroupId`, one of them thawed
- **WHEN** they are imported
- **THEN** one frozen bag of 750 g SHALL be created, with the thawed portion's date as its thawed date

#### Scenario: Part of the bag kept unfrozen
- **GIVEN** a 1 kg bag frozen in two 250 g portions, leaving a 500 g record with the same `frozenGroupId` and no frozen date
- **WHEN** the group is imported
- **THEN** one frozen bag of 1000 g SHALL be created, with the portions' frozen date
- **AND** the bag SHALL be in inventory while any of the three records is not finished

#### Scenario: Thawed portion already used up
- **GIVEN** a group whose thawed portion is finished and whose other portions are unfinished and still frozen
- **WHEN** the group is imported
- **THEN** the bag SHALL be frozen with no thawed date

### Requirement: Records of one roast import as one bag
Records holding the same coffee and roaster and the same non-blank roast day SHALL import as one bag, as Decenza keeps one bag per roast, whether or not some are in a frozen group. Records joined by either rule SHALL combine as a frozen group does: start weights summed, every record's notes kept, the earliest opened date, finished only when every record is.

#### Scenario: Two purchases of one roast
- **GIVEN** two records of 250 g of the same coffee and roaster with the same roast date, one finished
- **WHEN** they are imported
- **THEN** one bag of 500 g SHALL be created, in inventory, holding both records' notes

### Requirement: Dates import as the user's local calendar day
Beanconqueror timestamps SHALL be converted to the calendar date in the time zone of the device the user imports from, not read from the UTC date, including when a web client imports through a host in another zone.

#### Scenario: Evening entry east of UTC
- **GIVEN** a device in UTC+10 and a roast date stored as `2026-06-12T15:00:00.000Z`
- **WHEN** the record is imported
- **THEN** the bag's roast date SHALL be 2026-06-13

### Requirement: Roast degrees map onto Decenza's roast levels
A named Beanconqueror roast degree SHALL map to one of Decenza's roast levels through a fixed table, and the original degree name SHALL be kept in the bag's details. An unknown or empty degree SHALL leave the roast level unset.

#### Scenario: Named degree
- **WHEN** a record with roast "Full City Roast" is imported
- **THEN** the bag's roast level SHALL be Medium and its stated degree "Full City Roast"

#### Scenario: Custom degree
- **WHEN** a record with roast "Custom" and roast_custom "Nordic light" is imported
- **THEN** the roast level SHALL be unset and the stated degree "Nordic light"

### Requirement: A value the bag model refuses is dropped, not fatal
A field that the bag model would refuse, such as a future date or a thaw before the freeze, SHALL be left out of that bag and listed in the preview with the reason. The rest of the bag SHALL still import.

#### Scenario: Future roast date
- **WHEN** a record's roast date is after today
- **THEN** the bag SHALL import with no roast date
- **AND** the preview SHALL name the bag and say its roast date was in the future

### Requirement: The import does not act as adding a bag
An import SHALL NOT change the active bag, SHALL NOT move any recipe onto an imported bag, and SHALL NOT send anything to Visualizer.

#### Scenario: Importing beside an active bag and recipe
- **GIVEN** an active bag and an active recipe
- **WHEN** an import creates 40 bags, some of the same coffee as a finished bag a recipe sits on
- **THEN** the active bag, the active recipe and every recipe's bag SHALL be unchanged

### Requirement: The import lands whole or not at all
The confirmed import SHALL be written as one unit. If any write fails, no bag SHALL be created, and the user SHALL be told the import failed.

#### Scenario: Write fails part way
- **WHEN** a database write fails during the commit
- **THEN** the inventory SHALL be as it was before the import
- **AND** the user SHALL see that the import failed

### Requirement: The import is available in the app and the web client
The import SHALL be reachable from the Beans window on every platform and in the web client, with the file chosen on the device the user is using.

#### Scenario: Import from the web client
- **WHEN** the user picks a backup in the web client
- **THEN** the preview and the import SHALL behave as in the app
