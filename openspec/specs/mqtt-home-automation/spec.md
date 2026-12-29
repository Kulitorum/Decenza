# mqtt-home-automation Specification

## Purpose
Defines what Decenza's MQTT integration guarantees to a user's broker and to Home Assistant (client and device identity, device-based discovery, availability, message delivery, reconnect behaviour, status reporting, encryption, and the entities and controls it offers) and that it can run indefinitely without consuming system resources.

## Requirements

### Requirement: Unique Client Identity
The app SHALL connect with a client ID that belongs to this install alone: generated from a random value, saved in the MQTT settings and reused across restarts. Backup, restore and device-to-device migration SHALL NOT export or import it. An install upgrading from a version before this change SHALL generate a fresh client ID once. The user MAY set a client ID by hand in the app or on the web settings page.

#### Scenario: Backup restored onto a second device
- **WHEN** a backup from one tablet is restored onto another device and both connect to the same broker
- **THEN** the two SHALL connect with different client IDs, and neither SHALL be disconnected by the other

#### Scenario: Two installs that already share an ID are upgraded
- **WHEN** two installs that were given the same client ID by an earlier backup both upgrade to this version
- **THEN** each SHALL generate its own client ID and stop disconnecting the other

### Requirement: Stable Home Assistant Identity
Every Home Assistant entity `unique_id` and the device identifier SHALL be built from a Home Assistant device ID, not from the client ID. The device ID SHALL be generated once, saved, carried by backup, restore and device migration, and reused across restarts and updates. An upgrading install SHALL take its device ID from its previous client ID, so its identifiers do not change.

#### Scenario: Upgrading an existing install
- **WHEN** a user who already uses MQTT discovery installs this version
- **THEN** Home Assistant SHALL show the same device with the same entities and entity IDs, with no duplicate device or entity created

#### Scenario: Replacing a tablet
- **WHEN** a user migrates settings to a new tablet and retires the old one
- **THEN** Home Assistant SHALL keep showing the same device and entities, now fed by the new tablet

#### Scenario: Second live install from the same backup
- **WHEN** a second install restored from the same backup chooses "New device ID", before or after connecting
- **THEN** it SHALL appear in Home Assistant as a separate device, and the first install's device and entities SHALL be unaffected

#### Scenario: Replacing a tablet from a backup made before this change
- **WHEN** a backup made by an earlier version is restored onto a new tablet that replaces the old one
- **THEN** the new tablet SHALL take the backup's client ID as its device ID, keep its own client ID, and Home Assistant SHALL keep showing the same device and entities

### Requirement: Home Assistant Device ID Replacement
The user SHALL be able to replace the device ID with a new random one, from the app or the web settings page, connected or not. Replacing it SHALL NOT clear any discovery message published under the previous device ID, because another install restored from the same backup may share it. A new device ID SHALL NOT run the per-entity discovery move.

#### Scenario: Previous device used by this install alone
- **WHEN** the user replaces the device ID and the previous device was used by this install alone
- **THEN** the previous device SHALL stay in Home Assistant until the user deletes it there
- **AND** while it shares this install's base topic it SHALL keep showing this machine's state

### Requirement: Broker Message Contract
The app SHALL publish and subscribe as follows:
- State values SHALL be published at QoS 0 under the base topic, retained only when retained messages are enabled; `availability`, `connected` and `scale_connected` SHALL always be retained at QoS 1.
- The command and profile-select topics SHALL be subscribed at QoS 1.
- `online` SHALL be published on the availability topic after connecting, with a retained QoS 1 `offline` last-will.

#### Scenario: Home Assistant sees the app go online
- **WHEN** the app connects to the broker
- **THEN** the availability topic SHALL read `online`
- **AND** commands published to the command topic SHALL reach the app

#### Scenario: The app disappears without disconnecting
- **WHEN** the app loses its connection without sending a disconnect (crash, power loss, network drop)
- **THEN** the broker SHALL publish the retained `offline` last-will message on the availability topic

#### Scenario: Broker only speaks MQTT 3.1
- **WHEN** the broker rejects the connection because it does not support MQTT 3.1.1
- **THEN** the app SHALL connect with MQTT 3.1 instead of reporting a failure

### Requirement: Device-Based Discovery Message
Discovery SHALL be one device-based message at `homeassistant/device/<device ID>/config` when discovery is enabled, retained when retained messages are enabled. It SHALL carry the device and origin information and one component per entity, each with its platform and `unique_id`. It requires Home Assistant 2024.11 or newer.

