# Proposal

## Why

When the AI advisor suggests a finer grind or a bigger dose, the user has to leave the conversation, find each value and set it by hand. The grinder and the scale also need the change, and by the time the user is back at the machine it is easy to forget.

This is recommendation 3 of [survey-decaid-skins](../survey-decaid-skins/survey.md).

## What Changes

- The AI Advice window shows a strip between the conversation and the message box when the latest reply suggests changing the grind, RPM, dose or target weight: `Grind 5.0 → 4.75 · Dose 18 → 18.5 g · Stop at 36 → 38 g`, with an **Update next shot** button.
- Tapping it makes the changes right away. The strip then says "Next shot updated" and offers **Undo**. Not tapping it changes nothing.
- The next time the user is on the home screen, a "Before your next shot" dialog lists what they have to do by hand: set the grinder, set its RPM, weigh out the new dose. **OK** is its only button and the only way to close it, and it changes nothing. It does not open when only the target weight changed.
- A new AI setting, "Remind me to make the AI's changes", on by default, turns that dialog off. The strip has no setting.

The review of this change also found faults in the AI chat itself, which are fixed here:

- From about the fifth question in one sitting, the advisor no longer had the shot's dose, yield and time.
- A question that failed came back after the user asked something else instead, or closed the window.
- "Remove shot data" did nothing.
- After Clear, the next question went out without the shot's data, and Continue Chat could not find the new conversation.
- A question asked in place of one that failed went out without the shot's data.
- When the first question about a coffee failed, or was never asked, Continue Chat opened that empty conversation and refused every message, and an older conversation could drop off the list to make room for it.
- AI Advice refused every question about a coffee that only an MCP client had asked about.
- Conversations restored from the backup list did not show until a restart, and asking a question first lost them.
- Continue Chat could open one conversation with the error of another under it, and AI Advice kept showing a failed request after a later one worked.

Rotating the MCP access token also announced success before it had happened, and settings backups left out "Ask how the shot tasted before chatting".

Advice to change the profile stays in the conversation. Brew temperature is left out because the advisor's replies don't carry it as a value.

## Capabilities

### New Capabilities
- `advisor-next-shot`: offering the AI advisor's changes for the next shot, applying and undoing them, and reminding the user of the ones they make by hand.

### Modified Capabilities
- `advisor-conversation-history`: asking about a shot no longer marks an earlier, answered question as being about it. Only what is sent to the provider is shortened, a conversation is listed once it has an answer, and the user decides whether a question carries the shot's data.

Shot Review's own "Update next shot" offer keeps its rules.

## Impact

- **AI window:** `ConversationOverlay.qml` gains the strip, and Continue Chat opens it too: its own window in `SettingsAITab.qml`, which lost its text while waiting and opened a long answer at its end, is removed.
- **Home screen:** `IdlePage.qml` gains the reminder dialog. The web client shows the same pages, so it gets both.
- **App side:** a small class that works out, applies and undoes the changes through the function Brew Settings already uses; the AI window's service carries the offer and the reminder; `SettingsAI` stores the setting and the pending reminder.
- **Manual:** a sentence or two about Update next shot in the AI Advice section.
- No database change and no new AI request. A long conversation sends a line for each shot it no longer sends in full, and the first question after Clear, or in place of a failed one, sends the shot's data.
