# Spec Delta

## MODIFIED Requirements

### Requirement: Android reports USB attach and detach immediately, for every supported device

On Android the app SHALL learn of a supported USB device being attached or detached from a system broadcast rather than a scan tick. This SHALL apply to the DE1, the Bengle and the scale, through one subscription that routes each kind by its vendor and product identifiers, and by its product name where other products share those identifiers.

#### Scenario: Scale attached while the app is running
- **WHEN** a supported USB scale is plugged in
- **THEN** the app observes the attach from the broadcast, without waiting for the next scan tick

#### Scenario: DE1 attached while the app is running
- **WHEN** a supported USB DE1 is plugged in
- **THEN** the app observes the attach from the broadcast and begins connecting to it, without waiting for the next scan tick

#### Scenario: Bengle attached while the app is running
- **WHEN** a Bengle is plugged in
- **THEN** the app observes the attach from the broadcast and begins connecting to its machine port, without waiting for the next scan tick

#### Scenario: Device unplugged while connected
- **WHEN** a connected USB device is unplugged
- **THEN** the app observes the detach from the broadcast and tears that device's connection down, rather than waiting for a scan tick to notice it is gone

#### Scenario: Each device kind is routed to its own handling
- **WHEN** a DE1 and a scale are attached in either order
- **THEN** each is recognized as its own kind and handled by the path for that kind, with no crossover

#### Scenario: An unrelated USB device is ignored
- **WHEN** a USB device that is not a supported scale, DE1 or Bengle is attached
- **THEN** the app takes no action

#### Scenario: Another product with the Bengle's identifiers is ignored
- **WHEN** a hobby board with the same vendor and product identifiers as a Bengle, but another product name, is attached
- **THEN** the app takes no action

#### Scenario: A plugged-in device works with the setting off
- **WHEN** a supported USB device is plugged in while the USB scanning setting is off
- **THEN** the app still detects it from the broadcast and makes it available, because the setting governs scanning rather than USB support

#### Scenario: Detach is observed with the setting off
- **WHEN** a USB device connected via hotplug with the setting off is unplugged
- **THEN** the app observes the detach and reports that device as no longer connected

### Requirement: Hotplug filter uses one identifier set

Hotplug SHALL match only the vendor and product identifiers, and the product names, that the app declares for USB device filtering. Those SHALL have a single definition that the hotplug filter does not restate, and a broadcast for any other device SHALL be ignored.

#### Scenario: Hotplug filter reads the declared identifiers
- **WHEN** the hotplug filter is built
- **THEN** it reads the declared identifiers rather than restating them

## ADDED Requirements

### Requirement: Only the Bengle's machine port is used

A Bengle presents several serial ports on one cable. The system SHALL connect to the port that answers as the machine and SHALL leave the others closed once it is found.

#### Scenario: Bengle on a computer
- **WHEN** a Bengle is plugged into a computer and appears as three serial ports
- **THEN** the system connects through the port that answers as the machine

#### Scenario: Bengle on Android
- **WHEN** a Bengle is plugged into an Android tablet
- **THEN** the system opens the machine's port and not a debug port
