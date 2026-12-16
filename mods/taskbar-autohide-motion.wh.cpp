// ==WindhawkMod==
// @id              taskbar-autohide-motion
// @name            Taskbar Auto-Hide Motion
// @description     Smooth slide and pop for the auto-hidden Windows 11 taskbar, invisible while hidden (OLED friendly), revealed along the whole bottom edge
// @version         1.0.13
// @author          jinSeong-P
// @github          https://github.com/jinSeong-P
// @homepage        https://github.com/jinSeong-P/windhawk-floating-dock
// @license         GPL-3.0
// @include         explorer.exe
// @architecture    x86-64
// @compilerOptions -lole32 -loleaut32 -lruntimeobject -lgdi32 -ldwmapi -lcomctl32
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Taskbar Auto-Hide Motion

Replaces the reveal and hide movement of the auto-hidden Windows 11 taskbar
with a timed Composition slide of the taskbar's own XAML content. Icons,
colors and hover effects are left alone, so it combines with
[Windows 11 Taskbar Styler](https://windhawk.net/mods/windows-11-taskbar-styler).

Requires **Automatically hide the taskbar** to be on (Settings > Personalization
> Taskbar > Taskbar behaviors).

- **Consistent motion.** The taskbar eases into place on reveal and
  accelerates away on hide. If a reveal interrupts a hide, it continues
  from the current position.
- **Dock pop.** With the *Expressive scale* profile the dock and the system
  tray follow the same spring as they land. The dock height sets how far
  both expand, so adding icons does not increase the stretch.
- **Invisible while hidden.** Windows keeps a 1-2 px strip of the hidden
  taskbar on screen so the mouse can reach it, which is a burn-in risk on OLED
  panels. The content is fully transparent while hidden; the strip still
  reacts to the mouse.
- **Reveal along the whole edge.** Taskbar Styler's click-through option
  clips the taskbar window to the dock and the tray, so Windows only reveals
  the taskbar there. This mod reveals it anywhere along the bottom edge
  (except over full screen windows).
- **Delays.** The reveal and hide delays of auto-hide are configurable.
- **Short attention reveal.** When an app flashes its button (a new message,
  for example), Windows reveals the taskbar and keeps it up until you switch
  to that app. This mod hides it again after a few seconds; the button keeps
  its highlight.
- Any failure falls back to Windows' own animation.

Part of [windhawk-floating-dock](https://github.com/jinSeong-P/windhawk-floating-dock),
together with the *Floating Dock Helpers* mod and Taskbar Styler presets for a
floating, macOS-style dock.

## Compatibility

- Prior testing covered Windows 11 25H2 (build 26200) at 175% scaling and
  26H2 (build 26300) at 100%. Missing symbols disable only the features
  that need them.
- Bottom taskbar. The whole-edge reveal covers the primary monitor.

## Motion profiles

- **Smooth**: gradual deceleration on reveal, emphasized acceleration on hide.
- **Expressive**: the reveal travels past its resting position by a few DIPs
  and settles back (the top edge is clipped for a moment unless there is room
  above the dock).
- **Expressive scale**: the slide lands exactly and the dock and the tray pop.

## Notes

- After a Windows update, if the new taskbar symbols can't be downloaded yet
  (no network at sign-in), the mod waits and retries for about two hours
  instead of staying off until it is reloaded.
- If Windows' animation effects are off, the taskbar snaps (configurable).
- *Diagnostic trace file* writes every decision to
  `%TEMP%\taskbar-autohide-motion.log` for bug reports.

Implementation patterns for TrayUI::SlideWindow interception, the auto-hide
timers and retrieving the existing taskbar XamlRoot are adapted from GPLv3
Windhawk taskbar mods in the official ramensoftware/windhawk-mods repository.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- motionProfile: expressiveScale
  $name: Motion profile
  $options:
    - smooth: Smooth
    - expressive: Expressive (overshoot and settle on reveal)
    - expressiveScale: Expressive scale (pop on arrival)
- revealDurationMs: 260
  $name: Reveal duration in ms
  $description: The Expressive profile takes 1.5x this for the overshoot and settle.
- hideDurationMs: 200
  $name: Hide duration in ms
- expressiveOvershoot: 4
  $name: Expressive overshoot (DIP)
  $description: How far past its resting position the taskbar travels before settling.
- scaleBouncePercent: 1
  $name: Expressive scale pop (%)
  $description: Sets the pop strength relative to dock height. Each axis is capped at 4% growth. Set to 0 to turn the pop off.
- scalePopDurationMs: 550
  $name: Expressive scale pop duration in ms
  $description: Perceptual duration of the pop spring, as in SwiftUI's spring(duration:bounce:).
- scalePopBounceX100: 15
  $name: Expressive scale pop bounce x100
  $description: Spring bounce, as in SwiftUI. 0 settles without undershoot, 15 barely bounces, 30 bounces noticeably.
- fadeHidden: true
  $name: Transparent while hidden
  $description: Hides the 1-2 px strip Windows leaves on screen (OLED burn-in protection).
- unhideDelayMs: 0
  $name: Reveal delay in ms
  $description: Time the mouse must rest on the screen edge before the taskbar appears. 0 keeps the Windows default.
- hideDelayMs: 300
  $name: Hide delay in ms
  $description: Time after the mouse leaves before the taskbar hides. 0 keeps the Windows default (about 500 ms).
- attentionRevealMs: 3000
  $name: Attention reveal duration in ms
  $description: How long the taskbar stays revealed when an app flashes its button, for a new message for example. The button keeps its highlight. 0 keeps the Windows behavior, which holds the taskbar up until you switch to that app.
- revealAlongWholeEdge: true
  $name: Reveal along the whole bottom edge
  $description: With Taskbar Styler's click-through option, reveals the taskbar anywhere along the bottom edge instead of only below the dock and the tray. Never over full screen windows.
- respectSystemAnimations: true
  $name: Respect Windows animation effects
  $description: If Windows animation effects are off, the taskbar snaps instead of animating.
- traceToFile: false
  $name: Diagnostic trace file
  $description: Writes every slide request and decision to %TEMP%\taskbar-autohide-motion.log.
*/
// ==/WindhawkModSettings==

#include <windhawk_utils.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <mutex>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <windows.h>
#include <dwmapi.h>

extern "C" IMAGE_DOS_HEADER __ImageBase;

#undef GetCurrentTime

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Hosting.h>
#include <winrt/Windows.UI.Xaml.Media.Animation.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/base.h>

using namespace winrt::Windows::UI::Xaml;
namespace composition = winrt::Windows::UI::Composition;
namespace hosting = winrt::Windows::UI::Xaml::Hosting;
namespace numerics = winrt::Windows::Foundation::Numerics;

// BEGIN PORTABLE POLICY
namespace MotionPolicy {
enum class EdgeMode { Poll, Native, DisplayOff, InactiveDesktop };

constexpr EdgeMode ChooseEdgeMode(bool inactiveDesktop, bool displayOff,
                                  bool nativeVerified) {
    if (inactiveDesktop) {
        return EdgeMode::InactiveDesktop;
    }
    if (displayOff) {
        return EdgeMode::DisplayOff;
    }
    return nativeVerified ? EdgeMode::Native : EdgeMode::Poll;
}

constexpr bool KeepDisplayPause(bool displayOff, bool remote, bool inputKnown,
                                bool newInput) {
    return displayOff && !remote && inputKnown && !newInput;
}

constexpr bool CurrentGrant(std::uintptr_t request, std::uintptr_t published,
                            std::uintptr_t reply) {
    return request && request == published && request == reply;
}

constexpr bool NativeStrip(long left, long top, long right, long bottom,
                           long monitorLeft, long monitorRight,
                           long monitorBottom) {
    return monitorRight > monitorLeft && left <= monitorLeft &&
           right >= monitorRight && top < monitorBottom && bottom > monitorBottom;
}

constexpr bool AcceptNativeEdge(std::uintptr_t request, std::uintptr_t reply,
                                bool hidden, bool unclipped, bool allHits,
                                bool animating) {
    return request && request == reply && hidden && unclipped && allHits &&
           !animating;
}

struct PopScale {
    float x = 0.0f;
    float y = 0.0f;
};

constexpr float kMaxPopAxisAmplitude = 0.04f;

// Return deltas from unit scale. Both parts share the same DIP expansion
// until a small part reaches the per-axis limit.
inline PopScale BalancedPopAmplitude(double partWidth,
                                     double partHeight,
                                     double referenceHeight,
                                     double amplitude) {
    if (!std::isfinite(partWidth) || !std::isfinite(partHeight) ||
        !std::isfinite(referenceHeight) || !std::isfinite(amplitude) ||
        partWidth <= 0 || partHeight <= 0 || referenceHeight <= 0 ||
        amplitude <= 0) {
        return {};
    }

    const double strength = referenceHeight * amplitude;
    auto axis = [strength](double extent, double factor) {
        const double delta = strength / extent * factor;
        return delta >= kMaxPopAxisAmplitude ? kMaxPopAxisAmplitude
                                             : static_cast<float>(delta);
    };

    return {axis(partWidth, 6.5), axis(partHeight, 1.8)};
}

struct CubicBezier {
    float x1;
    float y1;
    float x2;
    float y2;
};

constexpr CubicBezier kRevealCurve{0.22f, 1.0f, 0.36f, 1.0f};

constexpr bool ContentVisible(bool visible, bool fadeHidden, bool unloading) {
    return visible || !fadeHidden || unloading;
}

enum class EdgeCover { Shell, Maximized, Desktop, Unknown, Fullscreen, Snapped, Window };

constexpr EdgeCover ClassifyCover(bool shell, bool maximized, bool desktop,
                                  bool measured, bool covers, bool snapped) {
    if (shell) {
        return EdgeCover::Shell;
    }
    if (maximized) {
        return EdgeCover::Maximized;
    }
    if (desktop) {
        return EdgeCover::Desktop;
    }
    if (!measured) {
        return EdgeCover::Unknown;
    }
    if (covers) {
        return EdgeCover::Fullscreen;
    }
    return snapped ? EdgeCover::Snapped : EdgeCover::Window;
}

constexpr bool RequestEdge(bool onEdge,
                           bool shellArea,
                           bool fullScreen,
                           bool alreadyRequested) {
    return onEdge && !shellArea && !fullScreen && !alreadyRequested;
}

struct Identity {
    std::uintptr_t window = 0;
    std::uint32_t thread = 0;
    std::uintptr_t generation = 0;
    std::uintptr_t tray = 0;

    constexpr bool operator==(Identity const& other) const {
        return window == other.window && thread == other.thread &&
               generation == other.generation && tray == other.tray;
    }
};

constexpr bool CanDeliver(Identity pending, Identity current, bool unloading) {
    return !unloading && pending.window && pending.thread &&
           pending.generation && pending.tray && pending == current;
}

// Only suppress a repeat if a single known group stayed flashing throughout
// the coalescing interval. A second group makes the untagged request ambiguous.
struct GroupMatch {
    std::uintptr_t group = 0;
    bool ambiguous = false;

    constexpr void Observe(std::uintptr_t candidate) {
        if (!candidate || (group && group != candidate)) {
            ambiguous = true;
        }
        group = candidate;
    }

    constexpr bool Suppress(std::uintptr_t activeGroup, bool expired) const {
        return group && !ambiguous && group == activeGroup && expired;
    }
};
}  // namespace MotionPolicy

// END PORTABLE POLICY

namespace {

namespace ShellAbi {
// The original shell ABI search included indices 0 through 20.
constexpr size_t kTaskBandSearchSlots = 21;
constexpr size_t kMaxVtableSlots = 1024;
constexpr int kFirstInterfaceOffset = -0x20;
constexpr int kLastInterfaceOffset = 0x40;
// TrayUI auto-hide timer ids on Shell_TrayWnd / Shell_SecondaryTrayWnd.
constexpr UINT_PTR kTrayUITimerHide = 2;
constexpr UINT_PTR kTrayUITimerUnhide = 3;
constexpr int kUnhideFlagsNone = 0;
constexpr int kUnhideRequestMouse = 15;
constexpr int kUnhideRequestAttention = 17;
}  // namespace ShellAbi

using namespace ShellAbi;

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

constexpr wchar_t kRevealAnimatingProperty[] =
    L"FloatingDock.RevealAnimating.v1";
constexpr wchar_t kHideAnimatingProperty[] = L"FloatingDock.HideAnimating.v1";
constexpr wchar_t kPanelHoldProperty[] = L"FloatingDock.PanelHold.v1";
constexpr wchar_t kPanelEpochProperty[] = L"FloatingDock.PanelEpoch.v1";
constexpr wchar_t kPanelBridgeReadyProperty[] =
    L"FloatingDock.PanelBridgeReady.v1";
constexpr wchar_t kLegacyQuickSettingsHoldProperty[] =
    L"FloatingDock.QuickSettingsHoldOpen";
constexpr wchar_t kPanelSessionClosedMessageName[] =
    L"FloatingDock.PanelSessionClosed.v1";

// hideDelayMs=0 keeps Windows' default auto-hide delay, approximately 500ms.
constexpr UINT kDefaultNativeHideDelayMs = 500;

constexpr int kRevealSettlePaddingMs = 32;
constexpr int kSpringSampleStepMs = 2;
constexpr int kMaxSpringDurationMs = 2000;
constexpr int kMinSpringDurationMs = 100;

using MotionPolicy::CubicBezier;
using MotionPolicy::kRevealCurve;

// Material 3 emphasized accelerate.
constexpr CubicBezier kHideCurve{0.3f, 0.0f, 0.8f, 0.15f};

// Expressive reveal: decelerate past the resting position, then settle back
// with the standard curve.
constexpr float kOvershootAt = 0.55f;
constexpr CubicBezier kSettleCurve{0.3f, 0.0f, 0.2f, 1.0f};

enum class MotionProfile {
    Smooth,
    Expressive,
    ExpressiveScale,
};

// Expressive scale: the pop follows the impulse response of a spring defined
// like SwiftUI's spring(duration:bounce:), sampled into linear keyframes.
constexpr int kScalePopKeyframes = 24;

struct Settings {
    MotionProfile profile = MotionProfile::ExpressiveScale;
    int revealDurationMs = 260;
    int expressiveOvershoot = 4;
    int scaleBouncePercent = 1;
    int scalePopDurationMs = 550;
    int scalePopBounceX100 = 15;
    int hideDurationMs = 200;
    bool fadeHidden = true;
    int unhideDelayMs = 0;
    int hideDelayMs = 300;
    int attentionRevealMs = 3000;
    bool revealAlongWholeEdge = true;
    bool respectSystemAnimations = true;
    bool traceToFile = false;
};

Settings g_settings;
std::atomic<bool> g_unloading{false};
// A registered callback can be invoked again even after the active calls
// drain. If detachment actually failed, keep its code mapped until exit
// and refuse to reuse this instance with stale UI state.
std::atomic<bool> g_detachFailed{false};

struct Capabilities {
    std::atomic<bool> primaryMotion{false};
    std::atomic<bool> secondaryMotion{false};
    std::atomic<bool> edge{false};
    std::atomic<bool> panel{false};
    std::atomic<bool> attention{false};
    std::atomic<bool> delays{false};
};

Capabilities g_ready;

// The registry contains only plain identities. XAML and timers stay on the
// owning UI thread. Never hold this lock across window dispatch or COM calls.
struct WindowOwner {
    DWORD thread;
    UINT_PTR generation;
};

std::mutex g_ownerMutex;
std::unordered_map<HWND, WindowOwner> g_owners;
std::atomic<UINT_PTR> g_nextId{0};
thread_local std::unordered_map<HWND, UINT_PTR> g_generations;

UINT_PTR NextId() {
    return reinterpret_cast<UINT_PTR>(&g_nextId) + ++g_nextId;
}

UINT_PTR Generation(HWND window) {
    auto it = g_generations.find(window);
    return it == g_generations.end() ? 0 : it->second;
}

LRESULT
CALLBACK MotionSubclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
void CleanupWindow(HWND window, UINT_PTR generation, bool destroying);

bool OwnsWindow(HWND window) {
    DWORD pid = 0;
    DWORD thread = GetWindowThreadProcessId(window, &pid);
    return thread == GetCurrentThreadId() && pid == GetCurrentProcessId();
}

bool TrackWindow(HWND window) {
    if (g_unloading || !OwnsWindow(window)) {
        return false;
    }
    if (auto it = g_generations.find(window); it != g_generations.end()) {
        return it->second != 0;
    }

    const UINT_PTR generation = NextId();
    if (!SetWindowSubclass(window, MotionSubclass, generation, 0)) {
        return false;
    }
    {
        std::lock_guard lock(g_ownerMutex);
        if (!g_unloading) {
            g_owners[window] = {GetCurrentThreadId(), generation};
            g_generations[window] = generation;
            return true;
        }
    }
    if (!RemoveWindowSubclass(window, MotionSubclass, generation)) {
        g_detachFailed = true;
    }
    return false;
}

// Diagnostic trace to %TEMP%\taskbar-autohide-motion.log (explorer's temp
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
    wcscat_s(path, L"taskbar-autohide-motion.log");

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

bool MotionAllowed() {
    if (!g_settings.respectSystemAnimations) {
        return true;
    }

    BOOL enabled = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0)) {
        return true;
    }

    return enabled != FALSE;
}

bool IsTaskbarWindow(HWND hWnd) {
    if (!hWnd) {
        return false;
    }

    WCHAR className[32]{};
    if (!GetClassNameW(hWnd, className, ARRAYSIZE(className))) {
        return false;
    }

    return _wcsicmp(className, L"Shell_TrayWnd") == 0 ||
           _wcsicmp(className, L"Shell_SecondaryTrayWnd") == 0;
}

HWND GetTaskbarDispatchWindow(HWND taskbarWnd) {
    HWND uiWindow = FindWindowExW(
        taskbarWnd, nullptr,
        L"Windows.UI.Composition.DesktopWindowContentBridge", nullptr);
    return uiWindow ? uiWindow : taskbarWnd;
}

// Keep both rectangles from the same observation. Only a reveal attempt
// that crosses window dispatch needs another observation.
struct TaskbarGeometry {
    RECT window;
    RECT monitor;
};

std::optional<TaskbarGeometry> ReadTaskbarGeometry(HWND window) {
    RECT rect{};
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (!GetWindowRect(window, &rect) ||
        !GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST),
                         &info)) {
        return std::nullopt;
    }
    return TaskbarGeometry{rect, info.rcMonitor};
}

bool IsTaskbarHidden(TaskbarGeometry const& sample) {
    RECT visible{};
    if (!IntersectRect(&visible, &sample.window, &sample.monitor)) {
        return true;
    }

    // Widen before subtracting. Compare against a quarter without multiplying
    // the potentially large visible area by four.
    auto area = [](RECT const& r) -> ULONGLONG {
        return (static_cast<LONGLONG>(r.right) - r.left) *
               static_cast<ULONGLONG>(static_cast<LONGLONG>(r.bottom) - r.top);
    };
    const auto total = area(sample.window);
    return total && area(visible) <= (total - 1) / 4;
}

bool IsTaskbarHiddenOnScreen(HWND window) {
    const auto sample = ReadTaskbarGeometry(window);
    return sample && IsTaskbarHidden(*sample);
}

// -----------------------------------------------------------------------------
// Existing taskbar XamlRoot access.
// Adapted from the official taskbar-multirow/taskbar-separators pattern.
// This avoids installing a second XAML diagnostics client, keeping the mod
// compatible with Windows 11 Taskbar Styler.
// -----------------------------------------------------------------------------

