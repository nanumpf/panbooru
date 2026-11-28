#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/zoom.h"

#include <cmath>

using namespace panbooru::core;

namespace
{

bool near(double a, double b)
{
    return std::abs(a - b) <= 1e-9 * std::max({1.0, std::abs(a), std::abs(b)});
}

ZoomSize size(const QJsonValue &value)
{
    const QJsonObject o = value.toObject();
    return {o.value("width").toDouble(), o.value("height").toDouble()};
}

ZoomPoint point(const QJsonValue &value)
{
    const QJsonObject o = value.toObject();
    return {o.value("x").toDouble(), o.value("y").toDouble()};
}

Zoom zoomOf(const QJsonValue &value)
{
    const QJsonObject o = value.toObject();
    return {o.value("scale").toDouble(), o.value("x").toDouble(), o.value("y").toDouble()};
}

bool sameZoom(const Zoom &a, const Zoom &b)
{
    return near(a.scale, b.scale) && near(a.x, b.x) && near(a.y, b.y);
}

const ZoomSize large{4000, 3000};
const ZoomSize small{800, 600};

} // namespace

class TstZoom : public QObject
{
    Q_OBJECT

private slots:
    // The cases below mirror zoom.spec.ts one for one.
    void fitsLargeImagesAndKeepsSmallNative()
    {
        QCOMPARE(containMinWidth, 1920.0);
        QCOMPARE(containMinHeight, 1080.0);
        const ZoomSize full{1000, 900};
        const ZoomSize panel{800, 900};
        QVERIFY(near(initialScale(large, full), std::min(1000.0 / 4000, 900.0 / 3000)));
        QVERIFY(initialScale(large, panel) < initialScale(large, full));
        QCOMPARE(initialScale(small, {2000, 2000}), 1.0);
        QVERIFY(near(initialScale(small, {400, 300}), 0.5));
    }

    void zoomsAroundPointerAndResets()
    {
        const ZoomSize area{800, 600};
        const ZoomPoint pointer{120, 80};
        const Zoom fitted = initialZoom(large, area);
        const ZoomPoint before = imageCoordinate(fitted, large, area, pointer);
        const Zoom native = doubleClickZoom(fitted, large, area, pointer);
        QCOMPARE(native.scale, 1.0);
        const ZoomPoint after = imageCoordinate(native, large, area, pointer);
        QVERIFY(near(after.x, before.x));
        QVERIFY(near(after.y, before.y));

        const Zoom reset = doubleClickZoom(native, large, area, pointer);
        QVERIFY(near(reset.scale, fitted.scale));
        QCOMPARE(reset.x, 0.0);
        QCOMPARE(reset.y, 0.0);

        const ZoomSize big{2000, 2000};
        const Zoom alreadyNative = initialZoom(small, big);
        QCOMPARE(doubleClickZoom(alreadyNative, small, big, {100, 100}).scale, 2.0);
    }

    void clampsEachAxisAndBoundsScale()
    {
        const ZoomSize area{800, 600};
        const ZoomSize wide{4000, 100};
        const Zoom clamped = panBy({1, 9999, 80}, wide, area, 0, 0);
        QCOMPARE(clamped.y, 0.0);
        QCOMPARE(clamped.x, (4000.0 - 800) / 2);

        const Zoom fitted = initialZoom(large, area);
        const Zoom shrunk = wheelZoom(fitted, large, area, {400, 300}, 100000);
        QVERIFY(near(shrunk.scale, fitted.scale));
        const Zoom expanded = wheelZoom(fitted, large, area, {400, 300}, -100000);
        QCOMPARE(expanded.scale, maxScale);
        QCOMPARE(maxScale, 8.0);
    }

