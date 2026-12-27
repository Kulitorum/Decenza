# Proposal

## Why

A user changed the grind after a shot, then asked the AI advisor about that shot. Its first reply suggested a lower target weight. After the user questioned it, the second reply suggested the grind and target weight the next shot already had. The window showed nothing, which looked like a fault.

The advisor also did not know the grind had been changed. Applying the first reply would have combined its target weight with a grind it had not taken into account.

## What Changes

- When every value the latest reply advises is already set, the AI window says so and lists them: "Your next shot is already set to this: Grind 11.25 · Stop at 36 g".
- Each question tells the advisor what the next shot is set to (grind, RPM, dose, target weight), when the question is about the coffee, profile, equipment and recipe that are loaded. This covers follow-ups and `ai_advisor_invoke`. The conversation still shows only what the user typed.
- The advisor compares its advice with those settings as well as with the shot. It repeats a change the user has already made, and names a value to set back.
- Advice to keep a value the last shot had counts as followed when the next shot keeps it. It used to count as ignored.
- The advisor is no longer told to set the target weight low to allow for the drip after the shot stops. The app already stops early by that amount, so shots came out about a gram short.
- A conversation saved before an update follows the current instructions. It used to keep the ones it was started with.
- The advisor does not write the names of the data fields it reads in its replies.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `advisor-next-shot`: the window says when the next shot already has the advised values.
- `advisor-user-prompt`: questions carry the next shot's settings, and keeping a value as advised counts as followed.
- `advisor-structured-next`: a value moves when it differs from the shot's or from the next shot's settings.

## Impact

`AdvisorNextShot`, `AIManager`, `AIConversation`, `ConversationSessionSource`, the advisor's system prompt, adherence scoring in `dialing_blocks.cpp` and `NextShotStrip.qml`. No stored data changes shape for existing conversations.
