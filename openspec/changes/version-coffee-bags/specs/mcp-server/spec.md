# Spec Delta

## MODIFIED Requirements

### Requirement: shots_update reaches every field the shot pages edit
`shots_update` SHALL accept every shot field the app and web shot pages can set, including a bag pick (`bagId`), the equipment package, and the taste axes. A shot's bean SHALL be set only by `bagId`; a `bagId` of 0 or less SHALL clear it. Free-text bean fields and storage dates SHALL NOT be accepted, and a request naming one SHALL be refused with the field's name and a pointer to `bagId`.

#### Scenario: Correcting a shot's storage dates
- **WHEN** a client needs a shot to show different storage dates
- **THEN** it sends the `bagId` of a bag carrying those dates, and the shot links that bag

#### Scenario: A thaw before the freeze is refused
- **WHEN** a client sends `defrostDate` or any other storage date
- **THEN** the update is refused, names the field, and says to set the bean with `bagId`; nothing is written

#### Scenario: A bag pick refuses fields it would overwrite
- **WHEN** a client sends `bagId` together with `beanBrand` or a storage date
- **THEN** the update is refused and names the clashing fields

#### Scenario: Re-pointing a shot's bean
- **WHEN** a client sends `bagId` for an existing bag
- **THEN** the shot links that bag and shows its bean

#### Scenario: Clearing a shot's bean
- **WHEN** a client sends `bagId` 0
- **THEN** the shot has no bag
