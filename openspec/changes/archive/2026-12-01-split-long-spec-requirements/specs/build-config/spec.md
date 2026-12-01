## MODIFIED Requirements

### Requirement: Debug Builds Are Instrumented By Default
Desktop Debug builds made with a single-configuration generator (Ninja or Makefiles) SHALL enable AddressSanitizer automatically, and UndefinedBehaviorSanitizer too except under MSVC, so ordinary local development exercises the instrumentation rather than requiring a special configuration nobody remembers to use. Release builds SHALL be untouched.

#### Scenario: Developer builds Debug
- **WHEN** a developer configures a desktop Debug build with a single-configuration generator and no sanitizer flags of their own
- **THEN** ASan is active, UBSan is active unless the compiler is MSVC, and the application reports at startup which sanitizers are on

#### Scenario: Release build
- **WHEN** a Release build is configured
- **THEN** no sanitizer flags are added and runtime performance is unaffected

## ADDED Requirements

### Requirement: Auto-Enabled UBSan Recovers, Explicit UBSan Halts
UBSan SHALL be in recovering mode for these auto-enabled builds (it reports and continues, so a finding does not halt a debugging session), while an explicit `-DENABLE_UBSAN=ON` SHALL give the halting mode CI uses.

#### Scenario: Finding in an auto-instrumented Debug build
- **WHEN** undefined behaviour occurs in a Debug build whose UBSan was enabled automatically
- **THEN** UBSan reports it and the application keeps running

#### Scenario: Finding with UBSan requested explicitly
- **WHEN** undefined behaviour occurs in a build configured with `-DENABLE_UBSAN=ON`
- **THEN** UBSan reports it and the process halts
