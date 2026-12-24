# Spec Delta

## ADDED Requirements

### Requirement: Quick taps all count

In the web client, repeated taps on a number box or on a live -/+ button SHALL each count, however long the host takes to answer. A number box SHALL keep showing the user's number while a save is in progress and SHALL then save only the latest one. If the host refuses the last save, or reports a different value, the box SHALL show the host's value. A number waiting to be saved SHALL NOT be written to a different item the box has since moved to.

#### Scenario: Four taps on a box

- **WHEN** the user taps + four times on the steam Duration box before the host has answered the first
- **THEN** the duration ends four steps higher, on screen and on the host

#### Scenario: Live buttons

- **GIVEN** a shot, steam, flush or hot water is running
- **WHEN** the user taps a live -/+ button three times quickly
- **THEN** the target moves three steps

#### Scenario: Refused save

- **WHEN** the host refuses the last number
- **THEN** the box returns to the host's value and the page reports the failure

#### Scenario: Stop with a step in flight

- **WHEN** the user presses Stop before an earlier step has been answered
- **THEN** the stop is sent at once
