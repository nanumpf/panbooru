#include <QtTest>

#include "core/devalue.h"
#include "vectorutil.h"

using namespace panbooru::core;

class TstDevalue : public QObject
{
    Q_OBJECT

private:
    static QJsonValue valueOf(const QJsonObject &testCase) { return testCase.value("value"); }

private slots:
    void exact_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        for (const QJsonValue &item : vectors::load("devalue").value("exact").toArray())
            QTest::newRow(qPrintable(item.toObject().value("name").toString())) << item.toObject();
    }

    void exact()
    {
        QFETCH(QJsonObject, testCase);
        const QByteArray encoded = devalueStringify(valueOf(testCase));
        QCOMPARE(QString::fromUtf8(encoded), testCase.value("encoded").toString());
    }

    void roundTrip_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        for (const char *group : {"exact", "roundTrip"})
            for (const QJsonValue &item : vectors::load("devalue").value(group).toArray())
                QTest::newRow(qPrintable(QString::fromLatin1(group) + "/" +
                                         item.toObject().value("name").toString()))
                    << item.toObject();
    }

    void roundTrip()
    {
        QFETCH(QJsonObject, testCase);
        const QJsonValue value = valueOf(testCase);

        // Our encoder -> our decoder.
        const DevalueResult ours = devalueParse(devalueStringify(value));
        QVERIFY2(ours.ok, qPrintable(ours.error));
        VERIFY_SAME(ours.value, value);

        // npm devalue's output -> our decoder.
        const DevalueResult theirs = devalueParse(testCase.value("encoded").toString().toUtf8());
        QVERIFY2(theirs.ok, qPrintable(theirs.error));
        VERIFY_SAME(theirs.value, value);
    }

    void undefinedIsASentinel()
    {
        QCOMPARE(devalueStringify(QJsonValue(QJsonValue::Undefined)), QByteArray("-1"));
        QCOMPARE(devalueStringify(QJsonValue(0.0)), QByteArray("[0]"));
        // QJsonValue cannot carry -0 (Qt normalizes it to 0), so the -6 sentinel is unreachable.
    }

    void controlCharactersUseLowerCaseHex()
    {
        QCOMPARE(devalueStringify(QString(QChar(0x1f))), QByteArray("[\"\\u001f\"]"));
    }
};

QTEST_APPLESS_MAIN(TstDevalue)
#include "tst_devalue.moc"
