#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include "core/playable.h"

using namespace panbooru::core;

class TstPlayable : public QObject
{
    Q_OBJECT

private slots:
    // Mirrors playable.spec.ts.
    void acceptsMp4RejectsOthers()
    {
        QVERIFY(playable("video/mp4"));
        QVERIFY(playable("video/mp4; codecs=\"avc1\""));
        QVERIFY(!playable("video/x-matroska"));
        QVERIFY(!playable("image/jpeg"));
    }

    void detectsAnimatedTypes()
    {
        QVERIFY(isAnimatedMedia("image/gif"));
        QVERIFY(isAnimatedMedia("image/apng"));
        QVERIFY(isAnimatedMedia("image/webp"));
        QVERIFY(!isAnimatedMedia("image/jpeg"));
        QCOMPARE(mediaTypeForPath("/images/anim.gif"), QStringLiteral("image/gif"));
        QCOMPARE(mediaTypeForPath("/images/still.jpg"), QString());
    }

    void matchesTypeScript()
    {
        QFile file(QStringLiteral(VECTORS_DIR "/playable.json"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
        for (const QJsonValue &value : root.value("types").toArray()) {
            const QJsonObject c = value.toObject();
            const QString type = c.value("type").toString();
            QVERIFY2(playable(type) == c.value("playable").toBool(), qPrintable(type));
            QVERIFY2(isAnimatedMedia(type) == c.value("animated").toBool(), qPrintable(type));
        }
        for (const QJsonValue &value : root.value("paths").toArray()) {
            const QJsonObject c = value.toObject();
            const QString path = c.value("path").toString();
            QVERIFY2(mediaTypeForPath(path) == c.value("result").toString(), qPrintable(path));
        }
    }
};

QTEST_APPLESS_MAIN(TstPlayable)
#include "tst_playable.moc"
