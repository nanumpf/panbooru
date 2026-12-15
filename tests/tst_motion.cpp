#include <QtTest>

#include "core/motion.h"

#include <algorithm>
#include <cmath>
#include <limits>

using namespace panbooru::core;

namespace
{

const QList<Tuning> allTunings{Tuning::Snappy, Tuning::Soft, Tuning::Scroll, Tuning::Flight,
                               Tuning::Rebound};

MotionState run(MotionState state, double target, SpringTuning tuning, double seconds,
                double dt = 0.001)
{
    const int steps = int(std::lround(seconds / dt));
    for (int i = 0; i < steps; ++i)
        state = springStep(state, target, tuning, dt);
    return state;
}

// Largest value a spring reaches on its way from `state` to `target`, sampled every millisecond.
double peak(MotionState state, double target, SpringTuning tuning, double seconds = 1.0)
{
    double max = state.value;
    for (int i = 0; i < int(seconds * 1000); ++i) {
        state = springStep(state, target, tuning, 0.001);
        max = std::max(max, state.value);
    }
    return max;
}

// Seconds until the spring stays within `eps` of the target (sampled every millisecond).
double timeToWithin(MotionState state, double target, SpringTuning tuning, double eps)
{
    double last = 0;
    for (int i = 1; i <= 3000; ++i) {
        state = springStep(state, target, tuning, 0.001);
        if (std::abs(state.value - target) >= eps)
            last = i / 1000.0;
    }
    return last;
}

} // namespace

class TestMotion : public QObject
{
    Q_OBJECT
private slots:
    void springReachesTarget()
    {
        for (Tuning tuning : allTunings) {
            const MotionState end = run({0, 0}, 100, springTuning(tuning), 1.0);
            QVERIFY(std::abs(end.value - 100) < 0.01);
            QVERIFY(std::abs(end.velocity) < 0.1);
        }
    }

    // Nothing is slower than the fixed animations it replaces (to within 1 % of the distance).
    void springCeilings()
    {
        QVERIFY(timeToWithin({0, 0}, 1000, springTuning(Tuning::Snappy), 10) <= 0.25);
        QVERIFY(timeToWithin({0, 0}, 1000, springTuning(Tuning::Soft), 10) <= 0.20);
        QVERIFY(timeToWithin({0, 0}, 1000, springTuning(Tuning::Scroll), 10) <= 0.14);
        QVERIFY(timeToWithin({0, 0}, 1, springTuning(Tuning::Flight), 0.01) <= 0.42);
    }

    // What waits for a motion to finish (the swipe's landing, the flight's handoff) is not kept
    // waiting longer than before either: the slide onto a neighbor after a flick (Snappy's
    // response) is within 4 px by 250 ms, the flight within 0.2 % by 420 ms.
    void completionCeilings()
    {
        QVERIFY(timeToWithin({1000.0 / 3, 0}, 1000, springTuning(Tuning::Snappy), 4) <= 0.25);
        QVERIFY(timeToWithin({0, 0}, 1, springTuning(Tuning::Flight), 0.002) <= 0.42);
    }

    void criticalNeverOvershoots()
    {
        QVERIFY(peak({0, 0}, 100, springTuning(Tuning::Snappy)) <= 100 + 1e-9);
    }

    void softOvershootIsSlight()
    {
        const double max = peak({0, 0}, 100, springTuning(Tuning::Soft));
        QVERIFY(max > 100);
        QVERIFY(max <= 102);
    }

    // A swipe that springs back visibly gives a little: about 3 % past rest.
    void reboundIsVisible()
    {
        const double max = peak({0, 0}, 100, springTuning(Tuning::Rebound));
        QVERIFY(max > 102);
        QVERIFY(max < 105);
    }

    // The slide onto a neighbor takes its time after a slow push and is as quick as the 250 ms
    // animation after a flick, with no step in between.
    void landingFollowsTheReleaseSpeed()
    {
        const auto landing = [](double speed) {
            const SpringTuning k{landingResponse(speed), 1};
            const double v = std::min(speed, springNoOvershootSpeed(840, k));
            return timeToWithin({0, v}, 840, k, 4);
        };
        QVERIFY(landing(0) >= 0.40);
        QVERIFY(landing(0) <= 0.45);
        QVERIFY(landing(6000) <= 0.25);
        double previous = landingResponse(0);
        for (double speed = 100; speed <= 8000; speed += 100) {
            const double response = landingResponse(speed);
            QVERIFY(response <= previous);
            QVERIFY(previous - response < 0.01);
            previous = response;
        }
        QCOMPARE(landingResponse(1e9), landingResponse(8000));
        QCOMPARE(landingResponse(-1000), landingResponse(0));
        QCOMPARE(landingResponse(std::numeric_limits<double>::quiet_NaN()), landingResponse(0));
    }