#### Scenario: Discovery message carries one component per entity
- **WHEN** discovery is enabled and the device-based message is published
- **THEN** it SHALL carry the device and origin information and one component per entity, each with its platform and `unique_id`

### Requirement: Connection Protocol Parameters
The connection SHALL use MQTT 3.1.1, a clean session and a 60-second keepalive. It SHALL retry once with MQTT 3.1 if the broker rejects the protocol version.

#### Scenario: Connection parameters on connect
- **WHEN** the app opens a connection to the broker
- **THEN** the session SHALL be clean, the keepalive SHALL be 60 seconds, and the protocol SHALL be MQTT 3.1.1

### Requirement: Availability On Clean Exit
On a normal app exit while connected, the app SHALL publish a retained `offline` message on the availability topic before disconnecting.

#### Scenario: User quits the app
- **WHEN** the app quits while connected to the broker
- **THEN** Home Assistant SHALL show the device as unavailable without waiting for the keepalive to expire

### Requirement: Reconnect Cadence
After a lost or failed connection, the app SHALL retry on its own:
- first after 5 seconds, then doubling the delay each attempt, capped at 60 seconds;
- after 10 attempts, every 15 minutes, indefinitely.

While the device has no network, attempts SHALL be deferred and SHALL NOT count toward the 10. A disconnect the user requested SHALL stop retrying.

#### Scenario: Broker restarts briefly
- **WHEN** the broker becomes unreachable and returns within the fast-retry window
- **THEN** the app SHALL reconnect without user action

#### Scenario: Broker is gone for days
- **WHEN** the broker stays unreachable past 10 attempts
- **THEN** the app SHALL keep retrying every 15 minutes until it connects

### Requirement: Reconnecting Does Not Consume System Resources
Repeated connection attempts, whether successful or failed, SHALL NOT grow the app's count of open file descriptors. The count after any number of attempts SHALL return to the count before them, within the noise of unrelated activity.

#### Scenario: Broker unreachable for many retries
- **WHEN** the broker is unreachable and the app makes repeated failed attempts
- **THEN** a file-descriptor census taken after the attempts SHALL show no sockets added that are still open after the attempts, relative to a census taken before them

#### Scenario: Settings saved while connected
- **WHEN** the user saves MQTT settings several times, each save reconnecting the client
- **THEN** the open socket count SHALL NOT increase with each save

### Requirement: Connection Status Is Verified And Explained
The status SHALL read connected only after the broker has accepted the login and acknowledged the command and profile-select subscriptions. If the broker refuses a subscription, the status SHALL name the refused topic and say that the broker account lacks permission for it. A failed attempt SHALL state its reason in plain words, never only as a bare numeric code.

#### Scenario: Account cannot subscribe to commands
- **WHEN** the broker accepts the login but refuses the subscription to the command topic
- **THEN** the status SHALL NOT read connected, and SHALL name the command topic as refused

#### Scenario: Wrong password
- **WHEN** the broker rejects the connection for bad credentials
- **THEN** the status SHALL read that the username or password is wrong

#### Scenario: Broker host unreachable
- **WHEN** the broker host cannot be reached
- **THEN** the status SHALL say the broker could not be reached, and SHALL show the retry schedule

#### Scenario: Failure reasons are named
- **WHEN** a connection attempt fails
- **THEN** a broker rejection SHALL name its cause: unsupported protocol version, client ID rejected, broker unavailable, bad username or password, or not authorized
- **AND** a transport failure SHALL say which kind it was: host unreachable, connection refused, timed out, name not resolved, or certificate rejected

### Requirement: Local Broker Names Resolve On Android
On Android, a broker host ending in `.local` SHALL be resolved through the app's own mDNS lookup before connecting, because the platform resolver does not reliably answer `.local` names. If the lookup finds no address, the app SHALL still try the name as given.

#### Scenario: Home Assistant addressed by its .local name
- **WHEN** the broker host is set to a `.local` name that answers mDNS on the LAN
- **THEN** the app SHALL connect to the address that name resolves to

### Requirement: Encrypted Connection
The user SHALL be able to turn on TLS to the broker. With TLS on, the broker certificate SHALL always be verified, with no option to skip verification, against the platform's trusted certificates plus any user-supplied CA certificate. It SHALL be checked against the broker host name the user entered, even when the app resolved that name itself. The TLS setting and CA certificate SHALL be editable in the app and on the web settings page.

