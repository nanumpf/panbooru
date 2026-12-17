#include <QtTest>

#include "core/postkey.h"
#include "core/sidecars.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QXmlStreamReader>

using namespace panbooru::core;

// Tag sidecars written next to downloaded files (docs/features/search-downloads.md).
class TstSidecars : public QObject
{
    Q_OBJECT

    static DownloadedPost post()
    {
        DownloadedPost p;
        p.id = QStringLiteral("10377120");
        p.md5 = QStringLiteral("0123456789abcdef0123456789abcdef");
        p.sha256 = QStringLiteral("ab").repeated(32);
        p.mime = QStringLiteral("image/jpeg");
        p.rating = QStringLiteral("general");
        p.score = 12;
        p.width = 1920;
        p.height = 1080;
        p.size = 4096;
        p.tags = {{QStringLiteral("artist"), {QStringLiteral("kantoku")}},
                  {QStringLiteral("copyright"), {QStringLiteral("fate")}},
                  {QStringLiteral("general"), {QStringLiteral("smile"), QStringLiteral("a&b<c")}}};
        p.file = QStringLiteral("10377120.jpg");
        return p;
    }

private slots:
    void jsonShape()
    {
        const QJsonObject o = QJsonDocument::fromJson(sidecarJson(post())).object();
        QCOMPARE(o.value("category").toString(), QStringLiteral("gelbooru"));
        QCOMPARE(o.value("id").toInteger(), 10377120);
        QCOMPARE(o.value("md5").toString(), post().md5);
        QCOMPARE(o.value("width").toInt(), 1920);
        QCOMPARE(o.value("rating").toString(), QStringLiteral("general"));
        QCOMPARE(o.value("score").toInt(), 12);
        QCOMPARE(o.value("tags").toString(), QStringLiteral("kantoku fate smile a&b<c"));
        QCOMPARE(o.value("tags_artist").toString(), QStringLiteral("kantoku"));
        QCOMPARE(o.value("tags_general").toString(), QStringLiteral("smile a&b<c"));
        QVERIFY(!o.contains("tags_character"));
        QCOMPARE(o.value("filename").toString(), QStringLiteral("10377120"));
        QCOMPARE(o.value("extension").toString(), QStringLiteral("jpg"));
        QVERIFY(!o.contains("file_url"));
        const QJsonObject pb = o.value("panbooru").toObject();
        QCOMPARE(pb.value("format").toString(), QStringLiteral("panbooru-sidecar-1"));
        QCOMPARE(pb.value("sha256").toString(), post().sha256);
        QCOMPARE(pb.value("size").toInteger(), 4096);
        QCOMPARE(pb.value("mime").toString(), QStringLiteral("image/jpeg"));
        QCOMPARE(pb.value("page").toString(), postPageUrl({QStringLiteral("gelbooru"), QStringLiteral("10377120")}));
        QCOMPARE(pb.value("tags").toObject().value("copyright").toArray().first().toString(),
                 QStringLiteral("fate"));
    }

    void pageUrl()
    {
        QCOMPARE(postPageUrl({QStringLiteral("gelbooru"), QStringLiteral("5")}),
                 QStringLiteral("https://gelbooru.com/index.php?page=post&s=view&id=5"));
    }

    void pageUrlFollowsSource()
    {
        DownloadedPost p = post();
        p.source = QStringLiteral("rule34.xxx");
        p.id = QStringLiteral("9");
        const QJsonObject o = QJsonDocument::fromJson(sidecarJson(p)).object();
        QCOMPARE(o.value("panbooru").toObject().value("page").toString(),
                 QStringLiteral("https://rule34.xxx/index.php?page=post&s=view&id=9"));
    }

    void xmpEscapesAndLists()
    {
        const QByteArray xmp = sidecarXmp(post());
        QVERIFY(xmp.contains("a&amp;b&lt;c"));
        QVERIFY(xmp.contains("artist/kantoku"));
        QVERIFY(xmp.contains("artist|kantoku"));
        QVERIFY(xmp.contains("dc:subject"));
        QVERIFY(xmp.contains("digiKam:TagsList"));
        QVERIFY(xmp.contains("lr:hierarchicalSubject"));
        QXmlStreamReader reader(xmp);
        QStringList subjects;
        bool inSubject = false;
        while (!reader.atEnd()) {
            reader.readNext();
            if (reader.isStartElement() && reader.qualifiedName() == QLatin1String("dc:subject"))
                inSubject = true;
            if (reader.isEndElement() && reader.qualifiedName() == QLatin1String("dc:subject"))
                inSubject = false;
            if (inSubject && reader.isStartElement() && reader.qualifiedName() == QLatin1String("rdf:li"))
                subjects << reader.readElementText();
        }
        QVERIFY2(!reader.hasError(), qPrintable(reader.errorString()));
        QCOMPARE(subjects, QStringList({"kantoku", "fate", "smile", "a&b<c"}));
    }

    void textNamespaces()
    {
        const QStringList lines = QString::fromUtf8(sidecarText(post())).split(u'\n', Qt::SkipEmptyParts);
        QCOMPARE(lines, QStringList({"creator:kantoku", "series:fate", "smile", "a&b<c", "rating:general"}));
    }

    void kinds()
    {
        QCOMPARE(sidecarKinds(), QStringList({"json", "xmp", "txt"}));
    }
};

QTEST_MAIN(TstSidecars)
#include "tst_sidecars.moc"
