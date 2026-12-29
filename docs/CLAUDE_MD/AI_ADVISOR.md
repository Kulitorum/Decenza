# AI advisor

For a request trace [ConversationSessionSource](../../src/remote/conversationsessionsource.cpp)
through [AIManager](../../src/ai/aimanager.cpp) to the
[provider](../../src/ai/aiprovider.cpp). For model and spending permissions
see [authorization](../../CLAUDE.md#safety-and-authorization).
The [evaluation harness](../../tools/ai_model_eval/README.md) records catalog
experiments. Check request shape and provider support before changing models.

## Shared components

[ShotSummarizer](../../src/ai/shotsummarizer.cpp) provides the prompt and shot
summary. [DialingBlocks](../../src/ai/dialing_blocks.cpp) assembles history,
grinder context and related measurements. Use the [shared detector results](../SHOT_REVIEW.md)
and [packaged reference](../../resources/ai/espresso_dial_in_reference.md).

- [Profile matching](../../src/ai/shotsummarizer_kb.cpp) resolves the
  [knowledge catalog](../../resources/ai/profile_knowledge.json). Consult
  [the authoring guide](../PROFILE_KNOWLEDGE_BASE.md) for changes.
- [AdviceScope](../../src/history/shotscope.h) limits history by equipment
  package. Preserve the explicit `noDialInHistory` result when that combination
  has no matches. Cross-package history can mislead even for the same grinder.
- [ConversationKey](../../src/ai/conversationkey.h) combines bean, profile and
  equipment identity. Remap package IDs when importing conversations.
  [AIConversation](../../src/ai/aiconversation.cpp) retains the conversation,
  refreshes the system prompt and shortens history for outgoing calls.

## What differs between paths

The in-app chat carries prior turns and can include the live next-shot setup.
[MCP dialing](../../src/mcp/mcptools_dialing.cpp) returns context for an external
client that manages its own conversation. Use `get_next_shot` for current setup.
Full knowledge and grinder calibration are separately requested. The structured
tasting fields still differ. See [the tracked fix](../plans/2026-12-28-audit-follow-ups.md#advisor-and-mcp-tasting-feedback).

## Taste intake

The host evaluates [the preference](../../qml/pages/settings/SettingsAITab.qml)
per saved shot, even inside an existing conversation. A mistake shot, saved
balance or body, or a positive enjoyment rating suppresses the intake.
Skip leaves feedback absent. On submission keep review edits, committed undo
state and the comparison baseline aligned. Reloading the entire shot can lose
other edits. Verify the next unrated shot can still prompt.

## Applying advice

- `AIManager::parseStructuredNext` reads a trailing fenced `nextShot` object.
  Preserve readable prose if parsing fails. Store accepted data on the
  assistant message as `structuredNext`.
- [AdvisedValue](../../src/ai/advisedvalue.h) checks usable settings.
  Treat malformed or incomparable advice as unscoreable. Falling back to
  ranges alone can wrongly report an experiment as followed. Compound grinder
  settings can contain spaces.
- [AdvisorNextShot](../../src/ai/advisornextshot.cpp) evaluates grind, RPM,
  dose and yield against the loaded setup. Recheck the shot, coffee, profile,
  equipment and recipe before applying. An already-matching setup needs no
  update. A stale offer must not overwrite newer changes.
- Check Undo, the home reminder for manual steps and invalidation on setup
  change, shot start or restart. See [conversation tests](../../tests/tst_conversationsession.cpp)
  and [AI manager tests](../../tests/tst_aimanager.cpp).
