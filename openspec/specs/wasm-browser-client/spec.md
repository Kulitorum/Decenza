# wasm-browser-client Specification

## Purpose
Provides the Decenza WebAssembly interface at the root route for remote computers, phones, and tablets, while retaining `/wasm/` as an alias and the existing HTML implementation beneath `/legacy/` during validation.

## Requirements

### Requirement: Complete application QML coverage
The Wasm interface SHALL cover all native app QML workflows: shell, pages, settings, dialogs, controls, overlays, layout widgets, screensavers and simulator UI, including supporting scripts/assets. Both targets SHALL use the same presentation files with full look, feel and action parity. Only necessary platform adapters/bootstrap may differ. Browser Quit SHALL remain ignored as specified separately.

#### Scenario: A rarely used widget opens a dependent screen
- **WHEN** a user selects any supported saved-layout widget, gesture or custom action in Wasm
- **THEN** its existing shared destination, controls, dialogs and actions are reachable
- **AND** it does not silently do nothing or substitute a limited browser-only page

#### Scenario: A new app QML file is introduced
- **WHEN** application QML or its supporting scripts are added, removed or renamed
- **THEN** the change's file inventory and implementation/validation ownership are reconciled
- **AND** an unassigned file prevents full-parity acceptance

#### Scenario: An included page has an unavailable action
- **WHEN** a QML file compiles in Wasm but one of its actions, dependent dialogs or routes is unavailable
- **THEN** that workflow remains incomplete in the parity inventory
- **AND** build inclusion is reported separately from validated functionality

### Requirement: Explicit accounting for platform dependencies
Host-only producers SHALL remain tracked in the coverage inventory without excluding their user-facing consumers. Browser capability limitations SHALL require an explicit maintainer decision before a feature is omitted or counted as accepted. Inert controls or copied browser replacements SHALL NOT satisfy parity.

#### Scenario: A platform dependency prevents parity
- **WHEN** a native UI capability cannot be supported by the browser through a host or platform adapter
- **THEN** the exact limitation and affected inventory rows are recorded for a maintainer decision
- **AND** the feature is not silently excluded or counted as complete

### Requirement: Root Wasm entry and legacy HTML namespace
The Wasm app SHALL be served at `/` and `/wasm/`. The legacy HTML interface, its namespace and page bookmark aliases SHALL no longer be served. Authentication, device migration and independently used API and file contracts SHALL remain compatible; endpoints used only by the removed interface SHALL be removed.

#### Scenario: Open the root entry
- **WHEN** a user opens `/` or `/wasm/`
- **THEN** the same Wasm application opens

#### Scenario: Open the legacy index bookmark
- **WHEN** a user opens `/index.html` or `/legacy/`
- **THEN** the server returns 404 without redirecting to the removed interface

#### Scenario: Open a legacy HTML bookmark
- **WHEN** a user opens an old HTML page bookmark such as `/beans`, `/recipes`, `/equipment` or `/shot/<id>`
- **THEN** the server returns 404 without redirecting to the removed interface

#### Scenario: Preserve API and file endpoints
- **WHEN** an existing client calls an independently used API or file endpoint
- **THEN** its existing contract remains available independently of the removed pages

### Requirement: Remote browser access
The browser interface SHALL load from a reachable Decenza host URL on another machine without installing Decenza on the client. It SHALL obtain machine state and stored data from that host and send user actions to that host. It SHALL work without client Bluetooth or USB access and without a public internet connection when the host is reachable on the local network.

#### Scenario: Remote phone controls a connected host
- **WHEN** a phone on the local network opens the URL of a Decenza tablet connected to the DE1
- **THEN** it displays that host's data and sends supported actions to that host
- **AND** the phone needs no connection to the DE1 or scale and no native Decenza installation

#### Scenario: Internet is unavailable
- **WHEN** the client and host can communicate locally but the internet is unavailable
- **THEN** the interface and local workflows load using assets served by the host
- **AND** internet-dependent integrations report their own unavailability without preventing local use

### Requirement: Trusted transport for remote access
The native web/API/MCP listener SHALL use HTTPS, independently of optional authenticator login, with no HTTPS setting. Plain HTTP requests SHALL redirect to HTTPS on the same port while preserving their method, path, and query; the MCP endpoint `/mcp` SHALL also answer plain HTTP. The remote Wasm interface, its APIs, and live updates SHALL use a browser-trusted HTTPS origin, validated normally.

