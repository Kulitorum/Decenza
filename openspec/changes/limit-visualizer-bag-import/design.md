# Design

## Telling a new bag from an old one

Visualizer's API gives no creation date for a bag (`coffee_bag.rb` `to_api_summary_json`, `to_api_json`) and its ids are random, so the only evidence that a bag is new is that an earlier pass did not list it. The sync keeps the active bag ids of the last completed pass, per account, in settings beside the shot cursor. An account with no record is having its first sync.

- The record is written only when a pass completes, so an interrupted first pass runs again as a first pass.
- Archived bags are not recorded: one restored on Visualizer counts as newly active.
- A new bag discovery could not resolve is not recorded, so it is retried as before.

A bag already on record, or any bag in a first pass, is linked to an unlinked bag here of the same roast but never imported. Checking the match takes a read of the bag, so only bags named like an unlinked bag here are read.

## Cleanup

Migration 57 deletes a bag only when all of these hold: it is linked to Visualizer and in inventory, it has no shot and no recipe, it was never selected (`last_used`), and it was never edited (`updated_at` equals `created_at`).

A bag that arrived after the first import was added on Visualizer after sync began, which is the case the import exists for, so it stays. The database does not record when that import ran, nor whether a linked bag was imported or made here. The migration therefore looks for its trace: at least ten such bags within three days of the earliest one. Three days, because the import is paced and resumes across launches: 84 bags on one tablet are known only to have arrived within 56 hours. Fewer than ten could be bags added later, so they are left; deleting them by hand now lasts.

The first pass after the upgrade is a first pass under the new rule, so it records the deleted bags without importing them.
