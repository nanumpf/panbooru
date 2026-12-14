#include <QtTest>

#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStyleHints>
#include <QWheelEvent>

#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

// WheelScroller with a notched mouse wheel: each notch moves a fixed distance, on a spring
// (docs/superpowers/specs/2026-12-14-gesture-physics-design.md). Real Panbooru QML, offscreen.
class TstWheelScroller : public QObject
{
    Q_OBJECT

    std::unique_ptr<QQmlEngine> m_engine;
    std::unique_ptr<QQuickWindow> m_window;
    QQuickItem *m_list = nullptr;

    // One notch is this far (WheelScroller.lineHeight is 40).
    static double notch() { return 40.0 * qMax(1, QGuiApplication::styleHints()->wheelScrollLines()); }

    void open(int contentHeight)
    {
        m_window.reset();
        QQmlComponent component(m_engine.get());
        component.setData(QByteArray("import QtQuick\nimport Panbooru\n"
                                     "Window { width: 400; height: 300; visible: true\n"
                                     "  Flickable { id: list; objectName: \"list\"; anchors.fill: parent\n"
                                     "    contentWidth: width; contentHeight: ") +
                              QByteArray::number(contentHeight) +
                              "\n    WheelScroller { flickable: list }\n  }\n}",
                          QUrl(QStringLiteral("qrc:/test.qml")));
        QObject *object = component.create();
        if (!object)
            qFatal("%s", qPrintable(component.errorString()));
        m_window.reset(qobject_cast<QQuickWindow *>(object));
        QVERIFY(m_window);
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
        m_list = m_window->findChild<QQuickItem *>("list");
        QVERIFY(m_list);
    }

    void wheelDown(int notches = 1)
    {
        const QPointF at(200, 150);
        QWheelEvent event(at, m_window->mapToGlobal(at), QPoint(), QPoint(0, -120 * notches),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(m_window.get(), &event);
    }

    double y() const { return m_list->property("contentY").toDouble(); }

private slots:
    void initTestCase() { m_engine = std::make_unique<QQmlEngine>(); }
    void cleanupTestCase()
    {
        m_window.reset();
        m_engine.reset();
    }

    void notchMovesOneStep()
    {
        open(5000);
        wheelDown();
        QVERIFY(y() < notch()); // it travels there, it does not jump
        QTRY_COMPARE_WITH_TIMEOUT(y(), notch(), 2000);
    }

    void quickNotchesAddUp()
    {
        open(5000);
        double last = 0;
        bool backwards = false;
        connect(m_list, SIGNAL(contentYChanged()), this, SLOT(sample()));
        m_last = &last;
        m_backwards = &backwards;
        wheelDown();
        QTest::qWait(30);
        wheelDown();
        QTest::qWait(30);
        wheelDown();
        QTRY_COMPARE_WITH_TIMEOUT(y(), 3 * notch(), 2000);
        QVERIFY(!backwards); // one motion: it never steps back between notches
        m_last = nullptr;
        m_backwards = nullptr;
    }

    void stopsAtTheEnd()
    {
        open(350); // 50 px of travel
        wheelDown(3);
        QTRY_COMPARE_WITH_TIMEOUT(y(), 50.0, 2000);
        QTest::qWait(100);
        QCOMPARE(y(), 50.0);
    }

private:
    double *m_last = nullptr;
    bool *m_backwards = nullptr;
public slots: // not a test function
    void sample()
    {
        if (!m_last)
            return;
        if (y() < *m_last - 1e-6)
            *m_backwards = true;
        *m_last = y();
    }
};

QTEST_MAIN(TstWheelScroller)
#include "tst_wheelscroller.moc"
