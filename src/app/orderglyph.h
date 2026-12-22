#pragma once

#include <QColor>
#include <QList>
#include <QPainterPath>
#include <QQmlEngine>
#include <QQuickPaintedItem>
#include <QString>
#include <QTransform>

/// The order icon's change from one order to another, frame by frame. All geometry is in the
/// icons' 24 by 24 box. The timeline was tuned by eye in
/// docs/superpowers/specs/2026-12-22-search-bar-filters-mockup.html; keep its numbers.
namespace panbooru::app::orderglyph {

enum Glyph { Newest, Oldest, TopScore, Random, DateAdded };

/// The glyph of an icon file ("sort", "up", "star", "shuffle", "clock-plus"); Newest for others.
Glyph glyphFor(const QString &iconName);

struct Stroke
{
    QPainterPath path;
    qreal opacity = 1;
    /// Applied to the path and the pen alike: the flipping arrow's line gets flat with it.
    QTransform transform = {};
};

/// The icon's strokes, the geometry of its svg file.
QList<Stroke> rest(Glyph g);

/// The strokes at `u` (0..1, linear time) of the change.
QList<Stroke> frame(Glyph from, Glyph to, qreal u);

int durationMs(Glyph from, Glyph to);

/// Draws the strokes as the icons are drawn, scaled to a box of `size`.
void paint(QPainter *painter, const QList<Stroke> &strokes, qreal size, const QColor &color);

} // namespace panbooru::app::orderglyph

/// Draws the change between two order icons (names as for `Icon`) at `progress` (0..1, linear
/// time; the easing is in the frames). `duration` is how long the change takes, in milliseconds.
class OrderGlyph : public QQuickPaintedItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString from READ from WRITE setFrom NOTIFY fromChanged)
    Q_PROPERTY(QString to READ to WRITE setTo NOTIFY toChanged)
    Q_PROPERTY(qreal progress READ progress WRITE setProgress NOTIFY progressChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)
    Q_PROPERTY(int duration READ duration NOTIFY durationChanged)
public:
    explicit OrderGlyph(QQuickItem *parent = nullptr);

    QString from() const { return m_from; }
    void setFrom(const QString &v);
    QString to() const { return m_to; }
    void setTo(const QString &v);
    qreal progress() const { return m_progress; }
    void setProgress(qreal v);
    QColor color() const { return m_color; }
    void setColor(const QColor &v);
    int duration() const;

    void paint(QPainter *painter) override;

signals:
    void fromChanged();
    void toChanged();
    void progressChanged();
    void colorChanged();
    void durationChanged();

private:
    QString m_from;
    QString m_to;
    qreal m_progress = 0;
    QColor m_color = Qt::white;
};