    void stepSplitInvariant()
    {
        for (Tuning tuning : allTunings) {
            const SpringTuning k = springTuning(tuning);
            const MotionState start{-40, 900};
            const MotionState whole = springStep(start, 100, k, 0.2);
            const MotionState split = run(start, 100, k, 0.2);
            QVERIFY(std::abs(whole.value - split.value) < 1e-6);
            QVERIFY(std::abs(whole.velocity - split.velocity) < 1e-6);
            // A long stall is one big step: it lands where many small ones do.
            const MotionState stall = springStep(start, 100, k, 0.5);
            const MotionState steps = run(start, 100, k, 0.5);
            QVERIFY(std::abs(stall.value - steps.value) < 1e-6);
            QVERIFY(std::abs(stall.velocity - steps.velocity) < 1e-6);
        }
        MotionState glide{10, 900};
        for (int i = 0; i < 200; ++i)
            glide = glideStep(glide, panFriction, 0.001);
        const MotionState whole = glideStep({10, 900}, panFriction, 0.2);
        QVERIFY(std::abs(whole.value - glide.value) < 1e-6);
        QVERIFY(std::abs(whole.velocity - glide.velocity) < 1e-6);
    }

    void velocityHandoff()
    {
        const SpringTuning k = springTuning(Tuning::Snappy);
        QVERIFY(timeToWithin({0, 2000}, 100, k, 1) < timeToWithin({0, 0}, 100, k, 1));
    }

    void noOvershootSpeed()
    {
        const SpringTuning k = springTuning(Tuning::Snappy);
        const double v = springNoOvershootSpeed(100, k);
        QVERIFY(v > 0);
        QCOMPARE(springNoOvershootSpeed(-100, k), v);
        QVERIFY(peak({0, v}, 100, k) <= 100 + 1e-9);
        QVERIFY(peak({0, v * 1.5}, 100, k) > 100);
    }

    void glideRestMatchesSteps()
    {
        const MotionState start{10, 900};
        QCOMPARE(glideRest(start, 4.5), 10 + 900 / 4.5);
        MotionState state = start;
        for (int i = 0; i < 5000; ++i)
            state = glideStep(state, 4.5, 0.001);
        QVERIFY(std::abs(state.value - glideRest(start, 4.5)) < 0.01);
        QVERIFY(std::abs(state.velocity) < 0.01);
    }

    void rubberBandShape()
    {
        const double d = 800;
        QCOMPARE(rubberBand(0, d), 0.0);
        double previous = 0;
        for (double x = 1; x < 5000; x += 37) {
            const double shown = rubberBand(x, d);
            QVERIFY(shown > previous);
            QVERIFY(shown < x);
            previous = shown;
        }
        QVERIFY(rubberBand(1e9, d) < d);
        QVERIFY(std::abs(rubberBand(1e-3, d) / 1e-3 - rubberBandFactor) < 1e-3);
        QCOMPARE(rubberBand(-120, d), -rubberBand(120, d));
    }

    void zeroAndNan()
    {
        const SpringTuning k = springTuning(Tuning::Snappy);
        const MotionState state{3, 40};
        for (double dt : {0.0, -1.0}) {
            const MotionState spring = springStep(state, 100, k, dt);
            QCOMPARE(spring.value, state.value);
            QCOMPARE(spring.velocity, state.velocity);
            const MotionState glide = glideStep(state, panFriction, dt);
            QCOMPARE(glide.value, state.value);
            QCOMPARE(glide.velocity, state.velocity);
        }
        const double nan = std::numeric_limits<double>::quiet_NaN();
        const MotionState fromNan = springStep({3, nan}, 100, k, 0.016);
        const MotionState fromRest = springStep({3, 0}, 100, k, 0.016);
        QCOMPARE(fromNan.value, fromRest.value);
        QCOMPARE(fromNan.velocity, fromRest.velocity);
        QCOMPARE(glideStep({3, nan}, panFriction, 0.016).value, 3.0);
        QCOMPARE(glideRest({3, nan}, panFriction), 3.0);
        QCOMPARE(rubberBand(50, 0), 0.0);
        QCOMPARE(springNoOvershootSpeed(0, k), 0.0);
        QVERIFY(springSettled({100, 0}, 100, 0.5, 10));
        QVERIFY(!springSettled({99, 0}, 100, 0.5, 10));
        QVERIFY(!springSettled({100, 50}, 100, 0.5, 10));
    }
};

QTEST_GUILESS_MAIN(TestMotion)
#include "tst_motion.moc"
