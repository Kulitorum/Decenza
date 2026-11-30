# Spec Delta

## Purpose

Keeps a coffee bag's history true for the shots pulled from it while letting recipes and the active selection follow the bag as the user edits it, the same way equipment packages are versioned.

## ADDED Requirements

### Requirement: Editing a bag with no shots changes it in place
An edit to a bag that no shot links SHALL update that bag row, whatever fields change.

#### Scenario: Renaming an unused bag
- **WHEN** the user renames a bag that has no shots
- **THEN** the same bag row holds the new name and no version is created

### Requirement: Editing a bag never changes a saved shot
On a bag with shots, any change to a value a shot shows (roaster, coffee, roast date, roast level, Bean Base link and descriptive details, freeze, defrost, opened or storage), filling in a blank included, SHALL create a new bag with the edited values and retire the old one as superseded by it. The old bag's shots SHALL keep linking the old bag, so a saved shot changes only when that shot is edited.

#### Scenario: Renaming a bag with shots
- **WHEN** the user renames a bag that has shots from "Peru Honey" to "Peru Honey V2"
- **THEN** past shots still show "Peru Honey", and the bag card, recipes and later shots show "Peru Honey V2"

#### Scenario: Thawing a portion of a bag with shots
- **WHEN** the user thaws a portion of a frozen bag that has shots
- **THEN** a new version carries the defrost date and the earlier shots show no defrost date

#### Scenario: Adding a roast date later
- **WHEN** the user adds a roast date to a bag with shots that had none
- **THEN** a new version carries the roast date, and the earlier shots still show none

#### Scenario: AI fills tasting notes on a bag with shots
- **WHEN** an AI fill adds tasting notes to a bag that has shots
- **THEN** a new version carries them, and the earlier shots are unchanged

#### Scenario: Non-identity edits never version
- **WHEN** the user changes a bag's dose, yield, notes, remaining weight, or marks it finished or back in stock
- **THEN** the bag is updated in place

### Requirement: A bag photo is not versioned
A bag's photo SHALL NOT create a version: it is a best-effort cache keyed by the coffee, so every version of a bag, and every shot, shows the current photo.

#### Scenario: Photo replaced on a bag with shots
- **WHEN** a bag with shots gets a new photo
- **THEN** no version is created and its shots show the new photo

### Requirement: A version continues the bag
A new version SHALL take the old bag's inventory state, and SHALL NOT take its Visualizer link. In the same write, every recipe linked to the old bag SHALL move to the new one, and the new one SHALL become the active bag if the old one was. Creating a version SHALL NOT count as adding or restocking a bag.

#### Scenario: Active bag follows a rename
- **WHEN** the active bag has shots and is renamed
- **THEN** the new version is the active bag and the next shot links it

#### Scenario: Editing a finished bag
- **WHEN** the user renames a finished bag that has shots
- **THEN** the new version is finished too, and no stale recipe is woken by it

### Requirement: Two bags of one bean stay two bags
An edit SHALL NOT merge a bag into another bag that has the same roaster, coffee, roast date, roast level or Bean Base link.

#### Scenario: Filling in a roast level that matches another bag
- **WHEN** two open bags of the same coffee differ only in roast level, and the user fills in the blank one to match
- **THEN** both bags remain, each with its own recipes and shots

### Requirement: An edit addressed to a retired version applies to the current one
An edit naming a retired version (an open editor, a delayed write-through, an MCP or web client holding an old id) SHALL apply to the newest version of that bag. A Visualizer pull is the exception: it applies to the exact version linked to the edited Visualizer bag (`visualizer-edit-pull`). Several field writes from one action SHALL be applied as one edit, so one action creates at most one version.

#### Scenario: Loading an old shot's bean onto a renamed bag
- **WHEN** the user loads a shot's settings whose bag has since been renamed
- **THEN** the shot's bag becomes active with the values the shot shows, creating at most one version

