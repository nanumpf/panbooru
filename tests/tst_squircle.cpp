#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/squircle.h"

using namespace panbooru::core;

class TstSquircle : public QObject
{
    Q_OBJECT

private slots:
    void matchesTypeScript()
    {
        QFile file(QStringLiteral(VECTORS_DIR "/squircle.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(squircleRadius, root.value("squircleRadius").toDouble());
        const QJsonArray cases = root.value("cases").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &value : cases) {
            const QJsonObject c = value.toObject();
            const QString op = c.value("op").toString();
            const double w = c.value("width").toDouble();
            const double h = c.value("height").toDouble();
            QString actual;
            if (op == "squirclePath") {
                const double radius =
                    c.value("radius").isNull() ? squircleRadius : c.value("radius").toDouble();
                actual =
                    squirclePath(w, h, radius, c.value("ox").toDouble(), c.value("oy").toDouble());
            } else if (op == "favoriteOutline") {
                actual = favoriteOutline(w, h);
            } else {
                actual = c.value("stroke").isNull()
                             ? selectionOutline(w, h)
                             : selectionOutline(w, h, c.value("stroke").toDouble());
            }
            QVERIFY2(actual == c.value("result").toString(),
                     qPrintable(QStringLiteral("%1 %2x%3: %4 != %5")
                                    .arg(op)
                                    .arg(w)
                                    .arg(h)
                                    .arg(actual, c.value("result").toString())));
        }
    }

    void jsNumberFormatting()
    {
        QCOMPARE(jsNumber(0), QStringLiteral("0"));
        QCOMPARE(jsNumber(-0.0), QStringLiteral("0"));
        QCOMPARE(jsNumber(12.5), QStringLiteral("12.5"));
        QCOMPARE(jsNumber(3), QStringLiteral("3"));
        QCOMPARE(jsNumber(0.1 + 0.2), QStringLiteral("0.30000000000000004"));
        QCOMPARE(jsNumber(-4.25), QStringLiteral("-4.25"));
    }
};

QTEST_APPLESS_MAIN(TstSquircle)
#include "tst_squircle.moc"
