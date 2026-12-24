## ADDED Requirements

### Requirement: A flow change during a pour lasts for that pour
Changing the hot water flow while water is being dispensed SHALL apply to that pour only. It SHALL NOT change the vessel's saved flow, and the next pour SHALL use the vessel's saved flow however it is started.

#### Scenario: Next pour from the group head
- **WHEN** a user raises the flow of a 0.5 mL/s vessel to 2.0 mL/s during a pour, the pour ends, and the next pour is started from the group head
- **THEN** the next pour runs at 0.5 mL/s
- **AND** the vessel still shows 0.5 mL/s
