// Starts the app itself (offscreen, over a scratch data folder) and looks at how it ends.

#include "store/dbthread.h"

#include <QDir>
#include <QProcess>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtTest>

class TstStartup : public QObject
{
    Q_OBJECT

private slots:
    // G122: a library this build cannot open (here one of a newer Panbooru) is refused with a
    // message (docs/NATIVE-PLAN.md section 9): the app stays until the message is dismissed, as
    // it does when another Panbooru uses the library, and does not vanish without a word.
    void unreadableLibraryShowsAMessage()
    {
        QTemporaryDir dir;
        const QString data = dir.path() + "/data";
        QVERIFY(QDir().mkpath(data) && QDir().mkpath(dir.path() + "/home"));
        {
            panbooru::store::DbThread db;
            QString error;
            QVERIFY2(db.open(data + "/library.sqlite", &error), qPrintable(error));
            bool ok = false;
            db.runBlocking([&ok](QSqlDatabase &conn) {
                ok = QSqlQuery(conn).exec("insert into schema_migrations (version, applied_at, "
                                          "checksum) values (999, 1, 'x')");
            });
            QVERIFY(ok);
        }
        QProcess app;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        for (const QString &key : environment.keys())
            if (key.startsWith("PANBOORU_"))
                environment.remove(key);
        environment.insert("PANBOORU_DATA_DIR", data);
        environment.insert("PANBOORU_SECRET_BACKEND", "file");
        environment.insert("QT_QPA_PLATFORM", "offscreen");
        // Nothing of the user's own: settings, cache and the default data folder.
        environment.insert("HOME", dir.path() + "/home");
        environment.insert("CFFIXED_USER_HOME", dir.path() + "/home");
        for (const char *key : {"XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME"})
            environment.insert(QLatin1String(key), dir.path() + "/home");
        app.setProcessEnvironment(environment);
        app.setProcessChannelMode(QProcess::MergedChannels);
        app.start(PANBOORU_APP, QStringList());
        QVERIFY2(app.waitForStarted(30000), qPrintable(app.errorString()));

        QByteArray log;
        const bool refused = QTest::qWaitFor(
            [&] {
                log += app.readAll();
                return log.contains("newer Panbooru");
            },
            60000);
        // It either ends right after that line or shows the message (startupnotice.cpp says so once
        // it is up) and waits for the user.
        const bool shown = refused && QTest::qWaitFor(
            [&] {
                log += app.readAll();
                return log.contains("Showing the message: Panbooru can't open its library");
            },
            10000);
        const bool ended = app.state() == QProcess::NotRunning || app.waitForFinished(1000);
        const int code = app.exitCode();
        app.kill();
        app.waitForFinished();
        QVERIFY2(refused, log.constData());
        QVERIFY2(!ended, qPrintable(QString("The app ended by itself with code %1").arg(code)));
        QVERIFY2(shown, log.constData());
    }
};

QTEST_GUILESS_MAIN(TstStartup)
#include "tst_startup.moc"
