#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>

#include "policies.h"

namespace {

int g_checks = 0;

void Check(bool passed, const char* description) {
    if (!passed) {
        std::fprintf(stderr, "FAIL: %s\n", description);
        std::exit(EXIT_FAILURE);
    }
    ++g_checks;
}

void TestRegionOwnership() {
    using namespace DockPolicy;
    // Integer ids stand in for region shapes, with zero meaning absent.
    constexpr int original = 1;
    constexpr int a = 2;
    constexpr int b = 3;
    constexpr int c = 4;
    auto equal = [](int left, int right) {
        return left == right;
    };
    auto step = [&](std::optional<int> current, int applied, int candidate) {
        auto owner = IdentifyOwner(original, applied, current, equal);
        return DecideRegion(owner,
                            equal(applied ? applied : original, candidate));
    };
    Check(step(original, 0, a) == Action::Apply, "original to A");
    Check(step(a, a, b) == Action::Apply, "current and applied A, candidate B");
    Check(step(b, b, b) == Action::Skip, "skip duplicate B");
    Check(step(c, b, a) == Action::Yield, "preserve external C");
    Check(step(c, b, b) == Action::Yield,
          "external C when B is requested again");
    Check(step(c, 0, b) == Action::Yield, "external C installed while hidden");
    Check(step(0, b, a) == Action::Yield, "confirmed removal while applied");
    Check(step(0, 0, b) == Action::Yield,
          "confirmed removal of nonempty baseline");
    Check(step(std::nullopt, b, a) == Action::Retry,
          "inconclusive read while applied");
    Check(!RetainAfterRestore(
              IdentifyOwner(original, b, std::optional{0}, equal), false),
          "confirmed removal ends a pending restore");
    Check(RetainAfterRestore(
              IdentifyOwner(original, b, std::optional<int>{}, equal), false),
          "inconclusive read keeps a pending restore");
    Check(IdentifyOwner(0, 0, std::optional{0}, equal) == Ownership::Original,
          "unclipped baseline");
    Check(IdentifyOwner(0, 0, std::optional{c}, equal) == Ownership::External,
          "new external clip");
    Check(DecideRegion(Ownership::Unknown, false) == Action::Retry,
          "query failure cannot authorize a write");
    Check(RetainAfterRestore(Ownership::Unknown, false),
          "retain backup until ownership can be checked");
    Check(RetainAfterRestore(Ownership::Ours, false),
          "failed restore preserves original");
    Check(!RetainAfterRestore(Ownership::Ours, true),
          "successful retry clears pending restoration");
    Check(!RetainAfterRestore(Ownership::External, false),
          "do not schedule a restore over an external region");
}

void TestPartShiftPolicy() {
    using namespace DockPolicy;

    Check(OwnsPartShift(true, true, true, 12.5, 12.5),
          "same element, transform, and TranslateX remain owned");
    Check(!OwnsPartShift(false, true, true, 12.5, 12.5),
          "different element ends ownership");
    Check(!OwnsPartShift(true, false, true, 12.5, 12.5),
          "missing transform ends ownership");
    Check(!OwnsPartShift(true, true, false, 12.5, 12.5),
          "replaced transform ends ownership");
    Check(!OwnsPartShift(true, true, true, 12.5, 15.0),
          "external TranslateX change ends ownership");
    Check(!OwnsPartShift(
              true, true, true,
              std::nextafter(12.5, std::numeric_limits<double>::infinity()),
              12.5),
          "ownership uses exact TranslateX equality");

    Check(ShouldRestorePreviousTransform(true, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0,
                                         0.0, 0.0),
          "restore the previous transform when the replacement is at identity");
    Check(!ShouldRestorePreviousTransform(false, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0,
                                          0.0, 0.0),
          "keep a preexisting CompositeTransform attached");

    Check(!ShouldRestorePreviousTransform(true, 1.1, 1.0, 0.0, 0.0, 0.0, 0.0,
                                          0.0, 0.0),
          "keep the replacement while Motion ScaleX is active");
    Check(!ShouldRestorePreviousTransform(true, std::nextafter(1.0, 2.0), 1.0,
                                          0.0, 0.0, 0.0, 0.0, 0.0, 0.0),
          "identity checks use exact scale equality");
    Check(!ShouldRestorePreviousTransform(true, 1.0, 0.9, 0.0, 0.0, 0.0, 0.0,
                                          0.0, 0.0),
          "keep the replacement while Motion ScaleY is active");
    Check(!ShouldRestorePreviousTransform(true, 1.0, 1.0, 0.1, 0.0, 0.0, 0.0,
                                          0.0, 0.0),
          "keep the replacement while TranslateY is active");
    Check(!ShouldRestorePreviousTransform(true, 1.0, 1.0, 0.0, 1.0, 0.0, 0.0,
                                          0.0, 0.0),
          "keep the replacement while Rotation is active");
    Check(!ShouldRestorePreviousTransform(true, 1.0, 1.0, 0.0, 0.0, 1.0, 0.0,
                                          0.0, 0.0),
          "keep the replacement while SkewX is active");
    Check(!ShouldRestorePreviousTransform(true, 1.0, 1.0, 0.0, 0.0, 0.0, 1.0,
                                          0.0, 0.0),
          "keep the replacement while SkewY is active");
    Check(!ShouldRestorePreviousTransform(true, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0,
                                          1.0, 0.0),
          "keep the replacement while CenterX is active");
    Check(!ShouldRestorePreviousTransform(true, 1.0, 1.0, 0.0, 0.0, 0.0, 0.0,
                                          0.0, 1.0),
          "keep the replacement while CenterY is active");
}

// 26300.10251, 2560 x 72 bridge, scale 1.0. The tray's decorative border
// extends above the viewport and slightly across the dock's outer edge.
void TestIntegratedLayout() {
    using namespace DockPolicy;
    constexpr Rect viewport{0, 0, 2560, 72};
    constexpr Rect dock{776, 4, 1517, 60};
    constexpr Rect tray{1513, -8, 1797, 72};
    const bool initial = ValidLayout(0, 0, dock, tray, viewport, true, 1525);
    const bool normal = ValidLayout(1015, 72, dock, tray, viewport, true, 1525);
    const bool nested = ValidLayout(2324, 72, {121, 4, 2209, 60},
                                    {858, -8, 1142, 72}, viewport, true, 870);
    Check(!initial, "unmeasured 0x0 TaskbarFrame");
    Check(normal, "normal -4 px outer gap");
    Check(!ValidLayout(1015, 72, dock, tray, viewport, true, 1513),
          "same outer gap with no decorative inset overlaps real content");
    Check(ValidLayout(1015, 72, {776, 4, 1521, 60}, tray, viewport, true, 1525),
          "measured border permits a wider decorative overlap");
    Check(!nested, "tray fully inside an anomalous 2324 DIP frame");
    Check(ValidLayout(1015, 72, {771, 4, 1519, 61}, tray, viewport, true, 1525),
          "observed -6 px outer gap");
    Check(!ValidLayout(1015, 72, dock, tray, viewport, false, 1525),
          "mixed generations");
    Check(!ValidLayout(1015, 72, dock, tray, {0, 0, 1500, 72}, true, 1525),
          "tray outside the monitor");
    Check(!ValidLayout(1015, 72, dock, {1513, 61, 1797, 72}, viewport, true,
                       1525),
          "vertically disjoint");
    Check(
        !ValidLayout(1015, 72, dock, {1513, 0, 1513, 72}, viewport, true, 1525),
        "empty tray");
    Check(!ValidLayout(std::numeric_limits<double>::infinity(), 72, dock, tray,
                       viewport, true, 1525),
          "infinite root");
    Rect broken = dock;
    broken.right = std::numeric_limits<double>::quiet_NaN();
    Check(!ValidLayout(1015, 72, broken, tray, viewport, true, 1525),
          "NaN bound");

    Recovery recovery;
    Check(AcceptSample(recovery, normal, 1), "initial valid clip");
    Check(!AcceptSample(recovery, nested, 2), "drop stale clip immediately");
    for (unsigned tick = 3; tick < 11; ++tick) {
        Check(!AcceptSample(recovery, tick % 2 ? normal : initial, tick),
              "alternating measurements must not reapply a stale clip");
    }
    Check(!AcceptSample(recovery, normal, 11), "first stable observation");
    Check(!AcceptSample(recovery, normal, 11), "same-tick reentrancy");
    Check(AcceptSample(recovery, normal, 12), "recover after two valid ticks");
}

void TestAnchorCenteredLeft() {
    using DockPolicy::AnchorCenteredLeft;
    Check(AnchorCenteredLeft(900, 940, 400, 0, 1920) == 720,
          "center flyout on the tray button");
    Check(AnchorCenteredLeft(-1000, -960, 400, -1920, 0) == -1180,
          "center on a monitor left of the primary");
    Check(AnchorCenteredLeft(-101, -96, 21, -200, 0) == -109,
          "halve odd anchor and flyout widths separately");
    Check(AnchorCenteredLeft(110, 150, 400, 100, 2020) == 100,
          "clamp to the left work area edge");
    Check(AnchorCenteredLeft(-60, -20, 400, -1920, 0) == -400,
          "clamp to the right edge on a negative-coordinate monitor");
    Check(AnchorCenteredLeft(320, 360, 400, 100, 380) == 100,
          "align an oversized flyout with the work area left edge");

    Check(AnchorCenteredLeft(200, 240, 0, 100, 500) == 100,
          "zero flyout width");
    Check(AnchorCenteredLeft(200, 240, -10, 100, 500) == 100,
          "negative flyout width");
    Check(AnchorCenteredLeft(200, 200, 40, 100, 500) == 100, "empty anchor");
    Check(AnchorCenteredLeft(240, 200, 40, 100, 500) == 100, "reversed anchor");
    Check(AnchorCenteredLeft(200, 240, 40, 100, 100) == 100, "empty work area");
    Check(AnchorCenteredLeft(200, 240, 40, 500, 100) == 500,
          "reversed work area");

    constexpr int low = std::numeric_limits<int>::min();
    constexpr int high = std::numeric_limits<int>::max();
    Check(AnchorCenteredLeft(low, high, 100, low, high) == -51,
          "anchor span exceeds int range");
    Check(AnchorCenteredLeft(high - 20, high, 10, low, high) == high - 15,
          "center near the maximum coordinate without adding endpoints");
    Check(AnchorCenteredLeft(low, low + 2, 100, low, high) == low,
          "clamp a centered position below the minimum coordinate");
    Check(AnchorCenteredLeft(0, 2, high, low, low + 10) == low,
          "right edge minus flyout width falls below the minimum coordinate");
}

void TestRevealClipDeferral() {
    using DockPolicy::ShouldDeferClip;
    Check(ShouldDeferClip(true, false), "keep a hidden taskbar unclipped");
    Check(ShouldDeferClip(true, true), "defer clipping before native show");
    Check(ShouldDeferClip(false, true), "defer clipping throughout reveal");
    Check(!ShouldDeferClip(false, false),
          "clip immediately after settle or when Motion is absent");
}

void TestRevealCurve() {
    const auto& curve = MotionPolicy::kRevealCurve;
    // Ordered control points from (0, 0) to (1, 1) guarantee monotonic
    // time and progress across the entire cubic Bezier curve.
    Check(0 < curve.x1 && curve.x1 <= curve.x2 && curve.x2 < 1,
          "reveal time advances without reversal");
    Check(0 < curve.y1 && curve.y1 <= curve.y2 && curve.y2 <= 1,
          "reveal progress never reverses or overshoots");

    // The initial tangent gives progress per unit of elapsed time.
    // The previous curve started at 14 times the average speed.
    Check(curve.y1 / curve.x1 < 5.0f, "limit initial reveal speed");
    Check(curve.y2 == 1.0f, "reveal settles at zero speed");
}

void TestBalancedPopAmplitude() {
    using namespace MotionPolicy;
    const PopScale dock = BalancedPopAmplitude(794, 56, 56, 0.01);
    const PopScale tray = BalancedPopAmplitude(284, 80, 56, 0.01);
    constexpr double tolerance = 1e-6;
    Check(std::abs(794.0 * dock.x - 3.64) < tolerance &&
              std::abs(56.0 * dock.y - 1.008) < tolerance,
          "dock expands by 3.64 x 1.008 DIP at 1%");
    Check(std::abs(284.0 * tray.x - 3.64) < tolerance &&
              std::abs(80.0 * tray.y - 1.008) < tolerance,
          "tray uses the dock reference height for both axes");
    Check(std::abs(794.0 * dock.x - 284.0 * tray.x) < tolerance,
          "dock and tray expand equally in width");
    Check(std::abs(56.0 * dock.y - 80.0 * tray.y) < tolerance,
          "dock and tray expand equally in height");

    const PopScale wide = BalancedPopAmplitude(1200, 56, 56, 0.01);
    Check(wide.x < 0.005f && std::abs(1200.0 * wide.x - 3.64) < tolerance,
          "adding icons does not stretch the pop on a wide dock");
    const PopScale small = BalancedPopAmplitude(284, 80, 48, 0.005);
    Check(std::abs(284.0 * small.x - 1.56) < tolerance &&
              std::abs(80.0 * small.y - 0.432) < tolerance,
          "preserve fractional expansion at a smaller height and amplitude");

    Check(kMaxPopAxisAmplitude == 0.04f, "cap each pop axis at 4%");
    const PopScale narrow = BalancedPopAmplitude(1, 80, 56, 0.01);
    Check(narrow.x == kMaxPopAxisAmplitude &&
              std::abs(80.0 * narrow.y - 1.008) < tolerance,
          "tiny width clamps only horizontal expansion");
    const PopScale shallow = BalancedPopAmplitude(284, 1, 56, 0.01);
    Check(shallow.y == kMaxPopAxisAmplitude &&
              std::abs(284.0 * shallow.x - 3.64) < tolerance,
          "tiny height clamps only vertical expansion");

    auto noPop = [](PopScale scale) {
        return scale.x == 0.0f && scale.y == 0.0f;
    };
    constexpr double infinity = std::numeric_limits<double>::infinity();
    constexpr double invalid[] = {0.0, -1.0, infinity, -infinity,
                                  std::numeric_limits<double>::quiet_NaN()};
    for (double value : invalid) {
        Check(noPop(BalancedPopAmplitude(value, 80, 56, 0.01)),
              "invalid part width disables pop");
        Check(noPop(BalancedPopAmplitude(284, value, 56, 0.01)),
              "invalid part height disables pop");
        Check(noPop(BalancedPopAmplitude(284, 80, value, 0.01)),
              "invalid reference height disables pop");
        Check(noPop(BalancedPopAmplitude(284, 80, 56, value)),
              "invalid amplitude disables pop");
    }
}

void TestRegionCache() {
    using namespace DockPolicy;
    const RegionKey key{42, 43, 1, 2, {-1920, 1008}, {-1920, 1008, 0, 1080},
                        1.75, {300, 4, 900, 60}, {908, 4, 1100, 60}, 18, 28,
                        {171, 2, 343, 32}, {519, 2, 110, 32}};
    Check(CanReuseRegion(key, key, Ownership::Ours), "unchanged owned region");
    Check(!CanReuseRegion({}, key, Ownership::Ours), "no cache after restore");
    for (auto owner : {Ownership::External, Ownership::Unknown, Ownership::Original}) {
        Check(!CanReuseRegion(key, key, owner), "cache cannot prove ownership");
    }
    auto miss = [&](auto change, const char* reason) {
        auto next = key;
        change(next);
        Check(!CanReuseRegion(key, next, Ownership::Ours), reason);
    };
    miss([](auto& k) { ++k.window; }, "replacement HWND");
    miss([](auto& k) { ++k.bridge; }, "replacement bridge");
    miss([](auto& k) { ++k.ownerGeneration; }, "new owner");
    miss([](auto& k) { ++k.partsGeneration; }, "new XAML parts");
    miss([](auto& k) { ++k.origin[0]; }, "bridge origin changed");
    miss([](auto& k) { ++k.windowRect[3]; }, "taskbar moved");
    miss([](auto& k) { k.scale = 1; }, "DPI changed");
    miss([](auto& k) { ++k.dock[2]; }, "dock changed inside same union box");
    miss([](auto& k) { ++k.tray[0]; }, "tray changed inside same union box");
    miss([](auto& k) { ++k.dockRadius; }, "dock radius changed");
    miss([](auto& k) { ++k.trayRadius; }, "tray radius changed");
    miss([](auto& k) { k.dockDip[0] += 0.1f; }, "subpixel dock movement");
    miss([](auto& k) { k.trayDip[2] += 0.1f; }, "subpixel tray resize");
}

void TestPanelValidation() {
    using namespace DockPolicy;
    for (auto kind : {PanelKind::Start, PanelKind::Search, PanelKind::Quick,
                      PanelKind::Overflow}) {
        Check(CanValidatePanel(kind, true, false, false, 1, 399),
              "single stable panel can validate its HWND");
    }
    for (auto kind : {PanelKind::None, PanelKind::Notifications, PanelKind::Menu,
                      PanelKind::TaskView}) {
        Check(!CanValidatePanel(kind, true, false, false, 1, 100),
              "ambiguous or unsupported host needs discovery");
    }
    constexpr auto quick = PanelKind::Quick;
    Check(!CanValidatePanel(quick, false, false, false, 1, 100), "hold lost");
    Check(!CanValidatePanel(quick, true, true, false, 1, 100), "transition");
    Check(!CanValidatePanel(quick, true, false, true, 1, 100), "coalescing");
    Check(!CanValidatePanel(quick, true, false, false, 0, 100), "empty registry");
    Check(!CanValidatePanel(quick, true, false, false, 2, 100), "multiple panels");
    Check(!CanValidatePanel(quick, true, false, false, 1, 400), "rescan deadline");
    Check(!CanValidatePanel(quick, true, false, false, 1, 5000), "delayed timer");
}

void TestIdleWatch() {
    using namespace DockPolicy;
    Check(WatchInterval(ChooseWatch(true, false, false, false)) == 2000, "hidden recovery");
    Check(WatchInterval(ChooseWatch(false, false, false, false)) == 1000, "shown recovery");
    for (bool hidden : {false, true}) {
        Check(WatchInterval(ChooseWatch(hidden, true, true, false)) == 100,
              "animation outranks recovery");
        Check(WatchInterval(ChooseWatch(hidden, false, true, false)) == 250,
              "missing parts or restore pending");
    }

    Check(ChooseWatch(true, false, false, true) == WatchMode::Hidden,
          "hidden clip recovery waits for a visible sample");
    Check(ChooseWatch(false, false, false, true) == WatchMode::Recovery,
          "show resumes the two-sample recovery");
    Check(ChooseWatch(true, false, true, true) == WatchMode::Recovery,
          "pending restore remains urgent even while hidden");
    Check(WatchTimer(2000, true) == 0, "hidden recovery shares button ticks");
    Check(WatchTimer(1000, true) == 0, "shown recovery shares button ticks");
    Check(WatchTimer(250, true) == 0, "no duplicate recovery timer");
    Check(WatchTimer(100, true) == 100, "independent transition timer");
    Check(WatchTimer(2000, false) == 2000, "drag disabled means no button probe");
    Check(WatchTimer(1000, false) == 1000, "shown without drag");
    Check(DragZone(true, true, false), "hidden bottom right corner stays active");
    Check(!DragZone(false, true, true), "hidden button unavailable");
    Check(DragZone(false, false, true), "shown Show Desktop button");
    Check(!DragZone(false, false, false), "press outside");
    Check(CanOfferNativeEdge(true, true, true, true, true, false, true, true),
          "hidden integrated preset can offer the native strip");
    Check(!CanOfferNativeEdge(false, true, true, true, true, false, true, true),
          "left layout never grants");
    Check(!CanOfferNativeEdge(true, false, true, true, true, false, true, true),
          "separate tray never grants");
    Check(!CanOfferNativeEdge(true, true, false, true, true, false, true, true),
          "missing preset marker");
    Check(!CanOfferNativeEdge(true, true, true, false, true, false, true, true),
          "wrong frame alignment");
    Check(!CanOfferNativeEdge(true, true, true, true, false, false, true, true),
          "shown cannot grant");
    Check(!CanOfferNativeEdge(true, true, true, true, true, true, true, true),
          "animation invalidates");
    Check(!CanOfferNativeEdge(true, true, true, true, true, false, false, true),
          "unresolved ownership");
    Check(!CanOfferNativeEdge(true, true, true, true, true, false, true, false),
          "clipped or failed region read");
}

void TestEdgePause() {
    using namespace MotionPolicy;
    Check(CurrentGrant(7, 7, 7), "matching live properties");
    Check(!CurrentGrant(7, 8, 7), "request replaced while paused");
    Check(!CurrentGrant(7, 7, 0), "lost revoke message");
    Check(!CurrentGrant(8, 7, 7), "old generation");
    Check(!CurrentGrant(0, 0, 0), "missing properties");
    Check(KeepDisplayPause(true, false, true, false), "confirmed off and idle");
    Check(!KeepDisplayPause(true, true, true, false), "remote user");
    Check(!KeepDisplayPause(true, false, false, false), "input query unavailable");
    Check(!KeepDisplayPause(true, false, true, true), "missed wake followed by input");
    Check(!KeepDisplayPause(false, false, true, false), "display already awake");
    Check(NativeStrip(0, 1438, 2560, 1510, 0, 2560, 1440), "hidden two-pixel strip");
    Check(NativeStrip(-1920, -1, 0, 71, -1920, 0, 0), "negative monitor");
    Check(!NativeStrip(1, 1438, 2560, 1510, 0, 2560, 1440), "left gap");
    Check(!NativeStrip(0, 1438, 2559, 1510, 0, 2560, 1440), "right gap");
    Check(!NativeStrip(0, 1440, 2560, 1512, 0, 2560, 1440), "below screen");
    Check(!NativeStrip(0, 1368, 2560, 1440, 0, 2560, 1440), "shown window");
    Check(AcceptNativeEdge(42, 42, true, true, true, false), "verified edge");
    Check(!AcceptNativeEdge(0, 0, true, true, true, false), "no bridge");
    Check(!AcceptNativeEdge(42, 0, true, true, true, false), "Helpers unloaded");
    Check(!AcceptNativeEdge(42, 41, true, true, true, false), "stale reply");
    Check(!AcceptNativeEdge(42, 42, false, true, true, false), "shown after dispatch");
    Check(!AcceptNativeEdge(42, 42, true, false, true, false), "external clip");
    Check(!AcceptNativeEdge(42, 42, true, true, false, false), "ERROR alone insufficient");
    Check(!AcceptNativeEdge(42, 42, true, true, true, true), "nested slide");
    Check(ChooseEdgeMode(false, false, false) == EdgeMode::Poll, "wake fallback");
    Check(ChooseEdgeMode(false, false, true) == EdgeMode::Native, "native idle");
    Check(ChooseEdgeMode(false, true, true) == EdgeMode::DisplayOff, "display off");
    Check(ChooseEdgeMode(true, false, false) == EdgeMode::InactiveDesktop, "lock");
    Check(ChooseEdgeMode(true, true, false) == EdgeMode::InactiveDesktop, "lock and off");
}

void TestEdgeCover() {
    using namespace MotionPolicy;
    Check(ClassifyCover(true, true, true, true, true, true) == EdgeCover::Shell,
          "native strip has priority");
    Check(ClassifyCover(false, true, false, true, true, false) == EdgeCover::Maximized,
          "zoomed work area is revealable");
    Check(ClassifyCover(false, false, true, true, true, false) == EdgeCover::Desktop,
          "desktop covers screen");
    Check(ClassifyCover(false, false, false, false, true, false) == EdgeCover::Unknown,
          "failed rectangle read cannot suppress reveal");
    Check(ClassifyCover(false, false, false, true, true, true) == EdgeCover::Fullscreen,
          "full cover precedes snap diagnostics");
    Check(ClassifyCover(false, false, false, true, false, true) == EdgeCover::Snapped,
          "snapped window");
    Check(ClassifyCover(false, false, false, true, false, false) == EdgeCover::Window,
          "ordinary window");
}

void TestMotion() {
    using namespace MotionPolicy;
    Check(!ContentVisible(false, true, false), "normal hidden opacity");
    Check(ContentVisible(false, true, true),
          "unload during hide restores opacity");
    Check(ContentVisible(false, false, false), "hidden fade disabled");
    Check(ContentVisible(true, true, false), "revealed taskbar");
    Check(!RequestEdge(true, false, true, false), "fullscreen");
    Check(!RequestEdge(true, true, false, false), "native shell edge");
    Check(RequestEdge(true, false, false, false), "fullscreen exited at edge");
    Check(!RequestEdge(true, false, false, true), "no duplicate reveal");
    Check(!RequestEdge(false, false, false, false), "cursor off edge");

    constexpr Identity pending{42, 7, 3, 99};
    Check(CanDeliver(pending, pending, false), "current request");
    Check(!CanDeliver(pending, pending, true), "discard during unload");
    Check(!CanDeliver(pending, {43, 7, 3, 99}, false), "replaced window");
    Check(!CanDeliver(pending, {42, 8, 3, 99}, false), "wrong thread");
    Check(!CanDeliver(pending, {42, 7, 4, 99}, false), "reused HWND");
    Check(!CanDeliver(pending, {42, 7, 3, 100}, false), "replaced TrayUI");
    Check(!CanDeliver({}, {}, false), "missing identity");

    GroupMatch burst;
    Check(!burst.Suppress(1, true), "unknown group");
    burst.Observe(1);
    Check(!burst.Suppress(1, false), "first reveal");
    Check(!burst.Suppress(2, true), "other group");
    Check(burst.Suppress(1, true), "expired repeat");
    burst.Observe(2);
    Check(!burst.Suppress(2, true), "interleaved groups");
    burst.Observe(1);
    Check(!burst.Suppress(1, true), "ambiguity persists until reset");
}

}  // namespace

int main() {
    TestRegionOwnership();
    TestRegionCache();
    TestPanelValidation();
    TestIdleWatch();
    TestEdgePause();
    TestEdgeCover();
    TestPartShiftPolicy();
    TestIntegratedLayout();
    TestAnchorCenteredLeft();
    TestRevealClipDeferral();
    TestRevealCurve();
    TestBalancedPopAmplitude();
    TestMotion();
    std::printf(
        "PASS: %d checks across region, layout, panels, flyout and motion\n",
        g_checks);
}