void* CTaskBand_ITaskListWndSite_vftable = nullptr;
void* CSecondaryTaskBand_ITaskListWndSite_vftable = nullptr;

using CTaskBand_GetTaskbarHost_t = void*(WINAPI*)(void* pThis, void** result);
CTaskBand_GetTaskbarHost_t CTaskBand_GetTaskbarHost_Original = nullptr;

using CSecondaryTaskBand_GetTaskbarHost_t = void*(WINAPI*)(void* pThis,
                                                           void** result);
CSecondaryTaskBand_GetTaskbarHost_t CSecondaryTaskBand_GetTaskbarHost_Original =
    nullptr;

void* TaskbarHost_FrameHeight_Original = nullptr;

using std__Ref_count_base__Decref_t = void(WINAPI*)(void* pThis);
std__Ref_count_base__Decref_t std__Ref_count_base__Decref_Original = nullptr;

// Why the last XamlRoot lookup failed, for the diagnostic trace.
thread_local const wchar_t* g_targetFailure = L"";

struct HostReference {
    void* control;

    ~HostReference() {
        if (control) {
            std__Ref_count_base__Decref_Original(control);
        }
    }
};

std::optional<size_t> TaskbarElementOffset(const BYTE* code) {
    // x64: sub rsp, 28h; add rcx, positive aligned imm8.
    constexpr BYTE prefix[] = {0x48, 0x83, 0xEC, 0x28, 0x48, 0x83, 0xC1};
    if (!code || !std::equal(std::begin(prefix), std::end(prefix), code)) {
        return std::nullopt;
    }
    const BYTE offset = code[std::size(prefix)];
    if (!offset || offset > 0x7F || offset % alignof(void*) != 0) {
        return std::nullopt;
    }
    return offset;
}

