# build-config Specification

## Purpose
Records the Qt version, required Qt modules, platform deployment targets, and CMake configuration constraints that the Decenza build pins across all supported platforms (Windows, macOS, iOS, Android, Linux x64, Linux arm64). Bumps to Qt minor/patch versions and new platform requirements are recorded here so CI workflows, dev-machine installs, and `CMakeLists.txt` stay aligned.

## Requirements

### Requirement: iOS Minimum Deployment Target
The iOS build SHALL target iOS 18.0 as the minimum deployment target, matching Qt 6.12's minimum.

#### Scenario: iOS CMake configure
- **WHEN** CMake is configured for iOS
- **THEN** CMAKE_OSX_DEPLOYMENT_TARGET SHALL be 18.0 and the generated app project SHALL carry that minimum
- **AND** bundled widget target settings SHALL be compatible with installation and operation on iOS 18

#### Scenario: A device below the floor is not treated as validated
- **WHEN** the deployment target exceeds the OS supported by an available test device
- **THEN** validation SHALL name the device/OS actually used or explicitly record the remaining hardware validation hold
- **AND** a successful build SHALL NOT be represented as successful device validation

### Requirement: No New Qt Policy Warnings
The build SHALL produce zero CMake Qt policy warnings during configuration.

#### Scenario: Clean CMake configure on any platform
- **WHEN** CMake configure runs on any supported platform
- **THEN** no `QTP` policy warning lines appear in configure output; any policy a Qt release
  introduces that would warn is set explicitly in `CMakeLists.txt`

### Requirement: Verification Does Not Wait For A Release Tag

The project SHALL verify changes before they reach a release tag: developer builds SHALL fail on compiler diagnostics, the sanitizer suite SHALL run on Linux on a nightly schedule, and all six platforms SHALL be buildable on demand from any pushed branch through the release workflow. This requirement does not require per-pull-request CI; the `change-verification` capability holds the evidence for that decision.

#### Scenario: Change is verified before it reaches a tag
- **WHEN** a change is developed
- **THEN** enabled diagnostics fail the author's own build, the full suite is run locally before the pull request, and a toolchain the author did not compile on can be covered by dispatching the release workflow for that platform on the branch

#### Scenario: Release workflows keep their existing role
- **WHEN** a release tag is pushed
- **THEN** the release workflow's six platform jobs build and upload artifacts exactly as before, unchanged by any verification workflow

### Requirement: Debug Builds Are Instrumented By Default
Desktop Debug builds made with a single-configuration generator (Ninja or Makefiles) SHALL enable AddressSanitizer automatically, and UndefinedBehaviorSanitizer too except under MSVC, so ordinary local development exercises the instrumentation rather than requiring a special configuration nobody remembers to use. Release builds SHALL be untouched.

#### Scenario: Developer builds Debug
- **WHEN** a developer configures a desktop Debug build with a single-configuration generator and no sanitizer flags of their own
- **THEN** ASan is active, UBSan is active unless the compiler is MSVC, and the application reports at startup which sanitizers are on

#### Scenario: Release build
- **WHEN** a Release build is configured
- **THEN** no sanitizer flags are added and runtime performance is unaffected

### Requirement: Instrumented Builds Are Identifiable At Runtime

The application SHALL report at startup which sanitizers are active, and SHALL make instrumentation state available to code that sizes memory thresholds. Instrumentation state SHALL NOT be determined from compiler macros alone.

#### Scenario: Startup on an instrumented build
- **WHEN** the application starts in a build with sanitizers enabled
- **THEN** it logs which sanitizers are active, so a clean run is known to mean something

#### Scenario: Memory ceiling under instrumentation
- **WHEN** a subsystem enforces a memory ceiling
- **THEN** the ceiling is scaled for instrumented builds rather than firing on ASan's overhead

#### Scenario: Macro-only check is insufficient
- **WHEN** a GCC build is instrumented with UBSan
- **THEN** the state is still detected, because GCC defines no macro for UBSan

