// ==WindhawkMod==
// @id              floating-dock-helpers
// @name            Floating Dock Helpers
// @description     macOS-style layout for a floating Windows 11 taskbar (tray next to the centered dock), hot corners for Start and Show desktop, Quick Settings that follows the tray
// @version         1.0.15
// @author          jinSeong-P
// @github          https://github.com/jinSeong-P
// @homepage        https://github.com/jinSeong-P/windhawk-floating-dock
// @license         GPL-3.0
// @include         explorer.exe
// @include         ShellHost.exe
// @architecture    x86-64
// @compilerOptions -lole32 -loleaut32 -lruntimeobject -lgdi32 -ladvapi32 -ldwmapi -lcomctl32
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Floating Dock Helpers

Completes a floating dock made with
[Windows 11 Taskbar Styler](https://windhawk.net/mods/windows-11-taskbar-styler)
(rounded, detached dock and tray with the *click-through* option). Ready-made
Styler presets are in the
[windhawk-floating-dock](https://github.com/jinSeong-P/windhawk-floating-dock)
repository, together with the *Taskbar Auto-Hide Motion* mod.

- **Tray next to the dock (macOS style).** The system tray sits right next to
  the dock and the pair is centered on the screen, following their widths as
  apps and tray icons come and go. Windows alignment is set to Center for this
  layout and Left when this layout is disabled.
- **Hot corners.** A floating dock leaves a gap between the screen corners and
  the Start / Show desktop buttons, so throwing the mouse into a corner no
  longer hits them. While the taskbar is shown, clicking the bottom left
  corner opens Start and clicking the bottom right corner shows the desktop.
  The corner areas are measured from the dock and the tray, and only exist
  while there is a gap below the dock.
- **Quick Settings follows the tray.** With the grouped dock, ShellHost
  centers Quick Settings over its button or the tray before showing it.
  Windows controls the height, width and vertical position.
- **Language picker.** Clicking the language button anchors the picker to
  that button. Keyboard shortcuts keep their normal behavior.

## Compatibility

- Prior testing covered Windows 11 25H2 (build 26200) at 175% scaling and
  26H2 (build 26300) at 100%. If Helpers cannot find the required parts,
  Windows keeps its existing layout.
- Primary monitor, bottom taskbar.

## Notes

- After a Windows update, if the new taskbar symbols can't be downloaded yet
  (no network at sign-in), the mod waits and retries for about two hours
  instead of staying off until it is reloaded.
- With a separate tray, Helpers uses a RenderTransform and refreshes the
  click-through region once the moved parts have rendered. On 26H2 with
  an integrated tray, Helpers waits for Motion's reveal to finish before
  applying the resting region. Without Motion it applies the region on show.
- *Diagnostic trace file* writes every decision to
  `%TEMP%\floating-dock-helpers.log` for bug reports.

Retrieving the existing taskbar XamlRoot is adapted from GPLv3 Windhawk
taskbar mods in the official ramensoftware/windhawk-mods repository.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- groupedDock: true
  $name: Tray next to the dock (macOS style)
  $description: Places the system tray next to the dock. Windows taskbar alignment is automatically Center when enabled, or Left when disabled.
- groupGapDip: 8
  $name: Gap between dock and tray (DIP)
- cornerTargets: true
  $name: Hot corners
  $description: Clicking the bottom left corner opens Start, the bottom right corner shows the desktop. Only while the taskbar is shown and floats above the screen edge.
- dragHoverShowDesktopMs: 800
  $name: Drag-hover Show desktop delay (ms)
  $description: Holding a dragged file over the Show desktop button or bottom-right corner for this long reveals the desktop (0 disables).
- traceToFile: false
  $name: Diagnostic trace file
  $description: Writes every decision to %TEMP%\floating-dock-helpers.log.
*/
// ==/WindhawkModSettings==

#include <windhawk_api.h>
#include <windhawk_utils.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <climits>
#include <cstdarg>
#include <cstdint>
#include <cwchar>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include <windows.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <uiautomationcore.h>

extern "C" IMAGE_DOS_HEADER __ImageBase;

#undef GetCurrentTime

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.System.h>
#include <winrt/Windows.UI.Input.h>
#include <winrt/Windows.UI.Xaml.Automation.Peers.h>
#include <winrt/Windows.UI.Xaml.Automation.Provider.h>
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Controls.Primitives.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Input.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/base.h>

// Narrow ShellHost-side support for Escape on Quick Settings advanced pages.
// Initialized only in ShellHost.exe; late-loaded ControlCenter hooks are
// applied after the loader returns and drained before unload.
namespace QsPanelEscape {
namespace detail {

using OnPreviewKeyDown_t =
    void (*)(void* page,
             winrt::Windows::UI::Xaml::Input::KeyRoutedEventArgs const& args);
using NavigateToAdvancedPage_t = void (*)(void* view,
                                          void* typeName,
                                          void* advancedPageInfo);
using ResetAdvancedPageFrame_t = void (*)(void* view);
using ControlCenterViewDestructor_t = void (*)(void* view);
using ControlCenterHide_t = void (*)(void* app, void* dismissArgs);
inline ControlCenterHide_t g_hideOriginal = nullptr;
inline void* g_hideTarget = nullptr;

inline OnPreviewKeyDown_t g_onPreviewKeyDownOriginal = nullptr;
inline NavigateToAdvancedPage_t g_navigateToAdvancedPageOriginal = nullptr;
inline ResetAdvancedPageFrame_t g_resetAdvancedPageFrameOriginal = nullptr;
inline ControlCenterViewDestructor_t g_controlCenterViewDestructorOriginal =
    nullptr;

inline void* g_onPreviewKeyDownTarget = nullptr;
inline void* g_navigateToAdvancedPageTarget = nullptr;
inline void* g_resetAdvancedPageFrameTarget = nullptr;
inline void* g_controlCenterViewDestructorTarget = nullptr;

inline HMODULE g_controlCenterModule = nullptr;
inline std::atomic<void*> g_advancedView{nullptr};
inline std::atomic<DWORD> g_advancedViewThreadId{0};
inline std::atomic<bool> g_enabled{false};
inline bool g_initialized = false;

constexpr wchar_t kControlCenterWindowClass[] = L"ControlCenterWindow";

constexpr wchar_t kOnPreviewKeyDownSymbol[] =
    L"?OnPreviewKeyDown@ControlCenterPage@implementation@ControlCenter@winrt@@QEAAXAEBUKeyRoutedEventArgs@Input@Xaml@UI@Windows@4@@Z";
constexpr wchar_t kNavigateToAdvancedPageSymbol[] =
    L"?NavigateToAdvancedPage@ControlCenterView@implementation@ControlCenter@winrt@@QEAAXUTypeName@Interop@Xaml@UI@Windows@4@UAdvancedPageInfo@34@@Z";
constexpr wchar_t kResetAdvancedPageFrameSymbol[] =
    L"?ResetAdvancedPageFrame@ControlCenterView@implementation@ControlCenter@winrt@@AEAAXXZ";
constexpr wchar_t kControlCenterViewDestructorSymbol[] =
    L"??1ControlCenterView@implementation@ControlCenter@winrt@@EEAA@XZ";

bool IsShellHostProcess() {
    wchar_t imagePath[MAX_PATH]{};
    const DWORD length =
        GetModuleFileNameW(nullptr, imagePath, ARRAYSIZE(imagePath));
    if (!length || length >= ARRAYSIZE(imagePath)) {
        return false;
    }

    const wchar_t* imageName = wcsrchr(imagePath, L'\\');
    imageName = imageName ? imageName + 1 : imagePath;
    return _wcsicmp(imageName, L"ShellHost.exe") == 0;
}

void* FindExactDecoratedSymbol(HMODULE module, PCWSTR decoratedName) {
    WH_FIND_SYMBOL_OPTIONS options{};
    options.optionsSize = sizeof(options);
    options.noUndecoratedSymbols = TRUE;

    WH_FIND_SYMBOL symbol{};
    HANDLE search = Wh_FindFirstSymbol(module, &options, &symbol);
    if (!search) {
        return nullptr;
    }

    void* address = nullptr;
    do {
        if (symbol.symbolDecorated &&
            wcscmp(symbol.symbolDecorated, decoratedName) == 0) {
            address = symbol.address;
            break;
        }
    } while (Wh_FindNextSymbol(search, &symbol));

    Wh_FindCloseSymbol(search);
    return address;
}

void ClearAdvancedView(void* view) {
    void* expected = view;
    if (g_advancedView.compare_exchange_strong(expected, nullptr,
                                               std::memory_order_acq_rel,
                                               std::memory_order_acquire)) {
        g_advancedViewThreadId.store(0, std::memory_order_release);
    }
}

bool IsForegroundQuickSettingsWindow(DWORD expectedThreadId) {
    HWND foreground = GetForegroundWindow();
    if (!foreground) {
        return false;
    }

    HWND quickSettings = GetAncestor(foreground, GA_ROOTOWNER);
    if (!quickSettings) {
        quickSettings = foreground;
    }

    wchar_t className[64]{};
    if (!IsWindow(quickSettings) || !IsWindowVisible(quickSettings) ||
        !GetClassNameW(quickSettings, className, ARRAYSIZE(className)) ||
        wcscmp(className, kControlCenterWindowClass) != 0) {
        return false;
    }

    DWORD processId = 0;
    const DWORD windowThreadId =
        GetWindowThreadProcessId(quickSettings, &processId);
    if (processId != GetCurrentProcessId() ||
        windowThreadId != expectedThreadId ||
        GetCurrentThreadId() != expectedThreadId) {
        return false;
    }

    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(quickSettings, DWMWA_CLOAKED,
                                           &cloaked, sizeof(cloaked))) &&
           cloaked == 0;
}

void OnPreviewKeyDownHook(
    void* page,
    winrt::Windows::UI::Xaml::Input::KeyRoutedEventArgs const& args) {
    // This event receiver is ControlCenterPage; the navigation controller is
    // captured separately from ControlCenterView::NavigateToAdvancedPage.
    // The active view, its UI thread, and the foreground host window together
    // identify the current Quick Settings session.
    (void)page;

    if (g_enabled.load(std::memory_order_acquire)) {
        void* view = g_advancedView.load(std::memory_order_acquire);
        const DWORD viewThreadId =
            g_advancedViewThreadId.load(std::memory_order_acquire);

        if (view && viewThreadId && viewThreadId == GetCurrentThreadId() &&
            IsForegroundQuickSettingsWindow(viewThreadId)) {
            bool isEscape = false;
            try {
                isEscape =
                    args.Key() == winrt::Windows::System::VirtualKey::Escape;
            } catch (...) {
                // Let the native handler process the event if XAML rejects the
                // argument query.
            }

            if (isEscape) {
                try {
                    // The native back-request handler is a verified tail jump
                    // to this no-argument frame reset entry point.
                    g_resetAdvancedPageFrameOriginal(view);
                    ClearAdvancedView(view);
                    args.Handled(true);
                    return;
                } catch (...) {
                    // Preserve Windows' native Escape behavior on failure.
                }
            }
        }
    }

    g_onPreviewKeyDownOriginal(page, args);
}

void NavigateToAdvancedPageHook(void* view,
                                void* typeName,
                                void* advancedPageInfo) {
    // ControlCenter.dll disassembly confirms the two by-value UDT parameters
    // arrive indirectly in RDX and R8 on x64. They are forwarded unchanged.
    g_navigateToAdvancedPageOriginal(view, typeName, advancedPageInfo);

    if (g_enabled.load(std::memory_order_acquire)) {
        g_advancedViewThreadId.store(GetCurrentThreadId(),
                                     std::memory_order_relaxed);
        g_advancedView.store(view, std::memory_order_release);
    }
}

void ResetAdvancedPageFrameHook(void* view) {
    ClearAdvancedView(view);
    g_resetAdvancedPageFrameOriginal(view);
}

void ControlCenterViewDestructorHook(void* view) {
    ClearAdvancedView(view);
    g_controlCenterViewDestructorOriginal(view);
}

void ControlCenterHideHook(void* app, void* dismissArgs) {
    // Public PDB and disassembly confirm the aggregate is indirect in RDX.
    g_hideOriginal(app, dismissArgs);
    const DWORD thread = g_advancedViewThreadId.load(std::memory_order_acquire);
    if (thread == GetCurrentThreadId() &&
        !IsForegroundQuickSettingsWindow(thread)) {
        g_advancedView.store(nullptr, std::memory_order_release);
        g_advancedViewThreadId.store(0, std::memory_order_release);
    }
}

void RemoveQueuedHooks() {
    for (void* target :
         {g_onPreviewKeyDownTarget, g_navigateToAdvancedPageTarget,
          g_resetAdvancedPageFrameTarget, g_controlCenterViewDestructorTarget,
          g_hideTarget}) {
        if (target) {
            Wh_RemoveFunctionHook(target);
        }
    }
}

}  // namespace detail

inline BOOL InitializeQuickSettingsHost() {
    using namespace detail;

    if (g_initialized) {
        return TRUE;
    }
    if (!IsShellHostProcess()) {
        Wh_Log(L"QS Escape: skipped outside ShellHost.exe");
        return FALSE;
    }

    HMODULE module = GetModuleHandleW(L"ControlCenter.dll");
    if (!module) {
        Wh_Log(L"QS Escape: ControlCenter.dll is not loaded");
        return FALSE;
    }

    void* onPreviewKeyDown =
        FindExactDecoratedSymbol(module, kOnPreviewKeyDownSymbol);
    void* navigateToAdvancedPage =
        FindExactDecoratedSymbol(module, kNavigateToAdvancedPageSymbol);
    void* resetAdvancedPageFrame =
        FindExactDecoratedSymbol(module, kResetAdvancedPageFrameSymbol);
    void* controlCenterViewDestructor =
        FindExactDecoratedSymbol(module, kControlCenterViewDestructorSymbol);
    void* hide = FindExactDecoratedSymbol(
        module,
        L"?Hide@ControlCenterApplication@ControlCenter@winrt@@QEAAXUControlCenterDismissArgs@23@@Z");

    if (!onPreviewKeyDown || !navigateToAdvancedPage ||
        !resetAdvancedPageFrame || !controlCenterViewDestructor || !hide) {
        Wh_Log(L"QS Escape: required ControlCenter.dll symbol lookup failed");
        return FALSE;
    }

    g_onPreviewKeyDownTarget = onPreviewKeyDown;
    g_navigateToAdvancedPageTarget = navigateToAdvancedPage;
    g_resetAdvancedPageFrameTarget = resetAdvancedPageFrame;
    g_controlCenterViewDestructorTarget = controlCenterViewDestructor;
    g_hideTarget = hide;

    if (!Wh_SetFunctionHook(
            onPreviewKeyDown, reinterpret_cast<void*>(OnPreviewKeyDownHook),
            reinterpret_cast<void**>(&g_onPreviewKeyDownOriginal)) ||
        !Wh_SetFunctionHook(
            navigateToAdvancedPage,
            reinterpret_cast<void*>(NavigateToAdvancedPageHook),
            reinterpret_cast<void**>(&g_navigateToAdvancedPageOriginal)) ||
        !Wh_SetFunctionHook(
            resetAdvancedPageFrame,
            reinterpret_cast<void*>(ResetAdvancedPageFrameHook),
            reinterpret_cast<void**>(&g_resetAdvancedPageFrameOriginal)) ||
        !Wh_SetFunctionHook(
            controlCenterViewDestructor,
            reinterpret_cast<void*>(ControlCenterViewDestructorHook),
            reinterpret_cast<void**>(&g_controlCenterViewDestructorOriginal)) ||
        !Wh_SetFunctionHook(hide,
                            reinterpret_cast<void*>(ControlCenterHideHook),
                            reinterpret_cast<void**>(&g_hideOriginal))) {
        RemoveQueuedHooks();
        g_onPreviewKeyDownTarget = nullptr;
        g_navigateToAdvancedPageTarget = nullptr;
        g_resetAdvancedPageFrameTarget = nullptr;
        g_controlCenterViewDestructorTarget = nullptr;
        g_hideTarget = nullptr;
        Wh_Log(L"QS Escape: ControlCenter.dll hook registration failed");
        return FALSE;
    }

    g_controlCenterModule = module;
    g_enabled.store(true, std::memory_order_release);
    g_initialized = true;
    Wh_Log(L"QS Escape: registered ShellHost ControlCenter hooks");
    return TRUE;
}

inline BOOL AfterInitQuickSettingsHost() {
    using namespace detail;

    if (!g_initialized || !g_controlCenterModule ||
        !g_onPreviewKeyDownOriginal || !g_navigateToAdvancedPageOriginal ||
        !g_resetAdvancedPageFrameOriginal ||
        !g_controlCenterViewDestructorOriginal) {
        Wh_Log(L"QS Escape: hook trampolines were not initialized");
        return FALSE;
    }

    Wh_Log(L"QS Escape: ControlCenter hooks are active");
    return TRUE;
}

inline void UninitializeQuickSettingsHost() {
    using namespace detail;

    if (!g_initialized) {
        return;
    }

    g_enabled.store(false, std::memory_order_release);
    g_advancedView.store(nullptr, std::memory_order_release);
    g_advancedViewThreadId.store(0, std::memory_order_release);
    RemoveQueuedHooks();

    // Keep trampolines intact until Windhawk applies the queued removals after
    // Wh_ModBeforeUninit returns. A concurrent callback can still need to
    // forward to the original while teardown is in progress.
    g_onPreviewKeyDownTarget = nullptr;
    g_navigateToAdvancedPageTarget = nullptr;
    g_resetAdvancedPageFrameTarget = nullptr;
    g_controlCenterViewDestructorTarget = nullptr;
    g_hideTarget = nullptr;
    g_controlCenterModule = nullptr;
    g_initialized = false;
}

}  // namespace QsPanelEscape

using namespace winrt::Windows::UI::Xaml;
using winrt::Windows::UI::Xaml::Media::CompositeTransform;
using winrt::Windows::UI::Xaml::Media::VisualTreeHelper;

// BEGIN PORTABLE POLICY
namespace DockPolicy {

constexpr bool CanOfferNativeEdge(bool grouped, bool nested, bool marked,
                                  bool leftAligned, bool hidden, bool animating,
                                  bool cleanOwnership, bool unclipped) {
    return grouped && nested && marked && leftAligned && hidden &&
           !animating && cleanOwnership && unclipped;
}

enum class WatchMode { Transition, Recovery, Shown, Hidden };

constexpr WatchMode ChooseWatch(bool hidden, bool animating, bool recovering,
                                bool needsVisibleSample) {
    if (animating) {
        return WatchMode::Transition;
    }
    // A bad clip sample can only recover on a shown taskbar. Keep the
    // recovery state intact without repeatedly measuring a hidden window.
    if (recovering || (!hidden && needsVisibleSample)) {
        return WatchMode::Recovery;
    }
    return hidden ? WatchMode::Hidden : WatchMode::Shown;
}

constexpr unsigned WatchInterval(WatchMode mode) {
    switch (mode) {
        case WatchMode::Transition: return 100;
        case WatchMode::Hidden: return 2000;
        case WatchMode::Shown: return 1000;
        case WatchMode::Recovery: return 250;
    }
    return 250;
}

constexpr unsigned kButtonProbeMs = 250;

constexpr unsigned WatchTimer(unsigned interval, bool buttonProbe) {
    return buttonProbe && interval >= kButtonProbeMs ? 0 : interval;
}

constexpr bool DragZone(bool inCorner, bool hidden, bool inDesktopButton) {
    return inCorner || (!hidden && inDesktopButton);
}

enum class PanelKind {
    None,
    Start,
    Search,
    Quick,
    Notifications,
    Overflow,
    Menu,
    TaskView,
};

// Only a stable single panel may skip discovery. Notification Center
// shares its host with jump lists, and menus require owner/popup checks.
constexpr bool CanValidatePanel(PanelKind kind, bool held, bool transitioning,
                                bool dirty, size_t records,
                                std::uint64_t elapsedMs) {
    if (!held || transitioning || dirty || records != 1 || elapsedMs >= 400) {
        return false;
    }
    return kind == PanelKind::Start || kind == PanelKind::Search ||
           kind == PanelKind::Quick || kind == PanelKind::Overflow;
}

constexpr bool ShouldDeferClip(bool hidden, bool revealAnimating) {
    return hidden || revealAnimating;
}

constexpr bool OwnsPartShift(bool sameElement,
                             bool hasTransform,
                             bool sameTransform,
                             double currentX,
                             double writtenX) {
    return sameElement && hasTransform && sameTransform && currentX == writtenX;
}

constexpr bool ShouldRestorePreviousTransform(bool replaced,
                                              double scaleX,
                                              double scaleY,
                                              double translateY,
                                              double rotation,
                                              double skewX,
                                              double skewY,
                                              double centerX,
                                              double centerY) {
    return replaced && scaleX == 1 && scaleY == 1 && translateY == 0 &&
           rotation == 0 && skewX == 0 && skewY == 0 && centerX == 0 &&
           centerY == 0;
}

int AnchorCenteredLeft(
    int anchorLeft, int anchorRight, int width, int workLeft, int workRight) {
    const long long last = static_cast<long long>(workRight) - width;
    if (width <= 0 || anchorRight <= anchorLeft || last <= workLeft) {
        return workLeft;
    }
    const long long span = static_cast<long long>(anchorRight) - anchorLeft;
    const long long left = anchorLeft + span / 2 - width / 2;
    if (left < workLeft) {
        return workLeft;
    }
    return static_cast<int>(left > last ? last : left);
}

enum class Ownership { Original, Ours, External, Unknown };
enum class Action { Apply, Skip, Yield, Retry };

// An empty optional means that the query was inconclusive. A successful
// observation of no region is a value (the null handle).
template <typename Region, typename Equal>
Ownership IdentifyOwner(Region original,
                        Region applied,
                        std::optional<Region> current,
                        Equal equal) {
    if (!current) {
        return Ownership::Unknown;
    }
    const auto expected = applied ? applied : original;
    if (static_cast<bool>(expected) != static_cast<bool>(*current)) {
        return Ownership::External;
    }
    if (expected && !equal(*current, expected)) {
        return Ownership::External;
    }
    return applied ? Ownership::Ours : Ownership::Original;
}

constexpr Action DecideRegion(Ownership owner, bool sameCandidate) {
    if (owner == Ownership::Unknown) {
        return Action::Retry;
    }
    if (owner == Ownership::External) {
        return Action::Yield;
    }
    return sameCandidate ? Action::Skip : Action::Apply;
}

// A cache entry describes only a successful write. It never proves that
// the HWND still has our region; that requires an exact live comparison.
struct RegionKey {
    std::uintptr_t window;
    std::uintptr_t bridge;
    std::uintptr_t ownerGeneration;
    std::uint64_t partsGeneration;
    std::array<long, 2> origin;
    std::array<long, 4> windowRect;
    double scale;
    std::array<long, 4> dock;
    std::array<long, 4> tray;
    int dockRadius;
    int trayRadius;
    std::array<float, 4> dockDip;
    std::array<float, 4> trayDip;

    bool operator==(const RegionKey& other) const {
        return window == other.window && bridge == other.bridge &&
               ownerGeneration == other.ownerGeneration &&
               partsGeneration == other.partsGeneration &&
               origin == other.origin && windowRect == other.windowRect &&
               scale == other.scale && dock == other.dock && tray == other.tray &&
               dockRadius == other.dockRadius && trayRadius == other.trayRadius &&
               dockDip == other.dockDip && trayDip == other.trayDip;
    }
};

bool CanReuseRegion(const std::optional<RegionKey>& applied,
                    const RegionKey& candidate, Ownership owner) {
    return owner == Ownership::Ours && applied && *applied == candidate;
}

constexpr bool RetainAfterRestore(Ownership owner, bool restored) {
    return owner == Ownership::Unknown ||
           (owner == Ownership::Ours && !restored);
}

struct Rect {
    double left = 0;
    double top = 0;
    double right = 0;
    double bottom = 0;
};

bool ValidRect(Rect r) {
    return std::isfinite(r.left) && std::isfinite(r.top) &&
           std::isfinite(r.right) && std::isfinite(r.bottom) &&
           r.left < r.right && r.top < r.bottom;
}

bool Intersects(Rect a, Rect b) {
    return a.left < b.right && a.right > b.left && a.top < b.bottom &&
           a.bottom > b.top;
}

// Bounds are in bridge DIPs. Decorative borders can extend beyond the root.
bool ValidLayout(double rootWidth,
                 double rootHeight,
                 Rect dock,
                 Rect tray,
                 Rect viewport,
                 bool sameGeneration,
                 double trayContentLeft) {
    return sameGeneration && std::isfinite(rootWidth) && rootWidth > 0 &&
           std::isfinite(rootHeight) && rootHeight > 0 && ValidRect(viewport) &&
           ValidRect(dock) && ValidRect(tray) && Intersects(dock, viewport) &&
           Intersects(tray, viewport) && dock.left < tray.left &&
           dock.right < tray.right && std::isfinite(trayContentLeft) &&
           tray.left <= trayContentLeft && trayContentLeft < tray.right &&
           dock.right <= trayContentLeft && dock.top < tray.bottom &&
           tray.top < dock.bottom;
}

// Release a stale clip immediately. After a bad sample, require two good
// observations on different ticks before clipping again.
struct Recovery {
    bool recovering = false;
    bool observed = false;
    unsigned long long firstTick = 0;
};

bool AcceptSample(Recovery& state, bool valid, unsigned long long tick) {
    if (!valid) {
        state = {true, false, 0};
        return false;
    }
    if (!state.recovering) {
        return true;
    }
    if (!state.observed) {
        state.observed = true;
        state.firstTick = tick;
    }
    if (tick == state.firstTick) {
        return false;
    }
    state = {};
    return true;
}

}  // namespace DockPolicy

// END PORTABLE POLICY

namespace {

namespace ShellAbi {
// The original shell ABI search included indices 0 through 20.
constexpr size_t kTaskBandSiteLimit = 21;
constexpr int kTaskbarPartSearchDepth = 24;
constexpr int kButtonSearchDepth = 16;
constexpr wchar_t kPresetMarker[] = L"FloatingDockHelpers.CenteredTray";
}  // namespace ShellAbi

namespace DockDefaults {
constexpr double kIntegratedDockCornerRadiusDip = 10;
constexpr double kIntegratedTrayCornerRadiusDip = 16;
constexpr int kGroupGapDip = 8;
constexpr int kMaxGroupGapDip = 48;
constexpr double kMinimumCornerGapDip = 2;
constexpr int kDragHoverShowDesktopMs = 800;
constexpr int kMaxDragHoverShowDesktopMs = 5000;
constexpr UINT kDragHoverPollMs = 100;
constexpr int kDragHoverMinCornerDip = 24;
}  // namespace DockDefaults

namespace Platform {
constexpr double kDipPerInch = USER_DEFAULT_SCREEN_DPI;
constexpr wchar_t kBridgeClass[] =
    L"Windows.UI.Composition.DesktopWindowContentBridge";
}  // namespace Platform

using DockDefaults::kIntegratedDockCornerRadiusDip;
using DockDefaults::kIntegratedTrayCornerRadiusDip;
using ShellAbi::kTaskbarPartSearchDepth;

// Timing values in milliseconds and traversal limits in nodes.
constexpr DWORD kAlignmentBroadcastTimeoutMs = 1000;
constexpr DWORD kStartupTimeoutMs = 5000;
constexpr ULONGLONG kPartsLookupRetryMs = 1000;
constexpr ULONGLONG kPanelTransitionTimeoutMs = 1000;
constexpr UINT kPanelSafetyCheckMs = 100;
constexpr UINT kPanelEventCoalesceMs = 20;
constexpr UINT kPanelCancellationDeferMs = 1;
constexpr ULONGLONG kPanelMetricsWindowMs = 60000;
constexpr size_t kMaxPopupNodes = 32;
constexpr int kMaxPanelButtonAncestorDepth = 24;

struct Settings {
    bool groupedDock = true;
    int groupGapDip = DockDefaults::kGroupGapDip;
    bool cornerTargets = true;
    int dragHoverShowDesktopMs = DockDefaults::kDragHoverShowDesktopMs;
    bool traceToFile = false;
};

Settings g_settings;
std::atomic<bool> g_unloading{false};
// A registered callback can be invoked again even after the active calls
// drain. If detachment actually failed, keep its code mapped until exit
// and refuse to reuse this instance with stale UI state.
std::atomic<bool> g_detachFailed{false};

// Unhooking prevents new dispatches, but a timed-out startup or nested
// cleanup can leave a callback on the UI thread's stack.
std::atomic<unsigned> g_uiCallbacks{0};

struct UiCallback {
    UiCallback() {
        ++g_uiCallbacks;
    }

    ~UiCallback() {
        --g_uiCallbacks;
    }
};

// Diagnostic trace to %TEMP%\floating-dock-helpers.log (explorer's temp
// folder).
void Trace(const wchar_t* format, ...) {
    WCHAR message[1024];
    va_list args;
    va_start(args, format);
    _vsnwprintf_s(message, _TRUNCATE, format, args);
    va_end(args);

    Wh_Log(L"%s", message);

    if (!g_settings.traceToFile) {
        return;
    }

    WCHAR path[MAX_PATH];
    DWORD len = GetTempPathW(MAX_PATH, path);
    if (!len || len > MAX_PATH - 32) {
        return;
    }
    wcscat_s(path, L"floating-dock-helpers.log");

    WCHAR line[1200];
    _snwprintf_s(line, _TRUNCATE, L"%llu [%lu] %s\r\n", GetTickCount64(),
                 GetCurrentThreadId(), message);

    char utf8[2400];
    int bytes = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, sizeof(utf8),
                                    nullptr, nullptr);
    if (bytes <= 1) {
        return;
    }

    HANDLE file =
        CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    DWORD written = 0;
    WriteFile(file, utf8, bytes - 1, &written, nullptr);
    CloseHandle(file);
}

/*
Reference: Taskbar multi-tray, by EDM115 and contributors
https://github.com/ramensoftware/windhawk-mods/blob/main/mods/taskbar-multi-tray.wh.cpp
The public placement API approach and optional InputSwitch hook signature in
Floating Dock Helpers local patch are adapted from this MIT-licensed source.

MIT License

Copyright (c) EDM115 and contributors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/

namespace DockFlyout {

// Clang's COFF assembler uses "s" for IMAGE_SCN_MEM_SHARED. Keep the
// storage free of relocations, process-local pointers and C++ initializers.
struct alignas(8) SharedAnchor {
    LONG64 sequence;
    LONG64 taskbar;
    LONG pid;
    LONG left;
    LONG top;
    LONG right;
    LONG bottom;
};

static_assert(sizeof(SharedAnchor) == 40);
extern "C" SharedAnchor g_fdSharedAnchor;
asm(".section .fdshare,\"dws\"\n"
    ".p2align 3\n"
    ".globl g_fdSharedAnchor\n"
    "g_fdSharedAnchor:\n"
    ".zero 40\n"
    ".text\n");

std::mutex g_writerMutex;
std::atomic<bool> g_enabled{false};
decltype(&SetWindowPos) g_setWindowPosOriginal = nullptr;
decltype(&DeferWindowPos) g_deferWindowPosOriginal = nullptr;
decltype(&MoveWindow) g_moveWindowOriginal = nullptr;
decltype(&SetWindowPlacement) g_setWindowPlacementOriginal = nullptr;
decltype(&ShowWindow) g_showWindowOriginal = nullptr;

bool Matches(HWND window, DWORD pid, PCWSTR expectedClass) {
    DWORD owner = 0;
    wchar_t name[64]{};
    return window && pid && GetWindowThreadProcessId(window, &owner) &&
           owner == pid && GetClassNameW(window, name, ARRAYSIZE(name)) &&
           wcscmp(name, expectedClass) == 0;
}

void WriteAnchor(HWND taskbar, const RECT& anchor) {
    // Explorer is the sole publisher. Serialize local callers and always
    // start with a new odd sequence, even after an interrupted publication.
    std::lock_guard guard(g_writerMutex);
    auto& shared = g_fdSharedAnchor;
    const auto previous = static_cast<ULONGLONG>(
        InterlockedCompareExchange64(&shared.sequence, 0, 0));
    const auto odd = (previous + 1) | 1ULL;
    InterlockedExchange64(&shared.sequence, static_cast<LONG64>(odd));
    InterlockedExchange64(&shared.taskbar, reinterpret_cast<LONG64>(taskbar));
    InterlockedExchange(&shared.pid,
                        taskbar ? static_cast<LONG>(GetCurrentProcessId()) : 0);
    InterlockedExchange(&shared.left, anchor.left);
    InterlockedExchange(&shared.top, anchor.top);
    InterlockedExchange(&shared.right, anchor.right);
    InterlockedExchange(&shared.bottom, anchor.bottom);
    InterlockedExchange64(&shared.sequence, static_cast<LONG64>(odd + 1));
}

void Clear() {
    DWORD shellPid = 0;
    GetWindowThreadProcessId(GetShellWindow(), &shellPid);
    if (!shellPid || shellPid == GetCurrentProcessId()) {
        WriteAnchor(nullptr, {});
    }
}

void Publish(HWND taskbar, const RECT& anchor) {
    if (!Matches(taskbar, GetCurrentProcessId(), L"Shell_TrayWnd") ||
        IsRectEmpty(&anchor)) {
        Clear();
        return;
    }
    WriteAnchor(taskbar, anchor);
}

bool ReadAnchor(RECT& anchor, MONITORINFO& monitor, HMONITOR& target) {
    constexpr int kMaxReadAttempts = 3;
    auto& shared = g_fdSharedAnchor;
    for (int attempt = 0; attempt < kMaxReadAttempts; ++attempt) {
        const LONG64 before =
            InterlockedCompareExchange64(&shared.sequence, 0, 0);
        if (before & 1) {
            continue;
        }
        HWND taskbar = reinterpret_cast<HWND>(
            InterlockedCompareExchange64(&shared.taskbar, 0, 0));
        DWORD pid =
            static_cast<DWORD>(InterlockedCompareExchange(&shared.pid, 0, 0));
        anchor = {InterlockedCompareExchange(&shared.left, 0, 0),
                  InterlockedCompareExchange(&shared.top, 0, 0),
                  InterlockedCompareExchange(&shared.right, 0, 0),
                  InterlockedCompareExchange(&shared.bottom, 0, 0)};
        if (before != InterlockedCompareExchange64(&shared.sequence, 0, 0)) {
            continue;
        }
        if (!Matches(taskbar, pid, L"Shell_TrayWnd") || IsRectEmpty(&anchor)) {
            return false;
        }
        DWORD shellPid = 0;
        HWND shell = GetShellWindow();
        if (!shell || !GetWindowThreadProcessId(shell, &shellPid) ||
            shellPid != pid) {
            return false;
        }
        target = MonitorFromRect(&anchor, MONITOR_DEFAULTTONULL);
        if (!target ||
            target != MonitorFromWindow(taskbar, MONITOR_DEFAULTTONEAREST) ||
            !GetMonitorInfoW(target, &monitor) ||
            IsRectEmpty(&monitor.rcWork)) {
            return false;
        }
        if (before == InterlockedCompareExchange64(&shared.sequence, 0, 0)) {
            return true;
        }
    }
    return false;
}

bool IsTarget(HWND window) {
    return g_enabled.load(std::memory_order_acquire) &&
           Matches(window, GetCurrentProcessId(), L"ControlCenterWindow") &&
           GetAncestor(window, GA_ROOT) == window;
}

bool Fit(HWND window,
         int& x,
         int y,
         LONG64 width,
         LONG64 height,
         bool placement = false) {
    RECT anchor{};
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    HMONITOR target = nullptr;
    if (width <= 0 || height <= 0 || width > INT_MAX || height > INT_MAX ||
        x + width > LONG_MAX || y + height > LONG_MAX ||
        !ReadAnchor(anchor, monitor, target)) {
        return false;
    }

    // A flyout requested on another monitor belongs to a different taskbar.
    // Use the proposed position, since the hidden HWND may still be on the
    // monitor where Quick Settings was last opened.
    RECT proposed{x, y, static_cast<LONG>(x + width),
                  static_cast<LONG>(y + height)};
    const RECT& work = monitor.rcWork;
    LONG64 offsetX = 0;
    if (placement &&
        !(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
        // Non-tool WINDOWPLACEMENT coordinates are relative to the workspace.
        // Leave ambiguous cross-monitor placements to Windows.
        if (MonitorFromRect(&proposed, MONITOR_DEFAULTTONULL) != target) {
            return false;
        }
        offsetX = static_cast<LONG64>(work.left) - monitor.rcMonitor.left;
        const LONG64 offsetY =
            static_cast<LONG64>(work.top) - monitor.rcMonitor.top;
        if (offsetX < 0 || offsetY < 0 || offsetX > INT_MAX ||
            offsetY > INT_MAX || proposed.right + offsetX > LONG_MAX ||
            proposed.bottom + offsetY > LONG_MAX ||
            !OffsetRect(&proposed, static_cast<int>(offsetX),
                        static_cast<int>(offsetY))) {
            return false;
        }
    }
    if (MonitorFromRect(&proposed, MONITOR_DEFAULTTONULL) != target) {
        return false;
    }
    const LONG64 left = DockPolicy::AnchorCenteredLeft(
                            anchor.left, anchor.right, static_cast<int>(width),
                            work.left, work.right) -
                        offsetX;
    if (left < INT_MIN || left > INT_MAX || left + width > INT_MAX) {
        return false;
    }
    if (left != x && g_settings.traceToFile) {
        Trace(L"Quick Settings first placement %p x=%d -> %lld width=%lld",
              window, x, left, width);
    }
    x = static_cast<int>(left);
    return true;
}

void FitPosition(
    HWND window, int& x, int& y, int width, int height, UINT& flags) {
    if ((flags & SWP_HIDEWINDOW) ||
        ((flags & SWP_NOMOVE) && (flags & SWP_NOSIZE) &&
         !(flags & SWP_SHOWWINDOW)) ||
        !IsTarget(window)) {
        return;
    }
    RECT current{};
    if ((flags & (SWP_NOMOVE | SWP_NOSIZE)) &&
        !GetWindowRect(window, &current)) {
        return;
    }
    const LONG64 effectiveWidth =
        (flags & SWP_NOSIZE) ? static_cast<LONG64>(current.right) - current.left
                             : width;
    int left = (flags & SWP_NOMOVE) ? current.left : x;
    const int top = (flags & SWP_NOMOVE) ? current.top : y;
    const LONG64 effectiveHeight =
        (flags & SWP_NOSIZE) ? static_cast<LONG64>(current.bottom) - current.top
                             : height;
    if (!Fit(window, left, top, effectiveWidth, effectiveHeight)) {
        return;
    }
    if (flags & SWP_NOMOVE) {
        if (left == current.left) {
            return;
        }
        y = current.top;
        flags &= ~SWP_NOMOVE;
    }
    x = left;
}

BOOL WINAPI SetWindowPosHook(
    HWND window, HWND after, int x, int y, int width, int height, UINT flags) {
    const DWORD error = GetLastError();
    FitPosition(window, x, y, width, height, flags);
    SetLastError(error);
    return g_setWindowPosOriginal(window, after, x, y, width, height, flags);
}

HDWP WINAPI DeferWindowPosHook(HDWP batch,
                               HWND window,
                               HWND after,
                               int x,
                               int y,
                               int width,
                               int height,
                               UINT flags) {
    const DWORD error = GetLastError();
    FitPosition(window, x, y, width, height, flags);
    SetLastError(error);
    return g_deferWindowPosOriginal(batch, window, after, x, y, width, height,
                                    flags);
}

BOOL WINAPI
MoveWindowHook(HWND window, int x, int y, int width, int height, BOOL repaint) {
    const DWORD error = GetLastError();
    if (IsTarget(window)) {
        Fit(window, x, y, width, height);
    }
    SetLastError(error);
    return g_moveWindowOriginal(window, x, y, width, height, repaint);
}

BOOL WINAPI SetWindowPlacementHook(HWND window,
                                   const WINDOWPLACEMENT* placement) {
    const DWORD error = GetLastError();
    WINDOWPLACEMENT adjusted{};
    if (IsTarget(window) && placement &&
        placement->length == sizeof(adjusted) &&
        placement->showCmd != SW_HIDE) {
        adjusted = *placement;
        RECT& bounds = adjusted.rcNormalPosition;
        const LONG64 width = static_cast<LONG64>(bounds.right) - bounds.left;
        int x = bounds.left;
        const LONG64 height = static_cast<LONG64>(bounds.bottom) - bounds.top;
        if (Fit(window, x, bounds.top, width, height, true)) {
            bounds.left = x;
            bounds.right = static_cast<LONG>(x + width);
            placement = &adjusted;
        }
    }
    SetLastError(error);
    return g_setWindowPlacementOriginal(window, placement);
}

BOOL WINAPI ShowWindowHook(HWND window, int command) {
    const DWORD error = GetLastError();
    if ((command == SW_SHOW || command == SW_SHOWNORMAL ||
         command == SW_SHOWNA || command == SW_SHOWNOACTIVATE ||
         command == SW_RESTORE || command == SW_SHOWDEFAULT) &&
        IsTarget(window) && !IsWindowVisible(window)) {
        RECT bounds{};
        if (GetWindowRect(window, &bounds)) {
            int x = bounds.left;
            if (Fit(window, x, bounds.top,
                    static_cast<LONG64>(bounds.right) - bounds.left,
                    static_cast<LONG64>(bounds.bottom) - bounds.top) &&
                x != bounds.left && g_setWindowPosOriginal) {
                g_setWindowPosOriginal(window, nullptr, x, bounds.top, 0, 0,
                                       SWP_NOSIZE | SWP_NOACTIVATE |
                                           SWP_NOZORDER | SWP_NOOWNERZORDER);
            }
        }
    }
    SetLastError(error);
    return g_showWindowOriginal(window, command);
}

std::array<void*, 5> g_targets{};

void Reset() {
    // Called at mod init after Windhawk removed the previous instance's hooks.
    // ShellHost must never reset the shared Explorer publication.
    g_enabled.store(false, std::memory_order_release);
    g_targets.fill(nullptr);
    g_setWindowPosOriginal = nullptr;
    g_deferWindowPosOriginal = nullptr;
    g_moveWindowOriginal = nullptr;
    g_setWindowPlacementOriginal = nullptr;
    g_showWindowOriginal = nullptr;
}

void Stop() {
    g_enabled.store(false, std::memory_order_release);
    for (auto& target : g_targets) {
        if (target && Wh_RemoveFunctionHook(target)) {
            target = nullptr;
        }
    }
    // In-flight detours still forward through the persistent originals.
}

bool Init() {
    if (!QsPanelEscape::detail::IsShellHostProcess()) {
        return false;
    }
    if (g_enabled.load(std::memory_order_acquire)) {
        return true;
    }
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) {
        return false;
    }

    struct Hook {
        const char* name;
        void* detour;
        void** original;
    };

    const Hook hooks[] = {
        {"SetWindowPos", reinterpret_cast<void*>(SetWindowPosHook),
         reinterpret_cast<void**>(&g_setWindowPosOriginal)},
        {"DeferWindowPos", reinterpret_cast<void*>(DeferWindowPosHook),
         reinterpret_cast<void**>(&g_deferWindowPosOriginal)},
        {"MoveWindow", reinterpret_cast<void*>(MoveWindowHook),
         reinterpret_cast<void**>(&g_moveWindowOriginal)},
        {"SetWindowPlacement", reinterpret_cast<void*>(SetWindowPlacementHook),
         reinterpret_cast<void**>(&g_setWindowPlacementOriginal)},
        {"ShowWindow", reinterpret_cast<void*>(ShowWindowHook),
         reinterpret_cast<void**>(&g_showWindowOriginal)},
    };
    static_assert(std::size(hooks) == std::tuple_size_v<decltype(g_targets)>);
    for (size_t i = 0; i < std::size(hooks); ++i) {
        const auto& hook = hooks[i];
        void* target =
            reinterpret_cast<void*>(GetProcAddress(user32, hook.name));
        if (!target || g_targets[i] ||
            !Wh_SetFunctionHook(target, hook.detour, hook.original)) {
            Trace(L"Quick Settings hook registration failed: %hs", hook.name);
            Stop();
            return false;
        }
        g_targets[i] = target;
    }
    g_enabled.store(true, std::memory_order_release);
    Trace(L"Quick Settings placement hooks registered");
    return true;
}

}  // namespace DockFlyout

bool CaptureLanguageAnchor(RECT* result);

namespace LanguagePicker {
constexpr ULONGLONG kClickLifetimeMs = 3000;

using HookupModalAndShow_t =
    HRESULT(WINAPI*)(void*, const void*, const RECT*, int, bool, DWORD, int);
using OnIconClicked_t = int(WINAPI*)(void*, void*);

HookupModalAndShow_t g_showOriginal = nullptr;
OnIconClicked_t g_clickOriginal = nullptr;
HMODULE g_inputSwitch = nullptr;
HMODULE g_systemTray = nullptr;
std::atomic<bool> g_showRegistered{false};
bool g_clickRegistered = false;
std::atomic<bool> g_modelAttempted{false};
bool g_pendingApply = false;
std::atomic<bool> g_stopping{true};

struct Click {
    RECT rect{};
    ULONGLONG tick = 0;
};

std::mutex g_clickMutex;
std::optional<Click> g_click;
ULONGLONG g_generation = 0;

void Clear() {
    std::lock_guard lock(g_clickMutex);
    ++g_generation;
    g_click.reset();
}

void Stop() {
    g_stopping.store(true);
    Clear();
}

// Called before registering any hooks for this load.
void Reset() {
    Clear();
    g_showOriginal = nullptr;
    g_clickOriginal = nullptr;
    g_showRegistered.store(false);
    g_clickRegistered = false;
    g_modelAttempted = false;
    g_pendingApply = false;
    g_stopping.store(false);
}

int WINAPI OnIconClickedHook(void* model, void* args) {
    if (g_stopping.load() || !g_showRegistered.load()) {
        return g_clickOriginal(model, args);
    }

    // Invalidate the previous click before entering XAML. Measurement may
    // reenter this hook or race with layout cleanup on another thread.
    ULONGLONG generation = 0;
    {
        std::lock_guard lock(g_clickMutex);
        generation = ++g_generation;
        g_click.reset();
    }

    Click click{};
    click.tick = GetTickCount64();
    bool measured = false;
    try {
        measured =
            CaptureLanguageAnchor(&click.rect) && !IsRectEmpty(&click.rect);
    } catch (...) {
        Trace(L"language button measurement failed");
    }

    if (measured) {
        std::lock_guard lock(g_clickMutex);
        if (!g_stopping.load() && generation == g_generation) {
            g_click = click;
        }
    }

    // Native code can show the picker synchronously or on a different thread.
    const int result = g_clickOriginal(model, args);
    if (FAILED(result)) {
        std::lock_guard lock(g_clickMutex);
        if (generation == g_generation) {
            g_click.reset();
        }
    }
    return result;
}

HRESULT WINAPI HookupModalAndShowHook(void* handler,
                                      const void* hotkey,
                                      const RECT* anchor,
                                      int placement,
                                      bool shellShow,
                                      DWORD flags,
                                      int mode) {
    RECT icon{};
    if (!hotkey && shellShow && !g_stopping.load()) {
        std::optional<Click> click;
        {
            std::lock_guard lock(g_clickMutex);
            click.swap(g_click);
        }

        if (click && !g_stopping.load() &&
            GetTickCount64() - click->tick < kClickLifetimeMs) {
            icon = click->rect;
            anchor = &icon;
            Trace(L"InputSwitch language anchor=(%ld,%ld,%ld,%ld)", icon.left,
                  icon.top, icon.right, icon.bottom);
        }
    }

    return g_showOriginal(handler, hotkey, anchor, placement, shellShow, flags,
                          mode);
}

// Registration runs only on the serialized init/retry path. Resolve optional
// symbols without queuing hooks so the caller knows which operations succeeded.
bool HookInputSwitch() {
    if (g_showRegistered.load()) {
        return true;
    }
    if (g_stopping.load()) {
        return false;
    }
    if (!g_inputSwitch) {
        g_inputSwitch = LoadLibraryExW(L"InputSwitch.dll", nullptr,
                                       LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!g_inputSwitch) {
            Trace(L"InputSwitch.dll unavailable");
            return false;
        }
    }

    void* target = nullptr;
    WindhawkUtils::SYMBOL_HOOK symbols[] = {
        {
            {LR"(public: long __cdecl CTsfHandler::HookupModalAndShow(struct HOTKEY_INFO const *,struct tagRECT const *,enum __MIDL___MIDL_itf_inputswitchserver_0000_0000_0006,bool,unsigned long,enum __MIDL___MIDL_itf_inputswitchserver_0000_0000_0005))"},
            &target,
            nullptr,
            true,
        },
    };
    if (!WindhawkUtils::HookSymbols(g_inputSwitch, symbols,
                                    ARRAYSIZE(symbols)) ||
        !target || g_stopping.load()) {
        Trace(L"InputSwitch language picker symbol unavailable");
        return false;
    }
    const bool registered = Wh_SetFunctionHook(
        target, reinterpret_cast<void*>(HookupModalAndShowHook),
        reinterpret_cast<void**>(&g_showOriginal));
    g_showRegistered.store(registered);
    g_pendingApply |= registered;
    Trace(L"InputSwitch language picker registered=%d", registered);
    return registered;
}

bool HookLanguageModel() {
    if (g_clickRegistered) {
        return true;
    }
    if (g_stopping.load()) {
        return false;
    }
    // Take a reference only if Explorer has already loaded SystemTray.dll.
    if (!g_systemTray &&
        !GetModuleHandleExW(0, L"SystemTray.dll", &g_systemTray)) {
        return false;
    }

    void* target = nullptr;
    WindhawkUtils::SYMBOL_HOOK symbols[] = {
        {
            {LR"(public: virtual int __cdecl winrt::impl::produce<struct winrt::SystemTray::implementation::LanguageSystemTrayIconDataModel,struct winrt::SystemTray::IIconDataModel>::OnIconClicked(void *))"},
            &target,
            nullptr,
            true,
        },
    };
    if (!WindhawkUtils::HookSymbols(g_systemTray, symbols,
                                    ARRAYSIZE(symbols)) ||
        !target || g_stopping.load()) {
        Trace(L"SystemTray language click symbol unavailable");
        return false;
    }
    g_clickRegistered =
        Wh_SetFunctionHook(target, reinterpret_cast<void*>(OnIconClickedHook),
                           reinterpret_cast<void**>(&g_clickOriginal));
    g_pendingApply |= g_clickRegistered;
    Trace(L"SystemTray language click registered=%d", g_clickRegistered);
    return g_clickRegistered;
}

// Only the init and retry threads resolve symbols or enqueue hooks.
void RegisterHooks() {
    HookInputSwitch();
    if (GetModuleHandleW(L"SystemTray.dll")) {
        g_modelAttempted = true;
        HookLanguageModel();
    }
}

bool NeedsRetry() {
    return g_pendingApply || !g_showRegistered.load() ||
           (g_modelAttempted && !g_clickRegistered);
}

// Only after the retry worker has exited and Windhawk has removed the hooks.
void Uninit() {
    Stop();
    if (g_systemTray) {
        FreeLibrary(g_systemTray);
        g_systemTray = nullptr;
    }
    if (g_inputSwitch) {
        FreeLibrary(g_inputSwitch);
        g_inputSwitch = nullptr;
    }
}
}  // namespace LanguagePicker

bool IsPrimaryTaskbar(HWND hWnd) {
    WCHAR className[32]{};
    return hWnd && GetClassNameW(hWnd, className, ARRAYSIZE(className)) &&
           _wcsicmp(className, L"Shell_TrayWnd") == 0;
}

HWND GetTaskbarDispatchWindow(HWND taskbarWnd) {
    HWND uiWindow =
        FindWindowExW(taskbarWnd, nullptr, Platform::kBridgeClass, nullptr);
    return uiWindow ? uiWindow : taskbarWnd;
}

bool OnTaskbarUiThread(HWND taskbar) {
    return GetWindowThreadProcessId(GetTaskbarDispatchWindow(taskbar),
                                    nullptr) == GetCurrentThreadId();
}

// A hidden auto-hide taskbar keeps only a thin strip on its monitor.
bool IsTaskbarHiddenOnScreen(HWND hWnd) {
    RECT windowRect{};
    if (!GetWindowRect(hWnd, &windowRect)) {
        return false;
    }

    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetMonitorInfoW(MonitorFromWindow(hWnd, MONITOR_DEFAULTTONEAREST),
                         &monitorInfo)) {
        return false;
    }

    RECT visible{};
    if (!IntersectRect(&visible, &windowRect, &monitorInfo.rcMonitor)) {
        return true;
    }

    auto area = [](RECT const& r) -> ULONGLONG {
        return (static_cast<LONGLONG>(r.right) - r.left) *
               static_cast<ULONGLONG>(static_cast<LONGLONG>(r.bottom) - r.top);
    };
    const auto total = area(windowRect);
    return total && area(visible) <= (total - 1) / 4;
}

// -----------------------------------------------------------------------------
// Existing taskbar XamlRoot access.
// Adapted from the official taskbar-multirow/taskbar-separators pattern, which
// avoids a second XAML diagnostics client and keeps the mod compatible with
// Windows 11 Taskbar Styler.
// -----------------------------------------------------------------------------

void* CTaskBand_ITaskListWndSite_vftable = nullptr;

using CTaskBand_GetTaskbarHost_t = void*(WINAPI*)(void* pThis, void** result);
CTaskBand_GetTaskbarHost_t CTaskBand_GetTaskbarHost_Original = nullptr;

void* TaskbarHost_FrameHeight_Original = nullptr;

using std__Ref_count_base__Decref_t = void(WINAPI*)(void* pThis);
std__Ref_count_base__Decref_t std__Ref_count_base__Decref_Original = nullptr;

std::atomic<bool> g_xamlReady{false};

std::optional<size_t> TaskbarElementOffset() {
#if defined(_M_X64)
    const BYTE* b = static_cast<const BYTE*>(TaskbarHost_FrameHeight_Original);
    if (b && b[0] == 0x48 && b[1] == 0x83 && b[2] == 0xEC && b[3] == 0x28 &&
        b[4] == 0x48 && b[5] == 0x83 && b[6] == 0xC1 && b[7] >= sizeof(void*) &&
        b[7] <= 0x7F && b[7] % alignof(void*) == 0) {
        return b[7];
    }
    return std::nullopt;
#else
#error "This mod targets x86-64 only"
#endif
}

XamlRoot XamlRootFromTaskbarHostSharedPtr(void* taskbarHostSharedPtr[2]) {
    struct ReleaseHost {
        void* control;

        ~ReleaseHost() {
            if (control) {
                std__Ref_count_base__Decref_Original(control);
            }
        }
    } release{taskbarHostSharedPtr[1]};

    const auto offset = TaskbarElementOffset();
    if (!offset || !taskbarHostSharedPtr[0] || !release.control) {
        return nullptr;
    }
    auto* taskbarElementIUnknown = *reinterpret_cast<IUnknown**>(
        static_cast<BYTE*>(taskbarHostSharedPtr[0]) + *offset);

    FrameworkElement taskbarElement = nullptr;
    if (taskbarElementIUnknown) {
        taskbarElementIUnknown->QueryInterface(
            winrt::guid_of<FrameworkElement>(), winrt::put_abi(taskbarElement));
    }

    return taskbarElement ? taskbarElement.XamlRoot() : nullptr;
}

void* FindTaskListWndSite(void* taskBand, void* vftable) {
    // Private shell layouts vary. Probe a bounded copy so a changed layout
    // or an inaccessible page cannot fault Explorer during the search.
    std::array<void*, ShellAbi::kTaskBandSiteLimit> slots{};
    const bool copied = ReadProcessMemory(GetCurrentProcess(), taskBand,
                                          slots.data(), sizeof(slots), nullptr);
    for (size_t index = 0; index < slots.size(); ++index) {
        auto site = static_cast<void**>(taskBand) + index;
        // A valid early slot can precede an inaccessible page boundary.
        if (!copied && !ReadProcessMemory(GetCurrentProcess(), site, &slots[index],
                                          sizeof(void*), nullptr)) {
            return nullptr;
        }
        if (slots[index] == vftable) {
            return site;
        }
    }
    return nullptr;
}

XamlRoot GetPrimaryTaskbarXamlRoot(HWND taskbarWnd) {
    if (!g_xamlReady.load() || !OnTaskbarUiThread(taskbarWnd)) {
        return nullptr;
    }

    HWND taskSwitchWnd =
        reinterpret_cast<HWND>(GetPropW(taskbarWnd, L"TaskbandHWND"));
    DWORD process = 0;
    if (!taskSwitchWnd || !GetWindowThreadProcessId(taskSwitchWnd, &process) ||
        process != GetCurrentProcessId()) {
        return nullptr;
    }

    void* taskBand =
        reinterpret_cast<void*>(GetWindowLongPtrW(taskSwitchWnd, 0));
    if (!taskBand) {
        return nullptr;
    }

    void* site =
        FindTaskListWndSite(taskBand, CTaskBand_ITaskListWndSite_vftable);
    if (!site) {
        return nullptr;
    }

    void* taskbarHostSharedPtr[2]{};
    CTaskBand_GetTaskbarHost_Original(site, taskbarHostSharedPtr);
    return XamlRootFromTaskbarHostSharedPtr(taskbarHostSharedPtr);
}

// Must run on the taskbar XAML thread.
FrameworkElement GetTaskbarRoot(HWND taskbar) {
    auto xamlRoot = GetPrimaryTaskbarXamlRoot(taskbar);
    return xamlRoot ? xamlRoot.Content().try_as<FrameworkElement>() : nullptr;
}

// -----------------------------------------------------------------------------
// Taskbar parts.
// The taskbar root holds the dock (Taskbar.TaskbarFrame). The system tray
// (SystemTray.SystemTrayFrame) is a sibling on older builds and a descendant
// of the frame on 26H2. The visible dock background and tray pill are measured
// separately from those frames.
// -----------------------------------------------------------------------------

// The Taskbar Auto-Hide Motion mod pops the tray through the same transform
// (ScaleX/ScaleY), so it is shared: each mod only touches its own properties
// and keeps the replacement attached while the other mod is using it.
struct PartShift {
    winrt::weak_ref<FrameworkElement> element;
    CompositeTransform transform{nullptr};
    Media::Transform previous{nullptr};
    double originalX = 0;
    double writtenX = 0;
    bool replaced = false;

    bool Owns(FrameworkElement const& part) const {
        auto current = transform;
        const bool sameElement = part && part == element.get();
        const bool sameTransform =
            sameElement && current && part.RenderTransform() == current;
        return DockPolicy::OwnsPartShift(
            sameElement, static_cast<bool>(current), sameTransform,
            sameTransform ? current.TranslateX() : 0, writtenX);
    }

    void Restore() noexcept {
        try {
            // XAML getters and setters can dispatch cleanup reentrantly.
            // Keep the old transform alive without clearing a newer owner.
            auto saved = std::exchange(*this, PartShift{});
            auto part = saved.element.get();
            if (saved.Owns(part)) {
                auto current = saved.transform;
                current.TranslateX(saved.originalX);
                if (saved.replaced && part.RenderTransform() == current &&
                    DockPolicy::ShouldRestorePreviousTransform(
                        saved.replaced, current.ScaleX(), current.ScaleY(),
                        current.TranslateY(), current.Rotation(),
                        current.SkewX(), current.SkewY(), current.CenterX(),
                        current.CenterY())) {
                    part.RenderTransform(saved.previous);
                }
            }
        } catch (...) {
            Trace(L"transform restoration unavailable");
        }
    }

    void Apply(FrameworkElement const& part, double x) {
        if (!Owns(part)) {
            Restore();
            auto prior = part.RenderTransform();
            auto current = prior.try_as<CompositeTransform>();
            if (!current) {
                previous = prior;
                current = CompositeTransform();
                part.RenderTransform(current);
                replaced = true;
            }
            element = winrt::make_weak(part);
            transform = current;
            originalX = current.TranslateX();
        }
        auto current = transform;
        if (!current) {
            return;
        }
        current.TranslateX(x);
        if (transform == current) {
            writtenX = x;
        }
    }
};

PartShift g_dockShift;
PartShift g_trayShift;

double RenderedShift(FrameworkElement const& part) {
    auto transform = part.RenderTransform().try_as<CompositeTransform>();
    return transform ? transform.TranslateX() : 0.0;
}

Thickness PanelBorder(FrameworkElement const& element) {
    if (auto grid = element.try_as<Controls::Grid>()) {
        return grid.BorderThickness();
    }
    if (auto stack = element.try_as<Controls::StackPanel>()) {
        return stack.BorderThickness();
    }
    return {};
}

FrameworkElement VisiblePart(FrameworkElement const& part) {
    if (VisualTreeHelper::GetChildrenCount(part) > 0) {
        if (auto inner = VisualTreeHelper::GetChild(part, 0)
                             .try_as<FrameworkElement>()) {
            return inner;
        }
    }
    return part;
}

// Depth-first search with a depth limit; the buttons sit a few levels down.
template <typename Match>
FrameworkElement
FindDescendant(DependencyObject const& parent, Match const& match, int depth) {
    const int count = VisualTreeHelper::GetChildrenCount(parent);
    for (int i = 0; i < count; i++) {
        auto child = VisualTreeHelper::GetChild(parent, i);
        if (auto element = child.try_as<FrameworkElement>();
            element && match(element)) {
            return element;
        }
        if (depth > 0) {
            if (auto found = FindDescendant(child, match, depth - 1)) {
                return found;
            }
        }
    }
    return nullptr;
}

FrameworkElement DockBackground(FrameworkElement const& dock) {
    auto background = FindDescendant(
        dock,
        [](FrameworkElement const& element) {
            return winrt::get_class_name(element) ==
                       L"Taskbar.TaskbarBackground" &&
                   element.Name() == L"BackgroundControl";
        },
        8);
    if (background && VisualTreeHelper::GetChildrenCount(background) > 0) {
        if (auto content = VisualTreeHelper::GetChild(background, 0)
                               .try_as<FrameworkElement>()) {
            return content;
        }
    }

    auto rootGrid = FindDescendant(
        dock,
        [](FrameworkElement const& element) {
            return element.Name() == L"RootGrid";
        },
        2);
    return rootGrid ? rootGrid : VisiblePart(dock);
}

FrameworkElement TrayVisual(FrameworkElement const& tray) {
    if (tray.Name() == L"SystemTrayFrameGrid") {
        return tray;
    }
    auto visual = FindDescendant(
        tray,
        [](FrameworkElement const& element) {
            return element.Name() == L"SystemTrayFrameGrid";
        },
        ShellAbi::kButtonSearchDepth);
    return visual ? visual : VisiblePart(tray);
}

struct DockParts {
    winrt::weak_ref<FrameworkElement> root;
    winrt::weak_ref<FrameworkElement> dock;
    winrt::weak_ref<FrameworkElement> tray;
    winrt::weak_ref<FrameworkElement> dockBackground;
    winrt::weak_ref<FrameworkElement> trayVisual;
    winrt::weak_ref<FrameworkElement> controlCenterButton;
    winrt::weak_ref<FrameworkElement> startButton;
    winrt::weak_ref<FrameworkElement> showDesktop;
    bool nestedTray = false;
    // Placement follows size changes within the same layout pass, before the
    // frame renders, so the parts and the click-through region never show out
    // of place. The poll only covers what these miss.
    FrameworkElement::SizeChanged_revoker rootSizeChanged;
    FrameworkElement::SizeChanged_revoker dockSizeChanged;
    FrameworkElement::SizeChanged_revoker traySizeChanged;
    // Inputs of the last placement, to skip ticks where nothing changed.
    std::array<double, 5> lastInputs{};
    ULONGLONG nextLookup = 0;
};

DockParts g_parts;
HWND g_taskbar = nullptr;
UINT64 g_partsGeneration = 0;
std::atomic<bool> g_cleanupFailed{false};
bool g_cleaning = false;
bool g_panelCoordinatorStarted = false;
bool g_updatingLayout = false;
bool g_refreshingPlacement = false;
// The HWND remains visible until the native hide commits.
bool g_hiding = false;
constexpr wchar_t kRevealAnimating[] = L"FloatingDock.RevealAnimating.v1";
constexpr wchar_t kHideAnimating[] = L"FloatingDock.HideAnimating.v1";

constexpr wchar_t kEdgeRequest[] = L"FloatingDock.EdgeRequest.v1";
constexpr wchar_t kNativeFullEdge[] = L"FloatingDock.NativeFullEdge.v1";

UINT EdgeChangedMessage() {
    static const UINT message =
        RegisterWindowMessageW(L"FloatingDock.EdgeChanged.v1");
    return message;
}

UINT WatchChangedMessage() {
    static const UINT message =
        RegisterWindowMessageW(L"FloatingDock.WatchChanged.v1");
    return message;
}

bool PlacementChanged(UINT message) {
    switch (message) {
        case WM_WINDOWPOSCHANGED:
        case WM_SHOWWINDOW:
        case WM_SIZE:
        case WM_DPICHANGED:
        case WM_DPICHANGED_AFTERPARENT:
        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE:
            return true;
        default:
            return false;
    }
}

void QueueWatch();

void RevokeNativeEdge(HWND taskbar) {
    if (taskbar && RemovePropW(taskbar, kNativeFullEdge)) {
        const auto message = EdgeChangedMessage();
        if (message && !SendNotifyMessageW(taskbar, message, 0, 0)) {
            PostMessageW(taskbar, message, 0, 0);
        }
    }
}

bool DeferTaskbarClip(HWND taskbar) {
    if (!taskbar || taskbar != g_taskbar || g_cleaning || g_unloading.load()) {
        return true;
    }
    return DockPolicy::ShouldDeferClip(
        g_hiding || GetPropW(taskbar, kHideAnimating) ||
            IsTaskbarHiddenOnScreen(taskbar),
        GetPropW(taskbar, kRevealAnimating) != nullptr);
}

DockPolicy::Recovery g_recovery;

void ResetGroupedLayout();
void ClearPendingPanelActivation();
void DetachPanelInput();
void HideCornerTargets();

bool InRoot(FrameworkElement const& part, FrameworkElement const& root) {
    if (!part || !root || !part.IsLoaded()) {
        return false;
    }
    auto island = part.XamlRoot();
    return island && island.Content() == root;
}

void ForgetParts() {
    RevokeNativeEdge(g_taskbar);
    ++g_partsGeneration;
    DockFlyout::Clear();
    LanguagePicker::Clear();
    ClearPendingPanelActivation();
    DetachPanelInput();
    auto old = std::move(g_parts);
    g_parts = {};
    old.rootSizeChanged.revoke();
    old.dockSizeChanged.revoke();
    old.traySizeChanged.revoke();
    ResetGroupedLayout();
    HideCornerTargets();
}

bool g_alignmentApplied = false;

void ApplyNativeTaskbarAlignment(HWND taskbar) {
    if (g_alignmentApplied || !IsWindow(taskbar)) {
        return;
    }
    constexpr wchar_t key[] =
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";
    const DWORD desired = g_settings.groupedDock ? 1 : 0;
    DWORD current = 0;
    DWORD bytes = sizeof(current);
    LSTATUS status = RegGetValueW(HKEY_CURRENT_USER, key, L"TaskbarAl",
                                  RRF_RT_REG_DWORD, nullptr, &current, &bytes);
    if (status == ERROR_SUCCESS && current == desired) {
        g_alignmentApplied = true;
        return;
    }
    status = RegSetKeyValueW(HKEY_CURRENT_USER, key, L"TaskbarAl", REG_DWORD,
                             &desired, sizeof(desired));
    if (status != ERROR_SUCCESS) {
        Trace(L"native alignment write failed: %ld", status);
        return;
    }
    g_alignmentApplied = true;
    DWORD_PTR notificationResult = 0;
    SendMessageTimeoutW(
        taskbar, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"TraySettings"),
        SMTO_ABORTIFHUNG, kAlignmentBroadcastTimeoutMs, &notificationResult);
    // This reaches TrayUI::_HandleSettingChange, the same refresh entry used
    // by the official taskbar-icon-size mod. Merely broadcasting TraySettings
    // doesn't refresh all of Windows' cached taskbar layout state.
    PostMessageW(taskbar, WM_SETTINGCHANGE, SPI_SETLOGICALDPIOVERRIDE, 0);
    Trace(L"native alignment set to %s", desired ? L"center" : L"left");
}

void UpdateGroupedLayout(bool syncLayout);
void PublishFlyoutAnchors();
void UpdateIntegratedWindowRegion();
void RestoreIntegratedWindowRegion();
void RefreshTaskbarPlacement(HWND taskbar, bool syncCorners);

bool FindParts(HWND taskbar) {
    auto root = GetTaskbarRoot(taskbar);
    if (!root) {
        return false;
    }

    FrameworkElement dock{nullptr};
    FrameworkElement tray{nullptr};
    if (winrt::get_class_name(root) == L"Taskbar.TaskbarFrame") {
        dock = root;
    } else {
        dock = FindDescendant(
            root,
            [](FrameworkElement const& element) {
                return winrt::get_class_name(element) ==
                       L"Taskbar.TaskbarFrame";
            },
            kTaskbarPartSearchDepth);
    }

    bool nestedTray = false;
    if (dock) {
        auto trayInFrame = FindDescendant(
            dock,
            [](FrameworkElement const& element) {
                return winrt::get_class_name(element) ==
                       L"SystemTray.SystemTrayFrame";
            },
            kTaskbarPartSearchDepth);
        if (trayInFrame) {
            tray = trayInFrame;
            nestedTray = true;
        }
    }

    if (!tray) {
        tray = FindDescendant(
            root,
            [](FrameworkElement const& element) {
                return winrt::get_class_name(element) ==
                       L"SystemTray.SystemTrayFrame";
            },
            kTaskbarPartSearchDepth);
    }
    if (!tray) {
        const int count = VisualTreeHelper::GetChildrenCount(root);
        for (int i = 0; i < count; i++) {
            auto part =
                VisualTreeHelper::GetChild(root, i).try_as<FrameworkElement>();
            if (!part || part == dock) {
                continue;
            }
            const auto className = winrt::get_class_name(part);
            if (std::wstring_view(className).find(L"SystemTray") !=
                std::wstring_view::npos) {
                tray = part;
                break;
            }
        }
    }
    if (!dock || !tray) {
        Trace(L"parts missing: dock %d tray %d", dock != nullptr,
              tray != nullptr);
        return false;
    }

    auto dockBackground = DockBackground(dock);
    auto trayVisual = TrayVisual(tray);

    auto startButton = FindDescendant(
        dock,
        [](FrameworkElement const& e) {
            return Automation::AutomationProperties::GetAutomationId(e) ==
                   L"StartButton";
        },
        ShellAbi::kButtonSearchDepth);
    auto showDesktop = FindDescendant(
        tray,
        [](FrameworkElement const& e) {
            return e.Name() == L"ShowDesktopStack";
        },
        ShellAbi::kButtonSearchDepth);
    Trace(L"parts: nested %d, start %d, show desktop %d", nestedTray,
          startButton != nullptr, showDesktop != nullptr);

    if (root != GetTaskbarRoot(taskbar) || !InRoot(dock, root) ||
        !InRoot(tray, root) || !InRoot(dockBackground, root) ||
        !InRoot(trayVisual, root)) {
        return false;
    }
    if (g_parts.root.get() != root || g_parts.dock.get() != dock ||
        g_parts.tray.get() != tray || g_parts.nestedTray != nestedTray) {
        ForgetParts();
    }
    ++g_partsGeneration;
    g_parts = DockParts{};
    g_parts.root = winrt::make_weak(root);
    g_parts.dock = winrt::make_weak(dock);
    g_parts.tray = winrt::make_weak(tray);
    g_parts.dockBackground = winrt::make_weak(dockBackground);
    g_parts.trayVisual = winrt::make_weak(trayVisual);
    g_parts.nestedTray = nestedTray;
    if (startButton) {
        g_parts.startButton = winrt::make_weak(startButton);
    }
    if (showDesktop) {
        g_parts.showDesktop = winrt::make_weak(showDesktop);
    }

    if (g_settings.groupedDock || g_settings.cornerTargets ||
        g_panelCoordinatorStarted) {
        auto onSizeChanged = [generation = g_partsGeneration](
                                 auto const&, auto const&) noexcept {
            UiCallback active;
            if (g_unloading.load() || g_cleaning || g_updatingLayout ||
                generation != g_partsGeneration) {
                return;
            }
            RevokeNativeEdge(g_taskbar);
            QueueWatch();
            try {
                UpdateGroupedLayout(false);
                if (generation == g_partsGeneration) {
                    RefreshTaskbarPlacement(g_taskbar, false);
                }
            } catch (...) {
                DockFlyout::Clear();
                RestoreIntegratedWindowRegion();
                Trace(L"size update failed");
            }
        };
        g_parts.rootSizeChanged =
            root.SizeChanged(winrt::auto_revoke, onSizeChanged);
        g_parts.dockSizeChanged =
            (nestedTray ? dockBackground : VisiblePart(dock))
                .SizeChanged(winrt::auto_revoke, onSizeChanged);
        g_parts.traySizeChanged =
            (nestedTray ? trayVisual : VisiblePart(tray))
                .SizeChanged(winrt::auto_revoke, onSizeChanged);
    }
    return true;
}

// Finds the parts if they're missing (not found yet, or the taskbar was
// rebuilt), looking again now and then, not on every call.
bool EnsureParts() {
    const auto nextLookup = GetTickCount64() + kPartsLookupRetryMs;
    try {
        if (auto root = g_parts.root.get()) {
            auto start = g_parts.startButton.get();
            auto desktop = g_parts.showDesktop.get();
            if (root == GetTaskbarRoot(g_taskbar) &&
                InRoot(g_parts.dock.get(), root) &&
                InRoot(g_parts.tray.get(), root) &&
                InRoot(g_parts.dockBackground.get(), root) &&
                InRoot(g_parts.trayVisual.get(), root) &&
                (!start || InRoot(start, root)) &&
                (!desktop || InRoot(desktop, root))) {
                if ((start && desktop) ||
                    GetTickCount64() < g_parts.nextLookup) {
                    return true;
                }
            } else {
                ForgetParts();
                RestoreIntegratedWindowRegion();
            }
        } else if (GetTickCount64() < g_parts.nextLookup) {
            return false;
        }
        if (FindParts(g_taskbar)) {
            if (!g_parts.startButton.get() || !g_parts.showDesktop.get()) {
                g_parts.nextLookup = nextLookup;
            }
            return true;
        }
    } catch (winrt::hresult_error const& e) {
        Trace(L"finding the parts threw 0x%08X",
              static_cast<unsigned>(e.code()));
    } catch (...) {
        Trace(L"finding the parts threw");
    }
    ForgetParts();
    g_parts.nextLookup = nextLookup;
    return false;
}

// -----------------------------------------------------------------------------
// Grouped dock layout (macOS style).
// The tray sits right next to the dock and the pair is centered on the screen.
// Both widths change (apps, tray icons, clock), so the positions are
// recomputed whenever they do. Taskbar Styler re-applies the properties it
// styles (Margin, alignment), so the parts are moved with a RenderTransform,
// which it doesn't touch.
// -----------------------------------------------------------------------------

// The tray's current shift in DIPs, restored on layout changes.
double g_trayShiftDip = 0;

// Taskbar Styler computes the click-through region with TransformToVisual,
// which reflects a newly attached RenderTransform only once the part has been
// rendered with it. A hidden taskbar's content is off screen and not
// rendered, so after a (re)load the region kept the unshifted placement into
// the first reveal. Each frame after a placement change or a reveal, check
// whether TransformToVisual has caught up; when it has, a layout pass lets
// the Styler recompute right away.
constexpr int kRegionWatchFrames = 120;
winrt::event_token g_regionNudgeToken{};
int g_regionNudgeFrames = 0;

void StopRegionNudge() {
    if (g_regionNudgeToken) {
        try {
            winrt::Windows::UI::Xaml::Media::CompositionTarget::Rendering(
                g_regionNudgeToken);
        } catch (...) {
            g_detachFailed = true;
        }
        g_regionNudgeToken = {};
    }
}

void NudgeRegionAfterRender() {
    if (g_parts.nestedTray) {
        return;
    }
    using winrt::Windows::UI::Xaml::Media::CompositionTarget;
    g_regionNudgeFrames = 0;
    if (g_regionNudgeToken) {
        return;
    }
    try {
        g_regionNudgeToken = CompositionTarget::Rendering([](auto const&,
                                                             auto const&) {
            UiCallback active;
            try {
                auto root = g_parts.root.get();
                auto dock = g_parts.dock.get();
                if (!root || !dock ||
                    g_unloading.load(std::memory_order_acquire) ||
                    ++g_regionNudgeFrames > kRegionWatchFrames) {
                    StopRegionNudge();
                    return;
                }

                // Checked on the dock: the tray's transform also scales
                // during its pop, and both are attached together.
                const double measured =
                    dock.TransformToVisual(root).TransformPoint({0, 0}).X;
                if (std::abs(measured - (dock.ActualOffset().x +
                                         RenderedShift(dock))) >= 0.5) {
                    return;
                }

                StopRegionNudge();
                dock.InvalidateArrange();
                root.InvalidateArrange();
                root.UpdateLayout();
                Trace(L"region settled after %d frame(s)", g_regionNudgeFrames);
            } catch (...) {
                StopRegionNudge();
            }
        });
    } catch (...) {
        g_regionNudgeToken = {};
    }
}

// syncLayout runs the layout pass right away, which also brings Taskbar
// Styler's click-through region up to date; not allowed from inside a layout
// pass (SizeChanged), where the next pass is scheduled instead.
void UpdateGroupedLayout(bool syncLayout) {
    if (!g_settings.groupedDock || g_cleaning || g_updatingLayout ||
        g_unloading.load()) {
        return;
    }
    g_updatingLayout = true;

    struct EndUpdate {
        ~EndUpdate() {
            g_updatingLayout = false;
        }
    } endUpdate;

    if (!EnsureParts()) {
        return;
    }
    const auto generation = g_partsGeneration;
    auto expired = [&] {
        return generation != g_partsGeneration || g_cleaning || g_unloading.load();
    };
    try {
        auto root = g_parts.root.get();
        auto dock = g_parts.dock.get();
        auto tray = g_parts.tray.get();
        if (!root || !dock || !tray || expired()) {
            return;
        }
        if (g_parts.nestedTray) {
            // Taskbar Styler lays out both parts inside TaskbarFrame on this
            // build. Moving either XAML element here would offset it twice.
            g_trayShiftDip = 0;
            return;
        }

        // Layout offsets leave out our shift.
        auto dockPill = VisiblePart(dock);
        auto trayPill = VisiblePart(tray);
        const Thickness trayBorder = PanelBorder(trayPill);

        const double rootWidth = root.ActualWidth();
        const double dockLeft =
            dock.ActualOffset().x + dockPill.ActualOffset().x;
        const double dockWidth = dockPill.ActualWidth();
        const double trayLeft =
            tray.ActualOffset().x + trayPill.ActualOffset().x + trayBorder.Left;
        const double trayWidth =
            trayPill.ActualWidth() - trayBorder.Left - trayBorder.Right;

        const std::array<double, 5> inputs{rootWidth, dockLeft, dockWidth,
                                           trayLeft, trayWidth};
        if (inputs == g_parts.lastInputs && g_dockShift.Owns(dock) &&
            g_trayShift.Owns(tray)) {
            return;
        }
        const double gap = g_settings.groupGapDip;

        // While the taskbar is being built the widths can be partial (the
        // tray then landed at the screen's left edge); wait for a sane
        // layout: both parts on the taskbar, the tray after the dock, and
        // room for the pair.
        if (!std::ranges::all_of(inputs,
                                 [](double v) {
                                     return std::isfinite(v);
                                 }) ||
            rootWidth <= 0 || dockWidth <= 0 || trayWidth <= 0 ||
            dockLeft < -1 || trayLeft + trayWidth > rootWidth + 1 ||
            trayLeft < dockLeft + dockWidth ||
            dockWidth + gap + trayWidth > rootWidth) {
            ResetGroupedLayout();
            return;
        }

        const double groupLeft =
            std::round((rootWidth - (dockWidth + gap + trayWidth)) / 2);

        const double trayShift = groupLeft + dockWidth + gap - trayLeft;
        if (expired()) {
            return;
        }
        g_dockShift.Apply(dock, groupLeft - dockLeft);
        if (expired()) {
            g_dockShift.Restore();
            return;
        }
        g_trayShift.Apply(tray, trayShift);
        if (expired()) {
            ResetGroupedLayout();
            return;
        }
        g_parts.lastInputs = inputs;
        g_trayShiftDip = trayShift;

        // A layout pass, so Taskbar Styler's click-through region follows.
        root.InvalidateArrange();
        dock.InvalidateArrange();
        if (syncLayout) {
            root.UpdateLayout();
        }
        if (!expired()) {
            NudgeRegionAfterRender();
        }

        Trace(L"grouped layout: width %.1f, dock %.1f+%.1f, tray %.1f+%.1f "
              L"-> group at %.1f",
              rootWidth, dockLeft, dockWidth, trayLeft, trayWidth, groupLeft);
    } catch (winrt::hresult_error const& e) {
        Trace(L"grouped layout failed: 0x%08X",
              static_cast<unsigned>(e.code()));
        ForgetParts();
        g_parts.nextLookup = GetTickCount64() + kPartsLookupRetryMs;
    }
}

void ResetGroupedLayout() {
    StopRegionNudge();
    g_parts.lastInputs = {};
    g_dockShift.Restore();
    g_trayShift.Restore();
    if (g_trayShiftDip == 0) {
        return;
    }
    try {
        if (auto root = g_parts.root.get()) {
            root.InvalidateArrange();
        }
    } catch (...) {
    }
    g_trayShiftDip = 0;
}

// -----------------------------------------------------------------------------
// Hot corners.
// A floating dock leaves a gap between the screen corners and the Start button
// / Show desktop button, so pushing the mouse into a corner no longer hits
// them. While the taskbar is shown, invisible windows owned by the taskbar
// cover each corner (L-shaped: a strip along the side plus a band along the
// bottom) and act like those buttons.
//
// The sizes come from the parts: the band's height is the gap below the dock.
// When the dock (or the tray) is near a corner, the side strip fills the gap
// beside it and the band reaches the far edge of the Start (or Show desktop)
// button; otherwise the corner is a small area of a few gaps.
// -----------------------------------------------------------------------------

enum class CornerKind : LONG_PTR {
    Start = 0,
    Desktop = 1,
};

constexpr wchar_t kCornerClassName[] = L"FloatingDockHelpersCornerTarget";

// A corner away from the dock spans this many bottom gaps along the edge.
constexpr double kLoneCornerGaps = 4;

// The class is registered for this DLL, so a reloaded mod never finds the
// previous load's class (and its unloaded window procedure).
HINSTANCE ModuleInstance() {
    return reinterpret_cast<HINSTANCE>(&__ImageBase);
}

ATOM g_cornerClass = 0;
HWND g_cornerWnd[2] = {};

// What the targets were last placed for, in pixels.
struct CornerPlacement {
    RECT taskbar{};
    int gap = 0;
    int side[2] = {};
    int band[2] = {};

    // The dock and tray pops scale the measured parts by a few pixels; a hot
    // corner doesn't need to follow that.
    bool CloseTo(CornerPlacement const& other, int tolerance) const {
        auto close = [tolerance](int a, int b) {
            return std::abs(a - b) <= tolerance;
        };
        return EqualRect(&taskbar, &other.taskbar) && close(gap, other.gap) &&
               close(side[0], other.side[0]) && close(side[1], other.side[1]) &&
               close(band[0], other.band[0]) && close(band[1], other.band[1]);
    }
};

constexpr double kCornerToleranceDip = 4;
std::optional<CornerPlacement> g_cornerPlacement;

// Taskbar command that toggles Show desktop, like the button.
constexpr WPARAM kTrayCommandToggleDesktop = 407;

// Start and Show desktop are asked of the taskbar directly. Injected Win key
// presses (Win, Win+D) were sent but had no effect on 26200.
void RequestCornerStart();

void InvokeCorner(CornerKind kind) {
    BOOL posted = FALSE;
    if (kind == CornerKind::Start) {
        RequestCornerStart();
        posted = PostMessageW(g_taskbar, WM_SYSCOMMAND, SC_TASKLIST, 0);
    } else {
        posted =
            PostMessageW(g_taskbar, WM_COMMAND, kTrayCommandToggleDesktop, 0);
    }
    Trace(L"corner %s click: posted %d (error %lu)",
          kind == CornerKind::Start ? L"Start" : L"Desktop", posted,
          posted ? 0 : GetLastError());
}

LRESULT CALLBACK CornerWndProc(HWND hWnd,
                               UINT message,
                               WPARAM wParam,
                               LPARAM lParam) {
    UiCallback active;
    if (g_unloading) {
        return DefWindowProcW(hWnd, message, wParam, lParam);
    }
    switch (message) {
    case WM_MOUSEACTIVATE:
        // Keep the focus (and an open Start menu) where it is.
        return MA_NOACTIVATE;

    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;

    case WM_LBUTTONDOWN:
        SetCapture(hWnd);
        return 0;

    case WM_LBUTTONUP: {
        if (GetCapture() != hWnd) {
            return 0;
        }
        ReleaseCapture();
        // Like a button: only act if released over the target.
        POINT pt{static_cast<short>(LOWORD(lParam)),
                 static_cast<short>(HIWORD(lParam))};
        ClientToScreen(hWnd, &pt);
        if (WindowFromPoint(pt) == hWnd) {
            InvokeCorner(static_cast<CornerKind>(
                GetWindowLongPtrW(hWnd, GWLP_USERDATA)));
        }
        return 0;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hWnd, &ps);
        EndPaint(hWnd, &ps);
        return 0;
    }
    }
    return DefWindowProcW(hWnd, message, wParam, lParam);
}

HWND CreateCornerWindow(HWND taskbar, CornerKind kind) {
    if (!g_cornerClass) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = CornerWndProc;
        wc.hInstance = ModuleInstance();
        wc.lpszClassName = kCornerClassName;
        g_cornerClass = RegisterClassExW(&wc);
        if (!g_cornerClass) {
            return nullptr;
        }
    }

    // Owned by the taskbar, so it always stays above it. No redirection
    // bitmap: nothing is drawn, the window only takes the mouse.
    HWND hWnd =
        CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE |
                            WS_EX_NOREDIRECTIONBITMAP,
                        kCornerClassName, nullptr, WS_POPUP, 0, 0, 0, 0,
                        taskbar, nullptr, ModuleInstance(), nullptr);
    if (hWnd) {
        SetWindowLongPtrW(hWnd, GWLP_USERDATA, static_cast<LONG_PTR>(kind));
    }
    return hWnd;
}

void HideCornerTargets() {
    for (HWND hWnd : g_cornerWnd) {
        if (hWnd && IsWindowVisible(hWnd)) {
            ShowWindow(hWnd, SW_HIDE);
        }
    }
    g_cornerPlacement.reset();
}

void DestroyCornerTargets() {
    for (HWND& hWnd : g_cornerWnd) {
        if (hWnd) {
            if (IsWindow(hWnd) && !DestroyWindow(hWnd)) {
                g_detachFailed = true;
            }
            hWnd = nullptr;
        }
    }
    if (g_cornerClass) {
        if (!UnregisterClassW(kCornerClassName, ModuleInstance())) {
            g_detachFailed = true;
        }
        g_cornerClass = 0;
    }
    g_cornerPlacement.reset();
}

winrt::Windows::Foundation::Rect BoundsIn(FrameworkElement const& element,
                                          UIElement const& root,
                                          Thickness const& inset = {}) {
    const float width =
        static_cast<float>(element.ActualWidth() - inset.Left - inset.Right);
    const float height =
        static_cast<float>(element.ActualHeight() - inset.Top - inset.Bottom);
    return element.TransformToVisual(root).TransformBounds(
        {static_cast<float>(inset.Left), static_cast<float>(inset.Top),
         std::max(width, 0.0f), std::max(height, 0.0f)});
}

struct IntegratedRootGeometry {
    double scale = 1;
    double offsetX = 0;
    double offsetY = 0;
    double width = 0;
    double height = 0;
    HWND bridge = nullptr;
    HWND window = nullptr;
    POINT bridgeOrigin{};
    RECT windowRect{};
    double rootWidth = 0;
    double rootHeight = 0;
};

std::optional<IntegratedRootGeometry>
MeasureIntegratedRootGeometry(FrameworkElement const& root) {
    HWND bridge = GetTaskbarDispatchWindow(g_taskbar);
    HWND window = bridge ? GetAncestor(bridge, GA_ROOT) : nullptr;
    if (!window) {
        window = g_taskbar;
    }

    RECT client{};
    POINT bridgeOrigin{};
    RECT windowRect{};
    if (!root || !IsWindow(bridge) || !IsWindow(window) ||
        !GetClientRect(bridge, &client) ||
        !ClientToScreen(bridge, &bridgeOrigin) ||
        !GetWindowRect(window, &windowRect)) {
        return std::nullopt;
    }

    UINT dpi = GetDpiForWindow(bridge);
    if (!dpi) {
        dpi = GetDpiForWindow(g_taskbar);
    }
    if (!dpi || window != g_taskbar) {
        return std::nullopt;
    }
    const double scale = dpi / Platform::kDipPerInch;
    const auto island = root.XamlRoot();
    if (!island ||
        std::abs(island.RasterizationScale() * Platform::kDipPerInch - dpi) >
            0.5) {
        // The bridge and the XAML island may change DPI on different frames.
        return std::nullopt;
    }
    const double width = (client.right - client.left) / scale;
    const double height = (client.bottom - client.top) / scale;
    const double rootWidth = root.ActualWidth();
    const double rootHeight = root.ActualHeight();
    if (scale <= 0 || width <= 0 || height <= 0 || rootWidth <= 0 ||
        rootHeight <= 0 || !std::isfinite(rootWidth) ||
        !std::isfinite(rootHeight)) {
        return std::nullopt;
    }

    // Recover the XAML root's offset inside the full-width content bridge from
    // its actual HorizontalAlignment (Left/Stretch -> 0, Center -> half slack,
    // Right -> full slack) so Left-aligned 26H2 frames keep offsetX == 0 and
    // Windows-native flyouts stay anchored directly above their buttons.
    const auto hAlign = root.HorizontalAlignment();
    double offsetX = 0.0;
    if (hAlign == winrt::Windows::UI::Xaml::HorizontalAlignment::Center) {
        offsetX = std::max((width - rootWidth) / 2, 0.0);
    } else if (hAlign == winrt::Windows::UI::Xaml::HorizontalAlignment::Right) {
        offsetX = std::max(width - rootWidth, 0.0);
    }
    double offsetY = std::max((height - rootHeight) / 2, 0.0);
    try {
        const auto origin =
            root.TransformToVisual(nullptr).TransformPoint({0, 0});
        if (origin.X > 0 && origin.X <= width - rootWidth + 2) {
            offsetX = origin.X;
        }
        if (origin.Y > 0 && origin.Y <= height - rootHeight + 2) {
            offsetY = origin.Y;
        }
    } catch (...) {
    }

    return IntegratedRootGeometry{
        scale,  offsetX,      offsetY,    width,     height,    bridge,
        window, bridgeOrigin, windowRect, rootWidth, rootHeight};
}

winrt::Windows::Foundation::Rect
BoundsOnIntegratedScreen(FrameworkElement const& element,
                         FrameworkElement const& root,
                         IntegratedRootGeometry const& geometry,
                         Thickness const& inset = {}) {
    auto bounds = BoundsIn(element, root, inset);
    bounds.X += static_cast<float>(geometry.offsetX);
    bounds.Y += static_cast<float>(geometry.offsetY);
    return bounds;
}

struct IntegratedGeometrySnapshot {
    IntegratedRootGeometry geometry;
    winrt::Windows::Foundation::Rect dock;
    winrt::Windows::Foundation::Rect tray;
    winrt::Windows::Foundation::Rect trayContent;
    std::optional<winrt::Windows::Foundation::Rect> start;
    std::optional<winrt::Windows::Foundation::Rect> desktop;
    UINT64 generation;
};

std::optional<IntegratedGeometrySnapshot> g_snapshot;

DockPolicy::Rect Edges(winrt::Windows::Foundation::Rect const& r) {
    return {r.X, r.Y, r.X + r.Width, r.Y + r.Height};
}

std::optional<IntegratedGeometrySnapshot> MeasureSnapshot() {
    const auto generation = g_partsGeneration;
    auto root = g_parts.root.get();
    auto dock = g_parts.dockBackground.get();
    auto tray = g_parts.trayVisual.get();
    if (!root || !InRoot(dock, root) || !InRoot(tray, root)) {
        return std::nullopt;
    }
    auto geometry = MeasureIntegratedRootGeometry(root);
    if (!geometry) {
        return std::nullopt;
    }
    auto& geo = *geometry;
    auto dockBounds = BoundsOnIntegratedScreen(dock, root, geo);
    auto trayBounds = BoundsOnIntegratedScreen(tray, root, geo);
    auto content = BoundsOnIntegratedScreen(tray, root, geo, PanelBorder(tray));
    auto measureButton = [&](const auto& weak)
        -> std::optional<winrt::Windows::Foundation::Rect> {
        try {
            if (auto part = weak.get(); InRoot(part, root)) {
                auto bounds = BoundsOnIntegratedScreen(part, root, geo);
                if (DockPolicy::ValidRect(Edges(bounds))) {
                    return bounds;
                }
            }
        } catch (...) {
            // Optional buttons can disappear independently of the tray.
        }
        return std::nullopt;
    };
    auto start = measureButton(g_parts.startButton);
    auto desktop = measureButton(g_parts.showDesktop);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    RECT screen{};
    RECT current{};
    POINT origin{};
    if (!GetMonitorInfoW(MonitorFromWindow(geo.window, MONITOR_DEFAULTTONULL),
                         &monitor) ||
        !GetWindowRect(geo.window, &current) ||
        !EqualRect(&geo.windowRect, &current) ||
        !IntersectRect(&screen, &current, &monitor.rcMonitor) ||
        !ClientToScreen(geo.bridge, &origin) ||
        origin.x != geo.bridgeOrigin.x || origin.y != geo.bridgeOrigin.y) {
        return std::nullopt;
    }
    DockPolicy::Rect viewport{(screen.left - origin.x) / geo.scale,
                              (screen.top - origin.y) / geo.scale,
                              (screen.right - origin.x) / geo.scale,
                              (screen.bottom - origin.y) / geo.scale};
    RECT client{};
    UINT dpi = GetDpiForWindow(geo.bridge);
    if (!dpi) {
        dpi = GetDpiForWindow(g_taskbar);
    }
    const bool same = GetClientRect(geo.bridge, &client) &&
                      (client.right - client.left) / geo.scale == geo.width &&
                      (client.bottom - client.top) / geo.scale == geo.height &&
                      dpi / Platform::kDipPerInch == geo.scale &&
                      InRoot(dock, root) && InRoot(tray, root) &&
                      root == GetTaskbarRoot(g_taskbar) &&
                      geo.bridge == GetTaskbarDispatchWindow(g_taskbar) &&
                      geo.rootWidth == root.ActualWidth() &&
                      geo.rootHeight == root.ActualHeight() &&
                      generation == g_partsGeneration;
    // Limit conversions to a monitor-sized margin around the bridge. Even
    // a finite, corrupt transform can otherwise overflow lround or RECT.
    auto plausible = [&](const auto& bounds) {
        return bounds.X >= -geo.width && bounds.Y >= -geo.height &&
               bounds.X + bounds.Width <= 2 * geo.width &&
               bounds.Y + bounds.Height <= 2 * geo.height;
    };
    if (!plausible(dockBounds) || !plausible(trayBounds) ||
        !plausible(content) ||
        !DockPolicy::ValidLayout(geo.rootWidth, geo.rootHeight,
                                 Edges(dockBounds), Edges(trayBounds), viewport,
                                 same, content.X) ||
        !DockPolicy::ValidRect(Edges(content)) ||
        !DockPolicy::Intersects(Edges(content), viewport)) {
        return std::nullopt;
    }
    if (start && !DockPolicy::Intersects(Edges(*start), Edges(dockBounds))) {
        start.reset();
    }
    if (desktop &&
        !DockPolicy::Intersects(Edges(*desktop), Edges(trayBounds))) {
        desktop.reset();
    }
    return IntegratedGeometrySnapshot{geo,   dockBounds, trayBounds, content,
                                      start, desktop,    generation};
}

// The corner sizes in DIPs, measured from the parts.
std::optional<CornerPlacement> MeasureCorners(double scale) {
    auto root = g_parts.root.get();
    auto dock = g_parts.dock.get();
    auto tray = g_parts.tray.get();
    if (!root || !dock || !tray) {
        Trace(L"corner measure missing parts: root %d dock %d tray %d host %p",
              root != nullptr, dock != nullptr, tray != nullptr, g_taskbar);
        return std::nullopt;
    }

    const auto snapshot = g_snapshot;
    const auto* geometry = g_parts.nestedTray && snapshot &&
                                   snapshot->generation == g_partsGeneration
                               ? &snapshot->geometry
                               : nullptr;
    if (g_parts.nestedTray && !geometry) {
        return std::nullopt;
    }
    const double rootWidth = geometry ? geometry->width : root.ActualWidth();
    const double rootHeight = geometry ? geometry->height : root.ActualHeight();
    const auto dockBounds =
        geometry ? snapshot->dock : BoundsIn(VisiblePart(dock), root);
    FrameworkElement visibleTray = geometry ? nullptr : VisiblePart(tray);
    const auto trayBounds =
        geometry ? snapshot->trayContent
                 : BoundsIn(visibleTray, root, PanelBorder(visibleTray));
    if (!DockPolicy::ValidRect({0, 0, rootWidth, rootHeight}) ||
        !DockPolicy::ValidRect(Edges(dockBounds)) ||
        !DockPolicy::ValidRect(Edges(trayBounds))) {
        return std::nullopt;
    }

    // Not floating: the dock reaches the bottom edge, and Windows' own
    // buttons work as they are.
    const double gap = rootHeight - (dockBounds.Y + dockBounds.Height);
    if (gap < DockDefaults::kMinimumCornerGapDip || gap >= rootHeight) {
        return std::nullopt;
    }

    auto px = [scale](double dip) {
        return static_cast<int>(std::lround(dip * scale));
    };

    CornerPlacement placement;
    placement.gap = px(gap);

    // Bottom left: Start.
    {
        const double sideGap = dockBounds.X;
        const bool nearDock = sideGap <= 2 * gap;
        double band = kLoneCornerGaps * gap;
        double side = gap;
        if (nearDock) {
            side = std::max(sideGap, 2.0);
            band = side;
            if (geometry) {
                if (snapshot->start) {
                    band = std::clamp<double>(snapshot->start->X +
                                                  snapshot->start->Width,
                                              0, rootWidth);
                }
            } else if (auto start = g_parts.startButton.get()) {
                const auto bounds = BoundsIn(start, root);
                if (!DockPolicy::ValidRect(Edges(bounds))) {
                    return std::nullopt;
                }
                band =
                    std::clamp<double>(bounds.X + bounds.Width, 0, rootWidth);
            }
        }
        placement.side[0] = px(side);
        placement.band[0] = std::max(px(band), placement.side[0]);
    }

    // Bottom right: Show desktop.
    {
        const double sideGap = rootWidth - (trayBounds.X + trayBounds.Width);
        const bool nearTray = sideGap <= 2 * gap;
        double band = kLoneCornerGaps * gap;
        double side = gap;
        if (nearTray) {
            side = std::max(sideGap, 2.0);
            band = side;
            if (geometry) {
                if (snapshot->desktop) {
                    band = std::clamp<double>(rootWidth - snapshot->desktop->X,
                                              0, rootWidth);
                }
            } else if (auto showDesktop = g_parts.showDesktop.get()) {
                const auto bounds = BoundsIn(showDesktop, root);
                if (!DockPolicy::ValidRect(Edges(bounds))) {
                    return std::nullopt;
                }
                band = std::clamp<double>(rootWidth - bounds.X, 0, rootWidth);
            }
        }
        placement.side[1] = px(side);
        placement.band[1] = std::max(px(band), placement.side[1]);
    }

    return placement;
}

struct UiOwner {
    HWND taskbar = nullptr;
    HWND dispatch = nullptr;
    DWORD thread = 0;
    UINT_PTR generation = 0;
};

std::mutex g_ownerMutex;
UiOwner g_owner;
UINT_PTR g_nextGeneration = 0;

UiOwner CurrentOwner() {
    std::lock_guard guard(g_ownerMutex);
    return g_owner;
}

struct TaskbarWindowRegion {
    HWND window = nullptr;
    HRGN original = nullptr;
    HRGN applied = nullptr;
    std::optional<DockPolicy::RegionKey> appliedKey;
    bool originalCaptured = false;
    bool hadOriginal = false;
    bool external = false;
    bool restorePending = false;
};

TaskbarWindowRegion g_taskbarWindowRegion;

HRGN CopyRegion(HRGN source) {
    if (!source) {
        return nullptr;
    }
    HRGN copy = CreateRectRgn(0, 0, 0, 0);
    if (!copy || CombineRgn(copy, source, source, RGN_OR) == ERROR) {
        if (copy) {
            DeleteObject(copy);
        }
        return nullptr;
    }
    return copy;
}

void ReleaseTaskbarWindowRegion() {
    if (g_taskbarWindowRegion.original) {
        DeleteObject(g_taskbarWindowRegion.original);
    }
    if (g_taskbarWindowRegion.applied) {
        DeleteObject(g_taskbarWindowRegion.applied);
    }
    g_taskbarWindowRegion = {};
}

std::optional<HRGN> ReadWindowRegion(HWND window) {
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    if (!region) {
        return std::nullopt;
    }
    if (GetWindowRgn(window, region) != ERROR) {
        return region;
    }
    DeleteObject(region);

    // GetWindowRgn reports ERROR for an unclipped HWND as well. Confirm
    // absence independently. Disagreement or a dead HWND requires a retry.
    RECT box{};
    if (GetWindowRgnBox(window, &box) != ERROR || !IsWindow(window)) {
        return std::nullopt;
    }
    return HRGN{};
}

bool CaptureTaskbarWindowRegion(HWND window) {
    const auto original = ReadWindowRegion(window);
    if (!original) {
        Trace(L"integrated region: couldn't capture previous region");
        return false;
    }
    ReleaseTaskbarWindowRegion();
    g_taskbarWindowRegion.window = window;
    g_taskbarWindowRegion.original = *original;
    g_taskbarWindowRegion.hadOriginal = *original != nullptr;
    g_taskbarWindowRegion.originalCaptured = true;
    Trace(L"integrated region: captured baseline on %p (present %d)", window,
          g_taskbarWindowRegion.hadOriginal);
    return true;
}

DockPolicy::Ownership RegionOwner() {
    using DockPolicy::Ownership;
    auto& state = g_taskbarWindowRegion;
    if (state.external) {
        return Ownership::External;
    }
    const auto current = ReadWindowRegion(state.window);
    const auto owner = DockPolicy::IdentifyOwner(state.original, state.applied,
                                                 current, EqualRgn);
    if (current && *current) {
        DeleteObject(*current);
    }
    // Yield for this HWND, including when someone removed our region.
    // A pending restore must not block migration to a replacement window.
    if (owner == Ownership::External) {
        state.appliedKey.reset();
        state.external = true;
        state.restorePending = false;
    }
    return owner;
}

bool g_regionBusy = false;

void RestoreIntegratedWindowRegion() {
    auto& state = g_taskbarWindowRegion;
    state.appliedKey.reset();
    if (!state.originalCaptured || state.external || g_regionBusy) {
        return;
    }
    if (!IsWindow(state.window)) {
        ReleaseTaskbarWindowRegion();
        return;
    }
    if (!state.applied) {
        return;
    }
    const auto owner = RegionOwner();
    if (owner == DockPolicy::Ownership::External) {
        Trace(L"integrated region: yielding to newer owner");
        return;
    }
    bool restored = false;
    if (owner == DockPolicy::Ownership::Ours) {
        HRGN original = CopyRegion(state.original);
        if (!state.hadOriginal || original) {
            g_regionBusy = true;
            restored = SetWindowRgn(state.window, original, TRUE) != 0;
            g_regionBusy = false;
            if (!restored && original) {
                DeleteObject(original);
            }
        }
    }
    if (DockPolicy::RetainAfterRestore(owner, restored)) {
        state.restorePending = true;
        // Cleanup can run inside SetWindowRgn while restoration is blocked.
        if (!CurrentOwner().dispatch) {
            g_cleanupFailed = true;
        }
        Trace(L"integrated region: restore pending");
        return;
    }
    // Keep the baseline while hidden. A new region installed between
    // restore and reveal is an external change, not a new original.
    DeleteObject(state.applied);
    state.applied = nullptr;
    state.restorePending = false;
}

bool AddRoundedRegion(HRGN region,
                      RECT const& bounds,
                      int radius,
                      const wchar_t* partName) {
    if (bounds.right <= bounds.left || bounds.bottom <= bounds.top) {
        Trace(L"integrated region: %s bounds empty [%ld,%ld-%ld,%ld]", partName,
              bounds.left, bounds.top, bounds.right, bounds.bottom);
        return false;
    }

    const int diameter = std::max(radius * 2, 1);
    HRGN shape = CreateRoundRectRgn(bounds.left, bounds.top, bounds.right,
                                    bounds.bottom, diameter, diameter);
    if (!shape) {
        Trace(L"integrated region: %s shape allocation failed (%lu)", partName,
              GetLastError());
        return false;
    }
    const bool combined = CombineRgn(region, region, shape, RGN_OR) != ERROR;
    if (!combined) {
        Trace(L"integrated region: %s union failed (%lu)", partName,
              GetLastError());
    }
    DeleteObject(shape);
    return combined;
}

bool HasIntegratedPresetMarker(FrameworkElement const& dockBackground) {
    try {
        return winrt::unbox_value<winrt::hstring>(dockBackground.Tag()) ==
               ShellAbi::kPresetMarker;
    } catch (...) {
        return false;
    }
}

void UpdateIntegratedWindowRegion() {
    if (g_regionBusy || g_cleaning || g_unloading.load()) {
        return;
    }
    g_snapshot.reset();
    // Motion moves the HWND to its final rect before the content arrives.
    // Never feed animated geometry into layout recovery or the resting clip.
    if (DeferTaskbarClip(g_taskbar)) {
        RestoreIntegratedWindowRegion();
        return;
    }
    auto& state = g_taskbarWindowRegion;
    if (state.restorePending) {
        RestoreIntegratedWindowRegion();
        if (state.restorePending && !state.external) {
            return;
        }
    }
    if (!g_settings.groupedDock &&
        (g_settings.cornerTargets || g_panelCoordinatorStarted)) {
        EnsureParts();
    }
    if (!g_parts.nestedTray || !IsWindow(g_taskbar)) {
        RestoreIntegratedWindowRegion();
        return;
    }
    bool marked = false;
    try {
        auto background = g_parts.dockBackground.get();
        marked = background && HasIntegratedPresetMarker(background);
        g_snapshot = MeasureSnapshot();
    } catch (...) {
        Trace(L"integrated geometry unavailable");
    }
    if (!DockPolicy::AcceptSample(g_recovery, g_snapshot.has_value(),
                                  GetTickCount64())) {
        g_snapshot.reset();
        RestoreIntegratedWindowRegion();
        return;
    }
    if (!marked || !g_settings.groupedDock) {
        RestoreIntegratedWindowRegion();
        return;
    }
    const auto snapshot = *g_snapshot;
    const auto* geometry = &snapshot.geometry;
    const auto dockBounds = snapshot.dock;
    const auto trayBounds = snapshot.tray;
    HWND window = geometry->window;
    if (state.window != window) {
        RestoreIntegratedWindowRegion();
        if (state.restorePending && !state.external) {
            return;
        }
        ReleaseTaskbarWindowRegion();
    }
    if (state.external ||
        (!state.originalCaptured && !CaptureTaskbarWindowRegion(window))) {
        return;
    }
    // Round endpoints independently in bridge space before translating.
    // Reject invalid values before narrowing to a GDI coordinate.
    auto toPixels = [&](const auto& bounds, RECT& result) {
        const double baseX = double(geometry->bridgeOrigin.x) -
                             geometry->windowRect.left;
        const double baseY = double(geometry->bridgeOrigin.y) -
                             geometry->windowRect.top;
        auto project = [&](double base, double value, LONG& pixel) {
            const double mapped = base + std::round(value * geometry->scale);
            if (!std::isfinite(mapped) || mapped < LONG_MIN || mapped > LONG_MAX) {
                return false;
            }
            pixel = static_cast<LONG>(mapped);
            return true;
        };
        return project(baseX, bounds.X, result.left) &&
               project(baseY, bounds.Y, result.top) &&
               project(baseX, double(bounds.X) + bounds.Width, result.right) &&
               project(baseY, double(bounds.Y) + bounds.Height, result.bottom);
    };
    RECT dockRect{}, trayRect{};
    if (!toPixels(dockBounds, dockRect) || !toPixels(trayBounds, trayRect)) {
        RestoreIntegratedWindowRegion();
        return;
    }
    const int dockRadius =
        std::lround(kIntegratedDockCornerRadiusDip * geometry->scale);
    const int trayRadius =
        std::lround(kIntegratedTrayCornerRadiusDip * geometry->scale);
    auto edges = [](RECT r) {
        return std::array<long, 4>{r.left, r.top, r.right, r.bottom};
    };
    const auto ui = CurrentOwner();
    const DockPolicy::RegionKey key{
        reinterpret_cast<UINT_PTR>(window),
        reinterpret_cast<UINT_PTR>(geometry->bridge),
        ui.generation,
        snapshot.generation,
        {geometry->bridgeOrigin.x, geometry->bridgeOrigin.y},
        edges(geometry->windowRect),
        geometry->scale,
        edges(dockRect),
        edges(trayRect),
        dockRadius,
        trayRadius,
        {dockBounds.X, dockBounds.Y, dockBounds.Width, dockBounds.Height},
        {trayBounds.X, trayBounds.Y, trayBounds.Width, trayBounds.Height},
    };
    auto stale = [&] {
        return !ui.generation || ui.generation != CurrentOwner().generation ||
               snapshot.generation != g_partsGeneration || DeferTaskbarClip(window);
    };
    const auto owner = RegionOwner();
    if (owner == DockPolicy::Ownership::External) {
        return;
    }
    if (owner == DockPolicy::Ownership::Unknown || stale()) {
        RestoreIntegratedWindowRegion();
        return;
    }
    if (DockPolicy::CanReuseRegion(state.appliedKey, key, owner)) {
        return;
    }
    state.appliedKey.reset();
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    if (!region) {
        Trace(L"integrated region allocation failed (%lu)", GetLastError());
        RestoreIntegratedWindowRegion();
        return;
    }
    if (!AddRoundedRegion(region, dockRect, dockRadius, L"dock") ||
        !AddRoundedRegion(region, trayRect, trayRadius, L"tray")) {
        DeleteObject(region);
        Trace(
            L"integrated region skipped: could not measure both visible parts");
        RestoreIntegratedWindowRegion();
        return;
    }

    if (stale()) {
        DeleteObject(region);
        RestoreIntegratedWindowRegion();
        return;
    }
    HRGN previous = state.applied ? state.applied : state.original;
    if (DockPolicy::DecideRegion(owner, previous && EqualRgn(previous, region)) ==
        DockPolicy::Action::Skip) {
        DeleteObject(region);
        if (state.applied) {
            state.appliedKey = key;
        }
        return;
    }
    HRGN applied = CopyRegion(region);
    if (!applied) {
        DeleteObject(region);
        Trace(L"integrated region copy failed (%lu)", GetLastError());
        RestoreIntegratedWindowRegion();
        return;
    }
    g_regionBusy = true;
    const bool success = SetWindowRgn(window, region, TRUE) != 0;
    g_regionBusy = false;
    if (!success) {
        DeleteObject(region);
        DeleteObject(applied);
        Trace(L"integrated region set failed on %p (%lu)", window,
              GetLastError());
        RestoreIntegratedWindowRegion();
        return;
    }

    if (g_taskbarWindowRegion.applied) {
        DeleteObject(g_taskbarWindowRegion.applied);
    }
    g_taskbarWindowRegion.applied = applied;
    if (stale()) {
        RestoreIntegratedWindowRegion();
        return;
    }
    state.appliedKey = key;
    Trace(L"integrated region set on %p: dock [%ld,%ld-%ld,%ld], tray "
          L"[%ld,%ld-%ld,%ld], root %.1fx%.1f offset %.1f,%.1f DPI scale %.2f",
          window, dockRect.left, dockRect.top, dockRect.right, dockRect.bottom,
          trayRect.left, trayRect.top, trayRect.right, trayRect.bottom,
          geometry->rootWidth, geometry->rootHeight, geometry->offsetX,
          geometry->offsetY, geometry->scale);
}

// Places the targets for the shown taskbar; cheap when nothing moved.
void SyncCornerTargets(HWND taskbar) {
    if (!g_settings.cornerTargets) {
        return;
    }

    RECT taskbarRect{};
    MONITORINFO monitorInfo{};
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (!GetWindowRect(taskbar, &taskbarRect) ||
        !GetMonitorInfoW(MonitorFromWindow(taskbar, MONITOR_DEFAULTTONEAREST),
                         &monitorInfo)) {
        HideCornerTargets();
        return;
    }
    RECT const& monitorRect = monitorInfo.rcMonitor;

    // Bottom taskbars only.
    if (taskbarRect.bottom != monitorRect.bottom || !g_parts.root.get()) {
        HideCornerTargets();
        return;
    }

    const double scale = GetDpiForWindow(taskbar) / Platform::kDipPerInch;
    if (scale <= 0) {
        HideCornerTargets();
        return;
    }
    std::optional<CornerPlacement> placement;
    try {
        placement = MeasureCorners(scale);
    } catch (...) {
    }
    if (!placement) {
        HideCornerTargets();
        return;
    }
    placement->taskbar = taskbarRect;
    if (g_cornerPlacement && IsWindow(g_cornerWnd[0]) &&
        IsWindow(g_cornerWnd[1]) &&
        g_cornerPlacement->CloseTo(
            *placement,
            static_cast<int>(std::lround(kCornerToleranceDip * scale)))) {
        return;
    }

    const int height = taskbarRect.bottom - taskbarRect.top;
    const int gap = std::min(placement->gap, height);
    for (int i = 0; i < 2; i++) {
        const auto kind = static_cast<CornerKind>(i);
        if (!IsWindow(g_cornerWnd[i])) {
            g_cornerWnd[i] = CreateCornerWindow(taskbar, kind);
            if (!g_cornerWnd[i]) {
                Trace(L"corner window creation failed: %lu", GetLastError());
                HideCornerTargets();
                return;
            }
        }

        const int width = placement->band[i];
        const int side = placement->side[i];
        const int left = kind == CornerKind::Start ? monitorRect.left
                                                   : monitorRect.right - width;

        // The side strip at full height plus the band along the bottom.
        const int sideLeft = kind == CornerKind::Start ? 0 : width - side;
        HRGN region = CreateRectRgn(sideLeft, 0, sideLeft + side, height);
        HRGN band = CreateRectRgn(0, height - gap, width, height);
        const bool combined =
            region && band && CombineRgn(region, region, band, RGN_OR) != ERROR;
        if (band) {
            DeleteObject(band);
        }
        if (!combined || !SetWindowRgn(g_cornerWnd[i], region, FALSE)) {
            if (region) {
                DeleteObject(region);
            }
            HideCornerTargets();
            return;
        }
        // SetWindowRgn transferred ownership even if positioning now fails.
        if (DeferTaskbarClip(taskbar) ||
            !SetWindowPos(g_cornerWnd[i], HWND_TOPMOST, left, taskbarRect.top,
                          width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW)) {
            HideCornerTargets();
            return;
        }
    }

    g_cornerPlacement = placement;
    Trace(L"corners: gap %dpx, Start %dx%dpx, Show desktop %dx%dpx",
          placement->gap, placement->side[0], placement->band[0],
          placement->side[1], placement->band[1]);
}

// -----------------------------------------------------------------------------
// Explorer tracks panel visibility for the auto-hide hold. ShellHost owns placement.
// -----------------------------------------------------------------------------

constexpr wchar_t kQuickSettingsClass[] = L"ControlCenterWindow";
constexpr wchar_t kQuickSettingsHoldProperty[] =
    L"FloatingDock.QuickSettingsHoldOpen";

HWINEVENTHOOK g_flyoutShowHook = nullptr;
HWINEVENTHOOK g_flyoutUncloakHook = nullptr;
HWINEVENTHOOK g_flyoutMenuHook = nullptr;
UINT_PTR g_panelEventTimer = 0;
HWND g_quickSettingsDirty = nullptr;
bool g_panelEventDirty = false;
bool g_xamlPopupDirty = false;
void SyncPanelTimer();
void StartFlyoutPlacement();
void StopFlyoutPlacement();

bool LocalWindow(HWND window, DWORD thread) {
    DWORD process = 0;
    return thread && GetWindowThreadProcessId(window, &process) == thread &&
           process == GetCurrentProcessId();
}

// Window timers carry no DLL callback address in queued WM_TIMER messages.
UINT_PTR StartUiTimer(UINT interval) {
    const auto owner = CurrentOwner();
    if (owner.thread != GetCurrentThreadId() || g_cleaning ||
        g_unloading.load()) {
        return 0;
    }
    // KillTimer leaves queued messages intact. Give every arm its own id.
    static UINT_PTR nextTimer = reinterpret_cast<UINT_PTR>(&g_nextGeneration);
    const auto id = ++nextTimer;
    return SetTimer(owner.dispatch, id, interval, nullptr) ? id : 0;
}

void StopUiTimer(UINT_PTR id) {
    if (id) {
        if (!KillTimer(CurrentOwner().dispatch, id)) {
            g_cleanupFailed = true;
        }
    }
}
// Included inside the Explorer implementation namespace. All mutable state
// and callbacks belong to the primary taskbar's XAML dispatcher thread.
using DockPolicy::PanelKind;
constexpr wchar_t kPanelHold[] = L"FloatingDock.PanelHold.v1";
constexpr wchar_t kPanelEpoch[] = L"FloatingDock.PanelEpoch.v1";
constexpr wchar_t kPanelReady[] = L"FloatingDock.PanelBridgeReady.v1";

struct PanelRecord {
    HWND window = nullptr;
    DWORD process = 0;
    DWORD thread = 0;
    PanelKind kind = PanelKind::None;
};

struct PanelSession {
    PanelKind current = PanelKind::None;
    PanelKind requested = PanelKind::None;
    HWND window = nullptr;
    ULONGLONG deadline = 0;
    bool held = false;
};

PanelSession g_panelSession;
UINT_PTR g_panelRequestId = 0;
UINT_PTR g_holdSessionId = 0;
std::vector<PanelRecord> g_panelRegistry;
UINT_PTR g_panelTimer = 0;
UINT g_panelClosedMessage = 0;
winrt::weak_ref<FrameworkElement> g_panelInputRoot;
Input::PointerEventHandler g_panelPointerHandler{nullptr};
winrt::Windows::Foundation::IInspectable g_panelHandlerBox{nullptr};
HHOOK g_panelKeyboardHook = nullptr;
HHOOK g_panelMouseHook = nullptr;
const wchar_t* g_panelCancellation = nullptr;
UINT_PTR g_panelCancelTimer = 0;

struct PanelCounters {
    ULONGLONG searches = 0;
    ULONGLONG validated = 0;
    ULONGLONG timers = 0;
    ULONGLONG events = 0;
    ULONGLONG coalesced = 0;
    ULONGLONG mouse = 0;
    ULONGLONG keyboard = 0;
    ULONGLONG nextSummary = 0;
};

PanelCounters g_panelCounters;
bool g_panelReconciling = false;
ULONGLONG g_lastPanelDiscovery = 0;
// Written by the symbol retry thread as well as the taskbar UI thread.
std::atomic<bool> g_trayClicksHooked{false};
bool g_trayPointRegistered = false;
bool g_trayClickRegistered = false;
std::atomic<bool> g_trayRetryPending{false};

void EnsureSymbolRetry();

struct PendingPanelActivation {
    winrt::weak_ref<FrameworkElement> button;
    HWND oldWindow = nullptr;
    UINT_PTR requestId = 0;
    PanelKind target = PanelKind::None;
    bool released = false;
    HWND foreground = nullptr;
    UINT64 generation = 0;
};

PendingPanelActivation g_pendingPanelActivation;

bool ClosedOrCloaked(HWND window) {
    if (!IsWindow(window) || !IsWindowVisible(window)) {
        return true;
    }
    DWORD cloak = 0;
    return SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloak,
                                           sizeof(cloak))) &&
           cloak;
}

void ClearPendingPanelActivation() {
    g_pendingPanelActivation = {};
    // Windows can remove a timed-out low-level hook before we cancel it.
    for (HHOOK hook : {g_panelKeyboardHook, g_panelMouseHook}) {
        if (hook && !UnhookWindowsHookEx(hook) &&
            GetLastError() != ERROR_INVALID_HOOK_HANDLE) {
            g_detachFailed = true;
        }
    }
    g_panelKeyboardHook = g_panelMouseHook = nullptr;
    if (g_panelCancelTimer) {
        StopUiTimer(g_panelCancelTimer);
    }
    g_panelCancelTimer = 0;
    g_panelCancellation = nullptr;
}

bool PanelVisible(HWND window) {
    if (!IsWindow(window) || !IsWindowVisible(window)) {
        return false;
    }
    DWORD cloak = 0;
    return SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloak,
                                           sizeof(cloak))) &&
           !cloak;
}

struct PanelProcessRecord {
    DWORD pid = 0;
    HANDLE handle = nullptr;
    std::wstring name;
};

std::vector<PanelProcessRecord> g_panelProcesses;

void ClearPanelProcessCache() {
    for (auto const& record : g_panelProcesses) {
        CloseHandle(record.handle);
    }
    g_panelProcesses.clear();
}

std::wstring PanelProcessName(DWORD pid) {
    for (auto it = g_panelProcesses.begin(); it != g_panelProcesses.end();) {
        // A retained process handle identifies this creation, even after PID
        // reuse. Query a new process only once the retained instance exits.
        if (WaitForSingleObject(it->handle, 0) == WAIT_TIMEOUT) {
            if (it->pid == pid) {
                return it->name;
            }
            ++it;
        } else {
            CloseHandle(it->handle);
            it = g_panelProcesses.erase(it);
        }
    }
    HANDLE process = OpenProcess(
        PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
    if (!process) {
        return {};
    }
    wchar_t path[MAX_PATH]{};
    DWORD length = ARRAYSIZE(path);
    if (!QueryFullProcessImageNameW(process, 0, path, &length)) {
        CloseHandle(process);
        return {};
    }
    const wchar_t* filename = wcsrchr(path, L'\\');
    try {
        g_panelProcesses.push_back({pid, process, filename ? filename + 1 : path});
    } catch (...) {
        CloseHandle(process);
        throw;
    }
    return g_panelProcesses.back().name;
}

bool PanelPopupOwnedBy(HWND window, HWND owner) {
    if (!IsWindow(owner)) {
        return false;
    }
    for (HWND current = GetWindow(window, GW_OWNER); current;
         current = GetWindow(current, GW_OWNER)) {
        if (current == owner) {
            return true;
        }
    }
    return false;
}

bool TaskbarHasMenuFlyout() {
    // Tooltips and menus can share the native popup class. Require an open
    // MenuFlyoutPresenter in the taskbar's XAML tree, not just HWND ownership.
    // This also covers keyboard Win+X, which has no Win32 menu-mode flag.
    try {
        auto root = g_parts.root.get();
        if (!root) {
            return false;
        }
        auto xamlRoot = root.XamlRoot();
        if (!xamlRoot) {
            return false;
        }
        for (auto const& popup :
             VisualTreeHelper::GetOpenPopupsForXamlRoot(xamlRoot)) {
            if (!popup.IsOpen()) {
                continue;
            }
            std::vector<DependencyObject> pending;
            if (auto child = popup.Child()) {
                pending.push_back(child);
            }
            // A flyout presenter is near the popup root. Bound the traversal
            // so unrelated popup content cannot turn this into a tree scan.
            for (size_t index = 0;
                 index < pending.size() && index < kMaxPopupNodes; ++index) {
                auto const element = pending[index];
                if (element.try_as<Controls::MenuFlyoutPresenter>()) {
                    return true;
                }
                const int count = VisualTreeHelper::GetChildrenCount(element);
                for (int child = 0;
                     child < count && pending.size() < kMaxPopupNodes;
                     ++child) {
                    pending.push_back(
                        VisualTreeHelper::GetChild(element, child));
                }
            }
        }
    } catch (winrt::hresult_error const&) {
        // Unknown popup kinds retain Windows' native behavior.
    }
    return false;
}

void DiscoverPanelWindows() {
    // Validate HWND, PID and thread every reconciliation. A recycled handle
    // cannot inherit an old record. Unknown CoreWindows are never dismissed.
    if (g_settings.traceToFile) {
        ++g_panelCounters.searches;
    }
    g_panelRegistry.clear();
    std::optional<bool> menuFlyoutOpen;
    for (HWND window = FindWindowExW(nullptr, nullptr, nullptr, nullptr);
         window; window = FindWindowExW(nullptr, window, nullptr, nullptr)) {
        wchar_t cls[96]{};
        GetClassNameW(window, cls, ARRAYSIZE(cls));
        const bool core = !wcscmp(cls, L"Windows.UI.Core.CoreWindow");
        const bool quick = !wcscmp(cls, L"ControlCenterWindow");
        const bool overflow =
            !wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland");
        const bool xamlPopup = !wcscmp(cls, L"Xaml_WindowedPopupClass");
        const bool menu = !wcscmp(cls, L"#32768") || xamlPopup;
        if (!core && !quick && !overflow && !menu) {
            continue;
        }
        if (!PanelVisible(window)) {
            continue;
        }
        DWORD pid = 0;
        DWORD thread = GetWindowThreadProcessId(window, &pid);
        auto process = PanelProcessName(pid);
        PanelKind kind = PanelKind::None;
        if (quick && !_wcsicmp(process.c_str(), L"ShellHost.exe")) {
            kind = PanelKind::Quick;
        } else if (overflow && pid == GetCurrentProcessId()) {
            kind = PanelKind::Overflow;
        } else if (core &&
                   !_wcsicmp(process.c_str(), L"StartMenuExperienceHost.exe")) {
            kind = PanelKind::Start;
        } else if (core && !_wcsicmp(process.c_str(), L"SearchHost.exe")) {
            kind = PanelKind::Search;
        } else if (core &&
                   !_wcsicmp(process.c_str(), L"ShellExperienceHost.exe")) {
            RECT rect{};
            MONITORINFO monitor{};
            monitor.cbSize = sizeof(monitor);
            if (GetWindowRect(window, &rect) &&
                GetMonitorInfoW(
                    MonitorFromWindow(g_taskbar, MONITOR_DEFAULTTONEAREST),
                    &monitor)) {
                // Notification host is a narrow, work-area-height right column.
                // Jump lists share the process/class but have a compact host.
                const int width = monitor.rcWork.right - monitor.rcWork.left;
                RECT taskbarRect{};
                GetWindowRect(g_taskbar, &taskbarRect);
                const int taskbarHeight = taskbarRect.bottom - taskbarRect.top;
                if (rect.top <= monitor.rcWork.top + 2 &&
                    rect.bottom >= monitor.rcWork.bottom - taskbarHeight - 2 &&
                    rect.right >= monitor.rcWork.right - 2 &&
                    rect.right - rect.left < width / 2) {
                    kind = PanelKind::Notifications;
                } else if (rect.bottom > rect.top && rect.right > rect.left &&
                           (g_panelSession.requested == PanelKind::Menu ||
                            g_panelSession.current == PanelKind::Menu)) {
                    kind = PanelKind::Menu;
                }
            }
        } else if (menu && pid == GetCurrentProcessId()) {
            // Explorer owns both classic and XAML menus. Count only popups
            // attached to the active panel or primary taskbar.
            const bool attachedToActiveUi =
                PanelPopupOwnedBy(window, g_panelSession.window) ||
                PanelPopupOwnedBy(window, g_taskbar);
            if (attachedToActiveUi) {
                if (xamlPopup && !menuFlyoutOpen) {
                    menuFlyoutOpen = TaskbarHasMenuFlyout();
                }
                if (!xamlPopup || *menuFlyoutOpen) {
                    kind = PanelKind::Menu;
                }
            }
        }
        if (kind != PanelKind::None) {
            g_panelRegistry.push_back({window, pid, thread, kind});
        }
    }
}

HWND PanelWindow(PanelKind kind) {
    for (auto const& record : g_panelRegistry) {
        if (record.kind == kind) {
            return record.window;
        }
    }
    return nullptr;
}

void SetPanelHold(bool hold) {
    if (!IsWindow(g_taskbar)) {
        return;
    }
    if (!GetPropW(g_taskbar, kPanelReady)) {
        // Mixed versions retain the existing Quick Settings bridge only.
        if (PanelWindow(PanelKind::Quick)) {
            SetPropW(g_taskbar, kQuickSettingsHoldProperty,
                     reinterpret_cast<HANDLE>(1));
        } else {
            RemovePropW(g_taskbar, kQuickSettingsHoldProperty);
        }
        return;
    }
    RemovePropW(g_taskbar, kQuickSettingsHoldProperty);
    if (hold) {
        if (!g_panelSession.held) {
            if (!++g_holdSessionId) {
                ++g_holdSessionId;
            }
            const auto epoch = reinterpret_cast<HANDLE>(g_holdSessionId);
            if (SetPropW(g_taskbar, kPanelEpoch, epoch)) {
                if (SetPropW(g_taskbar, kPanelHold, epoch)) {
                    g_panelSession.held = true;
                } else {
                    RemovePropW(g_taskbar, kPanelEpoch);
                }
            }
            if (!g_panelSession.held) {
                Trace(L"panel hold unavailable, leaving native hide enabled");
            }
        }
    } else if (g_panelSession.held) {
        RemovePropW(g_taskbar, kPanelHold);
        g_panelSession.held = false;
        if (!PostMessageW(g_taskbar, g_panelClosedMessage, g_holdSessionId,
                          0)) {
            Trace(L"panel close could not be posted (%lu)", GetLastError());
        }
    }
}

bool ValidateHeldPanel() {
    const auto& session = g_panelSession;
    const bool transitioning = session.requested != PanelKind::None ||
                               session.deadline || g_pendingPanelActivation.requestId ||
                               g_panelCancelTimer || g_panelCancellation;
    const bool dirty = g_panelEventDirty || g_xamlPopupDirty ||
                       g_quickSettingsDirty || g_panelEventTimer;
    if (!DockPolicy::CanValidatePanel(session.current, session.held,
                                      transitioning, dirty, g_panelRegistry.size(),
                                      GetTickCount64() - g_lastPanelDiscovery)) {
        return false;
    }

    const auto epoch = reinterpret_cast<HANDLE>(g_holdSessionId);
    const auto record = g_panelRegistry.front();
    DWORD pid = 0;
    if (!epoch || !GetPropW(g_taskbar, kPanelReady) ||
        GetPropW(g_taskbar, kPanelEpoch) != epoch ||
        GetPropW(g_taskbar, kPanelHold) != epoch ||
        record.kind != session.current || record.window != session.window ||
        !record.thread || !record.process ||
        GetWindowThreadProcessId(record.window, &pid) != record.thread ||
        pid != record.process || !PanelVisible(record.window)) {
        return false;
    }

    const wchar_t* expected = L"Windows.UI.Core.CoreWindow";
    if (record.kind == PanelKind::Quick) {
        expected = kQuickSettingsClass;
    } else if (record.kind == PanelKind::Overflow) {
        expected = L"TopLevelWindowForOverflowXamlIsland";
    }
    wchar_t cls[96]{};
    return GetClassNameW(record.window, cls, ARRAYSIZE(cls)) &&
           wcscmp(cls, expected) == 0;
}

void ReconcilePanels(bool safetyTick = false) {
    if (!g_panelCoordinatorStarted || g_panelReconciling ||
        g_unloading.load()) {
        return;
    }
    g_panelReconciling = true;

    struct FinishReconciliation {
        ~FinishReconciliation() {
            g_panelReconciling = false;
        }
    } finish;

    if (safetyTick && ValidateHeldPanel()) {
        if (g_settings.traceToFile) {
            ++g_panelCounters.validated;
        }
        return;
    }
    const auto started = GetTickCount64();
    DiscoverPanelWindows();
    if (!g_panelCoordinatorStarted || g_unloading || g_cleaning) {
        return;
    }
    g_lastPanelDiscovery = started;
    PanelKind actual = PanelKind::None;
    // Prefer the requested target, then the current target; Start's SearchHost
    // proxy isn't a second visible panel. We never count it beside Start.
    if (g_panelSession.requested != PanelKind::None &&
        PanelWindow(g_panelSession.requested)) {
        actual = g_panelSession.requested;
    } else if (PanelWindow(PanelKind::Start)) {
        actual = (g_panelSession.current == PanelKind::Search &&
                  PanelWindow(PanelKind::Search))
                     ? PanelKind::Search
                     : PanelKind::Start;
    } else {
        for (PanelKind kind :
             {PanelKind::Search, PanelKind::Quick, PanelKind::Notifications,
              PanelKind::Overflow, PanelKind::Menu}) {
            if (PanelWindow(kind)) {
                actual = kind;
                break;
            }
        }
    }
    const ULONGLONG now = GetTickCount64();
    if (g_panelSession.requested == PanelKind::TaskView &&
        actual == PanelKind::None) {
        g_panelSession.requested = PanelKind::None;
        g_panelSession.deadline = 0;
    }
    if (actual == g_panelSession.requested && actual != PanelKind::None) {
        ClearPendingPanelActivation();
        g_panelSession.requested = PanelKind::None;
        g_panelSession.deadline = 0;
    } else if (g_panelSession.deadline && now >= g_panelSession.deadline) {
        Trace(L"panel transition expired request=%llu requested=%d actual=%d",
              static_cast<unsigned long long>(g_panelRequestId),
              static_cast<int>(g_panelSession.requested),
              static_cast<int>(actual));
        ClearPendingPanelActivation();
        g_panelSession.requested = PanelKind::None;
        g_panelSession.deadline = 0;
    }
    if (actual != g_panelSession.current) {
        Trace(L"panel state request=%llu %d -> %d window=%p transition=%d",
              static_cast<unsigned long long>(g_panelRequestId),
              static_cast<int>(g_panelSession.current),
              static_cast<int>(actual), PanelWindow(actual),
              g_panelSession.deadline != 0);
    }
    g_panelSession.current = actual;
    g_panelSession.window = PanelWindow(actual);
    if (g_panelSession.requested != PanelKind::TaskView) {
        SetPanelHold(actual != PanelKind::None || g_panelSession.deadline != 0);
    }
    SyncPanelTimer();
}

LRESULT CALLBACK PanelKeyboardProc(int, WPARAM, LPARAM);
LRESULT CALLBACK PanelMouseProc(int, WPARAM, LPARAM);

bool InstallPendingPanelHooks() {
    g_panelKeyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, PanelKeyboardProc,
                                            ModuleInstance(), 0);
    g_panelMouseHook =
        SetWindowsHookExW(WH_MOUSE_LL, PanelMouseProc, ModuleInstance(), 0);
    if (g_panelKeyboardHook && g_panelMouseHook) {
        return true;
    }
    ClearPendingPanelActivation();
    return false;
}

void RequestPanel(PanelKind target, FrameworkElement const& button = nullptr) {
    if (g_unloading.load() || !GetPropW(g_taskbar, kPanelReady)) {
        return;
    }
    ReconcilePanels();
    const PanelKind old = g_panelSession.current;
    ClearPendingPanelActivation();
    ++g_panelRequestId;
    if (!g_panelRequestId) {
        ++g_panelRequestId;
    }
    if (target == PanelKind::TaskView) {
        // Full-screen Task View owns the native taskbar policy. This is a
        // release of our override, not a request to force-hide the taskbar.
        g_panelSession.requested = target;
        g_panelSession.deadline = GetTickCount64() + kPanelTransitionTimeoutMs;
        SetPanelHold(false);
        SyncPanelTimer();
        return;
    }
    if (old == target) {
        // Let the native toggle close it; no second toggle and no grace delay.
        g_panelSession.requested = PanelKind::None;
        g_panelSession.deadline = 0;
        return;
    }
    g_panelSession.requested = target;
    g_panelSession.deadline = GetTickCount64() + kPanelTransitionTimeoutMs;
    SetPanelHold(true);
    Trace(L"panel input request=%llu old=%d target=%d",
          static_cast<unsigned long long>(g_panelRequestId),
          static_cast<int>(old), static_cast<int>(target));
    if (button && g_trayClicksHooked &&
        (old == PanelKind::Start || old == PanelKind::Search) &&
        (target == PanelKind::Quick || target == PanelKind::Notifications) &&
        InstallPendingPanelHooks()) {
        g_pendingPanelActivation = {winrt::make_weak(button),
                                    g_panelSession.window,
                                    g_panelRequestId,
                                    target,
                                    false,
                                    GetForegroundWindow(),
                                    g_partsGeneration};
    }
    // Only pre-close when the target's native IconView activation is safely
    // deferred. Keyboard shortcuts and unrecognized/unhooked tray buttons
    // keep their native shell behavior.
    const bool canDeferNativeActivation =
        g_trayClicksHooked && g_panelKeyboardHook && g_panelMouseHook &&
        g_pendingPanelActivation.requestId == g_panelRequestId;
    if (canDeferNativeActivation &&
        (target == PanelKind::Quick || target == PanelKind::Notifications) &&
        (old == PanelKind::Start || old == PanelKind::Search)) {
        if (old == PanelKind::Start && PanelVisible(g_panelSession.window)) {
            // Same Explorer UI thread, before PointerReleased activates B.
            SendMessageW(g_taskbar, WM_SYSCOMMAND, SC_TASKLIST, 0);
        } else if (old == PanelKind::Search &&
                   PanelVisible(g_panelSession.window)) {
            // Exact Search root only; proven not to dismiss the new QS root.
            if (!PostMessageW(g_panelSession.window, WM_SYSCOMMAND, SC_CLOSE,
                              0)) {
                ClearPendingPanelActivation();
            }
        }
    } else if ((target == PanelKind::Quick ||
                target == PanelKind::Notifications) &&
               (old == PanelKind::Start || old == PanelKind::Search)) {
        Trace(L"panel native fallback old=%d target=%d: no deferred tray entry",
              static_cast<int>(old), static_cast<int>(target));
    }
    SyncPanelTimer();
}

void CancelPendingPanelActivation(const wchar_t* reason) {
    const UINT_PTR requestId = g_pendingPanelActivation.requestId;
    if (!requestId) {
        return;
    }
    Trace(L"panel deferred activation canceled request=%llu reason=%s",
          static_cast<unsigned long long>(requestId), reason);
    ClearPendingPanelActivation();
    if (requestId == g_panelRequestId && g_panelSession.deadline) {
        g_panelSession.requested = PanelKind::None;
        g_panelSession.deadline = 0;
        SetPanelHold(g_panelSession.current != PanelKind::None);
    }
    SyncPanelTimer();
}

PanelKind PanelButton(DependencyObject source) {
    for (int depth = 0; source && depth < kMaxPanelButtonAncestorDepth;
         ++depth) {
        if (auto element = source.try_as<FrameworkElement>()) {
            auto id =
                Automation::AutomationProperties::GetAutomationId(element);
            auto name = element.Name();
            auto cls = winrt::get_class_name(element);
            if (id == L"StartButton") {
                return PanelKind::Start;
            }
            if (id == L"SearchButton") {
                return PanelKind::Search;
            }
            if (id == L"TaskViewButton") {
                return PanelKind::TaskView;
            }
            if (name == L"ControlCenterButton") {
                return PanelKind::Quick;
            }
            if (name == L"NotificationCenterButton") {
                return PanelKind::Notifications;
            }
            if (cls == L"SystemTray.ChevronIconView") {
                return PanelKind::Overflow;
            }
        }
        source = VisualTreeHelper::GetParent(source);
    }
    return PanelKind::None;
}

bool PanelContextButton(DependencyObject source) {
    for (int depth = 0; source && depth < kMaxPanelButtonAncestorDepth;
         ++depth) {
        if (auto element = source.try_as<FrameworkElement>()) {
            auto id =
                Automation::AutomationProperties::GetAutomationId(element);
            if (id == L"StartButton" ||
                std::wstring_view(id).starts_with(L"Appid:")) {
                return true;
            }
        }
        source = VisualTreeHelper::GetParent(source);
    }
    return false;
}

Automation::Provider::IInvokeProvider
PanelInvokeProvider(FrameworkElement const& element) {
    auto peer =
        Automation::Peers::FrameworkElementAutomationPeer::CreatePeerForElement(
            element);
    if (!peer) {
        return nullptr;
    }
    if (auto outer = peer.try_as<Automation::Provider::IInvokeProvider>()) {
        return outer;
    }
    auto pattern = peer.GetPattern(Automation::Peers::PatternInterface::Invoke);
    if (!pattern) {
        return nullptr;
    }
    if (auto direct = pattern.try_as<Automation::Provider::IInvokeProvider>()) {
        return direct;
    }
    if (auto boxed = pattern.try_as<winrt::Windows::Foundation::IReference<
                         Automation::Provider::IInvokeProvider>>()) {
        return boxed.Value();
    }
    return nullptr;
}

FrameworkElement PanelInvokableButton(DependencyObject source) {
    for (int depth = 0; source && depth < kMaxPanelButtonAncestorDepth;
         ++depth) {
        if (auto element = source.try_as<FrameworkElement>()) {
            if (PanelInvokeProvider(element)) {
                return element;
            }
        }
        source = VisualTreeHelper::GetParent(source);
    }
    return nullptr;
}

void CompletePanelActivation() {
    auto pending = g_pendingPanelActivation;
    if (!pending.requestId) {
        return;
    }
    if (g_panelCancellation) {
        CancelPendingPanelActivation(g_panelCancellation);
        return;
    }
    if (pending.requestId != g_panelRequestId) {
        ClearPendingPanelActivation();
        return;
    }
    // Another native path may already have opened the requested target.
    // Never toggle that panel closed during timeout recovery.
    if (g_panelSession.current == pending.target) {
        ClearPendingPanelActivation();
        return;
    }
    const HWND foreground = GetForegroundWindow();
    const bool switched =
        foreground && foreground != pending.foreground &&
        foreground != pending.oldWindow && foreground != g_taskbar &&
        foreground != GetShellWindow() && foreground != GetDesktopWindow();
    if (g_unloading.load() || switched ||
        pending.generation != g_partsGeneration ||
        pending.target != g_panelSession.requested ||
        !g_panelSession.deadline ||
        GetTickCount64() >= g_panelSession.deadline ||
        (g_panelSession.window && g_panelSession.window != pending.oldWindow)) {
        CancelPendingPanelActivation(L"expired or superseded");
        return;
    }
    if (!pending.released || !ClosedOrCloaked(pending.oldWindow)) {
        return;
    }
    ClearPendingPanelActivation();
    try {
        auto button = pending.button.get();
        if (button && InRoot(button, GetTaskbarRoot(g_taskbar))) {
            auto invoke = PanelInvokeProvider(button);
            if (invoke && !g_unloading.load() &&
                pending.requestId == g_panelRequestId &&
                pending.generation == g_partsGeneration &&
                g_panelSession.requested == pending.target &&
                GetTickCount64() < g_panelSession.deadline) {
                Trace(L"panel deferred activation completed request=%llu",
                      static_cast<unsigned long long>(pending.requestId));
                invoke.Invoke();
            }
        }
    } catch (...) {
        Trace(L"panel invoke failed");
    }
}

using TrayClickPoint_t =
    bool (*)(void*, winrt::Windows::Foundation::Point const&, bool, bool, int);
using TrayClick_t = bool (*)(void*, bool, bool);
TrayClickPoint_t g_trayClickPointOriginal = nullptr;
TrayClick_t g_trayClickOriginal = nullptr;

bool DeferNativeTrayClick(bool right) {
    if (right || g_unloading.load() ||
        CurrentOwner().thread != GetCurrentThreadId() ||
        !g_pendingPanelActivation.requestId ||
        g_pendingPanelActivation.requestId != g_panelRequestId ||
        !g_panelKeyboardHook || !g_panelMouseHook) {
        return false;
    }
    if (!g_panelSession.deadline ||
        GetTickCount64() >= g_panelSession.deadline || g_panelCancellation ||
        g_pendingPanelActivation.generation != g_partsGeneration) {
        CancelPendingPanelActivation(L"invalid at release");
        return false;
    }
    g_pendingPanelActivation.released = true;
    Trace(L"panel native activation intercepted request=%llu",
          static_cast<unsigned long long>(g_panelRequestId));
    CompletePanelActivation();
    return true;
}

bool TrayClickPointHook(void* object,
                        winrt::Windows::Foundation::Point const& point,
                        bool right,
                        bool doubleClick,
                        int device) {
    if (DeferNativeTrayClick(right)) {
        return true;
    }
    return g_trayClickPointOriginal(object, point, right, doubleClick, device);
}

bool TrayClickHook(void* object, bool right, bool doubleClick) {
    if (DeferNativeTrayClick(right)) {
        return true;
    }
    return g_trayClickOriginal(object, right, doubleClick);
}

bool HookTrayClicks() {
    if (g_trayClicksHooked) {
        return true;
    }
    HMODULE module = GetModuleHandleW(L"SystemTray.dll");
    if (!module) {
        return false;
    }
    void* point = QsPanelEscape::detail::FindExactDecoratedSymbol(
        module,
        L"?OnClicked@IconView@implementation@SystemTray@winrt@@IEAA_NAEBUPoint@Foundation@Windows@4@_N1W4PointerDeviceType@Input@Devices@74@@Z");
    void* click = QsPanelEscape::detail::FindExactDecoratedSymbol(
        module,
        L"?OnClicked@IconView@implementation@SystemTray@winrt@@QEAA_N_N0@Z");
    if (!point || !click) {
        Trace(L"tray click symbols unavailable");
        return false;
    }
    if (!g_trayPointRegistered) {
        g_trayPointRegistered = Wh_SetFunctionHook(
            point, reinterpret_cast<void*>(TrayClickPointHook),
            reinterpret_cast<void**>(&g_trayClickPointOriginal));
    }
    if (!g_trayClickRegistered) {
        g_trayClickRegistered =
            Wh_SetFunctionHook(click, reinterpret_cast<void*>(TrayClickHook),
                               reinterpret_cast<void**>(&g_trayClickOriginal));
    }
    if (!g_trayPointRegistered || !g_trayClickRegistered) {
        Trace(L"tray hook registration incomplete: point=%d click=%d",
              g_trayPointRegistered, g_trayClickRegistered);
        return false;
    }
    return true;
}

void RequestTrayHooks() {
    if (!g_trayClicksHooked && GetModuleHandleW(L"SystemTray.dll") &&
        !g_trayRetryPending.exchange(true)) {
        EnsureSymbolRetry();
    }
}

winrt::Windows::Foundation::IInspectable PanelHandlerInspectable() {
    return g_panelHandlerBox;
}

void DetachPanelInput() {
    try {
        if (auto root = g_panelInputRoot.get(); root && g_panelPointerHandler) {
            root.RemoveHandler(UIElement::PointerPressedEvent(),
                               PanelHandlerInspectable());
        }
    } catch (...) {
        g_detachFailed = true;
        Trace(L"panel input removal failed");
    }
    g_panelInputRoot = {};
    g_panelPointerHandler = nullptr;
    g_panelHandlerBox = nullptr;
}

void AttachPanelInput() {
    auto root = g_parts.root.get();
    if (!root || root == g_panelInputRoot.get()) {
        return;
    }
    DetachPanelInput();
    g_panelPointerHandler = Input::PointerEventHandler(
        [](auto const&, Input::PointerRoutedEventArgs const& args) {
            UiCallback active;
            try {
                if (g_unloading.load()) {
                    return;
                }
                if (g_pendingPanelActivation.requestId) {
                    CancelPendingPanelActivation(L"taskbar pointer button");
                }
                auto root = g_panelInputRoot.get();
                if (!root || root != GetTaskbarRoot(g_taskbar)) {
                    return;
                }
                auto point = args.GetCurrentPoint(root);
                PanelKind target = PanelButton(
                    args.OriginalSource().try_as<DependencyObject>());
                if (point.Properties().IsRightButtonPressed()) {
                    target =
                        PanelContextButton(
                            args.OriginalSource().try_as<DependencyObject>())
                            ? PanelKind::Menu
                            : PanelKind::None;
                }
                if (target != PanelKind::None) {
                    if (target == PanelKind::Quick) {
                        PublishFlyoutAnchors();
                    }
                    FrameworkElement button{nullptr};
                    if (!point.Properties().IsRightButtonPressed() &&
                        (target == PanelKind::Quick ||
                         target == PanelKind::Notifications)) {
                        button = PanelInvokableButton(
                            args.OriginalSource().try_as<DependencyObject>());
                    }
                    RequestPanel(target, button);
                }
            } catch (winrt::hresult_error const& error) {
                Trace(L"panel input failed 0x%08X",
                      static_cast<unsigned>(error.code()));
            }
        });
    g_panelHandlerBox = winrt::box_value(g_panelPointerHandler);
    g_panelInputRoot = winrt::make_weak(root);
    // Keep the handler alive even if a nested cleanup clears the globals.
    auto handler = PanelHandlerInspectable();
    root.AddHandler(UIElement::PointerPressedEvent(), handler, true);
    if (handler != g_panelHandlerBox) {
        try {
            root.RemoveHandler(UIElement::PointerPressedEvent(), handler);
        } catch (...) {
            g_detachFailed = true;
        }
        return;
    }
    Trace(L"panel input attached root=%p", winrt::get_abi(root));
}

void CALLBACK PanelTimerProc(HWND, UINT, UINT_PTR, DWORD) {
    if (g_unloading.load() || !g_panelCoordinatorStarted) {
        return;
    }
    if (g_settings.traceToFile) {
        ++g_panelCounters.timers;
    }
    ReconcilePanels(true);
    CompletePanelActivation();
    SyncPanelTimer();
}

void SyncPanelTimer() {
    const bool active = g_panelCoordinatorStarted &&
                        (g_panelSession.held || g_panelSession.deadline ||
                         g_pendingPanelActivation.requestId);
    if (active && !g_panelTimer) {
        g_panelTimer = StartUiTimer(kPanelSafetyCheckMs);
    } else if (!active && g_panelTimer) {
        StopUiTimer(g_panelTimer);
        g_panelTimer = 0;
    }
}

void RequestCornerStart() {
    RequestPanel(PanelKind::Start);
}

void CALLBACK PanelCancelTimerProc(HWND, UINT, UINT_PTR timer, DWORD) {
    StopUiTimer(timer);
    g_panelCancelTimer = 0;
    const auto reason = g_panelCancellation;
    g_panelCancellation = nullptr;
    if (reason && !g_unloading.load()) {
        CancelPendingPanelActivation(reason);
    }
}

void MarkPanelCancellation(const wchar_t* reason) {
    if (!g_pendingPanelActivation.requestId) {
        return;
    }
    g_panelCancellation = reason;
    if (!g_panelCancelTimer) {
        g_panelCancelTimer = StartUiTimer(kPanelCancellationDeferMs);
    }
}

LRESULT CALLBACK PanelKeyboardProc(int code, WPARAM message, LPARAM data) {
    UiCallback active;
    if (g_settings.traceToFile) {
        ++g_panelCounters.keyboard;
    }
    if (code == HC_ACTION && !g_unloading.load() &&
        (message == WM_KEYDOWN || message == WM_SYSKEYDOWN)) {
        const DWORD key =
            reinterpret_cast<const KBDLLHOOKSTRUCT*>(data)->vkCode;
        if (key == VK_ESCAPE) {
            MarkPanelCancellation(L"Escape");
        } else if (key == VK_LWIN || key == VK_RWIN) {
            MarkPanelCancellation(L"new shortcut");
        }
    }
    return CallNextHookEx(nullptr, code, message, data);
}

LRESULT CALLBACK PanelMouseProc(int code, WPARAM message, LPARAM data) {
    UiCallback active;
    if (g_settings.traceToFile) {
        ++g_panelCounters.mouse;
    }
    if (code == HC_ACTION && !g_unloading.load() &&
        (message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN ||
         message == WM_MBUTTONDOWN || message == WM_XBUTTONDOWN)) {
        MarkPanelCancellation(L"mouse button");
    }
    return CallNextHookEx(nullptr, code, message, data);
}

void StartPanelCoordinator() {
    if (g_panelCoordinatorStarted || !GetPropW(g_taskbar, kPanelReady)) {
        return;
    }
    if (!g_panelClosedMessage) {
        g_panelClosedMessage =
            RegisterWindowMessageW(L"FloatingDock.PanelSessionClosed.v1");
    }
    if (!g_panelClosedMessage) {
        return;
    }
    g_panelCoordinatorStarted = true;
    g_holdSessionId =
        reinterpret_cast<UINT_PTR>(GetPropW(g_taskbar, kPanelEpoch));
    RequestTrayHooks();
    StopFlyoutPlacement();
    StartFlyoutPlacement();
    ReconcilePanels();
    try {
        AttachPanelInput();
    } catch (winrt::hresult_error const& error) {
        Trace(L"panel attach failed 0x%08X",
              static_cast<unsigned>(error.code()));
    }
}

void StopPanelCoordinator() {
    g_panelCoordinatorStarted = false;
    g_lastPanelDiscovery = 0;
    ClearPendingPanelActivation();
    if (g_panelTimer) {
        StopUiTimer(g_panelTimer);
    }
    g_panelTimer = 0;
    DetachPanelInput();
    // Unload is not proof that a panel closed; no forced-hide notification.
    RemovePropW(g_taskbar, kPanelHold);
    RemovePropW(g_taskbar, kQuickSettingsHoldProperty);
    g_panelRegistry.clear();
    ClearPanelProcessCache();
    g_panelSession = {};
    StopFlyoutPlacement();
    if (!g_unloading.load() && !g_cleaning) {
        StartFlyoutPlacement();
    }
}

// Convert XAML bounds to physical screen pixels using the same bridge and
// alignment as the integrated taskbar. Separate tray roots already use the
// bridge's client coordinates.
std::optional<RECT> TrayScreenRect(FrameworkElement const& element,
                                   FrameworkElement const& root,
                                   IntegratedRootGeometry const& geo) {
    if (!InRoot(element, root) || element.Visibility() != Visibility::Visible ||
        element.ActualWidth() <= 0 || element.ActualHeight() <= 0) {
        return std::nullopt;
    }
    const auto bounds = (g_parts.nestedTray || root != g_parts.root.get())
                            ? BoundsOnIntegratedScreen(element, root, geo)
                            : BoundsIn(element, root);
    const auto edges = Edges(bounds);
    if (!DockPolicy::ValidRect(edges)) {
        return std::nullopt;
    }

    const auto origin = geo.bridgeOrigin;
    const DockPolicy::Rect pixels{origin.x + edges.left * geo.scale,
                                  origin.y + edges.top * geo.scale,
                                  origin.x + edges.right * geo.scale,
                                  origin.y + edges.bottom * geo.scale};
    if (pixels.left < LONG_MIN || pixels.top < LONG_MIN ||
        pixels.right > LONG_MAX || pixels.bottom > LONG_MAX) {
        return std::nullopt;
    }
    RECT rect{std::lround(pixels.left), std::lround(pixels.top),
              std::lround(pixels.right), std::lround(pixels.bottom)};
    // A click during the rise may sample the off-screen translation.
    // Keep valid clicks, but never anchor a panel outside the taskbar.
    RECT overlap{};
    if (IsRectEmpty(&rect) ||
        !IntersectRect(&overlap, &rect, &geo.windowRect)) {
        return std::nullopt;
    }
    return rect;
}

void PublishFlyoutAnchors() try {
    if (!g_settings.groupedDock || g_unloading.load() || g_cleaning) {
        DockFlyout::Clear();
        return;
    }
    const auto generation = g_partsGeneration;
    auto root = g_parts.root.get();
    auto tray = g_parts.tray.get();
    const auto geo = MeasureIntegratedRootGeometry(root);
    if (!geo || !InRoot(tray, root) || root != GetTaskbarRoot(g_taskbar)) {
        DockFlyout::Clear();
        return;
    }

    auto button = g_parts.controlCenterButton.get();
    if (!InRoot(button, root) || button.Visibility() != Visibility::Visible) {
        button = FindDescendant(
            tray,
            [](FrameworkElement const& element) {
                return element.Name() == L"ControlCenterButton" &&
                       element.Visibility() == Visibility::Visible;
            },
            kTaskbarPartSearchDepth);
        if (button && generation == g_partsGeneration) {
            g_parts.controlCenterButton = winrt::make_weak(button);
        }
    }
    auto anchor = TrayScreenRect(button, root, *geo);
    if (!anchor) {
        anchor = TrayScreenRect(g_parts.trayVisual.get(), root, *geo);
    }
    if (!anchor && GetPropW(g_taskbar, kRevealAnimating)) {
        // A temporary off-screen sample must not replace the resting anchor.
        return;
    }
    if (!anchor || generation != g_partsGeneration || g_unloading.load() ||
        g_cleaning || geo->window != g_taskbar) {
        DockFlyout::Clear();
        return;
    }
    DockFlyout::Publish(g_taskbar, *anchor);
} catch (...) {

    DockFlyout::Clear();
}

// A language model match disambiguates a pointer resting on a different
// icon. Some builds expose no model on the IconView, so keep the hit too.
bool CaptureLanguageAnchor(RECT* result) {
    const auto owner = CurrentOwner();
    if (!result || owner.thread != GetCurrentThreadId() || g_unloading.load() ||
        g_cleaning || !owner.taskbar || owner.taskbar != g_taskbar ||
        !OnTaskbarUiThread(owner.taskbar)) {
        return false;
    }
    UiCallback active;
    const auto generation = g_partsGeneration;
    auto root = GetTaskbarRoot(owner.taskbar);
    const auto geo = MeasureIntegratedRootGeometry(root);
    if (!geo || geo->bridge != owner.dispatch) {
        return false;
    }
    auto tray = g_parts.tray.get();
    POINT cursor{};
    const bool haveCursor = GetCursorPos(&cursor);
    std::optional<RECT> anchor;
    std::optional<RECT> hit;
    FindDescendant(
        InRoot(tray, root) ? tray : root,
        [&](FrameworkElement const& element) {
            if (winrt::get_class_name(element) != L"SystemTray.IconView") {
                return false;
            }
            auto rect = TrayScreenRect(element, root, *geo);
            if (!rect) {
                return false;
            }
            const bool underCursor = haveCursor && PtInRect(&*rect, cursor);
            if (underCursor) {
                hit = rect;
            }
            auto model = element.DataContext();
            if (model && winrt::get_class_name(model) ==
                             L"SystemTray.LanguageSystemTrayIconDataModel") {
                anchor = rect;
                return underCursor;
            }
            return false;
        },
        kTaskbarPartSearchDepth);
    if (!anchor) {
        anchor = hit;
    }
    if (!anchor || root != GetTaskbarRoot(owner.taskbar) ||
        generation != g_partsGeneration || g_unloading.load() ||
        CurrentOwner().generation != owner.generation) {
        return false;
    }
    *result = *anchor;
    return true;
}

void UpdateLegacyQuickSettingsHold(HWND window) {
    if (g_panelCoordinatorStarted) {
        return;
    }
    if (PanelVisible(window)) {
        SetPropW(g_taskbar, kQuickSettingsHoldProperty,
                 reinterpret_cast<HANDLE>(1));
    } else {
        RemovePropW(g_taskbar, kQuickSettingsHoldProperty);
    }
}

void CALLBACK PanelEventTimerProc(HWND, UINT, UINT_PTR timer, DWORD) {
    StopUiTimer(timer);
    g_panelEventTimer = 0;
    if (g_unloading.load()) {
        return;
    }
    if (g_xamlPopupDirty) {
        g_xamlPopupDirty = false;
        // Hover-only popups must not start a full window discovery or hold.
        // An existing session still needs reconciliation when its menu closes.
        if (g_panelCoordinatorStarted &&
            (g_panelSession.held || TaskbarHasMenuFlyout())) {
            g_panelEventDirty = true;
        }
    }
    const HWND quick = g_quickSettingsDirty;
    g_quickSettingsDirty = nullptr;
    if (quick) {
        UpdateLegacyQuickSettingsHold(quick);
    }
    if (g_panelEventDirty) {
        g_panelEventDirty = false;
        if (g_panelCoordinatorStarted) {
            if (g_settings.traceToFile) {
                ++g_panelCounters.coalesced;
            }
            ReconcilePanels();
            CompletePanelActivation();
            SyncPanelTimer();
        }
    }
}

void CALLBACK FlyoutEventProc(HWINEVENTHOOK,
                              DWORD event,
                              HWND window,
                              LONG object,
                              LONG child,
                              DWORD,
                              DWORD) {
    UiCallback active;
    if (g_settings.traceToFile) {
        ++g_panelCounters.events;
    }
    if (g_unloading.load() || g_cleaning || !window) {
        return;
    }
    const bool menuEvent = event == EVENT_SYSTEM_MENUPOPUPSTART ||
                           event == EVENT_SYSTEM_MENUPOPUPEND;
    if (!menuEvent && (object != OBJID_WINDOW || child != CHILDID_SELF)) {
        return;
    }
    if (GetAncestor(window, GA_ROOT) != window) {
        return;
    }
    wchar_t cls[96]{};
    if (!GetClassNameW(window, cls, ARRAYSIZE(cls))) {
        return;
    }
    const bool quick = !wcscmp(cls, kQuickSettingsClass);
    const bool xamlPopup = !wcscmp(cls, L"Xaml_WindowedPopupClass");
    const bool relevant =
        quick || !wcscmp(cls, L"Windows.UI.Core.CoreWindow") ||
        !wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") ||
        !wcscmp(cls, L"#32768") || xamlPopup || window == g_panelSession.window;
    if (!relevant || (!g_panelCoordinatorStarted && !quick)) {
        return;
    }
    if (xamlPopup) {
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        if (pid != GetCurrentProcessId() ||
            (!PanelPopupOwnedBy(window, g_taskbar) &&
             !PanelPopupOwnedBy(window, g_panelSession.window))) {
            return;
        }
        g_xamlPopupDirty = true;
    }
    if (quick) {
        g_quickSettingsDirty = window;
    }
    if (g_panelCoordinatorStarted && !xamlPopup) {
        g_panelEventDirty = true;
    }
    if (!g_panelEventTimer) {
        g_panelEventTimer = StartUiTimer(kPanelEventCoalesceMs);
    }
}

// Must run on the taskbar UI thread; the events are delivered there.
void StartFlyoutPlacement() {
    if (g_flyoutShowHook) {
        return;
    }
    const DWORD flags = WINEVENT_OUTOFCONTEXT;
    g_flyoutShowHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE,
                                       nullptr, FlyoutEventProc, 0, 0, flags);
    // Legacy Quick Settings can close by cloaking without a HIDE event.
    g_flyoutUncloakHook =
        SetWinEventHook(EVENT_OBJECT_CLOAKED, EVENT_OBJECT_UNCLOAKED, nullptr,
                        FlyoutEventProc, 0, 0, flags);
    if (g_panelCoordinatorStarted) {
        g_flyoutMenuHook = SetWinEventHook(
            EVENT_SYSTEM_MENUPOPUPSTART, EVENT_SYSTEM_MENUPOPUPEND, nullptr,
            FlyoutEventProc, GetCurrentProcessId(), 0, flags);
    }
    UpdateGroupedLayout(true);
    if (HWND flyout = FindWindowW(kQuickSettingsClass, nullptr);
        PanelVisible(flyout)) {
        FlyoutEventProc(nullptr, EVENT_OBJECT_SHOW, flyout, OBJID_WINDOW,
                        CHILDID_SELF, 0, GetCurrentThreadId());
    }
}

void StopFlyoutPlacement() {
    for (HWINEVENTHOOK* hook :
         {&g_flyoutShowHook, &g_flyoutUncloakHook, &g_flyoutMenuHook}) {
        if (*hook) {
            if (!UnhookWinEvent(*hook)) {
                g_detachFailed = true;
            }
            *hook = nullptr;
        }
    }
    if (g_panelEventTimer) {
        StopUiTimer(g_panelEventTimer);
    }
    g_panelEventTimer = 0;
    g_panelEventDirty = false;
    g_xamlPopupDirty = false;
    g_quickSettingsDirty = nullptr;
}

// -----------------------------------------------------------------------------
// Taskbar state.
// Placement is driven by size changes and by the taskbar being shown
// (TrayUI::SlideWindow, when auto-hide is on). A slow poll covers the rest:
// finding the parts after the taskbar is rebuilt, and the hot corners when
// the taskbar moves without sliding. While hidden it does nothing.
// -----------------------------------------------------------------------------

using DockPolicy::WatchMode;

struct TaskbarWatch {
    WatchMode mode = WatchMode::Recovery;
    UINT_PTR timer = 0;
    UINT_PTR dragProbe = 0;
    UINT timerMs = 0;
    ULONGLONG nextCheck = 0;
    ULONGLONG nextOffer = 0;
    ULONGLONG checks = 0;
    ULONGLONG probes = 0;
    ULONGLONG events = 0;
    ULONGLONG offers = 0;
    bool queued = false;
    bool running = false;
};

TaskbarWatch g_watch;

void QueueWatch() {
    const auto owner = CurrentOwner();
    if (!owner.dispatch || owner.thread != GetCurrentThreadId() || g_cleaning ||
        g_unloading || g_watch.queued) {
        return;
    }
    const UINT message = WatchChangedMessage();
    g_watch.queued = message &&
        PostMessageW(owner.dispatch, message, owner.generation, 0);
    if (!g_watch.queued) {
        g_watch.nextCheck = 0;
    }
}

const wchar_t* WatchModeName(WatchMode mode) {
    switch (mode) {
        case WatchMode::Transition: return L"transition";
        case WatchMode::Recovery: return L"recovery";
        case WatchMode::Shown: return L"shown";
        case WatchMode::Hidden: return L"hidden";
    }
    return L"unknown";
}

bool ScheduleWatch(WatchMode mode) {
    // Piggyback slow reconciliation on the button probe when it is enabled.
    // The separate 100 ms dwell timer never runs layout or discovery.
    const UINT interval = DockPolicy::WatchInterval(mode);
    const UINT timerMs = DockPolicy::WatchTimer(interval, !!g_watch.dragProbe);
    if (timerMs != g_watch.timerMs) {
        const auto timer = timerMs ? StartUiTimer(timerMs) : 0;
        if (timerMs && !timer) {
            return false;  // Retain the last working recovery path.
        }
        StopUiTimer(g_watch.timer);
        g_watch.timer = timer;
        g_watch.timerMs = timerMs;
    }
    if (g_settings.traceToFile && (mode != g_watch.mode || !g_watch.nextCheck)) {
        Trace(L"watch mode=%s recovery_ms=%u timer_ms=%u button_probe_ms=%u",
              WatchModeName(mode), interval, timerMs,
              g_watch.dragProbe ? DockPolicy::kButtonProbeMs : 0);
    }
    g_watch.mode = mode;
    g_watch.nextCheck = GetTickCount64() + interval;
    return g_watch.timer || g_watch.dragProbe;
}

bool TaskbarAnimating(HWND taskbar) {
    return g_hiding || GetPropW(taskbar, kHideAnimating) ||
           GetPropW(taskbar, kRevealAnimating);
}

bool NativeEdgeEligible(HWND taskbar) {
    if (!g_settings.groupedDock || !g_parts.nestedTray ||
        !IsWindowVisible(taskbar) || !IsWindowEnabled(taskbar) ||
        TaskbarAnimating(taskbar)) {
        return false;
    }
    auto frame = g_parts.dock.get();
    auto background = g_parts.dockBackground.get();
    if (!frame || !background) {
        return false;
    }
    const bool left = frame.HorizontalAlignment() ==
                      winrt::Windows::UI::Xaml::HorizontalAlignment::Left;
    const bool marked = HasIntegratedPresetMarker(background);
    const auto& state = g_taskbarWindowRegion;
    const bool clean = !g_regionBusy && !state.restorePending && !state.external &&
                       !state.applied && !state.hadOriginal &&
                       (!state.window || state.window == taskbar);
    const auto current = ReadWindowRegion(taskbar);
    if (current && *current) {
        DeleteObject(*current);
    }
    // Motion additionally verifies full width, Z order and native hit tests.
    return DockPolicy::CanOfferNativeEdge(
        g_settings.groupedDock, g_parts.nestedTray, marked, left,
        IsTaskbarHiddenOnScreen(taskbar), TaskbarAnimating(taskbar), clean,
        current && !*current);
}

void RefreshNativeEdge(const UiOwner& owner) {
    HWND taskbar = owner.taskbar;
    const auto request = GetPropW(taskbar, kEdgeRequest);
    const auto parts = g_partsGeneration;
    if (!request || !NativeEdgeEligible(taskbar)) {
        RevokeNativeEdge(taskbar);
        return;
    }
    // XAML properties can pump cleanup or a replacement layout.
    if (g_unloading || g_cleaning || CurrentOwner().generation != owner.generation ||
        parts != g_partsGeneration || request != GetPropW(taskbar, kEdgeRequest) ||
        owner.dispatch != GetTaskbarDispatchWindow(taskbar)) {
        if (CurrentOwner().generation == owner.generation) {
            RevokeNativeEdge(taskbar);
        }
        return;
    }
    const auto now = GetTickCount64();
    if (GetPropW(taskbar, kNativeFullEdge) == request && now < g_watch.nextOffer) {
        return;
    }
    const auto message = EdgeChangedMessage();
    if (!message || !SetPropW(taskbar, kNativeFullEdge, request) ||
        !PostMessageW(taskbar, message, 0, 0)) {
        RevokeNativeEdge(taskbar);
        return;
    }
    g_watch.nextOffer = now + 1000;
    ++g_watch.offers;
}

UINT_PTR g_dragHoverTimer = 0;

struct DragHoverDesktopState {
    bool pressedOutside = false;
    bool triggered = false;
    ULONGLONG enterTick = 0;
};

DragHoverDesktopState g_dragHover;

void ResetDragHoverDesktop() {
    if (g_dragHoverTimer) {
        StopUiTimer(g_dragHoverTimer);
        g_dragHoverTimer = 0;
    }
    g_dragHover = {};
}

// Restores Windows' drag-file-to-Show-Desktop behavior while the floating dock
// clips the taskbar or moves ShowDesktop inward: holding a mouse button
// (started outside the target) over either the bottom-right monitor corner or
// the ShowDesktop button for dragHoverShowDesktopMs toggles Show Desktop once
// without stealing capture or interrupting OLE drag-and-drop.
void PollDragHoverDesktop(HWND taskbar) {
    if (g_settings.dragHoverShowDesktopMs <= 0 || g_unloading.load() ||
        g_cleaning || !IsWindow(taskbar)) {
        ResetDragHoverDesktop();
        return;
    }

    const bool buttonDown = ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) ||
                            ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0);
    if (!buttonDown) {
        ResetDragHoverDesktop();
        return;
    }

    POINT cursor{};
    if (!GetCursorPos(&cursor)) {
        return;
    }

    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromWindow(taskbar, MONITOR_DEFAULTTONEAREST),
                         &monitor)) {
        return;
    }

    const double scale =
        std::max(GetDpiForWindow(taskbar) / Platform::kDipPerInch, 1.0);
    const int minCornerPx = static_cast<int>(
        std::lround(DockDefaults::kDragHoverMinCornerDip * scale));
    int cornerW = minCornerPx;
    int cornerH = minCornerPx;
    if (g_cornerPlacement) {
        cornerW = std::max(cornerW, g_cornerPlacement->band[1]);
        cornerH = std::max(cornerH,
                           static_cast<int>(g_cornerPlacement->taskbar.bottom -
                                            g_cornerPlacement->taskbar.top));
    }

    const RECT cornerRect{monitor.rcMonitor.right - cornerW,
                          monitor.rcMonitor.bottom - cornerH,
                          monitor.rcMonitor.right, monitor.rcMonitor.bottom};
    const bool inCorner = PtInRect(&cornerRect, cursor) != FALSE;

    bool inDesktopButton = false;
    const bool hidden = !inCorner && IsTaskbarHiddenOnScreen(taskbar);
    if (!inCorner && !hidden && g_snapshot &&
        g_snapshot->generation == g_partsGeneration && g_snapshot->desktop) {
        const auto& geo = g_snapshot->geometry;
        const auto& desk = *g_snapshot->desktop;
        const int pad = static_cast<int>(std::lround(4.0 * geo.scale));
        const RECT btnRect{
            geo.bridgeOrigin.x +
                static_cast<int>(std::lround(desk.X * geo.scale)) - pad,
            geo.bridgeOrigin.y +
                static_cast<int>(std::lround(desk.Y * geo.scale)) - pad,
            geo.bridgeOrigin.x +
                static_cast<int>(
                    std::lround((double(desk.X) + desk.Width) * geo.scale)) +
                pad,
            geo.bridgeOrigin.y +
                static_cast<int>(
                    std::lround((double(desk.Y) + desk.Height) * geo.scale)) +
                pad};
        inDesktopButton = PtInRect(&btnRect, cursor) != FALSE;
    }

    const bool inZone = DockPolicy::DragZone(inCorner, hidden, inDesktopButton);
    if (!inZone) {
        g_dragHover.pressedOutside = true;
        g_dragHover.enterTick = 0;
        g_dragHover.triggered = false;
        if (g_dragHoverTimer) {
            StopUiTimer(g_dragHoverTimer);
            g_dragHoverTimer = 0;
        }
        return;
    }

    if (!g_dragHover.pressedOutside || g_dragHover.triggered) {
        return;
    }

    const ULONGLONG now = GetTickCount64();
    if (!g_dragHover.enterTick) {
        g_dragHover.enterTick = now;
        if (!g_dragHoverTimer) {
            g_dragHoverTimer = StartUiTimer(DockDefaults::kDragHoverPollMs);
        }
        return;
    }

    if (now - g_dragHover.enterTick >=
        static_cast<ULONGLONG>(g_settings.dragHoverShowDesktopMs)) {
        g_dragHover.triggered = true;
        if (g_dragHoverTimer) {
            StopUiTimer(g_dragHoverTimer);
            g_dragHoverTimer = 0;
        }
        const BOOL posted =
            PostMessageW(g_taskbar, WM_COMMAND, kTrayCommandToggleDesktop, 0);
        Trace(L"drag-hover Desktop (%s): posted %d (error %lu)",
              inCorner ? L"corner" : L"button", posted,
              posted ? 0 : GetLastError());
    }
}

void WINAPI CleanupOnUiThread(PVOID);
bool StartTaskbarWatch(HWND taskbar);

void RefreshTaskbarPlacement(HWND taskbar, bool syncCorners) {
    if (g_refreshingPlacement || g_regionBusy || g_updatingLayout ||
        g_cleaning || g_unloading.load() || !taskbar || taskbar != g_taskbar) {
        return;
    }
    g_refreshingPlacement = true;

    struct EndRefresh {
        ~EndRefresh() {
            g_refreshingPlacement = false;
        }
    } endRefresh;

    const auto generation = CurrentOwner().generation;
    UpdateIntegratedWindowRegion();
    // SetWindowRgn and XAML calls can dispatch another slide or cleanup.
    if (CurrentOwner().generation != generation) {
        return;
    }
    if (DeferTaskbarClip(taskbar)) {
        HideCornerTargets();
        return;
    }
    if (syncCorners) {
        SyncCornerTargets(taskbar);
    }
    if (CurrentOwner().generation == generation && !DeferTaskbarClip(taskbar)) {
        PublishFlyoutAnchors();
    }
}

void ReconcileWatch() try {
    const auto owner = CurrentOwner();
    HWND taskbar = owner.taskbar;
    if (g_unloading || g_cleaning || g_watch.running || !taskbar ||
        owner.thread != GetCurrentThreadId()) {
        return;
    }
    g_watch.running = true;
    struct EndWatch {
        UINT_PTR generation;
        ~EndWatch() {
            if (CurrentOwner().generation == generation) {
                g_watch.running = false;
            }
        }
    } end{owner.generation};
    ++g_watch.checks;
    if (!IsPrimaryTaskbar(taskbar) ||
        !LocalWindow(taskbar, GetWindowThreadProcessId(taskbar, nullptr)) ||
        GetTaskbarDispatchWindow(taskbar) != CurrentOwner().dispatch) {
        CleanupOnUiThread(nullptr);
        EnsureSymbolRetry();
        return;
    }
    // SystemTray can load after init, even without the Motion coordinator.
    // Only the worker marks an attempt, so a failed thread start can retry.
    if (!LanguagePicker::g_modelAttempted &&
        GetModuleHandleW(L"SystemTray.dll")) {
        EnsureSymbolRetry();
    }
    if (g_settings.dragHoverShowDesktopMs > 0 && !g_watch.dragProbe) {
        g_watch.dragProbe = StartUiTimer(DockPolicy::kButtonProbeMs);
        PollDragHoverDesktop(taskbar);
    }
    const bool ready = GetPropW(taskbar, kPanelReady) != nullptr;
    if (ready && !g_panelCoordinatorStarted) {
        StartPanelCoordinator();
    } else if (!ready && g_panelCoordinatorStarted) {
        StopPanelCoordinator();
    }
    if (g_panelCoordinatorStarted) {
        RequestTrayHooks();
    }
    if (g_settings.traceToFile) {
        const auto now = GetTickCount64();
        if (!g_panelCounters.nextSummary) {
            g_panelCounters.nextSummary = now + kPanelMetricsWindowMs;
        }
        if (now >= g_panelCounters.nextSummary) {
            Trace(
                L"efficiency searches=%llu timers=%llu events=%llu coalesced=%llu mouse=%llu keyboard=%llu hooks=%d active=%d bridge=%d validated=%llu",
                g_panelCounters.searches, g_panelCounters.timers,
                g_panelCounters.events, g_panelCounters.coalesced,
                g_panelCounters.mouse, g_panelCounters.keyboard,
                !!g_panelMouseHook + !!g_panelKeyboardHook, !!g_panelTimer,
                ready, g_panelCounters.validated);
            Trace(L"watch mode=%s checks=%llu events=%llu probes=%llu offers=%llu",
                  WatchModeName(g_watch.mode), g_watch.checks, g_watch.events,
                  g_watch.probes, g_watch.offers);
            g_watch.checks = g_watch.events = g_watch.probes = g_watch.offers = 0;
            g_panelCounters = {};
            g_panelCounters.nextSummary = now + kPanelMetricsWindowMs;
        }
    }
    if (CurrentOwner().generation != owner.generation || g_unloading) {
        return;
    }
    const bool hidden = IsTaskbarHiddenOnScreen(taskbar);
    bool partsMissing = false;
    if (g_hiding || hidden) {
        HideCornerTargets();
        RestoreIntegratedWindowRegion();
        if (CurrentOwner().generation != owner.generation || g_unloading) {
            return;
        }
        if (g_settings.groupedDock && !TaskbarAnimating(taskbar)) {
            partsMissing = !EnsureParts();
        }
        if (partsMissing || !hidden || TaskbarAnimating(taskbar)) {
            RevokeNativeEdge(taskbar);
        } else if (CurrentOwner().generation == owner.generation) {
            RefreshNativeEdge(owner);
        }
    } else {
        RevokeNativeEdge(taskbar);
        UpdateGroupedLayout(true);
        RefreshTaskbarPlacement(taskbar, true);
        if (CurrentOwner().generation != owner.generation || g_unloading) {
            return;
        }
        if (g_panelCoordinatorStarted) {
            try {
                AttachPanelInput();
            } catch (...) {
                Trace(L"panel input unavailable");
            }
        }
        partsMissing = (g_settings.groupedDock || g_settings.cornerTargets ||
                        g_panelCoordinatorStarted) && !g_parts.root.get();
    }
    if (CurrentOwner().generation != owner.generation || g_unloading) {
        return;
    }
    // With a separate bridge, only Motion sees every top-level position
    // change. Retain the old fallback if that relay is unavailable.
    const bool relayMissing = owner.dispatch != taskbar &&
                              !GetPropW(taskbar, kEdgeRequest);
    const bool recovering = partsMissing || relayMissing ||
                            g_taskbarWindowRegion.restorePending ||
                            (g_settings.dragHoverShowDesktopMs > 0 && !g_watch.dragProbe);
    ScheduleWatch(DockPolicy::ChooseWatch(hidden, TaskbarAnimating(taskbar),
                                          recovering, g_recovery.recovering));
} catch (...) {
    RevokeNativeEdge(g_taskbar);
    DockFlyout::Clear();
    RestoreIntegratedWindowRegion();
    HideCornerTargets();
    ScheduleWatch(WatchMode::Recovery);
    Trace(L"taskbar reconciliation failed");
}

UINT CleanupMessage() {
    static const UINT message =
        RegisterWindowMessageW(L"Windhawk_Cleanup_" WH_MOD_ID);
    return message;
}

UINT RevealSettledMessage() {
    static const UINT message =
        RegisterWindowMessageW(L"FloatingDock.RevealSettled.v1");
    return message;
}

LRESULT CALLBACK DispatchSubclass(HWND window,
                                  UINT message,
                                  WPARAM wp,
                                  LPARAM lp,
                                  UINT_PTR id,
                                  DWORD_PTR generation) {
    UiCallback active;
    const auto owner = CurrentOwner();
    if (owner.dispatch == window && owner.thread == GetCurrentThreadId() &&
        generation == owner.generation && id == generation && !g_cleaning) {
        if (message == WM_NCDESTROY) {
            CleanupOnUiThread(nullptr);
            if (!g_unloading.load()) {
                EnsureSymbolRetry();
            }
        } else if (message == CleanupMessage() && wp == generation &&
                   g_unloading.load()) {
            CleanupOnUiThread(nullptr);
            return TRUE;
        } else if (message && message == WatchChangedMessage() && !lp) {
            if (!wp) {
                // Motion relays top-level changes to the XAML dispatcher.
                QueueWatch();
            } else if (wp == generation && g_watch.queued) {
                g_watch.queued = false;
                ++g_watch.events;
                ReconcileWatch();
            }
            return 0;
        } else if (PlacementChanged(message) && !g_unloading) {
            RevokeNativeEdge(owner.taskbar);
            QueueWatch();
        } else if (message && message == RevealSettledMessage() && !wp && !lp) {
            QueueWatch();
            // The notification carries no generation. Treat it only as a
            // request to sample the current, visible and stationary owner.
            if (!g_unloading.load() && !g_refreshingPlacement &&
                !g_regionBusy && !g_updatingLayout &&
                owner.taskbar == g_taskbar && IsPrimaryTaskbar(owner.taskbar) &&
                GetTaskbarDispatchWindow(owner.taskbar) == window &&
                !DeferTaskbarClip(owner.taskbar)) {
                try {
                    RefreshTaskbarPlacement(owner.taskbar, true);
                } catch (...) {
                    DockFlyout::Clear();
                    RestoreIntegratedWindowRegion();
                    HideCornerTargets();
                    Trace(L"reveal settle failed");
                }
            }
            return 0;
        } else if (message == WM_TIMER && !lp && wp && !g_unloading.load()) {
            try {
                if (wp == g_watch.dragProbe) {
                    ++g_watch.probes;
                    PollDragHoverDesktop(g_taskbar);
                    if (!g_watch.timer && GetTickCount64() >= g_watch.nextCheck) {
                        ReconcileWatch();
                    }
                } else if (wp == g_watch.timer) {
                    ReconcileWatch();
                } else if (wp == g_dragHoverTimer) {
                    PollDragHoverDesktop(g_taskbar);
                } else if (wp == g_panelTimer) {
                    PanelTimerProc(window, message, wp, 0);
                } else if (wp == g_panelEventTimer) {
                    PanelEventTimerProc(window, message, wp, 0);
                } else if (wp == g_panelCancelTimer) {
                    PanelCancelTimerProc(window, message, wp, 0);
                } else {
                    return DefSubclassProc(window, message, wp, lp);
                }
            } catch (...) {
                Trace(L"UI timer failed");
            }
            return 0;
        }
    }
    return DefSubclassProc(window, message, wp, lp);
}

bool StartTaskbarWatch(HWND taskbar) {
    HWND dispatch = GetTaskbarDispatchWindow(taskbar);
    DWORD thread = GetCurrentThreadId();
    if (g_unloading.load() || !g_xamlReady.load() ||
        !IsPrimaryTaskbar(taskbar) || !LocalWindow(dispatch, thread) ||
        !LocalWindow(taskbar, GetWindowThreadProcessId(taskbar, nullptr)) ||
        !CleanupMessage()) {
        return false;
    }
    {
        std::lock_guard guard(g_ownerMutex);
        if (g_unloading.load() ||
            (g_owner.dispatch &&
             (g_owner.dispatch != dispatch || g_owner.taskbar != taskbar ||
              g_owner.thread != thread))) {
            return false;
        }
        if (!g_owner.dispatch) {
            const auto generation = ++g_nextGeneration;
            if (!SetWindowSubclass(dispatch, DispatchSubclass, generation,
                                   generation)) {
                Trace(L"taskbar subclass failed");
                return false;
            }
            g_owner = {taskbar, dispatch, thread, generation};
            g_taskbar = taskbar;
        }
    }
    if (g_cleaning) {
        return false;
    }
    ApplyNativeTaskbarAlignment(taskbar);
    if (!g_watch.timer && !g_watch.dragProbe) {
        if (g_settings.dragHoverShowDesktopMs > 0) {
            g_watch.dragProbe = StartUiTimer(DockPolicy::kButtonProbeMs);
        }
        if (!ScheduleWatch(WatchMode::Recovery)) {
            CleanupOnUiThread(nullptr);
            EnsureSymbolRetry();
            return false;
        }
    }
    StartFlyoutPlacement();
    StartPanelCoordinator();
    QueueWatch();
    return true;
}

using TrayUI_SlideWindow_t = void(WINAPI*)(void* pThis,
                                           HWND hWnd,
                                           const RECT* rect,
                                           HMONITOR monitor,
                                           bool show,
                                           bool animate);
TrayUI_SlideWindow_t TrayUI_SlideWindow_Original = nullptr;

void WINAPI TrayUI_SlideWindow_Hook(void* pThis,
                                    HWND hWnd,
                                    const RECT* rect,
                                    HMONITOR monitor,
                                    bool show,
                                    bool animate) {
    const bool ours = rect && IsPrimaryTaskbar(hWnd) &&
                      !g_unloading.load(std::memory_order_acquire) &&
                      OnTaskbarUiThread(hWnd);
    if (!ours) {
        TrayUI_SlideWindow_Original(pThis, hWnd, rect, monitor, show, animate);
        return;
    }

    if (!StartTaskbarWatch(hWnd)) {
        TrayUI_SlideWindow_Original(pThis, hWnd, rect, monitor, show, animate);
        return;
    }
    const auto generation = CurrentOwner().generation;
    if (!generation || g_taskbar != hWnd) {
        return;
    }
    // A nested show can return before Motion has actually reversed the
    // outer hide. Keep the clip off until that native call unwinds.
    RevokeNativeEdge(hWnd);
    const bool outerHide = g_hiding;
    g_hiding = outerHide || !show;
    if (show) {
        // Keep the original region throughout the rise, including a repeated
        // reveal that begins with an already visible HWND.
        if (GetPropW(hWnd, kRevealAnimating)) {
            HideCornerTargets();
            RestoreIntegratedWindowRegion();
        }
        // Prepare grouped placement even when clipping must wait for Motion.
        if (g_settings.groupedDock) {
            g_parts.lastInputs = {};
            UpdateGroupedLayout(true);
            NudgeRegionAfterRender();
        }
    } else {
        // The targets go away before a hide starts moving the content.
        HideCornerTargets();
        RestoreIntegratedWindowRegion();
    }

    // Placement and SetWindowRgn can destroy the original taskbar.
    if (CurrentOwner().generation != generation || g_taskbar != hWnd) {
        return;
    }
    TrayUI_SlideWindow_Original(pThis, hWnd, rect, monitor, show, animate);
    if (CurrentOwner().generation != generation) {
        return;
    }
    g_hiding = outerHide;
    QueueWatch();

    if (show && !outerHide) {
        RefreshTaskbarPlacement(hWnd, true);
    }
}

// -----------------------------------------------------------------------------
// Load and unload.
// -----------------------------------------------------------------------------

void WINAPI StartOnUiThread(PVOID parameter);

// A temporary hook handles startup. Never dereference a message-supplied
// pointer or queue a function address to be invoked after unloading.
bool DispatchStart(HWND taskbar) {
    HWND window = GetTaskbarDispatchWindow(taskbar);
    DWORD thread = GetWindowThreadProcessId(window, nullptr);
    if (!LocalWindow(window, thread) || !IsPrimaryTaskbar(taskbar)) {
        return false;
    }
    if (thread == GetCurrentThreadId()) {
        StartOnUiThread(taskbar);
    } else {
        static const UINT start =
            RegisterWindowMessageW(L"Windhawk_Start_" WH_MOD_ID);
        if (!start) {
            return false;
        }
        HHOOK hook = SetWindowsHookExW(
            WH_CALLWNDPROC,
            [](int code, WPARAM wp, LPARAM lp) -> LRESULT {
                UiCallback active;
                if (code == HC_ACTION && !g_unloading.load()) {
                    auto* msg = reinterpret_cast<const CWPSTRUCT*>(lp);
                    if (msg->message == start) {
                        HWND target = reinterpret_cast<HWND>(msg->wParam);
                        if (IsPrimaryTaskbar(target) &&
                            GetTaskbarDispatchWindow(target) == msg->hwnd) {
                            StartOnUiThread(target);
                        }
                    }
                }
                return CallNextHookEx(nullptr, code, wp, lp);
            },
            nullptr, thread);
        if (!hook) {
            return false;
        }
        SendMessageTimeoutW(window, start, reinterpret_cast<WPARAM>(taskbar), 0,
                            SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT,
                            kStartupTimeoutMs, nullptr);
        if (!UnhookWindowsHookEx(hook)) {
            g_detachFailed = true;
        }
    }
    const auto owner = CurrentOwner();
    return owner.taskbar == taskbar && owner.dispatch == window &&
           owner.thread == thread;
}

HWND FindPrimaryTaskbar() {
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    DWORD pid = 0;
    if (taskbar) {
        GetWindowThreadProcessId(taskbar, &pid);
    }
    return pid == GetCurrentProcessId() ? taskbar : nullptr;
}

void WINAPI StartOnUiThread(PVOID parameter) try {
    HWND taskbar = reinterpret_cast<HWND>(parameter);
    if (!StartTaskbarWatch(taskbar)) {
        return;
    }
    // Prepare the first reveal even when startup finds the taskbar hidden.
    UpdateGroupedLayout(true);
    RefreshTaskbarPlacement(taskbar, true);
    Trace(L"started: taskbar %p, parts %d", taskbar,
          g_parts.root.get() != nullptr);
} catch (...) {

    DockFlyout::Clear();

    Trace(L"UI startup failed");
}

void WINAPI CleanupOnUiThread(PVOID) {
    const auto owner = CurrentOwner();
    if (owner.thread != GetCurrentThreadId() || g_cleaning) {
        return;
    }
    g_cleaning = true;
    DockFlyout::Clear();
    RevokeNativeEdge(owner.taskbar);
    StopUiTimer(g_watch.timer);
    StopUiTimer(g_watch.dragProbe);
    g_watch = {};
    ResetDragHoverDesktop();
    StopPanelCoordinator();
    ForgetParts();
    RestoreIntegratedWindowRegion();
    if (g_taskbarWindowRegion.restorePending &&
        !g_taskbarWindowRegion.external) {
        RestoreIntegratedWindowRegion();
    }
    // SetWindowRgn can dispatch this cleanup before it returns. Its caller
    // still needs the captured original to undo the in-flight write.
    if (!g_regionBusy) {
        if (g_taskbarWindowRegion.external ||
            !g_taskbarWindowRegion.restorePending) {
            ReleaseTaskbarWindowRegion();
        } else {
            g_cleanupFailed = true;
        }
    }
    DestroyCornerTargets();
    g_snapshot.reset();
    g_recovery = {};
    g_hiding = false;
    g_alignmentApplied = false;
    if (!RemoveWindowSubclass(owner.dispatch, DispatchSubclass,
                              owner.generation)) {
        g_detachFailed = true;
    }
    std::lock_guard guard(g_ownerMutex);
    g_taskbar = nullptr;
    g_cleaning = false;
    g_owner = {};
}

void LoadSettings() {
    g_settings.groupedDock = Wh_GetIntSetting(L"groupedDock") != 0;
    g_settings.groupGapDip = std::clamp(Wh_GetIntSetting(L"groupGapDip"), 0,
                                        DockDefaults::kMaxGroupGapDip);
    g_settings.cornerTargets = Wh_GetIntSetting(L"cornerTargets") != 0;
    g_settings.dragHoverShowDesktopMs =
        std::clamp(Wh_GetIntSetting(L"dragHoverShowDesktopMs"), 0,
                   DockDefaults::kMaxDragHoverShowDesktopMs);
    g_settings.traceToFile = Wh_GetIntSetting(L"traceToFile") != 0;
}

// Only init and the single retry worker register hooks. Publish XAML
// readiness after resolving the entire ABI, independently of SlideWindow.
HMODULE g_taskbarModule = nullptr;
bool g_slideRegistered = false;
bool g_slideApplied = false;
bool g_unsupportedAbi = false;

void HookTaskbarSymbols() {
    if (!g_taskbarModule) {
        g_taskbarModule = LoadLibraryExW(L"taskbar.dll", nullptr,
                                         LOAD_LIBRARY_SEARCH_SYSTEM32);
    }
    if (!g_taskbarModule) {
        Trace(L"taskbar.dll unavailable");
        return;
    }
    if (!g_xamlReady && !g_unsupportedAbi) {
        WindhawkUtils::SYMBOL_HOOK required[] = {
            {
                {LR"(const CTaskBand::`vftable'{for `ITaskListWndSite'})"},
                &CTaskBand_ITaskListWndSite_vftable,
            },
            {
                {LR"(public: virtual class std::shared_ptr<class TaskbarHost> __cdecl CTaskBand::GetTaskbarHost(void)const )"},
                &CTaskBand_GetTaskbarHost_Original,
            },
            {
                {LR"(public: int __cdecl TaskbarHost::FrameHeight(void)const )"},
                &TaskbarHost_FrameHeight_Original,
            },
            {
                {LR"(public: void __cdecl std::_Ref_count_base::_Decref(void))"},
                &std__Ref_count_base__Decref_Original,
            },
        };
        if (WindhawkUtils::HookSymbols(g_taskbarModule, required,
                                       ARRAYSIZE(required)) &&
            CTaskBand_ITaskListWndSite_vftable &&
            CTaskBand_GetTaskbarHost_Original &&
            TaskbarHost_FrameHeight_Original &&
            std__Ref_count_base__Decref_Original) {
            if (TaskbarElementOffset()) {
                g_xamlReady = true;
            } else {
                g_unsupportedAbi = true;
                Wh_Log(L"Unknown TaskbarHost layout, keeping native taskbar");
            }
        } else {
            Trace(L"taskbar XAML symbols incomplete");
        }
    }
    if (g_slideRegistered || !g_xamlReady) {
        return;
    }
    void* slide = nullptr;
    WindhawkUtils::SYMBOL_HOOK optional[] = {
        {
            {LR"(public: virtual void __cdecl TrayUI::SlideWindow(struct HWND__ *,struct tagRECT const *,struct HMONITOR__ *,bool,bool))"},
            &slide,
        },
    };
    if (WindhawkUtils::HookSymbols(g_taskbarModule, optional,
                                   ARRAYSIZE(optional)) &&
        slide) {
        g_slideRegistered = Wh_SetFunctionHook(
            slide, reinterpret_cast<void*>(TrayUI_SlideWindow_Hook),
            reinterpret_cast<void**>(&TrayUI_SlideWindow_Original));
    }
    if (!g_slideRegistered) {
        Trace(L"SlideWindow unavailable, using taskbar poll");
    }
}

// -----------------------------------------------------------------------------
// Symbol retry. A Windows update can replace taskbar.dll or SystemTray.dll,
// whose symbols Windhawk must then download. When that fails at sign-in,
// typically before the network is up, Windhawk doesn't retry a mod whose init
// failed, and the tray click lookup wasn't repeated either. A background
// thread retries incomplete capabilities without registering working hooks
// again. Missing optional hooks do not block the UI poll.
// -----------------------------------------------------------------------------

constexpr DWORD kSymbolRetryDelaysMs[] = {10000, 30000, 60000};
constexpr DWORD kSymbolRetryIntervalMs = 120000;
// About two hours of retries in total.
constexpr int kSymbolRetryMaxAttempts = 62;

std::mutex g_symbolRetryMutex;
HANDLE g_symbolRetryStop = nullptr;
HANDLE g_symbolRetryThread = nullptr;

bool StopRequested(HANDLE stop) {
    return WaitForSingleObject(stop, 0) != WAIT_TIMEOUT;
}

// Returns true while something still needs a retry.
bool RetrySymbolsOnce(HANDLE stop, int attempt) {
    if (!g_slideRegistered && !g_unsupportedAbi) {
        HookTaskbarSymbols();
    }
    if (StopRequested(stop)) {
        return false;
    }
    if (g_xamlReady && !g_trayClicksHooked &&
        GetModuleHandleW(L"SystemTray.dll")) {
        g_trayRetryPending = true;
    }
    if (g_trayRetryPending && !g_trayClicksHooked &&
        (!g_trayPointRegistered || !g_trayClickRegistered)) {
        HookTrayClicks();
    }
    if (g_xamlReady && !StopRequested(stop)) {
        LanguagePicker::RegisterHooks();
    }
    if (StopRequested(stop)) {
        return false;
    }
    if (LanguagePicker::g_pendingApply ||
        (g_slideRegistered && !g_slideApplied) ||
        (g_trayPointRegistered && g_trayClickRegistered &&
         !g_trayClicksHooked)) {
        if (Wh_ApplyHookOperations()) {
            LanguagePicker::g_pendingApply = false;
            g_slideApplied = g_slideRegistered;
            g_trayClicksHooked = g_trayPointRegistered && g_trayClickRegistered;
        } else {
            Trace(L"hook application failed on attempt %d", attempt);
        }
    }
    if (g_xamlReady && !CurrentOwner().dispatch && !StopRequested(stop)) {
        if (HWND taskbar = FindPrimaryTaskbar()) {
            DispatchStart(taskbar);
        }
    }
    return (!g_unsupportedAbi &&
            (!g_slideApplied || !CurrentOwner().dispatch)) ||
           (g_trayRetryPending && !g_trayClicksHooked) ||
           (g_xamlReady && LanguagePicker::NeedsRetry());
}

DWORD WINAPI SymbolRetryThread(LPVOID parameter) {
    HANDLE stop = parameter;
    for (int attempt = 1; attempt <= kSymbolRetryMaxAttempts; attempt++) {
        const DWORD delayMs =
            attempt <= static_cast<int>(std::size(kSymbolRetryDelaysMs))
                ? kSymbolRetryDelaysMs[attempt - 1]
                : kSymbolRetryIntervalMs;
        if (WaitForSingleObject(stop, delayMs) != WAIT_TIMEOUT) {
            return 0;
        }
        if (!RetrySymbolsOnce(stop, attempt)) {
            return 0;
        }
        Trace(L"symbol retry %d: still unavailable", attempt);
    }
    Trace(L"symbol retry: giving up");
    return 0;
}

// Starts the retry thread unless it is already running. Called from init and
// from the UI thread after a failed tray click lookup.
void EnsureSymbolRetry() {
    std::lock_guard guard(g_symbolRetryMutex);
    if (g_unloading.load(std::memory_order_acquire)) {
        return;
    }
    if (g_symbolRetryThread) {
        if (WaitForSingleObject(g_symbolRetryThread, 0) == WAIT_TIMEOUT) {
            return;
        }
        CloseHandle(g_symbolRetryThread);
        g_symbolRetryThread = nullptr;
    }
    if (!g_symbolRetryStop) {
        g_symbolRetryStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!g_symbolRetryStop) {
            return;
        }
    }
    g_symbolRetryThread = CreateThread(nullptr, 0, SymbolRetryThread,
                                       g_symbolRetryStop, 0, nullptr);
    if (g_symbolRetryThread) {
        Trace(L"symbols unavailable, retrying in the background");
    }
}

void StopSymbolRetry() {
    HANDLE thread = nullptr;
    HANDLE stop = nullptr;
    {
        std::lock_guard guard(g_symbolRetryMutex);
        thread = std::exchange(g_symbolRetryThread, nullptr);
        stop = std::exchange(g_symbolRetryStop, nullptr);
        if (stop) {
            SetEvent(stop);
        }
    }
    // Joined outside the lock: the thread may be waiting on the UI thread,
    // which may be waiting for the lock.
    if (thread) {
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    if (stop) {
        CloseHandle(stop);
    }
}

}  // namespace

namespace QsHostLoader {
decltype(&LoadLibraryExW) g_loadLibraryOriginal = nullptr;
void* g_loadLibraryTarget = nullptr;
std::mutex g_lifecycleMutex;
std::atomic<bool> g_stopping{false};
std::atomic<bool> g_installing{false};
std::atomic<bool> g_active{false};

void Activate() {
    if (g_installing.exchange(true)) {
        return;
    }
    {
        std::lock_guard guard(g_lifecycleMutex);
        if (!g_stopping.load() && GetModuleHandleW(L"ControlCenter.dll") &&
            QsPanelEscape::InitializeQuickSettingsHost() &&
            Wh_ApplyHookOperations() &&
            QsPanelEscape::AfterInitQuickSettingsHost()) {
            g_active.store(true);
        }
    }
    g_installing.store(false);
}

HMODULE WINAPI LoadLibraryHook(LPCWSTR path, HANDLE file, DWORD flags) {
    HMODULE module = g_loadLibraryOriginal(path, file, flags);
    if (!module || g_stopping.load() || g_active.load()) {
        return module;
    }
    if (GetModuleHandleW(L"ControlCenter.dll")) {
        Activate();
    }
    return module;
}

BOOL Initialize() {
    g_stopping.store(false);
    g_loadLibraryOriginal = nullptr;
    HMODULE base = GetModuleHandleW(L"kernelbase.dll");
    g_loadLibraryTarget =
        base ? reinterpret_cast<void*>(GetProcAddress(base, "LoadLibraryExW"))
             : nullptr;
    if (!g_loadLibraryTarget ||
        !Wh_SetFunctionHook(g_loadLibraryTarget,
                            reinterpret_cast<void*>(LoadLibraryHook),
                            reinterpret_cast<void**>(&g_loadLibraryOriginal))) {
        g_loadLibraryTarget = nullptr;
        return FALSE;
    }
    // ShellHost may receive the mod before its Quick Settings module loads.
    // Keep the loader hook active, then register exact ControlCenter hooks.
    if (GetModuleHandleW(L"ControlCenter.dll")) {
        if (QsPanelEscape::InitializeQuickSettingsHost()) {
            return TRUE;
        }
        Wh_RemoveFunctionHook(g_loadLibraryTarget);
        g_loadLibraryTarget = nullptr;
        return FALSE;
    }
    Wh_Log(L"QS Escape: waiting for ControlCenter.dll");
    return TRUE;
}

void Uninitialize() {
    g_stopping.store(true);
    std::lock_guard guard(g_lifecycleMutex);
    if (g_loadLibraryTarget) {
        Wh_RemoveFunctionHook(g_loadLibraryTarget);
    }
    g_loadLibraryTarget = nullptr;
    g_active.store(false);
    QsPanelEscape::UninitializeQuickSettingsHost();
}
}  // namespace QsHostLoader

BOOL Wh_ModInit() {
    if (g_detachFailed) {
        Wh_Log(L"Previous callback cleanup failed. Restart Explorer before reload.");
        return FALSE;
    }
    if (QsPanelEscape::detail::IsShellHostProcess()) {
        g_settings.traceToFile = Wh_GetIntSetting(L"traceToFile") != 0;
        DockFlyout::Reset();
        const bool placement = DockFlyout::Init();
        const bool escape = QsHostLoader::Initialize();
        return placement || escape;
    }
    LoadSettings();
    DockFlyout::Clear();
    LanguagePicker::Reset();
    g_unloading.store(false, std::memory_order_release);
    // Windhawk may reuse the same mapped DLL during settings reload. Hooks
    // have been removed by the engine, so registration flags must be reset.
    g_trayClicksHooked = false;
    g_trayPointRegistered = false;
    g_trayClickRegistered = false;
    g_trayRetryPending = false;
    g_slideRegistered = false;
    g_slideApplied = false;
    g_unsupportedAbi = false;
    g_xamlReady = false;
    g_cleanupFailed = false;
    g_alignmentApplied = false;
    TrayUI_SlideWindow_Original = nullptr;
    g_trayClickPointOriginal = nullptr;
    g_trayClickOriginal = nullptr;
    g_panelCounters = {};
    Trace(L"v" WH_MOD_VERSION L" init");
    HookTaskbarSymbols();
    if (g_xamlReady && GetModuleHandleW(L"SystemTray.dll")) {
        g_trayRetryPending = !HookTrayClicks();
    }
    if (g_xamlReady) {
        LanguagePicker::RegisterHooks();
    }

    return TRUE;
}

void Wh_ModAfterInit() {
    if (QsPanelEscape::detail::IsShellHostProcess()) {
        if (QsHostLoader::g_loadLibraryTarget) {
            QsHostLoader::Activate();
        }
        return;
    }
    // Windhawk applies hooks registered in Wh_ModInit before this callback.
    LanguagePicker::g_pendingApply = false;
    g_slideApplied = g_slideRegistered;
    g_trayClicksHooked = g_trayPointRegistered && g_trayClickRegistered;
    const bool retryLanguage = g_xamlReady && LanguagePicker::NeedsRetry();
    if (g_xamlReady) {
        if (HWND taskbar = FindPrimaryTaskbar()) {
            DispatchStart(taskbar);
        }
    }
    if (!g_unsupportedAbi && (!g_slideApplied || !CurrentOwner().dispatch ||
                              g_trayRetryPending || retryLanguage)) {
        EnsureSymbolRetry();
    }
}

void Wh_ModBeforeUninit() {
    if (QsPanelEscape::detail::IsShellHostProcess()) {
        DockFlyout::Stop();
        QsHostLoader::Uninitialize();
        return;
    }
    g_unloading.store(true, std::memory_order_release);
    LanguagePicker::Stop();
    StopSymbolRetry();
    const auto owner = CurrentOwner();
    RevokeNativeEdge(owner.taskbar);
    if (owner.dispatch && LocalWindow(owner.dispatch, owner.thread) &&
        owner.generation && CleanupMessage()) {
        // The subclass checks generation again on the original UI thread.
        SendMessageW(owner.dispatch, CleanupMessage(), owner.generation, 0);
    }
    if (owner.dispatch && CurrentOwner().generation == owner.generation &&
        LocalWindow(owner.dispatch, owner.thread)) {
        // Another subclass may have swallowed the cleanup message. Intercept
        // it before window dispatch, still on the original owner thread.
        HHOOK hook = SetWindowsHookExW(
            WH_CALLWNDPROC,
            [](int code, WPARAM wp, LPARAM lp) -> LRESULT {
                UiCallback active;
                if (code == HC_ACTION && g_unloading.load()) {
                    const auto& msg = *reinterpret_cast<const CWPSTRUCT*>(lp);
                    const auto current = CurrentOwner();
                    if (msg.message == CleanupMessage() &&
                        current.dispatch == msg.hwnd &&
                        current.generation == msg.wParam &&
                        current.thread == GetCurrentThreadId()) {
                        CleanupOnUiThread(nullptr);
                    }
                }
                return CallNextHookEx(nullptr, code, wp, lp);
            },
            nullptr, owner.thread);
        if (hook) {
            SendMessageW(owner.dispatch, CleanupMessage(), owner.generation, 0);
            if (!UnhookWindowsHookEx(hook)) {
                g_detachFailed = true;
            }
        }
    }
    constexpr DWORD kDrainIntervalMs = 1;
    while (g_uiCallbacks.load()) {
        Sleep(kDrainIntervalMs);
    }
    DockFlyout::Clear();
    if (CurrentOwner().dispatch) {
        g_detachFailed = true;
    }
    if (g_detachFailed || g_cleanupFailed) {
        Wh_Log(L"Taskbar cleanup incomplete (generation %llu)",
               static_cast<unsigned long long>(owner.generation));
    } else {
        Trace(L"cleanup complete");
    }
}

void Wh_ModUninit() {
    if (g_detachFailed) {
        HMODULE self = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                   GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(&__ImageBase), &self)) {
            Wh_Log(L"Callback still registered. Keeping mod mapped until process exit.");
        } else {
            Wh_Log(L"Failed to retain callback code (%lu)", GetLastError());
        }
    }
    if (!QsPanelEscape::detail::IsShellHostProcess()) {
        LanguagePicker::Uninit();
    }
    if (g_taskbarModule) {
        ReleaseTaskbarWindowRegion();
        FreeLibrary(std::exchange(g_taskbarModule, nullptr));
    }
}

BOOL Wh_ModSettingsChanged(BOOL* bReload) {
    *bReload = TRUE;
    return TRUE;
}
