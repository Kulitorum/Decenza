# refractometer-difluid-rs Specification

## Purpose

Governs how Decenza discovers, talks to, and reads measurements from a DiFluid RS Extract (DFT-RS01) refractometer over its encrypted BLE protocol, so an RS produces the same `tdsChanged`/`temperature` readings as the R1 and R2 without any DiFluid account, server call, or device binding.

## Requirements

### Requirement: A DiFluid RS is recognised and driven as a refractometer

The system SHALL treat a BLE device whose advertised name begins with `DiFluid RS` as a DiFluid RS refractometer: it SHALL be routed to the refractometer discovery and connection path (alongside the R1 and R2) and SHALL NOT be offered or connected as a scale.

#### Scenario: RS is discovered as a refractometer
- **WHEN** a BLE scan encounters a device advertising a name beginning with `DiFluid RS` (e.g. `DiFluid RS 301324`)
- **THEN** the device SHALL be listed and connectable as a refractometer
- **AND** it SHALL NOT appear as, or be connected as, a scale
- **AND** connecting to it SHALL NOT produce the "does not look like a DiFluid scale" error

#### Scenario: RS name is matched before the R2 heuristic
- **WHEN** the refractometer driver is selected for a device named `DiFluid RS …`
- **THEN** the system SHALL instantiate the DiFluid RS driver, not the R2 driver

### Requirement: The RS link is ready only after a verified device-info reply

On connection the system SHALL request the RS's device information and SHALL report the device as connected and ready only once that reply decrypts under the RS cipher and passes its integrity checks. Connecting SHALL require no network access, DiFluid account, server request, device binding, or persisted secret.

#### Scenario: Connects offline
- **WHEN** the system connects to an RS with no network available and no DiFluid account configured
- **THEN** the device-info reply SHALL be verified and the device SHALL become ready for measurements
- **AND** no HTTP request SHALL be made as part of connecting

#### Scenario: Unverifiable reply fails cleanly
- **WHEN** the RS does not return a device-info reply that decrypts and verifies (e.g. unsupported firmware with a different key, or no reply at all)
- **THEN** the system SHALL NOT report the device as connected-and-ready
- **AND** it SHALL surface the failure (logged, and via the driver's error signal) and disconnect
- **AND** it SHALL NOT emit any `tdsChanged` reading

### Requirement: RS traffic is encrypted

The system SHALL encrypt every command it sends and decrypt every response it receives using the RS cipher (AES-128-CBC under the fixed RS key and IV). A frame that fails to decrypt into a well-formed response SHALL be dropped, not interpreted as a reading.

#### Scenario: Round-trip under the RS cipher
- **WHEN** a command is sent to a connected RS
- **THEN** it SHALL be encrypted and framed before transmission
- **AND** the device's encrypted response SHALL be decrypted and parsed into the appropriate field (TDS, temperature, etc.)

#### Scenario: Undecryptable or malformed frame is dropped
- **WHEN** a received frame cannot be decrypted into a well-formed response (corruption, desync, wrong key)
- **THEN** the system SHALL drop it without emitting a reading or mutating any state
- **AND** a physically implausible decrypted TDS (above the shared `MAX_PLAUSIBLE_TDS` ceiling) SHALL be rejected like any other refractometer's out-of-range value

### Requirement: The RS reports TDS and temperature through the standard refractometer surface

The system SHALL request a single measurement, SHALL report the temperature carried with each measurement, and SHALL emit the standard `RefractometerDevice` signals (`tdsChanged`, `temperature`, `measuring`, `measurementComplete`) so existing TDS-capture and averaged-measurement behaviour applies to the RS unchanged.

#### Scenario: Single measurement populates the review page
- **WHEN** a single measurement is requested from a connected RS (via the app or the device's own button) while the shot review page is active
- **THEN** the RS SHALL emit a `tdsChanged` with the measured value, subject to the existing active-page and plausibility gates
- **AND** the review page SHALL populate exactly as it does for an R2 reading

#### Scenario: Temperature is reported
- **WHEN** the RS reports its prism/sample temperature
- **THEN** the system SHALL emit `temperature` with that value

#### Scenario: Averaged measurement
- **WHEN** an averaged measurement over N tests is requested
- **THEN** the system SHALL fall back to a single measurement (per the `RefractometerDevice` base contract), since the RS's averaged command takes no test count
- **AND** it SHALL emit that reading as a single `tdsChanged`

### Requirement: A requested RS reading is given time to settle

The system SHALL wait 60 seconds for a reading it requested from an RS before reporting that the refractometer stopped responding. The RS sends nothing while the sample's temperature settles, which takes 30-40 seconds for a hot sample.

#### Scenario: Hot sample

- **WHEN** a reading is requested and the RS answers 40 seconds later
- **THEN** no error is shown and the reading is saved to the shot

#### Scenario: No answer

- **WHEN** a reading is requested and the RS has not answered after 60 seconds
- **THEN** the system SHALL report that the refractometer stopped responding and allow another request