### Requirement: Qt 6.12 as Build Framework
The system SHALL be built with the same released Qt 6.12 patch version across Windows, macOS, iOS, Android, Linux x64, and Linux arm64.

Every workflow, dev-machine install path, and active CMake reference SHALL agree on that version. Subsequent patch bumps within the series SHALL NOT introduce deployment-target, JDK, NDK, or module-list changes without investigating and documenting why they are required.

#### Scenario: Windows desktop build
- **WHEN** the developer configures CMake with the selected Qt installation as CMAKE_PREFIX_PATH
- **THEN** CMake finds all required modules and the project builds without errors

#### Scenario: CI platform build
- **WHEN** a release tag is pushed and GitHub Actions runs
- **THEN** each of the release workflow's six platform jobs installs the version in `qt-version.txt` via jurplel/install-qt-action@v4 and produces a successful build artifact
- **AND** nightly-sanitizers.yml installs that same version

#### Scenario: A cache key outlives the version it was populated for
- **WHEN** the pinned Qt version changes
- **THEN** every build cache key naming a Qt version SHALL be updated in the same change

#### Scenario: Android toolchain matches the installed Qt
- **WHEN** an Android build is configured
- **THEN** it SHALL use JDK 21 and compatible Gradle/Android Gradle Plugin versions for the selected Qt release
- **AND** the NDK revision SHALL be derived from Qt's toolchain rather than guessed
- **AND** the build SHALL produce a signed APK with the intended version metadata

### Requirement: Decenza Ships Stock Qt Runtime Binaries

The application SHALL be packaged against the Qt binaries the upstream installer provides, and SHALL NOT ship a patched Qt runtime artifact (platform plugin, jar, framework or library) in place of a stock one. Where an upstream bug is worth fixing, the fix belongs upstream, and the project SHALL wait for the release that carries it rather than fork.

#### Scenario: An upstream Qt bug affects the app
- **WHEN** a Qt defect is identified that degrades Decenza on some platform
- **THEN** the remedy SHALL be an upstream patch, a workaround in Decenza's own code, or an accepted
  known issue — not a patched Qt binary committed to this repository

#### Scenario: The decision is revisited
- **WHEN** field crash or defect reports show an unpatched upstream bug occurring at a rate that
  justifies packaging a binary again
- **THEN** the change that reintroduces one SHALL state the observed rate it is responding to, and
  SHALL restore the version-lock guard that fails the build on a Qt/artifact mismatch before the
  artifact is packaged

#### Scenario: A Qt upgrade lands
- **WHEN** the pinned Qt version changes
- **THEN** no step in any workflow SHALL replace a file in the installed Qt tree with one built
  elsewhere, so a bump cannot produce a package assembled from a mixture of Qt versions
- **AND** *removing* a stock Qt file for packaging reasons is explicitly permitted — the Linux and
  Linux-arm64 workflows delete unused SQL, image-format and position plugins before `linuxdeploy`
  runs, because those plugins pull external dependencies an AppImage cannot satisfy. Deleting a
  file cannot introduce a foreign version; substituting one can. The rule is about provenance, not
  about the Qt tree being read-only
- **AND** a Qt module compiled from source SHALL follow the new version on the next configure,
  with no change to any file in the repository

#### Scenario: A stale module source survives a Qt bump
- **WHEN** a build directory or a local source override still holds Qt module source from a
  different Qt version than the one CMake found
- **THEN** configure SHALL fail with an error naming both versions, rather than building against
  the mismatched source

#### Scenario: Qt has no matching module release
- **WHEN** the Qt version found has no matching release tag for a module compiled from source
- **THEN** configure SHALL fail with an error naming the Qt version and the module

### Requirement: Unmodified upstream Qt modules may be compiled in

A Qt module the open-source installer does not provide (such as Qt MQTT) MAY be compiled into the application from its unmodified upstream source. The source SHALL be fetched at the release tag matching the Qt version found at configure time, never from a version written into the repository, and the build SHALL fail at configure time if the fetched source declares a different Qt version.

#### Scenario: Module source follows the configured Qt
- **WHEN** the configured Qt version changes
- **THEN** the fetched module source moves with it, with no edit to the repository

