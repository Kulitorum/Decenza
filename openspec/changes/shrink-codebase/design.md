# Design

## Context

Measured on `main` at `6d6e62b43`, 2026-12-10. Motivation is in proposal.md.

| Area | Lines | Note |
|---|---|---|
| `src/` C++ | 259,500 | 49,600 comment-only lines (19%) |
| `qml/` | 120,800 | 14,000 comment-only lines (12%) |
| `tests/` C++ | 137,100 | out of scope |

What each lens found:

- **Duplication.** Repeated 8-line windows are 2.3% of C++ code lines (5,600) and 2.5% of QML (2,100). Allowing renamed identifiers raises C++ to 3.0%. The clusters are few and named in tasks.md.
- **Comments.** Of 63,600 comment lines, an estimated 15,000 fail the CLAUDE.md comment rule. The estimate comes from 77 sampled blocks; blocks of 2-3 lines were not sampled.
  - Blocks of 7 lines or more are 43% of comment lines. Every sampled one held a real fact; what fails is drafting history around it. History wording appears in 2% of 2-3 line blocks and 76% of blocks over 50 lines.
  - About half of 45 sampled one-liners restate the next line.
  - The 20 per-subsystem logging headers are 61% comment (945 of 1,541 lines), each repeating what `logtags.h` and `LOGGING.md` already say.
- **Improbable edge cases.** About 20 sites call themselves belt-and-braces; six were read, each 1-8 lines of code. The mass is in mechanisms a search cannot judge: 735 retry lines (220 in `src/ble`), 965 stale/generation-guard lines, 776 `QPointer` guards (545 in `src/remote`), 74 `QTimer::singleShot` calls.
- **Libraries.** Qt MQTT, mjansson/mdns, QuaZip and Fuse.js are already used. The one hand-rolled protocol of size is HTTP: 5,073 lines in the `shotserver` family, with header parsing at 12 sites in 5 files.
- **Dead code.** Not measured.

## Goals / Non-Goals

**Goals:**

- Fewer lines to read per subsystem, with behaviour unchanged.
- Every removal traceable to a ledger entry that says why it was safe.

**Non-Goals:**

- Splitting large files. It helps reading but removes nothing.
- Reducing `tests/` for its own sake. CLAUDE.md measures that as worth under a second of build time. A test goes only with the shipped code it alone covers, which includes shipped code that nothing but tests calls.
- Performance work. The simplify skill's efficiency lens is dropped because it does not remove code.
- Pruning `openspec/changes/archive/`.
- Code inside a platform guard that the macOS build does not compile. The local build cannot verify its removal.

## Decisions

**1. Ledger before edits.** The survey writes `ledger.md` in this change directory: subsystem, lens, location, lines removable, risk class, evidence, status, pull request. Nothing is edited from a finding that is not in the ledger.
Alternative: fix as found. Rejected because finder output overstates, and a second read of each candidate is cheaper before the edit than after.

**2. One lens per pull request, and one subsystem where the cuts need reading.** This is the one-concern rule from `CONTRIBUTING.md`, and it makes each pull request checkable by one method. Comment trims go a few related subsystems at a time, about 2,500 to 3,500 lines, so the cuts can still be read (revised 2026-12-13 from one subsystem each, which would have meant eleven pull requests). Dead code goes in a single pull request (decided 2026-12-10): every row is checked the same way, by a search for the removed name, and splitting it would multiply the audit and review rounds without making any row easier to check.
Alternative: one pull request per subsystem across all lenses. Rejected because a comment-only pull request can be verified mechanically and a mixed one cannot.

**3. Comment-only pull requests are verified by a comment-stripped diff.** A script strips comments from the before and after trees; the diff must be empty. Review then only has to confirm that no fact was lost.

**4. What a comment trim keeps and cuts.** Keep: the fact code cannot state, every source (file and line, QTBUG, issue), every measurement, labels on anonymous QML items. Cut: how the code came to be, what an earlier version did, what a review found, the same point restated, a one-liner that names the next line. Cut history is not moved anywhere; git has it.
Order: the logging headers first, then blocks of 7 lines or more by subsystem mass.

**5. Three classes for a defensive mechanism.**

| Class | Test | Action |
|---|---|---|
| Evidenced | Cites a field log, issue or reproduction that still applies | Keep |
| Unreachable | Reading every caller shows the case cannot occur | Remove; the pull request lists the callers |
| Improbable | Reachable, but nothing shows it has happened | Ledger entry; removed only when approved by name |

A citation whose premise the design has since moved past counts as no citation. Removing an improbable case changes behaviour in that case, so approval is per item and never inferred from another.

**6. An extraction must be clearer than the copies.** From the simplify skill's fix criteria: no clever one-liners, no broad abstraction to save lines, no merging of functions that only look alike. Before changing a shared name, search QML, string literals, `.rep` files, tests and the Java and Swift bridges.

**7. The HTTP question is a spike with a written finding.** It answers: does `QHttpServer` build on all five platforms, does it cover TLS, WebSocket upgrade, streamed uploads and the auth flow, and how many lines would go. Adoption is its own change.

**8. Verification per pull request.** Qt Creator build (which includes the QML lint gate) and the full test suite, plus reading the `text-invariants` run. A comment-only pull request instead shows a comment-stripped diff with no code differences, which proves the compiled code is unchanged, so it needs no build or suite run. A QML change that touches a delegate or its base type also needs the affected screen opened.

**9. Progress is net lines removed from `src/` and `qml/`,** counted by the same scripts that produced the baseline and recorded in the ledger per pull request. No target is set: only the comment and duplication estimates exist, and both are rough.

## Risks / Trade-offs

- [Dead-code finder reports code that QML, a string dispatch, a `.rep` file or JNI still reaches] → Each candidate is searched across QML, string literals, `.rep`, Java and Swift before it enters the ledger as removable.
- [A comment trim drops a fact someone needs] → Sources and measurements are never cut; pull requests are sized so the cuts can be read.
- [A branch judged unreachable is reachable] → The pull request lists every caller read. Where the proof is not complete, the item is classed improbable instead.
- [Estimates rest on small samples] → The survey replaces them with per-subsystem counts before work is ordered.
- [Wide edits collide with feature branches] → Small pull requests, and a subsystem with an open pull request waits.

## Open Questions

- None open. The subsystem order was settled by the ledger's counts (task 1.6).
