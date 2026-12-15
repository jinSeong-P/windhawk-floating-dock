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

    print("PASS: 4 presets, including Helpers radii, marker, click-through, "
          "hook and weak_ref safety", flush=True)


if __name__ == "__main__":
    check_presets()
