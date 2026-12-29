# firmware-update Specification

## Purpose
Manage DE1 firmware using Stable and opt-in Early access images bundled with Decenza, validating their manifest, digest and header before BLE flashing. Covers availability and dismissal, reflash/downgrade, erase/upload/verify, retry and reconnect handling, and simulator exclusion.

## Requirements

### Requirement: Firmware availability detection

The system SHALL determine DE1 firmware availability from firmware images bundled with the installed application and compare the selected bundled version with the connected DE1's installed version. Availability checks SHALL NOT require network access. The check SHALL run at app startup (30 s after the main window is shown) and once per 168 hours while the app is running, so cadence, banners and dismissal behave as before.

#### Scenario: Newer firmware available

- **WHEN** the scheduled check runs and the selected bundled firmware version is strictly greater than the installed version
- **THEN** the system shows a dismissible home-screen banner indicating an update is available
- **AND** `firmwareUpdater.updateAvailable` evaluates to `true`

#### Scenario: Same version on remote

- **WHEN** the selected bundled firmware version equals the installed version
- **THEN** no update banner is shown
- **AND** the Firmware tab still allows the user to intentionally reflash that same bundled version

#### Scenario: Older firmware on remote (downgrade offered)

- **WHEN** the selected bundled firmware version is strictly less than the installed version
- **THEN** `firmwareUpdater.updateAvailable` evaluates to `true`
- **AND** `firmwareUpdater.isDowngrade` evaluates to `true`
- **AND** the UI labels the action as a downgrade and displays both the installed and the selected bundled versions so the user understands what flashing will do

#### Scenario: Bundled firmware metadata invalid

- **WHEN** the selected bundled firmware entry is missing, cannot be loaded, has a mismatched digest, has an unexpected byte length, or has header metadata that does not match the image
- **THEN** the failure is logged with the firmware log tag
- **AND** no BLE write is issued
- **AND** the user is shown a non-retryable firmware-file-validity error

#### Scenario: Network unavailable during check

- **WHEN** the availability check runs while the device has no internet connectivity
- **THEN** the selected bundled firmware entry is evaluated normally
- **AND** no network error is shown or logged for firmware availability

#### Scenario: Weekly cadence honoured

- **GIVEN** the last automatic firmware check was less than 168 hours before now
- **WHEN** the app starts
- **THEN** no automatic firmware availability evaluation is performed at startup
- **AND** the next automatic evaluation is scheduled for the 168-hour mark

#### Scenario: User dismisses banner for current version

- **WHEN** the user taps the dismiss control on the availability banner
- **THEN** the currently selected bundled firmware version is recorded as dismissed
- **AND** the banner does not reappear until the selected bundled firmware version changes

#### Scenario: Channel switch invalidates cache

- **GIVEN** the user has selected one bundled firmware channel
- **WHEN** the user toggles between Stable and Early access firmware
- **THEN** the previous channel's loaded firmware state and dismissal state do not suppress availability for the newly selected channel
- **AND** the next availability check evaluates the newly selected bundled firmware entry

#### Scenario: Early access wording

- **WHEN** the user views the firmware channel toggle
- **THEN** the opt-in channel is labelled as Early access
- **AND** no user-facing text describes the opt-in channel as nightly firmware

#### Scenario: Existing nightly selection is reset

- **GIVEN** an existing installation has `firmware/nightlyChannel` set to `true`
- **WHEN** the app runs the one-time firmware-channel upgrade
- **THEN** it selects Stable firmware
- **AND** it persists `firmware/EA` as `false`
- **AND** it removes the historical preference
- **AND** a later app launch does not overwrite a user's explicit `firmware/EA` selection

#### Scenario: Release notes shown for selected bundled firmware

- **WHEN** the user views the Firmware tab after a bundled firmware entry has been selected
- **THEN** the app shows the selected entry's release notes from the bundled manifest
- **AND** the release notes are associated with the displayed selected firmware version and channel

### Requirement: Firmware download and validation

The system SHALL load the selected bundled firmware file only when the user initiates an update and SHALL validate its 64-byte header before any BLE write to the DE1. Validation SHALL parse the seven little-endian u32 header fields, confirm BoardMarker at offset 4 equals 0xDE100001, confirm the file size matches the bundled entry's expected length, is at least ByteCount + 64 and within the size ceiling, and confirm the digest matches the bundled catalog.

#### Scenario: Successful download and validation

