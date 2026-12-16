# Changelog

## 1.0.15 / Motion 1.0.13 (2026-12-16)

- **Phase 2 event-driven idle reduction:**
  - **26H2 native full-edge skip (25 Hz → 0 Hz while hidden):** Helpers and
    Motion coordinate via nonce-validated `FloatingDock.EdgeRequest.v1` /
    `FloatingDock.NativeFullEdge.v1` properties; once Helpers confirms unclipped
    integrated 26H2 geometry and Motion verifies an unobstructed bottom strip
    across 5 hit-test points, Motion stops its 40 ms hidden edge timer until
    geometry, Z-order, top-level show events (`EVENT_OBJECT_SHOW`), or mode
    changes require fallback. 25H2 (`clickThroughTaskbar=1`) and `left` retain
    the 40 ms path unchanged.
  - **Display-off and inactive-desktop pause (all builds):** Motion listens to
    `GUID_CONSOLE_DISPLAY_STATE` and `EVENT_SYSTEM_DESKTOPSWITCH` (`UOI_IO`) to
    pause edge polling while the display is off or the desktop is inactive
    (lock/secure desktop), recovering via a dedicated 1,000 ms guard timer.
  - **Helpers event-driven watch separation:** Moves layout and region updates
    onto `SizeChanged`, `FloatingDock.RevealSettled.v1`, slide, and window
    events, relaxing steady reconciliation from 250 ms to 2,000 ms (hidden) and
    1,000 ms (shown) while keeping the lightweight button-only probe for
    `dragHoverShowDesktopMs` when enabled.
- **Verification & guards:** Added `-ldwmapi` to Motion `@compilerOptions`,
  expanded static idle-watch/teardown guards in `tests/check_presets.py`, and
  grew portable policy tests in `tests/regression.cpp` to 232 checks.

## 1.0.14 / Motion 1.0.12 (2026-12-16)

- **Low-power Phase 1 optimizations:**
  - Helpers skips redundant GDI region creation and combination in
    `UpdateIntegratedWindowRegion` when the 26H2 geometry, DPI, generation, and
    owned region match the cached key.
  - Helpers validates steady single-window panel holds (Start, Search, Quick
    Settings, Overflow) by tracked HWND/PID/TID/visibility/cloaking on the
    100 ms safety timer before falling back to full panel discovery, with
    periodic 400 ms reconciliation preserved.
  - Motion consolidates redundant per-tick `GetWindowRect`/`MonitorFromWindow`/
    `GetMonitorInfoW` queries into `ReadTaskbarGeometry` and distinguishes
    fullscreen, maximized, snapped, desktop, and shell covers in
    `ClassifyCover` while keeping the 40 ms/500 ms edge intervals intact across
    25H2 and 26H2.
- **C++ memory & lifetime safety hardening:**
  - Re-validate generation, UI thread, `TrayUI` change epoch, and teardown state
    after reentrant `WindowFromPoint`/`WM_NULL`/hit-test calls in Motion.
  - Harden `PartShift::Restore`, `SetWindowRgn` handle ownership,
    `FindTaskListWndSite` 21-slot boundary reads, integer overflow guards, and
    module pinning (`GET_MODULE_HANDLE_EX_FLAG_PIN`) on exceptional teardown
    unregistration failure.
  - Expand static safety guards in `tests/check_presets.py` and portable policy
    tests in `tests/regression.cpp` (175 checks total).
- **Baseline harness & backlog:** Added read-only `scripts/measure-baseline.ps1`
  and `docs/BACKLOG.md` (Phase 2 measured power work and Phase 3 standalone Rust
  dock backlog).

## 1.0.13 / Motion 1.0.11 (2026-12-15)

- **25H2 separate-tray crash (build 26200.9974):** Fix a null
  `CompositeTransform` crash in `PartShift::Apply` by retaining a strong
  reference and checking it before writing `TranslateX`. Add regression
  guards for transform lifetime, ownership, restoration and inline
  `weak_ref::get()` dereferences.

## 1.0.12 / Motion 1.0.11 (2026-12-14)

- **Smoother reveal:** Motion uses `cubic-bezier(0.22,1,0.36,1)` to ease the
  dock up from the bottom edge, including the approach to the Expressive
  overshoot. The hide curve is unchanged. Motion sets the
  base `Translation` before stopping an animation to prevent snapback.
- **Expressive scale** uses the dock's height to size the pop so the dock and
  tray expand by the same number of pixels on each axis, regardless of how
  many icons are on the dock.
- **26H2 integrated tray (build 26300):** Helpers leaves the taskbar unclipped
  while hidden or while Motion has set `FloatingDock.RevealAnimating.v1`. When
  the reveal finishes, Motion clears the property and posts
  `FloatingDock.RevealSettled.v1` so Helpers can apply the resting region and
  refresh hot corners and flyout anchors immediately. Without Motion, Helpers
  still applies the region on show.
