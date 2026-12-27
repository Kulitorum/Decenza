# Design

## Context

`AdvisorNextShot` compares a reply with the loaded setup. The advisor only sees the shot, so "unchanged" means one thing to it and another to the app. The first question about a shot is a JSON payload; later ones are the user's text alone.

## Decisions

**`AdvisorNextShot` reads the setup for both.** The settings sent to the advisor and the values its reply is compared with come from the same class, with the same check that the setup is the one asked about. If it is another setup, nothing is sent.

**A follow-up's settings are stored beside its text and joined as it is sent.** Rating and bean corrections are read from the user's words, and the conversation view, Markdown copy and summaries read stored messages. Storing JSON as the message would have changed all of them. `AIManager::sanitizeApiMessages` already rebuilds each message for the provider, so it does the joining.

**The advisor names changes that are already made.** Otherwise the window would have nothing to compare, and could not tell "already set" from "no advice".

**Advice to keep a value is scored as a recommendation.** The advisor now sends a value equal to the last shot's when the next shot was set to something else. Scoring that as ignored would tell it that the user had not listened. A small change within the tolerance is still not followed by staying put.

## Risks / Trade-offs

- [A model may move a step on from the next shot's settings instead of from the shot] → The prompt says to work from the shot first and compare afterwards. It has to be checked with real replies.
