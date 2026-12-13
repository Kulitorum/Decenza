## MODIFIED Requirements

### Requirement: MCP puck-prep fields SHALL follow the data conventions
Puck-prep fields exposed over MCP SHALL follow the project MCP conventions: boolean
flags with self-describing names (`wdt`, `shaker`, `leveler`, `piercing`,
`puckScreen`, `paperFilter`, `topPaperFilter`, `rdt`) and a human-readable
`distribution` string rather than a numeric code.

#### Scenario: Puck-prep fields are LLM-legible
- **WHEN** the MCP dialing context emits the puck-prep sub-object
- **THEN** the flags SHALL be booleans and `distribution` SHALL be a readable string
