#pragma once

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickWindow>

/// Two-finger trackpad swipes for back and forward in one window
/// (docs/superpowers/specs/2026-12-20-back-forward-navigation-design.md).
///
///   SwipeNavigation { window: window; canGoBack: ...; canGoForward: ...
///                     onBack: Shell.back(); onForward: Shell.forward() }
///
/// It filters the window's wheel events, so it works over any item. A gesture decides once, after
/// `lockPx` of travel: clearly sideways toward a side with history makes it a swipe, anything else
/// leaves it to the items as ordinary scrolling until the fingers lift. A swipe's events are
/// consumed, its momentum included. Fingers moving right go back, whatever the natural-scrolling
/// setting. `progress` runs from 0 to 1 over `commitPx`; lifting at 1 navigates, below it cancels.
/// Events without a phase (mouse wheels) or with a modifier held never swipe.
class SwipeNavigation : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickWindow *window READ window WRITE setWindow NOTIFY windowChanged FINAL)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged FINAL)
    Q_PROPERTY(bool canGoBack READ canGoBack WRITE setCanGoBack NOTIFY canGoBackChanged FINAL)
    Q_PROPERTY(bool canGoForward READ canGoForward WRITE setCanGoForward NOTIFY canGoForwardChanged FINAL)
    /// -1 swiping back, 1 swiping forward, 0 no swipe.
    Q_PROPERTY(int direction READ direction NOTIFY swipeChanged FINAL)
    Q_PROPERTY(double progress READ progress NOTIFY swipeChanged FINAL)
public:
    explicit SwipeNavigation(QObject *parent = nullptr) : QObject(parent) {}

    static constexpr double lockPx = 10;
    static constexpr double lockRatio = 2; // sideways travel per vertical travel
    static constexpr double commitPx = 120;

    QQuickWindow *window() const { return m_window; }
    void setWindow(QQuickWindow *window);
    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    bool canGoBack() const { return m_canGoBack; }
    void setCanGoBack(bool can);
    bool canGoForward() const { return m_canGoForward; }
    void setCanGoForward(bool can);
    int direction() const { return m_direction; }
    double progress() const { return m_progress; }

signals:
    void windowChanged();
    void enabledChanged();
    void canGoBackChanged();
    void canGoForwardChanged();
    void swipeChanged();
    void back();
    void forward();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class State { Idle, Undecided, Swiping };
    bool wheel(const QWheelEvent *event);
    void setSwipe(int direction, double progress);
    void cancel();

    QPointer<QQuickWindow> m_window;
    bool m_enabled = true;
    bool m_canGoBack = false;
    bool m_canGoForward = false;
    State m_state = State::Idle;
    QPointF m_travel;
    int m_direction = 0;
    double m_progress = 0;
    bool m_swallowRest = false; ///< A swipe ended: what follows until the next scroll is its momentum.
};
