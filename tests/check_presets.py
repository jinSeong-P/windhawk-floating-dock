"""Check the four importable Windhawk presets against the Helpers contract."""

import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PRESETS = ROOT / "styler-presets"
HELPERS = ROOT / "mods" / "floating-dock-helpers.wh.cpp"


def unique_keys(pairs):
    settings = {}
    for key, value in pairs:
        if key in settings:
            raise ValueError(f"duplicate preset key: {key}")
        settings[key] = value
    return settings


def check_file(name, expected):
    settings = json.loads(
        (PRESETS / name).read_text(encoding="utf-8"), object_pairs_hook=unique_keys
    )
    errors = []
    for key in sorted(settings.keys() | expected.keys()):
        if key not in expected:
            errors.append(f"unexpected {key}")
        elif key not in settings:
            errors.append(f"missing {key}")
        elif type(settings[key]) is not type(expected[key]) or settings[key] != expected[key]:
            errors.append(f"{key}: expected {expected[key]!r}, got {settings[key]!r}")
    if errors:
        raise ValueError(name + "\n" + "\n".join(errors))


def style(settings, index, target, *values):
    prefix = f"controlStyles[{index}]"
    settings[f"{prefix}.target"] = target
    for number, value in enumerate(values):
        settings[f"{prefix}.styles[{number}]"] = value


def function_body(source, signature):
    # These functions have the closing brace at column zero.
    start = source.index(signature)
    return source[start:source.index("\n}", start)]


def require_order(body, *operations):
    position = 0
    for operation in operations:
        found = body.find(operation, position)
        if found < 0:
            raise ValueError(f"{body.splitlines()[0]} missing or misordered {operation}")
        position = found + len(operation)


def check_safety(helpers, motion):
    for source in (helpers, motion):
        search = function_body(source, "void* FindTaskListWndSite(")
        require_order(search, "ReadProcessMemory(", "index < slots.size()", "slots[index]")
        shutdown = function_body(source, "void Wh_ModBeforeUninit()")
        require_order(shutdown, "g_unloading.store(true", "StopSymbolRetry()", "g_uiCallbacks.load()")
        require_order(function_body(source, "void Wh_ModUninit()"),
                      "g_detachFailed", "GET_MODULE_HANDLE_EX_FLAG_PIN", "FreeLibrary(")

    shift = function_body(helpers, "struct PartShift {")
    if not re.search(r"winrt::weak_ref<FrameworkElement>\s+element\s*;", shift):
        raise ValueError("PartShift must not keep a detached XAML element alive")
    require_order(shift, "std::exchange(*this", "saved.element.get()", "saved.Owns(part)",
                  "current.TranslateX(saved.originalX)")
    owner = function_body(helpers, "DockPolicy::Ownership RegionOwner() {")
    require_order(owner, "ReadWindowRegion(", "IdentifyOwner(", "EqualRgn", "appliedKey.reset()")
    update = function_body(helpers, "void UpdateIntegratedWindowRegion() {")
    require_order(update, "DeferTaskbarClip(", "HasIntegratedPresetMarker(", "AcceptSample(",
                  "CaptureTaskbarWindowRegion(", "RegionOwner()", "CanReuseRegion(",
                  "AddRoundedRegion(", "CopyRegion(", "SetWindowRgn(", "if (!success)",
                  "DeleteObject(region)", "DeleteObject(applied)", "if (stale())",
                  "state.appliedKey = key")
    restore = function_body(helpers, "void RestoreIntegratedWindowRegion() {")
    require_order(restore, "appliedKey.reset()", "RegionOwner()", "SetWindowRgn(")

    panel = function_body(helpers, "bool ValidateHeldPanel() {")
    require_order(panel, "CanValidatePanel(", "g_panelRegistry.front()", "kPanelReady",
                  "kPanelEpoch", "kPanelHold", "GetWindowThreadProcessId(", "PanelVisible(",
                  "GetClassNameW(")
    if helpers.count("ReconcilePanels(true)") != 1:
        raise ValueError("Only the panel safety timer may skip full discovery")
    require_order(function_body(helpers, "void CALLBACK PanelTimerProc("), "ReconcilePanels(true)")

    edge = function_body(motion, "void EdgePollTimerProc() {")
    require_order(edge, "ReadTaskbarGeometry(", "Generation(taskbar)", "WindowFromPoint(",
                  "generation == Generation(taskbar)", "g_primary.revision == revision",
                  "SendMessageW(", "!stillCurrent()", "IsTaskbarHiddenOnScreen(",
                  "g_primary.unhideThis", "TrayUI_Unhide_Original(")
    resume = function_body(motion, "LRESULT CompletePanelResume(")
    require_order(resume, "WindowFromPoint(", "g_unloading", "Generation(taskbar) != generation",
                  "pending.trayUiRevision", "IsCurrentUnheldPanelEpoch(", "TrayUI__Hide_Original(")
    if "void*" in function_body(motion, "struct SyncHideState {"):
        raise ValueError("Do not retain a nested native receiver across the hide message pump")


