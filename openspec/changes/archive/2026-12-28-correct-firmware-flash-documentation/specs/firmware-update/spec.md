## MODIFIED Requirements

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

### Requirement: Simulator exclusion

The system SHALL isolate simulated firmware updates from the physical transport.

#### Scenario: Simulator mode active

- **WHEN** a compatible simulated machine receives a firmware update
- **THEN** the simulator handles the transfer without physical writes or subscriptions
- **AND** successful verification applies the simulated version locally without a power cycle
