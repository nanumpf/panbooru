#include "orderglyph.h"

#include <QtTest>

#include <QFile>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>

#include <algorithm>
#include <cmath>

using namespace panbooru::app::orderglyph;

namespace {

const QList<Glyph> kGlyphs{Newest, Oldest, TopScore, Random, DateAdded};
const char *const kNames[]{"sort", "up", "star", "shuffle", "clock-plus"};

/// The strokes' united bounds (without the pen), of those with opacity > 0.
QRectF bounds(const QList<Stroke> &strokes)
{
    QRectF out;
    for (const Stroke &s : strokes) {
        if (s.opacity <= 0)
            continue;
        // Not QRectF::united: a horizontal or vertical line is an empty rectangle to it.
        const QRectF r = s.transform.mapRect(s.path.boundingRect());
        if (out.isNull())
            out = r;
        else
            out.setCoords(qMin(out.left(), r.left()), qMin(out.top(), r.top()),
                          qMax(out.right(), r.right()), qMax(out.bottom(), r.bottom()));
    }
    return out;
}

bool same(const QRectF &a, const QRectF &b)
{
    return std::abs(a.left() - b.left()) < 0.01 && std::abs(a.top() - b.top()) < 0.01 &&
           std::abs(a.right() - b.right()) < 0.01 && std::abs(a.bottom() - b.bottom()) < 0.01;
}

bool allOpaque(const QList<Stroke> &strokes)
{
    return std::ranges::all_of(strokes, [](const Stroke &s) { return s.opacity == 1; });
}

/// Whether a vertical line runs along x = 7, as the arrow's shaft does.
bool hasShaft(const QList<Stroke> &strokes)
{
    for (const Stroke &s : strokes) {
        const QPainterPath path = s.transform.map(s.path);
        for (int i = 1; i < path.elementCount(); ++i) {
            const QPointF a = path.elementAt(i - 1), b = path.elementAt(i);
            if (path.elementAt(i).isLineTo() && std::abs(a.x() - 7) < 0.1 &&
                std::abs(b.x() - 7) < 0.1 && std::abs(a.y() - b.y()) > 0.1)
                return true;
        }
    }
    return false;
}

/// Where `warp(u)` is `w`.
qreal unwarp(qreal w)
{
    return 1 - std::pow(1 - w, 0.2);
}

QImage canvas(int size)
{
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    return image;
}

} // namespace

class TstOrderGlyph : public QObject
{
    Q_OBJECT

    static void everyPair()
    {
        QTest::addColumn<int>("from");
        QTest::addColumn<int>("to");
        for (const Glyph a : kGlyphs)
            for (const Glyph b : kGlyphs)
                if (a != b)
                    QTest::addRow("%s to %s", kNames[a], kNames[b]) << int(a) << int(b);
    }

private slots:
    void glyphNames()
    {
        for (const Glyph g : kGlyphs)
            QCOMPARE(glyphFor(QString::fromLatin1(kNames[g])), g);
    }

    void endsAtTheTargetIcon_data() { everyPair(); }
    void endsAtTheTargetIcon()
    {
        QFETCH(int, from);
        QFETCH(int, to);
        const QList<Stroke> end = frame(Glyph(from), Glyph(to), 1), icon = rest(Glyph(to));
        QCOMPARE(end.size(), icon.size());
        QVERIFY(same(bounds(end), bounds(icon)));
        QVERIFY(allOpaque(end));
    }

    void startsAtTheSourceIcon_data() { everyPair(); }
    void startsAtTheSourceIcon()
    {
        QFETCH(int, from);
        QFETCH(int, to);
        const QList<Stroke> start = frame(Glyph(from), Glyph(to), 0), icon = rest(Glyph(from));
        QCOMPARE(start.size(), icon.size());
        QVERIFY(same(bounds(start), bounds(icon)));
        QVERIFY(allOpaque(start));
    }

    /// The last drawn frame gives way to the plain Icon without a jump: the resting strokes look
    /// like the svg file, at the bar's 16 px on a 1x and a 2x screen.
    void restIsTheSvgIcon_data()
    {
        QTest::addColumn<int>("glyph");
        QTest::addColumn<int>("size");
        for (const Glyph g : kGlyphs)
            for (const int size : {16, 32})
                QTest::addRow("%s at %d", kNames[g], size) << int(g) << size;
    }
    void restIsTheSvgIcon()
    {
        QFETCH(int, glyph);
        QFETCH(int, size);
        QSvgRenderer svg(
            QStringLiteral(":/qt/qml/Panbooru/icons/%1.svg").arg(QLatin1String(kNames[glyph])));
        QVERIFY(svg.isValid());
        QImage expected = canvas(size), actual = canvas(size);
        {
            QPainter painter(&expected);
            svg.render(&painter);
        }
        {
            QPainter painter(&actual);
            paint(&painter, rest(Glyph(glyph)), size, Qt::white);
        }
        int worst = 0;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                worst = qMax(worst, std::abs(qAlpha(expected.pixel(x, y)) -
                                             qAlpha(actual.pixel(x, y))));
        QVERIFY2(worst <= 2, qPrintable(QStringLiteral("alpha differs by %1").arg(worst)));
    }

