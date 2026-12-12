# Privacy Policy for Decenza

**Last updated: December 2026**

## Overview

Decenza is an open-source application for controlling Decent Espresso DE1 machines. We are committed to protecting your privacy and to being transparent about every network connection the app can make.

## Data Collection

The app runs on your device and stores your settings, shot history, and preferences locally. It does not send data to us automatically for the core espresso-machine functionality.

Decenza can send location information automatically. The **Shot Map** is **on by default** and can be turned off in Settings → Machine. Weather can fetch forecasts independently when a location is available. The sections below describe the data each feature sends.

## Network Connections

The following is a complete list of the servers Decenza can contact and why:

- **Your DE1 espresso machine** and **Bluetooth scale** — local Bluetooth only; no internet.

- **Shot Map** (`api.decenza.coffee`) — **on by default.** Turn it off in **Settings → Machine**. When a shot finishes and location is available, Decenza sends approximate coordinates (rounded to about 11 km / 7 miles), city, country code if available, profile name, machine model, app name and version, and the event timestamp. The map does not require an account.

- **Location and city lookup** (`nominatim.openstreetmap.org`) — When Shot Map is on, Decenza rounds device coordinates to two decimal places (about 1.1 km or 0.7 miles between grid points north to south) before sending them to OpenStreetMap’s Nominatim service to find your city and country. If you enter a city, Decenza sends the city name to Nominatim and saves the returned coordinates and country on your device. Turning Shot Map off stops both kinds of lookup. Device location remains subject to system permissions.

- **Weather** (`open-meteo.com`, `api.weather.gov` / NWS, `api.met.no` / MET Norway) — Decenza can automatically fetch forecasts even when Shot Map is off and the Weather widget is hidden. It sends coordinates from a saved city or device location, rounded to one decimal place, to a weather provider. If the country is unknown, Decenza uses Open-Meteo.

- **Automatic update check** (`api.github.com`) — **optional, off by default.** When enabled, the app periodically GETs the public GitHub releases list for this repository to see whether a newer version exists. This is a plain read of public release metadata; no personal data is sent.

- **Crash reporter** (`api.decenza.coffee/v1/crash-report`) — **user-submitted only.** If the app crashes, you may choose to submit a crash report (log tail plus any notes you type). It is sent to decenza.coffee, which files a GitHub issue. Nothing is sent unless you press submit.

- **Visualizer.coffee** (optional) — if you enable shot uploads, your shot data, metadata, and approximate location (if location is enabled) are sent to visualizer.coffee. See their privacy policy at https://visualizer.coffee.

- **AI analysis** (optional) — if you enable AI shot analysis, shot data is sent to the AI provider you configure (OpenAI, Anthropic, Google, OpenRouter, or a local/Ollama endpoint) using your own API key. Data handling is governed by your chosen provider's policy.

- **Translations** (`api.decenza.coffee`) — if you download an additional UI language, the language list and language file are fetched from decenza.coffee.

- **Remote control relay** (`wss://ws.decenza.coffee`) — if you enable remote access, the app opens a websocket to a relay server so you can control the machine from another device. Only active when enabled.

- **DE1 firmware & screensaver downloads** — firmware images and optional screensaver videos are downloaded from their respective sources when you use those features.

## Local Web Server (LAN)

Decenza can run an optional on-device web server so you can view/edit settings from a browser on your local network. The settings page never returns your stored secret values (API keys, Visualizer/MQTT credentials): configured secrets are shown redacted, and a saved value is only overwritten when you type a new one. Settings backups taken over this web server exclude those secret values as well (API keys plus Visualizer/MQTT usernames and passwords).

## Permissions

- **Bluetooth** — communicate with your DE1 machine and Bluetooth scales.
- **Location** — Some devices require location permission for Bluetooth scanning. Decenza can also use device location for Weather and, when enabled, Shot Map. Turning off Shot Map still allows Weather to use location.
- **Internet** — used for the optional network features listed above.

## Data Storage

All settings, shot history, and preferences are stored locally on your device. No data is transmitted to us or any third party except through the optional features described above.

## Open Source

Decenza is open source. You can review the complete source code at:
https://github.com/Kulitorum/Decenza

## Contact

For questions about this privacy policy, please open an issue on GitHub:
https://github.com/Kulitorum/Decenza/issues

## Changes

Any changes to this privacy policy will be posted in this file and in the app's repository.
