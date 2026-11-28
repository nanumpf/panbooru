#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/justify.h"

using namespace panbooru::core;

namespace
{

QJsonObject loadVectors()
{
    QFile file(QStringLiteral(VECTORS_DIR "/justify.json"));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

JustifiedItem itemFrom(const QJsonValue &value)
{
    const QJsonObject object = value.toObject();
    return {object.value("id").toString(), object.value("width").toDouble(),
            object.value("height").toDouble()};
}

} // namespace

class TstJustify : public QObject
{
    Q_OBJECT

private slots:
    void gapMatchesWebClient()
    {
        const QJsonObject vectors = loadVectors();
        QVERIFY2(!vectors.isEmpty(), "tests/vectors/justify.json is missing or invalid");
        QCOMPARE(thumbnailGap, vectors.value("gap").toDouble());
    }

    void matchesTypeScriptOutput_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        const QJsonArray cases = loadVectors().value("cases").toArray();
        for (const QJsonValue &value : cases) {
            const QJsonObject object = value.toObject();
            QTest::newRow(qPrintable(object.value("name").toString())) << object;
        }
    }

    void matchesTypeScriptOutput()
    {
        QFETCH(QJsonObject, testCase);

        QList<JustifiedItem> items;
        for (const QJsonValue &value : testCase.value("items").toArray())
            items.append(itemFrom(value));

        const QList<JustifiedRow> rows =
            justifyRows(items, testCase.value("containerWidth").toDouble(),
                        testCase.value("targetHeight").toDouble());
        const QJsonArray expected = testCase.value("rows").toArray();

        QCOMPARE(rows.size(), expected.size());
        for (qsizetype r = 0; r < rows.size(); ++r) {
            const QJsonArray expectedRow = expected.at(r).toArray();
            QCOMPARE(rows.at(r).size(), expectedRow.size());
            for (qsizetype i = 0; i < rows.at(r).size(); ++i) {
                const JustifiedItem want = itemFrom(expectedRow.at(i));
                const JustifiedItem &got = rows.at(r).at(i);
                QCOMPARE(got.id, want.id);
                QVERIFY2(qAbs(got.width - want.width) < 1e-9,
                         qPrintable(QStringLiteral("width row %1 item %2: %3 != %4")
                                        .arg(r)
                                        .arg(i)
                                        .arg(got.width)
                                        .arg(want.width)));
                QVERIFY2(qAbs(got.height - want.height) < 1e-9,
                         qPrintable(QStringLiteral("height row %1 item %2: %3 != %4")
                                        .arg(r)
                                        .arg(i)
                                        .arg(got.height)
                                        .arg(want.height)));
            }
        }
    }
};

QTEST_APPLESS_MAIN(TstJustify)
#include "tst_justify.moc"
