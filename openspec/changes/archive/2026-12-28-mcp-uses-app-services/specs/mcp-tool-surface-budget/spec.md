## MODIFIED Requirements

### Requirement: The tool surface SHALL stay inside a declared budget

The registered tool surface SHALL satisfy all of: at most 30 registered tools; every tool description at most 500 characters; every schema property description at most 120 characters; an estimated `tools/list` payload of at most 48 KB. The four limits SHALL be declared in one place so that changing them is a single edit.

#### Scenario: Budget is enforced before merge
- **WHEN** a pull request touching `src/**` is opened
- **THEN** a build-free check parses the tool registrations and fails the job if any of the four limits is exceeded
- **AND** the failure message names the offending tool and which limit it broke

#### Scenario: Adding a tool inside the budget passes
- **WHEN** a pull request adds a tool whose description is within the limit and which keeps the count at or under 30
- **THEN** the check passes
