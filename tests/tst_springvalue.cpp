#include "frameticker.h"
#include "springvalue.h"

#include <QSignalSpy>
#include <QtTest>

#include <limits>

namespace
{

void steps(SpringValue &spring, int count, double dt = 0.016)
{
    for (int i = 0; i < count; ++i)
        spring.advance(dt);
}

} // namespace

// Time is driven with advance(); `enabled` is set in every test so the host's reduced-motion
// setting does not matter.
class TestSpringValue : public QObject
{
    Q_OBJECT
private slots:
    void targetStartsMotion()
    {
        SpringValue spring;
        spring.setEnabled(true);
        QSignalSpy settled(&spring, &SpringValue::settled);
        spring.setTarget(100);
        QVERIFY(spring.running());
        QCOMPARE(spring.value(), 0.0);
        steps(spring, 40);
        QCOMPARE(spring.value(), 100.0);
        QCOMPARE(spring.velocity(), 0.0);
        QVERIFY(!spring.running());
        QCOMPARE(settled.count(), 1);
    }

    void retargetKeepsVelocity()
    {
        SpringValue spring;
        spring.setEnabled(true);
        spring.setTarget(100);
        spring.advance(0.05);
        const double v = spring.velocity();
        const double x = spring.value();
        QVERIFY(v > 0);
        spring.setTarget(-50);
        QCOMPARE(spring.velocity(), v);
        QCOMPARE(spring.value(), x);
        QVERIFY(spring.running());
        // It keeps going up for a moment before turning around: no jump, no restart from rest.
        spring.advance(0.005);
        QVERIFY(spring.value() > x);
        steps(spring, 80);
        QCOMPARE(spring.value(), -50.0);
    }

    void startHandsOffVelocity()
    {
        SpringValue rest;
        rest.setEnabled(true);
        rest.setTarget(100);
        rest.advance(0.016);

        SpringValue thrown;
        thrown.setEnabled(true);
        thrown.jump(0);
        thrown.setTarget(100);
        thrown.start(3000);
        QCOMPARE(thrown.velocity(), 3000.0);
        thrown.advance(0.016);
        QVERIFY(thrown.value() > rest.value());
    }

    void stopHolds()
    {
        SpringValue spring;
        spring.setEnabled(true);
        QSignalSpy settled(&spring, &SpringValue::settled);
        spring.setTarget(100);
        spring.advance(0.05);
        const double x = spring.value();
        spring.stop();
        QVERIFY(!spring.running());
        QCOMPARE(spring.value(), x);
        QCOMPARE(spring.velocity(), 0.0);
        spring.advance(0.05);
        QCOMPARE(spring.value(), x);
        QCOMPARE(settled.count(), 0);
    }

    void jumpIsSilent()
    {
        SpringValue spring;
        spring.setEnabled(true);
        QSignalSpy settled(&spring, &SpringValue::settled);
        spring.setTarget(100);
        spring.advance(0.05);
        spring.jump(7);
        QCOMPARE(spring.value(), 7.0);
        QCOMPARE(spring.target(), 7.0);
        QVERIFY(!spring.running());
        QCOMPARE(settled.count(), 0);
    }

    void startAtTargetSettlesOnce()
    {
        SpringValue spring;
        spring.setEnabled(true);
        QSignalSpy settled(&spring, &SpringValue::settled);
        spring.jump(5);
        spring.start(0);
        QCOMPARE(settled.count(), 1);
        QVERIFY(!spring.running());
        QCOMPARE(spring.value(), 5.0);
    }

    void disabledJumps()
    {
        SpringValue spring;
        spring.setEnabled(false);
        QSignalSpy settled(&spring, &SpringValue::settled);
        spring.setTarget(100);
        QCOMPARE(spring.value(), 100.0);
        QVERIFY(!spring.running());
        QCOMPARE(settled.count(), 1);
        spring.jump(0);
        spring.setTarget(100);
        QCOMPARE(settled.count(), 2);
        // A start with a velocity lands at once too.
        spring.jump(40);
        spring.setTarget(100);
        QCOMPARE(settled.count(), 3);
        spring.jump(40);
        spring.start(5000);
        QCOMPARE(spring.value(), 40.0);
        QCOMPARE(spring.velocity(), 0.0);
        QCOMPARE(settled.count(), 4);
    }