### Requirement: Compiled Qt modules stay out of the repository

A compiled Qt module SHALL NOT be committed to the repository or placed in the installed Qt tree.

#### Scenario: Compiled module is kept out of the tree
- **WHEN** a Qt module is compiled from upstream source
- **THEN** the artifact is not committed or copied into the installed Qt tree

### Requirement: A Version Bump Records What It Inherits

A change that moves the pinned Qt version SHALL record which upstream fixes it relies on, with evidence from the released source or the upstream review system rather than documentation pages or release-note prose.

#### Scenario: A workaround is deleted because upstream fixed it
- **WHEN** a change removes a local workaround on the grounds that the upstream fix has shipped
- **THEN** it SHALL cite the evidence that the fix is present in the exact released version —
  the tagged source, or the review record showing the merge onto that release's branch
- **AND** a fix present only on `dev` or on a later series SHALL NOT be treated as shipped

#### Scenario: A workaround's upstream fix has not shipped
- **WHEN** a bump is taken while some workaround's upstream fix is still outstanding
- **THEN** the change SHALL state plainly what behaviour is given up and under what condition it
  would be restored, rather than removing the workaround silently

#### Scenario: A fix merged after the release branch was cut
- **WHEN** an upstream fix is merged to `dev` or a series branch after the release branch was cut
- **THEN** it is not in the release and SHALL NOT be treated as shipped

### Requirement: macOS Minimum Deployment Target
The macOS build SHALL set macOS 14.4 as its minimum deployment target, matching Qt 6.12's minimum.

#### Scenario: macOS package is produced
- **WHEN** the macOS app is configured and packaged
- **THEN** the effective deployment target and packaged minimum-OS metadata SHALL agree on macOS 14.4
- **AND** the release workflow SHALL NOT continue advertising a 13.0 deployment target

### Requirement: Qt Configuring Tool Version
Qt 6.12 builds SHALL use CMake 3.25 or newer as the configuring executable. This tool requirement SHALL be checked separately from the project's cmake_minimum_required policy baseline.

#### Scenario: Developer or CI configures the project
- **WHEN** a Qt Creator kit or CI runner configures a Qt 6.12 build
- **THEN** the actual CMake executable SHALL be version 3.25 or newer
- **AND** a lower policy-baseline declaration SHALL NOT be treated as permission to configure with an older executable

### Requirement: Android Target SDK Follows Qt
The Android build SHALL target the API level that the selected Qt release defaults to (37 for Qt 6.12.0) and SHALL keep minSdk 28. A target bump SHALL NOT ship until the platform behaviour changes it opts into are handled or explicitly accepted.

#### Scenario: Packaged manifest
- **WHEN** the Android package is built
- **THEN** its manifest SHALL declare targetSdkVersion 37 and minSdkVersion 28
- **AND** the compile SDK SHALL be at least the target SDK

#### Scenario: Older devices are unaffected
- **WHEN** the app runs on a device below Android 17
- **THEN** it SHALL install and behave as that device's Android version requires, with no new prompt

### Requirement: Android Local Network Access Is Requested
On Android 17 and later, the app SHALL declare `ACCESS_LOCAL_NETWORK` and request it at launch when any local-network feature is enabled (ShotServer, MQTT, remote access, a saved WiFi scale), or otherwise when the user first enables or uses one. Denial SHALL be reported visibly rather than failing as a timeout.

#### Scenario: Feature enabled before the upgrade
- **WHEN** the app launches on Android 17 with a local-network feature already enabled and the permission not yet decided
- **THEN** the app SHALL request the permission at launch

#### Scenario: Permission granted
- **WHEN** the user starts a LAN feature (WiFi scale scan or connect, ShotServer, MQTT, device migration, remote access) and grants the permission
- **THEN** the feature SHALL work as on earlier Android versions

#### Scenario: Permission denied
- **WHEN** the user has denied the permission
- **THEN** the app SHALL state which feature needs local network access and where to allow it
- **AND** BLE operation of the machine and scales SHALL be unaffected

