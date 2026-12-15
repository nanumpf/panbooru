# Viewer: trackpad swipe to the previous / next post

> 2026-12-14: the slide after lift-off is no longer a fixed-length animation. It is a spring that
> starts at the fingers' speed, and a new drag that catches a slide or a spring-back goes on from
> where the post is. See `2026-12-14-gesture-physics-design.md`. The thresholds below are unchanged.

## Why

The owner has always wanted to flip through posts in the viewer with a two-finger trackpad swipe.
The web app dropped it because Firefox does not report where a trackpad gesture begins and ends,
so any swipe detection was guesswork (cooldowns, double skips). The spec snapshot records that
outcome as "no trackpad next/previous navigation" (`docs/spec/Panbooru-UI-Decisions.md` sections
17 and 19, `Panbooru-Design-Handoff.md`, `Panbooru-Specification.md` F zoom). The native app gets
real gesture phases from macOS, so the reason for that rule is gone. **This design supersedes those
spec lines for the native app**; the spec snapshot itself is not edited (it mirrors the source
commit in `docs/spec/SOURCE.md`).

## Goals, non-goals, anti-goals

- Goal: at the initial zoom, a horizontal two-finger swipe drags the current post sideways with the
  fingers while the neighbor slides in beside it (Photos / Safari back-swipe feel). Lifting the
  fingers either completes the move or springs back.
- Goal: when zoomed in, two-finger scrolling keeps panning exactly as today.
- Non-goal: three-finger / system swipe gestures, vertical navigation, touch-screen swipes (Android
  is the Compose app).
- Anti-goal: one swipe moving more than one post; trackpad inertia after lift-off flipping a post;
  a pan of a zoomed image that hits the edge turning into a navigation; a blank or jumping frame
  when the swipe completes; a mouse wheel spin sliding or rubber-banding like a swipe.

## Behavior

- **Who navigates:** only when the stage is at its initial zoom (`zoomCtl.atBaseline`). Zoomed in,
  two-finger scroll pans; reaching the pan edge never navigates (zoom out or double-click first).
- **Videos** navigate by swipe like stills (they have no zoom). Swipes on the video bar do nothing
  (it already swallows wheel events).
- **Blurred (blacklisted) posts** can be swiped away like the arrow keys leave them. Only the swipe
  is enabled there: zoom, pan and double-click stay off. The blacklisted glass card (Show / Next,
  in `Viewer.qml`) moves with the stage, so it does not stay behind while the art slides off.
