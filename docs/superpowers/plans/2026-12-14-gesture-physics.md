# Gesture Physics Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Gesture-following motion in the desktop app (viewer swipe, zoomed pan and zoom, notched wheel scrolling, open/close flight) runs on springs and friction that start at the hand's velocity and can be caught mid-flight.

**Architecture:** A pure solver in `src/core/motion` (closed-form damped spring, friction glide, rubber band, named tunings). In `src/app`, `FrameTicker` delivers per-frame time steps, `SpringValue` is the one-value QML element built on both, and `ZoomController` uses the solver directly for two-axis pan and for zoom. QML call sites swap their `NumberAnimation` for `SpringValue`.

**Tech Stack:** C++20, Qt 6 (QtCore, QtQml, QtQuick), Qt Test.

**Spec:** `docs/superpowers/specs/2026-12-14-gesture-physics-design.md`

## Global Constraints

- Work in a git worktree on its own branch off `native` (AGENTS.md: larger changes). Merge back when all tasks are done.
- Desktop only. Do not touch `compose/`, `TouchScroller.qml` or `BottomSheet.qml`.
- No new appearance animation: panels, sidebar, toasts, popovers and hover states are not changed.
- Springs are critically damped or close to it (damping ratio 0.8 to 1.0). No playful bounce.
- Nothing takes longer than today: swipe slide 250 ms, spring-back 200 ms, wheel notch 140 ms, flight 420 ms are the ceilings for a start from rest, measured to within 1 % of the distance travelled.
- Reduced motion: when the system asks for it, every value in this plan jumps to its target.
- macOS sends its own scroll momentum (`Qt.ScrollMomentum`); phased trackpad scrolling and trackpad panning stay exactly as they are.
- `src/core/zoom.{h,cpp}` is ported, vector-tested code: not edited. `SwipeTracker`'s thresholds are not edited.
- `src/core` includes QtCore only. No process-wide singletons in `src/app`.
- Dev build is `-Wall -Wextra -Wpedantic -Werror`; format with `.clang-format`.
- Each task: `cmake --build --preset dev && ctest --preset dev` green, then `tools/dev/reload`, then commit only that task's files.
- Never use screenshots or clicking to verify; list what the owner should check by hand.

## Review Focus

1. **Catching motion mid-flight.** A new drag, wheel notch, key press or click while a spring is running continues from the current value and velocity; no jump back to a start or end value. (Tests: Task 2 `retargetKeepsVelocity`, Task 4 `dragCatchesGlide`, `wheelRetargetsZoom`.)
2. **Irregular frames.** A dropped frame or a 500 ms stall must not make a value explode or tunnel past its target. (Tests: Task 1 `stepSplitInvariant`, Task 2 `longStallLandsOnTarget`.)
3. **Target changes under a running motion.** Window resize, a details panel opening, or the post changing while the image glides or zooms must leave pan inside its limits and the image at a valid scale. (Tests: Task 4 `areaChangeStopsMotion`, `imageChangeStopsMotion`.)
4. **Degenerate inputs.** Zero or NaN velocity, zero distance, target equal to value, an image smaller than the area: no motion starts, `settled` still fires where a caller waits for it, nothing divides by zero. (Tests: Task 1 `zeroAndNan`, Task 2 `startAtTargetSettlesOnce`, Task 4 `fittingAxisNeverMoves`.)
5. **Reduced motion.** With motion disabled every entry point lands on its final value in the same call and still emits its completion signal. (Tests: Task 2 `disabledJumps`, Task 4 `motionDisabledIsInstant`.)

---

### Task 1: Motion solver (`src/core/motion`)

**Files:**
- Create: `src/core/motion.h`, `src/core/motion.cpp` (picked up by the directory glob)
- Test: `tests/tst_motion.cpp` (picked up by the tests glob; ctest name `motion`)

**Interfaces:**
- Produces (namespace `panbooru::core`), all velocities in units per second, all times in seconds:

