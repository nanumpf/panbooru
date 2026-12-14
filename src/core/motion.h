#pragma once

namespace panbooru::core
{

/// Physics for motion that follows a gesture
/// (docs/superpowers/specs/2026-12-14-gesture-physics-design.md). Values are in whatever unit
/// the caller animates, velocities in that unit per second, times in seconds.
struct MotionState {
    double value = 0;
    double velocity = 0;
};

/// `response`: seconds of one undamped oscillation (smaller = stiffer). `damping`: ratio, 1 =
/// critically damped (no overshoot from rest), below 1 overshoots a little.
struct SpringTuning {
    double response = 0.25;
    double damping = 1;
};

/// The app's springs. Snappy: navigation and zoom steps. Soft: springing back to rest or to an
/// edge. Scroll: mouse-wheel notches. Flight: the viewer's open/close flight.
enum class Tuning { Snappy, Soft, Scroll, Flight };
SpringTuning springTuning(Tuning tuning);

/// State after `dt` seconds of a damped spring pulling toward `target`. Solved in closed form,
/// so one long step lands where many short ones do. `dt` <= 0 returns `state`.
MotionState springStep(MotionState state, double target, SpringTuning tuning, double dt);
bool springSettled(MotionState state, double target, double valueEps, double velocityEps);
/// Largest start speed toward a target `distance` away that does not carry a critically damped
/// (or overdamped) spring past it.
double springNoOvershootSpeed(double distance, SpringTuning tuning);

/// Friction decay: the velocity falls by a factor e every 1 / `friction` seconds.
MotionState glideStep(MotionState state, double friction, double dt);
/// Where a glide comes to rest.
double glideRest(MotionState state, double friction);
inline constexpr double panFriction = 4.5;

/// Shown distance for a drag `distance` past an edge of a view `dimension` long: follows the
/// drag at `rubberBandFactor` at first, then ever less, never reaching `dimension`.
inline constexpr double rubberBandFactor = 0.55;
double rubberBand(double distance, double dimension);

} // namespace panbooru::core