#### Scenario: Open the remote interface securely
- **WHEN** a remote browser opens the Wasm interface on a configured trusted HTTPS host
- **THEN** the browser loads its assets, API requests, and live updates through that HTTPS origin
- **AND** it validates the host certificate normally

#### Scenario: Run a local development build
- **WHEN** a developer opens an HTTP address on the native listener during development
- **THEN** the listener redirects to the corresponding HTTPS address
- **AND** disabling authenticator login does not disable HTTPS
- **AND** local certificate approval is not treated as proof of automatic trusted-certificate provisioning

#### Scenario: Connect an MCP client over plain HTTP
- **WHEN** an MCP client sends a plain HTTP request to `/mcp` on the native listener
- **THEN** the listener answers it without redirecting, so a certificate-verifying client needs no trust setup for the self-signed certificate
- **AND** a plain HTTP request for `/mcp/setup` or any other page still redirects to HTTPS

### Requirement: Browser and mobile usability
The interface SHALL support current stable desktop Chrome, Edge, Firefox, and Safari, Android Chrome, and iPhone/iPad Safari. Existing web workflows SHALL remain usable with keyboard/mouse and touch, in phone and tablet portrait and landscape layouts. Controls SHALL expose accessible names, roles, and actions.

#### Scenario: Phone editing with the software keyboard
- **WHEN** a user edits a recipe on a phone in portrait orientation
- **THEN** fields, validation messages, and Save remain reachable while the keyboard is visible
- **AND** rotating the device preserves the edit and leaves navigation usable

#### Scenario: Keyboard and screen reader access
- **WHEN** a user navigates the management workflow using keyboard or a supported screen reader
- **THEN** navigation, fields, actions, and errors are identifiable and operable
- **AND** focus is restored meaningfully after a dialog closes

### Requirement: Wasm workflow parity
Each workflow exposed by the Wasm interface SHALL preserve the fields, actions, searches, imports, exports, errors, and recovery paths recorded for that workflow in the web inventory. Shared native/Wasm screens SHALL expose consistent domain behavior. A feature absent from the native screen SHALL remain reachable in the Wasm interface when that workflow is included.

#### Scenario: Web-specific editor features
- **WHEN** a layout or theme workflow is implemented in Wasm
- **THEN** its existing browser-only editing and preview features remain available
- **AND** Wasm parity is not accepted solely because the native screen has been reproduced

#### Scenario: Round-trip a file
- **WHEN** a user exports data and imports it through the Wasm interface
- **THEN** the browser offers the download and file-selection workflows
- **AND** the host applies the same validation and persistence rules as before

### Requirement: Inline browser screensaver video
Screensaver video SHALL request inline playback on iOS browsers so the shared QML wake surface remains usable rather than opening a separate fullscreen video player.

#### Scenario: Wake during iOS browser video playback
- **WHEN** screensaver video plays in an iOS browser
- **THEN** playback stays within the application surface
- **AND** tapping that surface requests the shared host/machine wake without closing a separate player

### Requirement: Local browser fullscreen control
The shared app header SHALL offer browser-local fullscreen entry/exit without a saved setting. It SHALL follow actual browser state, request landscape locking where supported, and unlock on exit. Unsupported browsers SHALL show Home Screen guidance. Home Screen mode SHALL use the Decenza icon and respect display safe areas. Fullscreen SHALL NOT change the host display or machine state.

#### Scenario: Enter and leave fullscreen
- **WHEN** a user activates fullscreen in a supporting browser
- **THEN** Decenza requests fullscreen for its application surface and offers Exit after entry
- **AND** exiting through browser controls updates the shared control without changing the host display

#### Scenario: iPhone lacks programmatic fullscreen
- **WHEN** an iPhone browser does not support fullscreen for the application surface
- **THEN** the header control explains Safari's Add to Home Screen / Open as Web App path and device rotation
- **AND** the interface does not claim it can force fullscreen or landscape orientation
- **AND** Home Screen mode uses the existing Decenza icon and keeps controls inside display safe areas

### Requirement: Stable navigation and external contracts
`/` and `/wasm/` SHALL open the same app. Browser Back, Forward, and reload SHALL preserve internal navigation and draft guards. Independently used REST, MCP, MQTT, relay and file-transfer contracts SHALL remain compatible.

#### Scenario: Open an existing saved shot link
- **WHEN** a client requests the legacy shot JSON or profile download for a saved shot
- **THEN** the server returns 404

