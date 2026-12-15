#pragma once

#include <QObject>
#include <QQmlEngine>

#include "core/motion.h"
#include "frameticker.h"

/// A number that moves to its target on a spring
/// (docs/superpowers/specs/2026-12-14-gesture-physics-design.md). For motion that finishes a
/// gesture: it starts at the hand's speed and can be caught or sent elsewhere mid-flight.
///
///   SpringValue {
///       id: slide
///       tuning: SpringValue.Snappy
///       onValueChanged: if (running) item.x = value
///       onSettled: item.x = value
///   }
///   // on release:  slide.jump(item.x); slide.target = 400; slide.start(releaseVelocity)
///   // on a new drag: slide.stop()
///
/// Setting `target` starts a motion from the current value and the current velocity (zero when
/// idle), so a new target mid-flight bends the motion instead of restarting it. `start(v)` runs
/// toward `target` with velocity `v` (units per second). `stop()` holds the value where it is;
/// `jump(x)` puts value and target at `x` without motion; neither emits `settled`.
/// `settled` is emitted once when a motion reaches its target by itself; the value is then
/// exactly the target. `valueChanged` for that last step comes while `running` is still true.
/// `shift(d)` moves value and target by `d` and keeps the motion going: the same motion measured
/// from another origin.
/// A motion asked for at the target with no velocity settles at once.
///
/// `enabled` is false when the system asks for reduced motion (set it to override): every
/// motion then lands on its target in the same call, and still emits `settled`.
/// `epsilon` is how close counts as arrived (default 0.5, a half pixel; use a small one for a
/// 0..1 progress value). `noOvershootSpeed(distance)` is the fastest start toward a target that
/// far away which does not pass it (Snappy, Scroll and Flight; Soft and Rebound always
/// overshoot a little).
/// `response` (seconds, smaller = stiffer) replaces the tuning's own; 0 goes back to it.
/// `landingResponse(speed)` is the one for a swiped post released at `speed` toward its spot.
/// `advance(seconds)` is one step by hand, what the frame tick calls (tests use it).
class SpringValue : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(double value READ value NOTIFY valueChanged FINAL)
    Q_PROPERTY(double target READ target WRITE setTarget NOTIFY targetChanged FINAL)
    Q_PROPERTY(double velocity READ velocity NOTIFY valueChanged FINAL)
    Q_PROPERTY(bool running READ running NOTIFY runningChanged FINAL)
    Q_PROPERTY(Tuning tuning READ tuning WRITE setTuning NOTIFY tuningChanged FINAL)
    Q_PROPERTY(double response READ response WRITE setResponse NOTIFY responseChanged FINAL)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged FINAL)
    Q_PROPERTY(double epsilon READ epsilon WRITE setEpsilon NOTIFY epsilonChanged FINAL)
public:
    enum Tuning { Snappy, Soft, Scroll, Flight, Rebound };
    Q_ENUM(Tuning)

    explicit SpringValue(QObject *parent = nullptr);

    double value() const { return m_state.value; }
    double target() const { return m_target; }
    void setTarget(double target);
    double velocity() const { return m_state.velocity; }
    bool running() const { return m_running; }
    Tuning tuning() const { return m_tuning; }
    void setTuning(Tuning tuning);
    double response() const { return m_response; }
    void setResponse(double response);
    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    double epsilon() const { return m_epsilon; }
    void setEpsilon(double epsilon);

    Q_INVOKABLE void start(double velocity);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void jump(double value);
    Q_INVOKABLE void shift(double delta);
    Q_INVOKABLE double noOvershootSpeed(double distance) const;
    Q_INVOKABLE double landingResponse(double speed) const;
    Q_INVOKABLE void advance(double seconds);

signals:
    void valueChanged();
    void targetChanged();
    void runningChanged();
    void tuningChanged();
    void responseChanged();
    void enabledChanged();
    void epsilonChanged();
    void settled();

private:
    panbooru::core::SpringTuning named() const;
    panbooru::core::SpringTuning spring() const;
    void begin();
    void land();
    void setRunning(bool running);

    panbooru::core::MotionState m_state;
    double m_target = 0;
    bool m_running = false;
    Tuning m_tuning = Snappy;
    double m_response = 0; // 0: the tuning's own
    bool m_enabled = true;
    double m_epsilon = 0.5;
    FrameTicker m_ticker;
};
