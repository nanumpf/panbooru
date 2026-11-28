#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/galleryscroll.h"

#include <cmath>

using namespace panbooru::core;

class TstGalleryScroll : public QObject
{
    Q_OBJECT

private slots:
    void matchesTypeScript()
    {
        QFile file(QStringLiteral(VECTORS_DIR "/galleryscroll.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonArray cases =
            QJsonDocument::fromJson(file.readAll()).object().value("cases").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &value : cases) {
            const QJsonObject c = value.toObject();
            QVERIFY(c.value("found").toBool());
            // The web client's view top is the scroller top plus the toolbar's layout height.
            const double viewTop =
                c.value("scrollerTop").toDouble() + c.value("toolbarHeight").toDouble();
            const double delta =
                galleryScrollDelta(c.value("rowTop").toDouble(), c.value("rowBottom").toDouble(),
                                   viewTop, c.value("scrollerBottom").toDouble());
            QVERIFY2(std::abs(delta - c.value("delta").toDouble()) < 1e-9,
                     qPrintable(QJsonDocument(c).toJson(QJsonDocument::Compact)));
        }
    }

    void ignoresSubHalfPixelDeltas()
    {
        QCOMPARE(galleryScrollDelta(100, 200, 0, 300), 0.0);
        QCOMPARE(galleryScrollDelta(100.4, 200.4, 0, 300), 0.0);
        QVERIFY(galleryScrollDelta(100.5, 200.5, 0, 300) != 0.0);
    }
};

QTEST_APPLESS_MAIN(TstGalleryScroll)
#include "tst_galleryscroll.moc"
