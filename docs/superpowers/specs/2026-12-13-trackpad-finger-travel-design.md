# Viewer swipe: real finger travel instead of accelerated scroll deltas (macOS)

Follow-up to `2026-12-13-trackpad-swipe-navigation-design.md`.

## Why

macOS accelerates trackpad scroll deltas before any app sees them. Measured on the owner's
trackpad (124 x 76 mm), 2026-12-13: slow swipes report a steady 7 px per mm of finger travel, fast
ones up to 13.3 px/mm. A fast 36 mm swipe moved the post almost twice as far as a slow 36 mm one.
The owner wants the post to move by how far the fingers actually travel.

## Goals, non-goals, anti-goals

- Goal: on macOS, while the viewer swipe drags, the post moves by finger travel on the trackpad
  (unaccelerated), at today's slow-swipe feel: 7 px/mm before the existing 2x gain (14 px/mm).
- Goal: everything else stays: scroll phases still start and end a swipe and mark inertia; axis
  lock, flick, landing ease, wheel steps and zoomed panning are unchanged.
- Non-goal: Linux (keeps scroll deltas); panning a zoomed image (keeps scroll deltas).
- Anti-goal: trackpad touches reaching Qt Quick (the first spike let them through and a swipe
  got stuck); touch reporting left on when the viewer is closed; a swipe breaking when no finger
  data arrives (Magic Mouse, other devices): it falls back to scroll deltas.

## Approaches

- **A. Native finger reader + tracker input (picked).** A small macOS-only QML element turns on
  indirect touches for the viewer's window, reads `NSTouch` positions from gesture events (local
  monitor, that window only), and emits finger travel in mm. Qt's own trackpad touch events for
  that window are swallowed by an event filter. `SwipeTracker` takes finger travel and, once any
  arrives in a gesture, uses it for the horizontal offset instead of the scroll delta.
- **B. Qt touch events in QML.** Rejected: letting touches into Qt Quick is what broke the spike.
- **C. Undo the acceleration curve from scroll deltas.** Rejected: the curve is private and
  speed-dependent, and the scrolling-speed setting changes it.

## Design

- `TrackpadFingers` (QML element, `src/app/trackpadfingers.h`; macOS implementation in
  `trackpadfingers_mac.mm`, no-op elsewhere in `trackpadfingers.cpp`): property `window`
  (QWindow*). While set: the window's view allows indirect touches; gesture events of that window
  give the centroid of touching fingers (normalized x times the device width in mm, rebased when
  the finger count changes); `signal moved(double dxMm, double timeMs)`. Qt `TouchBegin/Update/End/Cancel`
  events from touchpad devices to that window are dropped. Unset or destroyed: touches off,
  monitor and filter removed (previous `allowedTouchTypes` restored).
- `SwipeTracker::fingerTravel(double dxMm, double timeMs)` (+ `fingerScale`, px per mm before gain, default 7):
  counted only while a gesture is undecided or horizontal; from the first call in a gesture the
  horizontal travel comes only from fingers (scroll dx still feeds the vertical axis lock).
  Velocity, flick, ease and release work on the resulting offset as before.
- `Viewer.qml`: `TrackpadFingers { window: root.Window.window; onMoved: (dxMm, timeMs) => swipe.fingerTravel(dxMm, timeMs) }`.

## Momentum is not a swipe (2026-12-15)

Logged on the owner's trackpad after a fast swipe: the gesture ends (ScrollEnd), and about 8 ms
later the momentum begins as a new gesture (a ScrollBegin carrying a delta, then ScrollMomentum
only), while the lifting fingers still report a little travel. That travel locked the momentum
gesture as a swipe, and its first momentum event released it as a flick: one swipe moved two
posts. A gesture now locks only once it has had a ScrollUpdate, which a momentum gesture never
has; finger travel before that is kept and counts when the first update comes.

## Left to the builder

Exact rebase rules for fingers landing / lifting mid-gesture, log line for the device size, the
CMake wiring for the `.mm` file. Feel is judged by the owner after the build.
