# Spec Delta

## ADDED Requirements

### Requirement: Trimming SHALL keep the last shot the trimmed turns were about
When older turns are replaced by a summary, the summary turn SHALL carry the `shotId` of the last trimmed turn that had one, so a follow-up without a shot of its own is still about the last shot named in the conversation.

#### Scenario: The question that named the shot is trimmed

- **GIVEN** a conversation asked one question about a shot, followed by follow-ups without a shot
- **WHEN** enough follow-ups are sent for that question to be replaced by the summary
- **THEN** the latest reply SHALL still be about that shot

### Requirement: Trimming SHALL keep what an earlier summary says about its shots
When the turns being replaced include an earlier summary, the new summary SHALL keep every shot named in it and add to its count of omitted follow-ups, so the advisor still has each shot's profile, dose, yield and time however long the conversation gets.

#### Scenario: Many follow-ups about one shot

- **GIVEN** a conversation asked one question about a shot, then six follow-ups without a shot
- **WHEN** the last follow-up is sent
- **THEN** the request SHALL still carry the shot's dose, yield and time in its summary

### Requirement: The user SHALL see and control whether a question carries the shot's data
While the window says the shot's data will be included, the next question SHALL carry it. "Remove shot data" SHALL take it off, and the questions that follow SHALL NOT be about that shot. Clearing a conversation opened for a shot SHALL include the shot's data again, unless the user removed it.

#### Scenario: Remove shot data

- **GIVEN** AI Advice is open for a shot and says its data will be included
- **WHEN** the user taps "Remove shot data" and asks a question
- **THEN** the message SHALL be hidden before the question is sent
- **AND** the question SHALL be sent without the shot's data and without its `shotId`

#### Scenario: Clear and ask again

- **GIVEN** the user has asked about a shot in AI Advice
- **WHEN** the user taps Clear and asks another question
- **THEN** that question SHALL carry the shot's data
- **AND** Continue Chat SHALL open the new conversation

## MODIFIED Requirements

### Requirement: `setShotIdForCurrentTurn` SHALL bind the shot id to the current user/assistant turn pair
When `AIManager` resolves a shot, it SHALL call `setShotIdForCurrentTurn(shotId)` before the assistant response is appended, so the most recent user turn and the assistant turn appended next share the same `shotId`. If it is called after the assistant message is appended, it SHALL leave that pair as it is and apply the id to the pair added next. A second call on a pair still waiting for its answer SHALL overwrite the id (last write wins).

#### Scenario: User and assistant of the same turn pair share shotId

- **GIVEN** a conversation that has one prior user-then-assistant pair already recorded
- **WHEN** the next user message is added, `setShotIdForCurrentTurn(99)` is called, and the next assistant message is appended
- **THEN** the new user turn and new assistant turn SHALL both carry `shotId == 99`
- **AND** the prior pair's `shotId` SHALL NOT change

#### Scenario: In-app conversation overlay stamps shotId before sending

- **GIVEN** the user opens the conversation overlay for a specific shot (`overlay.shotId` is a valid, non-zero database id)
- **AND** the user types a follow-up message and sends it
- **WHEN** `sendFollowUp()` calls `conversation.setShotIdForCurrentTurn(overlay.shotId)` and then `conversation.ask(...)` or `conversation.followUp(...)`
- **THEN** the resulting user/assistant turn pair SHALL carry `shotId == overlay.shotId`
- **AND** a subsequent call to `recentAssistantTurns()` SHALL be able to find this turn (given it also carries `structuredNext`)

#### Scenario: A question about a new shot leaves an answered pair alone

- **GIVEN** the last pair in the conversation is an answered follow-up without a `shotId`
- **WHEN** `setShotIdForCurrentTurn(99)` is called and the next user message is added
- **THEN** the new user turn SHALL carry `shotId == 99`
- **AND** the answered pair SHALL still have no `shotId`
