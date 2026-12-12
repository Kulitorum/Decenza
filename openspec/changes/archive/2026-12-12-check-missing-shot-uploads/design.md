## Decisions

Keep scheduling and the distinction between creation, updates and explicit uploads in ShotUploads. Check local timestamp collisions on the database worker using the timestamp index. A queued first upload that now has a link does nothing. Decent already accepts a stable UUID and reports duplicates.

Visualizer compares parsed telemetry. Scan the authenticated summary pages once per run through the shared pacer, including on restart. Require complete, consistent pagination within the existing 50-page ceiling. Skip starts within four seconds of a server shot, using the importer's tolerance. A timestamp cannot authorize a permanent link or a PATCH.

Visualizer restricts non-premium lists by creation date and exposes no plan flag. An update older than 32 days implies older rows are visible. Otherwise limit first uploads to the most recent 27 days, less than the shortest month. This can skip genuine gaps. The button counts candidates and the result reports skips. A failed check ends the run, leaving manual retry available.

## Limits

A list is a snapshot. A second device could upload after the check. Clock errors outside the matching window can hide a match. No remote shots are deleted or merged.
