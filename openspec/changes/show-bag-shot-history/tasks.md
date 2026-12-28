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
- [x] 3.11 Arm the brew baseline in one class for every bag, recipe and profile change, record a shot with the profile it ran, accept Brew Settings' own save, and tell MCP clients when an edit waits for the shot.
- [x] 3.12 Build and run the full suite with 3.11.
- [x] 3.13 Check in the running app (simulator): a profile edit during a shot and the profile that shot saves, clearing the bag under a recipe with no bean, and saving a temperature to a recipe that uses its bag's yield.
- [x] 3.14 Move Brew Settings' saves to the host, base the override highlight on what will brew, leave the setup alone through a cleaning run, stop on a profile that cannot be loaded, and correct the MCP profile replies.
- [x] 3.15 Build and run the full suite with 3.14.
- [x] 3.16 Check in the running app (simulator): two saves in one Brew Settings opening, a save after weighing beans, a change from elsewhere still refused, and the highlight at the profile's own temperature under a recipe, before and after a cleaning run.
- [x] 3.17 Apply only what a recipe or profile edit changed, install a stored profile beside a renamed one, compare Earlier Shot with the shot's profile, take over a bag or equipment switch inside Brew Settings, show a bag yield as soon as it is saved, and limit MCP profile edits to the editor's own fields.
- [x] 3.18 Build and run the full suite with 3.17.
- [x] 3.19 Check in the running app (simulator): a bean and an equipment switch inside Brew Settings followed by OK, Clear after a dose capture, a rename and a dose edit of the active recipe, and Earlier Shot on the first shot after a profile switch.
- [x] 3.20 Reset only the temperature or only the yield when a recipe edit changes just one, and drop a dialed temperature when a profile edit changes any step's temperature.
- [x] 3.21 Build and run the full suite with 3.20.
- [x] 3.22 Check in the running app (simulator): a yield edit and an offset edit of the active recipe, and a step temperature edit under a dialed temperature.
- [x] 3.23 Keep a dialed temperature when switching to another bag of the same bean, and keep a grind typed in Brew Settings when a bag is picked there.
- [x] 3.24 Build and run the full suite with 3.23.
- [x] 3.25 Check in the running app (simulator): a dialed temperature through a same-bean and a different-bean switch, from the home screen bean buttons and inside Brew Settings.
- [x] 3.26 Move a profile's temperature presets with a saved temperature, keep only typed values when a bag is picked in Brew Settings, and range-check an MCP brew temperature sent with new steps.
- [x] 3.27 Build and run the full suite with 3.26.
- [x] 3.28 Check in the running app (simulator): a temperature saved to a Pressure profile and then a target weight edit, and a bag picked in Brew Settings after the grind changed elsewhere.
- [x] 3.29 Read a simple profile's step temperatures from one place, so an editor edit keeps the temperature of a file saved with old presets, and use one rule for every pick, save and Clear in Brew Settings.
- [x] 3.30 Set the brew temperature on a D-Flow or A-Flow edit as each plugin does, and keep a dialed temperature through an edit that changes no step's temperature.
- [x] 3.31 Compare every step field and the brew temperature against the real plugin code, on customised profiles too, and keep every field the plugins do not write. Halve the ramp time as A-Flow's Ramp Down switch does (7 s to 3 s).
- [x] 3.32 Stop rewriting profile files at load: keep a stored brew temperature as it is, and leave an old encoding or recipe block in the file until the user saves.
- [x] 3.33 Build and run the full suite with 3.29 to 3.32.
- [x] 3.34 Check in the running app (simulator): a profile, bag, equipment pick and Clear inside Brew Settings, a target weight edit on a Pressure profile saved with old presets, and a flow edit on D-Flow / default and A-Flow / default-medium with a dialed temperature.
