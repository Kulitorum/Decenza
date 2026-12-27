## 1. Bag actions
- [x] 1.1 Offer a dated choice of matching opened bags on new coffee creation and protect against stale edits.
- [x] 1.2 Open exact History on active and finished cards.
- [x] 1.3 Supply same-bag navigation for automatic review without replacing History lists.

## 2. Verification
- [x] 2.1 Cover matching and exact shot IDs in tests and run them with Qt Creator.
- [x] 2.2 Update the wiki manual and validate the change.
- [x] 2.3 Verify both choices in the browser with disposable bags. Keep all retained both roasts, adding the same roast again reused it without prompting, and Finish moved only the selected older roast to finished inventory. Removed the test bags and restored the original recipe. The web client needed a refresh after the reuse toast.
- [x] 2.6 Verified in Wasm that Escape kept both bags. Only the opened roast was offered for finishing. The recipe stayed active and its saved link moved to the new roast. Removed all three test bags and the cloned recipe and restored the original setup.
- [x] 2.4 Verify card History and Older/Newer in the web app. Two Hometown Blend bags returned 50 and 62 shots and a finished Sublunar bag returned four. The active setup differed after the first review. Repeating History, review and both navigation buttons preserved the restored original selection.
- [x] 2.5 Verified automatic review in Wasm. The first shot had no neighbors. After the second shot, Older and Newer moved between both shots and browser Back and Forward restored their positions. History showed two shots for the active roast and none for the other open bag of the same coffee.

## 3. Review fixes
- [x] 3.1 Complete a finish request after its recipe migration.
- [x] 3.2 Follow corrected bags in automatic review and retain explicit History lists.
- [x] 3.3 Add regression tests for finish ordering, bag corrections, stale responses and browser restoration.
- [x] 3.4 Keep the recipe's temperature through a bag switch and a reload of its profile, and upload the change.
- [x] 3.5 Recheck 3.4 in the running app (simulator; uploads to a real DE1 ride the next beta).
- [x] 3.6 Keep the recipe's temperature and yield through a profile edit, send the temperature on every activation that changes it, and ignore the offset of a recipe with no profile.
- [x] 3.7 Build and run the full suite with 3.6, and check a profile save and an activation after a cleaning run in the running app (simulator; the upload to a real DE1 rides the next beta).
- [x] 3.8 Hold a running shot's stop targets through a profile edit, show the new target after an editor save, and ignore the yield and offset left in a hot water recipe.
- [x] 3.9 Build and run the full suite with 3.8.
- [x] 3.10 Check in the running app (simulator): the Shot Plan target after an editor save, Brew Settings and the Shot Plan with a hot water recipe that kept a yield and offset, and recipe activation.
