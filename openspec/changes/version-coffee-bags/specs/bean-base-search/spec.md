# Spec Delta

## MODIFIED Requirements

### Requirement: The link is always correctable — replace, clear, or fix historical shots

Because users forget to update the bean when opening a new bag, the Bean Base link MUST never be a one-way door. The search input SHALL remain visible and usable while linked (not collapsed into a static badge), and editing a historical shot SHALL allow re-linking or unlinking by pointing the shot at a bag with the chosen link (`bag-versioning`).

#### Scenario: Replacing a wrong link in place
- **WHEN** a bean is linked and the user types a new query into the search input
- **THEN** the existing link is cleared and the dropdown reopens with results for the new query
- **AND** picking a new entry applies it exactly as a first-time link would

#### Scenario: Fixing a historical shot that carried the wrong bean
- **WHEN** the user opens a past shot in edit mode and uses the search bar to link a different Bean Base entry (or unlink)
- **THEN** the edited shot links a bag carrying the chosen entry (or none), found or created like any shot re-point, and shows that bag's bean
- **AND** the change affects only that shot — the current DYE session state and other shots are untouched
- **AND** a subsequent Visualizer re-upload of that shot carries the corrected bean data