- **WHEN** the user taps the update action and the selected bundled firmware file is present
- **THEN** the system parses the 64-byte header
- **AND** confirms `BoardMarker == 0xDE100001`
- **AND** confirms the file size and digest match the bundled catalog entry
- **AND** confirms the on-disk file size is at least `ByteCount + 64`
- **AND** enters the ready-to-flash state

#### Scenario: Download resume

- **WHEN** the user initiates a firmware update
- **THEN** the system loads the selected bundled firmware image from the installed application
- **AND** does not attempt to resume a prior network download or append to a cached partial file
- **AND** does not contact Decent's update CDN to fetch firmware bytes

#### Scenario: Invalid firmware file — bad board marker

- **WHEN** the selected bundled firmware file's `BoardMarker` header field does not equal `0xDE100001`
- **THEN** the flow enters a failed state with retry unavailable
- **AND** the user sees "The firmware file is not valid. Please report this."
- **AND** no BLE write is issued

#### Scenario: Invalid firmware file — truncated payload

- **WHEN** the selected bundled firmware file is smaller than the selected catalog entry's expected length or smaller than `ByteCount + 64`
- **THEN** the flow enters a failed state with retry unavailable
- **AND** the user sees "The firmware file is not valid. Please report this."
- **AND** no BLE write is issued

### Requirement: The DE1's verify response is the correctness check

The system SHALL distinguish verification of the written image from confirmation that the machine booted it.

#### Scenario: Verify response decides correctness

- **WHEN** A009 reports `WindowIncrement=0`, `FWToErase=0`, `FWToMap=1` and `FirstError` differs from `FF FF FF` during verification
- **THEN** only `FF FF FD` verifies the image
- **AND** any other terminal value identifies the failing offset

#### Scenario: Verification in progress

- **WHEN** the device echoes `FF FF FF` or reports a nonterminal scan position
- **THEN** the app continues waiting for a verdict within the response window

### Requirement: Three-phase firmware flash procedure

The system SHALL erase the inactive bank, upload the validated image and verify it in order. It SHALL prevent unrelated register writes during the transfer.

#### Scenario: Successful end-to-end flash

- **WHEN** a compatible physical DE1 acknowledges the Sleep request after image validation
- **THEN** the app subscribes to A009 and requests erase with `FWToErase=1` and `FWToMap=1`
- **AND** once the device acknowledges the last chunk, the app subscribes again and requests verification with `FWToErase=0` and `FWToMap=1`
- **AND** the 60-second response window starts when the device acknowledges that verify request
- **AND** successful verification prompts a power cycle and the app confirms the target version on reconnect

#### Scenario: Precondition — machine busy

- **WHEN** the machine is outside Sleep, Idle, Heating and Ready
- **THEN** the app refuses the update before loading the image or writing to the device and shows "Finish current operation first"

#### Scenario: Precondition — version race

- **WHEN** the installed build matches or exceeds the validated target before erase
- **THEN** an explicitly requested reflash or downgrade still proceeds

#### Scenario: Erase completion

- **WHEN** the erase request is acknowledged
- **THEN** a completion notification with `WindowIncrement=0`, `FWToErase=0` and `FWToMap=1` starts upload immediately
- **AND** earlier notifications and the echoed `FirstError` field cannot establish completion

#### Scenario: Missing erase notification

- **WHEN** no valid completion arrives within 10 seconds of the erase request
- **THEN** the app begins upload on every platform if the attempt is still erasing

#### Scenario: Wire details of each phase

- **WHEN** the app writes sequential firmware chunks to A006
- **THEN** each packet contains the payload length (`0x10`), a 24-bit big-endian byte address and 16 payload bytes
- **AND** address `0x123456` produces the prefix `10 12 34 56`

#### Scenario: Progress reporting

- **WHEN** chunks are queued faster than the device acknowledges them
- **THEN** progress tracks the acknowledged fraction and reaches 100% before verification

### Requirement: Failure recovery

The system SHALL treat any interruption during flash as a non-destructive failure and SHALL offer a one-tap retry that restarts the full erase-upload-verify sequence from scratch. Screensaver suppression and navigation guards SHALL remain in effect across failure and retry until a successful update completes or the user cancels.

#### Scenario: BLE disconnect during upload

- **WHEN** the DE1 disconnects while firmware chunks are being uploaded
- **THEN** the flow enters `Failed` with `retryAvailable = true`
- **AND** the home-screen banner reads "Firmware update interrupted — tap to retry"
- **AND** the banner persists across app restarts until the user succeeds or explicitly cancels
- **AND** the screensaver guard remains in effect

#### Scenario: Erase phase timeout