def check_idle_watch(helpers, motion):
    for key in ("EdgeRequest", "NativeFullEdge", "EdgeChanged", "WatchChanged"):
        name = f'L"FloatingDock.{key}.v1"'
        if any(source.count(name) != 1 for source in (helpers, motion)):
            raise ValueError(f"Helpers and Motion must agree on {name}")

    for source in (helpers, motion):
        if not re.search(r"^// @compilerOptions .* -ldwmapi\b", source, re.MULTILINE):
            raise ValueError("Windhawk metadata must link the DWM APIs used by each mod")
        changes = function_body(source, "bool PlacementChanged(")
        for event in ("WM_WINDOWPOSCHANGED", "WM_SHOWWINDOW", "WM_DPICHANGED",
                      "WM_DPICHANGED_AFTERPARENT", "WM_DISPLAYCHANGE"):
            if event not in changes:
                raise ValueError(f"Missing placement wake for {event}")

    eligible = function_body(helpers, "bool NativeEdgeEligible(")
    require_order(eligible, "groupedDock", "nestedTray", "HorizontalAlignment()",
                  "HasIntegratedPresetMarker(", "restorePending", "state.external",
                  "state.applied", "state.hadOriginal", "ReadWindowRegion(",
                  "DeleteObject(", "CanOfferNativeEdge(", "IsTaskbarHiddenOnScreen(")
    publish = function_body(helpers, "void RefreshNativeEdge(")
    require_order(publish, "GetPropW(taskbar, kEdgeRequest)", "NativeEdgeEligible(",
                  "CurrentOwner().generation", "parts != g_partsGeneration",
                  "request != GetPropW(", "SetPropW(taskbar, kNativeFullEdge",
                  "PostMessageW(", "RevokeNativeEdge(")
    require_order(function_body(helpers, "void RevokeNativeEdge("),
                  "RemovePropW(taskbar, kNativeFullEdge)", "SendNotifyMessageW(")
    require_order(function_body(helpers, "void ForgetParts() {"),
                  "RevokeNativeEdge(", "++g_partsGeneration")
    require_order(function_body(helpers, "void ReconcileWatch() try {"),
                  "GetTaskbarDispatchWindow(", "SystemTray.dll", "kPanelReady",
                  "RequestTrayHooks()", "HideCornerTargets()", "RestoreIntegratedWindowRegion()",
                  "EnsureParts()", "RefreshNativeEdge(", "UpdateGroupedLayout(",
                  "RefreshTaskbarPlacement(", "ScheduleWatch(")
    require_order(function_body(helpers, "void PollDragHoverDesktop("),
                  "VK_LBUTTON", "VK_RBUTTON", "inCorner", "IsTaskbarHiddenOnScreen(",
                  "DragZone(", "pressedOutside", "kDragHoverPollMs", "kTrayCommandToggleDesktop")
    dispatch = function_body(helpers, "LRESULT CALLBACK DispatchSubclass(HWND window,")
    require_order(dispatch, "WM_NCDESTROY", "CleanupOnUiThread(", "WatchChangedMessage()",
                  "wp == generation", "PlacementChanged(", "RevealSettledMessage()",
                  "g_watch.dragProbe", "PollDragHoverDesktop(", "g_watch.nextCheck",
                  "ReconcileWatch()", "g_watch.timer", "g_dragHoverTimer")
    require_order(function_body(helpers, "void WINAPI CleanupOnUiThread(PVOID) {"),
                  "RevokeNativeEdge(", "StopUiTimer(g_watch.timer)",
                  "StopUiTimer(g_watch.dragProbe)", "g_watch = {}", "ResetDragHoverDesktop()",
                  "RemoveWindowSubclass(")
    require_order(function_body(helpers, "void Wh_ModBeforeUninit()"),
                  "g_unloading.store(true", "RevokeNativeEdge(", "CleanupMessage()")

    require_order(function_body(motion, "bool UnclippedStrip("), "NativeStrip(",
                  "UnobstructedRow(", "GetWindowRgn(", "GetWindowRgnBox(", "DeleteObject(")
    require_order(function_body(motion, "bool VerifyNativeEdge("),
                  "CurrentEdgeRequest(", "UnclippedStrip(", "WindowFromPoint(",
                  "Generation(window) != generation", "g_primary.revision != revision",
                  "CurrentEdgeRequest(", "ReadTaskbarGeometry(", "AcceptNativeEdge(",
                  "UnclippedStrip(")
    require_order(function_body(motion, "LRESULT WINAPI TrayUI_WndProc_Hook("),
                  "WM_NCDESTROY", "CleanupWindow(", "EdgeMode::Native",
                  "!CurrentEdgeRequest(", "InvalidateEdge(", "EdgeMode::Poll", "StartEdgePoll(")
    require_order(function_body(motion, "void StartEdgePoll(HWND taskbar) {"),
                  "revealAlongWholeEdge", "EVENT_SYSTEM_FOREGROUND",
                  "EVENT_SYSTEM_DESKTOPSWITCH", "RegisterPowerSettingNotification(")
    require_order(function_body(motion, "void StopEdgePoll() {"),
                  "RemovePropW(window, kEdgeRequest)", "RemovePropW(window, kNativeFullEdge)",
                  "KillTimer(window, watch.recoveryTimer)", "UnregisterPowerSettingNotification(",
                  "watch.shown, watch.desktop, watch.foreground", "UnhookWinEvent(",
                  "g_detachFailed = true", "KillTimer(window, g_edgePollTimer)")
    require_order(function_body(motion, "void CleanupWindow(HWND window, UINT_PTR generation, bool destroying) {"),
                  "g_generations[window] = 0", "StopEdgePoll()")
    require_order(function_body(motion, "void Wh_ModBeforeUninit()"),
                  "g_unloading.store(true", "CleanupTrackedWindows()", "g_uiCallbacks.load()")
    require_order(function_body(motion, "void InvalidateEdge(HWND taskbar) {"),
                  "RemovePropW(taskbar, kNativeFullEdge)", "NextId()", "SetPropW(",
                  "ReconcileEdge(", "NotifyWatch(")
    require_order(function_body(motion, "void ReconcileEdge("),
                  "ChooseEdgeMode(", "SetWinEventHook(EVENT_OBJECT_SHOW", "UnclippedStrip(",
                  "UnhookWinEvent(watch.shown)", "watch.recoveryTimer = SetTimer(",
                  "KillTimer(window, g_edgePollTimer)", "SetEdgeMode(mode)",
                  "g_edgePollTimer = SetTimer(", "KillTimer(window, watch.recoveryTimer)")
    require_order(function_body(motion, "void CALLBACK NativeWindowShown("),
                  "UiCallback active", "g_unloading", "EdgeMode::Native", "OBJID_WINDOW",
                  "UnobstructedRow(", "InvalidateEdge(")
    require_order(function_body(motion, "void EdgePowerChange("),
                  "ReadProcessMemory(", "value.setting != kConsoleDisplayState",
                  "value.length != sizeof(DWORD)", "SM_REMOTESESSION",
                  "PBT_APMRESUMEAUTOMATIC", "InvalidateEdge(")
    require_order(function_body(motion, "void CheckPowerPause("),
                  "InactiveDesktop()", "RefreshDisplayPause()", "InvalidateEdge(")
    subclass = function_body(motion, "LRESULT CALLBACK MotionSubclass(HWND window,")
    require_order(subclass, "WM_NCDESTROY", "CleanupWindow(", "EdgeChangedMessage()",
                  "VerifyNativeEdge(", "ReconcileEdge(", "WM_WINDOWPOSCHANGING",
                  "WM_POWERBROADCAST", "g_edgeWatch.recoveryTimer", "CheckPowerPause(",
                  "g_edgePollTimer", "EdgePollTimerProc()")


