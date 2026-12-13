# Trackpad Swipe Navigation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** At the initial zoom, a horizontal two-finger trackpad swipe drags the current post with
the fingers while the neighbor slides in, and a mouse wheel notch steps one post like an arrow key.

**Architecture:** A tested C++ `SwipeTracker` (QML element in `src/app`) turns phased wheel events
into a finger offset and a release outcome, and turns unphased wheel events into post steps.
`ViewerStage` routes plain wheel events to the viewer when not zoomed in; `Viewer.qml` owns the
slide offset, the commit / spring-back animation and a new `SwipePreview` that draws the neighbor
until the real stage is ready.

**Tech Stack:** Qt 6.12, C++20, QML, Qt Test.

**Spec:** `docs/superpowers/specs/2026-12-13-trackpad-swipe-navigation-design.md`

## Global Constraints

- The swipe target is always `stepTarget(±1)` in `Viewer.qml` (same as the arrow keys; skips blurred posts).
- Navigation by swipe or wheel only at the initial zoom (`zoomCtl.atBaseline`), or on a video or a blurred post. Zoomed in, wheel / two-finger scroll pans as today and never navigates.
- One gesture moves at most one post. Momentum events after lift-off never move or drag anything.
- Content follows the fingers regardless of the natural-scrolling setting (normalize with `event.inverted`).
- Mouse wheel (phase `Qt.NoScrollPhase`): one step per 120 units of `angleDelta`, accumulated; down or right = next, up or left = previous; no slide animation.
- Swipes are blocked whenever `move()` is blocked (`removing`, `morphPhase !== ""`, `closing`).
- No new singletons; no SQL or I/O on the GUI thread; `-Werror` clean; `.clang-format` for C++.
- Thresholds (builder defaults, tuned with the owner later): axis lock 8 px; commit at |offset| ≥ width / 3; flick at |velocity| ≥ 0.5 px/ms in the drag direction with |offset| ≥ 24 px; rubber band factor 0.3 when no neighbor; gap between posts 24 px; commit slide 250 ms, spring back 200 ms, `Easing.OutCubic`.

## Review Focus

1. **Rapid repeated swipes:** a second swipe begun while the commit animation runs is ignored (no double move); the next swipe after it lands works. (Task 3, manual check list; Task 2 tests `beginWhileBusyIgnored`.)
2. **Momentum spilling onto the next post:** after a commit, the inertia tail of the same gesture neither drags nor pans the new post. (Task 2 `momentumAfterReleaseIgnored`; Task 3 routes momentum to the tracker even after the post changed.)
3. **Posts list changing mid-drag** (load-more appends, a removal): the target is recomputed at release; with no target the drag springs back. (Task 3 step: release handler calls `stepTarget` again.)
4. **Neighbor not decoded or failing to load:** the preview shows the thumbnail and hands off when the stage is no longer `loading` (ready or failed), so it never stays on top forever. (Task 4.)
5. **Arrow key during a drag or during the commit slide:** during a drag it cancels the drag then navigates; during the commit slide it finishes the commit at once, then navigates, so the key moves from the new post. (Task 3.)

---

### Task 1: Feasibility probe (throwaway, not committed)

**Files:**
- Modify temporarily: `src/app/qml/viewer/ViewerStage.qml` (plain `WheelHandler`, around line 361)

- [ ] **Step 1: Log every plain wheel event**

At the top of the plain `WheelHandler`'s `onWheel` (before the `canPan` check), add
`console.log("WHEELPROBE", event.phase, event.pixelDelta.x, event.pixelDelta.y, event.angleDelta.x, event.angleDelta.y, event.inverted, Date.now())`.

- [ ] **Step 2: Run** `tools/dev/reload`. Expected: exits 0.

- [ ] **Step 3: Ask the owner** to open a post at normal zoom and do, in order: three slow horizontal drags left, three quick flicks right, one vertical scroll, then three notches of a mouse wheel if they have one.

- [ ] **Step 4: Read** `grep WHEELPROBE build/dev/dev-reload/app.log`. Pass if each trackpad gesture is `1` (ScrollBegin), then `2`s, then `3` (ScrollEnd), then optional `4`s (ScrollMomentum), and mouse notches are phase `0` with `angleDelta` ±120 (or multiples / fractions). Record which sign of `pixelDelta.x` a leftward finger drag gives and the value of `inverted`; Task 2's `fingerDx` rule assumes `fingerDx = inverted ? dx : -dx` — correct the rule and its tests if the log disagrees.