    // Turning motion off mid-flight lands the value at once.
    void disablingLandsRunningMotion()
    {
        SpringValue spring;
        spring.setEnabled(true);
        QSignalSpy settled(&spring, &SpringValue::settled);
        spring.setTarget(100);
        spring.advance(0.02);
        spring.setEnabled(false);
        QCOMPARE(spring.value(), 100.0);
        QVERIFY(!spring.running());
        QCOMPARE(settled.count(), 1);
    }

    void longStallLandsOnTarget()
    {
        SpringValue spring;
        spring.setEnabled(true);
        spring.setTarget(100);
        spring.advance(30.0);
        QCOMPARE(spring.value(), 100.0);
        QVERIFY(!spring.running());
    }

    void nanVelocity()
    {
        SpringValue spring;
        spring.setEnabled(true);
        spring.setTarget(100);
        spring.start(std::numeric_limits<double>::quiet_NaN());
        QCOMPARE(spring.velocity(), 0.0);
        steps(spring, 40);
        QCOMPARE(spring.value(), 100.0);
    }

    void noOvershootSpeedNeverPassesTarget()
    {
        SpringValue spring;
        spring.setEnabled(true);
        spring.setTarget(1000);
        spring.start(spring.noOvershootSpeed(1000));
        double max = 0;
        for (int i = 0; i < 500 && spring.running(); ++i) {
            spring.advance(0.004);
            max = std::max(max, spring.value());
        }
        QCOMPARE(spring.value(), 1000.0);
        QVERIFY(max <= 1000.0);
    }

    // `response` replaces the tuning's own until it is set back to 0.
    void responseOverridesTuning()
    {
        SpringValue spring;
        spring.setEnabled(true);
        const double own = spring.noOvershootSpeed(100);
        spring.setResponse(0.42);
        QCOMPARE(spring.noOvershootSpeed(100), own * 0.21 / 0.42);
        spring.setTarget(100);
        spring.advance(0.05);
        const double slow = spring.value();
        spring.setResponse(0);
        QCOMPARE(spring.noOvershootSpeed(100), own);
        spring.jump(0);
        spring.setTarget(100);
        spring.advance(0.05);
        QVERIFY(spring.value() > slow);
        spring.setResponse(-1);
        QCOMPARE(spring.response(), 0.0);
    }

    // The same motion measured from another origin: what is left to go and the speed stay.
    void shiftKeepsTheMotion()
    {
        SpringValue spring;
        spring.setEnabled(true);
        QSignalSpy settled(&spring, &SpringValue::settled);
        QSignalSpy running(&spring, &SpringValue::runningChanged);
        spring.setTarget(-100);
        spring.advance(0.05);
        const double left = spring.target() - spring.value();
        const double v = spring.velocity();
        spring.shift(100);
        QCOMPARE(spring.target(), 0.0);
        QCOMPARE(spring.target() - spring.value(), left);
        QCOMPARE(spring.velocity(), v);
        QVERIFY(spring.running());
        QCOMPARE(running.count(), 1);
        steps(spring, 40);
        QCOMPARE(spring.value(), 0.0);
        QCOMPARE(settled.count(), 1);
    }

    void tickerDrives()
    {
        SpringValue spring;
        spring.setEnabled(true);
        spring.setTarget(100);
        QTRY_COMPARE_WITH_TIMEOUT(spring.value(), 100.0, 2000);
        QVERIFY(!spring.running());
    }

    void tickerStopsWhenIdle()
    {
        FrameTicker ticker;
        QSignalSpy ticks(&ticker, &FrameTicker::tick);
        QVERIFY(!ticker.running());
        ticker.start();
        ticker.start();
        QVERIFY(ticker.running());
        QTest::qWait(200);
        QVERIFY(ticks.count() >= 2);
        double total = 0;
        for (const QList<QVariant> &tick : ticks) {
            const double dt = tick.at(0).toDouble();
            QVERIFY(dt > 0);
            QVERIFY(dt <= 0.1);
            total += dt;
        }
        QVERIFY(total <= 0.3); // one tick per frame, however often it was started
        ticker.stop();
        QVERIFY(!ticker.running());
        const qsizetype count = ticks.count();
        QTest::qWait(100);
        QCOMPARE(ticks.count(), count);
    }
};

QTEST_GUILESS_MAIN(TestSpringValue)
#include "tst_springvalue.moc"
