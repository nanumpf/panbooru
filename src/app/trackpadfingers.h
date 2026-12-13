#pragma once

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QWindow>

/// Real finger travel on a Mac trackpad, for the viewer swipe
/// (docs/superpowers/specs/2026-12-13-trackpad-finger-travel-design.md).
///
///   TrackpadFingers { window: root.Window.window; onMoved: (dxMm, timeMs) => ... }
///
/// macOS accelerates scroll deltas; the touch positions are not. While `window` is set, its view
/// allows indirect (trackpad) touches, the touching fingers' centroid is read from that window's
/// gesture events, and `moved` reports its horizontal travel in mm (+ = right), rebased whenever
/// a finger lands or lifts. Qt's own trackpad touch events for the window are dropped, so they
/// never reach Qt Quick. Unset or destroyed, all of it is undone. Elsewhere than macOS it never
/// emits (the swipe keeps using scroll deltas).
class TrackpadFingers : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QWindow *window READ window WRITE setWindow NOTIFY windowChanged FINAL)
public:
    explicit TrackpadFingers(QObject *parent = nullptr) : QObject(parent) {}
    ~TrackpadFingers() override;

    QWindow *window() const { return m_window; }
    void setWindow(QWindow *window);

    /// From the platform side: the fingers now touching, their mean normalized x (0..1) and the
    /// trackpad width in mm.
    void touches(int count, double centroidX, double widthMm, double timeMs);

signals:
    void windowChanged();
    void moved(double dxMm, double timeMs);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void attach(); // platform: enable touches and start reading them
    void detach(); // platform: undo attach

    QPointer<QWindow> m_window;
    void *m_view = nullptr;
    void *m_monitor = nullptr;
    unsigned long long m_previousTouchTypes = 0;
    double m_lastCentroid = -1;
    int m_lastCount = 0;
};
