# Decent account and shared uploads

## Shared scheduling

[ShotUploads](../../src/network/shotuploads.cpp) decides when to send a saved shot
to Decent or [Visualizer](VISUALIZER.md). A destination handles one attempt.
[ShotUploadDestination](../../src/network/shotuploaddestination.h) defines send
modes and outcomes. Keep retry, pacing, missing counts and rejection handling
in the coordinator.

- Prepare the saved record after queued writes. Preserve bean values at the
  time of the shot. Renaming a bag alone leaves its recorded shots unchanged.
- A transport failure, authentication failure, account refusal, rate limit
  and rejected payload require different recovery. Check response content
  even on HTTP success. A 429 pauses that destination across restarts.
- For missing uploads, check eligibility again before sending. A bulk first
  upload must not replace a copy linked since selection. Check pause during
  a shot, duplicate detection, resume after restart and the per-destination
  run boundary. A failed history read cannot establish there is nothing left.
- Use [the shared service](../../src/remote/shotuploadservicesource.cpp) for
  native and Wasm commands. Verify [command policy](../../tests/tst_shotuploadcommandpolicy.cpp)
  and [service results](../../tests/tst_shotuploadservice.cpp).

## Decent identity and payload

[DecentAccount](../../src/network/decentaccount.cpp) handles login, returned
credentials and account machines. Treat returned credentials as secrets too.
A first upload uses the connected machine. For a machine reporting no serial,
check the account’s DE1 list and selection. A replacement uses the original
filing serial. Confirm the account and machine before retrying a refusal.

[DecentShotRecord](../../src/network/decentshotrecord.cpp) serializes the saved
projection. Verify time offsets, sample data and coffee fields against the
[accepted fixture](../../tests/data/decent/accepted_shotrecord.json) and
[payload tests](../../tests/tst_decentshotupload.cpp).
[DecentShotUploader](../../src/network/decentshotuploader.cpp) sends the
compressed body and interprets the response. Verify the stored copy after
a replacement. A duplicate acknowledgement alone cannot prove an edit landed.

## Cleaning up test uploads

Follow [live testing permissions](../../CLAUDE.md#safety-and-authorization)
and private account guidance. For authorized cleanup, match local shot ID,
`decent_shot_id` and `decent_serial` to the account listing. Use the
[Decent Shots API](https://decentespresso.com/support/api/#shots) to move
only identified test shots to trash and verify the result. Trashed records
can be restored. **Purge permanently deletes the entire trash.** Keep
credentials out of command arguments, transcripts and logs.
