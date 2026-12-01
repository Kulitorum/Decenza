# Spec Delta

## ADDED Requirements

### Requirement: Uploads carry the bean the shot shows
Every upload or update of a shot, to Visualizer and to Decent, SHALL be built from the one shot record the shot pages read, whose bean is the shot's bean values row. No upload path SHALL keep or read its own copy of a shot's bean. A shot with no bean SHALL be sent with no bean.

#### Scenario: Shot uploaded after its bag was renamed
- **WHEN** a shot pulled before a bag rename is uploaded afterwards
- **THEN** Visualizer and Decent both receive the name the shot shows, the name before the rename

#### Scenario: Visualizer bean repair sends what the shot shows
- **WHEN** a shot queued for Visualizer bean repair is repaired
- **THEN** the bean it sends is the bean the shot page shows

### Requirement: Editing a bag sends no shot
A bag edit SHALL NOT re-send any saved shot, since it never changes what a saved shot shows (`bean-values`). A shot's uploads SHALL change only when that shot is edited, by the existing shot-edit rules, or when the Bean Base unlink queues it for Visualizer bean repair, which works as today.

#### Scenario: Renaming a bag with uploaded shots
- **WHEN** the user renames a bag whose shots are on Visualizer and Decent
- **THEN** nothing is sent for those shots