XamlRoot XamlRootFromTaskbarHostSharedPtr(void* taskbarHostSharedPtr[2]) {
    HostReference reference{taskbarHostSharedPtr[1]};
    auto offset = TaskbarElementOffset(
        static_cast<const BYTE*>(TaskbarHost_FrameHeight_Original));
    if (!taskbarHostSharedPtr[0] || !reference.control || !offset) {
        g_targetFailure = L"missing host or unknown FrameHeight ABI";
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
    std::array<void*, kTaskBandSearchSlots> slots{};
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
    if (!g_ready.primaryMotion || !CTaskBand_ITaskListWndSite_vftable ||
        !CTaskBand_GetTaskbarHost_Original) {
        g_targetFailure = L"primary symbols missing";
        return nullptr;
    }

    HWND taskSwitchWnd =
        reinterpret_cast<HWND>(GetPropW(taskbarWnd, L"TaskbandHWND"));
    DWORD process = 0;
    if (!taskSwitchWnd || !GetWindowThreadProcessId(taskSwitchWnd, &process) ||
        process != GetCurrentProcessId()) {
        g_targetFailure = L"no TaskbandHWND";
        return nullptr;
    }

    void* taskBand =
        reinterpret_cast<void*>(GetWindowLongPtrW(taskSwitchWnd, 0));
    if (!taskBand) {
        g_targetFailure = L"no task band";
        return nullptr;
    }

    void* site =
        FindTaskListWndSite(taskBand, CTaskBand_ITaskListWndSite_vftable);
    if (!site) {
        g_targetFailure = L"ITaskListWndSite vftable not found";
        return nullptr;
    }

    void* taskbarHostSharedPtr[2]{};
    CTaskBand_GetTaskbarHost_Original(site, taskbarHostSharedPtr);
    if (!taskbarHostSharedPtr[0]) {
        g_targetFailure = L"GetTaskbarHost returned null";
    }
    return XamlRootFromTaskbarHostSharedPtr(taskbarHostSharedPtr);
}

XamlRoot GetSecondaryTaskbarXamlRoot(HWND taskbarWnd) {
    if (!g_ready.secondaryMotion ||
        !CSecondaryTaskBand_ITaskListWndSite_vftable ||
        !CSecondaryTaskBand_GetTaskbarHost_Original) {
        g_targetFailure = L"secondary symbols missing";
        return nullptr;
    }

    HWND taskSwitchWnd =
        FindWindowExW(taskbarWnd, nullptr, L"WorkerW", nullptr);
    DWORD process = 0;
    if (!taskSwitchWnd || !GetWindowThreadProcessId(taskSwitchWnd, &process) ||
        process != GetCurrentProcessId()) {
        g_targetFailure = L"no secondary WorkerW";
        return nullptr;
    }

    void* taskBand =
        reinterpret_cast<void*>(GetWindowLongPtrW(taskSwitchWnd, 0));
    if (!taskBand) {
        g_targetFailure = L"no secondary task band";
        return nullptr;
    }

    void* site = FindTaskListWndSite(
        taskBand, CSecondaryTaskBand_ITaskListWndSite_vftable);
    if (!site) {
        g_targetFailure = L"secondary ITaskListWndSite vftable not found";
        return nullptr;
    }

    void* taskbarHostSharedPtr[2]{};
    CSecondaryTaskBand_GetTaskbarHost_Original(site, taskbarHostSharedPtr);
    return XamlRootFromTaskbarHostSharedPtr(taskbarHostSharedPtr);
}

XamlRoot GetTaskbarXamlRootForWindow(HWND taskbarWnd) {
    WCHAR className[32]{};
    if (!GetClassNameW(taskbarWnd, className, ARRAYSIZE(className))) {
        return nullptr;
    }

    if (_wcsicmp(className, L"Shell_TrayWnd") == 0) {
        return GetPrimaryTaskbarXamlRoot(taskbarWnd);
    }

    if (_wcsicmp(className, L"Shell_SecondaryTrayWnd") == 0) {
        return GetSecondaryTaskbarXamlRoot(taskbarWnd);
    }

    return nullptr;
}

struct MotionTarget {
    UIElement element{nullptr};
    double rasterizationScale = 1.0;

    explicit operator bool() const {
        return element != nullptr;
    }
};

// Must run on the taskbar XAML thread. Never throws.
MotionTarget GetTaskbarMotionTarget(HWND hWnd) {
    try {
        g_targetFailure = L"no XamlRoot from taskbar element";
        auto xamlRoot = GetTaskbarXamlRootForWindow(hWnd);
        if (!xamlRoot) {
            return {};
        }

        auto element = xamlRoot.Content().try_as<UIElement>();
        if (!element) {
            g_targetFailure = L"XamlRoot has no content";
            return {};
        }

        double scale = xamlRoot.RasterizationScale();
        if (!std::isfinite(scale) || scale <= 0.01) {
            scale = static_cast<double>(GetDpiForWindow(hWnd)) / 96.0;
        }
        if (!std::isfinite(scale) || scale <= 0.01) {
            scale = 1.0;
        }

        return MotionTarget{element, scale};
    } catch (winrt::hresult_error const& e) {
        Trace(L"XamlRoot lookup threw 0x%08X %s",
              static_cast<unsigned>(e.code()), e.message().c_str());
        g_targetFailure = L"exception";
    } catch (...) {
        Trace(L"XamlRoot lookup threw");
        g_targetFailure = L"exception";
    }

    return {};
}

// -----------------------------------------------------------------------------
// Animation primitives.
//
// Translation and Opacity of the taskbar XAML root are animated with
// UIElement::StartAnimation. Stopping such an animation leaves the property at
// its current animated value, so the final values are always set explicitly.
// -----------------------------------------------------------------------------

// The compositor of the taskbar XAML thread, taken from a detached element of
// our own so the taskbar tree is never switched to handout-visual mode.
thread_local std::unordered_map<HWND, composition::Compositor> g_compositors;

composition::Compositor GetCompositor(HWND window) {
    const auto generation = Generation(window);
    auto it = g_compositors.find(window);
    if (it != g_compositors.end()) {
        return it->second;
    }
    composition::Compositor compositor{nullptr};
    if (generation && !g_unloading) {
        try {
            compositor = hosting::ElementCompositionPreview::GetElementVisual(
                             winrt::Windows::UI::Xaml::Controls::Border())
                             .Compositor();
            if (generation != Generation(window) || g_unloading) {
                return nullptr;
            }
            g_compositors.emplace(window, compositor);
        } catch (winrt::hresult_error const& e) {
            Trace(L"getting the compositor threw 0x%08X %s",
                  static_cast<unsigned>(e.code()), e.message().c_str());
        } catch (...) {
            Trace(L"getting the compositor threw");
        }
    }
    return compositor;
}

winrt::Windows::Foundation::TimeSpan Milliseconds(int ms) {
    return std::chrono::milliseconds(std::max(ms, 1));
}

composition::CompositionEasingFunction
MakeEasing(composition::Compositor const& compositor,
           CubicBezier const& curve) {
    return compositor.CreateCubicBezierEasingFunction(
        numerics::float2{curve.x1, curve.y1},
        numerics::float2{curve.x2, curve.y2});
}

// -----------------------------------------------------------------------------
// Rendered-value tracking.
//
// Neither the XAML property getters nor "this.StartingValue" report the
// rendered value of a UIElement composition animation (StartingValue reads 0
// for Opacity). To continue smoothly from an interrupted animation, each
// animation segment is recorded and evaluated on the CPU with the same curve.
// -----------------------------------------------------------------------------

float CubicBezierAt(CubicBezier const& c, float x) {
    if (x <= 0.0f) {
        return 0.0f;
    }
    if (x >= 1.0f) {
        return 1.0f;
    }

    auto sample = [](float p1, float p2, float t) {
        const float u = 1.0f - t;
        return 3.0f * u * u * t * p1 + 3.0f * u * t * t * p2 + t * t * t;
    };

    float lo = 0.0f;
    float hi = 1.0f;
    float t = x;
    for (int i = 0; i < 24; i++) {
        t = (lo + hi) / 2.0f;
        if (sample(c.x1, c.x2, t) < x) {
            lo = t;
        } else {
            hi = t;
        }
    }
    return sample(c.y1, c.y2, t);
}

// A keyframe the motion passes through on its way to the end value (the
// Expressive overshoot). `curve` eases the approach to it, and the motion's
// own curve eases the rest.
struct Waypoint {
    float progress;
    numerics::float3 value;
    CubicBezier curve;
};

struct Motion {
    numerics::float3 from{};
    numerics::float3 to{};
    int durationMs = 0;
    CubicBezier curve{};
    std::optional<Waypoint> waypoint;

    numerics::float3 At(float progress) const {
        if (waypoint && progress < waypoint->progress) {
            return from + (waypoint->value - from) *
                              CubicBezierAt(waypoint->curve,
                                            progress / waypoint->progress);
        }
        const numerics::float3 start = waypoint ? waypoint->value : from;
        const float local = waypoint ? (progress - waypoint->progress) /
                                           (1.0f - waypoint->progress)
                                     : progress;
        return start + (to - start) * CubicBezierAt(curve, local);
    }
};

struct Segment {
    Motion motion;
    ULONGLONG startTick = 0;

    numerics::float3 At(ULONGLONG now) const {
        if (motion.durationMs <= 0 || now >= startTick + motion.durationMs) {
            return motion.to;
        }
        return motion.At(static_cast<float>(now - startTick) /
                         motion.durationMs);
    }
};

// The translation segment currently rendered for each taskbar.
thread_local std::unordered_map<HWND, Segment> g_rendered;

numerics::float3 RenderedTranslation(HWND hWnd) {
    auto it = g_rendered.find(hWnd);
    return it == g_rendered.end() ? numerics::float3{}
                                  : it->second.At(GetTickCount64());
}

void RecordSegment(HWND hWnd, Motion const& motion) {
    g_rendered[hWnd] = Segment{motion, GetTickCount64()};
}

// Animates Translation along `motion`. Returns null on failure.
composition::CompositionAnimation
AnimateTranslation(HWND hWnd, UIElement const& element, Motion const& motion) {
    const numerics::float3& from = motion.from;
    try {
        auto compositor = GetCompositor(hWnd);
        if (!compositor) {
            return nullptr;
        }

        auto animation = compositor.CreateVector3KeyFrameAnimation();
        animation.Target(L"Translation");
        animation.InsertKeyFrame(0.0f, from);
        if (motion.waypoint) {
            animation.InsertKeyFrame(
                motion.waypoint->progress, motion.waypoint->value,
                MakeEasing(compositor, motion.waypoint->curve));
        }
        animation.InsertKeyFrame(1.0f, motion.to,
                                 MakeEasing(compositor, motion.curve));
        animation.Duration(Milliseconds(motion.durationMs));

        // An idle XAML tree doesn't render a frame, so an animation started
        // while nothing else changes (like at the start of a hide) would never
        // be committed. Nudging the base Translation, which the animation
        // overrides anyway, forces that frame. (Opacity can't be used: any
        // value below 1 makes the taskbar root invisible.)
        element.Translation({from.x, from.y + 0.01f, from.z});

        element.StartAnimation(animation);
        return animation;
    } catch (winrt::hresult_error const& e) {
        Trace(L"Translation animation threw 0x%08X %s",
              static_cast<unsigned>(e.code()), e.message().c_str());
    } catch (...) {
        Trace(L"Translation animation threw");
    }

    return nullptr;
}

// Switches the content opacity. Only called while the content is off screen:
// Opacity animations on the taskbar XAML root jump to their final value.
void SetContentOpacity(UIElement const& element, bool visible) {
    if (!element) {
        return;
    }

    try {
        const bool opaque = MotionPolicy::ContentVisible(
            visible, g_settings.fadeHidden, g_unloading.load());
        element.Opacity(opaque ? 1.0 : 0.0);
    } catch (...) {
        Trace(L"setting opacity threw");
    }
}

void StopAnimation(UIElement const& element,
                   composition::CompositionAnimation const& animation) {
    if (!element || !animation) {
        return;
    }

    try {
        element.StopAnimation(animation);
    } catch (...) {
    }
}

// -----------------------------------------------------------------------------
// Expressive scale pop.
//
// Scaling the whole root would push the system tray at the far edge off
// screen, so each top-level part (the dock and the system tray) grows around
// its own center.
// -----------------------------------------------------------------------------

struct ScaleAnimation {
    winrt::weak_ref<UIElement> element;
    composition::CompositionAnimation animation{nullptr};
};

thread_local std::unordered_map<HWND, std::vector<ScaleAnimation>>
    g_scaleAnimations;

// The system tray's visual is driven by Windows (handout visual), which rules
// out the UIElement Scale; it pops through a RenderTransform instead.
using winrt::Windows::UI::Xaml::Media::CompositeTransform;
namespace animation = winrt::Windows::UI::Xaml::Media::Animation;

thread_local std::unordered_map<HWND, animation::Storyboard> g_trayPops;

// The Floating Dock Helpers mod moves the tray with the same transform
// (TranslateX), so it is shared: each mod only touches its own properties and
// leaves the transform attached when it unloads.
CompositeTransform PartTransform(FrameworkElement const& part) {
    if (auto current = part.RenderTransform().try_as<CompositeTransform>()) {
        return current;
    }
    CompositeTransform transform;
    part.RenderTransform(transform);
    return transform;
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

void StopTrayPop(HWND hWnd) {
    auto it = g_trayPops.find(hWnd);
    if (it == g_trayPops.end()) {
        return;
    }
    auto storyboard = std::move(it->second);
    g_trayPops.erase(it);
    try {
        storyboard.Stop();
    } catch (...) {
    }
}

void StopScalePop(HWND hWnd) {
    StopTrayPop(hWnd);

    auto it = g_scaleAnimations.find(hWnd);
    if (it == g_scaleAnimations.end()) {
        return;
    }

    auto animations = std::move(it->second);
    g_scaleAnimations.erase(it);
    for (auto& scale : animations) {
        try {
            if (auto element = scale.element.get()) {
                StopAnimation(element, scale.animation);
                element.Scale({1.0f, 1.0f, 1.0f});
            }
        } catch (...) {
        }
    }
}

struct ScaleParts {
    FrameworkElement dock{nullptr};
    FrameworkElement rootGrid{nullptr};
    bool nestedTray = false;
    FrameworkElement background{nullptr};
    FrameworkElement tray{nullptr};
    FrameworkElement trayGrid{nullptr};
};

bool FindScaleParts(DependencyObject const& node,
                    ScaleParts& parts,
                    int depth,
                    int& budget,
                    bool insideDock,
                    bool insideTray) {
    using Media::VisualTreeHelper;
    constexpr int kMaxDepth = 24;
    if (--budget < 0 || depth > kMaxDepth) {
        return false;
    }
    if (auto element = node.try_as<FrameworkElement>()) {
        auto type = winrt::get_class_name(element);
        if (type == L"Taskbar.TaskbarFrame") {
            if (parts.dock || insideTray) {
                return false;
            }
            parts.dock = element;
            insideDock = true;
        } else if (type == L"SystemTray.SystemTrayFrame") {
            if (parts.tray) {
                return false;
            }
            parts.nestedTray = insideDock;
            parts.tray = element;
            insideTray = true;
        } else if (insideDock && !insideTray && element.Name() == L"RootGrid" &&
                   Media::VisualTreeHelper::GetParent(node) == parts.dock) {
            if (parts.rootGrid) {
                return false;
            }
            parts.rootGrid = element;
        } else if (insideTray && element.Name() == L"SystemTrayFrameGrid") {
            if (parts.trayGrid) {
                return false;
            }
            parts.trayGrid = element;
            return true;
        } else if (insideDock && !insideTray &&
                   type == L"Taskbar.TaskbarBackground" &&
                   element.Name() == L"BackgroundControl") {
            if (parts.background ||
                VisualTreeHelper::GetChildrenCount(node) != 1) {
                return false;
            }
            parts.background =
                VisualTreeHelper::GetChild(node, 0).try_as<FrameworkElement>();
            return !!parts.background;
        }
    }
    int count = VisualTreeHelper::GetChildrenCount(node);
    for (int index = 0; index < count; ++index) {
        if (!FindScaleParts(VisualTreeHelper::GetChild(node, index), parts,
                            depth + 1, budget, insideDock, insideTray)) {
            return false;
        }
    }
    return true;
}

// Impulse response of a spring with SwiftUI's duration/bounce
// parameterization: stiffness = (2π/duration)², damping ratio = 1 - bounce.
double SpringImpulse(double t, double durationSeconds, double bounce) {
    const double omega = 2.0 * 3.14159265358979323846 / durationSeconds;
    const double zeta = 1.0 - bounce;
    if (zeta >= 0.999) {
        return t * std::exp(-omega * t);
    }
    const double omegaD = omega * std::sqrt(1.0 - zeta * zeta);
    return std::exp(-zeta * omega * t) * std::sin(omegaD * t) / omegaD;
}

// Starts the pop and returns its duration in ms (0 if nothing started).
int StartScalePop(HWND hWnd, UIElement const& root) {
    const UINT_PTR generation = Generation(hWnd);
    StopScalePop(hWnd);

    const double amplitude = g_settings.scaleBouncePercent / 100.0;
    auto compositor = GetCompositor(hWnd);
    if (!compositor || amplitude <= 0.0) {
        return 0;
    }

    ScaleParts parts;
    try {
        constexpr int kMaxScaleNodes = 2048;
        int budget = kMaxScaleNodes;
        if (!FindScaleParts(root, parts, 0, budget, false, false)) {
            return 0;
        }
        // The sibling layout can pop the entire dock including its icons.
        // On 26H2 that would also scale the tray a second time.
        if (!parts.nestedTray && parts.rootGrid) {
            parts.background = parts.rootGrid;
        }
        if (!parts.background && (!parts.tray || !parts.trayGrid)) {
            return 0;
        }
    } catch (...) {
        return 0;
    }

    // End the pop once the impulse stays within 2% of its peak.
    const double springDuration = g_settings.scalePopDurationMs / 1000.0;
    const double bounce = g_settings.scalePopBounceX100 / 100.0;
    double peakValue = 0.0;
    int durationMs = 0;
    for (int ms = 0; ms <= kMaxSpringDurationMs; ms += kSpringSampleStepMs) {
        peakValue = std::max(
            peakValue, SpringImpulse(ms / 1000.0, springDuration, bounce));
    }
    for (int ms = 0; ms <= kMaxSpringDurationMs; ms += kSpringSampleStepMs) {
        if (std::abs(SpringImpulse(ms / 1000.0, springDuration, bounce)) >
            peakValue * 0.02) {
            durationMs = ms;
        }
    }
    durationMs = std::clamp(durationMs + kSpringSampleStepMs,
                            kMinSpringDurationMs, kMaxSpringDurationMs);
    if (peakValue <= 0.0) {
        return 0;
    }

    // Use the same timeline for Composition and XAML. The duration scan
    // samples more densely, so normalize to the peak of the actual keyframes.
    struct PopFrame {
        int ms = 0;
        double spring = 0.0;
    };

    std::array<PopFrame, kScalePopKeyframes + 1> frames{};
    frames.back().ms = durationMs;
    double sampledPeak = 0.0;
    for (int k = 1; k < kScalePopKeyframes; k++) {
        auto& frame = frames[k];
        frame.ms = durationMs * k / kScalePopKeyframes;
        frame.spring = SpringImpulse(frame.ms / 1000.0, springDuration, bounce);
        sampledPeak = std::max(sampledPeak, frame.spring);
    }
    if (sampledPeak <= 0.0) {
        return 0;
    }
    for (auto& frame : frames) {
        frame.spring /= sampledPeak;
    }

    // Measure the dock first. A tray without a usable dock uses its own height.
    double referenceHeight = 0.0;
    bool dockStarted = false;
    bool trayStarted = false;
    for (bool isTray : {false, true}) {
        try {
            if (generation != Generation(hWnd) || g_unloading) {
                return 0;
            }
            auto part = isTray ? parts.trayGrid : parts.background;
            if (!part || (isTray && !parts.tray)) {
                continue;
            }
            const double width = part.ActualWidth();
            const double height = part.ActualHeight();
            if (!std::isfinite(width) || !std::isfinite(height) ||
                width <= 0.0 || height <= 0.0) {
                continue;
            }
            if (!isTray) {
                referenceHeight = height;
            }
            const auto delta = MotionPolicy::BalancedPopAmplitude(
                width, height, referenceHeight > 0.0 ? referenceHeight : height,
                amplitude);
            if (delta.x == 0.0f && delta.y == 0.0f) {
                continue;
            }

            if (isTray) {
                const Thickness border = PanelBorder(part);
                const auto offset =
                    part.TransformToVisual(parts.tray).TransformPoint({0, 0});
                if (!std::isfinite(offset.X) || !std::isfinite(offset.Y) ||
                    !std::isfinite(border.Left + border.Right) ||
                    !std::isfinite(border.Top + border.Bottom) ||
                    width <= border.Left + border.Right ||
                    height <= border.Top + border.Bottom) {
                    continue;
                }
                auto transform = PartTransform(parts.tray);
                transform.CenterX(offset.X + border.Left +
                                  (width - border.Left - border.Right) / 2);
                transform.CenterY(offset.Y + border.Top +
                                  (height - border.Top - border.Bottom) / 2);

                animation::Storyboard storyboard;
                for (bool horizontal : {true, false}) {
                    const auto property = horizontal ? L"ScaleX" : L"ScaleY";
                    const float axis = horizontal ? delta.x : delta.y;
                    animation::DoubleAnimationUsingKeyFrames keyframes;
                    for (const auto& sample : frames) {
                        animation::LinearDoubleKeyFrame frame;
                        frame.Value(1.0 + axis * sample.spring);
                        frame.KeyTime(animation::KeyTimeHelper::FromTimeSpan(
                            std::chrono::milliseconds(sample.ms)));
                        keyframes.KeyFrames().Append(frame);
                    }
                    animation::Storyboard::SetTarget(keyframes, transform);
                    animation::Storyboard::SetTargetProperty(keyframes,
                                                             property);
                    storyboard.Children().Append(keyframes);
                }
                storyboard.Begin();
                if (generation != Generation(hWnd) || g_unloading) {
                    storyboard.Stop();
                    return 0;
                }
                g_trayPops.insert_or_assign(hWnd, storyboard);
                trayStarted = true;

                Trace(L"scale pop on tray %.2fx%.2f, X=%.4f%% Y=%.4f%%, %dms",
                      width, height, delta.x * 100.0, delta.y * 100.0,
                      durationMs);
                continue;
            }

            const numerics::float3 center{static_cast<float>(width / 2),
                                          static_cast<float>(height / 2), 0.0f};

            auto animation = compositor.CreateVector3KeyFrameAnimation();
            auto linear = compositor.CreateLinearEasingFunction();
            for (const auto& sample : frames) {
                const float progress =
                    static_cast<float>(sample.ms) / durationMs;
                const float sx =
                    static_cast<float>(1.0 + delta.x * sample.spring);
                const float sy =
                    static_cast<float>(1.0 + delta.y * sample.spring);
                animation.InsertKeyFrame(progress, {sx, sy, 1.0f}, linear);
            }
            animation.Duration(Milliseconds(durationMs));

            part.CenterPoint(center);
            animation.Target(L"Scale");
            part.StartAnimation(animation);
            if (generation != Generation(hWnd) || g_unloading) {
                StopAnimation(part, animation);
                part.Scale({1.0f, 1.0f, 1.0f});
                return 0;
            }
            g_scaleAnimations[hWnd].push_back(
                {winrt::make_weak<UIElement>(part), animation});
            dockStarted = true;

            Trace(L"scale pop on dock %.2fx%.2f, X=%.4f%% Y=%.4f%%, %dms",
                  width, height, delta.x * 100.0, delta.y * 100.0, durationMs);
        } catch (winrt::hresult_error const& e) {
            Trace(L"scale pop skipped a part: 0x%08X %s",
                  static_cast<unsigned>(e.code()), e.message().c_str());
        } catch (...) {
            Trace(L"scale pop skipped a part");
        }
    }

    return dockStarted || trayStarted ? durationMs : 0;
}

// Places the content at its resting state: untranslated, and opaque unless
// hidden with fading enabled.
void SetRestingState(HWND hWnd, UIElement const& element, bool visible) {
    const UINT_PTR generation = Generation(hWnd);
    g_rendered.erase(hWnd);
    StopScalePop(hWnd);

    if (!element) {
        return;
    }

    try {
        element.Translation({0.0f, 0.0f, 0.0f});
        if (generation == Generation(hWnd) && (generation || visible)) {
            SetContentOpacity(element, visible);
        }
    } catch (winrt::hresult_error const& e) {
        Trace(L"setting resting state threw 0x%08X %s",
              static_cast<unsigned>(e.code()), e.message().c_str());
    } catch (...) {
        Trace(L"setting resting state threw");
    }
}

// -----------------------------------------------------------------------------
// TrayUI::SlideWindow handoff.
//
// Reveal moves the HWND first and settles on a timer. Hide keeps the HWND
// visible while pumping messages and commits the hidden rect synchronously.
// A pending HideCommit has no timer and can be reversed or cancelled.
// -----------------------------------------------------------------------------

using TrayUI_SlideWindow_t = void(WINAPI*)(void* pThis,
                                           HWND hWnd,
                                           const RECT* rect,
                                           HMONITOR monitor,
                                           bool show,
                                           bool animate);
TrayUI_SlideWindow_t TrayUI_SlideWindow_Original = nullptr;

enum class PendingKind {
    RevealSettle,
    HideCommit,
};

struct PendingAnimation {
    PendingKind kind;
    UINT_PTR timerId = 0;
    HWND hWnd = nullptr;
    winrt::weak_ref<UIElement> element;
    composition::CompositionAnimation translation{nullptr};
    UINT_PTR generation = 0;
};

thread_local std::unordered_map<HWND, PendingAnimation> g_pendingAnimations;

// Set while Hide pumps messages inside SlideWindow. This is thread-local
// because taskbar windows can have separate UI threads.
struct SyncHideState {
    bool active = false;
    bool revealRequested = false;
    HWND hWnd = nullptr;
    UINT_PTR generation = 0;
    RECT revealRect{};
    HMONITOR revealMonitor = nullptr;
};

thread_local SyncHideState g_syncHide;

struct SyncHideGuard {
    explicit SyncHideGuard(HWND hWnd) {
        g_syncHide = {};
        g_syncHide.active = true;
        g_syncHide.hWnd = hWnd;
        g_syncHide.generation = Generation(hWnd);
        // When Motion is the outer hook, Helpers sees the native hide only
        // after this message pump. Keep its poll from clipping a reversal.
        if (!SetPropW(hWnd, kHideAnimatingProperty,
                      reinterpret_cast<HANDLE>(1))) {
            Trace(L"hide marker unavailable (%lu)", GetLastError());
        }
    }

    SyncHideGuard(SyncHideGuard const&) = delete;
    SyncHideGuard& operator=(SyncHideGuard const&) = delete;

    ~SyncHideGuard() {
        Release();
    }

    SyncHideState Release() {
        SyncHideState state = g_syncHide;
        g_syncHide = {};
        if (state.active && state.generation == Generation(state.hWnd)) {
            RemovePropW(state.hWnd, kHideAnimatingProperty);
        }
        return state;
    }
};

enum class SyncHideWaitResult {
    Complete,
    RevealRequested,
    QuitRequested,
    Unloading,
    WaitFailed,
};

// Keeps the taskbar UI thread responsive while the composition animation runs.
// WM_QUIT is reposted before returning so the enclosing message loop still sees
// it; the caller then commits the native hide handoff immediately.
SyncHideWaitResult WaitForHideAnimation(ULONGLONG start, int durationMs) {
    const ULONGLONG deadline = start + durationMs;
    MSG msg{};

    for (;;) {
        if (g_unloading.load(std::memory_order_acquire)) {
            return SyncHideWaitResult::Unloading;
        }
        if (g_syncHide.revealRequested) {
            return SyncHideWaitResult::RevealRequested;
        }

        const ULONGLONG now = GetTickCount64();
        if (now >= deadline) {
            return SyncHideWaitResult::Complete;
        }

        const ULONGLONG waitMs = deadline - now;
        const DWORD waitResult =
            MsgWaitForMultipleObjectsEx(0, nullptr, static_cast<DWORD>(waitMs),
                                        QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (waitResult == WAIT_FAILED) {
            Trace(L"hide message wait failed: %lu", GetLastError());
            return SyncHideWaitResult::WaitFailed;
        }

        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                PostQuitMessage(static_cast<int>(msg.wParam));
                return SyncHideWaitResult::QuitRequested;
            }

            TranslateMessage(&msg);
            DispatchMessageW(&msg);

            if (g_unloading.load(std::memory_order_acquire)) {
                return SyncHideWaitResult::Unloading;
            }
            if (g_syncHide.revealRequested) {
                return SyncHideWaitResult::RevealRequested;
            }
            if (GetTickCount64() >= deadline) {
                return SyncHideWaitResult::Complete;
            }
        }
    }
}

std::optional<PendingKind> PendingKindFor(HWND hWnd) {
    auto it = g_pendingAnimations.find(hWnd);
    if (it == g_pendingAnimations.end()) {
        return std::nullopt;
    }
    return it->second.kind;
}

// A window generation can contain several nested slides. Never let the
// outer call settle, stop or clear a newer slide on the same HWND.
thread_local std::unordered_map<HWND, UINT_PTR> g_slideIds;

bool CurrentSlide(HWND window, UINT_PTR generation, UINT_PTR slideId) {
    auto it = g_slideIds.find(window);
    return generation && generation == Generation(window) &&
           it != g_slideIds.end() && it->second == slideId;
}

void StopTranslation(UIElement const& element,
                     composition::CompositionAnimation const& animation,
                     numerics::float3 base) {
    try {
        element.Translation(base);
        StopAnimation(element, animation);
    } catch (...) {
        Trace(L"animation target detached");
    }
}

void CancelPendingAnimation(HWND window, numerics::float3 base = {}) {
    auto it = g_pendingAnimations.find(window);
    if (it == g_pendingAnimations.end()) {
        return;
    }
    PendingAnimation pending = std::move(it->second);
    g_pendingAnimations.erase(it);
    if (pending.timerId) {
        KillTimer(window, pending.timerId);
    }

    // Stopping exposes the base translation, which was nudged off screen
    // to start the animation. On reversal use the sampled position instead.
    try {
        if (auto element = pending.element.get()) {
            StopTranslation(element, pending.translation, base);
        }
    } catch (...) {
        Trace(L"animation target no longer available");
    }
}

UINT_PTR BeginSlide(HWND window, numerics::float3 base) {
    const UINT_PTR slideId = NextId();
    g_slideIds[window] = slideId;
    RemovePropW(window, kRevealAnimatingProperty);
    CancelPendingAnimation(window, base);
    return slideId;
}

void FinishReveal(HWND window, UINT_PTR slideId) {
    auto it = g_pendingAnimations.find(window);
    if (it == g_pendingAnimations.end() ||
        it->second.kind != PendingKind::RevealSettle ||
        !CurrentSlide(window, it->second.generation, slideId)) {
        return;
    }
    const auto generation = it->second.generation;
    auto element = it->second.element;
    CancelPendingAnimation(window);
    if (!CurrentSlide(window, generation, slideId)) {
        return;
    }
    try {
        SetRestingState(window, element.get(), true);
    } catch (...) {
        Trace(L"reveal target no longer available");
    }
    if (!CurrentSlide(window, generation, slideId)) {
        return;
    }
    RemovePropW(window, kRevealAnimatingProperty);
    if (!g_unloading) {
        static const UINT settled =
            RegisterWindowMessageW(L"FloatingDock.RevealSettled.v1");
        if (!settled ||
            !PostMessageW(GetTaskbarDispatchWindow(window), settled, 0, 0)) {
            Trace(L"reveal settle notification failed (%lu)", GetLastError());
        }
    }
}

bool AnimationTimerProc(HWND window, UINT_PTR idEvent) {
    auto it = g_pendingAnimations.find(window);
    if (it == g_pendingAnimations.end() || it->second.timerId != idEvent ||
        it->second.generation != Generation(window)) {
        return false;
    }
    auto slide = g_slideIds.find(window);
    if (slide == g_slideIds.end()) {
        return false;
    }
    FinishReveal(window, slide->second);
    return true;
}

void SlideNative(void* pThis,
                 HWND hWnd,
                 const RECT* rect,
                 HMONITOR monitor,
                 bool show,
                 bool animate,
                 UIElement const& element) {
    const UINT_PTR generation = Generation(hWnd);
    const UINT_PTR slideId = BeginSlide(hWnd, {});
    if (!CurrentSlide(hWnd, generation, slideId)) {
        return;
    }
    TrayUI_SlideWindow_Original(pThis, hWnd, rect, monitor, show, animate);
    if (CurrentSlide(hWnd, generation, slideId)) {
        SetRestingState(hWnd, element, show);
    }
}

void Reveal(void* pThis,
            HWND hWnd,
            const RECT* rect,
            HMONITOR monitor,
            RECT const& currentRect,
            MotionTarget const& target) {
    const UINT_PTR generation = Generation(hWnd);
    UIElement const& element = target.element;
    const auto pendingKind = PendingKindFor(hWnd);

    // A reveal is already running towards this rect. Windows calls
    // SlideWindow again in some cases, restarting would make the taskbar jump.
    if (pendingKind == PendingKind::RevealSettle &&
        EqualRect(&currentRect, rect)) {
        TrayUI_SlideWindow_Original(pThis, hWnd, rect, monitor, true, false);
        return;
    }

    // Reversing an in-flight hide: the HWND is still at its visible rect,
    // continue from the currently rendered values.
    const bool fromRendered = pendingKind == PendingKind::RevealSettle ||
                              pendingKind == PendingKind::HideCommit;

    numerics::float3 from = RenderedTranslation(hWnd);
    if (!fromRendered) {
        from = numerics::float3{
            static_cast<float>((double(currentRect.left) - rect->left) /
                               target.rasterizationScale),
            static_cast<float>((double(currentRect.top) - rect->top) /
                               target.rasterizationScale),
            0.0f,
        };
    }

    const UINT_PTR slideId = BeginSlide(hWnd, from);
    if (!CurrentSlide(hWnd, generation, slideId)) {
        return;
    }

    Motion motion{from,
                  {0.0f, 0.0f, 0.0f},
                  g_settings.revealDurationMs,
                  kRevealCurve,
                  std::nullopt};

    const float travel = numerics::length(from);
    if (g_settings.profile == MotionProfile::Expressive &&
        g_settings.expressiveOvershoot > 0 && travel >= 1.0f) {
        // Travel past the resting position by the overshoot, then settle.
        const numerics::float3 direction = -from / travel;
        motion.durationMs = g_settings.revealDurationMs * 3 / 2;
        motion.curve = kSettleCurve;
        motion.waypoint = Waypoint{
            kOvershootAt,
            direction * static_cast<float>(g_settings.expressiveOvershoot),
            kRevealCurve,
        };
    }

    auto translation = AnimateTranslation(hWnd, element, motion);
    if (!CurrentSlide(hWnd, generation, slideId)) {
        // A nested slide owns the same Translation property. Only detach
        // here if the window was torn down during StartAnimation.
        if (!Generation(hWnd)) {
            StopTranslation(element, translation, {});
        }
        return;
    }
    if (!translation) {
        SlideNative(pThis, hWnd, rect, monitor, true, true, element);
        return;
    }
    RecordSegment(hWnd, motion);
    g_pendingAnimations[hWnd] = PendingAnimation{
        PendingKind::RevealSettle, 0,           hWnd,
        winrt::make_weak(element), translation, generation,
    };
    // Publish before the native handoff. It can pump messages, including a
    // hide that completes synchronously and leaves no pending entry behind.
    if (!g_unloading && !SetPropW(hWnd, kRevealAnimatingProperty,
                                  reinterpret_cast<HANDLE>(1))) {
        Trace(L"reveal marker unavailable (%lu)", GetLastError());
    }

    int durationMs = motion.durationMs;

    // Expressive scale: the slide lands exactly, and the dock pops as it
    // arrives, carrying on after the slide has ended.
    if (g_settings.profile == MotionProfile::ExpressiveScale) {
        durationMs = std::max(durationMs, StartScalePop(hWnd, element));
    }

    // The opacity change and the translation are committed in the same XAML
    // frame, so the content either stays transparent or starts at the hidden
    // offset, whichever frame the HWND move below is composed in.
    if (!CurrentSlide(hWnd, generation, slideId)) {
        return;
    }
    SetContentOpacity(element, true);
    if (!CurrentSlide(hWnd, generation, slideId)) {
        return;
    }

    TrayUI_SlideWindow_Original(pThis, hWnd, rect, monitor, true, false);
    if (!CurrentSlide(hWnd, generation, slideId)) {
        return;
    }

    const int delay = durationMs + kRevealSettlePaddingMs;
    UINT_PTR timer = 0;
    if (!g_unloading) {
        timer = SetTimer(hWnd, NextId(), static_cast<UINT>(delay), nullptr);
    }
    auto it = g_pendingAnimations.find(hWnd);
    if (!CurrentSlide(hWnd, generation, slideId)) {
        if (timer) {
            KillTimer(hWnd, timer);
        }
        return;
    }
    if (it == g_pendingAnimations.end()) {
        if (timer) {
            KillTimer(hWnd, timer);
        }
        RemovePropW(hWnd, kRevealAnimatingProperty);
        return;
    }
    if (timer && !g_unloading) {
        it->second.timerId = timer;
    } else {
        if (timer) {
            KillTimer(hWnd, timer);
        }
        // No callback will arrive. Land now and release the clip hold.
        FinishReveal(hWnd, slideId);
    }

    Trace(L"reveal %dms from=(%.1f,%.1f)%s", durationMs, from.x, from.y,
          fromRendered ? L" (reversed)" : L"");
}

void Hide(void* pThis,
          HWND hWnd,
          const RECT* rect,
          HMONITOR monitor,
          RECT const& currentRect,
          MotionTarget const& target) {
    const UINT_PTR generation = Generation(hWnd);
    UIElement const& element = target.element;
    if (EqualRect(&currentRect, rect)) {
        SlideNative(pThis, hWnd, rect, monitor, false, false, element);
        return;
    }

    // Continue from the rendered values (reversing a reveal, or a repeated
    // hide call).
    const numerics::float3 from = RenderedTranslation(hWnd);
    const UINT_PTR slideId = BeginSlide(hWnd, from);
    if (!CurrentSlide(hWnd, generation, slideId)) {
        return;
    }
    StopScalePop(hWnd);
    if (!CurrentSlide(hWnd, generation, slideId)) {
        return;
    }

    const numerics::float3 hiddenOffset{
        static_cast<float>((double(rect->left) - currentRect.left) /
                           target.rasterizationScale),
        static_cast<float>((double(rect->top) - currentRect.top) /
                           target.rasterizationScale),
        0.0f,
    };

    const int durationMs = g_settings.hideDurationMs;

    const Motion motion{from, hiddenOffset, durationMs, kHideCurve,
                        std::nullopt};
    auto translation = AnimateTranslation(hWnd, element, motion);
    if (!CurrentSlide(hWnd, generation, slideId)) {
        // A nested slide owns the same Translation property. Only detach
        // here if the window was torn down during StartAnimation.
        if (!Generation(hWnd)) {
            StopTranslation(element, translation, {});
        }
        return;
    }
    if (!translation) {
        SlideNative(pThis, hWnd, rect, monitor, false, true, element);
        return;
    }
    RecordSegment(hWnd, motion);

    // Like the native slide, finish the hide before returning: Explorer treats
    // the taskbar as hidden once SlideWindow returns, and the content vanished
    // mid-animation when this returned early. The animation itself runs in
    // the compositor, independent of this thread; keep pumping messages until
    // the full duration has elapsed so XAML and Explorer stay responsive.
    const ULONGLONG start = GetTickCount64();
    if (!CurrentSlide(hWnd, generation, slideId)) {
        return;
    }
    g_pendingAnimations[hWnd] = PendingAnimation{
        PendingKind::HideCommit,   0,           hWnd,
        winrt::make_weak(element), translation, generation,
    };
    SyncHideGuard syncHide(hWnd);
    // The animation already nudges Translation to request a frame. Avoid
    // subscribing a stack-capturing Rendering delegate across a nested pump.
    auto waitResult = WaitForHideAnimation(start, durationMs);
    {
        if (!CurrentSlide(hWnd, generation, slideId)) {
            return;
        }

        if (waitResult == SyncHideWaitResult::RevealRequested &&
            !g_unloading.load(std::memory_order_acquire)) {
            SyncHideState deferredReveal = syncHide.Release();
            // The pointer came back while the hide was being committed. The
            // HWND never moved; reveal from the rendered translation.
            Trace(L"hide reversed during commit");

            RECT revealCurrentRect{};
            if (!GetWindowRect(hWnd, &revealCurrentRect)) {
                revealCurrentRect = currentRect;
            }
            const RECT& revealRect = deferredReveal.revealRequested
                                         ? deferredReveal.revealRect
                                         : currentRect;
            Reveal(pThis, hWnd,
                   &revealRect,
                   deferredReveal.revealRequested ? deferredReveal.revealMonitor
                                                  : monitor,
                   revealCurrentRect, target);
            return;
        }
    }

    if (waitResult != SyncHideWaitResult::Complete) {
        Trace(L"hide wait interrupted (%d); committing the native handoff",
              static_cast<int>(waitResult));
    }

    // The content is at the hidden offset, where only the thin strip is on
    // screen. Hide it and reset the translation in the same XAML frame, then
    // move the HWND to Windows' hidden rect.
    CancelPendingAnimation(hWnd, hiddenOffset);
    if (!CurrentSlide(hWnd, generation, slideId)) {
        return;
    }
    SetRestingState(hWnd, element, g_unloading.load());
    if (!CurrentSlide(hWnd, generation, slideId)) {
        return;
    }
    TrayUI_SlideWindow_Original(pThis, hWnd, rect, monitor, false, false);

    // A reveal received while the native handoff ran is started from the new
    // hidden HWND position. Earlier requests were handled before committing.
    SyncHideState deferredReveal = syncHide.Release();
    if (deferredReveal.revealRequested && generation == Generation(hWnd) &&
        !g_unloading.load()) {
        RECT revealCurrentRect{};
        if (!GetWindowRect(hWnd, &revealCurrentRect)) {
            revealCurrentRect = *rect;
        }
        Reveal(pThis, hWnd,
               &deferredReveal.revealRect,
               deferredReveal.revealMonitor ? deferredReveal.revealMonitor
                                            : monitor,
               revealCurrentRect, target);
        return;
    }

    Trace(L"hide %dms from=(%.1f,%.1f), committed after %dms", durationMs,
          from.x, from.y, static_cast<int>(GetTickCount64() - start));
}

// -----------------------------------------------------------------------------
// Whole-edge reveal.
// With Taskbar Styler's click-through option the taskbar window region only
// covers the dock and the system tray, so the hidden strip beside them passes
// the mouse to the window below and Windows never notices it. While the taskbar
// is hidden, poll the cursor and start Windows' own unhide path when it reaches
// the bottom edge outside the region.
// -----------------------------------------------------------------------------

constexpr UINT kEdgePollMs = 40;

using TrayUI_Unhide_t = void(WINAPI*)(void* pThis, int flags, int request);
TrayUI_Unhide_t TrayUI_Unhide_Original = nullptr;

using TrayUI_WndProc_t = LRESULT(WINAPI*)(void* pThis,
                                          HWND hWnd,
                                          UINT message,
                                          WPARAM wParam,
                                          LPARAM lParam,
                                          bool* handled);
TrayUI_WndProc_t TrayUI_WndProc_Original = nullptr;

using TrayUI__Hide_t = void(WINAPI*)(void* pThis);
TrayUI__Hide_t TrayUI__Hide_Original = nullptr;

// The primary taskbar's TrayUI interface that Unhide expects. WndProc and
// SlideWindow receive the same object through neighboring interfaces (on 26200
// WndProc's is 8 bytes before Unhide's), so the right one is found by looking
// for Unhide itself in the vtables around the pointer they receive. Only
// touched on the taskbar UI thread.
struct PrimaryTray {
    void* unhideThis = nullptr;
    HWND window = nullptr;
    DWORD thread = 0;
    UINT_PTR revision = 0;
    void* wndProcThis = nullptr;
    void* failedLookup = nullptr;
};

thread_local PrimaryTray g_primary;
std::atomic<UINT> g_panelSessionClosedMessage{0};
thread_local void* g_lastPrimaryHideThis = nullptr;
thread_local void* g_lastPrimaryHideTrayUi = nullptr;
thread_local UINT_PTR g_lastPrimaryHideEpoch = 0;
thread_local UINT_PTR g_lastCompletedPanelEpoch = 0;

struct PendingPanelResume {
    HWND taskbar = nullptr;
    UINT_PTR timerId = 0;
    UINT_PTR epoch = 0;
    UINT_PTR trayUiRevision = 0;
    void* trayUi = nullptr;
    void* hideThis = nullptr;
};

// Accessed only by the primary taskbar UI thread. The close message and the
// window timer both arrive on that thread.
thread_local PendingPanelResume g_pendingPanelResume;
thread_local HWND g_edgeTaskbar = nullptr;
thread_local UINT_PTR g_edgePollTimer = 0;
// Set once the unhide was requested for the current visit to the edge.
thread_local bool g_edgeRequested = false;

// Remove hooks and subclasses before draining nested UI callback frames.
std::atomic<unsigned> g_uiCallbacks{0};

struct UiCallback {
    UiCallback() {
        ++g_uiCallbacks;
    }

    ~UiCallback() {
        --g_uiCallbacks;
    }
};

using MotionPolicy::EdgeMode;

struct EdgeWatch {
    EdgeMode mode = EdgeMode::Poll;
    UINT_PTR request = 0;
    UINT_PTR recoveryTimer = 0;
    HWINEVENTHOOK foreground = nullptr;
    HWINEVENTHOOK desktop = nullptr;
    HWINEVENTHOOK shown = nullptr;
    HPOWERNOTIFY power = nullptr;
    bool displayOff = false;
    bool inactiveDesktop = false;
    bool verifying = false;
    DWORD lastInput = 0;
    ULONGLONG since = 0;
    ULONGLONG guardTicks = 0;
    ULONGLONG rejected = 0;
};

thread_local EdgeWatch g_edgeWatch;

void InvalidateEdge(HWND taskbar);

bool CurrentEdgeRequest(HWND taskbar) {
    return MotionPolicy::CurrentGrant(
        g_edgeWatch.request,
        reinterpret_cast<UINT_PTR>(GetPropW(taskbar, kEdgeRequest)),
        reinterpret_cast<UINT_PTR>(GetPropW(taskbar, kNativeFullEdge)));
}

void NotifyWatch(HWND taskbar) {
    if (const UINT message = WatchChangedMessage()) {
        PostMessageW(GetTaskbarDispatchWindow(taskbar), message, 0, 0);
    }
}


// Executable sections of taskbar.dll, where every vtable entry points.
std::vector<std::pair<uintptr_t, uintptr_t>> g_taskbarCode;
uintptr_t g_taskbarImageBegin = 0;
uintptr_t g_taskbarImageEnd = 0;

void RecordTaskbarImage(HMODULE module) {
    auto base = reinterpret_cast<const BYTE*>(module);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    g_taskbarImageBegin = reinterpret_cast<uintptr_t>(base);
    g_taskbarImageEnd = g_taskbarImageBegin + nt->OptionalHeader.SizeOfImage;

    const IMAGE_SECTION_HEADER* section = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; i++, section++) {
        if (section->Characteristics & IMAGE_SCN_MEM_EXECUTE) {
            uintptr_t begin = g_taskbarImageBegin + section->VirtualAddress;
            g_taskbarCode.emplace_back(begin,
                                       begin + section->Misc.VirtualSize);
        }
    }
}

