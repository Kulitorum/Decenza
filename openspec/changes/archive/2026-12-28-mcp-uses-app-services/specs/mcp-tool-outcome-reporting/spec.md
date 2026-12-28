## REMOVED Requirements

### Requirement: Inputs That Did Not Resolve Are Named
**Reason**: The tools were regrouped and answer differently.
**Migration**: See "A List With An Unreadable Entry Is Refused".

### Requirement: A No-Op Is Distinguishable From A Performed Operation
**Reason**: The tools were regrouped and answer differently.
**Migration**: See "A No-Op Reports The Resulting State".

## ADDED Requirements

### Requirement: A List With An Unreadable Entry Is Refused

A tool that accepts a list of identifiers SHALL refuse the call when any of them cannot be read, naming it, rather than answer for the rest.

#### Scenario: Some shot IDs do not resolve

- **WHEN** `shot` action=compare is given several shot ids and one does not resolve
- **THEN** the result is an `error` naming that shot, and nothing is compared

### Requirement: A No-Op Reports The Resulting State

When a tool is asked for an end state that already holds, its result SHALL report success and SHALL carry the state that resulted, so the caller can see it. A result carrying neither a success indicator nor an `error` SHALL NOT be used.

#### Scenario: Nothing to disconnect

- **WHEN** `mqtt` action=disconnect is called while MQTT is not connected
- **THEN** the result reports success and the broker connection's status
