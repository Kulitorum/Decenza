# Navigation

## Adding a destination

[AppShell](../../qml/AppShell.qml) carries navigation requests and per-client
shell state. [SharedAppNavigation](../../qml/components/SharedAppNavigation.qml)
owns the stack. A page emits a request such as `AppShell.steamRequested()`,
`backRequested()` or `dismissRequested()`. Direct pushes from widgets bypass
transition guards and can create a second instance of the same destination.

1. Add the signal, the shared component, the destination handler and its
   `Connections` entry. Follow the existing `startNavigation` guard.
2. Check [OperationNavigationPolicy](../../qml/components/OperationNavigationPolicy.js)
   for reuse and replacement. An omitted history filter preserves the current
   search while `{}` clears it. A Settings request without a valid tab can
   preserve the current one.
3. Update [browser routes](../../qml/components/BrowserRouteHistory.js) when
   addressable. Exercise direct entry, Back, repeated taps, dirty drafts and
   an open popup. A covered page can keep its popup alive.

## Machine-driven navigation

Use `showOperationPage` for starts from the UI and the machine. Keep the
destination’s `objectName` aligned with the navigation policy. A new operation
can replace another operation or the screensaver. Completion and dismissal
should return to the appropriate existing page, including a covered review.

Keep Descaling on the stack beneath its rinse flushes and steam cycles.
When `MaintenanceService.snapshot.standIn` identifies a procedure profile,
show its page on every screen and suppress the espresso completion overlay.
Other screens use `following: true` and leave the page when the run ends.

Guard navigation during a transition without skipping completion handling.
Verify both an arriving phase and a stop while the stack is busy. A browser
leaving a page or closing its document does not own the host operation.

## Host versus client

Preparation state comes from `PreparationService`. The host owns weight
capture and operation decisions. The [steam auto-flush controller](../../src/controllers/steamautoflushcontroller.cpp)
owns the hardware countdown and rechecks state before stopping. The page
observes it. See [controller tests](../../tests/tst_steamautoflushcontroller.cpp).

Each client keeps its own stack and drafts. The native root handles quit
requests. The [Wasm root](../../qml/webclient/Main.qml) must not use them to
quit the host. For adding shared files see [shared UI](SHARED_UI.md).
