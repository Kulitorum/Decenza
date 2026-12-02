# Spec Delta

## Purpose

Lets a user bring their coffee bags over from a Beanconqueror backup in one step, safely and repeatably, without disturbing the bag in use, their recipes or their Visualizer account.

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
The system SHALL show, before writing anything, how many bags would be created, which existing bags would gain values and which records would be skipped, and SHALL list each field it would drop with the reason. Nothing SHALL be written until the user confirms. Cancelling SHALL leave the database unchanged.

#### Scenario: Cancel after preview
- **GIVEN** a preview showing 12 new bags
- **WHEN** the user cancels
- **THEN** no bag SHALL be created or changed

#### Scenario: Confirm writes what the preview showed
- **GIVEN** a preview showing 12 new bags and 2 matched bags
- **WHEN** the user confirms
- **THEN** exactly 12 bags SHALL be created and only the 2 matched bags SHALL change

### Requirement: A stale preview is not committed
At confirmation the system SHALL check that every bag the preview matched is unchanged and that no bag now matches a record the preview would create. If anything differs, nothing SHALL be written and the user SHALL be asked to preview again.

#### Scenario: A matched bag is edited before confirming
- **GIVEN** a preview that fills an empty roast level on a matched bag
- **WHEN** another client sets that bag's roast level before the user confirms
- **THEN** the import SHALL write nothing and ask for a new preview

### Requirement: Each Beanconqueror bean becomes one bag
Each Beanconqueror bean record SHALL become one coffee bag, except where the two merge rules below combine records into one, carrying its roaster, coffee name, roast date, opened, frozen and thawed dates, start weight, notes and origin details. A finished record SHALL become a finished bag. Imported bags SHALL be coffee bags and SHALL NOT be linked to Bean Base.

#### Scenario: Finished bean arrives as a finished bag
- **WHEN** a record with `finished` true is imported
- **THEN** the bag SHALL be out of inventory and listed under "Show finished"

#### Scenario: Origin details are kept
- **WHEN** a record carries country, region, variety and processing
- **THEN** the bag's details SHALL show them as origin, region, variety and process

### Requirement: Frozen portions of one bag import as one bag
All Beanconqueror records sharing a `frozenGroupId` SHALL import as one frozen bag, including records with no frozen date (the part of the bag left unfrozen). Its start weight SHALL be the sum of all the group's records, its frozen date the earliest one present, and its thawed date the latest among unfinished records (unset when all of those are still frozen). It SHALL be finished only when every record in the group is finished.

#### Scenario: Three frozen portions
- **GIVEN** three records of 250 g sharing one `frozenGroupId`, one of them thawed
- **WHEN** they are imported
- **THEN** one frozen bag of 750 g SHALL be created, with the thawed portion's date as its thawed date

#### Scenario: Thawed portion already used up
- **GIVEN** a group whose thawed portion is finished and whose other portions are unfinished and still frozen
- **WHEN** the group is imported
- **THEN** the bag SHALL be frozen with no thawed date

#### Scenario: Part of the bag kept unfrozen
- **GIVEN** a 1 kg bag frozen in two 250 g portions, leaving a 500 g record with the same `frozenGroupId` and no frozen date
- **WHEN** the group is imported
- **THEN** one frozen bag of 1000 g SHALL be created, with the portions' frozen date
- **AND** the bag SHALL be in inventory while any of the three records is not finished

#### Scenario: Whole bag frozen, original archived
- **GIVEN** a group whose unfrozen record is finished at 0 g and whose two frozen portions are not finished
- **WHEN** the group is imported
- **THEN** the bag SHALL be in inventory

### Requirement: Records of one roast import as one bag
Records that hold the same bean and the same non-blank roast day SHALL import as one bag, as Decenza keeps one bag per roast, whether or not some of them are in a frozen group. Records joined by either rule, a shared `frozenGroupId` or the same bean and roast day, SHALL form one bag and combine as a frozen group does: start weights summed, every record's notes kept, finished only when every record is.

#### Scenario: Two purchases of one roast
- **GIVEN** two records of 250 g of the same coffee and roaster with the same roast date, one finished
- **WHEN** they are imported
- **THEN** one bag of 500 g SHALL be created, in inventory, holding both records' notes

#### Scenario: A frozen group and a separate purchase of one roast
- **GIVEN** a frozen group of 500 g and a separate unfrozen 250 g record of the same coffee, roaster and roast date
- **WHEN** they are imported
- **THEN** one frozen bag of 750 g SHALL be created, holding every record's notes

### Requirement: Dates import as the user's local calendar day
Beanconqueror timestamps SHALL be converted to the calendar date in the time zone of the device the user imports from, not read from the UTC date, including when a web client imports through a host in another zone.

#### Scenario: Evening entry east of UTC
- **GIVEN** a device in UTC+10 and a roast date stored as `2026-06-12T15:00:00.000Z`
- **WHEN** the record is imported
- **THEN** the bag's roast date SHALL be 2026-06-13

#### Scenario: Web client in another zone than its host
- **GIVEN** a web client in UTC+10 paired with a host in UTC
- **WHEN** the same record is imported from the web client
- **THEN** the bag's roast date SHALL be 2026-06-13

