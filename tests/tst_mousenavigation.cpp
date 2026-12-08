#include <QtTest>

#include "mousenavigation.h"

#include <QQuickItem>
#include <QQuickWindow>

// Mouse side buttons: a press emits back()/forward() and the whole click is consumed, so an item
// that accepts every button never sees it. Other buttons pass through.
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
};

QTEST_MAIN(TstMouseNavigation)
#include "tst_mousenavigation.moc"
