# Spec Delta

## ADDED Requirements

### Requirement: Only what is sent SHALL be shortened
A request SHALL carry the last two exchanges in full and one line for each earlier shot, with its profile, dose, yield and time, so the advisor still has every shot in the conversation. The conversation itself SHALL keep every turn, so a follow-up without a shot of its own stays about the last shot named in it.

#### Scenario: Many follow-ups about one shot

- **GIVEN** a conversation asked one question about a shot, then six follow-ups without a shot
- **WHEN** the last follow-up is sent
- **THEN** the request SHALL still carry the shot's dose, yield and time
- **AND** the conversation SHALL still show the first question and its answer

#### Scenario: A conversation shortened by an earlier version

- **GIVEN** a saved conversation that starts with the summary an earlier version put in place of its first turns
- **WHEN** another question is sent
- **THEN** the request SHALL still name the shots in that summary

### Requirement: A conversation SHALL be listed once it has an answer in the app
Opening AI Advice SHALL NOT add a conversation to the saved list or make an older one drop off it; its first answer in the app SHALL. Continue Chat and the archive SHALL offer only conversations on that list.

#### Scenario: The first question fails

- **GIVEN** a saved conversation about one coffee
- **WHEN** the user opens AI Advice on another coffee, the first question fails and they close the window
- **THEN** Continue Chat SHALL open the saved conversation, without the other one's error

#### Scenario: A conversation only an MCP client has used

- **GIVEN** `ai_advisor_invoke` has answered about a coffee the app never asked about
- **WHEN** the user opens AI Advice on that coffee and asks a question
- **THEN** the question SHALL be sent as a follow-up in that conversation
- **AND** its answer SHALL put the conversation on the saved list

#### Scenario: Backup restored

- **WHEN** a backup that holds conversations is restored
- **THEN** Continue Chat SHALL offer them without a restart

### Requirement: The user SHALL see and control whether a question carries the shot's data
While the window says the shot's data will be included, the next question SHALL carry it. It SHALL say so until a question about the shot has been answered. "Remove shot data" SHALL take it off, and the questions that follow SHALL NOT be about that shot. Clearing a conversation opened for a shot SHALL include the shot's data again, unless the user removed it.

#### Scenario: Remove shot data

- **GIVEN** AI Advice is open for a shot and says its data will be included
- **WHEN** the user taps "Remove shot data" and asks a question
- **THEN** the message SHALL be hidden before the question is sent
- **AND** the question SHALL be sent without the shot's data and without its `shotId`

#### Scenario: A failed question is replaced

- **GIVEN** the first question about a shot failed
- **WHEN** the user asks a different question instead of retrying
- **THEN** that question SHALL carry the shot's data

#### Scenario: Clear and ask again

- **GIVEN** the user has asked about a shot in AI Advice
- **WHEN** the user taps Clear and asks another question
- **THEN** that question SHALL carry the shot's data
- **AND** once answered, Continue Chat SHALL open the new conversation

### Requirement: The app SHALL have one conversation window
AI Advice and Continue Chat SHALL open the same window: AI Advice for the shot it is opened from, and Continue Chat for the saved conversation last opened or answered, without a shot's data or the taste questions. While a conversation opens, the window SHALL NOT show the messages of the one opened before it. On a phone or tablet, leaving the full-screen editor other than by Cancel or Send SHALL keep what was typed and show it in the message box.

#### Scenario: Continuing the latest conversation

- **GIVEN** conversations about two coffees
- **WHEN** the user taps Continue Chat
- **THEN** the one last opened or answered SHALL open, showing its latest message

#### Scenario: Another coffee's conversation

- **GIVEN** a long conversation about one coffee was open
- **WHEN** the user opens AI Advice on a shot of another coffee that has a shorter saved conversation
- **THEN** the window SHALL show that coffee's conversation, at its latest message

#### Scenario: Continue Chat while an answer is coming

- **GIVEN** a question about a shot is waiting for its answer
- **WHEN** the user leaves AI Advice and taps Continue Chat
- **THEN** the window SHALL show that conversation without an error

#### Scenario: Back from the phone editor

- **GIVEN** the user has typed a message in the full-screen editor
- **WHEN** they press Back
- **THEN** the message SHALL be in the message box, and tapping the box SHALL open it for editing

### Requirement: The latest message SHALL be in view
Asking a question SHALL scroll the conversation to it. Its answer SHALL scroll into view, starting from the question when the answer is taller than the window.

#### Scenario: A long answer

- **GIVEN** a conversation longer than the window
- **WHEN** the user asks a question and its answer arrives
- **THEN** the question and the start of its answer SHALL be in view

## MODIFIED Requirements

### Requirement: `setShotIdForCurrentTurn` SHALL bind the shot id to the current user/assistant turn pair
The surface that asks about a shot SHALL call `setShotIdForCurrentTurn(shotId)` before the assistant response is appended, so the most recent user turn and the assistant turn appended next share the same `shotId`. If it is called after the assistant message is appended, it SHALL leave that pair as it is and apply the id to the pair added next. A second call on a pair still waiting for its answer SHALL overwrite the id (last write wins).

#### Scenario: User and assistant of the same turn pair share shotId

- **GIVEN** a conversation that has one prior user-then-assistant pair already recorded
- **WHEN** the next user message is added, `setShotIdForCurrentTurn(99)` is called, and the next assistant message is appended
- **THEN** the new user turn and new assistant turn SHALL both carry `shotId == 99`
- **AND** the prior pair's `shotId` SHALL NOT change

#### Scenario: In-app conversation overlay stamps shotId before sending

- **GIVEN** the user opens the conversation overlay for a specific shot and has not removed its data
- **AND** the user types a follow-up message and sends it
- **WHEN** `ConversationSessionSource::sendMessage` calls `setShotIdForCurrentTurn` with the session's `shotId` and then `ask(...)` or `followUp(...)`
- **THEN** the resulting user/assistant turn pair SHALL carry that `shotId`
- **AND** a subsequent call to `recentAssistantTurns()` SHALL be able to find this turn (given it also carries `structuredNext`)

#### Scenario: A question about a new shot leaves an answered pair alone

- **GIVEN** the last pair in the conversation is an answered follow-up without a `shotId`
- **WHEN** `setShotIdForCurrentTurn(99)` is called and the next user message is added
- **THEN** the new user turn SHALL carry `shotId == 99`
- **AND** the answered pair SHALL still have no `shotId`

### Requirement: Every shot-driven surface stamps shotId
This binding SHALL apply to every surface that drives turns for a resolved shot, not only MCP `ai_advisor_invoke`. Every AI window SHALL send its messages through `ConversationSessionSource::sendMessage`, which SHALL stamp the window's shot before calling `ask()` or `followUp()`.

#### Scenario: MCP invoke stamps the shot

- **WHEN** `ai_advisor_invoke` resolves a shot and asks the advisor about it
- **THEN** the user and assistant turns of that pair share the resolved `shotId`
