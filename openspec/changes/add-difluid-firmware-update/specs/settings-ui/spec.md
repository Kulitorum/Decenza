# Spec Delta

## ADDED Requirements

### Requirement: Conditional refractometer update action in Connections

For a connected DiFluid R2 or RS, the saved-refractometer row SHALL show **Check** while Decenza holds no DiFluid token, **Update** when a newer firmware is available, and nothing otherwise. Either opens one accessible dialog: a DiFluid sign-in step when needed, then the versions, release notes, WiFi network name and password, and Cancel and Start update.

#### Scenario: No refractometer update is available

- **WHEN** Decenza holds a DiFluid token and the connected refractometer has no newer firmware
- **THEN** Settings → Connections SHALL show no refractometer update control, placeholder, banner or error state

#### Scenario: Not signed in to DiFluid

- **WHEN** a supported refractometer is connected and Decenza holds no DiFluid token
- **THEN** the row SHALL show **Check**
- **AND** its dialog SHALL ask for the DiFluid email and password, with a **Remember my DiFluid sign-in** switch, on by default, that lets Decenza renew the 30-day sign-in itself
- **AND** after signing in it SHALL show either the available update or that the firmware is up to date

#### Scenario: Refractometer update is available

- **WHEN** the connected R2 or RS has a newer firmware
- **THEN** an **Update** button SHALL appear on the saved-refractometer row

#### Scenario: User opens the update dialog

- **WHEN** the user activates the refractometer **Update** button
- **THEN** a modal dialog SHALL present the installed version, the available version and the release notes
- **AND** it SHALL ask for the WiFi network name and password, noting that the network must be 2.4 GHz
- **AND** Start update SHALL stay disabled until a network name is entered

#### Scenario: Update is in progress

- **WHEN** the user has started the update and the device has not yet reported a result
- **THEN** the dialog SHALL say that the refractometer is connecting to WiFi
- **AND** the WiFi fields and Start update SHALL be disabled

#### Scenario: Update could not start

- **WHEN** the attempt ends with a wrong password, no internet, a refused key or a server refusal
- **THEN** the dialog SHALL show the reason as text announced to screen readers
- **AND** it SHALL let the user edit the WiFi details and start again

#### Scenario: Refractometer changes while the dialog is open

- **WHEN** the refractometer disconnects before Start update is pressed
- **THEN** the dialog SHALL close without sending anything to the device or the cloud

#### Scenario: Same dialog in the web client

- **WHEN** the Connections page is opened in the browser client
- **THEN** the Update button and dialog SHALL behave as they do in the app, and each password SHALL reach the app only as part of its own request