bool IsTaskbarCode(void* address) {
    auto value = reinterpret_cast<uintptr_t>(address);
    for (auto const& [begin, end] : g_taskbarCode) {
        if (value >= begin && value < end) {
            return true;
        }
    }
    return false;
}

// The slot of `function` in the vtable of the interface at `object`, or -1.
// taskbar.dll has no RTTI, so the vtables of one class follow each other
// without a separator and a scan can run on into the next one; the scan stops
// at the first entry that isn't taskbar.dll code.
int VtableSlotOf(const BYTE* object, void* function) {
    // Offsets are speculative, including offsets before the received
    // interface. An inaccessible neighbor is not a candidate.
    void* const* vtable = nullptr;
    if (!ReadProcessMemory(GetCurrentProcess(), object, &vtable, sizeof(vtable),
                           nullptr)) {
        return -1;
    }
    auto vtableAddress = reinterpret_cast<uintptr_t>(vtable);
    if (vtableAddress < g_taskbarImageBegin ||
        vtableAddress >= g_taskbarImageEnd ||
        vtableAddress % sizeof(void*) != 0) {
        return -1;
    }

    MEMORY_BASIC_INFORMATION page{};
    if (!VirtualQuery(vtable, &page, sizeof(page)) || page.State != MEM_COMMIT ||
        (page.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
        return -1;
    }
    const auto end = reinterpret_cast<uintptr_t>(page.BaseAddress) + page.RegionSize;
    const size_t available =
        (std::min(end, g_taskbarImageEnd) - vtableAddress) / sizeof(void*);
    for (size_t i = 0; i < std::min(available, kMaxVtableSlots); i++) {
        if (vtable[i] == function) {
            return static_cast<int>(i);
        }
        if (!IsTaskbarCode(vtable[i])) {
            return -1;
        }
    }
    return -1;
}

void* FindTrayUiInterface(void* received,
                          int* bestOffsetOut = nullptr,
                          int* bestSlotOut = nullptr) {
    if (!received || !TrayUI_Unhide_Original || g_taskbarCode.empty()) {
        return nullptr;
    }

    // The interfaces of one object sit next to each other around the one
    // received. An earlier interface's scan can run into the vtable that
    // declares Unhide, but only that vtable has it at its lowest slot.
    const auto address = reinterpret_cast<uintptr_t>(received);
    int bestOffset = 0;
    int bestSlot = -1;
    for (int offset = kFirstInterfaceOffset; offset <= kLastInterfaceOffset;
         offset += sizeof(void*)) {
        int slot = VtableSlotOf(
            reinterpret_cast<const BYTE*>(address + offset),
            reinterpret_cast<void*>(TrayUI_Unhide_Original));
        if (slot >= 0 && (bestSlot < 0 || slot < bestSlot)) {
            bestSlot = slot;
            bestOffset = offset;
        }
    }

    if (bestSlot < 0) {
        return nullptr;
    }

    if (bestOffsetOut) {
        *bestOffsetOut = bestOffset;
    }
    if (bestSlotOut) {
        *bestSlotOut = bestSlot;
    }
    return reinterpret_cast<void*>(address + bestOffset);
}

bool IsPrimaryTaskbarWindow(HWND hWnd) {
    if (!hWnd) {
        return false;
    }

    HWND primaryTaskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (primaryTaskbar && primaryTaskbar == hWnd) {
        return true;
    }

    return g_primary.window == hWnd;
}

bool IsTrayUiPointerFor(void* candidate, void* trayUi) {
    if (!candidate || !trayUi) {
        return false;
    }

    if (FindTrayUiInterface(candidate) == trayUi) {
        return true;
    }

    // Some private TrayUI methods use a neighboring interface subobject whose
    // vtable does not contain Unhide. Their `this` pointers still sit within
    // the adjacent-interface block that RecordTrayUi already validated.
    const uintptr_t candidateAddress = reinterpret_cast<uintptr_t>(candidate);
    const uintptr_t trayUiAddress = reinterpret_cast<uintptr_t>(trayUi);
    const uintptr_t distance = candidateAddress > trayUiAddress
                                   ? candidateAddress - trayUiAddress
                                   : trayUiAddress - candidateAddress;
    return distance <= kLastInterfaceOffset && distance % sizeof(void*) == 0;
}

void ResetAttention();
void StopEdgePoll();
void StartEdgePoll(HWND taskbar);

void CancelPendingPanelResume(const wchar_t* reason) {
    if (!g_pendingPanelResume.timerId) {
        g_pendingPanelResume = {};
        return;
    }

    KillTimer(g_pendingPanelResume.taskbar, g_pendingPanelResume.timerId);
    Trace(L"panel bridge: cancel epoch=%llu (%s)",
          static_cast<unsigned long long>(g_pendingPanelResume.epoch), reason);
    g_pendingPanelResume = {};
}

void ResetPrimaryTrayUi(HWND taskbar, const wchar_t* reason) {
    if (g_pendingPanelResume.taskbar == taskbar) {
        CancelPendingPanelResume(reason);
    }

    if (g_primary.window == taskbar) {
        ResetAttention();
        g_edgeRequested = false;
        RemovePropW(taskbar, kPanelBridgeReadyProperty);
        NotifyWatch(taskbar);
        g_primary = {};
        g_lastPrimaryHideThis = nullptr;
        g_lastPrimaryHideTrayUi = nullptr;
        g_lastPrimaryHideEpoch = 0;
        g_lastCompletedPanelEpoch = 0;
        Trace(L"panel bridge: primary TrayUI context cleared (%s)", reason);
    }
}

void PublishPanelBridgeReady(HWND taskbar) {
    if (!g_ready.panel || g_unloading.load(std::memory_order_acquire) ||
        !g_primary.unhideThis || !g_primary.wndProcThis ||
        g_primary.window != taskbar ||
        g_primary.thread != GetCurrentThreadId() ||
        !g_panelSessionClosedMessage.load(std::memory_order_acquire) ||
        !TrayUI__Hide_Original || !TrayUI_WndProc_Original) {
        return;
    }

    if (!GetPropW(taskbar, kPanelBridgeReadyProperty) &&
        SetPropW(taskbar, kPanelBridgeReadyProperty,
                 reinterpret_cast<HANDLE>(1))) {
        NotifyWatch(taskbar);
        Trace(L"panel bridge: ready on primary taskbar %p", taskbar);
    }
}

void RecordTrayUi(void* received, const wchar_t* source, HWND taskbar) {
    if (!g_ready.edge || !received || g_unloading || !TrayUI_Unhide_Original ||
        g_taskbarCode.empty()) {
        return;
    }

    const bool fromWndProc = _wcsicmp(source, L"WndProc") == 0;
    void* currentTrayUi = g_primary.unhideThis;
    const DWORD currentThreadId = GetCurrentThreadId();
    const DWORD cachedThreadId = g_primary.thread;
    if (fromWndProc && received == g_primary.wndProcThis && currentTrayUi &&
        taskbar && taskbar == g_primary.window && cachedThreadId &&
        cachedThreadId == currentThreadId) {
        // These values were validated when this primary TrayUI context was
        // recorded; stable WndProc messages can skip repeated window lookups.
        PublishPanelBridgeReady(taskbar);
        return;
    }

    if (!IsPrimaryTaskbarWindow(taskbar)) {
        return;
    }

    DWORD pid = 0;
    DWORD threadId = GetWindowThreadProcessId(taskbar, &pid);
    if (pid != GetCurrentProcessId() || threadId != currentThreadId ||
        !TrackWindow(taskbar)) {
        return;
    }

    if (fromWndProc && received == g_primary.failedLookup && !currentTrayUi) {
        return;
    }

    if (!fromWndProc && currentTrayUi && g_primary.window == taskbar &&
        g_primary.thread == threadId) {
        return;
    }

    int bestOffset = 0;
    int bestSlot = -1;
    void* trayUi = FindTrayUiInterface(received, &bestOffset, &bestSlot);
    if (!trayUi) {
        if (fromWndProc && received != g_primary.wndProcThis && currentTrayUi) {
            ResetPrimaryTrayUi(g_primary.window,
                               L"primary TrayUI interface changed");
        }
        if (fromWndProc) {
            g_primary.failedLookup = received;
        }
        Trace(L"TrayUI from %s: %p has no Unhide interface nearby", source,
              received);
        return;
    }

    bool contextChanged = currentTrayUi != trayUi ||
                          g_primary.window != taskbar ||
                          g_primary.thread != threadId;
    if (fromWndProc && g_primary.wndProcThis &&
        g_primary.wndProcThis != received) {
        contextChanged = true;
    }

    if (contextChanged) {
        HWND previous = g_primary.window;
        if (previous && previous != taskbar) {
            ResetPrimaryTrayUi(previous, L"primary taskbar replaced");
            if (g_edgeTaskbar == previous) {
                StopEdgePoll();
            }
        }
        ResetAttention();
        CancelPendingPanelResume(L"primary TrayUI context changed");
        g_edgeRequested = false;
        g_primary.revision = NextId();
        g_lastPrimaryHideThis = nullptr;
        g_lastPrimaryHideTrayUi = nullptr;
        g_lastPrimaryHideEpoch = 0;
        g_lastCompletedPanelEpoch = 0;
        g_primary.failedLookup = nullptr;
        g_primary.wndProcThis = nullptr;
        Trace(L"TrayUI from %s: %p, Unhide interface at %+d (slot %d), "
              L"primary context=%llu",
              source, received, bestOffset, bestSlot,
              static_cast<unsigned long long>(g_primary.revision));
    }

    g_primary.unhideThis = trayUi;
    g_primary.window = taskbar;
    g_primary.thread = threadId;
    if (fromWndProc) {
        g_primary.wndProcThis = received;
    }

    if (fromWndProc) {
        PublishPanelBridgeReady(taskbar);
    }
}

bool HasPanelHold(HWND taskbar) {
    return GetPropW(taskbar, kPanelHoldProperty) != nullptr ||
           GetPropW(taskbar, kLegacyQuickSettingsHoldProperty) != nullptr;
}

bool IsCurrentUnheldPanelEpoch(HWND taskbar, UINT_PTR epoch) {
    if (!taskbar || !epoch || !IsPrimaryTaskbarWindow(taskbar) ||
        g_primary.window != taskbar ||
        GetPropW(taskbar, kPanelEpochProperty) !=
            reinterpret_cast<HANDLE>(epoch) ||
        HasPanelHold(taskbar)) {
        return false;
    }

    return true;
}

LRESULT CompletePanelResume(void* wndProcThis, HWND taskbar, UINT_PTR timerId) {
    PendingPanelResume pending = g_pendingPanelResume;
    if (!pending.timerId || pending.timerId != timerId ||
        pending.taskbar != taskbar) {
        return 0;
    }

    KillTimer(taskbar, timerId);
    g_pendingPanelResume = {};

    const auto generation = Generation(taskbar);
    void* trayUi = g_primary.unhideThis;
    DWORD pid = 0;
    DWORD windowThread = GetWindowThreadProcessId(taskbar, &pid);
    const bool currentContext =
        !g_unloading.load(std::memory_order_acquire) &&
        pid == GetCurrentProcessId() &&
        taskbar == FindWindowW(L"Shell_TrayWnd", nullptr) &&
        windowThread == GetCurrentThreadId() && TrayUI__Hide_Original &&
        windowThread == g_primary.thread &&
        pending.trayUiRevision == g_primary.revision &&
        pending.trayUi == trayUi && pending.hideThis &&
        IsTrayUiPointerFor(pending.hideThis, trayUi) &&
        IsTrayUiPointerFor(wndProcThis, trayUi);
    const bool currentEpoch = IsCurrentUnheldPanelEpoch(taskbar, pending.epoch);
    if (!generation || !currentContext || !currentEpoch) {
        Trace(
            L"panel bridge: resume expired epoch=%llu context=%d epochValid=%d",
            static_cast<unsigned long long>(pending.epoch), currentContext,
            currentEpoch);
        return 0;
    }

    if (pending.epoch == g_lastCompletedPanelEpoch) {
        Trace(L"panel bridge: duplicate resume ignored epoch=%llu",
              static_cast<unsigned long long>(pending.epoch));
        return 0;
    }

    POINT cursor{};
    HWND hit = GetCursorPos(&cursor) ? WindowFromPoint(cursor) : nullptr;
    // Hit testing can dispatch messages, destroy the HWND, or open a new
    // session. Never consume a saved _Hide receiver in the new context.
    if (g_unloading || Generation(taskbar) != generation ||
        g_primary.revision != pending.trayUiRevision ||
        g_primary.unhideThis != pending.trayUi ||
        g_primary.wndProcThis != wndProcThis ||
        !IsCurrentUnheldPanelEpoch(taskbar, pending.epoch) ||
        pending.epoch == g_lastCompletedPanelEpoch) {
        return 0;
    }
    if (hit && GetAncestor(hit, GA_ROOT) == taskbar) {
        g_lastCompletedPanelEpoch = pending.epoch;
        Trace(L"panel bridge: resume cancelled by dock interaction");
        return 0;
    }

    if (IsTaskbarHiddenOnScreen(taskbar) ||
        PendingKindFor(taskbar) == PendingKind::HideCommit) {
        g_lastCompletedPanelEpoch = pending.epoch;
        Trace(L"panel bridge: native hide already in progress epoch=%llu",
              static_cast<unsigned long long>(pending.epoch));
        return 0;
    }

    // Mark before entering native code because _Hide may pump the taskbar
    // message queue and deliver a duplicate session-close message reentrantly.
    g_lastCompletedPanelEpoch = pending.epoch;
    void* hideThis = pending.hideThis;
    Trace(L"panel bridge: resume native _Hide epoch=%llu this=%p",
          static_cast<unsigned long long>(pending.epoch), hideThis);
    TrayUI__Hide_Original(hideThis);
    return 0;
}

LRESULT HandlePanelSessionClosed(void* wndProcThis,
                                 HWND taskbar,
                                 WPARAM wParam,
                                 LPARAM lParam) {
    DWORD pid = 0;
    DWORD windowThread = GetWindowThreadProcessId(taskbar, &pid);
    UINT_PTR epoch = static_cast<UINT_PTR>(wParam);
    void* trayUi = g_primary.unhideThis;
    const bool validTarget =
        !g_unloading.load(std::memory_order_acquire) && lParam == 0 && epoch &&
        pid == GetCurrentProcessId() &&
        taskbar == FindWindowW(L"Shell_TrayWnd", nullptr) &&
        windowThread == GetCurrentThreadId() &&
        windowThread == g_primary.thread && g_primary.window == taskbar &&
        trayUi && IsTrayUiPointerFor(wndProcThis, trayUi);
    if (!validTarget) {
        Trace(
            L"panel bridge: reject close request hwnd=%p epoch=%llu targetValid=0",
            taskbar, static_cast<unsigned long long>(epoch));
        return 0;
    }

    if (!IsCurrentUnheldPanelEpoch(taskbar, epoch)) {
        Trace(
            L"panel bridge: reject close request epoch=%llu current=%llu held=%d",
            static_cast<unsigned long long>(epoch),
            static_cast<unsigned long long>(reinterpret_cast<UINT_PTR>(
                GetPropW(taskbar, kPanelEpochProperty))),
            HasPanelHold(taskbar));
        return 0;
    }

    if (epoch == g_lastCompletedPanelEpoch) {
        Trace(L"panel bridge: duplicate close request ignored epoch=%llu",
              static_cast<unsigned long long>(epoch));
        return 0;
    }

    if (IsTaskbarHiddenOnScreen(taskbar)) {
        g_lastCompletedPanelEpoch = epoch;
        Trace(L"panel bridge: taskbar already hidden at close epoch=%llu",
              static_cast<unsigned long long>(epoch));
        return 0;
    }

    if (g_pendingPanelResume.timerId) {
        if (g_pendingPanelResume.epoch == epoch) {
            Trace(L"panel bridge: duplicate queued request ignored epoch=%llu",
                  static_cast<unsigned long long>(epoch));
            return 0;
        }
        CancelPendingPanelResume(L"newer close request");
    }

    if (!g_lastPrimaryHideThis || g_lastPrimaryHideTrayUi != trayUi ||
        g_lastPrimaryHideEpoch != epoch) {
        Trace(L"panel bridge: no observed native _Hide context for epoch=%llu",
              static_cast<unsigned long long>(epoch));
        return 0;
    }

    const UINT delayMs = g_settings.hideDelayMs > 0
                             ? static_cast<UINT>(g_settings.hideDelayMs)
                             : kDefaultNativeHideDelayMs;
    void* hideThis = g_lastPrimaryHideThis;
    const UINT_PTR timerId = SetTimer(taskbar, NextId(), delayMs, nullptr);
    if (!timerId) {
        Trace(
            L"panel bridge: unable to schedule native resume epoch=%llu error=%lu",
            static_cast<unsigned long long>(epoch), GetLastError());
        return 0;
    }

    g_pendingPanelResume = {taskbar, timerId, epoch, g_primary.revision,
                            trayUi,  hideThis};
    // Consume the exact _Hide call that was suppressed for this epoch. A
    // later close notification must not reuse it for another panel session.
    g_lastPrimaryHideThis = nullptr;
    g_lastPrimaryHideTrayUi = nullptr;
    g_lastPrimaryHideEpoch = 0;
    Trace(L"panel bridge: queued native resume epoch=%llu delay=%u this=%p",
          static_cast<unsigned long long>(epoch), delayMs, hideThis);
    return 0;
}

LRESULT WINAPI TrayUI_WndProc_Hook(void* pThis,
                                   HWND hWnd,
                                   UINT message,
                                   WPARAM wParam,
                                   LPARAM lParam,
                                   bool* handled) {
    if (message == WM_NCDESTROY) {
        CleanupWindow(hWnd, Generation(hWnd), true);
    } else if (message != WM_DESTROY && !g_unloading) {
        RecordTrayUi(pThis, L"WndProc", hWnd);
        // Even if Helpers' final notification was swallowed, no subsequent
        // message may leave a revoked grant in force.
        if (hWnd == g_edgeTaskbar && g_edgeWatch.mode == EdgeMode::Native &&
            !CurrentEdgeRequest(hWnd)) {
            InvalidateEdge(hWnd);
        }
        if (g_settings.revealAlongWholeEdge && !g_edgePollTimer &&
            g_edgeWatch.mode == EdgeMode::Poll && g_primary.wndProcThis &&
            hWnd == g_primary.window) {
            StartEdgePoll(hWnd);
        }
    }

    const UINT closeMessage =
        g_panelSessionClosedMessage.load(std::memory_order_acquire);
    if (g_ready.panel && closeMessage && message == closeMessage) {
        if (handled) {
            *handled = true;
        }
        return HandlePanelSessionClosed(pThis, hWnd, wParam, lParam);
    }

    return TrayUI_WndProc_Original(pThis, hWnd, message, wParam, lParam,
                                   handled);
}

// Gate only the primary TrayUI's native hide while the shared panel hold is
// active. Secondary TrayUI instances never consult the primary taskbar prop.
void WINAPI TrayUI__Hide_Hook(void* pThis) {
    HWND primaryTaskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    DWORD pid = 0;
    DWORD threadId =
        primaryTaskbar ? GetWindowThreadProcessId(primaryTaskbar, &pid) : 0;
    void* knownTrayUi = g_primary.unhideThis;
    const bool isPrimaryTrayUi =
        g_ready.panel && !g_unloading.load(std::memory_order_acquire) &&
        knownTrayUi && primaryTaskbar && pid == GetCurrentProcessId() &&
        threadId == GetCurrentThreadId() && threadId == g_primary.thread &&
        primaryTaskbar == g_primary.window &&
        IsTrayUiPointerFor(pThis, knownTrayUi);

    if (isPrimaryTrayUi) {
        if (HasPanelHold(primaryTaskbar)) {
            const UINT_PTR epoch = reinterpret_cast<UINT_PTR>(
                GetPropW(primaryTaskbar, kPanelEpochProperty));
            if (epoch) {
                g_lastPrimaryHideThis = pThis;
                g_lastPrimaryHideTrayUi = knownTrayUi;
                g_lastPrimaryHideEpoch = epoch;
            } else {
                g_lastPrimaryHideThis = nullptr;
                g_lastPrimaryHideTrayUi = nullptr;
                g_lastPrimaryHideEpoch = 0;
            }
            Trace(L"_Hide held for primary TrayUI this=%p taskbar=%p", pThis,
                  primaryTaskbar);
            return;
        }

        // This native hide is proceeding normally, so it supersedes any
        // previously suppressed request.
        if (g_pendingPanelResume.taskbar == primaryTaskbar) {
            CancelPendingPanelResume(L"native hide started");
        }
        g_lastPrimaryHideThis = nullptr;
        g_lastPrimaryHideTrayUi = nullptr;
        g_lastPrimaryHideEpoch = 0;
    }
    TrayUI__Hide_Original(pThis);
}

bool IsDesktopWindow(HWND hWnd) {
    WCHAR className[16]{};
    GetClassNameW(hWnd, className, ARRAYSIZE(className));
    return _wcsicmp(className, L"Progman") == 0 ||
           _wcsicmp(className, L"WorkerW") == 0;
}

using MotionPolicy::EdgeCover;

EdgeCover EdgeCoverAt(HWND under, HWND taskbar, RECT const& monitor) {
    const bool shell = !under || under == taskbar;
    const bool maximized = !shell && IsZoomed(under);
    const bool desktop = !shell && !maximized && IsDesktopWindow(under);
    RECT rect{};
    const bool measured =
        !shell && !maximized && !desktop && GetWindowRect(under, &rect);
    const bool covers = measured && rect.left <= monitor.left &&
                        rect.top <= monitor.top && rect.right >= monitor.right &&
                        rect.bottom >= monitor.bottom;
    // Snap is diagnostic only. Preserve Windows' existing zoomed-window
    // exception and suppress only non-desktop, non-zoomed full cover.
    bool snapped = false;
    if (g_settings.traceToFile && measured && !covers) {
        using IsArranged = BOOL(WINAPI*)(HWND);
        static const auto isArranged = reinterpret_cast<IsArranged>(
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "IsWindowArranged"));
        snapped = isArranged && isArranged(under);
    }
    return MotionPolicy::ClassifyCover(shell, maximized, desktop, measured,
                                       covers, snapped);
}

