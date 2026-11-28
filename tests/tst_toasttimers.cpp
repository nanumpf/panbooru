#include <QtTest>

#include <QMap>

#include "core/toasttimers.h"
#include "vectorutil.h"

using namespace panbooru::core;

namespace
{

/// Fake clock and scheduler around ToastTimers, mirroring what the web client's module does
/// with window.setTimeout (the toast UI will own the real timers).
struct Harness {
    ToastTimers timers;
    qint64 now = 1'000'000;
    QStringList visible;
    QMap<QString, qint64> due; // toast id -> absolute expiry
    QJsonArray scheduled;

    void schedule(const QString &id, int delay)
    {
        due[id] = now + delay;
        scheduled.append(delay);
    }
    void show(const QString &id, int duration)
    {
        if (!visible.contains(id))
            visible.append(id);
        schedule(id, timers.arm(id, duration, now));
    }
    void dismiss(const QString &id)
    {
        due.remove(id);
        timers.dismiss(id);
        visible.removeAll(id);
    }
    void pause(const QString &id)
    {
        if (!timers.running(id))
            return;
        timers.pause(id, now);
        due.remove(id);
    }
    void resume(const QString &id)
    {
        if (const auto delay = timers.resume(id, now))
            schedule(id, *delay);
    }
    void advance(qint64 ms)
    {
        const qint64 target = now + ms;
        for (;;) {
            QString next;
            for (auto it = due.begin(); it != due.end(); ++it)
                if (it.value() <= target && (next.isEmpty() || it.value() < due[next]))
                    next = it.key();
            if (next.isEmpty())
                break;
            now = std::max(now, due[next]);
            dismiss(next);
        }
        now = target;
    }
};

} // namespace

class TstToastTimers : public QObject
{
    Q_OBJECT

private slots:
    void constantsMatch()
    {
        QCOMPARE(kDefaultToastDuration,
                 vectors::load("toasttimers").value("defaultDuration").toInt());
        QCOMPARE(kToastResumeMin, 1500);
    }

    void matchesTypeScript_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        for (const QJsonValue &item : vectors::load("toasttimers").value("cases").toArray())
            QTest::newRow(qPrintable(item.toObject().value("name").toString())) << item.toObject();
    }

    void matchesTypeScript()
    {
        QFETCH(QJsonObject, testCase);
        Harness harness;
        int index = 0;
        for (const QJsonValue &item : testCase.value("steps").toArray()) {
            const QJsonObject step = item.toObject();
            const QString op = step.value("op").toString();
            const QString id = step.value("id").toString();
            harness.scheduled = {};
            if (op == "show")
                harness.show(id, step.contains("duration") ? step.value("duration").toInt()
                                                           : kDefaultToastDuration);
            else if (op == "pause")
                harness.pause(id);
            else if (op == "resume")
                harness.resume(id);
            else if (op == "dismiss")
                harness.dismiss(id);
            else if (op == "advance")
                harness.advance(qint64(step.value("ms").toDouble()));
            else
                QFAIL(qPrintable("unknown op " + op));
            const QString where = QStringLiteral("step %1 (%2)").arg(index++).arg(op);
            QVERIFY2(vectors::same(harness.scheduled, step.value("scheduled")),
                     qPrintable(where + " scheduled"));
            QVERIFY2(
                vectors::same(QJsonArray::fromStringList(harness.visible), step.value("visible")),
                qPrintable(where + " visible"));
        }
    }
};

QTEST_APPLESS_MAIN(TstToastTimers)
#include "tst_toasttimers.moc"
