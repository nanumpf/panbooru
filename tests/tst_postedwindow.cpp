#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/postedwindow.h"

#include <cmath>

using namespace panbooru::core;

namespace
{

QJsonObject loadVectors()
{
    QFile file(QStringLiteral(VECTORS_DIR "/postedwindow.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

WindowProgress progressOf(const QJsonObject &o)
{
    WindowProgress p;
    p.bound = o.value("bound").toString();
    p.bounds = o.value("bounds").toInt();
    p.index = o.value("index").toInt();
    p.step = o.value("step").toInt();
    p.span = o.value("span").toDouble();
    p.startSpan = o.value("startSpan").toDouble();
    p.seeded = o.value("seeded").toBool();
    p.phase = o.value("phase").toString();
    return p;
}

bool same(const WindowProgress &a, const WindowProgress &b)
{
    return a.bound == b.bound && a.bounds == b.bounds && a.index == b.index && a.step == b.step &&
           a.span == b.span && a.startSpan == b.startSpan && a.seeded == b.seeded &&
           a.phase == b.phase;
}

} // namespace

class TstPostedWindow : public QObject
{
    Q_OBJECT

private slots:
    void boundFractionMatches()
    {
        for (const QJsonValue &value : loadVectors().value("fractions").toArray()) {
            const QJsonObject c = value.toObject();
            const double actual = boundFraction(progressOf(c.value("progress").toObject()));
            QVERIFY2(std::abs(actual - c.value("result").toDouble()) < 1e-12,
                     qPrintable(QString::number(actual)));
        }
    }

    void tagsMatch()
    {
        for (const QJsonValue &value : loadVectors().value("tags").toArray()) {
            const QJsonObject c = value.toObject();
            const QJsonObject w = c.value("window").toObject();
            PostedWindow window;
            if (w.contains("fromId"))
                window.fromId = qint64(w.value("fromId").toDouble());
            if (w.contains("toId"))
                window.toId = qint64(w.value("toId").toDouble());
            QStringList expected;
            for (const QJsonValue &tag : c.value("result").toArray())
                expected.append(tag.toString());
            QCOMPARE(postedWindowTags(window), expected);
        }
        QCOMPARE(postedWindowTags({12, 99}), (QStringList{"id:>=12", "id:<99"}));
    }

    void streamsMatch()
    {
        const QJsonArray cases = loadVectors().value("streamCases").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &value : cases) {
            const QJsonObject c = value.toObject();
            const QString name = c.value("name").toString();
            WindowStreamParser parser;
            QList<WindowProgress> progress;
            for (const QJsonValue &chunk : c.value("chunks").toArray())
                progress += parser.feed(chunk.toString());
            progress += parser.finish();

            const QJsonArray expected = c.value("progress").toArray();
            QVERIFY2(progress.size() == expected.size(), qPrintable(name));
            for (int i = 0; i < progress.size(); ++i) {
                QVERIFY2(same(progress[i], progressOf(expected[i].toObject())), qPrintable(name));
            }

            const auto result = parser.result();
            const QJsonValue expectedResult = c.value("result");
            QVERIFY2(result.has_value() == expectedResult.isObject(), qPrintable(name));
            if (result) {
                const QJsonObject e = expectedResult.toObject();
                QVERIFY2(result->fromId.has_value() == e.contains("fromId"), qPrintable(name));
                QVERIFY2(result->toId.has_value() == e.contains("toId"), qPrintable(name));
                if (result->fromId)
                    QCOMPARE(*result->fromId, qint64(e.value("fromId").toDouble()));
                if (result->toId)
                    QCOMPARE(*result->toId, qint64(e.value("toId").toDouble()));
            }
        }
    }

    void requestBodiesMatch()
    {
        const QJsonArray bodies = loadVectors().value("bodies").toArray();
        QVERIFY(!bodies.isEmpty());
        for (const QJsonValue &value : bodies) {
            const QJsonObject c = value.toObject();
            QCOMPARE(QString::fromUtf8(dateBoundsRequestBody(c.value("from").toString(),
                                                             c.value("to").toString(),
                                                             c.value("timeZone").toString())),
                     c.value("body").toString());
        }
        QCOMPARE(QString::fromUtf8(dateBoundsRequestBody("2024-01-01", "", "")),
                 QStringLiteral("{\"from\":\"2024-01-01\",\"to\":\"\",\"stream\":true}"));
    }

    void prefetchEligibilityMatches()
    {
        for (const QJsonValue &value : loadVectors().value("prefetch").toArray()) {
            const QJsonObject c = value.toObject();
            const QString from = c.value("from").toString();
            const QString to = c.value("to").toString();
            QVERIFY2(shouldPrefetchWindow(from, to) == c.value("result").toBool(),
                     qPrintable(from + ".." + to));
        }
    }

    void lookupKeyJoinsFields()
    {
        QCOMPARE(lookupKey("2024-01-01", "", "UTC"), QStringLiteral("2024-01-01||UTC"));
    }
};

QTEST_APPLESS_MAIN(TstPostedWindow)
#include "tst_postedwindow.moc"
