# Decaid skin survey: details and results

Surveyed 2026-12-26 against Decenza `7e0933284`. How the survey was done and how the ranking was made is in [design.md](design.md). Decisions are tracked in [tasks.md](tasks.md).

Contents: [skins surveyed](#skins-surveyed), [recommendations](#recommendations), [smaller ideas](#smaller-ideas), [not recommended](#not-recommended), [what each skin is like](#what-each-skin-is-like), [limits](#limits).

## Skins surveyed

The list is Decaid's `skin_sources.json` at `c32f64fb` (2026-12-23). Nova is not in that file; it ships from the NSX repository and is described in Decaid's `doc/Skins.md`.

| Skin | Repository | Commit read | License |
|---|---|---|---|
| Streamline | `decentespresso/streamline-js` | `dadb5fe4bd` (2026-12-23) | GPL-3.0 or later |
| Passione | `decentespresso/passione` | `f77d2f44c1` (2026-12-21) | GPL-3.0 |
| Beanie | `giladger/Beanie` | `bd13147460` (2026-12-06) | None stated |
| NSX and Nova | `NilsBruch/NSX` | `cf764e94c5` (2026-12-19) | GPL-3.0 |
| WorkFlow | `Sabotage1/WorkFlow-Skin` | `a18bfbc02b` (2026-12-18) | MIT for its own code; images, community data and its server excluded |
| Insight | `decentespresso/insight-js` | `6e6616ff54` (2026-09-05) | GPL-3.0 |
| OverDose | `rotium/OverDose` | Not part of this survey | Covered by issue [#2485](https://github.com/Kulitorum/Decenza/issues/2485) and PR [#2487](https://github.com/Kulitorum/Decenza/pull/2487) |

Skin paths below are relative to that skin's repository at the commit above. Decenza paths are relative to this repository.

## Recommendations

Size: S is a small change, M a normal feature, L a large one. Status is **Open** until a decision is recorded here.

| # | Recommendation | From | Size | Status |
|---|---|---|---|---|
| 1 | Previous shot behind the live graph | Beanie | M | [show-previous-shot-live](../archive/2026-12-26-show-previous-shot-live/proposal.md) |
| 2 | "Ready in 2:10" while heating | Streamline, NSX, Nova, partly Passione | S-M | [warmup-countdown](../archive/2026-12-26-warmup-countdown/proposal.md) |
| 3 | "Use for next shot" on AI advice | Beanie | S-M | [apply-ai-advice-to-next-shot](../archive/2026-12-27-apply-ai-advice-to-next-shot/proposal.md) |
| 4 | "Finish the old bag?" when a new one is opened | Nova | S | [show-bag-shot-history](../archive/2026-12-28-show-bag-shot-history/proposal.md) |
| 5 | A bag's shots within reach | WorkFlow, NSX, Nova | S | [show-bag-shot-history](../archive/2026-12-28-show-bag-shot-history/proposal.md) |
| 6 | "Brew this one without the scale" | WorkFlow | S-M | Open |
| 7 | Look around without waking the machine | Beanie, WorkFlow | S-M | Open |
| 8 | Backflush reminder and guide | Beanie, NSX, Nova | M | [guide-backflush](../guide-backflush/proposal.md) |
| 9 | Fill in a bag from a photo of its label | Beanie, WorkFlow | M-L | [scan-coffee-bag](../scan-coffee-bag/proposal.md) |
| 10 | Set several wake days at once | Passione | S | Open |
| 11 | "Load best" in Auto-Favorites | Passione | S | [load-historical-shot-setup](../load-historical-shot-setup/proposal.md) |

Numbers 4 and 5 are both small bag changes and would fit in one pull request.

### 1. Previous shot behind the live graph

- **What the user gets:** an earlier shot drawn faintly under the current one, so mid-pour they can see whether the grind change worked. Helps on every shot while dialing in.
- **In the skin:** Beanie's **Ghost** button. The reference is the shot chosen for comparison, else the one open in its history, else the newest. It is resolved once when the pull starts, because building the chart walks every sample. The axes stretch to fit both shots. `src/app.ts:4056-4083`, `src/components/liveChartModel.ts:45-63`, `src/views/historyView.ts:80-95`.
- **Decenza today:** the live graph draws the current shot, its targets and step markers (`qml/components/ShotGraphView.qml`). Overlays exist only afterwards, in Compare.
- **Catch:** more lines on a busy graph, so it needs an on/off control. It also needs a rule for which shot to show, such as the last one on the same recipe or profile. The shot has to be loaded before water flows, not during the pour.

### 2. "Ready in 2:10" while heating

- **What the user gets:** an answer to "do I have time to grind or shower?" at every cold start.
- **In the skins:** Streamline counts down in its status line, caps at five minutes and falls back to plain "Heating" when the estimate goes stale (`src/modules/heating-countdown.js:33-60`). NSX and Nova show a countdown beside the status (`packages/nsx/src/modules/app.js:2016-2026`, `packages/nova/src/components/StatusIsland.vue:144-188`). Passione shows it only when espresso is started on a machine that is still heating (`src/components/StatusBar.vue:57-73`). All of them read Decaid's bundled time-to-ready plugin, which works from the recent heating rate and hides the number when heating stalls (`assets/plugins/time-to-ready.reaplugin/plugin.js` in Decaid).
- **Decenza today:** the status says only "Heating" (`qml/components/layout/items/MachineStatusItem.qml:50`). The app already times each warm-up (`src/machine/machinestate.cpp:603-606`) and keeps a median (`src/core/settings_autowake.cpp:100-120`), but only sends it out over the network (`src/network/powerstatus.h:39`).
- **Catch:** the stored median describes a full warm-up. A half-warm machine, or connecting partway through, needs a temperature-based estimate or no number at all. A wrong number is worse than none, and models heat differently, so it needs checking against warm-up logs from more than one machine.

### 3. "Use for next shot" on AI advice

- **What the user gets:** one tap applies the suggested change, with a way to undo it, instead of reading the advice, closing it and retyping the numbers.
- **In the skin:** Beanie offers one change per card. **Use for next shot** applies grind, dose, yield or temperature, marks the changed control and adds **Revert tweak**. The change is remembered and sent with the next question. `src/views/derekView.ts:283-287`, `src/controllers/derekFlow.ts:424-497`, `src/views/workbenchView.ts:339`.
- **Decenza today:** the advisor already returns grind, RPM, dose, target weight and profile as separate values (`src/ai/shotsummarizer.cpp:843-868`). They are stored (`src/ai/aiconversation.cpp:189-195`) and returned to MCP clients (`src/mcp/mcptools_ai.cpp:288`), but no screen uses them.
- **Catch:** grind belongs to the recipe, so the button has to show what will change before changing it. Temperature is not in the reply format today.

### 4. "Finish the old bag?" when a new one is opened

- **What the user gets:** shots logged to the bag they are actually brewing from.
- **In the skin:** after a new bag of the same coffee is opened, Nova asks once whether to mark the older open ones done. It asks because two open bags can be deliberate, such as one in the freezer. `packages/nova/src/composables/useBeanActions.js:134-172`.
- **Decenza today:** **Restock** is offered on open bags too, and by design it leaves the original in inventory. Saving the new bag moves over only the recipes whose old bag is finished (`src/history/recipestorage.cpp:1581-1595`), and activating a recipe selects the bag it is linked to (`src/controllers/maincontroller.cpp:1965-1966`). So with the old bag still open, the next recipe tap goes back to it and shots are logged to the wrong roast date. The manual avoids this by telling people to tap **Bag finished** first.
- **Decision:** Keep multiple bags open by default. Offer to finish a specific already-open bag of the same coffee only when saving a new one. The recipe behavior above comes from code inspection. Live reproduction is tracked in the implementation change.
- **Specs it touches:** `bag-inventory-view` says Restock leaves the original bag unchanged, and has a scenario for a bag still in use. `recipe-bag-lifecycle` covers which recipes move.
- **Catch:** ask, never assume, and leave frozen bags out of the question.

### 5. A bag's shots within reach

- **What the user gets:** "what did I grind last time on this bag, and what happened?" answered where they are deciding what to change.
- **In the skins:** WorkFlow has a **History** button on every bag (`skin/workflow-skin/src/pages/BagsPage.tsx:206-231`) and a list of the same bag's earlier shots inside the review (`skin/workflow-skin/src/pages/ReviewPage.tsx:676-692`). In Nova's Diary, opening a bag lists its recipes, and each recipe opens to its shots (`packages/nova/src/views/DiaryView.vue`). NSX keeps the chosen recipe's last shot on screen (`packages/nsx/src/modules/app.js:886-1012`).
- **Decenza today:** a bag card has no way to its shots. History already accepts an exact bag filter (spec `history-bag-filter`), but the only button for it is a custom-widget action that covers the active bag (`src/core/layoutcatalog.cpp:225`, `qml/components/layout/LayoutActions.qml:57-65`). The review has swipe and Newer/Older buttons, but the review that opens after a shot is given no list, so they are off (`qml/components/SharedAppNavigation.qml:326-330`, `qml/pages/PostShotReviewPage.qml:472-478`).
- **Smallest version:** a **History** button on each bag card, and the same bag's shots passed to the review that opens after a shot.
- **Catch:** bag cards already carry several buttons, and the review page is long.

### 6. "Brew this one without the scale"

- **What the user gets:** a way to use the puck already in the machine when the scale battery is flat.
- **In the skin:** WorkFlow offers **Continue without scale** or **Stop shot**. `skin/workflow-skin/src/App.tsx:3993-4004`.
- **Decenza today:** a shot that uses weight is stopped during preheat when the saved scale is not connected (`src/controllers/maincontroller.cpp:4059-4080`). The dialog has only **OK**, and says that to use the app without a scale you must forget it (`qml/main.qml:1504-1557`).
- **Catch:** the stop is a deliberate safeguard and stays the default. The button must say plainly that the shot will not stop by weight. Rare, but costly when it happens.

### 7. Look around without waking the machine

- **What the user gets:** checking a shot or editing a bag in the evening without heating the machine.
- **In the skins:** WorkFlow's sleep screen has **Open app without waking machine** and returns to sleep after a minute without a touch (`skin/workflow-skin/src/pages/ScreensaverPage.tsx:93-102`, `skin/workflow-skin/src/App.tsx:151`). Beanie has an optional strip on the sleep screen that does the same, with a five-minute limit (`src/render/screensaverIsland.ts:89`, `172-186`, `262-285`).
- **Decenza today:** any touch or key wakes the machine (`qml/pages/ScreensaverPage.qml:938-961`). Only the optional Link Button is exempt. Issue [#1979](https://github.com/Kulitorum/Decenza/issues/1979) (open) asks for shot history without waking the machine.
- **Specs it touches:** `screensaver-overlay` says a tap outside the Link Button wakes the machine. `remote-ui-session` says a browser shares the sleep state and wakes the machine when touched, which was a maintainer decision on 2026-10-25. Changing either needs the maintainers' agreement first.
- **Catch:** the app must show clearly that the machine is still asleep, and Start needs sensible behavior in that state.

### 8. Backflush reminder and guide

- **What the user gets:** a nudge when cleaning is due, the steps in order, and their recipe back afterwards.
- **In the skins:** Beanie counts shots since the last clean and reminds at 40, 80 (its default) or 120, or never (`src/domain/cleaning.ts:31-35`, `66-78`). Its guide covers detergent, the cleaning profile, a flush, and a second pass (`src/views/cleaningWizardView.ts:20-60`). NSX and Nova have similar guides (`packages/nova/src/components/CleaningAssistant.vue`), and Nova reloads the previous recipe when the cleaning shot ends (`packages/nova/src/composables/useMachineFunctions.js:17-37`).
- **Decenza today:** the Maintenance card has Descaling Wizard, Transport Mode and, on a Bengle, Piston Purge (`qml/pages/settings/SettingsMachineTab.qml:745-777`). The Forward Flush cleaning profiles ship with the app, but the user has to find, run and undo them alone. Nothing counts shots since a clean.
- **Smaller first step:** the counter and reminder alone are S.
- **Catch:** use the existing profiles, not the machine's own Clean cycle (see [not recommended](#not-recommended)). On machines that start from the group head, the user presses the button for each pass.

### 9. Fill in a bag from a photo of its label

- **What the user gets:** a new bag with little typing, including the roast date, which is printed on the bag and usually missing from a product page.
- **In the skins:** both photograph the front and back, read the text with Google Gemini on the user's own key, and show a form to check before saving. Beanie: `src/views/labelScannerView.ts:69-200`, `src/domain/labelScan.ts`, `src/api/gemini.ts:28`. WorkFlow: `skin/workflow-skin/src/components/BagForm.tsx:172-177`, `skin/workflow-skin/src/api/geminiBagScan.ts`.
- **Decenza today:** details come from Bean Base, a product web page or typing. **Add photo** only stores the picture (`qml/components/ChangeBeansDialog.qml:2142-2192`). No image is ever sent to an AI provider.
- **Catch:** both skins fix the provider and model. Decenza must use only the ones the user selected, and that model has to accept images. Each scan costs the user a little. Choosing an existing photo is smaller than adding a camera, which iOS would also need permission for.

### 10. Set several wake days at once

- **What the user gets:** Monday to Friday at 06:30 set in one go. By count of the controls that is about 20 actions in Decenza and about 4 in the skin.
- **In the skin:** a Passione schedule is one time with a set of days, all on to begin with. `src/components/settings/PowerTab.vue:75-86`.
- **Decenza today:** each weekday has its own switch, hour and minute (`src/core/settings_autowake.cpp:27-38`), and the manual says to repeat it for each day.
- **Not included:** more than one wake time a day, which Passione also allows. That is M, because it changes how the schedule is stored and what is sent to machines that carry the schedule themselves (spec `machine-wake-schedule`).

### 11. "Load best" in Auto-Favorites

- **What the user gets:** the setup of their best-rated shot, not the latest one.
- **In the skin:** Passione's Best Brews ranks groups by average rating and loads the best-rated shot of a group. `src/composables/brewGroups.js:35-51`, `src/pages/AutoFavoritesPage.vue:41-55`.
- **Decenza today:** a card shows the group's average rating, but **Load** always restores its latest shot (`src/history/shothistorystorage_queries.cpp:1953-1968`, `qml/pages/AutoFavoritesPage.qml:458`). Today's way around it is sorting History by rating.
- **Catch:** only useful to people who rate shots. An old best grind may not suit an older bag.

## Smaller ideas

Each is real but helps fewer people, or helps less often. Status is **Open** until task 3.1 records a decision.

| Idea | From | Size | Decenza today | Status |
|---|---|---|---|---|
| A custom button that activates a chosen recipe, or favorite recipes that keep their place | Beanie, Nova (pinned recipes) | S for the button, M for favorites | Custom widgets can load a chosen profile, not a recipe. Recipe pills move, because the last used goes first | Open |
| Retry button when a refill kit gives up | Streamline | S | The refill dialog's **OK** only closes it; the app never asks the machine to refill. Needs a check on a machine with a kit | Open |
| Restore the version of a profile that an old shot used | Streamline (keeps earlier versions) | S-M | Saving a profile overwrites it. Every shot stores its own copy, but loading a shot uses the current profile of that name when one exists | [load-historical-shot-setup](../load-historical-shot-setup/proposal.md) |
| A "?" that labels the controls on screen | Streamline | M | Home relies on long-press and double-tap, which nothing on screen explains | Open |
| Low-water warning on the sleep screen without turning it on first | Passione | S | The sleep screen's water readout is off by default | Open |
| Bean age with freezer time taken out | Beanie | S | Worked out already, but given only to the AI | Open |
| The selected recipe's own last shot on Home | NSX, Nova | M | The Home chart shows the newest shot of any recipe | Open |
| Reload the last shot's setup from Home | Passione | S | Through History, then **Load** | Open |
| Create several recipes from past shots at once | Nova | M | One shot at a time | Open |
| Share a profile by QR code | Streamline | M | Can import a shared profile, but offers no way to send one | Open |
| Drag the lines on the profile graph | WorkFlow | M | Tapping the graph only selects a step | Open |
| Tap a step in the Steps card to mark it on the graph | Streamline | S-M | The Steps card is text only | Open |

## Not recommended

These are decisions, not pending work.

| Idea | From | Why not |
|---|---|---|
| The machine's own Clean cycle as a button | Streamline | Left out on purpose on 2026-07-19, because the Forward Flush profiles already do the job (`openspec/changes/archive/2026-07-19-add-maintenance-card/proposal.md`). Recommendation 8 is the better version |
| Grams left in the bag | Beanie, NSX | Bag size was removed on 2026-06-20 as adding little value (`openspec/changes/archive/2026-06-20-bean-bag-inventory/design.md`). It also drifts, because grinder purges are not counted. The column was kept, so this can be reconsidered |
| Derek, Decent's own AI, for people with no API key | Streamline, Beanie | It is Decent's service and would need their permission. It also sends shot data to a provider the user did not choose |
| Learned stop by volume when there is no scale | NSX, Nova | It changes when shots stop, so it needs evidence from several users' machines first. Recommendation 6 covers the flat-battery case |
| Slide to unlock the sleep screen | NSX, Nova | Slows every morning wake to prevent an occasional accidental one |
| Automatic tare when the scale reads below zero | NSX | Could clash with dose-cup capture |
| Community page | WorkFlow | Runs on its author's own server |
| Chained drinks that start the steam by themselves | WorkFlow | Recipes cover most of it, and steam that starts itself is a burn risk |
| Boiler cooling after ten idle minutes | Streamline | Saves power without improving anything the user sees |
| Portrait phone layout | Nova | Large. The browser client and Pocket cover part of it |

## What each skin is like

**Streamline.** For every Decent owner, especially people coming from the old app's Streamline skin. One fixed screen: shot settings on the left, the last or live chart in the middle, five favorite profiles on top. Best at making common changes in one tap, with no change of page. Beans, recipes and dial-in help are thin.

**Passione.** A calmer, smaller Decenza inside Decaid; its About page says it is based on Decenza. One live recipe whose edits apply to the next brew and are kept only on Save. Best at trustworthy behavior: Stop stays reachable, and drafts survive a shot starting. Much thinner on dial-in help, steam and analysis.

**Beanie.** For home users with several bags open. The bean is the center: pick a coffee, and its recipe, history and graph fill one screen. Best at connecting the last shot to the next one. Early-stage, with recent data-loss fixes in its changelog.

**NSX.** For people who used NSX in the old app. A recipe list, with the chosen recipe's last shot always drawn. Best at comparing a recipe with its own history. Dense, with many settings.

**Nova.** For people who want a calm daily screen. One recipe with four large dials. Best at asking the right question at the right moment. Has a real phone layout, which can change settings but never start a drink.

**WorkFlow.** For people who log every bag and shot. One loop of bag, profile, shot, review and share. Best at adding a bag with little typing, and at showing the same bag's earlier shots.

**Insight.** A faithful copy of the old app's Insight skin, including its artwork. Nothing seen in it goes beyond what Decenza has.

Decenza already matches or beats the skins on shot comparison, step-ending reasons, stop-at-weight learning, flow calibration, recipes with grind and equipment, Bean Base lookup, shot quality badges, home layout editing, remote browser access, Visualizer upload and rating filters in history.

## Limits

- Everything comes from reading source, documentation and some screenshots (Beanie, Streamline, WorkFlow and Passione). No skin was run, so how well a feature works in practice is not known.
- The skins' source is untrusted third-party material and was only read.
- Sizes are estimates. None has been designed.
- The wrong-bag problem in recommendation 4 has not been reproduced (task 2.4).
