# Proposal

## Why

DiFluid R2 and RS Extract owners can update firmware only from DiFluid's CoffeeOS app, so a Decenza user has to install a second app just to stay current. Both devices update themselves over WiFi once told which network to join and where the firmware is, so Decenza can start the update the same way it starts an HDS update. Two parts of the protocol are decoded but not yet seen on hardware, so the first run must record what they actually do.

## What Changes

- Check DiFluid's cloud for a newer firmware for the connected R2 or RS, on connect and on the shared hourly update timer, as the HDS check does. The cloud answers only a signed-in DiFluid account, so the owner signs in from the dialog. Decenza keeps the 30-day access token and, if the owner asks it to remember the sign-in, the email and password, so it can renew the token without asking.
- Until then the refractometer row shows **Check**, which opens the dialog at the sign-in step.
- Show an **Update** button on the Connections page refractometer row only when a newer firmware is available.
- Pressing it opens a dialog that shows the installed and new versions and DiFluid's release notes, and asks for a 2.4 GHz WiFi network name and password.
- Starting the update runs DiFluid's level-2 key handshake with their cloud (it receives the device's model, serial and MAC), sends the WiFi details and firmware URL to the device, then follows its connection state until it reports that the update has begun or why it could not.
- WiFi only. The BLE chunked transfer is not supported.
- One shared update path for both models: the cloud client, the handshake, the WiFi start and state polling, the dialog and the Connections wiring. Each driver supplies only its identity and its encrypted channel. An R2 without the encrypted FF01 channel is not offered an update.
- The first runs record, without secrets, every cloud response and device reply the protocol notes mark unverified, so one attempt settles them.
- Debug builds can report an older installed version to the cloud, so the whole flow can be exercised on a device that is already up to date.

## Capabilities

### New Capabilities
- `refractometer-firmware-update`: finding, offering and starting a WiFi firmware update for a connected DiFluid R2 or RS, including the cloud key handshake, what is reported to the user, and what is recorded for diagnosis.

### Modified Capabilities
- `settings-ui`: adds the conditional refractometer **Update** action and its WiFi details dialog on the Connections page, beside the existing HDS one.

## Impact

- **New code:** a shared DiFluid firmware update controller (cloud client and state) and an update session (handshake, WiFi start, state polling) over `DiFluidFrame::Channel`.
- **Changed code:**
  - `difluidframe` gains key-level-2 encode/decode and the OTA command table.
  - `DiFluidR2` and `DiFluidRS` expose identity and their channel to the session.
  - `RefractometerDevice` gains firmware version and update support.
  - The Connections service source and `.rep` publish the update state and two operations.
  - `SettingsConnectionsTab.qml` gains the button and dialog.
  - `MainController` wiring.
- **External dependency:** DiFluid's cloud at `cloud-gateway-os.digitizefluid.com` (`/user/user/login`, `/system/device/tool/version`, `/random`, `/bleKey`), contacted only while a DiFluid refractometer is connected. Every request but the sign-in carries the account's token.
- **Privacy:** the DiFluid email and password go only to DiFluid's sign-in. They are stored only when the owner leaves **Remember my DiFluid sign-in** on, in the same settings store as the Visualizer password. The device's model and firmware version go to DiFluid on each check. Its serial and MAC go only when the user starts an update. The WiFi password goes only to the device, never to the cloud or the logs.
- **Docs:** wiki manual entry for the Update button; `docs/CLAUDE_MD` refractometer notes for the protocol.
