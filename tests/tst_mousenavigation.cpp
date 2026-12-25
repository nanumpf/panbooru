#include <QtTest>

#include "mousenavigation.h"

#include <QQuickItem>
#include <QQuickWindow>

// Mouse side buttons: a press emits back()/forward() and the whole click is consumed, so an item
// that accepts every button never sees it. Other buttons pass through. Android's Back key
// (Qt::Key_Back) emits back() only while `backAvailable`; otherwise it reaches the items untouched.
class TstMouseNavigation : public QObject
{
    Q_OBJECT

    /// Accepts every button and counts presses, like a MouseArea with Qt.AllButtons.
    class Sink : public QQuickItem
    {
    public:
        int presses = 0;
        explicit Sink(QQuickItem *parent) : QQuickItem(parent)
        {
            setAcceptedMouseButtons(Qt::AllButtons);
        }

    protected:
        void mousePressEvent(QMouseEvent *e) override
        {
            ++presses;
            e->accept();
        }
        void keyPressEvent(QKeyEvent *e) override
        {
            ++keys;
            e->ignore();
        }
        void keyReleaseEvent(QKeyEvent *e) override
        {
            ++releases;
            e->ignore();
        }

    public:
        int keys = 0;
        int releases = 0;
    };

    struct Fixture {
        QQuickWindow window;
        Sink *sink = nullptr;
        MouseNavigation nav;
        Fixture()
        {
            window.resize(200, 200);
            sink = new Sink(window.contentItem());
            sink->setSize(QSizeF(200, 200));
            sink->setFocus(true);
            window.show();
            nav.setWindow(&window);
        }
        void pressBack()
        {
            QKeyEvent press(QEvent::KeyPress, Qt::Key_Back, Qt::NoModifier);
            QCoreApplication::sendEvent(&window, &press);
            QKeyEvent release(QEvent::KeyRelease, Qt::Key_Back, Qt::NoModifier);
            QCoreApplication::sendEvent(&window, &release);
        }
    };

private slots:
    void sideButtons()
    {
        QQuickWindow window;
        window.resize(200, 200);
        auto *sink = new Sink(window.contentItem());
        sink->setSize(QSizeF(200, 200));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        MouseNavigation nav;
        nav.setWindow(&window);
        QSignalSpy back(&nav, &MouseNavigation::back);
        QSignalSpy forward(&nav, &MouseNavigation::forward);

        const QPoint p(50, 50);
        QTest::mouseClick(&window, Qt::BackButton, {}, p);
        QCOMPARE(back.count(), 1);
        QCOMPARE(forward.count(), 0);
        QTest::mouseClick(&window, Qt::ForwardButton, {}, p);
        QCOMPARE(forward.count(), 1);
        QCOMPARE(sink->presses, 0);

        QTest::mouseClick(&window, Qt::LeftButton, {}, p);
        QCOMPARE(sink->presses, 1);
        QCOMPARE(back.count(), 1);

        nav.setEnabled(false);
        QTest::mouseClick(&window, Qt::BackButton, {}, p);
        QCOMPARE(back.count(), 1);
        QCOMPARE(sink->presses, 2);
    }

    void androidBackWhenAvailable()
    {
        Fixture f;
        QVERIFY(QTest::qWaitForWindowExposed(&f.window));
        QSignalSpy back(&f.nav, &MouseNavigation::back);
        f.nav.setBackAvailable(true);
        f.pressBack();
        QCOMPARE(back.count(), 1);
        QCOMPARE(f.sink->keys, 0); // consumed
    }

    // Going back can empty the history, so `backAvailable` turns false before the release
    // arrives; the release still belongs to the consumed press and must not reach Android.
    void androidBackReleaseFollowsPress()
    {
        Fixture f;
        QVERIFY(QTest::qWaitForWindowExposed(&f.window));
        f.nav.setBackAvailable(true);
        QObject::connect(&f.nav, &MouseNavigation::back, [&] { f.nav.setBackAvailable(false); });
        f.pressBack();
        QCOMPARE(f.sink->keys, 0);
        QCOMPARE(f.sink->releases, 0); // the release never reaches the items (nor Android)
    }

    void androidBackPassesThrough()
    {
        Fixture f;
        QVERIFY(QTest::qWaitForWindowExposed(&f.window));
        QSignalSpy back(&f.nav, &MouseNavigation::back);
        f.pressBack();
        QCOMPARE(back.count(), 0);
        QCOMPARE(f.sink->keys, 1); // reached the item, so Android's default handling still runs
    }

    // Under a popup that accepts every key, Back goes past the items to Android.
    void androidBackLeftToTheSystem()
    {
        Fixture f;
        QVERIFY(QTest::qWaitForWindowExposed(&f.window));
        f.nav.setProperty("backToSystem", true);
        for (const auto type : {QEvent::KeyPress, QEvent::KeyRelease}) {
            QKeyEvent event(type, Qt::Key_Back, Qt::NoModifier);
            QCoreApplication::sendEvent(&f.window, &event);
            QVERIFY(!event.isAccepted());
        }
        QCOMPARE(f.sink->keys + f.sink->releases, 0);
        // While there is something to close, it is the app's.
        QSignalSpy back(&f.nav, &MouseNavigation::back);
        f.nav.setBackAvailable(true);
        f.pressBack();
        QCOMPARE(back.count(), 1);
    }

    void mouseBackIgnoresAvailability()
    {
        Fixture f;
        QVERIFY(QTest::qWaitForWindowExposed(&f.window));
        QSignalSpy back(&f.nav, &MouseNavigation::back);
        QTest::mouseClick(&f.window, Qt::BackButton, {}, QPoint(50, 50));
        QCOMPARE(back.count(), 1);
    }
};

QTEST_MAIN(TstMouseNavigation)
#include "tst_mousenavigation.moc"
