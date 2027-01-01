# Design

## Context

See [proposal.md](proposal.md). Both pages already call HistoryService.loadShotWithMetadata with a shot ID. MainController::applyLoadedShotMetadata calls ProfileManager::loadProfileByTitleOrJson, which checks installed titles first and also serves recipes. ShotHistoryStorage saves the shot-start profile as JSON. Auto-Favorites currently joins each group to its maximum timestamp and uses that row for several actions.

## Goals / Non-Goals

Make the selected ID authoritative through preview and load. Preserve the existing dose, ratio or absolute yield, temperature, bag and equipment rules. This restores a brew plan. It cannot replay physical conditions, manual interventions or prior calibration. Do not change shot capture, recipe activation, profile auto-load, recommendation thresholds or the live graph’s candidate scope.

## Decisions

1. **Choose the source at the shot boundary.** Add a shot-specific entry point in ProfileManager. Parse and validate before mutation, including existing compatibility checks. Factor a validated in-memory activation path out of the JSON loader, which currently assigns before checking. Reuse profile synchronization, upload protections and change signals. Avoid installing a duplicate or writing through the same-title file. Keep current library selection independent so normal selection can reload the installed profile even after a same-name replay. An identical installed version may use the normal path. Only an absent or invalid snapshot permits title fallback. A failed activation must report failure. Changing the shared title-first helper globally would change recipe semantics.
2. **Restore settings once.** Resolve the profile before MainController applies metadata and settles the brew baseline. Preserve override comparison against the chosen defaults, grinder identity checks, active bag semantics and request completion. Pass the existing shot ID through the host rather than sending profile JSON to QML.
3. **Keep groups stable.** In requestAutoFavorites, order and limit groups by last use before selecting a representative. Reuse the same grouping expressions for member retrieval, including normalized bean identity, profile, equipment, grind, half-gram dose bucket and exact yield where applicable. Select one deterministic latest row per group, using descending ID for equal timestamps. Preserve group aggregates and recipe guards independently of the winner. A join on maximum timestamp alone can duplicate a card.
4. **Share selection.** Reuse ShotMerit::columns, read, counts, pick and rank with analyzeStoredShotStatic. Factor the rated-first and least-criticised passes shared with Best Prior Shot into a common helper if necessary. Keep recipe preference and bean fallback at the live graph caller. Auto-Favorites passes only the group's members. Never substitute SQL rating order or the advisor’s recent-shot window. Use the latest member only after a successful search with no eligible winner. Keep a separate selection reason even if the winner is the latest.
5. **Return one coherent card.** Project the chosen row’s ID and raw shot fields plus a best/latest indication through the existing history service result. Bind the translated action, accessible name, Info graph and shot-specific promotion target to this selection. Keep Show and Info aggregates keyed to the group. Preserve group recipe attribution and suppress promotion for shots already attached to a recipe. Normal History always uses the explicit row. Refresh on existing history and preference changes, ignoring superseded replies.

## Risks / Trade-offs

- Large unrated groups → query only members of returned groups on the existing database worker. Skip analysis when the rated pass wins. Reuse analysis within a request, abandon obsolete work and measure large-group latency before adding caching. Do not silently truncate candidates.
- Missing or malformed imported JSON → guard SQL JSON extraction as well as profile parsing. Keep valid records eligible and distinguish read errors from a genuine empty selection.
- Same title with different steps → verify the active plan, upload and subsequent ordinary selection independently. Validate before changing any live state.
- Group-level values can be confused with individual values → keep average and count clearly group-wide and check the selected row’s raw values against Info and Load.

## Migration Plan

Use existing records without backfill. Ship the host and bundled browser together. Reverting the selection and load changes requires no data conversion.
