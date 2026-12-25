## MODIFIED Requirements

### Requirement: Refractometer readings only populate the active shot review page

Refractometer TDS readings (received via the BLE `tdsChanged` signal) SHALL populate shot review fields only when the PostShotReviewPage is the active page in the QML navigation stack, or is covered by the Steam, Hot Water or Flush page. Otherwise the system SHALL silently drop any incoming `tdsChanged` signal without modifying `Settings.dyeDrinkTds`, `Settings.dyeDrinkEy`, any shot record, or any other persisted state.

#### Scenario: Reading arrives while review page is active

- **WHEN** the PostShotReviewPage is the top of the navigation stack
- **AND** the DiFluid R2 emits a valid `tdsChanged` signal (value in plausible range, see threshold requirement)
- **THEN** the page's local `editDrinkTds` field is set to the received value
- **AND** the page's local `editDrinkEy` field is recomputed from the current `editDoseWeight` and `editDrinkWeight`
- **AND** the user can review the value, edit it, and save it to the shot record via the existing save flow

#### Scenario: Reading arrives while steaming over the review

- **WHEN** the Steam, Hot Water or Flush page covers a PostShotReviewPage
- **AND** the refractometer emits a valid reading, including one that arrives after the app stopped waiting for it
- **THEN** the reading is saved to that review's shot and shown when the user returns to it

#### Scenario: Reading arrives while review page is not active

- **WHEN** any other page is active (idle, espresso-running, settings, history, etc.)
- **AND** the DiFluid R2 emits a `tdsChanged` signal
- **THEN** the signal is logged at debug level by `MainController` (the non-mutating observability handler) with the received value
- **AND** no Settings field is modified
- **AND** no shot record is modified
- **AND** no carry-over occurs into the next shot's metadata

#### Scenario: Reading arrives while review page is opening (race window)

- **WHEN** a shot has just ended and the review page is mid-navigation but not yet the active page
- **AND** the DiFluid R2 emits a `tdsChanged` signal during this window
- **THEN** the signal is dropped (treated identically to "review page not active")
- **AND** the user can press the R2 button again once the page is visible
