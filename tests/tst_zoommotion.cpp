#include "zoomcontroller.h"

#include "core/zoom.h"

#include <QSignalSpy>
#include <QtTest>

#include <cmath>

using namespace panbooru::core;

namespace
{

// Image 4000 x 3000 in a 1000 x 800 area at 100 %: pan limits are x 1500, y 1100.
void setUp(ZoomController &zoom, double imageWidth = 4000, double imageHeight = 3000)
{
    zoom.setMotionEnabled(true);
    zoom.setImageWidth(imageWidth);
    zoom.setImageHeight(imageHeight);
    zoom.setAreaWidth(1000);
    zoom.setAreaHeight(800);
    zoom.zoomTo(1.0, 500, 400);
}

void steps(ZoomController &zoom, int count, double dt = 0.016)
{
    for (int i = 0; i < count; ++i)
        zoom.advance(dt);
}

// A drag of `count` moves of (dx, dy), 10 ms apart, released right after the last one.
double throwBy(ZoomController &zoom, double dx, double dy, int count = 5, double t = 1000)
{
    zoom.dragBegin();
    for (int i = 0; i < count; ++i) {
        t += 10;
        zoom.dragBy(dx, dy, t);
    }
    zoom.dragEnd(t);
    return t;
}

// The image pixel under an area point.
ZoomPoint imagePoint(const ZoomController &zoom, double x, double y)
{
    return {(x - zoom.imageLeft()) / zoom.scale(), (y - zoom.imageTop()) / zoom.scale()};
}

} // namespace

class TestZoomMotion : public QObject
{
    Q_OBJECT
private slots:
    void limitsMatchCore()
    {
        ZoomController zoom;
        setUp(zoom);
        QCOMPARE(zoom.scale(), 1.0);
        zoom.panBy(1e6, 1e6);
        QCOMPARE(zoom.panX(), 1500.0);
        QCOMPARE(zoom.panY(), 1100.0);
        zoom.panBy(-2e6, -2e6);
        QCOMPARE(zoom.panX(), -1500.0);
        QCOMPARE(zoom.panY(), -1100.0);
    }

