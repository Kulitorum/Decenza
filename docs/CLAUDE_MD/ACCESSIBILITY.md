# Accessibility

## Adding a control

Give every action a logical focus position, a translated name, an accurate role
and a working activation path. Start with [AccessibleButton](../../qml/components/AccessibleButton.qml),
[AccessibleMouseArea](../../qml/components/AccessibleMouseArea.qml) or
[AccessibleTapHandler](../../qml/components/AccessibleTapHandler.qml).

| Control | Check |
|---|---|
| Qt Switch, CheckBox or RadioButton | Keep Qt’s built-in accessible activation. A custom `toggle()` call can change the display without firing the `onToggled` save handler. |
| Custom button or toggle | Expose focus, state and press action. For toggles handle both press and toggle. Route touch, keyboard and accessible activation to the same action. |
| Text field | Use a labeled shared field. Verify that typing and clearing update the accessible value. Avoid exposing protected text. |
| Combo box | Use the field label as its name. Keep the selected value separate. |
| List row | Summarize row content and expose its primary action. Keep independent child controls reachable. Ignore redundant decorative text. |

Describe long-press or double-tap actions in `Accessible.description` or the
component’s `accessibleDescription`. Avoid overlapping accessible targets or
ignoring an ancestor of an interactive child. Check that an open selection list
is reachable and focus returns to its trigger when dismissed.

## Keyboard and focus

- Provide logical forward and reverse Tab navigation, including the last-to-first
  transition. Check `activeFocusOnTab` independently of `Accessible.focusable`.
  Skip hidden and disabled controls. Handle changing delegate counts.
- Set initial focus when the page is ready or the dialog opens. Keep modal
  focus within the dialog. Use `Qt.TabFocusReason` when moving by keyboard.
  See [list focus and input](QML_GOTCHAS.md#text-and-controls).
- Check Enter and Space on custom controls. Verify a single activation and a
  visible focus ring. On macOS, check system keyboard navigation settings first.

## Speech and live values

[AccessibilityManager](../../src/core/accessibilitymanager.cpp) routes announcements
to platform accessibility or the configured speech fallback. Use
[LiveAnnouncer](../../qml/components/LiveAnnouncer.qml) for changing readouts and
[LiveOperation](../../qml/components/LiveOperation.qml) for operation milestones.
Call `LiveAnnouncer.readoutFocusChanged` on focus change. Keep focused-value
speech coordinated with extraction announcements to avoid reading values twice.

## Wasm and device verification

The browser’s **Enable Screen Reader** action is local to that document.
Use the accessible action or DOM click because the button can be clipped.
Reactivate after reload. Forcing the accessibility tree on for everyone caused
memory problems during iPhone zoom tests. Check zoom with accessibility active.

Exercise swipe order, values, secondary actions, modal dismissal and changing
readouts with TalkBack or VoiceOver when relevant. A desktop tree inspection
cannot establish mobile speech behavior. See the
[announcement](../../tests/tst_accessibility_announcements.cpp) and
[remote accessibility](../../tests/tst_remoteaccessibilitymanager.cpp) tests.