- [ ] **Step 5: Revert** with `git checkout -- src/app/qml/viewer/ViewerStage.qml`. If phases are missing or interleaved unreliably, stop and report to the owner.

### Task 2: `SwipeTracker`

**Files:**
- Create: `src/app/swipetracker.h`, `src/app/swipetracker.cpp` (globbed by `src/app/CMakeLists.txt`)
- Test: `tests/tst_swipetracker.cpp` (globbed by `tests/CMakeLists.txt`, ctest name `swipetracker`)

**Interfaces:**
- Produces (QML element `SwipeTracker`, header doc comment in the style of `zoomcontroller.h`):
  - `Q_PROPERTY(double width READ width WRITE setWidth NOTIFY widthChanged)` stage width for the commit distance.
  - `Q_PROPERTY(bool canPrevious …WRITE… NOTIFY)`, `Q_PROPERTY(bool canNext …WRITE… NOTIFY)` whether a neighbor exists; without one the offset in that direction is rubber-banded and release never commits that way.
  - `Q_PROPERTY(bool busy READ busy WRITE setBusy NOTIFY busyChanged)` set by the viewer while its animation runs; `ScrollBegin` while busy starts an ignored gesture (all its events dropped).
  - `Q_PROPERTY(double offset READ offset NOTIFY offsetChanged)` px; positive = content moved right (toward previous). Includes rubber banding.
  - `Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged)` a horizontal-locked gesture is live.
  - `Q_INVOKABLE bool feed(int phase, double dx, double dy, bool inverted, double timeMs)` phased event (`Qt::ScrollPhase` values); returns true when the event belongs to a swipe gesture (caller accepts it).
  - `Q_INVOKABLE int wheelSteps(double angleX, double angleY, bool inverted)` unphased event; returns whole steps to take (+ = next), keeps the remainder.
  - `Q_INVOKABLE void cancel()` drops the live gesture: `offset` 0, `dragging` false, no `released`, remaining events of that gesture ignored.
  - `signal released(int step, double velocity)` on lift-off of a horizontal gesture: `step` −1 previous, +1 next, 0 spring back; `velocity` px/ms of the offset (sign as `offset`).

- [ ] **Step 1: Write the failing tests** in `tests/tst_swipetracker.cpp` (`QSignalSpy` on `released`; a helper `drag(t, dxs, inverted, msPerEvent)` that feeds Begin, Updates, End). Use `inverted = true` unless stated; finger motion = `dx` then. Width 1000, both neighbors unless stated.
  - `locksHorizontal`: Begin, Update(10, 2) → `dragging` true, `offset` 10.
  - `locksVertical`: Begin, Update(2, 10), Update(50, 0) → `dragging` false, `offset` 0, `feed` returned true (swallowed), End emits nothing.
  - `followsFingersWhenNotInverted`: `inverted = false`, Update(−10, 0) → `offset` 10.
  - `distanceCommit`: slow drag to −400 over 40 events at 20 ms → `released(+1, ·)`; to +400 → `released(−1, ·)`; to −300 slow → `released(0, ·)`.
  - `flickCommit`: 3 updates of −15 at 8 ms (offset −45, fast) → `released(+1, v)` with `v < -0.5`.
  - `slowShortCancels`: −30 over 10 events at 50 ms → `released(0, ·)`.
  - `rubberBandWithoutNeighbor`: `canNext = false`, updates totalling −100 → `offset` −30; release far/fast → `released(0, ·)`; the other direction is unaffected.
  - `momentumEndsGesture`: Begin, Updates to −400, then a `ScrollMomentum` event (no End) → `released(+1, ·)` once.
  - `momentumAfterReleaseIgnored`: after End, ten `ScrollMomentum` updates → `offset` 0, no second `released`, `feed` returns true.
  - `beginWhileBusyIgnored`: `busy = true`, a full drag → no `released`, `offset` 0; `busy = false`, next full drag works.
  - `cancelDropsGesture`: mid-drag `cancel()` → `offset` 0, further Updates and End emit nothing.
  - `wheelStepsPerNotch`: `wheelSteps(0, -120, false)` = 1; `(0, 120, false)` = −1; `(0, 120, true)` = 1; `(-120, 0, false)` = 1 (right = next); `(0, -60, false)` = 0 then again = 1; `(0, -240, false)` = 2; dominant axis wins: `(-10, 120, false)` = −1.