```cpp
struct MotionState { double value = 0; double velocity = 0; };
struct SpringTuning { double response; double damping; };   // response: seconds; damping: ratio
enum class Tuning { Snappy, Soft, Scroll, Flight };
SpringTuning springTuning(Tuning tuning);

/// State after `dt` seconds of a damped spring pulling toward `target`. Closed form.
MotionState springStep(MotionState state, double target, SpringTuning tuning, double dt);
bool springSettled(MotionState state, double target, double valueEps, double velocityEps);
/// Largest start speed toward a target `distance` away that does not cross it (damping >= 1).
double springNoOvershootSpeed(double distance, SpringTuning tuning);

/// Friction decay: velocity falls by e every 1/friction seconds.
MotionState glideStep(MotionState state, double friction, double dt);
double glideRest(MotionState state, double friction);
inline constexpr double panFriction = 4.5;   // 1/s

/// Displayed distance for a drag `distance` past an edge of a view `dimension` long.
double rubberBand(double distance, double dimension);
inline constexpr double rubberBandFactor = 0.55;
```

- Values: `Snappy {0.21, 1.0}`, `Soft {0.19, 0.85}`, `Scroll {0.13, 1.0}`, `Flight {0.30, 1.0}` (Snappy and Flight were stiffened after review, so that what waits for the motion to finish is not kept waiting longer than before: `completionCeilings`). These meet the ceilings in Global Constraints; the owner may retune them later, in this one function.

- [ ] **Step 1: Write the failing tests** in `tests/tst_motion.cpp` (class `TestMotion`):

```cpp
void springReachesTarget();   // from {0,0} to 100, each Tuning: after 1.0 s |value-100| < 0.01, |velocity| < 0.1
void springCeilings();        // from rest over distance 1000: within 10 (1 %) at Snappy 0.25 s, Soft 0.20 s,
                              // Scroll 0.14 s; Flight from 0 to 1 within 0.01 at 0.42 s
void criticalNeverOvershoots();   // Snappy, {0,0}->100, sample every 1 ms for 1 s: value <= 100 + 1e-9
void softOvershootIsSlight();     // Soft, {0,0}->100: max value in (100, 102]
void stepSplitInvariant();    // springStep(s, t, k, 0.2) equals 200 steps of 0.001 within 1e-6 (value and velocity);
                              // same for glideStep; also one step of 0.5 equals 500 of 0.001
void velocityHandoff();       // Snappy {0, 2000}->100 reaches within 1 px sooner than {0, 0}->100
void noOvershootSpeed();      // start at exactly springNoOvershootSpeed(100, Snappy): max value <= 100 + 1e-9;
                              // at 1.5x that speed: max value > 100
void glideRestMatchesSteps(); // {10, 900}, friction 4.5: glideRest == 10 + 900/4.5; after 5 s within 0.01 of it
void rubberBandShape();       // rubberBand(0,d)==0; strictly increasing; < d for distance 1e9; slope at 0 == 0.55
                              // within 1e-3; rubberBand(-x,d) == -rubberBand(x,d)
void zeroAndNan();            // dt 0 returns the input; dt < 0 returns the input; NaN velocity is treated as 0;
                              // dimension 0 in rubberBand returns 0; springSettled true for state == target
```

- [ ] **Step 2: Run** `cmake --build --preset dev 2>&1 | tail -5`. Expected: fails, `core/motion.h` not found.

- [ ] **Step 3: Implement `motion.h` / `motion.cpp`.** Angular frequency is `omega = 2 * pi / response`. `springStep` solves `x'' = -omega^2 (x - target) - 2 * damping * omega * x'` exactly for the three cases (damping < 1, == 1 within 1e-6, > 1); no numeric integration. `springNoOvershootSpeed` is `omega * |distance|`. `rubberBand` is `(1 - 1 / (|d| * 0.55 / dimension + 1)) * dimension`, signed like `d`.

- [ ] **Step 4: Run** `cmake --build --preset dev && ctest --preset dev -R '^motion$' --output-on-failure`. Expected: PASS. If `springCeilings` fails for a tuning, lower that tuning's `response` until it passes; do not relax the test.

- [ ] **Step 5: Commit** `src/core/motion.h src/core/motion.cpp tests/tst_motion.cpp`: "Motion solver: closed-form spring, friction glide, rubber band".

---

### Task 2: Frame ticker, reduced motion, `SpringValue`

