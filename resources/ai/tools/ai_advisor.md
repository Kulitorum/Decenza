# ai_advisor

`invoke` asks the in-app advisor about a shot. It builds the prompts the app builds and sends them to
the provider selected in settings (OpenAI, Anthropic, Gemini, OpenRouter or Ollama), and to no other.

## What invoke returns

- `response`: the advisor's text.
- `systemPromptUsed`, `userPromptUsed`: exactly what was sent.
- `structuredNext`: present only when the reply recommends a concrete change (grind, dose, profile).
  It is the `nextShot` block at the end of the reply, parsed. A clarifying question has none.

`dryRun: true` returns the prompts and calls no provider. `userPromptOverride` and
`systemPromptOverride` replace the app's prompts, to compare prompt wordings.

Otherwise the reply is saved to the app's conversation for that coffee and profile, where the user
sees it too. invoke fails while the advisor is answering something else.