#### Scenario: Leave Home with browser Back
- **WHEN** the user presses browser Back from Wasm Home and a previous website exists
- **THEN** the browser returns to that website
- **AND** Decenza's own Back action at Home remains a no-op

#### Scenario: Reload a Wasm deep link
- **WHEN** a user reloads a supported deep link inside `/wasm/`
- **THEN** the Wasm interface restores that route and its record/query context
- **AND** file and API requests continue to return their existing responses

#### Scenario: Existing restock link retains context
- **WHEN** a user follows an old `/beans?restock=<bag>&recipe=<id>` page link
- **THEN** the server returns 404 without redirecting to the removed interface

### Requirement: Recoverable delivery and rollout
The Wasm interface SHALL report loading progress and actionable loading or compatibility failures. Authentication and independently used API and file routes SHALL remain available independently of the Wasm runtime.

#### Scenario: Wasm application fails to load
- **WHEN** a browser cannot initialize the Wasm application
- **THEN** a lightweight page offers the failure reason and retry
- **AND** it does not offer the removed HTML interface

#### Scenario: Wasm bundle is unavailable
- **WHEN** the Wasm bundle is disabled, missing or incompatible
- **THEN** the failure is reported and stored data remains intact
- **AND** authentication and independently used file routes do not require the Wasm runtime

### Requirement: Compatible application and host versions
The Wasm client and native host SHALL ship together. The browser SHALL use only its serving app origin and require an exact package identity before accepting live state or enabling mutations. Missing identity or required features SHALL fail explicitly, without older-host compatibility. Stale cached assets SHALL require a matching reload or report an actionable error.

#### Scenario: Mismatched or incomplete package
- **WHEN** a session reports a missing or different package identity, or lacks a required packaged feature
- **THEN** the client rejects the session and keeps reads and mutations disabled
- **AND** it reports that the packaged interface must be reloaded

#### Scenario: Old browser tab meets a new host
- **WHEN** an existing tab reconnects after the host updates to an incompatible protocol version
- **THEN** editing and machine commands remain disabled
- **AND** the user can reload a matching client without losing an unsent edit without warning

### Requirement: Static asset caching
Static JavaScript and Wasm assets SHALL use URLs derived from the packaged artifact hashes and private immutable HTTP caching. Changed build output SHALL select a new URL even when the source/package identity is unchanged. Entry documents and session state SHALL remain uncached, and caching SHALL NOT weaken the exact-package or current-host session checks. A cold launch still initializes the Qt runtime.

#### Scenario: Reopen the same installed package
- **WHEN** a browser opens Decenza again and retains its static assets
- **THEN** the fresh entry selects the same cacheable asset URLs
- **AND** the client refreshes its host session before enabling mutations

#### Scenario: Open after a host update
- **WHEN** the native application package changes
- **THEN** the fresh entry selects new asset URLs
- **AND** an old cached client cannot use the updated host through an incompatible session

#### Scenario: Rebuild unchanged source with different build settings
- **WHEN** a toolchain or optimization change produces different bundled asset bytes without changing the source/package identity
- **THEN** the fresh entry selects new cacheable asset URLs for those bytes

### Requirement: Host authentication remains effective
The Wasm interface SHALL honor the host's configured web authentication, session expiry, and cross-site request protections. Loading browser assets SHALL NOT expose protected data or reusable integration credentials. New state subscriptions and commands SHALL enforce the same access policy as their HTTP counterparts.

#### Scenario: Session expires during editing
- **WHEN** the host expires the user's authenticated session
- **THEN** protected reads, subscriptions, and mutations cease to be authorized
- **AND** the interface requests authentication and reports unsent changes rather than silently discarding or submitting them

#### Scenario: Unrelated website attempts a connection
- **WHEN** an unrelated origin attempts a protected state subscription or command
- **THEN** the host rejects it under the existing web access policy

### Requirement: Compressed static asset delivery
The host SHALL serve each large static client asset Brotli-compressed to browsers that accept Brotli, and uncompressed otherwise; Brotli SHALL be the only packaged compressed encoding. The Brotli copy SHALL be verified against its packaged size and hash before it is served, and a copy that fails verification SHALL be reported as an integrity failure, never substituted. Encoding SHALL NOT change an asset's URL, caching or package-identity checks.

#### Scenario: Browser accepts Brotli
- **WHEN** a browser requests a client asset and accepts Brotli
- **THEN** the host responds with the verified Brotli body, declares the Brotli content encoding, and varies the response on accepted encodings