**Files:**
- Create: `src/app/frameticker.h`, `src/app/frameticker.cpp`
- Create: `src/app/reducedmotion.h`, `src/app/reducedmotion.cpp` (plus a macOS source added the same way `trackpadfingers`' macOS source is)
- Create: `src/app/springvalue.h`, `src/app/springvalue.cpp`
- Modify: `src/app/viewersupport.h`, `src/app/viewersupport.cpp`
- Test: `tests/tst_springvalue.cpp`

**Interfaces:**
- Consumes: Task 1.
- Produces:

```cpp
// frameticker.h: emits one tick per animation frame while running.
class FrameTicker : public QObject {
public:
    explicit FrameTicker(QObject *parent = nullptr);
    bool running() const;
    void start();              // no-op when running
    void stop();
signals:
    void tick(double dtSeconds);   // > 0, clamped to at most 0.1
};

// reducedmotion.h
namespace panbooru::app { bool systemReducedMotion(); }

// springvalue.h: QML_ELEMENT SpringValue
class SpringValue : public QObject {
    Q_PROPERTY(double value READ value NOTIFY valueChanged FINAL)
    Q_PROPERTY(double target READ target WRITE setTarget NOTIFY targetChanged FINAL)
    Q_PROPERTY(double velocity READ velocity NOTIFY valueChanged FINAL)     // units per second
    Q_PROPERTY(bool running READ running NOTIFY runningChanged FINAL)
    Q_PROPERTY(Tuning tuning READ tuning WRITE setTuning NOTIFY tuningChanged FINAL)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged FINAL)
    Q_PROPERTY(double epsilon READ epsilon WRITE setEpsilon NOTIFY epsilonChanged FINAL)  // default 0.5
public:
    enum Tuning { Snappy, Soft, Scroll, Flight };  Q_ENUM(Tuning)
    Q_INVOKABLE void start(double velocity);   // run toward `target` from `value` at this velocity
    Q_INVOKABLE void stop();                   // hold the current value; no `settled`
    Q_INVOKABLE void jump(double value);       // value = target = value, velocity 0, stopped; no `settled`
    Q_INVOKABLE double noOvershootSpeed(double distance) const;
    Q_INVOKABLE void advance(double seconds);  // one manual step; what the ticker calls
signals:
    void settled();                            // once, when a motion reaches its target by itself
};
```

- Behavior the tests pin: setting `target` starts a motion from the current value **and current velocity** (zero when idle). `enabled` defaults to `!systemReducedMotion()`. While `enabled` is false, `setTarget` and `start` set `value = target` in the same call and emit `settled` once. A motion is settled when `|value - target| < epsilon` and `|velocity| < epsilon * 20`; the value then becomes exactly `target`. `start` and `setTarget` with `value == target` and zero velocity emit `settled` once and do not start the ticker. NaN velocity is treated as 0.
- `FrameTicker` is a private `QAbstractAnimation` subclass with `duration()` of -1 whose `updateCurrentTime(int)` emits the elapsed delta; Qt Quick's render loop drives it at the display's refresh rate, and Qt's timer drives it when there is no window (tests).
- `systemReducedMotion()`: first check whether the Qt version in use offers a motion preference on `QStyleHints` / `QAccessibilityHints` (read the Qt docs for the installed version; minimum supported is 6.8) and use it behind a `QT_VERSION_CHECK`. Otherwise: macOS `NSWorkspace.sharedWorkspace.accessibilityDisplayShouldReduceMotion`; other platforms `false`. Stateless query, not cached.
- `ViewerSupport` gains `Q_INVOKABLE bool reducedMotion() const` returning `systemReducedMotion()`. `Viewer.qml` already calls it behind a `typeof` guard, and until now that guard was always false: the open/close flight never honored the setting. After this task it does.

- [ ] **Step 1: Write the failing tests** in `tests/tst_springvalue.cpp`. Drive time with `advance()`; set `enabled` explicitly in every test so the host's setting does not matter.

```cpp
void targetStartsMotion();        // setTarget(100): running true; advance(0.016) x 40: value == 100.0 exactly,
                                  // running false, settled count 1
void retargetKeepsVelocity();     // setTarget(100); advance(0.05); v = velocity (> 0); setTarget(-50):
                                  // velocity == v right after; value unchanged by the call
void startHandsOffVelocity();     // jump(0); setTarget(100) then start(3000): after advance(0.016) value is
                                  // greater than the same step from rest
void stopHolds();                 // stop() mid-flight: running false, value keeps, no settled, velocity 0
void jumpIsSilent();              // jump(7): value 7, target 7, no settled, running false
void startAtTargetSettlesOnce();  // jump(5); start(0): settled count 1, running false
void disabledJumps();             // enabled false; setTarget(100): value 100 in the same call, settled 1;
                                  // jump(0); start(5000): value 100, settled 2
void longStallLandsOnTarget();    // setTarget(100); advance(30.0): value == 100.0, running false
void nanVelocity();               // start(qQNaN()) behaves like start(0)
void tickerDrives();              // enabled true; setTarget(100); QTRY_COMPARE(value, 100.0) within 2 s
void tickerStopsWhenIdle();       // FrameTicker: after stop() no tick arrives in 100 ms; start() twice ticks once per frame
```

- [ ] **Step 2: Run** the build. Expected: fails, `springvalue.h` not found.
- [ ] **Step 3: Implement** `FrameTicker`, `systemReducedMotion`, `SpringValue`, `ViewerSupport::reducedMotion`.
- [ ] **Step 4: Run** `cmake --build --preset dev && ctest --preset dev --output-on-failure`. Expected: all PASS.
- [ ] **Step 5: `tools/dev/reload`**, then commit the task's files: "SpringValue: a spring-driven value for QML, and the system's reduced-motion setting".

---

### Task 3: Viewer swipe on a spring

**Files:**
- Modify: `src/app/qml/Viewer.qml` (the "trackpad swipe / mouse wheel" section, around lines 186-301)
- Modify: `docs/superpowers/specs/2026-12-13-trackpad-swipe-navigation-design.md` (one dated line: the release slide is now a spring; see this plan's spec)

**Interfaces:**
- Consumes: `SpringValue` (Task 2). `SwipeTracker.released(step, velocity)`: `velocity` is the offset's velocity in px per **ms**, same sign as `slideX`.
- Produces: nothing new. The names `swipeSlide`, `swipeAnimating`, `swipeReleased`, `finishSwipe`, `cancelSwipe`, `settleSwipe` keep their meaning.

- [ ] **Step 1: Replace the `NumberAnimation { id: swipeSlide }`** with:

```qml
SpringValue {
    id: swipeSlide
    enabled: !root.reducedMotion
    onValueChanged: if (running) root.slideX = value
    onSettled: {
        root.slideX = value;
        if (root.swipeStep !== 0)
            root.finishSwipe();
    }
}
```

- [ ] **Step 2: Rewrite `swipeReleased` to take the velocity** and pass it from `onReleased: (step, velocity) => root.swipeReleased(step, velocity)`. Keep the existing decision of `go`. Then:
  - `swipeSlide.jump(slideX)`; `swipeSlide.tuning = go ? SpringValue.Snappy : SpringValue.Soft`; `swipeSlide.target = go ? -step * swipeSpan : 0`.
  - Start velocity is `velocity * 1000` (px/s). For a commit (`go`), cap its magnitude toward the target at `swipeSlide.noOvershootSpeed(distance left)` so the slide never passes the neighbor's landing spot, and use 0 when it points away from the target. For a spring-back, pass it uncapped up to 4000 px/s.
  - `swipeSlide.start(v)`.
- [ ] **Step 3: Replace every `swipeSlide.stop()` / `.restart()` / `.from` / `.to` / `.duration` use** in the file. `stop()` exists with the same meaning; `swipeAnimating` stays `swipeSlide.running`. A new drag while the slide runs already calls `finishSwipe()` or `stop()` (the `SwipeTracker` `onDraggingChanged` block): keep that order.
- [ ] **Step 4: Check `tests/bench_viewerswipe.cpp` and `tests/tst_*.cpp`** for anything that waits a fixed 250 ms for the slide; wait on `swipeAnimating` instead.
- [ ] **Step 5: Run** `cmake --build --preset dev && ctest --preset dev --output-on-failure && tools/dev/reload`. Expected: green, QML loads without errors.
- [ ] **Step 6: Commit** "Viewer swipe: the release slide is a spring that starts at the fingers' speed". Tell the owner what to check: a flick lands faster than a slow push past the threshold; spring-back settles softly; swiping again mid-slide still counts every swipe; mouse-wheel stepping unchanged.

---

### Task 4: Zoomed image: momentum, soft edges, sprung zoom

**Files:**
- Modify: `src/app/zoomcontroller.h`, `src/app/zoomcontroller.cpp`
- Modify: `src/app/qml/viewer/ViewerStage.qml` (the `DragHandler`, around line 366)
- Test: `tests/tst_zoommotion.cpp`

**Interfaces:**
- Consumes: Task 1 solver, `FrameTicker` and `systemReducedMotion` (Task 2), `core/zoom` unchanged.
- Produces on `ZoomController`:

```cpp
Q_PROPERTY(bool moving READ moving NOTIFY movingChanged)                    // a glide, edge spring or zoom spring runs
Q_PROPERTY(bool motionEnabled READ motionEnabled WRITE setMotionEnabled NOTIFY motionEnabledChanged)
                                                                           // default !systemReducedMotion()
Q_INVOKABLE void dragBegin();                                // stops any motion; pan stays where it is
Q_INVOKABLE void dragBy(double dx, double dy, double timeMs); // follows the pointer; rubber-bands past a limit
Q_INVOKABLE void dragEnd(double timeMs);                     // glide, or spring back when past a limit
Q_INVOKABLE void advance(double seconds);                    // one manual step; what the ticker calls
```

- Rules:
  - Per axis, the pan limit is `max(0, (display - area) / 2)`. An axis whose limit is 0 never moves in a drag, a glide or a spring (the existing rule: an axis that fits stays centered).
  - `dragBy` tracks a raw pan. Shown pan is the raw pan inside the limits, and `limit + rubberBand(raw - limit, area dimension)` beyond one. Samples of (time, raw pan) are kept for 80 ms for the release velocity, like `SwipeTracker::velocity`.
  - `dragEnd`: an axis past its limit springs back to the limit (`Soft`) starting at the release velocity. Other axes glide with `panFriction` when the release speed is at least 50 px/s. A glide that reaches a limit hands its velocity to a `Soft` spring toward that limit, capped at 3000 px/s. A drag released at rest inside the limits starts nothing.
  - `doubleClick` and `wheel` no longer apply their result at once. They set a goal scale from the same `core` functions (`doubleClickZoom`, `wheelZoom`, evaluated on a `Zoom` carrying the current goal scale when a zoom spring is running, else the current zoom) and remember the pointer. A `Snappy` spring runs on `ln(scale)`; every step applies `zoomAt(current, image, area, pointer, exp(value))`. When it settles, the scale is exactly the goal scale. A second `wheel` during the spring retargets it and keeps its velocity.
  - `pinchBy`, `zoomTo`, `panBy`, `reset`, and every image or area setter first stop all motion and bring pan back inside its limits, then act as today. `panBy` stays direct and hard-clamped (trackpad scroll while zoomed).
  - With `motionEnabled` false: `dragBy` hard-clamps, `dragEnd` starts nothing, `doubleClick` and `wheel` apply at once, exactly as before this task.
  - `zoomChanged` is emitted once per step, not once per axis.
- Update the class comment in `zoomcontroller.h` to describe the above.

- [ ] **Step 1: Write the failing tests** in `tests/tst_zoommotion.cpp`. Fixture: image 4000 x 3000, area 1000 x 800, `motionEnabled` true, `zoomTo(1.0, 500, 400)` (limits: x 1500, y 1100) unless stated.

```cpp
void limitsMatchCore();        // panBy(1e6, 1e6): panX == 1500, panY == 1100 (the controller's limit formula
                               // agrees with core); panBy(-2e6, -2e6): -1500, -1100
void dragFollowsPointer();     // dragBegin; dragBy(30, -20, t): panX +30, panY -20
void dragRubberBandsPastLimit(); // pan to x limit; dragBy(200, 0): panX in (1500, 1500 + 200 * 0.55];
                               // a further 200 adds less than the first 200
void releasePastLimitSpringsBack(); // dragEnd: moving true; advance(0.016) x 60: panX == 1500.0, moving false
void throwGlides();            // 5 dragBy of 20 px, 10 ms apart, dragEnd: moving true; panX keeps rising for
                               // several steps; final panX > released panX + 100; ends at rest, moving false
void slowReleaseStaysPut();    // dragBy steps then 200 ms without movement, dragEnd: moving false
void glideIntoEdgeReturns();   // start 100 px from the x limit, throw at ~3000 px/s toward it:
                               // max panX in (1500, 1500 + 200]; final panX == 1500.0
void dragCatchesGlide();       // throw, advance(0.05), dragBegin: moving false, pan unchanged by the call
void fittingAxisNeverMoves();  // image 4000 x 300 at scale 1 (y fits): diagonal drag and throw: panY == 0 throughout
void doubleClickSprings();     // from baseline, doubleClick(500, 400): scale unchanged in the same call,
                               // moving true; after advance x 60: scale == 1.0 exactly, moving false
void zoomKeepsPointerAnchored(); // doubleClick(200, 150) from baseline: at each of 20 steps the image point
                               // under (200, 150) is the same within 0.5 px, until a pan limit applies
void wheelRetargetsZoom();     // wheel(500, 400, -120); advance(0.03); wheel(500, 400, -120): final scale ==
                               // the scale core's wheelZoom gives applied twice from the start, within 1e-9
void doubleClickBackToBaseline(); // zoomed in; doubleClick: after settling scale == baseline, panX == panY == 0,
                               // atBaseline true
void areaChangeStopsMotion();  // throw; setAreaWidth(700): moving false, |panX| <= new x limit
void imageChangeStopsMotion(); // mid zoom spring; setImageWidth(2000): moving false, atBaseline true
void pinchStopsMotion();       // throw; pinchBy(500, 400, 1.1): moving false, pan inside limits
void motionDisabledIsInstant(); // motionEnabled false: doubleClick lands in the same call; dragBy past a limit
                               // stays at the limit; dragEnd leaves moving false
void oneSignalPerStep();       // QSignalSpy on zoomChanged: one emission per advance() during a diagonal glide
```

- [ ] **Step 2: Run** the build. Expected: fails, `dragBegin` is not a member.
- [ ] **Step 3: Implement** in `ZoomController`. Keep `core/zoom` calls as the only place zoom math lives; the controller adds the raw pan, the samples, two `MotionState`s for pan, one for `ln(scale)`, and a `FrameTicker` that runs only while `moving`.
- [ ] **Step 4: Wire `ViewerStage.qml`.** The `DragHandler` calls `zoomCtl.dragBegin()` when it becomes active, `zoomCtl.dragBy(dx, dy, Date.now())` on translation changes (same delta bookkeeping as today), and `zoomCtl.dragEnd(Date.now())` when it becomes inactive. Bind `motionEnabled` nowhere (the default reads the system). Leave the wheel `MouseArea`, `PinchHandler` and Cmd/Ctrl `WheelHandler` calls as they are.
- [ ] **Step 5: Run** `cmake --build --preset dev && ctest --preset dev --output-on-failure && tools/dev/reload`. Expected: green, including the existing `zoom` test untouched.
- [ ] **Step 6: Commit** "Zoomed image: thrown pans glide, edges give and spring back, zoom steps spring". Owner checks: throw a zoomed image and it glides; drag past an edge and release; double-click zooms toward the pointer and back; Cmd+wheel notches add up smoothly; trackpad two-finger pan and pinch feel as before; arrows still navigate while zoomed.

---

### Task 5: Notched mouse wheel on a spring

**Files:**
- Modify: `src/app/qml/components/WheelScroller.qml`

**Interfaces:**
- Consumes: `SpringValue` (Task 2).

- [ ] **Step 1: Replace `property NumberAnimation _anim`** with a `SpringValue` (`tuning: SpringValue.Scroll`), keeping the id `anim`:

```qml
property SpringValue _anim: SpringValue {
    id: anim
    tuning: SpringValue.Scroll
    onValueChanged: if (running) root.flickable.contentY = value
    onSettled: root.flickable.contentY = value
}
```

- [ ] **Step 2: In the notch branch of `onWheel`** (after the `ay === 0` check): when the spring is idle, `anim.jump(f.contentY)` first; compute `_goal` as today (`from` is `_goal` while `anim.running`, else `f.contentY`); then `anim.target = _goal`. Remove `anim.stop(); anim.to = ...; anim.start()`. Do not reset velocity between notches: that is the point.
- [ ] **Step 3: `_moveBy` keeps its `anim.stop()`.** The phased (trackpad) branch is otherwise untouched. Update the file's header comment: "with a short ease" becomes "on a spring, so quick notches add up".
- [ ] **Step 4: Guard the content shrinking under a running spring:** in `onValueChanged`, write `_clamp(value)`; when the clamped value differs from `value`, `anim.jump(clamped)`.
- [ ] **Step 5: Run** `cmake --build --preset dev && ctest --preset dev --output-on-failure && tools/dev/reload`.
- [ ] **Step 6: Commit** "Wheel scrolling: notches move a spring, so fast spinning builds up smoothly". Owner checks with a notched mouse: single notch moves the same distance as before; fast spinning is smooth and stops at the list's ends without a bounce; trackpad scrolling unchanged.

---

### Task 6: Open/close flight on a spring, reversible

**Files:**
- Modify: `src/app/qml/Viewer.qml` (the "open / close morph" section, around lines 640-835, and the `morphLayer` item near line 977)

**Interfaces:**
- Consumes: `SpringValue` (Task 2), tuning `Flight`.
- Produces: nothing new. `morphT` keeps its meaning (0 = the tile, 1 = the displayed image) and `morphPhase` its values.

- [ ] **Step 1: Replace `NumberAnimation { id: morphAnim }`** with a `SpringValue { id: morphAnim; tuning: SpringValue.Flight; epsilon: 0.002; enabled: !root.reducedMotion }` whose `onValueChanged` writes `root.morphT` while running and whose `onSettled` runs the body of the old `onFinished` unchanged. Where the code set `from`/`to` and called `restart()`: `morphAnim.jump(from); morphAnim.target = to`.
- [ ] **Step 2: Close during open.** In `requestClose`, when `morphPhase === "enter"` and `morphAnim.running`: do the same bookkeeping as today (fullscreen, picker, `cancelSwipe`, `closing = true`, `chromeIn = false`, `hideControls()`, `veil = 0`, `backdropIn = false`) but do **not** stop `morphAnim`, do not recompute `_morphFrom` / `_morphTo` (they already have 0 = tile, 1 = image) and do not change the layer's images. Set `morphPhase = "leave"` and `morphAnim.target = 0`. The flight turns around from where it is, keeping its velocity. `enterStart` and `handoff` are stopped as today.
- [ ] **Step 3: Open during close.** Add a `TapHandler` on `morphLayer`, enabled only while `morphPhase === "leave"` and `morphAnim.running`. On tap: `closing = false`, `chromeIn = true`, `veil = 1`, `backdropIn = true`, `morphPhase = "enter"`, `morphAnim.target = 1`. Landing then goes through `finishEnter(false)` as a normal open. `closeFade` is not running on this path (it is only used when there is no tile). If `requestClose` exited fullscreen, it stays exited.
- [ ] **Step 4: Check the callers of `closing` and `closeRequested`** in the file and in whatever hosts the viewer: nothing may tear the viewer down before `closeRequested` fires. If the host acts on `closing` directly, say so and stop; do not work around it.
- [ ] **Step 5: Leave** `Theme.viewerMorphMs`, `MorphNumber`, the veil, backdrop and chrome Behaviors and the 200 ms `handoff` fade as they are. Update the section comment: the flight is a spring (`Flight` tuning) and can be reversed.
- [ ] **Step 6: Run** `cmake --build --preset dev && ctest --preset dev --output-on-failure && tools/dev/reload`.
- [ ] **Step 7: Commit** "Viewer open/close: the flight is a spring and turns around mid-flight". Owner checks: open and close look as before from rest; Esc right after clicking a tile turns the image around without a jump; clicking the flying image during close brings it back; with the system's reduce-motion setting on, open and close are instant.

---

### After the last task

- [ ] `ctest --preset bench` and compare `bench_viewerswipe` with its budget; report the numbers.
- [ ] `cmake --preset asan && cmake --build --preset asan && ctest --preset asan`.
- [ ] Merge the branch into `native`.
