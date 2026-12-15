#include "core/motion.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace panbooru::core
{

namespace
{

double finite(double x)
{
    return std::isfinite(x) ? x : 0;
}

double omega(SpringTuning tuning)
{
    return 2 * std::numbers::pi / (tuning.response > 0 ? tuning.response : 0.25);
}

} // namespace

SpringTuning springTuning(Tuning tuning)
{
    switch (tuning) {
    case Tuning::Snappy:
        return {0.21, 1.0};
    case Tuning::Soft:
        return {0.19, 0.85};
    case Tuning::Scroll:
        return {0.13, 1.0};
    case Tuning::Flight:
        return {0.30, 1.0};
    case Tuning::Rebound:
        return {0.35, 0.75};
    }
    return {};
}

MotionState springStep(MotionState state, double target, SpringTuning tuning, double dt)
{
    if (!(dt > 0))
        return state;
    const double w = omega(tuning);
    const double z = tuning.damping > 0 ? tuning.damping : 1;
    const double x0 = finite(state.value) - target; // displacement from the target
    const double v0 = finite(state.velocity);
    double x = 0;
    double v = 0;
    if (std::abs(z - 1) < 1e-6) {
        // x(t) = (a + b t) e^(-w t)
        const double b = v0 + w * x0;
        const double e = std::exp(-w * dt);
        x = (x0 + b * dt) * e;
        v = (b - w * (x0 + b * dt)) * e;
    } else if (z < 1) {
        // x(t) = e^(-z w t) (a cos(wd t) + b sin(wd t))
        const double wd = w * std::sqrt(1 - z * z);
        const double b = (v0 + z * w * x0) / wd;
        const double e = std::exp(-z * w * dt);
        const double c = std::cos(wd * dt);
        const double s = std::sin(wd * dt);
        x = e * (x0 * c + b * s);
        v = e * ((b * wd - z * w * x0) * c - (x0 * wd + z * w * b) * s);
    } else {
        // x(t) = a e^(r1 t) + b e^(r2 t)
        const double root = w * std::sqrt(z * z - 1);
        const double r1 = -z * w + root;
        const double r2 = -z * w - root;
        const double a = (v0 - r2 * x0) / (r1 - r2);
        const double b = x0 - a;
        const double e1 = std::exp(r1 * dt);
        const double e2 = std::exp(r2 * dt);
        x = a * e1 + b * e2;
        v = a * r1 * e1 + b * r2 * e2;
    }
    return {target + x, v};
}

bool springSettled(MotionState state, double target, double valueEps, double velocityEps)
{
    return std::abs(state.value - target) < valueEps && std::abs(state.velocity) < velocityEps;
}

double springNoOvershootSpeed(double distance, SpringTuning tuning)
{
    return omega(tuning) * std::abs(finite(distance));
}

double landingResponse(double speed)
{
    const double fast = springTuning(Tuning::Snappy).response;
    const double at = std::clamp((finite(speed) - landingSlowSpeed) / (landingFastSpeed - landingSlowSpeed),
                                 0.0, 1.0);
    return landingSlow + (fast - landingSlow) * at;
}

MotionState glideStep(MotionState state, double friction, double dt)
{
    if (!(dt > 0))
        return state;
    const double v0 = finite(state.velocity);
    if (!(friction > 0))
        return {state.value + v0 * dt, v0};
    const double e = std::exp(-friction * dt);
    return {state.value + v0 / friction * (1 - e), v0 * e};
}

double glideRest(MotionState state, double friction)
{
    return friction > 0 ? state.value + finite(state.velocity) / friction : state.value;
}

double rubberBand(double distance, double dimension)
{
    if (!(dimension > 0) || !std::isfinite(distance))
        return 0;
    const double d = std::abs(distance);
    const double shown = (1 - 1 / (d * rubberBandFactor / dimension + 1)) * dimension;
    return distance < 0 ? -shown : shown;
}

} // namespace panbooru::core
