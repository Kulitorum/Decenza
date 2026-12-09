## 1. Rule

- [x] 1.1 Split `kCalibGoodRating` into a reproduce bar (75) and a bad-shot bar (50) in `src/ai/dialing_blocks.cpp`; the rated pick, `ratedOnly` and the dialed-in gate's `ratedOk` use 75, `isGood` uses 50
- [x] 1.2 Update the comments that name 50+

## 2. Tests

- [x] 2.1 Move `tst_dialing_blocks` fixtures that need a rating to outrank to 75+
- [x] 2.2 Add a case: a shot rated 60 that missed its weight is not the starting shot, and a later unrated dialed-in shot is
- [x] 2.3 Full suite in Qt Creator

## 3. Docs

- [ ] 3.1 Push the wiki manual's Genius Grind sentence (edited locally: "your best shot of that coffee rated 75 or more")
