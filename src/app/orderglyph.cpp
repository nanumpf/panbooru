#include "orderglyph.h"

#include <QPainter>
#include <QPen>
#include <QtMath>

#include <array>
#include <cctype>
#include <cmath>

namespace panbooru::app::orderglyph {

namespace {

/// Reads the numbers and commands of an svg path.
class PathReader
{
public:
    explicit PathReader(const char *data) : m_at(data) {}

    /// The next command letter, or 0 when numbers of the current command follow or at the end.
    char command()
    {
        skip();
        return std::isalpha(static_cast<unsigned char>(*m_at)) ? *m_at++ : '\0';
    }
    bool atEnd()
    {
        skip();
        return *m_at == '\0';
    }
    qreal number()
    {
        skip();
        const char *start = m_at;
        if (*m_at == '-')
            ++m_at;
        for (bool dot = false; std::isdigit(static_cast<unsigned char>(*m_at)) ||
                               (*m_at == '.' && !dot);
             ++m_at)
            dot = dot || *m_at == '.';
        Q_ASSERT(m_at != start);
        return QByteArray(start, m_at - start).toDouble();
    }
    QPointF point()
    {
        const qreal x = number();
        return {x, number()};
    }

private:
    void skip()
    {
        while (*m_at == ' ' || *m_at == ',')
            ++m_at;
    }

