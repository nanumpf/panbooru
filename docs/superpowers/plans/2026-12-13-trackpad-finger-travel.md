# Trackpad Finger Travel Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** On macOS the viewer swipe moves the post by real finger travel, not accelerated scroll deltas.

**Architecture:** A macOS-only QML element `TrackpadFingers` reads `NSTouch` positions for the viewer's window and emits finger travel in mm; `SwipeTracker::fingerTravel` uses it for the horizontal offset once it arrives in a gesture. Scroll phases still drive begin, end and inertia.

**Tech Stack:** Qt 6.12, C++20, Objective-C++ (AppKit), QML, Qt Test.

**Spec:** `docs/superpowers/specs/2026-12-13-trackpad-finger-travel-design.md`

## Global Constraints

- Finger scale 7 px per mm before the 2x gain (14 px/mm on screen).
- Only while the viewer exists: touches on, filter and monitor installed; removed on destruction.
- Trackpad touch events never reach Qt Quick for that window.
- No finger data in a gesture: scroll deltas drive the offset exactly as today.
- Linux builds and runs with the no-op implementation; tests link `panbooru_app` on both.

## Review Focus

1. A finger landing or lifting mid-swipe must not jump the post (centroid rebase). (Task 2, owner check.)
2. Finger data arriving before the axis locks still lets a vertical scroll lock vertical. (Task 1 `fingersBeforeLockKeepVertical`.)
3. Viewer closed and reopened: no leaked monitor, touches off while closed. (Task 2 destructor, Task 3 owner check.)
4. Finger travel outside a swipe (zoomed panning, idle) changes nothing. (Task 1 `fingersIgnoredWhenIdle`.)
5. Magic Mouse / no touches: swipe still works from scroll deltas. (Task 1 `scrollStillDrivesWithoutFingers` = existing tests.)

---

### Task 1: `SwipeTracker::fingerTravel`

**Files:** Modify `src/app/swipetracker.h`, `src/app/swipetracker.cpp`; Test `tests/tst_swipetracker.cpp`.

**Interfaces:** Produces `Q_PROPERTY(double fingerScale ...)` (default 7) and `Q_INVOKABLE void fingerTravel(double dxMm)`.

- [ ] Write failing tests: `fingersDriveOffset` (gain 2, Begin, scroll Update(-40,0) then fingerTravel(-10) → offset uses fingers only: after lock by the scroll, `fingerTravel(-10)` moves offset by -140 and a later scroll Update(-40) adds nothing); `fingersIgnoredWhenIdle` (no Begin: fingerTravel(-10) → offset 0, not dragging); `fingersBeforeLockKeepVertical` (Begin, fingerTravel(-0.5), scroll Update(0, 20) → vertical lock, offset 0); `fingersFlickCommits` (Begin, fingerTravel -3 mm x3 at 8 ms each after a lock, End → released(+1)).
- [ ] Run `ctest --preset dev -R swipetracker` → build fails (no `fingerTravel`).
- [ ] Implement: per gesture flag `m_fingerGesture`; `fingerTravel` adds `dxMm * fingerScale` to raw X (no inversion: right = +) when Undecided/Horizontal, sets the flag, locks/updates like a scroll update with dy 0; scroll Updates skip their dx for raw X while the flag is set. Samples need a time: use the time of the last fed event.
- [ ] Run tests → pass. Commit.

### Task 2: `TrackpadFingers`

**Files:** Create `src/app/trackpadfingers.h`, `src/app/trackpadfingers.cpp` (non-mac no-op), `src/app/trackpadfingers_mac.mm`; Modify `src/app/CMakeLists.txt` (APPLE: `enable_language(OBJCXX)`, add the `.mm` to `panbooru_app`, `-fobjc-arc`, link AppKit).

**Interfaces:** QML element `TrackpadFingers { window: QWindow*; signal moved(double dxMm) }`.

- [ ] Implement as in the spec; the spike (`touch-spike`) showed: cast `winId()` with `(__bridge NSView *)reinterpret_cast<void *>(...)`; compare `event.window` with the view's *current* `window` (it may not exist at attach time); touches come in `NSEventTypeGesture` events via `touchesMatchingPhase:NSTouchPhaseTouching inView:nil`.
- [ ] Build `cmake --build --preset dev` and `ctest --preset dev`. Commit.

### Task 3: Wire into the viewer, verify

**Files:** Modify `src/app/qml/Viewer.qml`.

- [ ] Add `TrackpadFingers { window: root.Window.window; onMoved: dxMm => swipe.fingerTravel(dxMm) }`.
- [ ] Build, test, `tools/dev/reload` in the worktree. Commit, merge into `native`, reload the main dev app. Owner judges feel.
