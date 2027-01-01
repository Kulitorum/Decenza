# Tasks

## 1. Restore the selected shot

- [x] 1.1 Add shot-specific validated profile activation in ProfileManager. Cover edited, identical, renamed and missing profiles in tst_profilemanager. Verify historical steps reach the simulated machine, the installed file stays unchanged and reselecting it restores its current steps.
- [x] 1.2 Use this path in MainController before metadata restoration. Test a low-rated explicit selection, historical defaults, temperature, ratio and absolute yield, dose, bag and grinder guards. Verify recipe activation stays title-first.
- [x] 1.3 Cover imported shots with absent, malformed or unsupported copies. Verify installed fallback, a single failed completion with neither source and no active setup mutation on failure.
- [x] 1.4 Document History Load in the pending manual changes and link the historical profile survey row to this change. Check the text against the edited-profile example.

## 2. Choose the representative shot

- [x] 2.1 Reuse the shared ShotMerit selection rule. Verify parity with Best Prior Shot on the same candidate set using 75+, badge exceptions, sub-50 ratings, unrated and 50–74 shots, TDS, target weight, criticism and recency ties.
- [x] 2.2 Extend the worker query and history service result with the chosen row and selection reason. In tst_historyservice verify all five grouping modes, normalized identities, equipment and dose boundaries, equal timestamps, group ordering, averages and recipe guards.
- [x] 2.3 Test the latest fallback, a qualifying newest winner, missing profile JSON, read failure and a large unrated group. Verify only eligible candidates needing analysis are evaluated off the UI thread and stale responses cannot replace current cards.

## 3. Present the chosen shot

- [x] 3.1 Bind translated and accessible Load best and Load latest labels to the result. Test the card, Info graph, selected ID, promotion control, Show filters and existing Brew Settings preference with an older winner.
- [x] 3.2 Verify a changed rating refreshes selection and a deleted winner produces a visible failure without substituting another shot. Cover both app and browser through the shared service.
- [x] 3.3 Update the Auto-Favorites manual guidance and survey recommendation 11, including task 2.11. Verify both labels, the shared rule and the no-winner fallback are explained.

## 4. Integration verification

- [x] 4.1 Through Qt Creator build and run the full suite. Confirm native and Wasm History and Auto-Favorites load the same historical setup for the same ID in simulation, with no extra prompt.
- [x] 4.2 Run `openspec validate load-historical-shot-setup --strict` and confirm all scenarios pass validation.
