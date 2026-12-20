#include <QtTest>

#include "swipenavigation.h"

#include <QQuickItem>
#include <QQuickWindow>
#include <QWheelEvent>

// Trackpad swipes for back and forward: fingers right = back, left = forward, committed by
// distance on lift-off. Everything that is not clearly a swipe reaches the items untouched.
class TstSwipeNavigation : public QObject
{
    Q_OBJECT

    class Sink : public QQuickItem
    {
    public:
        int wheels = 0;
        explicit Sink(QQuickItem *parent) : QQuickItem(parent) { setSize(QSizeF(200, 200)); }

    protected:
        void wheelEvent(QWheelEvent *e) override
        {
            ++wheels;
            e->accept();
        }
    };

    struct Fixture {
        QQuickWindow window;
        Sink *sink = nullptr;
        SwipeNavigation nav;
        QSignalSpy back{&nav, &SwipeNavigation::back};
        QSignalSpy forward{&nav, &SwipeNavigation::forward};
        bool natural = true;
        Fixture()
        {
            window.resize(200, 200);
            sink = new Sink(window.contentItem());
            window.show();
            nav.setWindow(&window);
            nav.setCanGoBack(true);
            nav.setCanGoForward(true);
        }
        /// `fingers`: finger travel, + = right / down.
        void send(Qt::ScrollPhase phase, QPoint fingers = {}, Qt::KeyboardModifiers mods = {})
        {
            const QPoint d = natural ? fingers : -fingers;
            QWheelEvent e(QPointF(50, 50), window.mapToGlobal(QPointF(50, 50)), d, d * 2, Qt::NoButton,
                          mods, phase, natural);
            QCoreApplication::sendEvent(&window, &e);
        }
        void drag(QPoint step, int count, Qt::KeyboardModifiers mods = {})
        {
            send(Qt::ScrollBegin, {}, mods);
            for (int i = 0; i < count; ++i)
                send(Qt::ScrollUpdate, step, mods);
        }
    };

private slots:
    void rightIsBackLeftIsForward()
    {
        for (const bool natural : {true, false}) {
            Fixture f;
            f.natural = natural;
            f.drag({20, 1}, 7);
            QCOMPARE(f.nav.direction(), -1);
            QCOMPARE(f.nav.progress(), 1.0);
            QCOMPARE(f.back.count(), 0); // only on lift-off
            f.send(Qt::ScrollEnd);
            QCOMPARE(f.back.count(), 1);
            QCOMPARE(f.nav.direction(), 0);
            f.drag({-20, 1}, 7);
            QCOMPARE(f.nav.direction(), 1);
            f.send(Qt::ScrollEnd);
            QCOMPARE(f.forward.count(), 1);
            QCOMPARE(f.back.count(), 1);
        }
    }

    void shortSwipeCancels()
    {
        Fixture f;
        f.drag({20, 0}, 3);
        QCOMPARE(f.nav.progress(), 0.5);
        f.send(Qt::ScrollEnd);
        QCOMPARE(f.back.count(), 0);
        QCOMPARE(f.nav.progress(), 0.0);
    }

    void movingBackCancels()
    {
        Fixture f;
        f.drag({20, 0}, 7);
        for (int i = 0; i < 12; ++i)
            f.send(Qt::ScrollUpdate, {-20, 0});
        QCOMPARE(f.nav.direction(), -1); // never turns into a forward swipe
        QCOMPARE(f.nav.progress(), 0.0);
        f.send(Qt::ScrollEnd);
        QCOMPARE(f.back.count() + f.forward.count(), 0);
    }

    void verticalStaysScrolling()
    {
        Fixture f;
        f.drag({0, 20}, 2);
        for (int i = 0; i < 10; ++i)
            f.send(Qt::ScrollUpdate, {40, 0});
        f.send(Qt::ScrollEnd);
        QCOMPARE(f.back.count(), 0);
        QCOMPARE(f.sink->wheels, 14);
    }

    void diagonalStaysScrolling()
    {
        Fixture f;
        f.drag({15, 10}, 10);
        QCOMPARE(f.nav.direction(), 0);
        f.send(Qt::ScrollEnd);
        QCOMPARE(f.back.count(), 0);
    }

    void noHistoryNoSwipe()
    {
        Fixture f;
        f.nav.setCanGoBack(false);
        f.drag({20, 0}, 7);
        QCOMPARE(f.nav.direction(), 0);
        f.send(Qt::ScrollEnd);
        QCOMPARE(f.back.count(), 0);
    }

    // Both shapes of macOS momentum: right after the end, and as a gesture of its own.
    void momentumIsSwallowed()
    {
        Fixture f;
        f.drag({20, 0}, 7);
        f.send(Qt::ScrollEnd);
        const int before = f.sink->wheels;
        for (int i = 0; i < 10; ++i)
            f.send(Qt::ScrollMomentum, {30, 2});
        f.send(Qt::ScrollEnd);
        QCOMPARE(f.sink->wheels, before);
        f.send(Qt::ScrollBegin);
        for (int i = 0; i < 10; ++i)
            f.send(Qt::ScrollMomentum, {30, 2});
        QCOMPARE(f.sink->wheels, before + 1); // the begin alone
        QCOMPARE(f.back.count(), 1);
    }

    void scrollingWorksAfterASwipe()
    {
        Fixture f;
        f.drag({20, 0}, 7);
        f.send(Qt::ScrollEnd);
        const int before = f.sink->wheels;
        f.drag({0, 20}, 3);
        f.send(Qt::ScrollEnd);
        f.send(Qt::ScrollMomentum, {0, 20});
        QCOMPARE(f.sink->wheels, before + 6);
    }

    void mouseWheelAndModifiersPass()
    {
        Fixture f;
        for (int i = 0; i < 10; ++i)
            f.send(Qt::NoScrollPhase, {60, 0});
        QCOMPARE(f.sink->wheels, 10);
        f.drag({20, 0}, 7, Qt::ShiftModifier);
        f.send(Qt::ScrollEnd, {}, Qt::ShiftModifier);
        QCOMPARE(f.back.count(), 0);
    }

    void disablingCancels()
    {
        Fixture f;
        f.drag({20, 0}, 7);
        f.nav.setEnabled(false);
        QCOMPARE(f.nav.direction(), 0);
        f.send(Qt::ScrollEnd);
        const int before = f.sink->wheels;
        f.drag({20, 0}, 7); // ordinary scrolling while disabled
        f.send(Qt::ScrollEnd);
        QCOMPARE(f.sink->wheels, before + 9);
        QCOMPARE(f.back.count(), 0);
    }
};

QTEST_MAIN(TstSwipeNavigation)
#include "tst_swipenavigation.moc"
