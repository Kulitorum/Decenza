## 1. Rule

- [x] 1.1 Split `kCalibGoodRating` into a reproduce bar (75) and a bad-shot bar (50) in `src/ai/dialing_blocks.cpp`; the rated pick, `ratedOnly` and the dialed-in gate's `ratedOk` use 75, `isGood` uses 50
- [x] 1.2 Update the comments that name 50+
- [x] 1.3 Name the 75 bar in the Genius Grind dialog's `noStart` reason, under a new translation key

## 2. Tests

- [x] 2.1 Move `tst_dialing_blocks` fixtures that need a rating to outrank to 75+
- [x] 2.2 Add a case: a shot rated 60 that missed its weight is not the starting shot, and a later unrated dialed-in shot is
- [x] 2.3 Add a case: a dialed-in shot rated 60 that is the bag's newest is its latest good shot
- [x] 2.4 Full suite in Qt Creator
