# Spec Delta

## MODIFIED Requirements

### Requirement: Remote web route reaches only the web interface
The web route SHALL forward only the web interface entry and assets, the authentication routes, the session and API routes the web interface uses, and the Pocket status, wake and sleep endpoints. The Pocket endpoints SHALL be subject to the same admission and authenticator rules as the web interface. Device-migration endpoints, `/legacy/` HTML and the local `/mcp` endpoint SHALL NOT be reachable through it.

#### Scenario: Migration endpoint over the public host
- **WHEN** an admitted browser requests a device-migration endpoint over the public host
- **THEN** the request returns `404`

#### Scenario: Legacy HTML over the public host
- **WHEN** an admitted browser requests a `/legacy/` page over the public host
- **THEN** the request returns `404`

#### Scenario: Pocket status over the public host
- **WHEN** an admitted Pocket requests the Pocket status endpoint over the public host
- **THEN** it receives the machine status

#### Scenario: Pocket endpoint without admission
- **WHEN** a request without a valid web token or web session calls a Pocket endpoint over the public host
- **THEN** the connection is closed with no bytes written

#### Scenario: Pocket endpoint with authenticator required
- **WHEN** "Require authenticator code" is on and an admitted Pocket without a signed-in session calls a Pocket endpoint
- **THEN** the request is refused as unauthenticated
