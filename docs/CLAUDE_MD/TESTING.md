# Testing

## Building and Running

Follow [Building](../../CLAUDE.md#building) and [Validation](../../CONTRIBUTING.md#validation)
for the runner, scope and manual checks. [CMake](../../CMakeLists.txt) defaults
`BUILD_TESTS` on when `CMAKE_BUILD_TYPE` is Debug. Check the actual cache,
especially with multi-config generators. For humans and CI, a focused run looks like
`ctest --test-dir <build> -R '^tst_saw$' --no-tests=error --output-on-failure`.

Verify the intended cases ran. New targets can require a test model refresh.
Capture failures and logs before a rerun overwrites them. Check the JUnit results
in `<build>/test-results`. A passing retry alone cannot explain the failure.

### Product page comparison

The optional `liveProductPageSequence` case in `tst_beanbaseclient` uses the production
product GET, redirect policy, size limit, HTML reader and image link parser.
To run it through Qt Creator MCP, place a local `decenza-page-test.json` next to
the built `tst_beanbaseclient` executable, then run that named test. The case
consumes the file once before making requests. Without the file it skips.

```json
{"url":"https://shop.metropoliscoffee.com/products/french-roast-blend","count":10,"contains":"French Roast Blend","protocol":"app"}
```

Use a public HTTPS product link without credentials, a query or a fragment.
Count defaults to one and is capped at ten. The optional `contains` text is
matched case-insensitively. The default `app` mode keeps the shipping settings.
Use `negotiate` for a separate comparison with HTTP/2 negotiation enabled.
Each GET uses a fresh page cache and the same connection pool. No AI, archive,
image download, inventory write or running Decenza instance is involved.
Look for `PageSequence` in the Qt test output. The sequence stops on any failure
or Retry-After. Respect that delay before starting another sequence.

### Sanitizers

In single-config desktop Debug builds ASan is automatic and non-MSVC UBSan
defaults to recoverable diagnostics. Check output even on success. Explicit
`ENABLE_UBSAN=ON` selects the halting configuration. Check the canary and
[platform jobs](../../.github/workflows/nightly-sanitizers.yml) before relying on
coverage. Linux ASan covers leaks that Apple’s runtime cannot detect.

## Adding tests

- Start with an existing fixture and parameterize cases. Exercise the real caller,
  use a positive control and check the regression fails without the fix when practical.
  An expected zero can hide a failed query. Comparing two callers of the same helper
  can miss a shared error.
- Prefer public interfaces. For necessary private access use a `DECENZA_TESTING`
  friend. Observe signals with `QSignalSpy`. A getter that starts work cannot be a
  passive wait condition.
- Register a new Qt Test executable with `add_decenza_test` in
  [tests/CMakeLists.txt](../../tests/CMakeLists.txt). Use an appropriate Qt Test
  main, include the generated moc and isolate [settings](SETTINGS.md#adding-or-changing-a-setting),
  files and databases for parallel runs.

### Shared sources go in a NARROW library

Compile a production source once and link only the tests that need it.
Putting a specialized source in `decenza_testlib` makes unrelated tests relink.
Keep literal target names and source lists visible to the
[duplication check](../../scripts/check_test_source_duplication.py).
Each link needs one moc definition per header. Use an OBJECT library for
self-registering resources, since a static linker can discard an unreferenced qrc.

## Handling Warnings

Call `QTest::failOnWarning()` in each class’s `init()`. Fix unexpected warnings.
For an expected diagnostic, put a narrow `QTest::ignoreMessage` immediately before
the triggering call. For recurring harness noise, see the scoped filter in
[McpTestFixture](../../tests/mocks/McpTestFixture.h). Broad suppression hides defects.

CTest also fails on Qt Test’s message limit. Reduce routine debug chatter in
`initTestCase()` if it masks later diagnostics. See the
[warning check](../../tests/lint_failonwarning.cmake).

## Stop conditions

- [Volume](../../tests/tst_sav.cpp) covers MachineState. Verify which profile each
  case uses. Include both default and large hot-water targets when changing limits.
- [Weight](../../tests/tst_saw.cpp) covers WeightProcessor. Distinguish scale mass
  flow (g/s), volumetric flow (ml/s), per-frame exits and final stops.

## Coverage boundaries

| Change | What to check |
|---|---|
| QML API | [Registration](../../tests/tst_qmlregistration.cpp) plus [actual bindings](../../tests/qml/). A registered type can still lack a member. |
| Recipes | [Selection](../../tests/tst_recipeselectionmodel.cpp), [activation and write-through](../../tests/tst_recipewiringcontroller.cpp), then reload stored state. |
| Async storage | Check request IDs, completion, cancellation and failure from the caller. Migration success alone covers only the schema. |
| MCP | [Smoke script](../../scripts/test_mcp.py) covers the handshake and selected actions. Check the changed action and its permissions separately. |
| Charts | Use the [device measurement procedure](PERFORMANCE_BASELINE.md). |

## Profile-editor parity gate — `tst_profileeditorparity`

[Parity tests](../../tests/tst_profileeditorparity.cpp) use upstream de1app and
plugin output as independent oracles. Check [plugin references](../../openspec/changes/archive/2026-07-25-verify-recipe-editor-parity/reference.md)
and shipped profiles when results disagree. Regenerate fixtures only from the
upstream source. Never adjust expected output to match Decenza.

- [Edit matrix](../../tools/gen_edit_matrix.py) checks D-Flow and A-Flow changes.
  Compound edits catch values re-derived from the previous save’s frames.
- [Pack corpus](../../tools/gen_de1app_pack_corpus.py) compares machine bytes on
  load and after a save cycle. For simple profiles, de1app regenerates frames
  from scalars. The stored advanced frames can be stale.

## Shot replay

[shot_eval](../../tools/shot_eval/main.cpp) runs the production detector path.
Compare before and after on the same inputs. `tst_shotcorpus` checks the
[manifest](../../tests/data/shots/manifest.json). When adding a regression,
strip personal metadata, explain the case and assert only relevant invariants.

- `--settle-replay` estimates settling from stored graph curves. Duplicate or
  missing arrivals and timestamps affect slope. Exact validation needs raw
  worker samples. `--settling` on older untimed logs checks only the amount.
- [grind_replay](../../tools/grind_replay/main.cpp) predicts from earlier shots.
  Unrated bags use a recent median, which favors recent-grind strategies.
  Check rated shots and `criticismGroup` when evaluating a recommendation.