- **Target** is the same as the arrow keys: `stepTarget(±1)` (skips blurred posts). Swipe left
  (content moves left) = next, swipe right = previous. The content always follows the fingers,
  whatever the natural-scrolling setting: deltas are normalized with `event.inverted` (builder's
  call, as in Safari's back swipe).
- **Direction lock:** a gesture decides at its start whether it is horizontal (|dx| > |dy| over the
  first few px). A vertical gesture does nothing at the initial zoom for its whole duration; a
  horizontal one ignores dy.
- **During the drag:** the current post translates by the finger offset. The neighbor in that
  direction slides in from the edge, separated by a small gap. With no neighbor (first / last post,
  or `stepTarget` returns -1) the drag is rubber-banded (resistance, e.g. offset × 0.3) and always
  springs back.
- **On lift-off** (phase `ScrollEnd`, or the first `ScrollMomentum` event): commit if the drag passed
  ~1/3 of the stage width, or if the recent velocity is a flick in the drag direction above a
  threshold; otherwise spring back. All momentum events of that gesture are ignored afterwards; our
  own animation finishes the motion (~250 ms, ease-out, starting from the finger velocity where
  practical).
- **On commit:** when the slide animation lands, the viewer calls the same path as an arrow key
  (`move(±1)`: direction, `goTo`, hide controls, prefetch). The neighbor preview stays on top, in
  the same place, until the real stage reports `ready` for the new post, then disappears; the
  existing post-change transition is skipped for swipe-initiated moves so nothing animates twice.
- **Interruptions:** a new gesture starting while a commit slide runs lands it at once and takes
  over (a spring-back just stops), so quick successive swipes all count. (Changed after the
  owner's trackpad test: ignoring them dropped 9 of ~50 swipes.) Keyboard navigation during a drag cancels the drag (snap back without
  animation) and then navigates. The open/close morph, `removing` and `closing` block swipes, as
  they block `move()`.
- **Mouse wheels** (events with no phase, `Qt.NoScrollPhase`) act like the arrow keys at the
  initial zoom: each notch (120 units of `angleDelta`, accumulated so high-resolution wheels add
  up) steps one post through `move(±1)`, with no slide. Wheel down or right = next, up or left =
  previous. Zoomed in, the wheel pans as today. (Owner's decision.)

## Approaches

- **1. Preview image beside the single stage (picked by the owner).** One `ViewerStage` as today;
  during a drag it is translated, and a lightweight `Image` of the neighbor (the already-warmed
  still from `prefetch()`, or the poster/thumbnail for videos) slides in next to it. On commit the
  viewer switches posts normally and the preview hides once the real stage is ready. Keeps zoom,
  video, blur and the open/close morph untouched. Risk: a visible jump at the preview → stage
  handoff; mitigated by placing the preview at exactly the neighbor's fitted display rect and using
  the same image source so the cache serves it.
- **2. Strip of three full stages.** Rejected: the viewer is built around one stage; three would
  mean three video surfaces, duplicated zoom/loading state and a reworked morph.
- **(Discrete flick, no finger following.)** Rejected by the owner in favor of follow-the-fingers.

## Parts

- **Gesture logic in C++, tested** (`src/app`, next to `ViewerLogic` / `ZoomController`): a small
  `SwipeTracker` (QML-instantiable or a pure function set) that takes wheel events (phase,
  pixelDelta, timestamp, inverted, stage width, whether a neighbor exists in each direction) and
  exposes `offset`, `axis` (none / horizontal / vertical), and on end an outcome (commit -1 / +1, or
  cancel) plus a release velocity. Pure logic, Qt Test coverage in a new `tests/tst_swipetracker.cpp`
  for: lock to axis, rubber band without neighbor, distance commit, flick commit, slow short drag
  cancels, momentum ignored, mouse wheel (no phase) steps one post per notch and accumulates partial notches.
- **ViewerStage input:** the plain-`WheelHandler` routes phased events to the tracker when
  `atBaseline` (or video, or blurred), and to `panBy` otherwise, as now. Today the `input` item is
  disabled for video and blurred posts; the swipe handler needs to work there while the zoom, pan
  and tap handlers stay off.
- **Slide transform covers** the stage, the notes layer and the blacklisted glass card; the top
  chrome, edge buttons, side panel and video bar stay put.
- **Viewer slide layer:** the translation of the stage and the neighbor preview, the commit and
  spring-back animations, and the handoff after `move()`. Neighbor display rect computed the same
  way the stage fits an image at baseline (reuse `ZoomController` math rather than duplicating it).
- **Docs:** a short note in `docs/NATIVE-PLAN.md` (or the viewer docs) that trackpad swipe
  navigation is in, superseding the spec snapshot's rule.

## First step: feasibility probe

Before building, a throwaway probe logs real wheel events from the owner's trackpad (phase,
pixelDelta, angleDelta, inverted, timestamp) for a few swipes, flicks and slow drags, to confirm
Qt 6.12 on this macOS delivers `ScrollBegin → ScrollUpdate… → ScrollEnd → ScrollMomentum…` cleanly
(QML's `WheelEvent` exposes `phase` and `inverted` in Qt 6.12). If phases are missing or unreliable,
stop and come back to the owner.

## Left to the builder

Exact thresholds (commit distance, flick velocity, rubber-band factor, axis-lock distance,
animation durations and curve), the gap between posts, whether the preview also covers the
backdrop blur cross-fade, and where the slide layer lives in the QML file split. Tune by feel with
the owner after the first build.