### Requirement: Retired versions are history, not inventory
A superseded bag SHALL NOT appear in the bag inventory, the finished-bags list, bag pickers, the idle bean widget, or as a target of successor or restock relinking. Shot pages SHALL show a shot's own version.

#### Scenario: Versions do not clutter the finished list
- **WHEN** a bag has been renamed twice and the user opens the finished-bags list
- **THEN** neither retired version is listed

### Requirement: A bag in a version chain is deleted only with its chain
A bag that a retired version is superseded by SHALL NOT be deleted on its own; the user SHALL mark it finished instead.

#### Scenario: Deleting a fresh version
- **WHEN** the user tries to delete a bag that was created by renaming a bag with shots and has no shots of its own
- **THEN** deletion is refused and Bag finished is offered

### Requirement: A shot's bean is its bag
A shot SHALL record its bean only as a link to a bag. The shot record read by the shot pages, history search and filters, MCP shot tools, export, and the Visualizer and Decent uploads SHALL take the shot's bean from that bag. A shot with no bag has no bean.

#### Scenario: Shot detail after a bag rename
- **WHEN** a shot was pulled from a bag that has since been renamed
- **THEN** the shot shows the name the bag had when the shot was pulled

### Requirement: A shot saved with a typed bean gets a bag
Saving a shot while a bean is set but no bag is active SHALL link a bag whose every shot-visible value equals the set bean, creating a finished bag when none exists.

#### Scenario: Shot after loading a bagless shot's bean
- **WHEN** the user loads the settings of a shot whose bean matches no bag and pulls a shot
- **THEN** the new shot links a bag with that bean

### Requirement: Imported shots link a bag
Importing a shot that names a bean (shot file, de1app history, Visualizer download, device transfer) SHALL link a bag whose every shot-visible value equals what the shot recorded, creating a finished bag when none exists. Device transfer SHALL import retired versions as their own rows with their supersession preserved, and SHALL merge a current source bag into a destination bag only when every value a shot shows matches; otherwise it imports as its own row.

#### Scenario: Importing two shots of one coffee
- **WHEN** two imported shot files record the same bean values and no such bag exists
- **THEN** one finished bag is created and both shots link it

#### Scenario: Importing two roast levels of one coffee
- **WHEN** two imported shot files name the same roaster, coffee and roast date but different roast levels
- **THEN** each links a bag with its own roast level

#### Scenario: Same coffee, different roast level on each device
- **WHEN** both devices have a bag with the same roaster, coffee and roast date but different roast levels, and one is transferred to the other
- **THEN** the transferred shots link a bag with their own roast level

#### Scenario: Transfer keeps a renamed bag's history
- **WHEN** a database with a renamed bag and shots from before and after the rename is transferred to another device
- **THEN** on the destination, the earlier shots show the old name and the later shots the new one

### Requirement: Correcting one shot's bean re-points it
Changing the bean of a single saved shot SHALL link the shot to a chosen bag, existing or newly created. It SHALL NOT edit bean text on the shot or change any other shot.

#### Scenario: Wrong bag on one shot
- **WHEN** the user changes one past shot's bean to another bag
- **THEN** only that shot links the other bag

### Requirement: Existing shots keep the bean they recorded
On upgrade, every shot that recorded a bean SHALL link a bag showing what it recorded: its own bag when they match, else a retired version of its own bag holding the recorded values, else a found or created finished bag. Shots of the same bag that recorded identical values SHALL share one version; shots of different bags SHALL never share one.

#### Scenario: Shot recorded before a rename
- **WHEN** the database migrates with a shot recording "Peru Honey" whose bag is now named "Peru Honey V2"
- **THEN** the shot links a retired version named "Peru Honey", superseded by the current bag

#### Scenario: Shot with no bag
- **WHEN** the database migrates with a shot recording a bean but no bag
- **THEN** the shot links a finished bag with that bean

#### Scenario: Roast date written in another format
- **WHEN** a shot recorded its bag's roast date in a legacy format that names the same day
- **THEN** the shot links its own bag, not a new version
