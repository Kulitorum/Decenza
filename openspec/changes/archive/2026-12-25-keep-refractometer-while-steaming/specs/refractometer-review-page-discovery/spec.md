## MODIFIED Requirements

### Requirement: The hunt is scoped to the review page lifecycle

Continuous scanning SHALL end when the post-shot review page deactivates (another page is pushed on top, or the page is popped) or is destroyed. On deactivation a connected refractometer SHALL be disconnected, except while the Steam, Hot Water or Flush page covers the review, when it SHALL stay connected. Off the review page no scan or connect SHALL be started for the refractometer.

#### Scenario: Leaving the review page ends the hunt and disconnects the refractometer

- **WHEN** the hunt is active and the user navigates away from the post-shot review page
- **THEN** the in-progress scan (if any) completes and is not restarted by the hunt
- **AND** a connected refractometer is disconnected on page deactivation, not only on page destruction

#### Scenario: Steaming over the review keeps the refractometer connected

- **WHEN** the refractometer is connected and the Steam, Hot Water or Flush page covers the review
- **THEN** the hunt ends and the refractometer stays connected
- **AND** the review finds it still connected when the user returns

#### Scenario: Steaming without a connected refractometer does not scan

- **WHEN** no refractometer is connected and the Steam, Hot Water or Flush page covers the review
- **THEN** no new scan or connect is started for it until the review page is on top again

#### Scenario: A covering operation gives way to another page

- **WHEN** a review is covered by the Steam, Hot Water or Flush page and any other page replaces or covers that one
- **THEN** a connected refractometer is disconnected

#### Scenario: No refractometer connect attempts off the review page

- **WHEN** the post-shot review page is not active, a refractometer address is saved, and the refractometer is not connected
- **THEN** the app-wide reconnect tick performs no scan or connect attempt for the refractometer and stops until the review page reopens
- **AND** the scale's own reconnect continues unaffected

#### Scenario: Refractometer drops while the page is open

- **WHEN** a connected refractometer disconnects while the post-shot review page remains active
- **THEN** the hunt re-kicks the scan chain immediately, since a connected link leaves no in-flight scan for the scan-finished continuation to chain from
- **AND** from that scan's finished event onward, the hunt keeps scanning continuously until reconnection or page exit
