## Context

The bag service has the inventory and the recipe matching rule. Finishing a bag already triggers recipe migration. History supports exact bag IDs. Shot review already saves edits when stepping through a list.

## Goals / Non-Goals

Make the existing actions reachable. Keep the recipe migration policy, restock behavior and shot snapshots intact.

## Decisions

Return eligible older bags with a successful create response. Use the existing coffee identity rule, requiring a coffee name for fallback matches. Offer individual choices by date, with dismissal keeping all bags. Check the old bag's identity and lifecycle fields when writing. Keep creation and finishing separate so declining or failing to finish cannot lose the new bag. Reply to the finish request after its recipe migration updates the active recipe link so selecting the replacement cannot deactivate a migrated recipe.

Use the saved shot's bag ID for an asynchronous ID-only History request on automatic review. Preserve supplied lists and manual single-shot views. Use the normal History page for card taps.

## Risks / Trade-offs

The open date can be missing until the first shot. Skip the prompt then. Refresh automatic lists when the shot changes bags, including after stepping or restoring browser history. Ignore superseded replies. Load failure leaves single-shot review usable.
