# machine-lighting Specification

## Purpose

Defines how the user chooses the colours of the machine's own lights for when it is awake and asleep, and how a colour is previewed without being saved.

## Requirements

### Requirement: The user chooses four colours

When the connected machine has lights, Settings -> Machine SHALL offer a Lights card with one colour each for the front and rear lights, awake and asleep. The card SHALL group the colours by awake and asleep, name the light each belongs to and say how to change one. It SHALL say that the switch on the front follows the front colour.

#### Scenario: Changing a colour

- **WHEN** the user saves a new front colour for awake
- **THEN** the machine keeps it, and the other three colours are unchanged

#### Scenario: Two devices at once

- **WHEN** a second device saves another light before the machine has confirmed the first
- **THEN** the machine keeps both

#### Scenario: Machine without lights

- **WHEN** a DE1 is connected
- **THEN** the card is not shown

### Requirement: Colours are the machine's own

The system SHALL show the colours read from the machine and SHALL NOT keep its own copy. When a read or save fails, the system SHALL show the colours as unknown and SHALL NOT offer to save until they have been read again.

#### Scenario: Colours changed by another app

- **WHEN** another app changed the colours and the machine reconnects to Decenza
- **THEN** the card shows the new colours

#### Scenario: A read fails

- **WHEN** one of the four colours cannot be read
- **THEN** the card says the colours are unknown and offers to read them again
- **AND** no colour is shown as black in its place

### Requirement: A colour can be previewed

While the user is choosing a colour, the machine's lights SHALL show the choice as soon as the user settles on a point, without saving it. Leaving the picker without saving SHALL restore the saved colours for the machine's current state.

#### Scenario: Previewing the asleep colour

- **WHEN** the machine is awake and the user tries an asleep colour
- **THEN** the lights show that colour while the picker is open

#### Scenario: Cancelling

- **WHEN** the user closes the picker without saving
- **THEN** the lights return to the saved colours

#### Scenario: Dragging across the picker

- **WHEN** the user drags across the colour area
- **THEN** the lights change when the drag ends, not at every point on the way