    const char *m_at;
};

/// An svg arc of a circle with radius `r` from the path's end to `to`.
void addArc(QPainterPath &path, qreal r, bool large, bool sweep, QPointF to)
{
    const QPointF from = path.currentPosition();
    const QPointF half = (to - from) / 2;
    const qreal h = std::hypot(half.x(), half.y());
    if (h == 0)
        return;
    r = qMax(r, h);
    const qreal side = (large == sweep ? -1 : 1) * std::sqrt(r * r - h * h) / h;
    const QPointF centre = from + half + side * QPointF(-half.y(), half.x());
    const qreal start = std::atan2(from.y() - centre.y(), from.x() - centre.x());
    qreal turn = std::atan2(to.y() - centre.y(), to.x() - centre.x()) - start;
    if (sweep && turn < 0)
        turn += 2 * M_PI;
    else if (!sweep && turn > 0)
        turn -= 2 * M_PI;
    // Not QPainterPath::arcTo: it can join the ends with a tiny line, which shows as a bump in
    // the stroke.
    const int pieces = qMax(1, qCeil(std::abs(turn) / (M_PI / 2) - 0.001));
    const qreal step = turn / pieces;
    const qreal reach = r * 4 / 3 * std::tan(step / 4);
    for (int i = 0; i < pieces; ++i) {
        const qreal a = start + i * step, b = a + step;
        const QPointF end =
            i == pieces - 1 ? to : centre + r * QPointF(std::cos(b), std::sin(b));
        path.cubicTo(path.currentPosition() + reach * QPointF(-std::sin(a), std::cos(a)),
                     end - reach * QPointF(-std::sin(b), std::cos(b)), end);
    }
}

/// The path of svg path data, as far as the icons below use it: M, L, H, V, A (circles) and Z.
QPainterPath svgPath(const char *data)
{
    QPainterPath path;
    PathReader in(data);
    QPointF at;
    char command = 'M';
    while (!in.atEnd()) {
        if (const char next = in.command())
            command = next;
        const bool relative = std::islower(static_cast<unsigned char>(command));
        const QPointF origin = relative ? at : QPointF();
        switch (std::toupper(static_cast<unsigned char>(command))) {
        case 'M':
            path.moveTo(at = origin + in.point());
            command = relative ? 'l' : 'L'; // further points are lines
            break;
        case 'L':
            path.lineTo(at = origin + in.point());
            break;
        case 'H':
            at.setX(origin.x() + in.number());
            path.lineTo(at);
            break;
        case 'V':
            at.setY(origin.y() + in.number());
            path.lineTo(at);
            break;
        case 'A': {
            const qreal r = in.number();
            in.point(); // the second radius (the same) and the rotation
            const bool large = in.number() != 0;
            const bool sweep = in.number() != 0;
            at = origin + in.point();
            addArc(path, r, large, sweep, at);
            break;
        }
        case 'Z':
            path.closeSubpath();
            at = path.currentPosition();
            break;
        default:
            Q_UNREACHABLE();
        }
    }
    return path;
}

/// A stroke with its window (start, end) on the icon's 0..1 drawing timeline.
struct TimedStroke
{
    QPainterPath path;
    qreal start = 0;
    qreal end = 1;
    bool head = false; // an arrow head: three points, drawn from its tip outwards
};

/// Each icon's strokes in drawing order. TopScore and Random are not drawn stroke by stroke and
/// leave the windows unused.
const QList<TimedStroke> &strokesOf(Glyph g)
{
    static const std::array<QList<TimedStroke>, 5> all{{
        {{svgPath("M7 4V20"), 0, .55},
         {svgPath("M3 16l4 4 4-4"), .45, .9, true},
         {svgPath("M11 4h4"), .1, .5},
         {svgPath("M11 8h7"), .25, .7},
         {svgPath("M11 12h10"), .4, 1}},
        {{svgPath("M7 20V4"), 0, .55},
         {svgPath("M3 8l4-4 4 4"), .45, .9, true},
         {svgPath("M11 12h4"), .1, .5},
         {svgPath("M11 16h7"), .25, .7},
         {svgPath("M11 20h10"), .4, 1}},
        {{svgPath("M11.525 2.295a.53.53 0 0 1 .95 0l2.31 4.679a2.123 2.123 0 0 0 1.595 1.16l5.166"
                  ".756a.53.53 0 0 1 .294.904l-3.736 3.638a2.123 2.123 0 0 0-.611 1.878l.882 5.14a"
                  ".53.53 0 0 1-.771.56l-4.618-2.428a2.122 2.122 0 0 0-1.973 0L6.396 21.01a.53.53 0"
                  " 0 1-.77-.56l.881-5.139a2.122 2.122 0 0 0-.611-1.879L2.16 9.795a.53.53 0 0 1 "
                  ".294-.906l5.165-.755a2.122 2.122 0 0 0 1.597-1.16z")}},
        {{svgPath("M2 18h1.973a4 4 0 0 0 3.3-1.7l5.454-8.6a4 4 0 0 1 3.3-1.7H22")},
         {svgPath("M18 2l4 4-4 4")},
         {svgPath("M2 6h1.972a4 4 0 0 1 3.6 2.2")},
         {svgPath("M22 18h-6.041a4 4 0 0 1-3.3-1.8l-.359-.45")},
         {svgPath("M18 14l4 4-4 4")}},
        {{svgPath("M21.92 13.267a10 10 0 1 0-8.653 8.653"), 0, .6},
         {svgPath("M12 6v6l3.644 1.822"), .3, .7},
         {svgPath("M16 19h6"), .6, 1},
         {svgPath("M19 16v6"), .7, 1}},
    }};
    return all[g];
}

qreal clamp01(qreal x)
{
    return qBound(0.0, x, 1.0);
}

/// OutQuint over the whole change: the old icon goes at once, the new one settles softly.
qreal warp(qreal u)
{
    return 1 - std::pow(1 - u, 5);
}

/// The first `fraction` of the path's length (a path of one piece).
QPainterPath trimmed(const QPainterPath &path, qreal fraction)
{
    qreal left = path.length() * fraction;
    QPainterPath out(path.elementAt(0));
    for (int i = 1; i < path.elementCount() && left > 0; ++i) {
        const QPointF from = out.currentPosition(), to = path.elementAt(i);
        if (path.elementAt(i).isLineTo()) {
            const qreal length = QLineF(from, to).length();
            out.lineTo(length <= left ? to : from + (to - from) * (left / length));
            left -= length;
            continue;
        }
        const QPointF c2 = path.elementAt(i + 1), end = path.elementAt(i + 2);
        i += 2;
        QPainterPath curve(from);
        curve.cubicTo(to, c2, end);
        const qreal length = curve.length();
        if (length <= left) {
            out.cubicTo(to, c2, end);
        } else {
            // De Casteljau: the part of the curve before t.
            const qreal t = curve.percentAtLength(left);
            const auto mix = [t](QPointF a, QPointF b) { return a + (b - a) * t; };
            const QPointF a = mix(from, to), b = mix(to, c2), ab = mix(a, b);
            out.cubicTo(a, ab, mix(ab, mix(b, mix(c2, end))));
        }
        left -= length;
    }
    return out;
}

/// An arrow head opened by `fraction`: both of its sides grow from the tip.
QPainterPath openedHead(const QPainterPath &head, qreal fraction)
{
    const QPointF tip = head.elementAt(1);
    QPainterPath out(tip + (head.elementAt(0) - tip) * fraction);
    out.lineTo(tip);
    out.lineTo(tip + (head.elementAt(2) - tip) * fraction);
    return out;
}

/// Top score blooms from a small round bud: its five points grow out while it turns into place.
QPainterPath starPath(qreal p)
{
    struct Corner
    {
        QPointF at;
        qreal rounding;
    };
    const qreal k = .3 + .7 * p;
    const qreal turn = qDegreesToRadians(-54 * (1 - p));
    const qreal outer = 5.4 + 5.28 * p;
    std::array<Corner, 10> corners;
    for (int i = 0; i < 10; ++i) {
        const qreal radius = (i % 2 ? 5.4 : outer) * k;
        const qreal angle = turn + i * M_PI / 5;
        corners[i] = {{12 + radius * std::sin(angle), 12.68 - radius * std::cos(angle)},
                      (i % 2 ? 1.7 : .55) * k};
    }
    QPainterPath path;
    for (int i = 0; i < 10; ++i) {
        const Corner &corner = corners[i];
        const auto cut = [&corner](const Corner &neighbour) {
            const QPointF d = neighbour.at - corner.at;
            const qreal length = std::hypot(d.x(), d.y());
            return corner.at + d / length * qMin(corner.rounding, length / 2);
        };
        const QPointF start = cut(corners[(i + 9) % 10]);
        if (i == 0)
            path.moveTo(start);
        else
            path.lineTo(start);
        path.quadTo(corner.at, cut(corners[(i + 1) % 10]));
    }
    path.closeSubpath();
    return path;
}

/// Random's two arrows drift in from the left, the second a little behind the first.
void addDrift(QList<Stroke> &out, qreal p)
{
    const QList<TimedStroke> &strokes = strokesOf(Random);
    static const std::array<int, 3> bounds{0, 2, 5}; // the first arrow's strokes, the second's
    // While fading an arrow is one path: separate strokes would show through each other.
    static const std::array<QPainterPath, 2> whole = [&strokes] {
        std::array<QPainterPath, 2> arrows;
        for (int n = 0; n < 2; ++n)
            for (int i = bounds[n]; i < bounds[n + 1]; ++i)
                arrows[n].addPath(strokes[i].path);
        return arrows;
    }();
    for (int n = 0; n < 2; ++n) {
        const qreal q = clamp01((p - .22 * n) / .78);
        if (q <= 0)
            continue;
        const qreal opacity = clamp01(q * 1.6);
        const QTransform shift = QTransform::fromTranslate(-11 * (1 - q), 0);
        if (opacity < 1) {
            out.append({whole[n], opacity, shift});
            continue;
        }
        for (int i = bounds[n]; i < bounds[n + 1]; ++i)
            out.append({strokes[i].path, 1, shift});
    }
}

/// Adds the icon as far as it is drawn at `p` (0 nothing, 1 all of it).
void addDrawn(QList<Stroke> &out, Glyph g, qreal p)
{
    if (p <= .001)
        return;
    if (g == Random) {
        addDrift(out, p);
        return;
    }
    const QList<TimedStroke> &strokes = strokesOf(g);
    if (g == TopScore) {
        out.append({p >= .999 ? strokes.constFirst().path : starPath(p)});
        return;
    }
    for (const TimedStroke &stroke : strokes) {
        const qreal f = clamp01((p - stroke.start) / (stroke.end - stroke.start));
        if (f >= .999)
            out.append({stroke.path});
        else if (f > .001)
            out.append({stroke.head ? openedHead(stroke.path, f) : trimmed(stroke.path, f)});
    }
}

/// Newest (v = 0) to Oldest (v = 1): the arrow flips over like a coin, the lines slide.
QList<Stroke> flip(qreal v)
{
    QList<Stroke> out = rest(Newest);
    const qreal s = std::cos(M_PI * v);
    const QTransform coin(1, 0, 0, s, 0, 12 - 12 * s);
    out[0].transform = out[1].transform = coin; // shaft and head
    for (int i = 0; i < 3; ++i)
        out[2 + i].transform = QTransform::fromTranslate(0, 8 * clamp01((v - .06 * i) / .88));
    return out;
}

bool flips(Glyph from, Glyph to)
{
    return (from == Newest && to == Oldest) || (from == Oldest && to == Newest);
}

} // namespace

Glyph glyphFor(const QString &iconName)
{
    if (iconName == QLatin1String("up"))
        return Oldest;
    if (iconName == QLatin1String("star"))
        return TopScore;
    if (iconName == QLatin1String("shuffle"))
        return Random;
    if (iconName == QLatin1String("clock-plus"))
        return DateAdded;
    return Newest;
}

QList<Stroke> rest(Glyph g)
{
    QList<Stroke> out;
    out.reserve(strokesOf(g).size());
    for (const TimedStroke &stroke : strokesOf(g))
        out.append({stroke.path});
    return out;
}

QList<Stroke> frame(Glyph from, Glyph to, qreal u)
{
    const qreal w = warp(clamp01(u));
    if (flips(from, to))
        return flip(to == Oldest ? w : 1 - w);
    QList<Stroke> out;
    addDrawn(out, from, 1 - clamp01(w / .45));
    addDrawn(out, to, clamp01((w - .2) / .8));
    return out;
}

int durationMs(Glyph from, Glyph to)
{
    return flips(from, to) ? 560 : 640;
}

void paint(QPainter *painter, const QList<Stroke> &strokes, qreal size, const QColor &color)
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(color, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->scale(size / 24, size / 24);
    const QTransform box = painter->transform();
    for (const Stroke &stroke : strokes) {
        if (!stroke.transform.isInvertible())
            continue; // the arrow exactly on its edge
        painter->setTransform(stroke.transform * box);
        painter->setOpacity(stroke.opacity);
        painter->drawPath(stroke.path);
    }
    painter->restore();
}

} // namespace panbooru::app::orderglyph

