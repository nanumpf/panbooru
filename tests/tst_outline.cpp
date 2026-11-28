#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/outline.h"

using namespace panbooru::core;

class TstOutline : public QObject
{
    Q_OBJECT

private slots:
    void matchesTypeScript()
    {
        QFile file(QStringLiteral(VECTORS_DIR "/outline.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(outlineBand, root.value("band").toDouble());
        const QJsonObject colors = root.value("colors").toObject();
        QCOMPARE(QString::fromLatin1(outlineColorSelected), colors.value("selected").toString());
        QCOMPARE(QString::fromLatin1(outlineColorFavorite), colors.value("favorite").toString());
        QCOMPARE(QString::fromLatin1(outlineColorLastViewed),
                 colors.value("lastViewed").toString());

        const QJsonArray cases = root.value("cases").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &value : cases) {
            const QJsonObject c = value.toObject();
            QList<TileOutline> outlines;
            for (const QJsonValue &o : c.value("outlines").toArray()) {
                const QJsonObject oo = o.toObject();
                TileOutline outline{oo.value("key").toString(), oo.value("color").toString(), {}};
                if (oo.contains("label"))
                    outline.label = oo.value("label").toString();
                outlines.append(outline);
            }
            const QList<OutlineRing> rings =
                outlineRings(c.value("width").toDouble(), c.value("height").toDouble(), outlines);
            const QJsonArray expected = c.value("result").toArray();
            QCOMPARE(rings.size(), expected.size());
            for (int i = 0; i < rings.size(); ++i) {
                const QJsonObject e = expected[i].toObject();
                QCOMPARE(rings[i].key, e.value("key").toString());
                QCOMPARE(rings[i].stroke, e.value("stroke").toString());
                QCOMPARE(rings[i].label.has_value(), !e.value("label").isNull());
                if (rings[i].label)
                    QCOMPARE(*rings[i].label, e.value("label").toString());
                QCOMPARE(rings[i].colorPath, e.value("colorPath").toString());
                QCOMPARE(rings[i].shadePath, e.value("shadePath").toString());
            }
        }
    }
};

QTEST_APPLESS_MAIN(TstOutline)
#include "tst_outline.moc"
