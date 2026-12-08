# Spec Delta

## Purpose

Lets the DecenzaPocket phone app pair with Decenza by scanning its remote link and then control and watch the machine from anywhere over Remote Web Access, using the same safe URL and QR code as the web interface rather than the MCP connector, without any intermediary server.

## ADDED Requirements

### Requirement: Pocket pairs by scanning the safe URL
Pocket SHALL pair by scanning the safe URL's QR code from Decenza's Network card, or by accepting the pasted URL. It SHALL store the link only when it has the safe-URL shape: HTTPS, a `ts.net` host and a `/web/<token>` path. Decenza SHALL NOT serve the safe URL through any pairing endpoint.

#### Scenario: Scan the Network card
- **WHEN** the user scans the QR code shown on Decenza's Network card
- **THEN** Pocket stores the safe URL and opens the Decenza web interface

#### Scenario: Not a Decenza safe URL
- **WHEN** the scanned or pasted text is not a safe URL
- **THEN** Pocket stores nothing and says the code is not a Decenza remote link

#### Scenario: Authenticator required
- **WHEN** the authenticator is required after a successful scan
- **THEN** Pocket asks for the authenticator code before showing the machine

#### Scenario: Remote Web Access not reachable
- **WHEN** the scanned link does not answer
- **THEN** Pocket tells the user to check that Remote Web Access is on and reachable on the tablet

### Requirement: Pocket shows the Decenza web interface
Pocket's main screen SHALL show the web interface Decenza serves at the safe URL. Pocket SHALL NOT mirror the tablet's screen.

#### Scenario: Open Pocket away from home
- **WHEN** a paired Pocket opens with Remote Web Access reachable
- **THEN** it shows the Decenza web interface, or the authenticator sign-in when that is required

### Requirement: Pocket status endpoint
Decenza SHALL provide a status endpoint reporting connection, machine state, phase, temperature, goal temperature, water level, whether it is heating, ready and awake, and the average warm-up time. It SHALL be reachable on the LAN and over the remote route.

#### Scenario: Read status remotely
- **WHEN** an admitted Pocket requests status over the remote route
- **THEN** it receives the machine's current status including the average warm-up time

### Requirement: Average warm-up time
Decenza SHALL record the duration of each full warm-up, from leaving sleep to first reaching ready with no sleep in between. It SHALL report the median of the most recent ten as the average warm-up time in seconds, or no value when none has been recorded.

#### Scenario: Warm-up recorded
- **WHEN** the machine wakes from sleep and reaches ready without sleeping in between
- **THEN** that duration is recorded and included in the average

#### Scenario: Interrupted warm-up
- **WHEN** the machine is put back to sleep before reaching ready
- **THEN** no duration is recorded

#### Scenario: No history
- **WHEN** no full warm-up has been recorded
- **THEN** the status reports no average warm-up time

### Requirement: Widget power control
The Pocket home-screen widget SHALL wake or sleep the machine by calling Decenza over the safe URL. It SHALL show the resulting state from the response.

#### Scenario: Wake from the widget
- **WHEN** the user taps the widget while the machine is asleep and Decenza is reachable
- **THEN** the machine wakes and the widget shows it awake

#### Scenario: Decenza unreachable
- **WHEN** the widget cannot reach Decenza
- **THEN** it shows that Decenza is unreachable, distinct from asleep

### Requirement: Widget periodic refresh
The widget SHALL refresh the machine's state from the status endpoint periodically, at a requested interval of 15 minutes, subject to the platform's scheduling. It SHALL also refresh whenever Pocket reads a changed status.

#### Scenario: Machine slept on the tablet
- **WHEN** the machine goes to sleep from the tablet
- **THEN** the widget shows it asleep after its next refresh

### Requirement: Ready alert on Android
After a wake started from Pocket, Android Pocket SHALL track the warm-up with an ongoing notification, even when the app is closed. When the machine reaches ready, it SHALL alert the user with a notification and sound. It SHALL stop tracking if the machine goes back to sleep.

#### Scenario: Ready with the app closed
- **WHEN** the user wakes the machine from the widget and the machine reaches ready
- **THEN** a ready notification with sound is posted

#### Scenario: Slept during warm-up
- **WHEN** the machine is put to sleep before it is ready
- **THEN** tracking stops with no ready alert

### Requirement: Estimated ready notification on iOS
After a wake started from Pocket, iOS Pocket SHALL schedule a local notification saying the machine should be ready, at the wake time plus the average warm-up time. It SHALL cancel the notification when a later status read shows the machine asleep. It SHALL schedule nothing when no average is available.

#### Scenario: Wake from the widget on iOS
- **WHEN** the user wakes the machine from Pocket and an average warm-up time is known
- **THEN** a "should be ready" notification fires at the wake time plus that average

#### Scenario: No average yet
- **WHEN** the average warm-up time is not available
- **THEN** no notification is scheduled

### Requirement: Ready alert while Pocket is open
While Pocket is in the foreground and the machine is warming, Pocket SHALL track its status and play the ready sound when the machine reaches ready.

#### Scenario: Watching the warm-up
- **WHEN** Pocket is open and the machine goes from heating to ready
- **THEN** Pocket plays the ready sound

### Requirement: Expired admission renews from the stored link
When Pocket's web admission has expired, Pocket and its widget SHALL obtain a new one from the stored safe URL without asking the user.

#### Scenario: Admission older than its lifetime
- **WHEN** the widget refreshes after its admission has expired and the web token is unchanged
- **THEN** it is admitted again from the stored link and shows the machine's state

### Requirement: Expired authenticator session asks for the code
When "Require authenticator code" is on and Pocket's signed-in session has expired, Pocket SHALL ask for the authenticator code, and accept it away from the home network. Until then the widget SHALL show that Pocket needs to be opened to sign in.

#### Scenario: Session expired away from home
- **WHEN** Pocket opens off the home network with an expired authenticator session
- **THEN** it asks for the code, and after a valid code it works without re-pairing

#### Scenario: Widget with an expired session
- **WHEN** the widget refreshes with an expired authenticator session
- **THEN** it shows that Pocket must be opened to sign in

### Requirement: Rotated web token requires re-pairing
When Decenza refuses Pocket's stored safe URL because the web token was rotated, Pocket SHALL tell the user to scan the new code on the Network card rather than retry indefinitely.

#### Scenario: Web token rotated
- **WHEN** the user rotates the web token on the tablet
- **THEN** Pocket and its widget report that the new code must be scanned
