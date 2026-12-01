# Spec Delta

## MODIFIED Requirements

### Requirement: The link is always correctable — replace, clear, or fix historical shots

Because users forget to update the bean when opening a new bag, the Bean Base link MUST never be a one-way door. The search input SHALL remain visible and usable while linked (not collapsed into a static badge), and editing a historical shot SHALL allow re-linking or unlinking by pointing the shot at a bag with the chosen link (`bean-values`).

#### Scenario: Replacing a wrong link in place
- **WHEN** a bean is linked and the user types a new query into the search input
- **THEN** the existing link is cleared and the dropdown reopens with results for the new query
- **AND** picking a new entry applies it exactly as a first-time link would

#### Scenario: Fixing a historical shot that carried the wrong bean
- **WHEN** the user opens a past shot in edit mode and uses the search bar to link a different Bean Base entry (or unlink)
- **THEN** the edited shot records a values row carrying the chosen entry (or none), found or created like any shot re-point, and shows that bag's bean
- **AND** the change affects only that shot — the current DYE session state and other shots are untouched
- **AND** a subsequent Visualizer re-upload of that shot carries the corrected bean data

### Requirement: Cached bean attributes are user-visible on all bean surfaces

The cached bean attributes (image, origin, region, farm, producer, variety, process, elevation, bean type, quality score, place of purchase, tasting tags, tasting notes, harvest, product link) SHALL be viewable by the user — not just consumed by upload and advisor plumbing — via a shared details component mounted on the Beans page, the post-shot review page, and the shot history/detail page. This applies to canonical-supplied and user-entered values alike (per `bag-detail-editing`).

#### Scenario: Viewing details for the current bean
- **WHEN** the active bean carries bean details (canonical or user-entered) and the user opens the Beans page
- **THEN** a compact details row (bag image thumbnail + origin · variety · process summary) is shown in the Bean section
- **AND** tapping it opens a details popup rendering all stored attributes plus a "View at roaster" link when a URL exists

#### Scenario: Viewing details on a past shot
- **WHEN** the user opens the post-shot review page or a shot from history whose bean values carry non-empty bean details
- **THEN** the same details affordance is shown next to that shot's bean information
- **AND** the popup is fed from the shot's own bean values, not the live DYE state — a historical shot shows the bean it was actually pulled with

#### Scenario: Empty blobs and legacy shots have zero footprint
- **WHEN** the blob is empty (no canonical link AND no user-entered details, or a shot saved before this feature)
- **THEN** no details row, image, or popup affordance is rendered — the page looks exactly as it does today
- **AND** an unlinked bag WITH user-entered details renders the details row/popup like any linked bag