- **WHEN** the updater is still erasing at the 30-second safety timeout
- **THEN** the attempt fails with a retry option and the message "Erase did not complete. Retry, or power-cycle the DE1."

#### Scenario: Verify-phase disconnect with retroactive success

- **WHEN** the DE1 disconnects during verification or while awaiting reboot
- **THEN** the app allows 180 seconds for reconnection
- **AND** an exact version match confirms success, while a different reported version prompts a power cycle

#### Scenario: Verify-phase disconnect with true failure

- **WHEN** the reconnect window expires without a reported version
- **THEN** the app offers a retry
- **AND** a later exact match can still confirm a verified flash before a new attempt

#### Scenario: Retry restarts from erase

- **GIVEN** the previous attempt failed with retry available
- **WHEN** the user taps Retry
- **THEN** the system writes a fresh erase request before any new chunks are sent
- **AND** the chunk-upload index restarts from 0
- **AND** a fresh verify request is issued at the end

### Requirement: A verify-phase disconnect is distinguished from a verify failure
The system SHALL distinguish a BLE disconnect during the verify phase from a genuine verify failure by inspecting the firmware version the DE1 reports after its auto-reconnect.

#### Scenario: Disconnect during verify
- **WHEN** the link drops during the verify phase and the DE1 reconnects
- **THEN** the firmware version it reports decides between a disconnect and a verify failure

### Requirement: User control over availability

The system SHALL respect user dismissal of availability banners on a per-version basis. The system SHALL NOT display a dismissed banner again until the remote firmware version changes in either direction (e.g. a strictly newer upgrade target, or a channel swap that produces a downgrade offer for a previously-unseen version).

#### Scenario: Dismissal persists within a version

- **GIVEN** the user dismissed the banner for remote version V
- **WHEN** a subsequent check confirms the remote version is still V
- **THEN** the banner is not shown

#### Scenario: Dismissal does not persist across versions

- **GIVEN** the user dismissed the banner for remote version V
- **WHEN** a subsequent check finds remote version V+1 (where V+1 > V)
- **THEN** the banner reappears
- **AND** `firmware/dismissedVersion` no longer suppresses display

### Requirement: Simulator exclusion

The system SHALL isolate simulated firmware updates from the physical transport.

#### Scenario: Simulator mode active

- **WHEN** a compatible simulated machine receives a firmware update
- **THEN** the simulator handles the transfer without physical writes or subscriptions
- **AND** successful verification applies the simulated version locally without a power cycle

### Requirement: Two bundled firmware channels
The system SHALL bundle two channels: Stable (the default, DE1 build 1352 from `decentespresso/decaid` `assets/firmware/de1/de1-1352.bin`) and Early access (opt-in, build 1358 from decentespresso/decaid#594 `assets/firmware/de1/de1-1358.bin`). The selected image SHALL expose its version, channel label, release notes, expected header fields, byte length, digest and provenance.

#### Scenario: Stable is the default channel
- **WHEN** the user has never opted into Early access
- **THEN** availability is computed against the bundled Stable build 1352

### Requirement: The Early access opt-in defaults to Stable
The Early access opt-in SHALL be persisted as `firmware/EA`, and the selected channel SHALL be Stable when that key is absent or false.

#### Scenario: Absent opt-in selects Stable
- **WHEN** `firmware/EA` is absent or false
- **THEN** the selected firmware channel is Stable

#### Scenario: The opt-in persists across launches
- **WHEN** the user enables Early access and the app is relaunched
- **THEN** `firmware/EA` is still true and the Early access channel is still selected

### Requirement: Bundled firmware is only for the machine family it was built for

The system SHALL offer or start a bundled firmware update only when the connected machine has reported its model and belongs to the family named in the bundled firmware's manifest. For any other machine `firmwareUpdater.updateAvailable` SHALL be `false`, no banner SHALL appear, and no action that flashes, reflashes or downgrades firmware SHALL be offered.

#### Scenario: Bengle connected

- **GIVEN** the bundled firmware is for the DE1 family
- **WHEN** a Bengle reporting build 420 is connected and the availability check runs
- **THEN** `firmwareUpdater.updateAvailable` is `false` and the home-screen banner does not appear
- **AND** the firmware card shows the installed build, says that updates for this machine are not available in Decenza, and does not open the DE1 firmware dialog

#### Scenario: Model not yet known

- **WHEN** a connected machine has not answered the model read
- **THEN** no firmware update is offered

#### Scenario: Retrying an update already under way

- **GIVEN** an update was started on a DE1 in this app run and failed
- **WHEN** the machine reconnects without answering the model read
- **THEN** the retry offered by the failure recovery stays available