thread_local std::optional<EdgeCover> g_lastEdgeCover;

void TraceEdgeCover(EdgeCover cover) {
    if (!g_settings.traceToFile || g_lastEdgeCover == cover) {
        return;
    }
    g_lastEdgeCover = cover;
    const wchar_t* name = L"unknown";
    switch (cover) {
        case EdgeCover::Shell: name = L"shell"; break;
        case EdgeCover::Maximized: name = L"maximized"; break;
        case EdgeCover::Desktop: name = L"desktop"; break;
        case EdgeCover::Fullscreen: name = L"fullscreen"; break;
        case EdgeCover::Snapped: name = L"snapped"; break;
        case EdgeCover::Window: name = L"window"; break;
        case EdgeCover::Unknown: break;
    }
    Trace(L"edge cover=%s", name);
}

// The poll is fast only while the taskbar is hidden. Once it has been shown
// for a while the poll slows down to an idle rate, which only covers the
// taskbar getting hidden without passing through SlideWindow.
constexpr UINT kIdlePollMs = 500;
constexpr int kShownTicksBeforeIdle = 25;
constexpr ULONGLONG kEdgePollMetricsWindowMs = 60000;
thread_local UINT g_edgePollInterval = 0;
thread_local int g_shownTicks = 0;
thread_local ULONGLONG g_edgePollCallbacks = 0;
thread_local ULONGLONG g_edgePollMetricsStart = 0;

// Same id: SetTimer replaces the interval of the running timer.
void SetEdgePollInterval(UINT ms) {
    if (g_edgePollTimer && g_edgePollInterval != ms) {
        if (SetTimer(g_edgeTaskbar, g_edgePollTimer, ms, nullptr)) {
            g_edgePollInterval = ms;
        }
    }
}

// A bounding box cannot prove the strip is usable. Check the entire row
// against windows above the taskbar, then probe Explorer's actual hit test.
bool UnobstructedRow(HWND taskbar, RECT const& monitor) {
    RECT row{monitor.left, monitor.bottom - 1, monitor.right, monitor.bottom};
    HWND above = GetTopWindow(nullptr);
    for (int count = 0; above && count < 512; ++count) {
        if (above == taskbar) {
            return true;
        }
        if (IsWindowVisible(above) && !IsIconic(above)) {
            RECT rect{}, overlap{};
            if (!GetWindowRect(above, &rect)) {
                return false;
            }
            if (IntersectRect(&overlap, &rect, &row)) {
                DWORD cloaked = 0;
                if (FAILED(DwmGetWindowAttribute(above, DWMWA_CLOAKED, &cloaked,
                                                 sizeof(cloaked))) ||
                    !cloaked) {
                    return false;
                }
            }
        }
        above = GetWindow(above, GW_HWNDNEXT);
    }
    return false;
}

bool UnclippedStrip(HWND window, TaskbarGeometry const& geometry) {
    const RECT& r = geometry.window;
    const RECT& m = geometry.monitor;
    if (!MotionPolicy::NativeStrip(r.left, r.top, r.right, r.bottom, m.left,
                                   m.right, m.bottom) ||
        !IsTaskbarHidden(geometry) || !IsWindowVisible(window) ||
        !IsWindowEnabled(window) || !UnobstructedRow(window, m)) {
        return false;
    }
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    if (!region) {
        return false;
    }
    RECT box{};
    const bool absent = GetWindowRgn(window, region) == ERROR &&
                        GetWindowRgnBox(window, &box) == ERROR;
    DeleteObject(region);
    return absent && IsWindow(window);
}

bool VerifyNativeEdge(HWND window) {
    const auto generation = Generation(window);
    const auto revision = g_primary.revision;
    const auto request = g_edgeWatch.request;
    if (!generation || !g_edgeWatch.foreground || !CurrentEdgeRequest(window) ||
        !g_primary.wndProcThis || !g_primary.unhideThis ||
        g_primary.window != window || g_edgeWatch.verifying) {
        return false;
    }
    const auto sample = ReadTaskbarGeometry(window);
    if (!sample || !UnclippedStrip(window, *sample)) {
        return false;
    }

    g_edgeWatch.verifying = true;
    const RECT& m = sample->monitor;
    const auto span = static_cast<LONGLONG>(m.right) - m.left - 1;
    bool hits = true;
    for (int step = 0; step <= 4; ++step) {
        const LONG x = static_cast<LONG>(m.left + span * step / 4);
        if (GetAncestor(WindowFromPoint({x, m.bottom - 1}), GA_ROOT) != window ||
            g_unloading || Generation(window) != generation ||
            g_edgeTaskbar != window || g_primary.revision != revision ||
            request != g_edgeWatch.request) {
            hits = false;
            break;
        }
    }
    if (Generation(window) != generation || g_edgeTaskbar != window) {
        return false;
    }
    g_edgeWatch.verifying = false;
    if (!hits || !CurrentEdgeRequest(window)) {
        return false;
    }
    const auto after = ReadTaskbarGeometry(window);
    if (!after || !EqualRect(&after->window, &sample->window) ||
        !EqualRect(&after->monitor, &m)) {
        return false;
    }
    return MotionPolicy::AcceptNativeEdge(
        request, reinterpret_cast<UINT_PTR>(GetPropW(window, kNativeFullEdge)),
        IsTaskbarHidden(*after), UnclippedStrip(window, *after), hits,
        GetPropW(window, kHideAnimatingProperty) ||
            GetPropW(window, kRevealAnimatingProperty));
}

const wchar_t* EdgeModeName(EdgeMode mode) {
    switch (mode) {
        case EdgeMode::Native: return L"native-full-edge";
        case EdgeMode::DisplayOff: return L"display-off";
        case EdgeMode::InactiveDesktop: return L"inactive-desktop";
        case EdgeMode::Poll: return L"poll";
    }
    return L"unknown";
}