#### Scenario: Cloud broker with a public certificate
- **WHEN** TLS is on and the broker presents a certificate from a publicly trusted authority matching its host name
- **THEN** the app SHALL connect

#### Scenario: Home broker with a self-signed certificate
- **WHEN** TLS is on, the broker's certificate is signed by a private CA, and the user has supplied that CA certificate
- **THEN** the app SHALL connect

#### Scenario: Certificate does not verify
- **WHEN** TLS is on and the broker's certificate cannot be verified
- **THEN** the app SHALL NOT connect, and the status SHALL say the certificate was rejected and why

#### Scenario: TLS to a .local broker on Android
- **WHEN** TLS is on and the broker host is a `.local` name resolved by the app's mDNS lookup
- **THEN** the certificate SHALL be verified against the `.local` name, not the resolved address

#### Scenario: TLS is off by default
- **GIVEN** an existing setup with no TLS setting
- **WHEN** the user upgrades to this version
- **THEN** the connection SHALL remain unencrypted until the user turns TLS on

### Requirement: Home Assistant Restart Recovery
The app SHALL subscribe to Home Assistant's status topic (`homeassistant/status`). When Home Assistant publishes `online` on it, and discovery is enabled, the app SHALL re-publish its discovery configuration and its current state values.

#### Scenario: Home Assistant restarts with retained messages off
- **WHEN** Home Assistant restarts while the app stays connected and retained messages are off
- **THEN** the DE1 device and its entities SHALL reappear in Home Assistant with current values, without the app reconnecting

### Requirement: Existing Entities Move To Device Discovery
An install with per-entity discovery topics (`homeassistant/<component>/de1_<object>/config`) SHALL move to device-based discovery once, following Home Assistant's documented procedure: publish `{"migrate_discovery": true}` to each earlier topic, publish the device-based message, then publish an empty retained payload to each earlier topic. Entity IDs, names and customizations SHALL survive. Afterwards it SHALL NOT publish to those topics again.

#### Scenario: Upgrade with a customised entity
- **WHEN** a user who renamed a DE1 entity in Home Assistant and uses it in a dashboard upgrades to this version
- **THEN** after the move the entity SHALL keep its entity ID, name and dashboard use, and no per-entity discovery topic SHALL remain retained on the broker

### Requirement: Discovery Cleanup
The app SHALL only ever clear discovery messages belonging to its own device ID. When the user turns discovery off, it SHALL publish an empty retained payload to its device-based discovery topic so Home Assistant removes the device. When an entity leaves the device's set (for example, the profile select when no profiles remain), the app SHALL publish that component once with only its platform, as Home Assistant's procedure requires, before leaving it out.

#### Scenario: User turns discovery off
- **WHEN** the user disables Home Assistant discovery while connected
- **THEN** this install's device and entities SHALL disappear from Home Assistant, and SHALL NOT come back after a broker or Home Assistant restart

#### Scenario: Another install shares the broker
- **WHEN** a second install with a different device ID is connected to the same broker and this install turns discovery off
- **THEN** the second install's device and entities SHALL be unaffected

### Requirement: Entity Availability Follows Device Connections
Home Assistant entities whose values come from the DE1 SHALL be available only while the app is online AND the DE1 is connected. Entities whose values come from the scale SHALL be available only while the app is online AND the scale is connected. Entities that report the connections themselves SHALL depend only on the app being online.

#### Scenario: DE1 switched off
- **WHEN** the DE1 disconnects while the app stays connected to the broker
- **THEN** machine entities such as temperatures and pressure SHALL show as unavailable rather than their last value
- **AND** the DE1 connected entity SHALL show disconnected

### Requirement: Profile Selection From Home Assistant
When discovery is enabled, the app SHALL publish a Home Assistant select entity whose options are installed profile titles, in the profile page's default order, and whose state is the active profile. Choosing an option SHALL activate that profile, exactly as the profile-select topic does. The options SHALL be re-published whenever profiles are added, removed or renamed. The existing profile text entity SHALL remain, disabled by default.

#### Scenario: Pick a profile from a dashboard
- **WHEN** the user picks a profile in the Home Assistant dropdown while the machine is idle
- **THEN** the app SHALL activate that profile and the dropdown SHALL show it as current

#### Scenario: Text entity on an existing and a new device
- **WHEN** an existing user upgrades, and separately a new user sets up discovery for the first time
- **THEN** the existing user's profile text entity SHALL stay enabled and keep working, and the new user's device SHALL show only the dropdown until the text entity is enabled in Home Assistant