### Requirement: Roast degrees map onto Decenza's roast levels
A named Beanconqueror roast degree SHALL map to one of Decenza's roast levels through a fixed table, and the original degree name SHALL be kept in the bag's details. An unknown or empty degree SHALL leave the roast level unset.

#### Scenario: Named degree
- **WHEN** a record with roast "Full City Roast" is imported
- **THEN** the bag's roast level SHALL be Medium and its stated degree "Full City Roast"

#### Scenario: Degree at the edge of a group
- **WHEN** records with roast "Moderate-Light Roast" and "Full City + Roast" are imported
- **THEN** their roast levels SHALL be Medium-Light and Medium-Dark

#### Scenario: Custom degree
- **WHEN** a record with roast "Custom" and roast_custom "Nordic light" is imported
- **THEN** the roast level SHALL be unset and the stated degree "Nordic light"

### Requirement: A value the bag model refuses is dropped, not fatal
A field that the bag model would refuse, such as a future date or a thaw before the freeze, SHALL be left out of that bag and listed in the preview with the reason. The rest of the bag SHALL still import.

#### Scenario: Future roast date
- **WHEN** a record's roast date is after today
- **THEN** the bag SHALL import with no roast date
- **AND** the preview SHALL name the bag and say its roast date was in the future

### Requirement: Re-running the import does not duplicate or overwrite
A bag SHALL remember every Beanconqueror record and group id it holds. A combined bag of records matches a bag sharing any of those ids, else, with a roast date, the bag "Finding a bag for a bean" picks. Held records fill only empty fields. On a bag holding records, a new record adds its weight and notes. Inventory state SHALL NOT change.

#### Scenario: Same file imported twice
- **WHEN** the user imports the same backup a second time
- **THEN** no bag SHALL be created
- **AND** no bag field the first import or the user set SHALL change

#### Scenario: Bag already typed in by hand
- **GIVEN** a hand-made bag of the same coffee and roaster with the same roast day
- **WHEN** the backup is imported
- **THEN** that bag SHALL be matched, gain only empty fields and the records' Beanconqueror ids, and no second bag SHALL be created
- **AND** its start weight SHALL NOT change if already set

#### Scenario: Two records of one roast in one backup
- **GIVEN** two records, not in a frozen group, of the same coffee and roaster with the same roast date
- **WHEN** they are imported into an inventory with no such bag
- **THEN** one bag SHALL be created, holding both records' summed weight and both records' notes

#### Scenario: Bag frozen in Beanconqueror after it was imported
- **GIVEN** a bag imported from a single record, which has since been frozen in Beanconqueror into a group containing that record
- **WHEN** a newer backup is imported
- **THEN** the group SHALL match that bag through the original record's id, and no second bag SHALL be created
- **AND** the bag SHALL also hold the group id and the new portions' ids

#### Scenario: No roast date never matches
- **GIVEN** a stored bag of a coffee with no roast date
- **WHEN** a record of that coffee with no roast date is imported
- **THEN** a new bag SHALL be created

#### Scenario: A later backup adds a purchase of the same roast
- **GIVEN** a bag imported from one 250 g record
- **WHEN** a later backup adds a second 250 g record of the same coffee and roast date, with its own note
- **THEN** the bag's start weight SHALL become 500 g and its notes SHALL gain the new note
- **AND** importing that backup again SHALL change nothing

#### Scenario: User finished a bag Beanconqueror still has open
- **GIVEN** a previously imported bag the user has since marked finished
- **WHEN** a newer backup lists it as not finished
- **THEN** the bag SHALL stay finished

### Requirement: The import does not act as adding a bag
An import SHALL NOT change the active bag, SHALL NOT move any recipe onto an imported bag, and SHALL NOT create anything on Visualizer. A value filled in on a matched bag already linked to Visualizer SHALL sync as any edit of that bag does; stamping Beanconqueror ids alone SHALL send nothing.

#### Scenario: Importing beside an active bag and recipe
- **GIVEN** an active bag and an active recipe
- **WHEN** an import creates 40 bags, some of the same coffee as a finished bag a recipe sits on
- **THEN** the active bag, the active recipe and every recipe's bag SHALL be unchanged

#### Scenario: Matching a bag linked to Visualizer
- **GIVEN** a hand-made bag linked to a Visualizer bag, with every field the import carries already set
- **WHEN** an import matches it
- **THEN** the bag SHALL gain only Beanconqueror ids
- **AND** nothing SHALL be sent to Visualizer

### Requirement: The import lands whole or not at all
The confirmed import SHALL be written as one unit. If any write fails, no bag SHALL be created or changed, and the user SHALL be told the import failed.

#### Scenario: Write fails part way
- **WHEN** a database write fails during the commit
- **THEN** the inventory SHALL be as it was before the import
- **AND** the user SHALL see that the import failed

### Requirement: The import is available in the app and the web client
The import SHALL be reachable from the Beans window on every platform and in the web client, with the file chosen on the device the user is using.

#### Scenario: Import from the web client
- **WHEN** the user picks a backup in the web client
- **THEN** the preview and the import SHALL behave as in the app