    void dragFollowsPointer()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.dragBegin();
        zoom.dragBy(30, -20, 1000);
        QCOMPARE(zoom.panX(), 30.0);
        QCOMPARE(zoom.panY(), -20.0);
        QVERIFY(!zoom.moving());
    }

    void dragRubberBandsPastLimit()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.panBy(1e6, 0);
        zoom.dragBegin();
        zoom.dragBy(200, 0, 1000);
        const double first = zoom.panX() - 1500;
        QVERIFY(first > 0);
        QVERIFY(first <= 200 * 0.55);
        zoom.dragBy(200, 0, 1010);
        const double second = zoom.panX() - 1500 - first;
        QVERIFY(second > 0);
        QVERIFY(second < first);
        // Coming back the same way returns to the limit: the band has no memory.
        zoom.dragBy(-400, 0, 1020);
        QVERIFY(std::abs(zoom.panX() - 1500) < 1e-6);
    }

    void releasePastLimitSpringsBack()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.panBy(1e6, 0);
        zoom.dragBegin();
        zoom.dragBy(200, 0, 1000);
        zoom.dragEnd(1300);
        QVERIFY(zoom.moving());
        QVERIFY(zoom.panX() > 1500);
        steps(zoom, 60);
        QCOMPARE(zoom.panX(), 1500.0);
        QVERIFY(!zoom.moving());
    }

    void throwGlides()
    {
        ZoomController zoom;
        setUp(zoom);
        throwBy(zoom, 20, 0);
        const double released = zoom.panX();
        QCOMPARE(released, 100.0);
        QVERIFY(zoom.moving());
        double previous = released;
        for (int i = 0; i < 5; ++i) {
            zoom.advance(0.016);
            QVERIFY(zoom.panX() > previous);
            previous = zoom.panX();
        }
        steps(zoom, 200);
        QVERIFY(zoom.panX() > released + 100);
        QVERIFY(zoom.panX() < 1500);
        QCOMPARE(zoom.panY(), 0.0);
        QVERIFY(!zoom.moving());
        const double rest = zoom.panX();
        steps(zoom, 5);
        QCOMPARE(zoom.panX(), rest);
    }

    void slowReleaseStaysPut()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.dragBegin();
        double t = 1000;
        for (int i = 0; i < 5; ++i) {
            t += 10;
            zoom.dragBy(20, 0, t);
        }
        zoom.dragEnd(t + 200);
        QVERIFY(!zoom.moving());
        steps(zoom, 5);
        QCOMPARE(zoom.panX(), 100.0);
    }

    void glideIntoEdgeReturns()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.panBy(1400, 0);
        throwBy(zoom, 30, 0, 3); // 3000 px/s toward the limit, released 10 px short of it
        QVERIFY(zoom.moving());
        double max = zoom.panX();
        for (int i = 0; i < 200; ++i) {
            zoom.advance(0.008);
            max = std::max(max, zoom.panX());
        }
        QVERIFY(max > 1500);
        QVERIFY(max <= 1700);
        QCOMPARE(zoom.panX(), 1500.0);
        QVERIFY(!zoom.moving());
    }

    void dragCatchesGlide()
    {
        ZoomController zoom;
        setUp(zoom);
        throwBy(zoom, 20, 10);
        zoom.advance(0.05);
        const double x = zoom.panX();
        const double y = zoom.panY();
        zoom.dragBegin();
        QVERIFY(!zoom.moving());
        QCOMPARE(zoom.panX(), x);
        QCOMPARE(zoom.panY(), y);
        zoom.advance(0.05);
        QCOMPARE(zoom.panX(), x);
        zoom.dragBy(5, 0, 5000);
        QCOMPARE(zoom.panX(), x + 5);
    }

    // Caught while it springs back from beyond an edge: it stays under the hand, no jump.
    void dragCatchesEdgeSpring()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.panBy(1e6, 0);
        zoom.dragBegin();
        zoom.dragBy(300, 0, 1000);
        zoom.dragEnd(1300);
        zoom.advance(0.01);
        const double x = zoom.panX();
        QVERIFY(x > 1500);
        zoom.dragBegin();
        QCOMPARE(zoom.panX(), x);
        zoom.dragBy(0.001, 0, 2000);
        QVERIFY(std::abs(zoom.panX() - x) < 0.01);
    }

    void fittingAxisNeverMoves()
    {
        ZoomController zoom;
        setUp(zoom, 4000, 300);
        QCOMPARE(zoom.panY(), 0.0);
        zoom.dragBegin();
        zoom.dragBy(40, 40, 1000);
        QCOMPARE(zoom.panX(), 40.0);
        QCOMPARE(zoom.panY(), 0.0);
        zoom.dragEnd(1300);
        throwBy(zoom, 20, 20);
        for (int i = 0; i < 200; ++i) {
            zoom.advance(0.016);
            QCOMPARE(zoom.panY(), 0.0);
        }
        QVERIFY(zoom.panX() > 140);
    }

    void doubleClickSprings()
    {
        ZoomController zoom;
        zoom.setMotionEnabled(true);
        zoom.setImageWidth(4000);
        zoom.setImageHeight(3000);
        zoom.setAreaWidth(1000);
        zoom.setAreaHeight(800);
        const double baseline = zoom.baseline();
        QCOMPARE(zoom.scale(), baseline);
        zoom.doubleClick(500, 400);
        QCOMPARE(zoom.scale(), baseline);
        QVERIFY(zoom.moving());
        zoom.advance(0.016);
        QVERIFY(zoom.scale() > baseline);
        QVERIFY(zoom.scale() < 1.0);
        steps(zoom, 60);
        QCOMPARE(zoom.scale(), 1.0);
        QVERIFY(!zoom.moving());
    }

    void zoomKeepsPointerAnchored()
    {
        ZoomController zoom;
        zoom.setMotionEnabled(true);
        zoom.setImageWidth(4000);
        zoom.setImageHeight(3000);
        zoom.setAreaWidth(1000);
        zoom.setAreaHeight(800);
        const ZoomPoint before = imagePoint(zoom, 200, 150);
        zoom.doubleClick(200, 150);
        for (int i = 0; i < 20; ++i) {
            zoom.advance(0.016);
            const ZoomPoint now = imagePoint(zoom, 200, 150);
            QVERIFY(std::abs(now.x - before.x) * zoom.scale() < 0.5);
            // Vertically the image is centered until it is taller than the area and the point
            // can stay put without opening a gap above it (scale 0.3 here).
            if (zoom.scale() >= 0.3)
                QVERIFY(std::abs(now.y - before.y) * zoom.scale() < 0.5);
        }
    }

    // The spring ends exactly where the instant zoom did, pan included.
    void zoomEndsWhereInstantZoomDoes()
    {
        ZoomController sprung;
        ZoomController instant;
        for (ZoomController *zoom : {&sprung, &instant}) {
            zoom->setImageWidth(4000);
            zoom->setImageHeight(3000);
            zoom->setAreaWidth(1000);
            zoom->setAreaHeight(800);
        }
        sprung.setMotionEnabled(true);
        instant.setMotionEnabled(false);
        sprung.doubleClick(200, 150);
        instant.doubleClick(200, 150);
        steps(sprung, 80);
        QVERIFY(!sprung.moving());
        QCOMPARE(sprung.scale(), instant.scale());
        QCOMPARE(sprung.panX(), instant.panX());
        QCOMPARE(sprung.panY(), instant.panY());
    }

    void wheelRetargetsZoom()
    {
        ZoomController zoom;
        setUp(zoom);
        const ZoomSize image{4000, 3000};
        const ZoomSize area{1000, 800};
        Zoom expected{1.0, 0, 0};
        expected = wheelZoom(expected, image, area, {500, 400}, -120);
        expected = wheelZoom(expected, image, area, {500, 400}, -120);

        zoom.wheel(500, 400, -120);
        QCOMPARE(zoom.scale(), 1.0);
        zoom.advance(0.03);
        const double mid = zoom.scale();
        QVERIFY(mid > 1.0);
        zoom.wheel(500, 400, -120);
        QCOMPARE(zoom.scale(), mid); // the second notch bends the motion, it does not jump
        zoom.advance(0.004);
        QVERIFY(zoom.scale() > mid);
        steps(zoom, 80);
        QVERIFY(!zoom.moving());
        QVERIFY(std::abs(zoom.scale() - expected.scale) < 1e-9);
    }

    void doubleClickBackToBaseline()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.panBy(300, 200);
        zoom.doubleClick(700, 300);
        QVERIFY(zoom.moving());
        steps(zoom, 80);
        QCOMPARE(zoom.scale(), zoom.baseline());
        QCOMPARE(zoom.panX(), 0.0);
        QCOMPARE(zoom.panY(), 0.0);
        QVERIFY(zoom.atBaseline());
        QVERIFY(!zoom.moving());
    }

    void areaChangeStopsMotion()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.panBy(1e6, 0);
        zoom.dragBegin();
        zoom.dragBy(300, 0, 1000);
        zoom.dragEnd(1300);
        QVERIFY(zoom.moving());
        zoom.setAreaWidth(700);
        QVERIFY(!zoom.moving());
        QVERIFY(std::abs(zoom.panX()) <= (4000 - 700) / 2.0);
        const double x = zoom.panX();
        steps(zoom, 5);
        QCOMPARE(zoom.panX(), x);
    }

    void imageChangeStopsMotion()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.wheel(500, 400, -240);
        zoom.advance(0.02);
        QVERIFY(zoom.moving());
        zoom.setImageWidth(2000);
        QVERIFY(!zoom.moving());
        QVERIFY(zoom.atBaseline());
        const double scale = zoom.scale();
        steps(zoom, 5);
        QCOMPARE(zoom.scale(), scale);
    }

    void pinchStopsMotion()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.panBy(1e6, 0);
        zoom.dragBegin();
        zoom.dragBy(300, 0, 1000);
        zoom.dragEnd(1300);
        QVERIFY(zoom.moving());
        zoom.pinchBy(500, 400, 1.1);
        QVERIFY(!zoom.moving());
        const double limit = (zoom.displayWidth() - 1000) / 2;
        QVERIFY(std::abs(zoom.panX()) <= limit + 1e-9);
    }

    void motionDisabledIsInstant()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.setMotionEnabled(false);
        zoom.panBy(1e6, 0);
        zoom.dragBegin();
        zoom.dragBy(200, 0, 1000);
        QCOMPARE(zoom.panX(), 1500.0);
        zoom.dragBy(-50, 0, 1010);
        QCOMPARE(zoom.panX(), 1450.0);
        zoom.dragBy(-50, 0, 1020);
        zoom.dragEnd(1020);
        QVERIFY(!zoom.moving());
        zoom.doubleClick(500, 400);
        QCOMPARE(zoom.scale(), zoom.baseline());
        QVERIFY(!zoom.moving());
        zoom.wheel(500, 400, -120);
        QVERIFY(zoom.scale() > zoom.baseline());
        QVERIFY(!zoom.moving());
    }

    // The viewer narrows the area for the details panel while the image is at its fit, and
    // widens it (and shifts the pan) once the user has zoomed in. It waits for the image to be
    // at rest (ViewerStage.syncArea); even if the area changed in the middle of a zoom spring's
    // first step, that must not end the spring.
    void zoomSurvivesAreaSwitch()
    {
        const double full = 1000;
        const double reserved = 300;
        auto make = [&](ZoomController &zoom, bool motion) {
            zoom.setMotionEnabled(motion);
            zoom.setImageWidth(2000);
            zoom.setImageHeight(3000);
            zoom.setAreaWidth(full - reserved);
            zoom.setAreaHeight(800);
            connect(&zoom, &ZoomController::zoomChanged, &zoom, [&zoom, full, reserved] {
                const double target = zoom.manual() ? full : full - reserved;
                if (target == zoom.areaWidth())
                    return;
                const bool wasManual = target == full && zoom.areaWidth() != full;
                zoom.setAreaWidth(target);
                if (wasManual)
                    zoom.panBy(-reserved / 2, 0);
            });
        };
        ZoomController sprung;
        ZoomController instant;
        make(sprung, true);
        make(instant, false);
        sprung.doubleClick(350, 400);
        instant.doubleClick(350, 400);
        QCOMPARE(instant.scale(), 1.0);
        QCOMPARE(instant.areaWidth(), full);
        steps(sprung, 80);
        QVERIFY(!sprung.moving());
        QCOMPARE(sprung.scale(), 1.0);
        QCOMPARE(sprung.areaWidth(), full);
        QVERIFY(std::abs(sprung.panX()) <= (2000 - full) / 2 + 1e-9);
    }

    // A wheel zoom, a resize or a two-finger pan in the middle of a drag does not drop the
    // drag: the image still follows the pointer afterwards.
    void dragSurvivesOtherInput()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.dragBegin();
        zoom.dragBy(30, 0, 1000);
        zoom.wheel(500, 400, -120);
        steps(zoom, 80);
        QVERIFY(!zoom.moving());
        double x = zoom.panX();
        zoom.dragBy(10, 0, 3000);
        QCOMPARE(zoom.panX(), x + 10);
        zoom.setAreaWidth(900);
        x = zoom.panX();
        zoom.dragBy(10, 0, 3010);
        QCOMPARE(zoom.panX(), x + 10);
        zoom.panBy(0, 25);
        x = zoom.panX();
        zoom.dragBy(-10, 0, 3020);
        QCOMPARE(zoom.panX(), x - 10);
        QCOMPARE(zoom.panY(), 25.0);
        zoom.dragEnd(4000);
        QVERIFY(!zoom.moving());
    }

    void oneSignalPerStep()
    {
        ZoomController zoom;
        setUp(zoom);
        throwBy(zoom, 20, 15);
        QSignalSpy changed(&zoom, &ZoomController::zoomChanged);
        for (int i = 1; i <= 10; ++i) {
            zoom.advance(0.016);
            QCOMPARE(changed.count(), i);
        }
    }

    // Wheel at the largest zoom, or a double-click that changes nothing: no motion starts.
    void nothingToDoStartsNothing()
    {
        ZoomController zoom;
        setUp(zoom);
        zoom.zoomTo(zoom.maxScale(), 500, 400);
        zoom.wheel(500, 400, -120);
        QVERIFY(!zoom.moving());
        zoom.dragBegin();
        zoom.dragEnd(1000);
        QVERIFY(!zoom.moving());
        zoom.dragEnd(1000);
        zoom.dragBy(10, 10, 1010); // without a drag: ignored
        QVERIFY(!zoom.moving());
    }
};

QTEST_GUILESS_MAIN(TestZoomMotion)
#include "tst_zoommotion.moc"