#### Scenario: New profile added
- **WHEN** the user adds a profile in the app
- **THEN** the dropdown SHALL list it without the app reconnecting

#### Scenario: Options follow the profile page order
- **WHEN** the select entity's options are published
- **THEN** the current profile SHALL come first, then the most recently used profiles, then never-used profiles alphabetically

### Requirement: Recipe Selection From Home Assistant
When discovery is enabled and at least one recipe exists, the app SHALL publish a Home Assistant select entity whose options are the names of the non-archived recipes, and whose state is the active recipe's name, or unknown when no recipe is active. Choosing an option SHALL activate that recipe through the app's own recipe activation. The options SHALL be re-published whenever recipes are added, renamed, archived or restored.

#### Scenario: Pick a recipe from a dashboard
- **WHEN** the user picks a recipe in the Home Assistant dropdown
- **THEN** the app SHALL activate that recipe, exactly as tapping it in the app does, and the dropdown SHALL show it as current

#### Scenario: No recipe active
- **WHEN** the user switches to a profile directly, so no recipe is active
- **THEN** the dropdown SHALL show no current recipe, and its options SHALL still be the non-archived recipes

#### Scenario: Recipe archived
- **WHEN** the user archives a recipe
- **THEN** it SHALL disappear from the dropdown without the app reconnecting

### Requirement: Last Shot Summary
After each espresso shot is saved to history, the app SHALL publish a retained summary of that shot: finish time (ISO 8601 with time zone), duration in seconds, dose in grams, yield in grams, ratio, and the profile it was pulled with. Fields the shot does not have SHALL be omitted, never sent as zero. When discovery is enabled, each field SHALL have a Home Assistant sensor. After connecting, the summary SHALL reflect the most recent saved shot.

#### Scenario: Shot finishes
- **WHEN** an espresso shot is saved to history
- **THEN** the summary SHALL show that shot's duration, dose, yield, ratio and profile

#### Scenario: Shot without a scale
- **WHEN** a shot is saved without a yield weight
- **THEN** the summary SHALL omit yield and ratio, rather than reporting 0

### Requirement: Shot Events
When discovery is enabled, the app SHALL publish a Home Assistant event entity for espresso shots, and SHALL publish non-retained events to it. `started` SHALL be sent when an espresso begins, `finished` when the shot is saved to history, and `aborted` when an espresso ends without being saved. Each espresso SHALL produce exactly one `started` and at most one `finished` or `aborted`.

#### Scenario: Automation on shot finished
- **WHEN** a shot completes and is saved
- **THEN** Home Assistant SHALL receive one `finished` event for it

#### Scenario: Shot that never started
- **WHEN** an espresso is stopped before it produced a shot and is not saved
- **THEN** Home Assistant SHALL receive an `aborted` event and no `finished` event

#### Scenario: Backflush with a cleaning profile
- **WHEN** the user runs a cleaning profile
- **THEN** Home Assistant SHALL receive no shot events

#### Scenario: Finished event payload
- **WHEN** a shot is saved to history
- **THEN** its `finished` event SHALL carry the shot's duration, yield and profile

#### Scenario: Descale or calibration run emits nothing
- **WHEN** the user runs a descale or calibration profile
- **THEN** Home Assistant SHALL receive no shot events

### Requirement: Remote Stop
The command topic SHALL accept `stop`, and when discovery is enabled the app SHALL publish a Home Assistant button that sends it. `stop` SHALL end the current operation when the machine is making espresso (including preheating), steaming, dispensing hot water or flushing. In any other state, including cleaning, descaling and idle, and while the DE1 is disconnected, it SHALL do nothing and log why. The app SHALL NOT accept any remote command that starts an operation.

#### Scenario: Stop a shot from Home Assistant
- **WHEN** the user presses the Stop button during an espresso shot
- **THEN** the machine SHALL stop the shot as if stopped from the app

#### Scenario: Stop during cleaning
- **WHEN** `stop` arrives while the machine is cleaning or descaling
- **THEN** the app SHALL ignore it

### Requirement: Recent brews dashboard
When Recent brews is enabled, the app SHALL publish `recent_brews` with the newest 20 saved beverages or all if fewer, excluding cleaning, descaling and calibration. Discovery SHALL expose the list length as the sensor state and the list as its `shots` attribute. Each entry SHALL include a stable shot identifier and start time with zone, plus available profile, beverage type, duration, dose, yield, ratio, enjoyment and, when enabled, Visualizer link. The list SHALL omit notes and curves.

