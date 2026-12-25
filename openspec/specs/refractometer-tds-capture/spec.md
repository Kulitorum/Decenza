# refractometer-tds-capture Specification

## Purpose
Governs when DiFluid R2 refractometer `tdsChanged` readings are allowed to populate shot review fields: only while `PostShotReviewPage` is the active page and the reading is at or above the 3.0% plausible-espresso threshold, with `editDrinkEy` recomputed from the page's current dose/yield. The BLE signal path itself stays non-mutating everywhere else, and `Settings.dyeDrinkTds`/`dyeDrinkEy` remain in-memory session-scratch values that never persist across restarts or backups.

## Requirements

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

### Requirement: Refractometer readings outside the plausible espresso range are rejected

The system SHALL reject incoming `tdsChanged` values that are below 3.0% as calibration / empty-cuvette / rinse-water readings. Rejected readings SHALL NOT modify any shot record or settings field, even when the PostShotReviewPage is the active page.

#### Scenario: Sub-threshold reading dropped during review

- **WHEN** the PostShotReviewPage is the active page
- **AND** a `tdsChanged` signal is emitted with value < 3.0%
- **THEN** the signal is logged at debug level with the received value and the reason "below plausible-espresso threshold"
- **AND** the page's `editDrinkTds` and `editDrinkEy` remain at their previous values

#### Scenario: Threshold value accepted

- **WHEN** the PostShotReviewPage is the active page
- **AND** a `tdsChanged` signal is emitted with value ≥ 3.0%
- **THEN** the page's `editDrinkTds` is updated to the received value
- **AND** `editDrinkEy` is recomputed from current dose/yield

### Requirement: TDS capture has no global side effects on the BLE signal path
The BLE-level R2 signal handler in `MainController` SHALL NOT write `Settings.dyeDrinkTds` or `Settings.dyeDrinkEy` from the `tdsChanged` callback. It MAY emit a non-mutating debug log. The only writers to these settings SHALL be shot-end cleanup resets to 0, MCP tool writes, and PostShotReviewPage when it accepts a value into its local edit fields.

#### Scenario: Connecting refractometer installs only a non-mutating log handler

- **WHEN** `MainController::setRefractometer()` is called with a non-null R2 instance
- **THEN** the only `tdsChanged` connection installed is a `qDebug()`-only observer that does not modify any Settings field or shot record
- **AND** disconnecting from a refractometer instance cleanly drops the observer

#### Scenario: Settings.dyeDrinkTds is session-scratch

- **WHEN** the user has a non-zero `Settings.dyeDrinkTds` value at the end of an app session
- **AND** the app is restarted
- **THEN** `Settings.dyeDrinkTds` reads 0 on next launch
- **AND** restoring from a settings backup file does NOT bring back the TDS value (backup explicitly skips this field)

#### Scenario: Settings remain zero between shots when no review takes place

- **WHEN** a shot completes and the user dismisses or navigates away from the review page without saving a TDS value
- **AND** the R2 emits subsequent `tdsChanged` signals (e.g., device-initiated button presses)
- **AND** the next shot subsequently completes
- **THEN** the next shot's metadata captures TDS as 0 (unmeasured), not as any leaked R2 value

### Requirement: TDS settings are session-scratch
`Settings.dyeDrinkTds` and `Settings.dyeDrinkEy` SHALL be in-memory values, not persisted to QSettings or written to settings backup files. A stale TDS reading from a previous session MUST NOT be visible at the start of the next session.

#### Scenario: Backup restore does not bring back TDS
- **WHEN** a settings backup is restored
- **THEN** the TDS and EY values are not restored from it

### Requirement: Refractometer-driven EY values are computed from current page dose and yield

When a `tdsChanged` signal is accepted by the PostShotReviewPage, the page SHALL recompute `editDrinkEy` using its currently-displayed `editDoseWeight` and `editDrinkWeight` values, rather than reading from any Settings field. This keeps the on-screen TDS and EY consistent with whatever dose/yield edits the user has made in the review page since the shot ended.

#### Scenario: EY reflects in-page dose/yield edits

- **WHEN** the user edits `editDoseWeight` from 18.0g to 18.5g on the review page
- **AND** subsequently presses the R2 button and a valid `tdsChanged` arrives
- **THEN** `editDrinkEy` is computed using 18.5g (the edited value), not the original dose stored in the shot record

#### Scenario: EY computation handles zero yield gracefully

- **WHEN** a valid `tdsChanged` arrives and `editDrinkWeight` is 0
- **THEN** `editDrinkEy` is set to 0 (no division-by-zero), or left at its previous value, with a debug log entry
- **AND** `editDrinkTds` is still updated

### Requirement: The sample temperature is saved with a refractometer reading

When a refractometer reading populates the shot review page, the system SHALL save the device's sample temperature with that TDS on the shot and SHALL show it beside EY. A TDS the user enters by hand SHALL clear the saved temperature, because it no longer describes that value.

#### Scenario: A reading records its temperature
- **WHEN** a refractometer reading populates the active shot review page
- **THEN** the shot SHALL store the sample temperature reported with that reading
- **AND** the review page SHALL show it, in the user's temperature unit, beside EY

#### Scenario: A typed TDS has no temperature
- **WHEN** the user enters a TDS by hand on the review page
- **THEN** the saved sample temperature SHALL be cleared
- **AND** the review page SHALL show no temperature
