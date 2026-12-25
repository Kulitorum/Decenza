## Why

Starting to steam while a refractometer reading was on its way disconnected the refractometer, and a
reading that did arrive was ignored, because the shot review was no longer the page on top. Milk is
normally steamed right after the shot, while its review is still open underneath.

A DiFluid RS takes 30-40 seconds to read a hot sample and says nothing meanwhile, but the app gave up
after 15 and showed an error.

## What Changes

- While the Steam, Hot Water or Flush page covers a shot review, a connected refractometer stays
  connected and its readings are saved to that review's shot.
- No new scan or connection starts during that time. One already being set up finishes.
- Any other page over the review, a new shot included, still disconnects it.
- The app waits 60 seconds for a reading requested from an RS.

## Capabilities

### New Capabilities

None.

### Modified Capabilities

- `refractometer-review-page-discovery`: the connection outlives the hunt while an operation page
  covers the review.
- `refractometer-tds-capture`: a covered review still takes readings.
- `refractometer-difluid-rs`: how long a requested reading may take.

## Impact

- `PostShotReviewPage.qml`, `src/remote/shotreviewactions*`, `src/remote/shotreviewsessions.h`,
  `difluidrs.cpp`
- No manual entry: nothing for the user to do or find.
