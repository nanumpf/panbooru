# Gesture physics (desktop)

Approved by the owner on 2026-12-14 ("sounds right, run with it"). Desktop Qt app only; the
Compose Android app is out of scope.

## Why

Motion in the app is fixed-length animation with an ease-out curve. It ignores how fast the hand
was moving and cannot be caught mid-flight, so it does not feel physical. The owner wants motion
that feels real.

## Goals

- Motion that follows or finishes a gesture is driven by physics: springs instead of durations,
  the animation starts at the hand's release velocity, and anything in flight can be caught or
  retargeted from its current position and velocity.
- One shared engine and a small set of named tunings, so every gesture feels like the same app.

## Non-goals

- The Compose Android app and the Qt phone layout (`TouchScroller`, `BottomSheet`).
- Panels, the sidebar, toasts, popovers, hover states. These are not gesture motion.

## Anti-goals

- New appearance animation. Popups, overlays and hover states stay instant (owner preference,
  2026-12-13). Physics goes only into things the user pushes.
- Bouncy, playful overshoot. Springs are critically damped or close to it; a settle is slight.
- Slower navigation. A slow, deliberate swipe may take as long as today; nothing takes longer.

## Constraints

- The system's reduced-motion setting turns physics motion off (values jump to their target), as
  it does for the open/close flight today (`ViewerSupport.reducedMotion()`).
- macOS drives scroll momentum itself (`Qt.ScrollMomentum`); the app must not add its own on top.
- Existing gesture rules stay: `SwipeTracker`'s commit and flick thresholds, the zoom rules in
  `docs/spec/Panbooru-UI-Decisions.md`, and `core/zoom` (ported, vector-tested; not changed).
- `src/app` has no process-wide singletons. Dev build is `-Werror`.

## Approaches

1. **Own engine in C++ (chosen).** A pure spring and friction-glide solver, plus a QML element
   that steps it once per frame. Takes a start velocity, retargets mid-flight, unit-testable
   without a window.
2. **Qt's `SpringAnimation` / `Flickable` physics.** No start velocity on `SpringAnimation`, and
   retargeting restarts from rest, which is exactly the handoff that is missing today.
3. **Physics in QML JavaScript with `FrameAnimation`.** Works, but untestable with Qt Test in the
   way the rest of the gesture logic is, and each call site would grow its own copy.

The owner approved approach 1.

## Design

### Engine

- `Spring`: a damped spring on one value, solved in closed form (analytic, so it is stable at any
  frame time and gives the same result however the frames fall). State: value, velocity, target.
  Parameters: response (seconds) and damping ratio. Reports when it has settled (value and
  velocity within a threshold) and then sits exactly on the target.
- `Glide`: friction decay from a start velocity (exponential), with its resting point known up
  front so a caller can decide where a throw will land.
- Both are plain C++ with no Qt Quick dependency and have their own unit tests.
- `SpringValue` (QML element): `value`, `target`, `velocity`, `running`, a named `tuning`, and
  `enabled` for reduced motion. Setting `target` while running retargets, keeping velocity.
  `start(velocity)` hands off a release velocity; `stop()` holds; `jump(value)` sets without
  motion. Frames come from the item's window (`QQuickWindow::frameSwapped` or a
  `QQuickItem`-less equivalent that follows the display refresh).
- Tunings live in one place: `snappy` (navigation, zoom steps), `soft` (spring-back, edge
  return), `scroll` (wheel), `rebound` (swipe spring-back). Numbers are the builder's to set and the owner's to adjust.

### Where it goes, in this order

1. **Viewer swipe.** On release the slide to the neighbor or back to rest is a spring starting at
   the release velocity `SwipeTracker` already reports. A new drag catches a slide in flight
   (already the rule today; it now continues from the current position). Spring-back settles
   slightly; the slide onto the neighbor does not overshoot visibly.
   (2026-12-15, after the owner's trackpad test: with one stiff spring every release looked like
   the old 250 ms animation. The release speed now sets the spring's stiffness too, about 250 ms
   after a flick and 430 ms after a slow push, and the spring-back swings about 3 % past rest.
   The viewer switches to the neighbor while the slide still has a few pixels to go, or when a
   new drag catches it, and the rest of the motion carries on measured from the new post. Both
   neighbors have previews during a swipe, because a quick second one still shows the first.
   A catch holds the post: once a new swipe has begun (fingers merely landing or resting do
   not count, owner's call) it stops where it is and moves with the fingers only. Let go without
   a swipe of its own, it goes on to the nearer post.)
2. **Zoomed image.** A thrown pan glides on with the drag's release velocity. Past the edge the
   image resists while dragged (rubber band) and springs back on release; a glide that reaches
   the edge turns into that spring. Double-click and Cmd/Ctrl+wheel zoom spring to their target
   around the pointer; each further wheel notch retargets. Trackpad pinch stays direct.
3. **Mouse-wheel scrolling** (`WheelScroller`, notched wheels only). Notches move a spring's
   target, so quick notches add up smoothly instead of restarting an ease. Trackpad scrolling is
   untouched.
4. **Open/close flight.** The tile-to-image flight runs on a spring and can be reversed
   mid-flight (close during open, open during close) from where it is.

Each step is usable on its own and is committed separately.

## Left to the builder

- Exact tuning numbers, settle thresholds, and the rubber-band curve.
- Whether pan overscroll is modelled in `ZoomController` or in a wrapper around it; `core/zoom`
  itself stays as ported.
- How `SpringValue` gets its frame tick.