void SetEdgeMode(EdgeMode mode) {
    auto& watch = g_edgeWatch;
    if (mode == watch.mode) {
        // Renewals from Helpers provide a reporting opportunity without a
        // dedicated timer while native input owns the row.
        if (mode == EdgeMode::Poll || !g_settings.traceToFile ||
            GetTickCount64() - watch.since < kEdgePollMetricsWindowMs) {
            return;
        }
    }
    if (g_settings.traceToFile) {
        const auto now = GetTickCount64();
        Trace(L"edge mode=%s previous=%s elapsed_ms=%llu edge_timer_callbacks=%llu "
              L"guard_ticks=%llu rejected=%llu",
              EdgeModeName(mode), EdgeModeName(watch.mode), now - watch.since,
              g_edgePollCallbacks, watch.guardTicks, watch.rejected);
        watch.since = now;
        watch.guardTicks = watch.rejected = g_edgePollCallbacks = 0;
        g_edgePollMetricsStart = now;
    }
    if (watch.mode == mode) {
        return;
    }
    watch.mode = mode;
    g_edgeRequested = false;
    g_shownTicks = 0;
    g_lastEdgeCover.reset();
}

// A non-activating topmost window need not raise a foreground event.
void CALLBACK NativeWindowShown(HWINEVENTHOOK hook, DWORD, HWND shown,
                                LONG object, LONG child, DWORD, DWORD) {
    UiCallback active;
    if (g_unloading || hook != g_edgeWatch.shown ||
        g_edgeWatch.mode != EdgeMode::Native || object != OBJID_WINDOW ||
        child != CHILDID_SELF || !shown || shown == g_edgeTaskbar ||
        GetAncestor(shown, GA_ROOT) != shown || !IsWindowVisible(shown)) {
        return;
    }
    const auto sample = ReadTaskbarGeometry(g_edgeTaskbar);
    if (!sample || !IsTaskbarHidden(*sample) ||
        !UnobstructedRow(g_edgeTaskbar, sample->monitor)) {
        InvalidateEdge(g_edgeTaskbar);
    }
}

void ReconcileEdge(HWND window, bool nativeVerified = false) {
    if (g_unloading || window != g_edgeTaskbar || !Generation(window)) {
        return;
    }
    auto& watch = g_edgeWatch;
    auto mode = MotionPolicy::ChooseEdgeMode(watch.inactiveDesktop,
                                             watch.displayOff, nativeVerified);
    if (mode == EdgeMode::Native && !watch.shown) {
        watch.shown = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW,
                                     nullptr, NativeWindowShown, 0, 0,
                                     WINEVENT_OUTOFCONTEXT);
        // Close the gap between the last hit test and subscription.
        const auto sample = ReadTaskbarGeometry(window);
        if (!watch.shown || !sample || !IsTaskbarHidden(*sample) ||
            !UnclippedStrip(window, *sample) || !CurrentEdgeRequest(window)) {
            mode = EdgeMode::Poll;
        }
    }
    if (mode != EdgeMode::Native && watch.shown) {
        if (UnhookWinEvent(watch.shown)) {
            watch.shown = nullptr;
        } else {
            g_detachFailed = true;
        }
    }
    // The recovery timer never runs edge detection. Install it before
    // suspending so an allocation failure leaves ordinary polling available.
    if (mode == EdgeMode::DisplayOff || mode == EdgeMode::InactiveDesktop) {
        if (!watch.recoveryTimer) {
            watch.recoveryTimer = SetTimer(window, NextId(), 1000, nullptr);
            if (!watch.recoveryTimer) {
                mode = EdgeMode::Poll;
            }
        }
    }
    if (mode != EdgeMode::Poll && g_edgePollTimer) {
        if (!KillTimer(window, g_edgePollTimer)) {
            return;
        }
        g_edgePollTimer = 0;
        g_edgePollInterval = 0;
    }
    SetEdgeMode(mode);
    if (mode == EdgeMode::Poll) {
        if (!g_edgePollTimer) {
            g_edgePollTimer = SetTimer(window, NextId(), kEdgePollMs, nullptr);
            g_edgePollInterval = g_edgePollTimer ? kEdgePollMs : 0;
        } else {
            SetEdgePollInterval(kEdgePollMs);
        }
    }
    // Keep recovery available if the normal timer couldn't be rearmed.
    if (watch.recoveryTimer && (mode == EdgeMode::Native ||
                                (mode == EdgeMode::Poll && g_edgePollTimer))) {
        if (KillTimer(window, watch.recoveryTimer)) {
            watch.recoveryTimer = 0;
        }
    }
}

void InvalidateEdge(HWND taskbar) {
    if (g_unloading || taskbar != g_edgeTaskbar || !Generation(taskbar)) {
        return;
    }
    RemovePropW(taskbar, kNativeFullEdge);
    const auto request = NextId();
    if (SetPropW(taskbar, kEdgeRequest, reinterpret_cast<HANDLE>(request))) {
        g_edgeWatch.request = request;
    } else {
        RemovePropW(taskbar, kEdgeRequest);
        g_edgeWatch.request = 0;
    }
    ReconcileEdge(taskbar);
    NotifyWatch(taskbar);
}

bool InactiveDesktop() {
    BOOL input = TRUE;
    DWORD bytes = 0;
    return GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()),
                                     UOI_IO, &input, sizeof(input), &bytes) &&
           !input;
}

void RefreshDisplayPause() {
    auto& watch = g_edgeWatch;
    LASTINPUTINFO input{sizeof(input), 0};
    const bool inputKnown = GetLastInputInfo(&input);
    watch.displayOff = MotionPolicy::KeepDisplayPause(
        watch.displayOff, GetSystemMetrics(SM_REMOTESESSION), inputKnown,
        input.dwTime != watch.lastInput);
}

void CheckPowerPause(HWND window) {
    auto& watch = g_edgeWatch;
    ++watch.guardTicks;
    watch.inactiveDesktop = watch.desktop && InactiveDesktop();
    RefreshDisplayPause();
    if (!watch.inactiveDesktop && !watch.displayOff) {
        InvalidateEdge(window);
    } else {
        ReconcileEdge(window);
    }
}

void CALLBACK EdgeWinEvent(HWINEVENTHOOK hook, DWORD event, HWND, LONG, LONG,
                           DWORD, DWORD) {
    UiCallback active;
    HWND window = g_edgeTaskbar;
    auto& watch = g_edgeWatch;
    if (!window || g_unloading || !Generation(window)) {
        return;
    }
    if (hook == watch.desktop && event == EVENT_SYSTEM_DESKTOPSWITCH) {
        watch.inactiveDesktop = InactiveDesktop();
    } else if (hook != watch.foreground || event != EVENT_SYSTEM_FOREGROUND) {
        return;
    }
    if (watch.displayOff) {
        RefreshDisplayPause();
    }
    InvalidateEdge(window);
}

// Avoid uuid.lib so the mod builds with Windhawk's stock link command.
constexpr GUID kConsoleDisplayState{0x6fe69556, 0x704a, 0x47a0,
                                     {0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47}};

void EdgePowerChange(HWND window, WPARAM event, LPARAM data) {
    auto& watch = g_edgeWatch;
    if (event == PBT_POWERSETTINGCHANGE && data && watch.power) {
        // Never dereference message-supplied memory directly.
        struct DisplaySetting {
            GUID setting;
            DWORD length;
            DWORD state;
        } value{};
        if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(data),
                               &value, sizeof(value), nullptr) ||
            value.setting != kConsoleDisplayState || value.length != sizeof(DWORD)) {
            return;
        }
        LASTINPUTINFO input{sizeof(input), 0};
        watch.displayOff = value.state == 0 && !GetSystemMetrics(SM_REMOTESESSION) &&
                           GetLastInputInfo(&input);
        watch.lastInput = input.dwTime;
    } else if (event == PBT_APMRESUMEAUTOMATIC || event == PBT_APMRESUMESUSPEND) {
        watch.displayOff = false;
    } else {
        return;
    }
    watch.inactiveDesktop = watch.desktop && InactiveDesktop();
    InvalidateEdge(window);
}

void EdgePollTimerProc() {
    if (g_settings.traceToFile) {
        const ULONGLONG now = GetTickCount64();
        if (!g_edgePollMetricsStart) {
            g_edgePollMetricsStart = now;
        }
        ++g_edgePollCallbacks;
        const ULONGLONG elapsed = now - g_edgePollMetricsStart;
        if (elapsed >= kEdgePollMetricsWindowMs) {
            Trace(L"metrics window_ms=%llu edge_timer_callbacks=%llu "
                  L"interval_ms=%u native_rejected=%llu",
                  elapsed, g_edgePollCallbacks, g_edgePollInterval,
                  g_edgeWatch.rejected);
            g_edgeWatch.rejected = 0;
            g_edgePollCallbacks = 0;
            g_edgePollMetricsStart = now;
        }
    }

    HWND taskbar = g_edgeTaskbar;
    if (g_unloading.load(std::memory_order_acquire) || !IsWindow(taskbar)) {
        g_edgeRequested = false;
        return;
    }

    const auto sample = ReadTaskbarGeometry(taskbar);
    if (!sample || !IsTaskbarHidden(*sample)) {
        g_lastEdgeCover.reset();
        g_edgeRequested = false;
        g_shownTicks = std::min(g_shownTicks + 1, kShownTicksBeforeIdle);
        if (g_shownTicks >= kShownTicksBeforeIdle) {
            SetEdgePollInterval(kIdlePollMs);
        }
        return;
    }
    g_shownTicks = 0;
    SetEdgePollInterval(kEdgePollMs);

    const auto generation = Generation(taskbar);
    const auto revision = g_primary.revision;
    if (!g_primary.wndProcThis || !g_primary.unhideThis ||
        g_primary.window != taskbar || !generation) {
        g_edgeRequested = false;
        return;
    }

    POINT pt{};
    if (!GetCursorPos(&pt)) {
        return;
    }
    const auto& monitor = sample->monitor;
    // Only the last physical row, never a monitor directly below.
    if (sample->window.bottom <= monitor.bottom || !PtInRect(&monitor, pt) ||
        pt.y != monitor.bottom - 1) {
        g_lastEdgeCover.reset();
        g_edgeRequested = false;
        return;
    }

    // WindowFromPoint may dispatch WM_NCHITTEST and replace this window.
    const auto under = GetAncestor(WindowFromPoint(pt), GA_ROOT);
    const auto cover = EdgeCoverAt(under, taskbar, monitor);
    auto stillCurrent = [&] {
        return !g_unloading && g_edgeTaskbar == taskbar &&
               g_edgeWatch.mode == EdgeMode::Poll && g_edgePollTimer &&
               generation == Generation(taskbar) && g_primary.window == taskbar &&
               g_primary.thread == GetCurrentThreadId() &&
               g_primary.revision == revision;
    };
    if (!stillCurrent()) {
        return;
    }
    TraceEdgeCover(cover);
    const bool shell = cover == EdgeCover::Shell;
    const bool fullscreen = cover == EdgeCover::Fullscreen;
    if (!MotionPolicy::RequestEdge(true, shell, fullscreen, g_edgeRequested)) {
        if (shell || fullscreen) {
            g_edgeRequested = false;
        }
        return;
    }

    SendMessageW(taskbar, WM_NULL, 0, 0);
    if (!stillCurrent() || g_edgeRequested || !g_primary.wndProcThis ||
        FindWindowW(L"Shell_TrayWnd", nullptr) != taskbar ||
        !IsTaskbarHiddenOnScreen(taskbar)) {
        return;
    }
    if (void* tray = g_primary.unhideThis) {
        g_edgeRequested = true;
        TrayUI_Unhide_Original(tray, kUnhideFlagsNone, kUnhideRequestMouse);
    }
}

