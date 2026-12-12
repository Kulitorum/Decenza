## ADDED Requirements

### Requirement: Verify background first uploads

A bulk first upload SHALL skip ambiguous local start seconds and SHALL NOT update a shot that became linked after selection. Visualizer SHALL check the account history on each run and restart, skip potential matches and unverifiable dates, and report skips or failure. A time match alone SHALL NOT establish a link.

#### Scenario: Reconstructed DE1 shot

- **WHEN** an unlinked shot starts less than five seconds from a listed Visualizer shot
- **THEN** the run skips it without uploading or linking it

#### Scenario: Unreadable history

- **WHEN** a required Visualizer list page fails or is incomplete
- **THEN** the run ends without uploading and reports the failure

#### Scenario: Late link

- **WHEN** a first upload to either account becomes linked while waiting in a batch
- **THEN** the batch sends neither a first upload nor a replacement for it
