# QML gotchas

## Text and controls

- Use `TranslationManager.translate("section.key", "Fallback text")` in bindings
  and `Tr` for standalone text. The callable property tracks language changes.
  Reuse keys, `StyledTextField` and `ActionButton`.
- Assign either a complete font or its subproperties. Set the family when
  specifying individual attributes. Use `FontMetrics.advanceWidth(text)` in
  bindings. Mutating a shared `TextMetrics.text` during measurement can loop.
- Use plain or styled text for elision. Rich text ignores `elide`.
- Before reading a composing field on Save or Send, call `Keyboard.commit()`.
  Otherwise the last word can be missing on mobile. Register text fields with
  [KeyboardAwareContainer](../../qml/components/KeyboardAwareContainer.qml)
  where the keyboard can cover them.
- Use [DecenzaFileDialog](../../qml/components/DecenzaFileDialog.qml) and
  [DecenzaFolderDialog](../../qml/components/DecenzaFolderDialog.qml).
  They close Android pickers safely when a page is destroyed.
- For arrow-key navigation see [GeniusGrindDialog](../../qml/components/GeniusGrindDialog.qml).
  A new current row can already hold focus without a visible ring. Drop focus
  before retaking it with `Qt.TabFocusReason`. Move focus out before hiding the list.

## Unicode symbols in text — covered by a bundled fallback font

Use `Theme.fontFamilies` for the bundled symbol fallback. Check new characters with
[the glyph scanner](../../scripts/check_font_glyph_coverage.py). Allow for different
metrics on scripts that need platform fonts. U+FE0F requests emoji presentation.
Use [emoji and icon guidance](EMOJI_SYSTEM.md) for graphical controls.

## Bindings and scope

| Symptom | Check |
|---|---|
| A computed value stops updating | Read a notifying property in the binding. Invoking a C++ method alone creates no dependency on the state it reads. A JS assignment can replace the caller’s binding. |
| A default replaces zero or false | Use `??` for null or undefined. |
| A delegate loses roles | Adding `pragma ComponentBehavior: Bound` or a required property on a delegate or its base can hide implicit roles. Declare each role used, including `index` and `modelData`. Open all affected screens. |
| A property resolves to the wrong object | Inspect the exact diagnostic location and enclosing component. Qualify with the correct id. Check all uses of a newly introduced id for shadowing. |
| A singleton appears to be an ordinary component | Import its registered module. Avoid a second directory import of the same type. |
| A scrim renders opaque | Check scene-graph batching. If needed, apply opacity to the fill item alone so its children stay opaque. |
| A declaration fails on upgrade | Check inherited FINAL properties, reserved identifiers such as `native` and attached properties like `Window.window`. |

## C++ registration

Follow [shared UI](SHARED_UI.md) for host services. Register QML types in headers
with the module’s compile-time macros. Include the header directory and declare
module dependencies. An injected context property is invisible to static checks.

- For an existing app-owned instance, follow the `QML_FOREIGN` singleton wrappers
  in [contextsingletons_qml.h](../../src/core/contextsingletons_qml.h). Publish
  before use and let the object outlive the engine.
- For a factory on the class itself, a public default constructor (including a
  defaulted parent) can take precedence over `create()`. See the constructor
  guard in [WebDebugLogger](../../src/network/webdebuglogger.h). Combining
  `QML_UNCREATABLE` with a singleton can prevent construction altogether.
- If the type is registered but no instance exists, the type wrapper can still
  be truthy. Check availability or the member. Guard an absent type separately
  before dereferencing it. For a replaceable target use a stable proxy, forward
  the complete API and notify on replacement, including target constants.
- Avoid nested event loops and `processEvents()` from QML callbacks. Deferred
  deletion can invalidate the receiver mid-call. Complete longer work asynchronously.

## Lint and compilation

Use [the diagnostic report](../../scripts/qmllint_report.py) with current generated
metadata. A C++-only QML API change can leave the desktop lint stamp unchanged.
In that case, rebuild and run [`qmllint_check`](../../CMakeLists.txt) through Qt Creator.

Compare diagnostics by file and category. Fix unresolved types first.
A newly resolved type can expose more errors. Unexpected `QObject` members often
indicate an erased return or signal argument type. Check platform guards and
[registration tests](../../tests/tst_qmlregistration.cpp) before changing ceilings.

Declare properties before signals and give functions with typed arguments an
explicit return type, including `: void`. The [AOT declaration check](../../scripts/check_qml_aot_declarations.py)
explains the runtime fallback. See [build performance](BUILD_PERFORMANCE.md)
when callers still use stale signatures.

## Settings search

[The scanner](../../scripts/settings_search_index.py) reads [SettingsTabs](../../qml/components/SettingsTabs.qml)
and generates the [search entries](../../qml/components/SettingsSearchEntries.js).
When the desktop build regenerates a stale index, it fails once by design.
Review the diff, rebuild and commit the index with the source edit.

- Give [SettingsCard](../../qml/components/SettingsCard.qml) a stable `searchId`,
  literal translated title and description, and useful keywords. Use `shown`
  for runtime visibility and `availability` for platform or build conditions.
- For a conditional row use [SettingsSearchRegistry](../../qml/components/SettingsSearchRegistry.qml)
  so search sees the same condition. Give dynamically named or ambiguous controls
  a distinct translated `SettingsSearch.title` and an accessible name.
- Classify new tab types in `TYPE_CLASSES`. Verify the result opens the correct
  card and highlights the intended control.
