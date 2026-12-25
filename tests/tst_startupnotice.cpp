// The message the app shows when it can't start, on a platform without native dialogs (offscreen
// here, Linux for users).

#include "startupnotice.h"

#include <QGuiApplication>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QtTest>

class TstStartupNotice : public QObject
{
    Q_OBJECT

private:
    static QQuickWindow *shownNotice()
    {
        for (QWindow *window : QGuiApplication::topLevelWindows())
            if (window->objectName() == "startupNotice" && window->isVisible())
                return qobject_cast<QQuickWindow *>(window);
        return nullptr;
    }

private slots:
    // G122: without a native dialog the message is a window, and the app goes on (and ends) once
    // it is dismissed. It used to wait for a dialog that was never there.
    void showsAWindowUntilDismissed_data()
    {
        QTest::addColumn<QString>("how");
        for (const char *how : {"button", "key", "close"})
            QTest::newRow(how) << how;
    }
    void showsAWindowUntilDismissed()
    {
        QFETCH(QString, how);
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("would show a native dialog");
        QString text, details;
        bool fits = false;
        QTimer look;
        QTimer giveUp;
        bool gaveUp = false;
        connect(&giveUp, &QTimer::timeout, this, [&] {
            gaveUp = true;
            QCoreApplication::exit();
        });
        giveUp.start(15000);
        connect(&look, &QTimer::timeout, this, [&] {
            QQuickWindow *window = shownNotice();
            auto *button = window ? window->findChild<QQuickItem *>("noticeOk") : nullptr;
            if (!button || !window->isExposed())
                return;
            look.stop();
            text = window->findChild<QQuickItem *>("noticeText")->property("text").toString();
            details = window->findChild<QQuickItem *>("noticeDetails")->property("text").toString();
            const QRectF at = button->mapRectToScene(QRectF(0, 0, button->width(), button->height()));
            fits = QRectF(0, 0, window->width(), window->height()).contains(at);
            if (how == "button") {
                QTest::mouseClick(window, Qt::LeftButton, {}, at.center().toPoint());
            } else if (how == "key") {
                window->requestActivate();
                QTest::keyClick(window, Qt::Key_Return);
            } else {
                window->close();
            }
        });
        look.start(20);
        panbooru::app::showStartupNotice("It can't start", "Because\n\nof a long reason");
        QCoreApplication::processEvents(); // a second quit would end the next run
        QVERIFY2(!gaveUp, "The message was not shown, or could not be dismissed");
        QCOMPARE(text, QString("It can't start"));
        QCOMPARE(details, QString("Because\n\nof a long reason"));
        QVERIFY(fits);
        QVERIFY(!shownNotice());
    }
};

QTEST_MAIN(TstStartupNotice)
#include "tst_startupnotice.moc"
