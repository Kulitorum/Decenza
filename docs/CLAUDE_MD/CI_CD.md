# CI/CD (GitHub Actions)

[Pull request checks](../../.github/workflows/text-invariants.yml) run build-free checks on matching paths. Read the results even when GitHub allows merging. PRs do not automatically build the application or run the full suite. See [validation](../../CONTRIBUTING.md#validation).

## Test builds

Use [Qt Creator](../../CLAUDE.md#building) for routine development. Recommend a CI build when it offers meaningful validation unavailable locally. Dispatch GitHub Actions builds only when requested. A request for a test build means GitHub Actions with publishing disabled unless specified otherwise.

Use a **branch** for a test build. A `v*` tag publishes even with `upload_to_release=false`. Select the requested platforms in one run.

Choose `linux` for the suite. It retries failures and reports retry-only passes.
Linux builds a stub for embedded Tailscale. Check the real path on a target
with [`ENABLE_TSNET`](../../CMakeLists.txt) enabled.

```bash
gh workflow run release.yml --repo Kulitorum/Decenza --ref <branch> -f platforms=android,linux -f upload_to_release=false
gh run list --repo Kulitorum/Decenza --workflow release.yml --limit 5
gh run watch <run-id> --repo Kulitorum/Decenza
gh run view <run-id> --repo Kulitorum/Decenza --log-failed
```

Runs with the same ref and platform selection cancel older in-progress runs. App package artifacts, including IPAs, have one-day retention. Tag builds retain iOS dSYMs for 90 days. See [symbolication](IOS_CRASH_SYMBOLICATION.md).

## Workflows

[release.yml](../../.github/workflows/release.yml) owns platform names, runner
images, toolchain versions, signing and artifact paths. Its planning job
validates the requested platforms before SDK setup. Use `all`, `wasm` for the
producer alone, or a list such as `android,linux`.

Each native package uses the matching Wasm deployment. Start with the producer
logs if several packaging jobs fail together. Check the package identity,
module recipe, manifest and checksum before reusing artifacts. Native and
Wasm QML inventory checks inspect their own generated manifests. See
[platform setup](PLATFORM_BUILD.md) for the split between iOS compilation and
Xcode packaging.

### Nightly sanitizers

[The nightly workflow](../../.github/workflows/nightly-sanitizers.yml) runs
separate Linux ASan and UBSan builds. It builds native tests with the browser
bundle disabled. Registration and lint use `decenza_qml_metadata`. A passing
run cannot establish app linking, packaging or device behavior.

### Caches

The [compiler-cache action](../../.github/actions/setup-compiler-cache/action.yml)
installs the wrapper even for a cold build. Dispatch with `use_cache=false`
to skip restoring and saving compiler entries. Qt installation caches are
separate. Check eviction pressure across all jobs before increasing a cap.
[Cache pruning](../../.github/workflows/prune-caches.yml) owns retention and
cleanup of superseded generations and deleted refs.

## GitHub Secrets

### Android
- `ANDROID_KEYSTORE_BASE64` — Base64-encoded `.jks` keystore
- `ANDROID_KEYSTORE_PASSWORD` — Keystore password

### iOS

For app and widget signing, renewal and App Store Connect credentials see [iOS CI setup](../IOS_CI_SETUP.md).

### macOS
- `MACOS_DEVELOPER_ID_P12_BASE64`, `MACOS_DEVELOPER_ID_P12_PASSWORD` — Developer ID cert
- `APPLE_ID`, `APPLE_ID_APP_PASSWORD` — For notarization

## Publishing releases

Review the [outstanding beta checks](../plans/2026-12-29-device-checks.md) when preparing the next release.

[release.yml](../../.github/workflows/release.yml) publishes on a `v*` tag or explicit `upload_to_release=true`. The planning job requires an existing GitHub Release before any publishing builds start. A branch dispatch with uploads enabled targets the version in CMake and skips the version-code increment. Use the tag for releases to avoid duplicate build numbers.

### Version and notes

Set the display version in `project(Decenza VERSION …)` in `CMakeLists.txt`. Local builds use `versioncode.txt` unchanged. Tag jobs derive the same next build number. The [Android publisher](../../scripts/publish_android.py) reserves the number on `main` before uploading the APK, then updates the release notes. A failed upload can leave a reserved number. CMake generates `version.h`, `android/AndroidManifest.xml` and `installer/version.iss` from templates.

1. Verify that `origin` and the GitHub CLI both target `Kulitorum/Decenza`. Fetch and inspect the intended release commit without changing your working tree. Confirm its SHA matches the fetched `origin/main`, check its display version and review the changes since the previous release. Stop on a discrepancy.
   ```bash
   git fetch origin
   git rev-parse origin/main
   git show --no-patch --oneline <verified-sha>
   git show <verified-sha>:CMakeLists.txt | head
   gh release list --limit 5
   git log <previous-tag>..<verified-sha> --oneline
   ```
2. Lead with the biggest changes users can try now. Keep user-visible fixes, grouping related symptoms into short bullets below the highlights. Put hardware preparation near the end, stating what remains untested. Keep upgrade instructions and a direct APK link for browsers that cannot display Assets, `https://github.com/Kulitorum/Decenza/releases/download/vX.Y.Z/Decenza_X.Y.Z.apk`. Omit routine internal changes.
3. Save the notes locally and check the remote tag. Stop if the lookup fails. For an annotated tag compare its peeled commit (`^{}`), otherwise compare the direct SHA. Stop on an unexpected mismatch.
   ```bash
   git ls-remote origin 'refs/tags/vX.Y.Z' 'refs/tags/vX.Y.Z^{}'
   ```
4. **Publish the notes on GitHub before the build starts.** For an [existing release](#existing-releases), complete the notes and tag steps below before continuing to step 5. For a new release, supply the notes when creating it. If the tag is absent, use `--target <verified-sha>` to create it. For an existing verified tag without a release, **replace** that option with `--verify-tag`.
   ```bash
   gh release create vX.Y.Z --target <verified-sha> --title "Decenza vX.Y.Z" --prerelease --notes-file <notes-file>
   gh release view vX.Y.Z --json tagName,isDraft,isPrerelease,url
   ```
5. Recheck the remote tag and release visibility. Match the `release.yml` run
   by tag, commit SHA and intended platforms. A branch test on the same SHA does not count.
   If no release run started, dispatch on the verified tag with `platforms=all`.
   Verify each asset and the iOS upload to App Store Connect for [TestFlight](../IOS_TESTFLIGHT_SETUP.md).
6. After Android publication, compare the published notes with the saved copy and verify the `Build:` line against the built APK and freshly fetched `origin/main:versioncode.txt`. Resolve discrepancies before another release.

### Existing releases

When reusing a prerelease version, moving the tag starts the build. Publish the notes first so users can see what’s coming before any new download appears. The Android publisher updates the build number automatically, so the person or AI preparing the release need not wait for the build to edit the notes.

1. Confirm the current tag SHA, proposed SHA, release visibility, notes and version code. Get explicit approval to replace the tag.
2. Copy the published `Build:` line unchanged into the revised notes. Identify features that require the upcoming build.
3. Update the release and read it back. Verify the notes, current build line and prerelease visibility. If the edit or verification fails, stop before moving the tag or dispatching a build.
   ```bash
   gh release edit vX.Y.Z --notes-file <notes-file>
   gh release view vX.Y.Z --json tagName,isDraft,isPrerelease,body
   ```
4. Recheck the remote tag and move it only if it still matches the approved old SHA. Continue with the publication checks in steps 5–6 above.

Before retrying a failed publishing job, confirm the run SHA still matches the remote tag and no newer build has superseded its number. Retry only failed jobs and repeat the publication checks.

### Auto-Update System

[UpdateChecker](../../src/core/updatechecker.cpp) checks hourly when automatic checks are enabled outside iOS. It takes the first eligible entry in the [release list](../../src/core/githubreleaseclient.cpp), skipping drafts and, unless opted in, prereleases. It compares display versions first. For repeated builds of one version it needs the build number in the release notes.

### Promoting a pre-release to stable

Mark the intended stable release as latest for GitHub links. Promotion reuses the published artifacts.

```bash
gh release edit vX.Y.Z --prerelease=false --latest
```