### Requirement: Android Package Is Signed By Qt's Deployment Tool
The release APK SHALL be signed by androiddeployqt via `QT_ANDROID_SIGN_APK`, with keystore credentials taken only from the environment. No AAB SHALL be produced, since Decenza is not distributed through Google Play.

#### Scenario: Release build with credentials
- **WHEN** a CI release build runs with the keystore environment set
- **THEN** it SHALL produce exactly one signed APK and no AAB
- **AND** the repository SHALL contain no keystore password or machine-specific keystore path

#### Scenario: Release build without credentials
- **WHEN** a CI release build runs without keystore credentials
- **THEN** it SHALL fail rather than publish an unsigned artifact

### Requirement: Raised Platform Floors Are Explained
A release raising a supported OS minimum SHALL state the new floor, its cause, and the affected OS/device classes accurately.

#### Scenario: Qt 6.12 release communication
- **WHEN** the upgrade is released
- **THEN** release notes SHALL identify iOS/iPadOS 18 and macOS 14.4 as requirements inherited from Qt 6.12
- **AND** affected-device wording SHALL use OS compatibility rather than an inaccurate universal chipset cutoff
- **AND** the notes SHALL NOT claim that macOS users are unaffected

### Requirement: The Qt Version Has One Source

The Qt version the project builds against SHALL be written in exactly one file in the repository. CMake projects, build and packaging scripts, and CI workflows that pin a Qt patch version SHALL read it from that file rather than spell it themselves, so that moving to another Qt release changes the version in one place.

#### Scenario: A Qt patch bump
- **WHEN** the version in the single source file is changed
- **THEN** every CMake project that requires a Qt version, every build or packaging script that checks one, and every CI job that installs Qt or keys a cache or artifact on it SHALL use the new version without any other file being edited

#### Scenario: A version is hard-coded again
- **WHEN** a change adds a Qt version as a literal to a workflow, CMake file or build script outside the single source file
- **THEN** the per-PR text-invariants check SHALL fail and name the file and line

#### Scenario: A dated reference to an earlier Qt version
- **WHEN** a workflow, CMake file or build script must keep an earlier Qt version as a dated record, or a whole-line comment or prose document names one
- **THEN** the check SHALL NOT fail on it: a dated file and version are listed in the check's allowlist, and whole-line comments and prose docs are not checked

### Requirement: Apple Builds Use The Current SDK

The iOS and macOS release builds SHALL be produced with one Xcode version whose SDKs App Store Connect accepts for upload, written once in the release workflow. Moving to a newer SDK SHALL NOT raise the deployment floors or drop an architecture the app ships.

#### Scenario: App Store Connect raises its minimum SDK
- **WHEN** Apple requires uploads to be built with a newer iOS SDK, as it does with the iOS 27 SDK from April 2027
- **THEN** the iOS build SHALL use an Xcode that provides that SDK before the requirement takes effect

#### Scenario: One toolchain for both Apple jobs
- **WHEN** the release workflow builds iOS and macOS
- **THEN** both jobs SHALL select the same Xcode version from a single definition

#### Scenario: Deployment floors survive the SDK move
- **WHEN** the Apple builds move to a newer SDK
- **THEN** the iOS package SHALL still declare iOS 18.0 as its minimum, the macOS package macOS 14.4, and the macOS app SHALL still contain both `x86_64` and `arm64`

### Requirement: Auto-Enabled UBSan Recovers, Explicit UBSan Halts
UBSan SHALL be in recovering mode for these auto-enabled builds (it reports and continues, so a finding does not halt a debugging session), while an explicit `-DENABLE_UBSAN=ON` SHALL give the halting mode CI uses.

#### Scenario: Finding in an auto-instrumented Debug build
- **WHEN** undefined behaviour occurs in a Debug build whose UBSan was enabled automatically
- **THEN** UBSan reports it and the application keeps running

#### Scenario: Finding with UBSan requested explicitly
- **WHEN** undefined behaviour occurs in a build configured with `-DENABLE_UBSAN=ON`
- **THEN** UBSan reports it and the process halts