    void resetsForNewPostAndRetainsManualScale()
    {
        const ZoomSize area{1600, 900};
        const Zoom zoomed = wheelZoom(initialZoom(large, area), large, area, {200, 150}, -400);
        const Zoom next = initialZoom(small, area);
        QCOMPARE(next.x, 0.0);
        QCOMPARE(next.y, 0.0);
        QVERIFY(next.scale != zoomed.scale);

        const Zoom retained = retainZoom(zoomed, large, {1100, 900});
        QVERIFY(near(retained.scale, zoomed.scale));
        QVERIFY(near(retained.x, zoomed.x));
        QVERIFY(near(retained.y, zoomed.y));
    }

    void asksForOriginalOnceUpscaled()
    {
        QVERIFY(!needsOriginal(large, initialScale(large, {800, 600})));
        QVERIFY(needsOriginal(large, 1));
    }

    // Extra: spec rule "centered on an axis that fits, bounded pan on overflowing axes".
    void centersAxisThatFits()
    {
        const ZoomSize area{800, 600};
        const ZoomSize wide{4000, 100};
        const Zoom z = panBy({1, 0, 300}, wide, area, 0, 500);
        QCOMPARE(z.y, 0.0);
        const Zoom edge = panBy({1, 0, 0}, wide, area, -99999, 0);
        QCOMPARE(edge.x, -(4000.0 - 800) / 2);
    }

    void matchesTypeScript()
    {
        QFile file(QStringLiteral(VECTORS_DIR "/zoom.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        const QJsonObject constants = root.value("constants").toObject();
        QCOMPARE(containMinWidth, constants.value("containMinWidth").toDouble());
        QCOMPARE(containMinHeight, constants.value("containMinHeight").toDouble());
        QCOMPARE(maxScale, constants.value("maxScale").toDouble());

        const QJsonArray cases = root.value("cases").toArray();
        QVERIFY(cases.size() > 100);
        for (const QJsonValue &value : cases) {
            const QJsonObject c = value.toObject();
            const QString op = c.value("op").toString();
            const ZoomSize image = size(c.value("image"));
            const ZoomSize area = size(c.value("area"));
            const ZoomPoint pointer = point(c.value("pointer"));
            const Zoom zoom = zoomOf(c.value("zoom"));
            const QJsonValue result = c.value("result");
            const QByteArray label = QJsonDocument(c).toJson(QJsonDocument::Compact);
            bool ok = true;
            if (op == "initialScale") {
                ok = near(initialScale(image, area), result.toDouble());
            } else if (op == "initialZoom") {
                ok = sameZoom(initialZoom(image, area), zoomOf(result));
            } else if (op == "needsOriginal") {
                ok = needsOriginal(image, c.value("scale").toDouble()) == result.toBool();
            } else if (op == "imageCoordinate") {
                const ZoomPoint p = imageCoordinate(zoom, image, area, pointer);
                ok = near(p.x, result.toObject().value("x").toDouble()) &&
                     near(p.y, result.toObject().value("y").toDouble());
            } else if (op == "doubleClickZoom") {
                ok = sameZoom(doubleClickZoom(zoom, image, area, pointer), zoomOf(result));
            } else if (op == "wheelZoom") {
                ok = sameZoom(wheelZoom(zoom, image, area, pointer, c.value("deltaY").toDouble()),
                              zoomOf(result));
            } else if (op == "zoomAt") {
                ok = sameZoom(zoomAt(zoom, image, area, pointer, c.value("scale").toDouble()),
                              zoomOf(result));
            } else if (op == "panBy") {
                ok = sameZoom(
                    panBy(zoom, image, area, c.value("dx").toDouble(), c.value("dy").toDouble()),
                    zoomOf(result));
            } else if (op == "retainZoom") {
                ok = sameZoom(retainZoom(zoom, image, area), zoomOf(result));
            } else {
                QFAIL(qPrintable("unknown op " + op));
            }
            QVERIFY2(ok, label.constData());
        }
    }
};

QTEST_APPLESS_MAIN(TstZoom)
#include "tst_zoom.moc"