using namespace panbooru::app;

OrderGlyph::OrderGlyph(QQuickItem *parent) : QQuickPaintedItem(parent) {}

void OrderGlyph::setFrom(const QString &v)
{
    if (v == m_from)
        return;
    const int was = duration();
    m_from = v;
    emit fromChanged();
    if (was != duration())
        emit durationChanged();
    update();
}

void OrderGlyph::setTo(const QString &v)
{
    if (v == m_to)
        return;
    const int was = duration();
    m_to = v;
    emit toChanged();
    if (was != duration())
        emit durationChanged();
    update();
}

void OrderGlyph::setProgress(qreal v)
{
    if (v == m_progress)
        return;
    m_progress = v;
    emit progressChanged();
    update();
}

void OrderGlyph::setColor(const QColor &v)
{
    if (v == m_color)
        return;
    m_color = v;
    emit colorChanged();
    update();
}

int OrderGlyph::duration() const
{
    return orderglyph::durationMs(orderglyph::glyphFor(m_from), orderglyph::glyphFor(m_to));
}

void OrderGlyph::paint(QPainter *painter)
{
    orderglyph::paint(painter,
                      orderglyph::frame(orderglyph::glyphFor(m_from), orderglyph::glyphFor(m_to),
                                        m_progress),
                      width(), m_color);
}