#### Scenario: A brew enters a full list
- **WHEN** a new brew is saved with 20 older brews and a newer cleaning record in history
- **THEN** the new brew SHALL appear first, the oldest brew SHALL leave the list and the cleaning record SHALL be absent
- **AND** identical start times SHALL sort by descending local shot ID

#### Scenario: Corrections and deletions
- **WHEN** a user corrects a dose or deletes a listed brew
- **THEN** the list SHALL reflect the correction and recalculated ratio or remove the deleted brew and fill its place if possible
- **AND** deleting the final brew SHALL produce an empty list and count zero

#### Scenario: Missing weight
- **WHEN** a saved brew has no yield
- **THEN** its entry SHALL omit yield and ratio

### Requirement: Visualizer links by shot
When Visualizer links is enabled, the app SHALL expose a separate `last_shot_visualizer` state for the shot represented by the existing last-shot summary, with a Home Assistant link sensor. It SHALL use only saved Visualizer shot links. A newly established link for a recent brew while online SHALL produce one non-retained `visualizer_linked` event on `event/visualizer` with shot identifier and URL, independently of shot lifecycle events.

#### Scenario: Upload completes out of order
- **WHEN** A gains a link after B becomes the latest shot and both are in the list
- **THEN** A's entry and the link event SHALL identify A, B's link sensor SHALL remain unchanged and no additional finished event SHALL fire

#### Scenario: New shot or removed link
- **WHEN** the latest shot lacks a valid link or loses its link
- **THEN** the sensor SHALL show unknown and its list entry SHALL omit the link

#### Scenario: Duplicate confirmation
- **WHEN** the same link is confirmed twice for one brew
- **THEN** the second confirmation SHALL emit no event

### Requirement: Battery diagnostics
When Battery diagnostics is enabled, the app SHALL expose measured tablet battery percentage, tablet charging status and scale battery percentage through MQTT and Home Assistant discovery. Unsupported or unknown readings SHALL never appear as measured values. Tablet readings SHALL depend on app availability and scale battery SHALL also require a connected scale.

#### Scenario: Scale replacement
- **WHEN** a scale reporting 45 percent disconnects and a scale without battery reporting connects
- **THEN** the scale battery SHALL become unavailable on disconnect and unknown for the replacement

#### Scenario: Tablet charge changes
- **WHEN** the tablet reports zero percent and charging while the DE1 is disconnected
- **THEN** the tablet entities SHALL show zero percent and charging

### Requirement: Current coffee setup
When Coffee and grinder is enabled, MQTT and Home Assistant discovery SHALL expose the current bean name, roaster, roast date, roast level, grinder brand and model, grinder setting and dose in grams. Live telemetry SHALL independently control the existing target weight entity. Clearing a field SHALL remove its previous value.

#### Scenario: Recipe change and manual adjustment
- **WHEN** a user selects a recipe and then edits the grinder setting to "3.2a"
- **THEN** the sensors SHALL reflect the resulting setup including the literal setting, without changing saved brew statistics

#### Scenario: Unknown fields
- **WHEN** the current coffee has no roast date or specified dose
- **THEN** those sensors SHALL show unknown

### Requirement: Dashboard state recovery
The app SHALL refresh all enabled state on broker connection and on Home Assistant restart with discovery enabled. New state SHALL follow the configured retain setting. Refreshing state SHALL preserve existing entity identities, commands and telemetry intervals and SHALL NOT replay events.

#### Scenario: Restart without retention
- **WHEN** Home Assistant comes online with discovery enabled and retention disabled
- **THEN** the current dashboard SHALL repopulate without a new shot or equipment change and without link events

#### Scenario: Discovery disabled
- **WHEN** MQTT connects with discovery disabled
- **THEN** the enabled state topics SHALL still populate without advertising Home Assistant entities

### Requirement: Publishing categories
The native and browser MQTT settings SHALL offer a checkbox dialog with Select all, Restore defaults, Cancel and Save. Saving SHALL apply all choices together without reconnecting and persist them across restarts. Existing guarantees for publishing state, events and discovery apply to selected categories. Availability and command permissions SHALL remain independent.

#### Scenario: First use or upgrade
- **WHEN** no selection has been saved
- **THEN** machine status, temperatures, live telemetry, water level, profiles and recipes, shot events, last shot, shot counters and battery diagnostics SHALL be enabled
- **AND** coffee and grinder, recent brews and Visualizer links SHALL require opt-in

