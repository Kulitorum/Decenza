# Design

## Context

VisualizerShotSync discards coffee_bag_id when converting an essentials response into scalar metadata. ShotHistoryStorage reads beans through BagJoin. Its scalar update writes directly to shots and cannot safely change that relationship. CoffeeBagStorage currently refreshes only bags already linked locally.

## Goals / Non-Goals

Follow a changed physical bag across both refresh paths, including historical corrections already passed by the cursor when the shot is reopened. Keep the existing local-to-Visualizer assignment path. Equipment mapping and editing the shared catalogue are separate work.

## Decisions

1. Carry the validated remote bag ID alongside scalar values. Use full metadata pages for scheduled sync and essentials for individual shots. Both use the same assignment checks. Validate page ownership and counts before advancing the cursor. Check account, Coffee Management availability, shot identity and push generation across all asynchronous steps. Never infer an assignment from labels or a missing ID.
2. Compare the ID against the shot's linked physical bag. For an unchanged ID preserve the historical bean values even if the bag has since changed. For a unique different match reuse its current values. For an unseen ID use the paced account bag endpoint, verify identity and roaster, and import with archive state and seen values. Coalesce reads and recheck uniqueness inside the write transaction. A conflicting local identity requires reconciliation, never a name-only merge.
3. On the database worker recheck the original shot link and all bean, canonical and bag dirty flags under the transaction. Use the existing bean-values relationship to repoint only that shot. Apply unrelated scalar edits independently. Publish the pull signal with previous and written values after commit. Refresh open editors and their undo state without selecting a bag or triggering an upload.
4. Preserve the cursor on transient lookup or write failure. Log inaccessible or ambiguous records once and allow a fresh on-demand read. Opening an older shot provides recovery without a full account rescan.
5. Use the account bag list to discover active bags. Fetch missing details by validated UUID and resolve the account roaster by ID. Import each distinct ID once. Apply remote name edits through visualizer_seen and the normal bag versioning rules.
6. Keep routine sync quiet. Bound diagnostic examples per pass for assignments and conflicts, with IDs and field names only. No per-shot trace for bulk work.

## Risks / Trade-offs

A stale remote link can reflect an ignored outbound change when Coffee Management was disabled. Require account and link evidence before accepting it and cover this case in tests. For an unlinked local shot with ambiguous provenance, retain the snapshot until a change can be verified. A first import adds a request per distinct unknown bag. Reuse the API pacer and avoid fetching unchanged bags.
