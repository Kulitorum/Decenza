## ADDED Requirements

### Requirement: Profile metadata SHALL appear in exactly one structured block

The response SHALL carry a top-level `result.profile` block with `filename`,
`title`, `intent`, `steps`, `targetWeightG`, `targetTemperatureC`, and
`recommendedDoseG` (omitted when the profile has no recommended dose). It is the
single canonical source for profile metadata.

#### Scenario: Profile metadata lives only in result.profile

- **GIVEN** any successful `dialing_get_context` response
- **WHEN** the response is inspected
- **THEN** `result.profile` SHALL contain `filename`, `title`, `intent`, `steps`, `targetWeightG`, `targetTemperatureC` (all populated when the source profile has them)
- **AND** `result.currentProfile` SHALL NOT be present
- **AND** `result.shotAnalysis` SHALL NOT contain the substring `"Profile:"` (as a section/field label) or `"Profile intent:"` or `"## Profile Steps"`

## REMOVED Requirements

### Requirement: Profile metadata SHALL appear in exactly one structured block [PR 2 scope]

**Reason**: Replaced by "Profile metadata SHALL appear in exactly one structured block", the same requirement without its "History rendering hoists profile constants to one section header" scenario. That scenario described prose rendering of several historical shots, which no surface does any more. The name also loses a stale planning tag.

**Migration**: None. The surviving scenario is unchanged.

### Requirement: History renders one profile header

**Reason**: No surface renders several historical shots as prose any more. History reaches the AI as the structured `dialInSessions` block, whose session `context` already carries shared identity once, and the functions this requirement named no longer exist.

**Migration**: None. Shot history is read from `dialInSessions`.