def check_presets():
    source = HELPERS.read_text(encoding="utf-8")
    if not re.search(r"^- groupedDock: true$", source, re.MULTILINE):
        raise ValueError("Helpers must default to the grouped mac layout")
    gap = re.search(r"^- groupGapDip: (\d+)$", source, re.MULTILINE)
    if not gap or not re.search(rf"\bkGroupGapDip\s*=\s*{gap[1]};", source):
        raise ValueError("unexpected gap default for separate dock and tray")

    def radius(part):
        match = re.search(rf"\bkIntegrated{part}CornerRadiusDip\s*=\s*(\d+)(?:\.0+)?;", source)
        if not match:
            raise ValueError(f"missing {part} radius in Helpers")
        return f"CornerRadius={match[1]}"

    marker = "FloatingDockHelpers.CenteredTray"
    if f'L"{marker}"' not in source:
        raise ValueError("Helpers is missing the integrated layout marker")

    dock = radius("Dock")
    tray = radius("Tray")
    top, bottom = 4, 12
    frame = "Taskbar.TaskbarFrame"
    root = frame + " > Grid#RootGrid"
    common = {"theme": "DockLike", "xamlDiagnosticsHandling": "alert"}
    style(common, 1, "StackPanel#SystemTrayFrameGrid, Grid#SystemTrayFrameGrid",
          "Margin=-4,-8,0,0", "Padding=5,0,0,0", tray)
    style(common, 3, "SystemTray.Stack#ShowDesktopStack", "Margin=0,-4,-3,-4")

    integrated = {
        **common,
        "clickThroughTaskbar": 0,
        "styleConstants[0]": f"DockTopGap={top}",
        "styleConstants[1]": f"DockBottomGap={bottom}",
        "styleConstants[2]": "DockOffset=max((DockContainerWidth-DockRepeaterWidth-6)/2,0)",
        "styleConstants[3]": "TrayGap=0",
    }
    style(integrated, 0, frame, "HorizontalAlignment=Left", "Margin=0")
    style(integrated, 2, root + " > Taskbar.TaskbarBackground > Grid", dock, f"Tag={marker}")
    style(integrated, 4, "SearchUx.SearchUI.SearchIconButton", "Margin=0,$DockTopGap,0,$DockBottomGap")
    check_file("taskbar-styler-mac-26h2.json", integrated)

    separate = {
        **common,
        "clickThroughTaskbar": 1,
        "styleConstants[0]": "",
        "themeResourceVariables[0]": "",
    }
    style(separate, 0, root, dock, f"Margin=6,{top},6,{bottom}", "Padding=2,0,2,0")
    style(separate, 2,
          "Taskbar.ExperienceToggleButton#LaunchListButton[AutomationProperties.AutomationId=StartButton]"
          " > Taskbar.TaskListButtonPanel#ExperienceToggleButtonRootPanel",
          "Width=53", "Padding=2,4,2,4")
    for layout, alignment, margin in [("mac", "Center", "0"), ("left", "Left", "6,0,0,0")]:
        style(separate, 4, frame, f"HorizontalAlignment={alignment}", f"Margin={margin}")
        check_file(f"taskbar-styler-{layout}.json", separate)

    check_file("taskbar-icon-size.json", {
        "TaskbarHeight": 72,
        "IconSize": 28,
        "TaskbarButtonWidth": 52,
        "IconSizeSmall": 16,
        "TaskbarButtonWidthSmall": 32,
    })

    for mod in (ROOT / "mods").glob("*.wh.cpp"):
        text = mod.read_text(encoding="utf-8")
        # A weak reference can expire. Check the result before use.
        if re.search(r"\.get\(\)\s*\.", text):
            raise ValueError(
                f"{mod.name}: weak_ref::get() must not be dereferenced inline"
            )
        # Regression guard: Wh_SetFunctionHook / WindhawkUtils::SetFunctionHook
        # stores the pOriginalFunction pointer and writes to it later during
        # Wh_ApplyHookOperations(). Never pass a local stack variable address!
        if re.search(r"SetFunctionHook\([^;]*&\s*trampoline\b", text):
            raise ValueError(
                f"{mod.name}: SetFunctionHook must write to a persistent global, never a local trampoline"
            )

    # A null check alone cannot keep a weak transform alive between layout passes.
    shift = re.search(r"^struct PartShift \{(.*?)^\};", source, re.MULTILINE | re.DOTALL)
    if not shift or not re.search(
        r"^\s*CompositeTransform\s+transform\s*\{\s*nullptr\s*\};", shift[1], re.MULTILINE
    ):
        raise ValueError("PartShift must retain a strong CompositeTransform initialized to null")

    motion = (ROOT / "mods" / "taskbar-autohide-motion.wh.cpp").read_text(encoding="utf-8")
    check_safety(source, motion)
    check_idle_watch(source, motion)
    print("PASS: 4 presets, hook, WinRT, region, panel, TrayUI, idle watch and teardown guards", flush=True)


if __name__ == "__main__":
    check_presets()
