# refractometer-firmware-update Specification

## Purpose

Lets the owner of a DiFluid R2 or RS Extract find and start a firmware update from Decenza, over the device's own WiFi update path, without installing DiFluid's app.

## Requirements

### Requirement: Availability is checked for the connected DiFluid refractometer

While a DiFluid R2 or RS that supports WiFi updates is connected, Decenza SHALL ask DiFluid's cloud whether a newer firmware exists for its model and installed version. It SHALL ask on connect, on the shared periodic update check, and on a user-initiated software update check. It SHALL send only the model and installed version.

#### Scenario: A newer firmware exists

- **WHEN** a connected RS reports firmware V003-018, Decenza holds a DiFluid token, and the cloud reports that an update is needed
- **THEN** Decenza SHALL record the available version, its release notes and its firmware link
- **AND** it SHALL mark an update as available for that device

#### Scenario: The device is up to date

- **WHEN** the cloud reports that no update is needed
- **THEN** Decenza SHALL mark no update as available

#### Scenario: The check fails

- **WHEN** the cloud cannot be reached or returns an error
- **THEN** Decenza SHALL keep the last successful result for the same device and version
- **AND** it SHALL NOT show an error on the Connections page

#### Scenario: No supported device is connected

- **WHEN** no DiFluid refractometer is connected, or the connected one cannot be updated over WiFi
- **THEN** Decenza SHALL NOT contact DiFluid's cloud
- **AND** no update SHALL be available

### Requirement: The cloud is reached through a one-time DiFluid sign-in

DiFluid's cloud answers only a signed-in account. Decenza SHALL ask for the owner's DiFluid email and password, send them only to DiFluid's sign-in, and keep the access token it returns. It SHALL keep the email and password only if the owner chooses to remember the sign-in. It SHALL use the token on every later request.

#### Scenario: No token yet

- **WHEN** a supported refractometer is connected and Decenza holds no DiFluid token
- **THEN** Decenza SHALL NOT contact the update service
- **AND** the user SHALL be offered a way to check for updates that begins with signing in

#### Scenario: Sign-in succeeds

- **WHEN** the user signs in with a valid DiFluid account
- **THEN** Decenza SHALL store the token, check for an update at once, and log when the token expires if the token states it

#### Scenario: The token is rejected and the sign-in is remembered

- **WHEN** DiFluid answers a request with its unauthorised code and the owner chose to remember the sign-in
- **THEN** Decenza SHALL discard the token, log how long it had lasted, sign in again with the remembered account without asking, and carry on

#### Scenario: The token is rejected and nothing is remembered

- **WHEN** DiFluid answers a request with its unauthorised code and no sign-in is remembered, or DiFluid refuses the remembered one
- **THEN** Decenza SHALL discard the token, forget any refused remembered sign-in, and ask the user to sign in again

#### Scenario: Sign-in fails

- **WHEN** DiFluid refuses the email and password
- **THEN** Decenza SHALL show DiFluid's message and keep no token

### Requirement: Only devices with the encrypted channel are offered an update

Decenza SHALL offer an update only for an R2 or RS driven over DiFluid's encrypted channel. An R2 reached only over its plaintext channel, and the R1, SHALL NOT be offered one.

#### Scenario: R2 without the encrypted channel

- **WHEN** a connected R2 exposes no encrypted characteristic
- **THEN** no update SHALL be available for it, whatever the cloud would report

### Requirement: Starting an update unlocks the device through DiFluid's cloud

When the user starts an update, Decenza SHALL obtain the device's update key through DiFluid's cloud before sending any update command. It SHALL send the device's model, serial and MAC to the cloud, pass the cloud's challenge to the device, and prove the key the cloud returns to the device before sending the update request under that key.

#### Scenario: The cloud issues a key

- **WHEN** the cloud issues a key and Decenza has proved it to the device
- **THEN** Decenza SHALL go on to send the update request under that key

#### Scenario: The cloud refuses or cannot be reached

- **WHEN** a cloud step fails or returns an error code
- **THEN** Decenza SHALL stop without sending any update command
- **AND** it SHALL tell the user that DiFluid's server could not authorise the update, with the server's message when it gave one

#### Scenario: The device does not answer under the key

- **WHEN** the device does not answer the update request or its state queries
- **THEN** Decenza SHALL stop
- **AND** it SHALL tell the user that the refractometer did not accept the update

### Requirement: The device downloads the firmware itself over WiFi

Decenza SHALL start the update by sending the device the WiFi network name, its password and the firmware link from the cloud. It SHALL NOT download or transfer the firmware itself.

#### Scenario: User starts the update

- **WHEN** the key has been proved to the device and the user has given a network name and password
- **THEN** Decenza SHALL send all three to the device in one request
- **AND** it SHALL then ask the device for its connection state every 2 seconds

### Requirement: The device's connection state is reported in plain words

While the device joins the network, Decenza SHALL show that it is connecting. It SHALL report the result the device gives: the update has begun, the password was wrong, or the network has no internet connection. After five failed state reports, or if the device stops answering, it SHALL report that the update did not start.

#### Scenario: The update begins

- **WHEN** the device reports that it reached the network
- **THEN** Decenza SHALL stop polling
- **AND** it SHALL say that the update has begun, that the refractometer updates on its own and switches off when it is done

#### Scenario: Wrong password

- **WHEN** the device reports five failures and its last state is the WiFi connection failure
- **THEN** Decenza SHALL say that the password was wrong and let the user try again

#### Scenario: No internet

- **WHEN** the device reports five failures and its last state is any other failure
- **THEN** Decenza SHALL say that the network cannot reach the internet and let the user try again

#### Scenario: Device disconnects while connecting

- **WHEN** the refractometer disconnects before reporting a result
- **THEN** Decenza SHALL stop polling and say that the update result is unknown

### Requirement: A begun update is not reported as installed

Decenza SHALL treat the device's report that the update has begun as started, not installed. It SHALL infer an installed update only from the device reconnecting with the new version.

#### Scenario: Update has begun

- **WHEN** the device reports that the update has begun
- **THEN** Decenza SHALL NOT report the new version as installed

#### Scenario: Decenza is closed after the update has begun

- **WHEN** the user closes the dialog or Decenza after the device reported that the update has begun
- **THEN** the device SHALL go on updating on its own, since Decenza has no further part in it

#### Scenario: Device reconnects on the new version

- **WHEN** the device later reconnects reporting the available version
- **THEN** the next check SHALL find no update available

### Requirement: Secrets are never logged or sent to the cloud

The WiFi password SHALL go only to the device, and the DiFluid password only to DiFluid's sign-in. Decenza SHALL NOT write either password, the access token, the key, the cloud challenge or the device's challenge response to any log, and SHALL NOT send the WiFi password to DiFluid's cloud.

#### Scenario: An update is attempted

- **WHEN** a full update attempt runs, successfully or not
- **THEN** the debug log SHALL contain none of the passwords, token, key, challenge or challenge response
- **AND** no request to DiFluid's cloud SHALL contain the password

### Requirement: Unverified protocol details are recorded on every attempt

Each update attempt SHALL log, at the user-visible tier, every cloud response's HTTP status, result code, message and field names, and every device reply's function, register, key level, length and non-secret content. One submitted log SHALL then be enough to tell which step failed and why.

#### Scenario: The device does not accept the update on the first attempt

- **WHEN** a log from that attempt is read
- **THEN** it SHALL show the device's raw reply to the key check
- **AND** it SHALL show the cloud responses that preceded it

#### Scenario: The cloud refuses a request

- **WHEN** the cloud answers a request with an error code
- **THEN** the log SHALL record the status, code and message
