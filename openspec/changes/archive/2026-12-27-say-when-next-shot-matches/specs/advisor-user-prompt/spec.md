## ADDED Requirements

### Requirement: Questions SHALL carry the next shot's settings

Every question the in-app advisor sends, and the payload `ai_advisor_invoke` builds, SHALL carry `nextShotSetup` with the loaded `grinderSetting`, `rpm`, `doseG` and `targetWeightG`, read as the question is asked. A value that is not set, and `rpm` for a grinder without adjustable RPM, SHALL be left out. The field SHALL be left out when the coffee, profile, equipment or recipe loaded is not that of the shot asked about.

#### Scenario: The grind was changed after the shot

- **GIVEN** a shot pulled at grind 11, and the next shot since set to 11.25
- **WHEN** the user asks about that shot
- **THEN** `currentBean.grinderSetting` SHALL be `"11"` and `nextShotSetup.grinderSetting` SHALL be `"11.25"`

#### Scenario: Another coffee is loaded

- **WHEN** the user asks about a shot of a coffee that is not the one loaded
- **THEN** the question SHALL carry no `nextShotSetup`

### Requirement: Follow-ups SHALL be stored and shown as typed

A follow-up without a shot's payload SHALL be sent as JSON with `question` and `nextShotSetup`, and SHALL be stored and shown as the user typed it.

#### Scenario: A follow-up

- **WHEN** the user asks "Are you sure?" in a conversation about the loaded setup
- **THEN** the provider SHALL receive the question and `nextShotSetup`
- **AND** the conversation SHALL show only "Are you sure?"

### Requirement: System prompt SHALL teach the advisor to use the next shot's settings

The system prompt SHALL tell the advisor to work out its advice from the shot, then compare it with `nextShotSetup`: to say when the change it recommends is already set, and to name a value to set back when the setup has a change it does not recommend.

#### Scenario: The setup has a change the advisor does not recommend

- **GIVEN** a shot at grind 11 and `nextShotSetup.grinderSetting` of 11.25
- **WHEN** the advisor recommends keeping the grind at 11
- **THEN** its reply SHALL say to set the grind back to 11

### Requirement: Saved conversations SHALL use the current system prompt

A question asked in a saved conversation SHALL be sent with the system prompt of the running version of the app for that conversation's drink and profile, not with the one it was started with. The saved prompt SHALL be kept only when the profile is not known.

#### Scenario: A conversation started before an update

- **GIVEN** a conversation saved by a version whose system prompt did not describe `nextShotSetup`
- **WHEN** the user asks another question in it, from AI Advice or Continue Chat
- **THEN** the provider SHALL receive the current system prompt with the earlier messages

### Requirement: The drip prediction SHALL NOT ask for a lower target weight

`sawPrediction.recommendation` SHALL say to set the target weight to the yield wanted, and that the app already stops early by the predicted drip.

#### Scenario: A predicted drip of 1.1 g

- **WHEN** the advisor wants 34 g in the cup and `sawPrediction.predictedDripG` is 1.1
- **THEN** the payload SHALL tell it to set a target weight of 34 g, not 33 g

### Requirement: Replies SHALL NOT show field names

The system prompt SHALL tell the advisor not to write payload field names in its reply to the user.

#### Scenario: The next shot already matches

- **WHEN** the advisor tells the user the next shot already has the change
- **THEN** it SHALL say so in plain words, without `nextShotSetup`

### Requirement: Advice to keep a value SHALL count as followed

A recommended grind, rpm, dose or target weight equal to the prior shot's SHALL match when the actual shot kept it. A small change to one of them within the tolerance SHALL NOT match when the actual shot stayed at the prior shot's value.

#### Scenario: Advice to keep the last shot's target weight

- **GIVEN** a prior turn about a shot with a 32 g target, recommending only `targetWeightG = 32`
- **WHEN** the follow-up shot also has a 32 g target
- **THEN** `adherence` SHALL be `"followed"`

#### Scenario: A small change not made

- **GIVEN** a prior turn about a shot at grind 5.0, recommending only grind 4.75
- **WHEN** the follow-up shot is also at 5.0
- **THEN** `adherence` SHALL be `"ignored"`
