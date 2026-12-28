## MODIFIED Requirements

### Requirement: The shot page steps between shots from a list

When opened from a list of shots, the shot page SHALL let the user step to the newer and older shot in that list by swiping the graph and by Newer/Older buttons, and SHALL show the position in the list. Pending edits SHALL be saved before the step. The undo history SHALL belong to the shot it was made on. When stepping away from the latest shot, any eligible carry-forward SHALL be confirmed before the step under `shot-review-carry-forward`.

#### Scenario: Swiping to the older shot after an edit

- **GIVEN** the user opened a shot from Shot History and changed its rating
- **WHEN** the user swipes to the older shot
- **THEN** the rating change is saved to the first shot
- **AND** the page shows the older shot with nothing to undo

#### Scenario: Stepping away with an eligible correction

- **GIVEN** the latest shot has an eligible corrected dose and the next setup still matches its baseline
- **WHEN** the user steps to an older shot
- **THEN** the shot is saved and the carry-forward offer appears before the step
- **AND** either choice completes the step after its requested action

#### Scenario: Opened without a list

- **WHEN** the page is opened for one shot only
- **THEN** no Newer/Older control is shown

#### Scenario: Automatic review after brewing
- **WHEN** the saved shot has a bag and no list was supplied
- **THEN** automatic review SHALL offer the same stepping controls for shots of that exact bag, newest first, when the list includes the reviewed shot and another shot
- **AND** a missing bag or failed lookup leaves the single shot usable

#### Scenario: Correcting the reviewed shot's bag
- **WHEN** the shot's bag changes during automatic review, including after a step
- **THEN** the page SHALL discard the previous bag's list and ignore its pending replies
- **AND** it SHALL load neighbors for the corrected bag if present
- **AND** a review opened with an explicit History list SHALL retain that list
