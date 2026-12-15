#pragma once

#include <QList>
#include <QObject>
#include <QQmlEngine>

/// Trackpad swipe and mouse-wheel stepping for the viewer
/// (docs/superpowers/specs/2026-12-13-trackpad-swipe-navigation-design.md).
///
///   SwipeTracker {
///       id: swipe
///       width: stage.width; canPrevious: ...; canNext: ...; busy: removing
///       onReleased: (step, velocity) => ...   // -1 previous, +1 next, 0 spring back
///   }
///   WheelHandler { onWheel: event => event.phase === Qt.NoScrollPhase
///       ? steps = swipe.wheelSteps(event.angleDelta.x, event.angleDelta.y, event.inverted)
///       : swipe.feed(event.phase, event.pixelDelta.x, event.pixelDelta.y, event.inverted, Date.now()) }
///
/// Phased events (trackpad): a gesture locks to an axis after 8 px of finger travel. The post
/// moves `gain` times the finger travel (trackpad deltas are much smaller than the screen) up to
/// 90 % of `width` (the distance to the neighbor's landing spot); then ever slower into the
/// landing spot without passing it (no overshoot, no hard stop). Turning back follows the
/// fingers at once. A vertical gesture is
/// swallowed whole. A horizontal one follows the fingers (`offset`, + = content moved right,
/// whatever the natural-scrolling setting), rubber-banded (x0.3) toward a side with no neighbor.
/// Lift-off (ScrollEnd, or the first ScrollMomentum) emits `released` once (`dragging` turns
/// false right after it, and `offset` returns to 0 after that): commit when the
/// offset reaches width / 3, or on a flick (>= 0.5 px/ms over the last 80 ms, in the drag
/// direction, offset >= 24 px); never toward a side with no neighbor, and never after a flick
/// back toward the start (that springs back, however far the drag got). Momentum after that, a
/// gesture begun while `busy`, and the rest of a `cancel`led gesture are ignored.
/// `touched` goes out when a gesture begins (on macOS fingers resting on the trackpad begin
/// one), `letGo` when it ends without a `released` (no swipe, or a vertical one).
///
/// Finger travel (macOS, `TrackpadFingers`): `fingerTravel(dxMm, timeMs)` during a gesture. From
/// the first call in a gesture, the horizontal travel comes only from the fingers, at
/// `fingerScale` px per mm before `gain` (7: what macOS reports for a slow swipe), so the post
/// moves by real finger travel instead of the accelerated scroll deltas, plus a small boost on
/// fast swipes (none up to 150 mm/s, rising to at most 1.5x at 600 mm/s). Scroll events still
/// begin and end the gesture and feed the vertical axis lock; if finger data stops for 100 ms
/// mid-gesture, the scroll deltas move the post again.
///
/// Unphased events (mouse wheel): `wheelSteps` returns whole steps (+ = next: wheel down or
/// right), one per 120 units of angle delta on the dominant axis, keeping the remainder.
class SwipeTracker : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(double width READ width WRITE setWidth NOTIFY widthChanged FINAL)
    Q_PROPERTY(bool canPrevious READ canPrevious WRITE setCanPrevious NOTIFY canPreviousChanged FINAL)
    Q_PROPERTY(bool canNext READ canNext WRITE setCanNext NOTIFY canNextChanged FINAL)
    Q_PROPERTY(bool busy READ busy WRITE setBusy NOTIFY busyChanged FINAL)
    Q_PROPERTY(double gain READ gain WRITE setGain NOTIFY gainChanged FINAL)
    Q_PROPERTY(double fingerScale READ fingerScale WRITE setFingerScale NOTIFY fingerScaleChanged FINAL)
    Q_PROPERTY(double offset READ offset NOTIFY offsetChanged FINAL)
    Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged FINAL)
public:
    explicit SwipeTracker(QObject *parent = nullptr) : QObject(parent) {}

    static constexpr double axisLockPx = 8;
    static constexpr double commitFraction = 1.0 / 3.0;
    static constexpr double flickVelocity = 0.5; // px/ms
    static constexpr double flickMinOffset = 24;
    static constexpr double rubberBand = 0.3;
    static constexpr double easeFrom = 0.9;
    static constexpr double easeTo = 1.0;
    static constexpr double velocityWindowMs = 80;
    static constexpr double notch = 120;
    static constexpr double fingerQuietMs = 100; // no finger data that long: scroll deltas again
    // Speed-adaptive finger boost (owner: "a little", capped at 1.5x).
    static constexpr double boostFromMmPerS = 150;
    static constexpr double boostToMmPerS = 600;
    static constexpr double boostMax = 1.5;
    static constexpr double speedSmoothing = 0.3;

    double width() const { return m_width; }
    void setWidth(double width);
    bool canPrevious() const { return m_canPrevious; }
    void setCanPrevious(bool can);
    bool canNext() const { return m_canNext; }
    void setCanNext(bool can);
    bool busy() const { return m_busy; }
    void setBusy(bool busy);
    double gain() const { return m_gain; }
    void setGain(double gain);
    double fingerScale() const { return m_fingerScale; }
    void setFingerScale(double scale);
    double offset() const { return m_offset; }
    bool dragging() const { return m_state == State::Horizontal; }

    /// One phased wheel event (`phase` is a Qt::ScrollPhase). Returns true when the event
    /// belongs to a swipe gesture (the caller accepts it).
    Q_INVOKABLE bool feed(int phase, double dx, double dy, bool inverted, double timeMs);
    /// One unphased wheel event: whole steps to take (+ = next).
    Q_INVOKABLE int wheelSteps(double angleX, double angleY, bool inverted);
    /// Finger travel on the trackpad (mm, + = right) during a gesture; see the class comment.
    Q_INVOKABLE void fingerTravel(double dxMm, double timeMs);
    /// Drops the live gesture without `released`; its remaining events are ignored.
    Q_INVOKABLE void cancel();

signals:
    void widthChanged();
    void canPreviousChanged();
    void canNextChanged();
    void busyChanged();
    void gainChanged();
    void fingerScaleChanged();
    void offsetChanged();
    void draggingChanged();
    void released(int step, double velocity);
    void touched();
    void letGo();

private:
    enum class State { Idle, Undecided, Horizontal, Ignored };
    struct Sample
    {
        double time;
        double offset;
    };
    void setState(State state);
    void setOffset(double offset);
    double ease(double x) const;
    double unease(double o) const;
    double shown(double raw) const;
    void applyX(double dx, double timeMs);
    double velocity() const;
    void release();

    double m_width = 1;
    bool m_canPrevious = false;
    bool m_canNext = false;
    bool m_busy = false;
    double m_gain = 1;
    double m_fingerScale = 7;
    bool m_fingerGesture = false;
    double m_lastFingerMs = 0;
    double m_fingerSpeed = 0; // mm/s, smoothed
    State m_state = State::Idle;
    double m_rawX = 0;
    double m_rawY = 0;
    double m_offset = 0;
    QList<Sample> m_samples;
    double m_wheelRemainder = 0;
    bool m_touching = false; // between `touched` and `released` / `letGo`
};