- **Quick Settings:** Only with `groupedDock` enabled, Explorer shares the
  `ControlCenterButton` bounds (or the tray bounds if unavailable) through
  `.fdshare`. Before first display, `ShellHost.exe` centers `ControlCenterWindow`
  horizontally on that anchor, clamping its position to the monitor work area
  while preserving Windows' Y coordinate and window size. The user32 placement
  hooks target only this window in `ShellHost.exe`. Explorer and the hidden-icons
  overflow panel have no placement hooks.
- **Language picker / IME:** Pass the clicked language button's bounds to
  `InputSwitch` as the anchor, including with left taskbar alignment. Keyboard
  switching and other non-click paths keep Windows' behavior.

## 1.0.11 / Motion 1.0.10 (2026-12-14)

- **26H2 submenu & flyout alignment:** Keep `Taskbar.TaskbarFrame` left-aligned
  (`HorizontalAlignment=Left`, `Margin=0`, `offsetX = 0`) in
  `styler-presets/taskbar-styler-mac-26h2.json` and center the combined dock
  and tray dynamically via `DockOffset = max((DockContainerWidth - DockRepeaterWidth - 6) / 2, 0)`
  with `SearchIconButton` using `Margin=0,$DockTopGap,0,$DockBottomGap`. This
  eliminates the `-offsetX` horizontal shift on Tray Overflow, Jump Lists, Task
  View desktop hover flyouts, and previews across resolutions and DPI scales.
- **Drag-hover Show Desktop (`dragHoverShowDesktopMs`, default 800 ms):**
  Holding a dragged file over either the Show Desktop button or the bottom-right
  screen corner toggles Show Desktop once without stealing mouse capture or
  interrupting OLE drag-and-drop.
- **Helpers 1.0.11 reliability & geometry fixes:** Separate original, applied,
  and external `SetWindowRgn` ownership so live dock/tray updates (`A -> B`)
  never discard new click bounds; validate single-generation 26H2 geometry
  snapshots against contradictory nested-tray frames; guard diagnostic WinRT
  reads and callbacks; respect actual `root.HorizontalAlignment()` in
  `MeasureIntegratedRootGeometry`; replace `SendMessageCallbackW` raw DLL
  callbacks with safe async close checks; clamp Quick Settings to the active
  monitor work area; clean up UI timers and subclass on `WM_NCDESTROY`.
- **Motion 1.0.10 reliability & 26H2 motion fixes:** Isolate UI-thread
  animation state and HWND generations; guard unload opacity recovery and
  deferred attention `TrayUI*` lifetime; pass persistent globals to
  `SetFunctionHook` and reset reload state in `Wh_ModInit`; handle 26H2 nested
  tray scale-pop, edge-poll fullscreen checks, and pending hide resume
  consumption.
- **Safe ABI & symbol lifecycle:** Drop blind `0x10` `FrameHeight` offset
  fallbacks on unknown builds (fall back safely to native taskbar), reuse a
  single `taskbar.dll` handle across retries, and separate per-capability
  readiness.
- **Automated verification (`tests/`):** Added `tests/run.py`,
  `tests/regression.cpp` (65 C++ checks including 26H2 trace replay), and
  `tests/check_presets.py` (preset contract & hook-safety guard).

## 1.0.9 (2026-10-17)

- Recover by themselves after a Windows update. A new taskbar.dll needs new
  symbols; when Windhawk could not download them at sign-in (no network
  yet), both mods failed to initialize and stayed off until reloaded, so the
  dock lost its animation and layout. Now a mod that resolves no symbol at
  all stays loaded and retries in a background thread after 10 s, 30 s and
  60 s, then every 2 minutes for about two hours. Once the symbols resolve it
  applies its hooks and the dock's initial state. A partial lookup failure,
  which means an incompatible build, still fails initialization as before.
- Helpers also retries the SystemTray.dll lookup for one-click panel
  switching when it failed, instead of giving up until the next reload.
- Unloading while a retry is pending stops the thread before cleanup.
  See `docs/verification-1.0.9.txt`.

## 1.0.8 (2026-10-08)

- Stop app notifications from pinning the dock. When an app flashes its
  taskbar button, Windows kept the taskbar up until that app was activated
  or closed. Motion now hides it after *Attention reveal duration* (3000 ms by
  default; 0 keeps the Windows behavior). The button keeps its highlight, and
  mouse hover and open menus still keep the dock up.
- Give each app one reveal per notification. Apps that keep flashing repeat
  their reveal request every 2 to 10 s; repeated requests from an app whose
  reveal is over are dropped until it stops flashing or stays quiet for 15 s.
  Another app's notification still gets its own reveal.
