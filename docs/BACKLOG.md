# Backlog

Phase 2 measures the cost of the existing C++ dock. Phase 3 evaluates a
standalone Rust dock only if the measurements or product requirements justify
it. Compare equivalent windows, drawing area, effects, and update policy.

## Compatibility contract

Preserve the following configurations in the current mods. Use them as
reference configurations when comparing prototypes.

- **Windows 11 25H2 (`nestedTray=0`)** — keep `clickThroughTaskbar=1`. Preserve
  `PartShift.element` as a weak reference and `PartShift.transform` as a strong
  `CompositeTransform` reference.
- **Windows 11 26H2 (`nestedTray=1`, integrated tray)** — keep
  `clickThroughTaskbar=0`, the left-aligned `Taskbar.TaskbarFrame`, the
  `FloatingDockHelpers.CenteredTray` tag, and the
  `FloatingDock.RevealAnimating.v1`, `FloatingDock.HideAnimating.v1`, and
  `FloatingDock.RevealSettled.v1` synchronization contract.
- **`left` layout** — keep `groupedDock=false` and `clickThroughTaskbar=1`.
- Keep the existing **40 ms hidden and 500 ms shown edge polling intervals**. Do not
  change either interval until repeatable measurements prove a reduction is
  safe on both Windows builds, including whole-edge reveal, click-through,
  drag-and-drop, and full-screen behavior.

Styler preset contracts are part of these invariants. Any proposed preset or
settings change needs a separate review before implementation.

## Phase 2 — Measured low-overhead improvements

Focus on **isolated per-process metrics** (`explorer.exe`, `ShellHost.exe`, and
Windhawk CPU time deltas, handle/thread stability, memory footprint, and
response reliability) rather than system-wide battery or wall-power energy
measurements, which are confounded by unrelated desktop processes and display
loads. Establish trace-disabled baselines on 25H2 and 26H2 with
`scripts/measure-baseline.ps1 -TraceState Disabled`. Use `traceToFile` only in
separate diagnostic runs to check skip/hit counters, and keep traced CPU samples
separate from trace-disabled comparisons.

- [ ] **Evaluate edge-trigger alternatives.** First verify which parts of the
  hidden taskbar edge receive native input on each build and layout. Only then
  prototype an input-window/first-contact wake path or a display/full-screen
  pause. Preserve the current intervals unless results show lower
  Explorer/ShellHost CPU overhead without missed reveals, delayed response,
  intercepted clicks or drags, or game focus loss. Keep reliable reactivation on
  display, foreground, DPI, and Explorer changes.
- [ ] **Make remaining updates event-led where safe.** Prefer size, display,
  visibility, and completion events for geometry and animation work. Keep
  recovery checks separate from active drag tracking, and retain a periodic
  reconciliation path wherever missed events could leave a panel or dock
  stuck.
- [ ] **Measure optional animation and low-overhead policies.** Compare smooth
  motion, scale effects, and Windows animation settings on Explorer/DWM overhead
  and responsiveness. Preserve the 25H2 shared transform and verify 26H2
  clipping completes before adopting any setting or default change.

For acceptance, alternate comparison order across repeated idle, panel-held, and
reveal/hide runs and verify consistent per-process CPU/handle/memory improvement
(or zero regression) alongside response and compatibility checks on both builds
(`mac` and `left` layouts). Keep current behavior on uncertain results. Static
tests do not replace Windows shell, input, and Explorer-restart checks.

## Phase 3 — Standalone Rust prototypes

Start with **Option C, a hybrid app dock beside the native Windows taskbar**.
Use it to test whether a separate process is useful before considering
**Option B, a full replacement dock**. Compare release builds with
equivalent work and measure per-process idle CPU time, handles, and memory.

### Option C — Hybrid app dock (first prototype)

Begin when Phase 2 shows a remaining need for independence and
duplicated app buttons and two entry points are acceptable.

- [ ] Build a small Rust launcher using public Windows APIs. Leave Windows'
  auto-hide setting under user control. Do not change taskbar settings, relay
  tray icons, or install global input hooks.
- [ ] Start with a separate screen edge or an explicit shortcut. Keep the
  native taskbar responsible for the tray, notifications, Quick Settings,
  language/IME picker, and native taskbar behavior.
- [ ] Measure startup, idle and active resource use, multi-monitor DPI and
  display changes, and clean shutdown. Verify the native taskbar remains
  usable and Explorer restart does not leave a stale dock.

Retain Option C only if the duplicate buttons and separate
entry points work for the intended use, the native taskbar remains intact, and
resource and responsiveness results meet project targets. Otherwise stop or
revisit the design before expanding features.

### Option B — Full replacement dock (deferred)

Proceed only if Option C cannot meet an agreed product requirement
and its parity gaps justify the added implementation and maintenance cost.
This option replaces the dock UI. Explorer still provides Windows shell
services.

- [ ] Define and test parity for app grouping, previews, Jump Lists and
  attention states. Include the system tray, hidden icons, Quick Settings,
  notifications, calendar, IME and language switching. Check administrator
  windows, DPI, multiple monitors, Explorer restart and shutdown recovery,
  full-screen games and OLED-safe hiding.
- [ ] Stage implementation behind explicit parity gates. Test tray
  registration, click and menu behavior, focus, restoration, and failure
  recovery before treating tray support as complete. Test Korean IME and
  administrator-app paths directly.
- [ ] Compare per-process CPU time, handle/thread counts, and memory only against
  an equivalent workload and include the new process, windows, rendering, and
  watchdog costs.

Replace the native taskbar workflow only after every agreed
feature has a documented pass/fail result on 25H2 and 26H2, including `mac`
and `left` placement where applicable, and startup, shutdown, and Explorer
recovery are reliable.

## Licensing

- Keep this project's GPL-3.0 license and existing MIT attribution notices
  intact.
- The prior PixelPerch review analyzed behavior and design without copying
  implementation code. If a prototype uses PixelPerch code or substantial
  portions of it, retain its MIT license and the notice `Copyright (c) 2026
  Rover1218`, and record the source and changed portions.
- If Option B or C reuses this project's code, review the applicable GPL-3.0
  scope and distribution obligations before distributing it. Do not assume a
  Rust rewrite changes the license of reused code.
