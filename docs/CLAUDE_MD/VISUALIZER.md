# Visualizer integration

[ShotUploads](../../src/network/shotuploads.cpp) coordinates both destinations.
For missing-shot runs and retry behavior see [shared uploads](DECENT_UPLOAD.md).
Check [live testing permissions](../../CLAUDE.md#safety-and-authorization) and
private account guidance before testing.

## Shot upload (VisualizerUploader)

[VisualizerUploader](../../src/network/visualizeruploader.cpp) builds the first
POST from the saved record. Preserve the shot’s profile snapshot and bean
values. Reserializing the current profile can rewrite history. Keep optional
series absent when unavailable. `temperature.goal` is the basket target.
Use [`temperature.mix_goal`](../../tests/tst_visualizermixgoal.cpp) only
when a mix target was recorded.

- Check profile extraction against [profile serialization](PROFILE_EDITORS.md).
  The upload settings block serves de1app reconstruction. Its temperature field
  has a different contract from a saved profile.
- Map barista to `my_name`. Check plain-text notes against Visualizer’s rich
  representation. Avoid a normalization-only push/pull loop.
- PATCH only the intended edits. Capture payload, dirty fields, bag identity
  and revision together. A receipt clears sent fields only for the matching
  revision. Preserve later edits and confirm assignments against returned IDs
  or a matching read-back. A successful transfer alone cannot prove assignment.

## Two-way sync (VisualizerShotSync)

[VisualizerShotSync](../../src/network/visualizershotsync.cpp) controls timing,
pagination and account state. [VisualizerSync](../../src/network/visualizersync.h)
owns field comparisons. Automatic update controls both directions.

1. Scheduled pulls use paged full metadata. On-demand review can refresh an
   older linked shot outside the scheduled window. Respect the shared pacer
   and additional full-list limits.
2. Advance the account cursor only after a complete pass. Recheck ties. A
   shrinking result set, incomplete records, failed write or skipped stale
   response can require replay. Compare per-item push generations so a late
   read cannot undo a newer local send.
3. Protect locally dirty fields. Missing or null remote shot metadata must not
   erase local data. A confirmed reassignment to a different bag updates bean
   values together. Renaming a linked bag preserves the historical snapshot.
4. Emit the dedicated pull signals. Local completion signals may satisfy a
   waiting write or consume an undo token. Check [open review behavior](../SHOT_REVIEW.md)
   and propagation to other upload destinations.

## Bag edits reach Visualizer without a shot upload

Use the last seen remote values to identify which side changed each field.
Local edits win simultaneous conflicts. Distinguish an explicit clear, an
unseen field and a missing response. Keep the canonical link push-only and
serialize writes by local bag ID.

A first account pass establishes known inventory. Reconcile by ID and roast
before creating a bag. Older entries can link to local bags. New active IDs
may be imported. Archived bags can still be required to resolve an explicit
shot assignment. Preserve the user’s selection and recipe on import.
See [bag identity](BEAN_BASE.md) and [list tests](../../tests/tst_visualizershotlist.cpp).

## Profile import

[The shared import service](../../src/remote/visualizerprofileimportservicesource.cpp)
delegates to [VisualizerImporter](../../src/network/visualizerimporter.cpp) and
[ProfileSaveHelper](../../src/profile/profilesavehelper.cpp). Check duplicates
against installed and bundled profiles. A matching filename alone is insufficient.
Verify cancellation, overwrite and save-as paths in
[import tests](../../tests/tst_visualizerprofileimportservicesource.cpp).
