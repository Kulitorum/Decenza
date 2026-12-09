## ADDED Requirements

### Requirement: The grind detector SHALL diagnose a flow step pinned at its pressure limiter as too fine

Among the samples the flow-vs-goal arm analyses, the detector SHALL report a shot limiter-pinned when at least 5 were analysed and at least half have pressure within 0.5 bar of their flow step's pressure limit and flow more than 10% under goal. A limiter-pinned shot SHALL carry the grind issue badge, a "grind too fine" caution line, a too-fine grind direction and the grind-fine verdict. Without limits, no shot SHALL be limiter-pinned.

#### Scenario: Too-fine D-Flow shot under the flow threshold is flagged

- **GIVEN** a D-Flow shot whose pouring step targets 2.19 ml/s with an 8.5 bar limiter
- **AND** flow averaged 0.27 ml/s under goal while pressure stayed between 8.0 and 8.5 bar for most of the step
- **WHEN** the shot is analysed with its profile's limits
- **THEN** the grind issue badge SHALL be set
- **AND** the summary SHALL say the grind is too fine and the verdict SHALL be the grind-fine verdict

#### Scenario: Flow under goal with pressure below the limit is not limiter-pinned

- **GIVEN** a flow step with a 10 bar limiter in which flow ran 15% under goal at about 7 bar
- **WHEN** the shot is analysed
- **THEN** the shot SHALL NOT be limiter-pinned

#### Scenario: Briefly touching the limit is not limiter-pinned

- **GIVEN** a flow step in which pressure reached the limit for under half of the analysed samples
- **WHEN** the shot is analysed
- **THEN** the shot SHALL NOT be limiter-pinned

#### Scenario: No limits supplied leaves the result unchanged

- **GIVEN** any shot analysed without per-frame pressure limits
- **WHEN** the shot is analysed
- **THEN** every detector result SHALL equal what the detector produced before this arm existed

### Requirement: Analysis SHALL read each flow step's pressure limit from the shot's own saved profile

Every production path that analyses a stored or just-saved shot SHALL supply the pressure limit of each flow-controlled frame of the shot's saved profile, indexed by frame number, with no limit for pressure-controlled frames. The limits SHALL come from the profile saved with the shot, never from the currently loaded profile. A shot with no parseable saved profile SHALL be analysed with no limits.

#### Scenario: Save, load and history-summary paths agree

- **GIVEN** a shot whose saved profile has a flow step with a 10 bar limiter
- **WHEN** the shot is analysed at save, on load, and through the history summary path
- **THEN** all three SHALL supply the same per-frame limits and produce the same grind result

## MODIFIED Requirements

### Requirement: The grind badge SHALL project grind fields with the flow threshold from ShotAnalysis

`grindIssueDetected` SHALL be `d.grindHasData && (d.grindChokedPuck || d.grindYieldOvershoot || d.grindLimiterPinned || std::abs(d.grindFlowDeltaMlPerSec) > FLOW_DEVIATION_THRESHOLD)`. `FLOW_DEVIATION_THRESHOLD` SHALL be read from `ShotAnalysis::FLOW_DEVIATION_THRESHOLD`, never inlined.

#### Scenario: Flow delta within tolerance does not fire the grind badge

- **GIVEN** a shot with `grindHasData = true`, neither choke arm set, not limiter-pinned, and `|grindFlowDeltaMlPerSec| <= FLOW_DEVIATION_THRESHOLD`
- **WHEN** badge derivation runs
- **THEN** `grindIssueDetected` SHALL be `false`

#### Scenario: Limiter-pinned shot fires the grind badge within the flow tolerance

- **GIVEN** a shot with `grindHasData = true`, `grindLimiterPinned = true` and `|grindFlowDeltaMlPerSec| <= FLOW_DEVIATION_THRESHOLD`
- **WHEN** badge derivation runs
- **THEN** `grindIssueDetected` SHALL be `true`

### Requirement: Grind arm gates SHALL set hasData and verifiedClean

`GrindCheck::hasData` SHALL be true when `flowSamples >= 5` and either `pressurizedDuration >= 15.0 s` or the yield-shortfall arm fired. `GrindCheck::verifiedClean` SHALL be true only when `flowSamples >= 5`, `pressurizedDuration >= 15.0 s`, neither choke arm fired, the shot is not limiter-pinned, `|delta| <= FLOW_DEVIATION_THRESHOLD` and `yieldOvershoot` is false.

#### Scenario: Verified-clean requires the strong flow-arm gates

- **GIVEN** an espresso shot with `flowSamples >= 5` but `pressurizedDuration < 15 s` and no yield shortfall
- **WHEN** `analyzeShot` runs
- **THEN** `GrindCheck::hasData` SHALL be `false`
- **AND** `verifiedClean` SHALL be `false`

#### Scenario: A limiter-pinned shot is never verified clean

- **GIVEN** a shot that passes every verified-clean gate except that it is limiter-pinned
- **WHEN** `analyzeShot` runs
- **THEN** `verifiedClean` SHALL be `false`
