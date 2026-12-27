# Design

## Context

Every advisor reply that changes something ends in a block with `grinderSetting`, `rpm`, `doseG`, `targetWeightG` and `profileTitle`, already parsed and stored with the turn along with the shot it was about. Nothing in the AI windows reads it. There are two such windows: `ConversationOverlay` on Shot Review, and a separate copy opened by Continue Chat in the AI settings.

Brew Settings applies dose, grind, RPM, yield and temperature together through `ProfileManager::applyBrewSettings`, which checks the values and refuses if the setup changed since it was read. Dose, grind and RPM set that way are remembered by the active recipe; yield and temperature are not.

The tablet and the web client run the same pages against the same app, so anything both must agree on lives in the app, not in a page.

## Goals / Non-Goals

**Goals:** one place that decides what is offered, applied, undone and reminded of; one AI window, whichever way it is opened.

**Non-Goals:** applying a profile or temperature; changing what the advisor is asked or what it replies; offering advice that external AI apps give over MCP anywhere but in the AI windows.

## Decisions

**One small class owns it.** `AdvisorNextShot` takes a reply's block and the shot it was about, and answers with the list of changes against the current setup. It also applies, undoes and keeps the reminder. `ConversationSessionSource` holds a reference to it and publishes the results, because that source already serves the AI window, on the tablet and in the web client. The pages only format numbers and call three actions.

**Apply through `applyBrewSettings`.** It is all or nothing, checks limits and detects a setup that changed. Values that aren't advised are passed back as they are, temperature included. The alternative, setting each value through the single-value paths the grind and dose widgets use, could stop halfway.

**Undo applies the previous values the same way.** The class remembers the values from before the update and the setup's revision after it. Undo is offered while the revision is still that one, so it can never overwrite a later change, and until a shot starts: from then on the grinder stands at the new setting. This is kept in memory only.

**Show the change from the next-shot setup, not from the shot.** The setup is what the button changes. Two values count as the same when they would be displayed the same, not within the wider tolerances used to judge whether advice was followed: a 0.25 grind step is a real change here.

**Keep the user's ratio.** With a ratio set, a target weight becomes target ÷ new dose. Switching to grams would quietly stop the target following the dose from then on. When no yield is set, the target is applied in grams, as Brew Settings does.

**Use the shared grind check.** `classifyGrinderRecommendation` in `dialing_blocks.cpp` already tells a setting from prose and reads the number fields safely. It becomes `AdvisedValue`, in a header of its own, so both callers use it.

**Match on the conversation's own key, plus the recipe.** A conversation is filed under coffee, profile and equipment (`ConversationKey::derive`). Deriving the same key from the current setup says whether they match, and the shot's recipe is compared with the active one. In Continue Chat the last shot named in the conversation is loaded to compare with, through the history requests that exist: a follow-up there is about that shot, and the most recent one may have used another recipe.

**The reminder is a saved record, and the page shows it when it can.** `SettingsAI` stores the by-hand changes (old and new value) with the recipe, coffee and equipment they were made for. What is published is the part that still holds: right setup, and values the next shot still has. The dialog belongs to `IdlePage`, opening when the page is active with something to show and closing without acknowledging when the page is left. It doesn't join the pop-up queue in `main.qml`: that queue shows a dialog once, and the web client doesn't have it.

**A second update keeps the first old value.** The grinder still stands where it did before the first one. Undo puts back the reminder that was there before.

## Risks / Trade-offs

- [After an update, leaving Shot Review no longer offers to carry other corrections to the next shot, because that offer needs a setup unchanged since the shot] → Accepted. The user has just set the next shot on purpose, and two prompts in a row would be worse.
- [If the user corrects the shot's grind in review and then asks the advisor, the old value shown is the next-shot setup's, not the corrected one] → The new value is what they act on, and it is right.
- [A follow-up answered in Continue Chat isn't tied to a shot] → It counts as being about the last shot named in that conversation, so its changes are offered again after reopening, like any other reply's.
- [A blocking dialog on the home screen annoys someone who already changed the grinder] → One tap closes it, and the switch turns it off.