#### Scenario: Dismiss a draft
- **WHEN** the user selects all or restores defaults and cancels
- **THEN** the stored selection and broker state SHALL remain unchanged

### Requirement: Publishing cleanup
Decenza SHALL stop sending excluded data and events, remove their discovery components, and clear retained state under the configured base topic even with retention or discovery off. It SHALL refresh newly selected state without replaying events.

#### Scenario: Offline deselection
- **WHEN** a category is disabled offline
- **THEN** the next connection SHALL clear its retained state before refreshing enabled values

#### Scenario: Keep brews without links
- **WHEN** Visualizer links is deselected while Recent brews stays enabled
- **THEN** the app SHALL clear the previous list and publish a list without URLs, even if a pending upload finishes

#### Scenario: Hide status
- **WHEN** Machine status is deselected
- **THEN** status entities SHALL disappear but availability inputs and the Stop button SHALL continue working

### Requirement: Independent optional MQTT behavior
The shared settings SHALL default quiet idle telemetry, remote tare and feedback to off and keep each independently selectable. Selecting all published data SHALL NOT grant write access.

#### Scenario: Upgrade
- **WHEN** the user has no saved choices for these three options
- **THEN** existing telemetry and subscriptions SHALL remain unchanged

#### Scenario: Revoke a control
- **WHEN** the user revokes a write permission
- **THEN** Decenza SHALL stop accepting that command and remove the associated discovery component and retained token or target list on the next broker connection

### Requirement: Manual discovery lifetime
With automatic discovery off, a manual announcement SHALL keep controls, selectors and publishing choices current for the active MQTT session only.

#### Scenario: Manual discovery and reconnect
- **WHEN** a user manually publishes discovery and presses the tare button
- **THEN** Decenza SHALL announce the replacement button payload and keep automatic discovery off
- **AND** the next connection SHALL retract the previous announcement unless automatic discovery was enabled

### Requirement: Quiet idle telemetry
With filtering enabled, Decenza SHALL suppress repeated idle readings and idle weight changes smaller than 0.5 g since the last sent value. Active operations SHALL retain the configured interval.

#### Scenario: Idle to pouring
- **WHEN** a stationary scale drifts by 0.1 g and extraction starts
- **THEN** idle jitter SHALL be suppressed and every active tick SHALL publish selected readings

#### Scenario: Recovery
- **WHEN** the broker reconnects or discovery recovers
- **THEN** selected values SHALL be sent even when unchanged

### Requirement: Remote scale tare
An opt-in Home Assistant button SHALL route a fresh, single-use request to the active physical scale only with a connected idle or ready machine. Retained deliveries and duplicates SHALL be ignored.

#### Scenario: Stale button press
- **WHEN** the scale changes, extraction starts, or the connection restarts
- **THEN** a previous tare payload SHALL have no effect

### Requirement: Targeted shot feedback
When authorized, Decenza SHALL accept an explicit listed shot UUID, revision and request ID with enjoyment from 0 to 100 and/or notes up to 1024 UTF-8 bytes. It SHALL acknowledge the local result without notes, protect concurrent edits, and use existing metadata and upload rules.

#### Scenario: Narrow published history
- **WHEN** the user hides Recent brews and Last shot
- **THEN** Decenza SHALL clear the retained feedback targets and reject feedback until a published shot is eligible again

#### Scenario: Duplicate or stale edit
- **WHEN** a request is replayed or the saved feedback changed or disappeared
- **THEN** the request SHALL NOT overwrite history

#### Scenario: Local edit succeeds
- **WHEN** an authorized current request changes only enjoyment and external synchronization is unavailable
- **THEN** the rating SHALL be saved locally, notes preserved and local success reported

### Requirement: Broker edits reuse stored credentials
The app, web settings and authorized MCP writes SHALL allow valid changes to broker host, port, TLS and CA certificate without re-entering the stored password. The shared settings page SHALL warn when TLS is off. Backup imports without a password SHALL retain protection against redirecting saved credentials.

#### Scenario: Edit with a saved password
- **WHEN** an authorized user changes broker settings through the app, web or MCP
- **THEN** the saved password SHALL be retained and SHALL NOT appear in the settings snapshot

#### Scenario: Invalid CA
- **WHEN** an authorized writer submits an invalid nonempty CA certificate
- **THEN** the existing certificate SHALL remain unchanged