- Hook `TrayUI::Unhide` by address so the TrayUI interface lookup used by the
  whole-edge reveal keeps working.
- Helpers' behavior is unchanged from 1.0.7; its version follows the pair.
  See `docs/verification-1.0.8.txt`.

## 1.0.7 (2026-10-06)

- Require an open taskbar XAML menu presenter before recognizing an owned
  XAML popup as a menu. Preserve Win+X keyboard entry and right-click menus.
- Coalesce XAML popup events before checking their content. An idle popup
  without menu content does not start full panel discovery or a panel hold.
- Remove the unused process creation timestamp and its query; retained
  process handles still protect the cache against PID reuse.
- Label panel request generations as `request=` in diagnostic logs, keeping
  the shared hold-session epoch distinct. Remove leftover blank lines.
- Clarify the E5 bridge result, conditional Task View resume and the limits
  of the geometry cache measurements in the 1.0.6 report. Record focused
  1.0.7 verification and the remaining native tooltip coverage gap.
- Motion's behavior is unchanged from 1.0.6; its version follows the pair.

## 1.0.6 (2026-10-06)

- Stop periodic panel discovery while idle. Coalesce shell window events and
  use a 100 ms safety check only during an active panel session.
- Install low-level input hooks only while a tray activation is deferred;
  keep native clicks intact if hook installation fails.
- Separate request IDs from dock hold sessions and recover a valid intercepted
  click exactly once when a transition times out.
- Reconnect the panel coordinator when Motion becomes available, and preserve
  the legacy Quick Settings path when the shared bridge is unavailable.
- Make the native `_Hide` hook optional and cache the primary taskbar context.
- Remove duplicate Quick Settings visibility polling, cache shell process
  identities and limit searches for missing optional XAML elements.
- Keep the 40 ms edge poll and reuse monitor geometry for a stationary cursor.
  Display changes and taskbar transitions invalidate that cache.
- Recognize taskbar-owned XAML menus, including Win+X on build 26200, and
  cancel a deferred activation when a newer Windows shortcut arrives.
- Verify 75 dock panel transitions plus recovery, cancellation, reload and
  native fallback cases. See `docs/verification-1.0.6.txt` for measurement
  scope and limitations.

## 1.0.5 (2026-10-06)

- Replace the five dock panels with one click and keep the dock visible
  throughout panel transitions and child-page interaction.
- Resume native auto-hide when the final panel closes, preserving the
  configured animation and hover behavior.
- Return from Quick Settings Wi-Fi, Bluetooth and audio output subpages
  with Escape; associate tray menus with their parent panel.
- Cancel stale deferred activation on outside clicks, Escape or newer input.
- Support delayed ControlCenter.dll loading and re-register hooks after
  mod reload; verify Explorer and ShellHost restart behavior.
- Set Windows alignment automatically to Center for the macOS layout and
  Left when that layout is disabled.
- Keep shortcut entry and Task View on native fallback paths. See
  [validation and scope](docs/verification-1.0.5.txt).

## 1.0.0 (2026-10-01)

First public release. Split from a single local mod (0.2 to 0.11.7) into:

**Taskbar Auto-Hide Motion 1.0.0**

- Timed Composition slide for reveal and hide (Material 3 emphasized curves);
  a reveal that interrupts a hide continues from where the taskbar is.
- Expressive scale profile: the dock and the system tray pop as they land,
  following a SwiftUI-style spring.
- Content fully transparent while hidden (no strip left on OLED screens).
- Reveal along the whole bottom edge with Taskbar Styler's click-through
  option, via Windows' own `TrayUI::Unhide`; never over full screen windows.
- The edge poll runs at 40 ms only while the taskbar is hidden and idles at
  500 ms otherwise.
- Configurable reveal and hide delays.

**Floating Dock Helpers 1.0.0**

- macOS-style layout: the tray right next to the centered dock, following
  their widths, moved with a RenderTransform. The click-through region is
  brought up to date once the moved parts have rendered, so a reveal right
  after loading isn't cut.
- Hot corners for Start and Show desktop, sized from
  the measured dock, tray and buttons instead of fixed values, and only while
  the taskbar floats above the screen edge.
- Quick Settings opens above the moved tray.
- Event-driven placement (size changes, reveal) with a 250 ms poll while the
  taskbar is shown, nothing while it's hidden.

**Presets**

- Taskbar Styler presets for the mac and left layouts, with
  6 DIP of room around the dock so the pop stays inside the click-through
  region. The padding inside the Start button is pinned (Width 53, Padding
  2,4,2,4): Windows widens it by 10 DIP when Explorer starts with left
  alignment, so switching layouts needs no restart. The dock and the tray
  have the same visible corner radius (10 DIP; the tray sets 16 because its
  background is drawn inside a 12 DIP transparent border).
- Taskbar height and icon size preset (72 px taskbar, 28 px icons).