#### Scenario: Browser does not accept Brotli
- **WHEN** a browser requests a client asset without accepting Brotli
- **THEN** the host responds with the verified uncompressed body

#### Scenario: Brotli copy fails verification
- **WHEN** the packaged Brotli copy does not match its recorded size or hash
- **THEN** the host does not serve it
- **AND** the request fails with an integrity error instead of silently substituting the uncompressed body

#### Scenario: Release package lacks Brotli copies
- **WHEN** a release bundle is packaged without a Brotli copy of the Wasm runtime
- **THEN** packaging fails rather than shipping a release that only offers the larger encoding

### Requirement: On-demand image resources
Emoji and screensaver map images SHALL NOT be part of the client's initial download. The browser SHALL fetch each image from the serving host the first time a screen displays it, at a URL derived from the content of its image set, with private immutable caching. A host update that leaves a set unchanged SHALL keep its URLs, so cached images are reused. These requests SHALL follow the same access rules as other client assets.

#### Scenario: First screen with emoji
- **WHEN** the client shows a screen containing emoji for the first time
- **THEN** only the emoji images that screen displays are requested
- **AND** the screen is usable before those images arrive

#### Scenario: Host update without emoji changes
- **WHEN** the host is updated and the emoji set is unchanged
- **THEN** the updated client requests emoji at the same URLs and the browser reuses its cached images

#### Scenario: Image request is refused or fails
- **WHEN** an emoji image cannot be fetched
- **THEN** that image is left blank and the rest of the screen keeps working
- **AND** the emoji is not handed to the browser or platform text renderer as a colour glyph

#### Scenario: Remote access session
- **WHEN** an admitted remote browser displays emoji
- **THEN** the images load through the remote route without additional admission
- **AND** a browser that has not been admitted cannot fetch them

### Requirement: Emoji availability decided without a download
The client SHALL know which emoji have a bundled image without fetching any image. An emoji with no bundled image SHALL be removed from displayed text immediately, exactly as in the native app, and an emoji with a bundled image SHALL be shown once its image arrives.

#### Scenario: Emoji newer than the bundled set
- **WHEN** text contains an emoji for which the bundled set has no image
- **THEN** the client removes it from the displayed text without making a request

#### Scenario: Native app is unchanged
- **WHEN** the native app displays the same text
- **THEN** it resolves emoji from its own bundled images, with the same emoji shown or removed as in the browser

### Requirement: Client-retained runtime
The browser client SHALL keep the downloaded Wasm runtime in script-managed browser storage, keyed by its content-versioned URL, and SHALL start from that copy on later visits without downloading it again. When storage is unavailable, full, or holds a copy that fails to compile, the client SHALL download the runtime as it would without storage, and SHALL NOT fail to start because of storage. Copies for other runtime versions SHALL be removed once the current one is stored.

#### Scenario: Repeat visit on iOS Safari
- **WHEN** a user opens the interface again on a browser that already stored the current runtime
- **THEN** the runtime is not requested from the host
- **AND** the interface starts from the stored copy

#### Scenario: Host update
- **WHEN** the host has been updated since the runtime was stored
- **THEN** the client downloads the new runtime from its new URL, stores it, and removes the old copy

#### Scenario: Storage cannot be used
- **WHEN** browser storage is unavailable, refuses the write, or returns a copy that does not compile
- **THEN** the client starts from a normal download
- **AND** a stored copy that did not compile is discarded

### Requirement: Quick taps all count

In the web client, repeated taps on a number box or on a live -/+ button SHALL each count, however long the host takes to answer. A number box SHALL keep showing the user's number while a save is in progress and SHALL then save only the latest one. If the host refuses the last save, or reports a different value, the box SHALL show the host's value. A number waiting to be saved SHALL NOT be written to a different item the box has since moved to.

#### Scenario: Four taps on a box

- **WHEN** the user taps + four times on the steam Duration box before the host has answered the first
- **THEN** the duration ends four steps higher, on screen and on the host

#### Scenario: Live buttons

- **GIVEN** a shot, steam, flush or hot water is running
- **WHEN** the user taps a live -/+ button three times quickly
- **THEN** the target moves three steps

#### Scenario: Refused save

- **WHEN** the host refuses the last number
- **THEN** the box returns to the host's value and the page reports the failure

#### Scenario: Stop with a step in flight

- **WHEN** the user presses Stop before an earlier step has been answered
- **THEN** the stop is sent at once