- [ ] **Step 2: Run** `cmake --build --preset dev && ctest --preset dev -R swipetracker`. Expected: build fails (no `swipetracker.h`).

- [ ] **Step 3: Implement** `SwipeTracker`. Finger dx = `inverted ? dx : -dx` (per Task 1). Raw offset accumulates finger dx after the axis locks at 8 px of total motion (|dx| > |dy| → horizontal). Shown offset = raw, times 0.3 in a direction with no neighbor. Velocity = offset change over the samples in the last 80 ms (fall back to the last two samples). Release decision: direction d = sign(offset); commit if the neighbor in d exists and (|offset| ≥ width/3, or |velocity| ≥ 0.5 with sign(velocity) = d and |offset| ≥ 24). On release emit `released` first, then reset `offset` to 0 and `dragging` to false (the viewer copies the offset in its `released` handler).

- [ ] **Step 4: Run** `ctest --preset dev -R swipetracker`. Expected: all pass.

- [ ] **Step 5: Commit** `git add src/app/swipetracker.h src/app/swipetracker.cpp tests/tst_swipetracker.cpp && git commit -m "SwipeTracker: trackpad swipe and mouse wheel stepping logic"` (with the Co-Authored-By trailer).

### Task 3: Wheel routing, slide and commit in the viewer

**Files:**
- Modify: `src/app/qml/viewer/ViewerStage.qml` (plain `WheelHandler`, input `Item`)
- Modify: `src/app/qml/Viewer.qml` (`showIndex`, `move`, keyboard, `ViewerStage` block, `blacklistCard`)

**Interfaces:**
- Consumes: `SwipeTracker` (Task 2).
- Produces: `ViewerStage.signal navigateWheel(var event)`; `ViewerStage.property real slideX` (applied as `transform: Translate { x: slideX }` on the stage root, so notes move too); in `Viewer.qml`: `property real slideX`, `SwipeTracker { id: swipe }`, `function cancelSwipe()`, `function finishSwipe()`, `property int swipeStep` (0 idle, ±1 committing), `property bool swipeAnimating`. Task 4 reads `slideX`, `swipeStep`, `swipeAnimating` and calls into `finishSwipe()`.

- [ ] **Step 1: Route plain wheel events in `ViewerStage`.** Move the plain `WheelHandler` out of the `input` item to the stage root (so it works for videos and blurred posts), `enabled: !root.mediaHidden`. Logic: if `!isVideo && !blurred && !zoomCtl.atBaseline`, keep today's pan code (pan only if `canPan`); otherwise `root.navigateWheel(event)`. The Cmd/Ctrl zoom handler stays inside `input`.

- [ ] **Step 2: Wire the tracker in `Viewer.qml`.** `SwipeTracker { id: swipe; width: stage.width - root.reserved; canPrevious: root.stepTarget(-1) >= 0; canNext: root.stepTarget(1) >= 0; busy: root.swipeAnimating || root.removing || root.morphPhase !== "" || root.closing }` (re-evaluate `canPrevious/canNext` on `current`, `posts`, `revealed` changes). On `stage.navigateWheel(e)`: if `e.phase === Qt.NoScrollPhase` → `n = swipe.wheelSteps(e.angleDelta.x, e.angleDelta.y, e.inverted)`, then `move(sign)` |n| times (ignored while `swipe.dragging` or `swipeAnimating`); else `swipe.feed(e.phase, e.pixelDelta.x, e.pixelDelta.y, e.inverted, Date.now())`. `onOffsetChanged: if (swipe.dragging) root.slideX = swipe.offset` (an assignment, not a binding, so the release animation can take over).

- [ ] **Step 3: Release.** `onReleased(step, v)`: copy `slideX = swipe.offset` (break the binding); recompute `target = stepTarget(step)` (Review Focus 3); if `step !== 0 && target >= 0` set `swipeStep = step` and animate `slideX` to `-step * (stage.width - root.reserved + 24)` over 250 ms OutCubic, `onFinished: finishSwipe()`; else animate `slideX` to 0 over 200 ms. `swipeAnimating` true while either animation runs.

- [ ] **Step 4: `finishSwipe()`**: stop the animation; `const s = swipeStep; swipeStep = 0; slideX = 0;` then `move(s)` with the stage's hold skipped: give `showIndex(i, noHold)` a second parameter and have `move` pass it through `goTo` when called from `finishSwipe` (the preview in Task 4 replaces the held still). The `blacklistCard` gets the same `transform: Translate { x: root.slideX }`.