// Must run on the taskbar UI thread; the timer fires there.
void StartEdgePoll(HWND taskbar) {
    g_lastEdgeCover.reset();
    if (!g_ready.edge || g_unloading || !g_settings.revealAlongWholeEdge ||
        !Generation(taskbar)) {
        return;
    }
    WCHAR className[32]{};
    GetClassNameW(taskbar, className, ARRAYSIZE(className));
    if (_wcsicmp(className, L"Shell_TrayWnd") != 0) {
        return;
    }

    if (g_edgeTaskbar && g_edgeTaskbar != taskbar) {
        StopEdgePoll();
    }
    if (!g_edgeTaskbar) {
        g_edgeTaskbar = taskbar;
        g_edgeWatch = {};
        g_edgeWatch.since = GetTickCount64();
        g_edgePollCallbacks = 0;
        g_edgePollMetricsStart = g_edgeWatch.since;
        g_edgeWatch.foreground = SetWinEventHook(
            EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
            EdgeWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        g_edgeWatch.desktop = SetWinEventHook(
            EVENT_SYSTEM_DESKTOPSWITCH, EVENT_SYSTEM_DESKTOPSWITCH, nullptr,
            EdgeWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
        g_edgeWatch.inactiveDesktop = g_edgeWatch.desktop && InactiveDesktop();
        g_edgeWatch.power = RegisterPowerSettingNotification(
            taskbar, &kConsoleDisplayState, DEVICE_NOTIFY_WINDOW_HANDLE);
        InvalidateEdge(taskbar);
    } else if (!g_edgePollTimer && g_edgeWatch.mode == EdgeMode::Poll) {
        ReconcileEdge(taskbar);
    }
    if (!g_primary.wndProcThis && Generation(taskbar) && !g_unloading) {
        SendMessageW(taskbar, WM_NULL, 0, 0);
    }
}

void StopEdgePoll() {
    HWND window = g_edgeTaskbar;
    if (!window) {
        return;
    }
    RemovePropW(window, kEdgeRequest);
    RemovePropW(window, kNativeFullEdge);
    auto watch = std::exchange(g_edgeWatch, EdgeWatch{});
    g_edgeTaskbar = nullptr;
    if (watch.recoveryTimer) {
        KillTimer(window, watch.recoveryTimer);
    }
    if (watch.power && !UnregisterPowerSettingNotification(watch.power)) {
        Wh_Log(L"edge power notification cleanup failed (%lu)", GetLastError());
    }
    for (auto hook : {watch.shown, watch.desktop, watch.foreground}) {
        if (hook && !UnhookWinEvent(hook)) {
            g_detachFailed = true;
        }
    }
    g_lastEdgeCover.reset();
    if (g_edgePollTimer) {
        KillTimer(window, g_edgePollTimer);
        g_edgePollTimer = 0;
    }
    g_edgeRequested = false;
    g_edgePollInterval = 0;
}

void WINAPI TrayUI_SlideWindow_Hook(void* pThis,
                                    HWND hWnd,
                                    const RECT* rect,
                                    HMONITOR monitor,
                                    bool show,
                                    bool animate) {
    if (!rect || g_unloading || !IsTaskbarWindow(hWnd) || !OwnsWindow(hWnd) ||
        !TrackWindow(hWnd)) {
        TrayUI_SlideWindow_Original(pThis, hWnd, rect, monitor, show, animate);
        return;
    }
    {
        WCHAR className[32]{};
        GetClassNameW(hWnd, className, ARRAYSIZE(className));
        if (_wcsicmp(className, L"Shell_TrayWnd") == 0) {
            RecordTrayUi(pThis, L"SlideWindow", hWnd);
            if (show && g_pendingPanelResume.taskbar == hWnd) {
                CancelPendingPanelResume(L"new native reveal");
            }
            StartEdgePoll(hWnd);
            InvalidateEdge(hWnd);
            // Fast from the start of a hide, idle once shown.
            g_shownTicks = 0;
            SetEdgePollInterval(show ? kIdlePollMs : kEdgePollMs);
        }
    }

    const auto generation = Generation(hWnd);
    if (!generation) {
        return;
    }
    if (!OwnsWindow(GetTaskbarDispatchWindow(hWnd))) {
        SlideNative(pThis, hWnd, rect, monitor, show, animate, nullptr);
        return;
    }
    RECT currentRect{};
    if (!GetWindowRect(hWnd, &currentRect)) {
        SlideNative(pThis, hWnd, rect, monitor, show, animate, nullptr);
        return;
    }
    if (g_settings.traceToFile) {
        Trace(L"SlideWindow this=%p show=%d animate=%d cur=(%ld,%ld,%ld,%ld) "
              L"target=(%ld,%ld,%ld,%ld) pending=%d",
              pThis, show, animate, currentRect.left, currentRect.top,
              currentRect.right, currentRect.bottom, rect->left, rect->top,
              rect->right, rect->bottom,
              PendingKindFor(hWnd) ? static_cast<int>(*PendingKindFor(hWnd))
                                   : -1);
    }

    // Re-entered while a hide pumps messages to commit its animation.
    if (g_syncHide.active) {
        if (hWnd != g_syncHide.hWnd ||
            g_syncHide.generation != Generation(hWnd)) {
            auto other = GetTaskbarMotionTarget(hWnd);
            if (generation == Generation(hWnd)) {
                SlideNative(pThis, hWnd, rect, monitor, show, false, other.element);
            }
            return;
        }
        if (show) {
            // Save only value data. The outer SlideWindow call remains on
            // the stack and owns the native receiver for this generation.
            g_syncHide.revealRequested = true;
            g_syncHide.revealRect = *rect;
            g_syncHide.revealMonitor = monitor;
        }
        Trace(L"-> deferred until the running hide is committed");
        return;
    }

    MotionTarget target = GetTaskbarMotionTarget(hWnd);
    if (generation != Generation(hWnd)) {
        return;
    }
    if (!target) {
        Trace(L"-> native: no motion target (%s)", g_targetFailure);
        SlideNative(pThis, hWnd, rect, monitor, show, animate, nullptr);
        return;
    }

    // An unanimated repeat should not interrupt a running reveal.
    if (!animate && show && PendingKindFor(hWnd) == PendingKind::RevealSettle) {
        TrayUI_SlideWindow_Original(pThis, hWnd, rect, monitor, true, false);
        return;
    }

    if (!animate || !MotionAllowed() || IsRectEmpty(&currentRect)) {
        Trace(L"-> snap (animate=%d motionAllowed=%d)", animate,
              MotionAllowed());
        SlideNative(pThis, hWnd, rect, monitor, show, false, target.element);
        return;
    }

    if (show) {
        Reveal(pThis, hWnd, rect, monitor, currentRect, target);
    } else {
        Hide(pThis, hWnd, rect, monitor, currentRect, target);
    }
}

// -----------------------------------------------------------------------------
// Attention reveal. When an app flashes its taskbar button, Windows calls
// TrayUI::Unhide (UnhideRequest 17), then reports the change to the button
// group with CTaskBtnGroup::NotifyFlashingChange. TrayUI::_ShouldAutoHideTray
// then keeps the taskbar up as long as any group reports
// CTaskBtnGroup::IsFlashing, which lasts until that app is activated or
// closed. Apps that keep flashing repeat the request and the change every 2 to
// 10 s (as traced on 26200).
//
// Each group gets one reveal of attentionRevealMs per burst of changes. The
// reveal request waits for the change that follows it, which names the group:
// a group whose reveal is over has its repeated requests dropped, and it
// answers "not flashing" to the auto-hide check only, so the button keeps its
// highlight. A burst ends when the group stops flashing or reports no change
// for kAttentionBurstGapMs. Mouse hover and open menus still keep the taskbar
// up. Everything here runs on the taskbar UI thread.
// -----------------------------------------------------------------------------

// Largest gap between two flashing changes of one burst (10 s traced).
constexpr ULONGLONG kAttentionBurstGapMs = 15000;

using TrayUI__ShouldAutoHideTray_t = bool(WINAPI*)(void* pThis,
                                                   void* telemetry);
TrayUI__ShouldAutoHideTray_t TrayUI__ShouldAutoHideTray_Original = nullptr;

using CTaskBtnGroup_IsFlashing_t = BOOL(WINAPI*)(void* pThis);
CTaskBtnGroup_IsFlashing_t CTaskBtnGroup_IsFlashing_Original = nullptr;

using CTaskBtnGroup_NotifyFlashingChange_t = void(WINAPI*)(void* pThis,
                                                           void* taskItem);
CTaskBtnGroup_NotifyFlashingChange_t
    CTaskBtnGroup_NotifyFlashingChange_Original = nullptr;

// TrayUI_Unhide_Original keeps the address of TrayUI::Unhide itself, which the
// TrayUI interface lookup compares against vtable entries; calls made through
// it pass through TrayUI_Unhide_Hook.
TrayUI_Unhide_t TrayUI_Unhide_Native = nullptr;

struct AttentionBurst {
    ULONGLONG revealStart = 0;
    ULONGLONG lastChange = 0;
};

// Button group -> its current burst.
thread_local std::unordered_map<void*, AttentionBurst> g_attentionBursts;

// A reveal request waiting for the flashing change that names its group. A
// timer applies it if no change follows.
struct PendingAttentionUnhide {
    MotionPolicy::Identity identity;
    MotionPolicy::GroupMatch match;
    int flags = 0;
    int request = 0;
    UINT_PTR timerId = 0;
};

thread_local PendingAttentionUnhide t_pendingAttentionUnhide;
thread_local bool t_inShouldAutoHideTray = false;
thread_local bool t_attentionReleased = false;

bool AttentionRevealEnabled() {
    return g_ready.attention && g_settings.attentionRevealMs > 0 &&
           g_primary.wndProcThis && !g_unloading &&
           g_primary.thread == GetCurrentThreadId();
}

bool AttentionRevealRunning(AttentionBurst const& burst, ULONGLONG now) {
    return now - burst.revealStart <
           static_cast<ULONGLONG>(g_settings.attentionRevealMs);
}

// Bursts without a change for longer than both the gap and the reveal are
// over; their groups may have been destroyed since.
void PruneAttentionBursts(ULONGLONG now) {
    const ULONGLONG lifetime =
        std::max(kAttentionBurstGapMs,
                 static_cast<ULONGLONG>(g_settings.attentionRevealMs));
    std::erase_if(g_attentionBursts, [&](auto const& entry) {
        return now - entry.second.lastChange >= lifetime;
    });
}

MotionPolicy::Identity CurrentAttentionIdentity() {
    HWND taskbar = g_primary.window;
    if (!AttentionRevealEnabled() || !Generation(taskbar) ||
        !OwnsWindow(taskbar) ||
        taskbar != FindWindowW(L"Shell_TrayWnd", nullptr)) {
        return {};
    }
    return {reinterpret_cast<std::uintptr_t>(taskbar), GetCurrentThreadId(),
            g_primary.revision,
            reinterpret_cast<std::uintptr_t>(g_primary.unhideThis)};
}

PendingAttentionUnhide TakePendingAttentionUnhide() {
    auto pending = std::exchange(t_pendingAttentionUnhide, {});
    if (pending.timerId) {
        KillTimer(reinterpret_cast<HWND>(pending.identity.window),
                  pending.timerId);
    }
    return pending;
}

void ResetAttention() {
    TakePendingAttentionUnhide();
    g_attentionBursts.clear();
}

void ApplyPendingAttentionUnhide(bool allowSuppression) {
    auto pending = TakePendingAttentionUnhide();
    if (!pending.timerId ||
        !MotionPolicy::CanDeliver(pending.identity, CurrentAttentionIdentity(),
                                  g_unloading.load())) {
        return;
    }

    auto group = reinterpret_cast<void*>(pending.match.group);
    auto it = g_attentionBursts.find(group);
    if (allowSuppression && it != g_attentionBursts.end() &&
        pending.match.Suppress(
            reinterpret_cast<std::uintptr_t>(it->first),
            !AttentionRevealRunning(it->second, GetTickCount64()))) {
        return;
    }
    TrayUI_Unhide_Native(reinterpret_cast<void*>(pending.identity.tray),
                         pending.flags, pending.request);
}

void WINAPI TrayUI_Unhide_Hook(void* pThis, int flags, int request) {
    if (request != kUnhideRequestAttention || !AttentionRevealEnabled()) {
        TrayUI_Unhide_Native(pThis, flags, request);
        return;
    }
    auto identity = CurrentAttentionIdentity();
    if (!identity.tray ||
        identity.tray != reinterpret_cast<std::uintptr_t>(pThis)) {
        TrayUI_Unhide_Native(pThis, flags, request);
        return;
    }
    if (t_pendingAttentionUnhide.timerId) {
        // Overlapping requests cannot be matched reliably.
        ApplyPendingAttentionUnhide(false);
        if (!MotionPolicy::CanDeliver(identity, CurrentAttentionIdentity(),
                                      g_unloading.load())) {
            return;
        }
        TrayUI_Unhide_Native(pThis, flags, request);
        return;
    }
    UINT_PTR timer = SetTimer(reinterpret_cast<HWND>(identity.window), NextId(),
                              USER_TIMER_MINIMUM, nullptr);
    if (!timer) {
        TrayUI_Unhide_Native(pThis, flags, request);
        return;
    }
    t_pendingAttentionUnhide = {identity, {}, flags, request, timer};
}

void WINAPI CTaskBtnGroup_NotifyFlashingChange_Hook(void* pThis,
                                                    void* taskItem) {
    if (!AttentionRevealEnabled()) {
        CTaskBtnGroup_NotifyFlashingChange_Original(pThis, taskItem);
        return;
    }

    const auto identity = CurrentAttentionIdentity();
    if (!identity.tray) {
        CTaskBtnGroup_NotifyFlashingChange_Original(pThis, taskItem);
        return;
    }
    const ULONGLONG now = GetTickCount64();
    PruneAttentionBursts(now);
    auto [it, newBurst] = g_attentionBursts.try_emplace(pThis);
    if (newBurst) {
        it->second.revealStart = now;
    }
    it->second.lastChange = now;
    auto& pending = t_pendingAttentionUnhide;
    if (pending.timerId && pending.identity == identity) {
        pending.match.Observe(reinterpret_cast<std::uintptr_t>(pThis));
        if (pending.match.ambiguous ||
            AttentionRevealRunning(it->second, now)) {
            ApplyPendingAttentionUnhide(false);
        }
    }

    CTaskBtnGroup_NotifyFlashingChange_Original(pThis, taskItem);

    // A group that stopped flashing starts a new burst with its next flash.
    if (MotionPolicy::CanDeliver(identity, CurrentAttentionIdentity(),
                                 g_unloading.load()) &&
        !CTaskBtnGroup_IsFlashing_Original(pThis)) {
        g_attentionBursts.erase(pThis);
    }
}

BOOL WINAPI CTaskBtnGroup_IsFlashing_Hook(void* pThis) {
    const BOOL flashing = CTaskBtnGroup_IsFlashing_Original(pThis);
    if (!flashing || !t_inShouldAutoHideTray || !AttentionRevealEnabled()) {
        return flashing;
    }

    // Unknown groups retain native behavior until a change identifies them.
    auto it = g_attentionBursts.find(pThis);
    if (it == g_attentionBursts.end() ||
        AttentionRevealRunning(it->second, GetTickCount64())) {
        return flashing;
    }
    t_attentionReleased = true;
    return FALSE;
}

bool WINAPI TrayUI__ShouldAutoHideTray_Hook(void* pThis, void* telemetry) {
    const bool previousCheck =
        std::exchange(t_inShouldAutoHideTray,
                      AttentionRevealEnabled() &&
                          IsTrayUiPointerFor(pThis, g_primary.unhideThis));
    const bool previousRelease = std::exchange(t_attentionReleased, false);
    const bool shouldHide =
        TrayUI__ShouldAutoHideTray_Original(pThis, telemetry);
    t_inShouldAutoHideTray = previousCheck;
    if (shouldHide && t_attentionReleased) {
        Trace(L"attention reveal over: hide while a button flashes");
    }
    t_attentionReleased = previousRelease;
    return shouldHide;
}

// -----------------------------------------------------------------------------
// Auto-hide delays.
// -----------------------------------------------------------------------------

using SetTimer_t = decltype(&SetTimer);
SetTimer_t SetTimer_Original = nullptr;

UINT_PTR WINAPI SetTimer_Hook(HWND hWnd,
                              UINT_PTR nIDEvent,
                              UINT uElapse,
                              TIMERPROC lpTimerFunc) {
    if (g_ready.delays && hWnd &&
        (nIDEvent == kTrayUITimerHide || nIDEvent == kTrayUITimerUnhide) &&
        !g_unloading.load(std::memory_order_acquire) && IsTaskbarWindow(hWnd)) {
        const int delay = nIDEvent == kTrayUITimerUnhide
                              ? g_settings.unhideDelayMs
                              : g_settings.hideDelayMs;
        if (delay > 0) {
            uElapse = static_cast<UINT>(delay);
        }
    }

    return SetTimer_Original(hWnd, nIDEvent, uElapse, lpTimerFunc);
}

// -----------------------------------------------------------------------------
// UI-thread helpers.
// -----------------------------------------------------------------------------

void ApplyInitialStateOnUiThread(HWND window);

// Dispatch is serialized: initialization, retry worker, then unload after
// joining the worker. Only a one-use id and generation cross the queue.
bool DispatchWindowWork(HWND window, UINT_PTR cleanupGeneration = 0) {
    static const UINT message =
        RegisterWindowMessageW(L"Windhawk.MotionDispatch." WH_MOD_ID);
    static std::atomic<UINT_PTR> requested{0};
    static std::atomic<UINT_PTR> completed{0};
    DWORD pid = 0;
    DWORD thread = GetWindowThreadProcessId(window, &pid);
    if (!message || !thread || pid != GetCurrentProcessId()) {
        return false;
    }
    if (thread == GetCurrentThreadId()) {
        if (cleanupGeneration) {
            CleanupWindow(window, cleanupGeneration, false);
            return !Generation(window);
        }
        ApplyInitialStateOnUiThread(window);
        return Generation(window) != 0;
    }
    HHOOK hook = SetWindowsHookExW(
        WH_CALLWNDPROC,
        [](int code, WPARAM wParam, LPARAM lParam) -> LRESULT {
            UiCallback active;
            if (code == HC_ACTION) {
                const auto* call = reinterpret_cast<const CWPSTRUCT*>(lParam);
                UINT_PTR id = call->wParam;
                if (call->message == message && id &&
                    requested.compare_exchange_strong(id, 0) &&
                    OwnsWindow(call->hwnd) && IsTaskbarWindow(call->hwnd)) {
                    const UINT_PTR generation = call->lParam;
                    if (generation && g_unloading) {
                        CleanupWindow(call->hwnd, generation, false);
                        if (!Generation(call->hwnd)) {
                            completed.store(id);
                        }
                    } else if (!generation && !g_unloading) {
                        ApplyInitialStateOnUiThread(call->hwnd);
                        if (Generation(call->hwnd)) {
                            completed.store(id);
                        }
                    }
                }
            }
            return CallNextHookEx(nullptr, code, wParam, lParam);
        },
        nullptr, thread);
    if (!hook) {
        return false;
    }
    const UINT_PTR id = NextId();
    requested.store(id);
    if (cleanupGeneration) {
        SendMessageW(window, message, id,
                     static_cast<LPARAM>(cleanupGeneration));
    } else {
        // A retry must not wait indefinitely for an unresponsive taskbar.
        // A late receiver sees a cancelled id. An already running callback
        // owns no caller memory and is drained before the DLL is released.
        constexpr UINT kInitTimeoutMs = 2000;
        SendMessageTimeoutW(window, message, id, 0,
                            SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, kInitTimeoutMs,
                            nullptr);
    }
    requested.store(0);
    if (!UnhookWindowsHookEx(hook)) {
        g_detachFailed = true;
    }
    return completed.load() == id;
}

std::vector<HWND> EnumerateTaskbars() {
    std::vector<HWND> result;

    EnumWindows(
        [](HWND hWnd, LPARAM lParam) -> BOOL {
            DWORD pid = 0;
            GetWindowThreadProcessId(hWnd, &pid);
            if (pid != GetCurrentProcessId() || !IsTaskbarWindow(hWnd)) {
                return TRUE;
            }

            reinterpret_cast<std::vector<HWND>*>(lParam)->push_back(hWnd);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&result));

    return result;
}

// Brings the content to the resting state matching the taskbar's current
// position. Also repairs leftovers of earlier versions (a translation stuck
// mid-way, or an OpacityTransition).
void ApplyInitialStateOnUiThread(HWND hWnd) {
    if (!IsTaskbarWindow(hWnd) || !TrackWindow(hWnd)) {
        return;
    }

    const auto generation = Generation(hWnd);
    if (!g_slideIds.contains(hWnd)) {
        RemovePropW(hWnd, kRevealAnimatingProperty);
        RemovePropW(hWnd, kHideAnimatingProperty);
    }
    if (IsPrimaryTaskbarWindow(hWnd)) {
        // Drop any readiness marker left by an interrupted prior load. The
        // WndProc hook republishes it only after discovering this TrayUI.
        RemovePropW(hWnd, kPanelBridgeReadyProperty);
        if (g_ready.edge) {
            SendMessageW(hWnd, WM_NULL, 0, 0);
        }
        StartEdgePoll(hWnd);
    }
    if (!generation || Generation(hWnd) != generation ||
        !OwnsWindow(GetTaskbarDispatchWindow(hWnd)) ||
        g_unloading || PendingKindFor(hWnd) || g_syncHide.active) {
        return;
    }

    MotionTarget target = GetTaskbarMotionTarget(hWnd);
    if (Generation(hWnd) != generation || g_unloading) {
        return;
    }
    const bool hidden = IsTaskbarHiddenOnScreen(hWnd);
    Trace(L"load: taskbar %p hidden=%d target=%d (%s)", hWnd, hidden,
          static_cast<bool>(target), target ? L"ok" : g_targetFailure);

    if (!target) {
        return;
    }

    try {
        target.element.OpacityTransition(nullptr);
    } catch (...) {
    }
    if (Generation(hWnd) == generation && !g_unloading) {
        SetRestingState(hWnd, target.element, !hidden);
    }
}

UINT g_cleanupMessage = 0;

void CleanupWindow(HWND window, UINT_PTR generation, bool destroying) {
    if (!generation || Generation(window) != generation) {
        return;
    }
    // Keep a tombstone during COM calls so nested messages cannot reattach.
    g_generations[window] = 0;
    RemovePropW(window, kRevealAnimatingProperty);
    RemovePropW(window, kHideAnimatingProperty);
    g_slideIds.erase(window);
    const bool removed =
        RemoveWindowSubclass(window, MotionSubclass, generation);
    if (!removed && !destroying) {
        Wh_Log(L"failed to detach motion subclass from %p", window);
    }
    g_primary.failedLookup = nullptr;
    if (window == g_edgeTaskbar) {
        StopEdgePoll();
    }
    if (window == g_primary.window) {
        ResetPrimaryTrayUi(window, L"window cleanup");
    }
    if (g_syncHide.active && g_syncHide.hWnd == window &&
        g_syncHide.generation == generation) {
        g_syncHide.revealRequested = false;
    }
    CancelPendingAnimation(window);
    StopScalePop(window);
    if (!destroying && OwnsWindow(GetTaskbarDispatchWindow(window))) {
        if (auto target = GetTaskbarMotionTarget(window)) {
            SetRestingState(window, target.element, true);
        }
    }
    g_rendered.erase(window);
    g_compositors.erase(window);
    if (!removed && !destroying) {
        g_generations[window] = generation;
        return;
    }
    g_generations.erase(window);
    std::lock_guard lock(g_ownerMutex);
    auto it = g_owners.find(window);
    if (it != g_owners.end() && it->second.generation == generation) {
        g_owners.erase(it);
    }
}

// HWND timers use no DLL callback. Late WM_TIMER messages carry only an
// opaque id and cannot invoke a removed subclass or consume another request.
LRESULT CALLBACK MotionSubclass(HWND window,
                                UINT message,
                                WPARAM wParam,
                                LPARAM lParam,
                                UINT_PTR generation,
                                DWORD_PTR) {
    UiCallback active;
    if (Generation(window) == generation) {
        if (message == WM_NCDESTROY) {
            CleanupWindow(window, generation, true);
        } else if (message == g_cleanupMessage && g_unloading &&
                   wParam == generation) {
            CleanupWindow(window, generation, false);
            return 1;
        } else if (window == g_edgeTaskbar && !g_unloading && message &&
                   message == EdgeChangedMessage()) {
            if (!CurrentEdgeRequest(window)) {
                if (g_edgeWatch.mode == EdgeMode::Native) {
                    InvalidateEdge(window);
                }
            } else if (!g_edgeWatch.verifying && !g_edgeWatch.inactiveDesktop &&
                       !g_edgeWatch.displayOff) {
                const auto request = g_edgeWatch.request;
                const bool verified = VerifyNativeEdge(window);
                if (generation == Generation(window) && window == g_edgeTaskbar &&
                    request == g_edgeWatch.request && !g_unloading) {
                    if (!verified) {
                        ++g_edgeWatch.rejected;
                    }
                    ReconcileEdge(window, verified);
                }
            }
            return 0;
        } else if (window == g_edgeTaskbar && !g_unloading &&
                   (message == WM_WINDOWPOSCHANGING || PlacementChanged(message))) {
            if (message == WM_DISPLAYCHANGE) {
                g_edgeWatch.displayOff = false;
            }
            InvalidateEdge(window);
        } else if (window == g_edgeTaskbar && !g_unloading &&
                   message == WM_POWERBROADCAST) {
            EdgePowerChange(window, wParam, lParam);
        } else if (message == WM_TIMER && wParam && !lParam && !g_unloading) {
            if (window == g_edgeTaskbar && wParam == g_edgeWatch.recoveryTimer) {
                CheckPowerPause(window);
                return 0;
            }
            if (window == g_edgeTaskbar && wParam == g_edgePollTimer) {
                EdgePollTimerProc();
                return 0;
            }
            if (window == g_pendingPanelResume.taskbar &&
                wParam == g_pendingPanelResume.timerId) {
                // Timer messages are intercepted before TrayUI::WndProc.
                // Refresh its identity before consuming a saved interface.
                SendMessageW(window, WM_NULL, 0, 0);
                return CompletePanelResume(g_primary.wndProcThis, window,
                                           wParam);
            }
            if (wParam == t_pendingAttentionUnhide.timerId &&
                window == reinterpret_cast<HWND>(
                              t_pendingAttentionUnhide.identity.window)) {
                SendMessageW(window, WM_NULL, 0, 0);
                if (wParam == t_pendingAttentionUnhide.timerId &&
                    Generation(window) == generation) {
                    ApplyPendingAttentionUnhide(true);
                }
                return 0;
            }
            if (AnimationTimerProc(window, wParam)) {
                return 0;
            }
        }
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

bool InitializeTaskbars() {
    bool complete = true;
    auto windows = EnumerateTaskbars();
    for (HWND window : windows) {
        if (g_unloading || !DispatchWindowWork(window)) {
            complete = false;
            continue;
        }
        std::lock_guard lock(g_ownerMutex);
        if (!g_owners.contains(window)) {
            complete = false;
        }
    }
    return complete && !windows.empty();
}

void CleanupTrackedWindows() {
    std::unordered_map<HWND, WindowOwner> owners;
    {
        std::lock_guard lock(g_ownerMutex);
        owners = g_owners;
    }
    for (auto const& [window, owner] : owners) {
        DWORD pid = 0;
        if (GetWindowThreadProcessId(window, &pid) == owner.thread &&
            pid == GetCurrentProcessId()) {
            SendMessageW(window, g_cleanupMessage, owner.generation, 0);
            bool stillTracked = false;
            {
                std::lock_guard lock(g_ownerMutex);
                auto it = g_owners.find(window);
                stillTracked = it != g_owners.end() &&
                               it->second.generation == owner.generation;
            }
            // A subclass above ours can swallow registered messages.
            if (stillTracked &&
                GetWindowThreadProcessId(window, &pid) == owner.thread &&
                pid == GetCurrentProcessId()) {
                DispatchWindowWork(window, owner.generation);
            }
        }
    }
    size_t remaining = 0;
    {
        std::lock_guard lock(g_ownerMutex);
        remaining = g_owners.size();
    }
    if (!remaining) {
        Trace(L"cleanup complete");
    } else {
        g_detachFailed = true;
        Wh_Log(L"cleanup incomplete for %zu taskbar windows", remaining);
    }
}

// -----------------------------------------------------------------------------
// Settings and hooks.
// -----------------------------------------------------------------------------

void LoadSettings() {
    LPCWSTR profile = Wh_GetStringSetting(L"motionProfile");
    g_settings.profile = MotionProfile::Smooth;
    if (profile && _wcsicmp(profile, L"expressive") == 0) {
        g_settings.profile = MotionProfile::Expressive;
    } else if (profile && _wcsicmp(profile, L"expressiveScale") == 0) {
        g_settings.profile = MotionProfile::ExpressiveScale;
    }
    if (profile) {
        Wh_FreeStringSetting(profile);
    }

    g_settings.revealDurationMs =
        std::clamp(Wh_GetIntSetting(L"revealDurationMs"), 60, 1000);
    g_settings.expressiveOvershoot =
        std::clamp(Wh_GetIntSetting(L"expressiveOvershoot"), 0, 16);
    g_settings.scaleBouncePercent =
        std::clamp(Wh_GetIntSetting(L"scaleBouncePercent"), 0, 15);
    g_settings.scalePopDurationMs =
        std::clamp(Wh_GetIntSetting(L"scalePopDurationMs"), 150, 2000);
    g_settings.scalePopBounceX100 =
        std::clamp(Wh_GetIntSetting(L"scalePopBounceX100"), 0, 60);
    g_settings.hideDurationMs =
        std::clamp(Wh_GetIntSetting(L"hideDurationMs"), 60, 1000);
    g_settings.fadeHidden = Wh_GetIntSetting(L"fadeHidden") != 0;
    g_settings.unhideDelayMs =
        std::clamp(Wh_GetIntSetting(L"unhideDelayMs"), 0, 2000);
    g_settings.hideDelayMs =
        std::clamp(Wh_GetIntSetting(L"hideDelayMs"), 0, 5000);
    g_settings.attentionRevealMs =
        std::clamp(Wh_GetIntSetting(L"attentionRevealMs"), 0, 60000);
    g_settings.revealAlongWholeEdge =
        Wh_GetIntSetting(L"revealAlongWholeEdge") != 0;
    g_settings.respectSystemAnimations =
        Wh_GetIntSetting(L"respectSystemAnimations") != 0;
    g_settings.traceToFile = Wh_GetIntSetting(L"traceToFile") != 0;
}

// Resolve addresses separately from hook registration. Retries only write
// this private table. Published addresses and trampolines are immutable.
struct TaskbarSymbols {
    decltype(CTaskBand_ITaskListWndSite_vftable) primarySite = nullptr;
    decltype(CSecondaryTaskBand_ITaskListWndSite_vftable) secondarySite =
        nullptr;
    decltype(CTaskBand_GetTaskbarHost_Original) primaryHost = nullptr;
    decltype(TaskbarHost_FrameHeight_Original) frameHeight = nullptr;
    decltype(CSecondaryTaskBand_GetTaskbarHost_Original) secondaryHost =
        nullptr;
    decltype(std__Ref_count_base__Decref_Original) decref = nullptr;
    decltype(TrayUI_SlideWindow_Original) slide = nullptr;
    decltype(TrayUI__Hide_Original) hide = nullptr;
    decltype(TrayUI_Unhide_Original) unhide = nullptr;
    decltype(TrayUI_WndProc_Original) wndProc = nullptr;
    decltype(TrayUI__ShouldAutoHideTray_Original) shouldHide = nullptr;
    decltype(CTaskBtnGroup_IsFlashing_Original) flashing = nullptr;
    decltype(CTaskBtnGroup_NotifyFlashingChange_Original) notify = nullptr;
};

struct HookRegistrations {
    bool setTimer = false;
    bool slide = false;
    bool wndProc = false;
    bool hide = false;
    bool shouldHide = false;
    bool flashing = false;
    bool notify = false;
    bool unhide = false;
};

HMODULE g_taskbarModule = nullptr;
TaskbarSymbols g_symbols;
HookRegistrations g_registered;
bool g_operationsPending = false;
bool g_uiInitialized = false;

// Windhawk writes the trampoline into *pOriginalFunction later during
// Wh_ApplyHookOperations(), so the pointer passed here MUST be a persistent
// global variable (never a local stack variable).
template <typename Function>
void RegisterOnce(Function target,
                  Function hook,
                  Function& original,
                  bool& registered) {
    if (!target || registered || g_unloading) {
        return;
    }
    if (WindhawkUtils::SetFunctionHook(target, hook, &original)) {
        registered = true;
        g_operationsPending = true;
    } else {
        Wh_Log(L"hook registration failed at %p",
               reinterpret_cast<void*>(target));
    }
}

void HookTaskbarSymbols() {
    RegisterOnce(&SetTimer, SetTimer_Hook, SetTimer_Original,
                 g_registered.setTimer);
    if (!g_taskbarModule) {
        g_taskbarModule = LoadLibraryExW(L"taskbar.dll", nullptr,
                                         LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!g_taskbarModule) {
            Wh_Log(L"couldn't load taskbar.dll");
            return;
        }
        RecordTaskbarImage(g_taskbarModule);
    }
    auto& symbols = g_symbols;
    WindhawkUtils::SYMBOL_HOOK hooks[] = {
        {
            {LR"(const CTaskBand::`vftable'{for `ITaskListWndSite'})"},
            &symbols.primarySite,
            nullptr,
            true,
        },
        {
            {LR"(const CSecondaryTaskBand::`vftable'{for `ITaskListWndSite'})"},
            &symbols.secondarySite,
            nullptr,
            true,
        },
        {
            {LR"(public: virtual class std::shared_ptr<class TaskbarHost> __cdecl CTaskBand::GetTaskbarHost(void)const )"},
            &symbols.primaryHost,
            nullptr,
            true,
        },
        {
            {LR"(public: int __cdecl TaskbarHost::FrameHeight(void)const )"},
            &symbols.frameHeight,
            nullptr,
            true,
        },
        {
            {LR"(public: virtual class std::shared_ptr<class TaskbarHost> __cdecl CSecondaryTaskBand::GetTaskbarHost(void)const )"},
            &symbols.secondaryHost,
            nullptr,
            true,
        },
        {
            {LR"(public: void __cdecl std::_Ref_count_base::_Decref(void))"},
            &symbols.decref,
            nullptr,
            true,
        },
        {
            {LR"(public: virtual void __cdecl TrayUI::SlideWindow(struct HWND__ *,struct tagRECT const *,struct HMONITOR__ *,bool,bool))"},
            &symbols.slide,
            nullptr,
            true,
        },
        {
            {LR"(public: void __cdecl TrayUI::_Hide(void))"},
            &symbols.hide,
            nullptr,
            true,
        },
        {
            {LR"(public: virtual void __cdecl TrayUI::Unhide(enum TrayCommon::TrayUnhideFlags,enum TrayCommon::UnhideRequest))"},
            &symbols.unhide,
            nullptr,
            true,
        },
        {
            {LR"(public: virtual __int64 __cdecl TrayUI::WndProc(struct HWND__ *,unsigned int,unsigned __int64,__int64,bool *))"},
            &symbols.wndProc,
            nullptr,
            true,
        },
        {
            {LR"(public: bool __cdecl TrayUI::_ShouldAutoHideTray(class AutoHideTelemetry::TaskbarAutoHideTelemetry::AutoHideOnTaskbarHide))"},
            &symbols.shouldHide,
            nullptr,
            true,
        },
        {
            {LR"(public: virtual int __cdecl CTaskBtnGroup::IsFlashing(void))"},
            &symbols.flashing,
            nullptr,
            true,
        },
        {
            {LR"(public: virtual void __cdecl CTaskBtnGroup::NotifyFlashingChange(struct ITaskItem *))"},
            &symbols.notify,
            nullptr,
            true,
        },
    };

    if (!WindhawkUtils::HookSymbols(g_taskbarModule, hooks, ARRAYSIZE(hooks))) {
        Wh_Log(L"taskbar.dll symbol lookup incomplete");
    }
    if (g_unloading) {
        return;
    }
    if (symbols.frameHeight &&
        !TaskbarElementOffset(static_cast<const BYTE*>(symbols.frameHeight))) {
        Wh_Log(L"unknown FrameHeight ABI, keeping native slide");
    }
    if (!TaskbarHost_FrameHeight_Original && symbols.decref &&
        TaskbarElementOffset(static_cast<const BYTE*>(symbols.frameHeight))) {
        TaskbarHost_FrameHeight_Original = symbols.frameHeight;
        std__Ref_count_base__Decref_Original = symbols.decref;
    }
    if (TaskbarHost_FrameHeight_Original) {
        if (!CTaskBand_GetTaskbarHost_Original && symbols.primarySite &&
            symbols.primaryHost) {
            CTaskBand_ITaskListWndSite_vftable = symbols.primarySite;
            CTaskBand_GetTaskbarHost_Original = symbols.primaryHost;
        }
        if (!CSecondaryTaskBand_GetTaskbarHost_Original &&
            symbols.secondarySite && symbols.secondaryHost) {
            CSecondaryTaskBand_ITaskListWndSite_vftable = symbols.secondarySite;
            CSecondaryTaskBand_GetTaskbarHost_Original = symbols.secondaryHost;
        }
        if (CTaskBand_GetTaskbarHost_Original ||
            CSecondaryTaskBand_GetTaskbarHost_Original) {
            RegisterOnce(symbols.slide, TrayUI_SlideWindow_Hook,
                         TrayUI_SlideWindow_Original, g_registered.slide);
        }
    }
    if (symbols.unhide && symbols.wndProc) {
        if (!TrayUI_Unhide_Original) {
            TrayUI_Unhide_Original = symbols.unhide;
        }
        RegisterOnce(symbols.wndProc, TrayUI_WndProc_Hook,
                     TrayUI_WndProc_Original, g_registered.wndProc);
        RegisterOnce(symbols.hide, TrayUI__Hide_Hook, TrayUI__Hide_Original,
                     g_registered.hide);
        if (symbols.shouldHide && symbols.flashing && symbols.notify) {
            RegisterOnce(symbols.shouldHide, TrayUI__ShouldAutoHideTray_Hook,
                         TrayUI__ShouldAutoHideTray_Original,
                         g_registered.shouldHide);
            RegisterOnce(symbols.flashing, CTaskBtnGroup_IsFlashing_Hook,
                         CTaskBtnGroup_IsFlashing_Original,
                         g_registered.flashing);
            RegisterOnce(symbols.notify,
                         CTaskBtnGroup_NotifyFlashingChange_Hook,
                         CTaskBtnGroup_NotifyFlashingChange_Original,
                         g_registered.notify);
            RegisterOnce(TrayUI_Unhide_Original, TrayUI_Unhide_Hook,
                         TrayUI_Unhide_Native, g_registered.unhide);
        }
    }
}

// Called after Windhawk applies init hooks, or after a successful explicit
// apply on the retry thread. Never publish a partially installed feature.
void PublishCapabilities() {
    g_operationsPending = false;
    const bool primary =
        TrayUI_SlideWindow_Original && CTaskBand_GetTaskbarHost_Original;
    const bool secondary = TrayUI_SlideWindow_Original &&
                           CSecondaryTaskBand_GetTaskbarHost_Original;
    const bool edge = TrayUI_WndProc_Original && TrayUI_Unhide_Original;
    const bool panel =
        edge && TrayUI__Hide_Original && g_panelSessionClosedMessage.load();
    const bool attention = edge && TrayUI_Unhide_Native &&
                           TrayUI__ShouldAutoHideTray_Original &&
                           CTaskBtnGroup_IsFlashing_Original &&
                           CTaskBtnGroup_NotifyFlashingChange_Original;
    const bool initialize =
        (primary || secondary || edge) &&
        (!g_uiInitialized || primary != g_ready.primaryMotion ||
         secondary != g_ready.secondaryMotion || edge != g_ready.edge ||
         panel != g_ready.panel);
    g_ready.primaryMotion = primary;
    g_ready.secondaryMotion = secondary;
    g_ready.edge = edge;
    g_ready.panel = panel;
    g_ready.attention = attention;
    g_ready.delays = SetTimer_Original != nullptr;
    if (initialize && !g_unloading) {
        g_uiInitialized = InitializeTaskbars();
    }
    Trace(
        L"motion primary=%d secondary=%d edge=%d panel=%d attention=%d delays=%d ui=%d",
        primary, secondary, edge, panel, attention, g_ready.delays.load(),
        g_uiInitialized);
}

bool NeedsRetry() {
    const bool abiUnknown =
        g_symbols.frameHeight &&
        !TaskbarElementOffset(static_cast<const BYTE*>(g_symbols.frameHeight));
    const bool needMotion =
        !abiUnknown && (!g_ready.primaryMotion || !g_ready.secondaryMotion);
    return needMotion || !g_ready.edge ||
           (g_panelSessionClosedMessage.load() && !g_ready.panel) ||
           (g_settings.attentionRevealMs && !g_ready.attention) ||
           !g_ready.delays || (g_ready.edge && !g_uiInitialized);
}

// Symbol retry after transient download, registration or apply failures.

constexpr DWORD kSymbolRetryDelaysMs[] = {10000, 30000, 60000};
constexpr DWORD kSymbolRetryIntervalMs = 120000;
// About two hours of retries in total.
constexpr int kSymbolRetryMaxAttempts = 62;

HANDLE g_symbolRetryStop = nullptr;
HANDLE g_symbolRetryThread = nullptr;

DWORD WINAPI SymbolRetryThread(LPVOID) {
    for (int attempt = 1; attempt <= kSymbolRetryMaxAttempts; attempt++) {
        const DWORD delayMs =
            attempt <= static_cast<int>(std::size(kSymbolRetryDelaysMs))
                ? kSymbolRetryDelaysMs[attempt - 1]
                : kSymbolRetryIntervalMs;
        if (WaitForSingleObject(g_symbolRetryStop, delayMs) != WAIT_TIMEOUT) {
            return 0;
        }

        HookTaskbarSymbols();
        if (WaitForSingleObject(g_symbolRetryStop, 0) != WAIT_TIMEOUT) {
            return 0;
        }
        if (g_operationsPending && !Wh_ApplyHookOperations()) {
            Wh_Log(L"could not apply pending hooks, retrying");
            continue;
        }
        PublishCapabilities();
        if (!NeedsRetry()) {
            return 0;
        }
    }
    Trace(L"symbol retry: giving up");
    return 0;
}

bool StartSymbolRetry() {
    g_symbolRetryStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_symbolRetryStop) {
        return false;
    }
    g_symbolRetryThread =
        CreateThread(nullptr, 0, SymbolRetryThread, nullptr, 0, nullptr);
    if (!g_symbolRetryThread) {
        CloseHandle(g_symbolRetryStop);
        g_symbolRetryStop = nullptr;
        return false;
    }
    return true;
}

void StopSymbolRetry() {
    if (g_symbolRetryThread) {
        SetEvent(g_symbolRetryStop);
        WaitForSingleObject(g_symbolRetryThread, INFINITE);
        CloseHandle(g_symbolRetryThread);
        g_symbolRetryThread = nullptr;
    }
    if (g_symbolRetryStop) {
        CloseHandle(g_symbolRetryStop);
        g_symbolRetryStop = nullptr;
    }
}

}  // namespace

BOOL Wh_ModInit() {
    if (g_detachFailed) {
        Wh_Log(L"Previous callback cleanup failed. Restart Explorer before reload.");
        return FALSE;
    }
    LoadSettings();
    g_unloading.store(false, std::memory_order_release);
    // Windhawk may reuse the mapped DLL across reloads; clear hook state.
    g_registered = {};
    g_symbols = {};
    g_operationsPending = false;
    g_uiInitialized = false;
    g_ready.primaryMotion = false;
    g_ready.secondaryMotion = false;
    g_ready.edge = false;
    g_ready.panel = false;
    g_ready.attention = false;
    g_ready.delays = false;
    g_taskbarCode.clear();
    g_taskbarImageBegin = 0;
    g_taskbarImageEnd = 0;
    CTaskBand_ITaskListWndSite_vftable = nullptr;
    CSecondaryTaskBand_ITaskListWndSite_vftable = nullptr;
    CTaskBand_GetTaskbarHost_Original = nullptr;
    CSecondaryTaskBand_GetTaskbarHost_Original = nullptr;
    TaskbarHost_FrameHeight_Original = nullptr;
    std__Ref_count_base__Decref_Original = nullptr;
    TrayUI_SlideWindow_Original = nullptr;
    TrayUI__Hide_Original = nullptr;
    TrayUI_Unhide_Original = nullptr;
    TrayUI_Unhide_Native = nullptr;
    TrayUI_WndProc_Original = nullptr;
    TrayUI__ShouldAutoHideTray_Original = nullptr;
    CTaskBtnGroup_IsFlashing_Original = nullptr;
    CTaskBtnGroup_NotifyFlashingChange_Original = nullptr;
    SetTimer_Original = nullptr;
    g_nextId.store(GetTickCount64());
    g_cleanupMessage =
        RegisterWindowMessageW(L"Windhawk.MotionCleanup." WH_MOD_ID);
    if (!g_cleanupMessage) {
        return FALSE;
    }
    const UINT sessionClosedMessage =
        RegisterWindowMessageW(kPanelSessionClosedMessageName);
    g_panelSessionClosedMessage.store(sessionClosedMessage,
                                      std::memory_order_release);

    Trace(L"v" WH_MOD_VERSION L" init");
    if (!sessionClosedMessage) {
        Trace(L"panel bridge: could not register session-close message (%lu)",
              GetLastError());
    }

    HookTaskbarSymbols();
    return TRUE;
}

void Wh_ModAfterInit() {
    PublishCapabilities();
    if (NeedsRetry() && !StartSymbolRetry()) {
        Wh_Log(L"could not start symbol retry, keeping available capabilities");
    }
}

void Wh_ModBeforeUninit() {
    g_unloading.store(true, std::memory_order_release);
    StopSymbolRetry();
    CleanupTrackedWindows();
    constexpr DWORD kDrainIntervalMs = 1;
    while (g_uiCallbacks.load()) {
        Sleep(kDrainIntervalMs);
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
    if (g_taskbarModule) {
        FreeLibrary(std::exchange(g_taskbarModule, nullptr));
    }
    Trace(L"uninit");
}

BOOL Wh_ModSettingsChanged(BOOL* bReload) {
    // Reload so cleanup restores the content and init re-applies the resting
    // state with the new settings.
    *bReload = TRUE;
    return TRUE;
}