    /// Only Random's drift may start left of the box; nothing leaves it above, below or right.
    void staysInsideTheBox_data() { everyPair(); }
    void staysInsideTheBox()
    {
        QFETCH(int, from);
        QFETCH(int, to);
        const bool drifts = from == Random || to == Random;
        const QRectF box(drifts ? -11 : 0, 0, drifts ? 35 : 24, 24);
        for (int i = 0; i <= 50; ++i) {
            const QRectF b = bounds(frame(Glyph(from), Glyph(to), i / 50.0));
            QVERIFY2(box.contains(b), qPrintable(QStringLiteral("u = %1").arg(i / 50.0)));
        }
    }

    void oldIconIsGoneEarly()
    {
        QVERIFY(hasShaft(rest(Newest)));
        QVERIFY(hasShaft(frame(Newest, Random, 0.02)));
        QVERIFY(!hasShaft(frame(Newest, Random, 0.25)));
    }

    void strokesDrawFromTheirStart()
    {
        // Date added arriving at p = 0.3: half of the circle, nothing else yet.
        const QList<Stroke> half = frame(TopScore, DateAdded, unwarp(0.2 + 0.8 * 0.3));
        const QPainterPath circle = rest(DateAdded).constFirst().path;
        QCOMPARE(half.size(), 2); // the leaving star and the circle
        const QPainterPath drawn = half.constLast().path;
        QVERIFY(std::abs(drawn.length() - circle.length() / 2) < 0.05);
        QCOMPARE(QPointF(drawn.elementAt(0)), QPointF(circle.elementAt(0)));
        const QPointF end = drawn.currentPosition() - QPointF(12, 12);
        QVERIFY(std::abs(std::hypot(end.x(), end.y()) - 10) < 0.02);
    }

    void arrowHeadOpensFromItsTip()
    {
        // Newest arriving at p = 0.675: its head is half open.
        const QList<Stroke> strokes = frame(TopScore, Newest, unwarp(0.2 + 0.8 * 0.675));
        const QPainterPath head = strokes.at(1).path;
        QCOMPARE(head.elementCount(), 3);
        const QPointF left = head.elementAt(0), tip = head.elementAt(1), right = head.elementAt(2);
        QCOMPARE(tip, QPointF(7, 20));
        QVERIFY(QLineF(left, QPointF(5, 18)).length() < 0.01);
        QVERIFY(QLineF(right, QPointF(9, 18)).length() < 0.01);
    }

    void flipPassesThroughFlat()
    {
        const auto lines = [](qreal u) {
            QList<qreal> ys;
            for (const Stroke &s : frame(Newest, Oldest, u).sliced(2))
                ys << std::round(s.transform.map(s.path.pointAtPercent(0)).y() * 100) / 100;
            return ys;
        };
        QVERIFY(bounds(frame(Newest, Oldest, unwarp(0.5)).first(2)).height() < 0.5);
        QVERIFY(bounds(frame(Oldest, Newest, unwarp(0.5)).first(2)).height() < 0.5);
        QCOMPARE(lines(0), QList<qreal>({4, 8, 12}));
        QCOMPARE(lines(1), QList<qreal>({12, 16, 20}));
    }

    void randomFadesInFromTheLeft()
    {
        // p = 0.2: the first arrow is on its way, the second has not started.
        const QList<Stroke> one = frame(DateAdded, Random, unwarp(0.2 + 0.8 * 0.2));
        const Stroke first = one.constLast();
        const qreal q = 0.2 / 0.78;
        QVERIFY(std::abs(first.transform.dx() + 11 * (1 - q)) < 0.01);
        QVERIFY(std::abs(first.opacity - 1.6 * q) < 0.01);
        // Both on their way: a fading arrow is one shape, its strokes do not show through.
        QCOMPARE(frame(DateAdded, Random, unwarp(0.2 + 0.8 * 0.4)).size(), 2);
    }

    void starNeverCollapses()
    {
        int seen = 0;
        for (int i = 0; i <= 200; ++i) {
            const qreal u = i / 200.0, w = 1 - std::pow(1 - u, 5);
            if ((w - 0.2) / 0.8 <= 0.001)
                continue;
            const QPainterPath star = frame(Newest, TopScore, u).constLast().path;
            const QPointF start = star.elementAt(0), end = star.currentPosition();
            QVERIFY(QLineF(start, end).length() < 0.01);
            const QPolygonF polygon = star.toFillPolygon(QTransform::fromScale(10, 10));
            qreal area = 0;
            for (int k = 0; k < polygon.size(); ++k) {
                const QPointF a = polygon[k], b = polygon[(k + 1) % polygon.size()];
                area += a.x() * b.y() - b.x() * a.y();
            }
            QVERIFY2(std::abs(area) / 200 > 3, qPrintable(QStringLiteral("u = %1").arg(u)));
            ++seen;
        }
        QVERIFY(seen > 100);
    }

    void durations()
    {
        QCOMPARE(durationMs(Newest, Oldest), 560);
        QCOMPARE(durationMs(Oldest, Newest), 560);
        QCOMPARE(durationMs(Oldest, Random), 640);
    }
};

QTEST_MAIN(TstOrderGlyph)
#include "tst_orderglyph.moc"