- [ ] **Step 5: Keyboard and other navigation.** At the start of `move(delta)` (when not called from `finishSwipe`): if `swipeStep !== 0` call `finishSwipe()` first; else if `swipe.dragging` or a spring-back runs, `cancelSwipe()` (`swipe.cancel()`, stop animation, `slideX = 0`). Also call `cancelSwipe()` from the close path and from `onPostsChanged` when the current post disappears.

- [ ] **Step 6: Build and reload.** Run `cmake --build --preset dev && ctest --preset dev`, then `tools/dev/reload`. Expected: all tests pass, reload exits 0. (Without Task 4 the neighbor area is empty during a drag; that is expected here.)

- [ ] **Step 7: Commit** `Viewer.qml` and `ViewerStage.qml`: `"Viewer: swipe and mouse wheel navigate at the initial zoom"`.

### Task 4: Neighbor preview and handoff

**Files:**
- Create: `src/app/qml/viewer/SwipePreview.qml` (a new QML file: `tools/dev/reload` will restart the app)
- Modify: `src/app/qml/Viewer.qml` (instantiate it next to the stage, below the chrome)

**Interfaces:**
- Consumes: `slideX`, `swipeStep`, `swipeAnimating`, `swipe.dragging` (Task 3); `stage.stillPath(post)`, `MediaLogic`, `Api.image`, `ZoomController`.
- Produces: `SwipePreview { post; library; areaWidth; areaHeight; videoBarSpace; x }` with `readonly property bool covering`.

- [ ] **Step 1: Write `SwipePreview.qml`.** A non-visual `ZoomController` with the neighbor's `width/height` and area `areaWidth × areaHeight` (for videos: area height minus `videoBarSpace`, as `ViewerStage` does) gives the box (`imageLeft/Top`, `displayWidth/Height`). Inside it: the thumbnail (`Api.image(MediaLogic.thumbPath(post, library))`, `sourceSize` 320) under the still (`Api.image(stage.stillPath(post))`, `asynchronous: true`, `cache: true`, same `sourceSize` rule as the stage's `fg`) — the same URL the stage and `prefetch()` use, so the decoded image is shared. Videos and animated posts show the thumbnail only.

- [ ] **Step 2: Place it in `Viewer.qml`.** `post`: the neighbor in the drag direction, `postAt(stepTarget(slideX < 0 ? 1 : -1))` while dragging or animating, frozen to the committed post once `swipeStep !== 0`. `x: slideX + (slideX < 0 ? 1 : -1) * (stage.width - root.reserved + 24)` while dragging / animating. Visible only while `swipe.dragging || swipeAnimating || handoff`.

- [ ] **Step 3: Handoff.** `property bool handoff`: set true in `finishSwipe()` just before `move(s)`, with the preview's `x` set to 0 (and frozen there). Clear it when `!stage.loading` for the new post (ready or failed — Review Focus 4), or on `cancelSwipe()`, or when another navigation starts.

- [ ] **Step 4: Build and reload.** `cmake --build --preset dev && ctest --preset dev`, then `tools/dev/reload`. Expected: pass, exit 0.

- [ ] **Step 5: Commit** `SwipePreview.qml` and `Viewer.qml`: `"Viewer: the neighbor slides in with a swipe"`.

### Task 5: Docs and owner check

**Files:**
- Modify: `docs/NATIVE-PLAN.md` (section 13 "Rules and docs that change", one line)

- [ ] **Step 1:** Add: "Viewer trackpad swipe and mouse-wheel navigation are in (design `docs/superpowers/specs/2026-12-13-trackpad-swipe-navigation-design.md`), superseding the spec snapshot's 'no trackpad next/previous navigation' rule."

- [ ] **Step 2: Run** `cmake --build --preset dev && ctest --preset dev && tools/dev/reload`. Expected: all pass, exit 0.

- [ ] **Step 3: Commit** `docs/NATIVE-PLAN.md`: `"Docs: trackpad swipe navigation supersedes the spec rule"`.

- [ ] **Step 4: Hand the owner this check list** (no computer use): slow swipe past a third commits, short slow swipe springs back, quick flick commits exactly one post, inertia doesn't move the next post, first/last post rubber-bands, zoomed image pans and never flips at the edge, video and blacklisted posts swipe (card moves with the art), arrow key mid-swipe, rapid repeated swipes, mouse wheel steps one post per notch, no jump when the swipe lands. Tune thresholds from their feedback.
