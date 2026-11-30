# Spec Delta

## ADDED Requirements

### Requirement: Uploads carry the bean the shot shows
Every upload or update of a shot, to Visualizer and to Decent, SHALL be built from the one shot record the shot pages read, whose bean is the bag version the shot links. Both destinations therefore receive the same bag; each sends the fields its server accepts. No upload path SHALL keep or read its own copy of a shot's bean. A shot with no bag SHALL be sent with no bean.

#### Scenario: Shot uploaded after its bag was renamed
- **WHEN** a shot pulled before a bag rename is uploaded afterwards
- **THEN** Visualizer and Decent both receive the name the shot shows, which is the name before the rename

#### Scenario: Visualizer bean repair sends what the shot shows
- **WHEN** a shot queued for Visualizer bean repair is repaired
- **THEN** the bean it sends is the bean the shot page shows

#### Scenario: Both destinations agree
- **WHEN** a shot is uploaded to Visualizer and to Decent
- **THEN** the roaster, coffee, roast date and roast level each receives are identical and equal to what the shot page shows

### Requirement: A bag edit that changes what shots show updates them
A bag edit made in place on a bag with uploaded shots (filling in a blank field, or the Bean Base unlink) SHALL count as an edit of each of those shots, handled exactly as any shot edit: each destination holding a shot SHALL be sent an update when automatic update is on, and a shot whose update is not taken SHALL stay pending and be offered by Upload missing shots. An edit that creates a version changes no shot and SHALL send none.

#### Scenario: Adding a roast date to a bag with uploaded shots
- **WHEN** the user fills in a missing roast date on a bag whose shots are on Visualizer and Decent, with automatic update on
- **THEN** each of those shots is sent as an update to both destinations

#### Scenario: Decent keeps its earlier copy
- **WHEN** Decent answers such an update by keeping its earlier copy
- **THEN** the shot stays replace-pending for Decent and is offered by Upload missing shots, as for any edited shot
