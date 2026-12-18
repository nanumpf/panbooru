#include <QtTest>

#include "core/downloadmanifest.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

using namespace panbooru::core;

// The `.panbooru.json` manifest of a download folder (docs/features/search-downloads.md).
class TstDownloadManifest : public QObject
{
    Q_OBJECT

    static DownloadedPost post(const QString &id, const QString &file)
    {
        DownloadedPost p;
        p.id = id;
        p.md5 = QStringLiteral("md5-") + id;
        p.sha256 = QStringLiteral("sha-") + id;
        p.mime = QStringLiteral("image/png");
        p.rating = QStringLiteral("general");
        p.score = 3;
        p.width = 10;
        p.height = 20;
        p.size = 99;
        p.tags = {{QStringLiteral("artist"), {QStringLiteral("x")}}, {QStringLiteral("general"), {QStringLiteral("y")}}};
        p.file = file;
        p.sidecars = {file + QStringLiteral(".json")};
        return p;
    }

    static DownloadManifest manifest(const QList<DownloadedPost> &posts)
    {
        DownloadManifest m;
        m.name = QStringLiteral("blue_sky");
        m.search = QJsonObject{{"source", "gelbooru"}, {"query", "blue_sky"}};
        m.posts = posts;
        return m;
    }

    static QByteArray mutate(const std::function<void(QJsonObject &)> &change)
    {
        QJsonObject o = QJsonDocument::fromJson(downloadManifestJson(manifest({post("1", "1.png")}))).object();
        change(o);
        return QJsonDocument(o).toJson();
    }

private slots:
    void roundTrip()
    {
        const DownloadManifest m = manifest({post("1", "1.png"), post("2", "2 (2).png")});
        const QByteArray json = downloadManifestJson(m);
        const QJsonObject o = QJsonDocument::fromJson(json).object();
        QCOMPARE(o.value("format").toString(), QString::fromLatin1(kDownloadManifestFormat));
        QCOMPARE(o.value("posts").toArray().first().toObject().value("page").toString(),
                 QStringLiteral("https://gelbooru.com/index.php?page=post&s=view&id=1"));
        QString error;
        const auto parsed = parseDownloadManifest(json, &error);
        QVERIFY2(parsed, qPrintable(error));
        QCOMPARE(parsed->name, m.name);
        QCOMPARE(parsed->search, m.search);
        QCOMPARE(parsed->posts.size(), 2);
        const DownloadedPost &b = parsed->posts.at(1);
        QCOMPARE(b.id, QStringLiteral("2"));
        QCOMPARE(b.file, QStringLiteral("2 (2).png"));
        QCOMPARE(b.md5, QStringLiteral("md5-2"));
        QCOMPARE(b.sha256, QStringLiteral("sha-2"));
        QCOMPARE(b.size, 99);
        QCOMPARE(b.width, 10.0);
        QCOMPARE(b.score, 3.0);
        QCOMPARE(b.mime, QStringLiteral("image/png"));
        QCOMPARE(b.tags, post("2", "x").tags);
        QCOMPARE(b.sidecars, QStringList({"2 (2).png.json"}));
        QVERIFY(!b.embedded);
        QVERIFY(!o.value("posts").toArray().first().toObject().contains("embedded"));
    }

    void embeddedRoundTrips()
    {
        DownloadedPost p = post("1", "1.png");
        p.embedded = true;
        const QByteArray json = downloadManifestJson(manifest({p}));
        QVERIFY(QJsonDocument::fromJson(json).object().value("posts").toArray().first().toObject().value("embedded").toBool());
        const auto parsed = parseDownloadManifest(json);
        QVERIFY(parsed);
        QVERIFY(parsed->posts.first().embedded);
    }

    void rejects_data()
    {
        QTest::addColumn<QByteArray>("json");
        QTest::newRow("not json") << QByteArray("nope");
        QTest::newRow("format") << mutate([](QJsonObject &o) { o["format"] = "panbooru-archive-1"; });
        QTest::newRow("credentials") << mutate([](QJsonObject &o) { o["credentials"] = QJsonObject(); });
        QTest::newRow("sessions") << mutate([](QJsonObject &o) { o["sessions"] = QJsonArray(); });
        auto postChange = [](const std::function<void(QJsonObject &)> &f) {
            return mutate([f](QJsonObject &o) {
                QJsonArray posts = o["posts"].toArray();
                QJsonObject p = posts.first().toObject();
                f(p);
                posts[0] = p;
                o["posts"] = posts;
            });
        };
        QTest::newRow("dotdot") << postChange([](QJsonObject &p) { p["file"] = "../x.png"; });
        QTest::newRow("slash") << postChange([](QJsonObject &p) { p["file"] = "a/x.png"; });
        QTest::newRow("backslash") << postChange([](QJsonObject &p) { p["file"] = "a\\x.png"; });
        QTest::newRow("no id") << postChange([](QJsonObject &p) { p.remove("id"); });
        QTest::newRow("no file") << postChange([](QJsonObject &p) { p.remove("file"); });
    }
    void rejects()
    {
        QFETCH(QByteArray, json);
        QString error;
        QVERIFY(!parseDownloadManifest(json, &error));
        QVERIFY(!error.isEmpty());
    }

    // A download of another booru: its posts name it and link to its post pages; the same number
    // on two boorus is two posts.
    void postsOfAnotherBooru()
    {
        DownloadedPost other = post("1", "1.png");
        other.source = QStringLiteral("safebooru.org");
        DownloadManifest m = manifest({other});
        m.search.insert("booru", "safebooru.org");
        const QByteArray json = downloadManifestJson(m);
        const QJsonObject first =
            QJsonDocument::fromJson(json).object().value("posts").toArray().first().toObject();
        QCOMPARE(first.value("source").toString(), QStringLiteral("safebooru.org"));
        QCOMPARE(first.value("page").toString(),
                 QStringLiteral("https://safebooru.org/index.php?page=post&s=view&id=1"));
        const auto parsed = parseDownloadManifest(json);
        QVERIFY(parsed);
        QCOMPARE(parsed->posts.first().source, QStringLiteral("safebooru.org"));
        QCOMPARE(parsed->search.value("booru").toString(), QStringLiteral("safebooru.org"));
        const DownloadManifest merged = mergeManifests(manifest({post("1", "g1.png")}), *parsed);
        QCOMPARE(merged.posts.size(), 2);
        QCOMPARE(merged.posts.at(0).source, QStringLiteral("gelbooru"));
        QCOMPARE(merged.posts.at(1).source, QStringLiteral("safebooru.org"));
    }

    void mergeKeepsOlderPosts()
    {
        DownloadManifest older = manifest({post("1", "1.png"), post("2", "2.png")});
        older.name = QStringLiteral("old");
        DownloadManifest newer = manifest({post("2", "2-new.png"), post("3", "3.png")});
        const DownloadManifest merged = mergeManifests(older, newer);
        QCOMPARE(merged.name, QStringLiteral("blue_sky"));
        QStringList files;
        for (const DownloadedPost &p : merged.posts)
            files << p.file;
        QCOMPARE(files, QStringList({"1.png", "2-new.png", "3.png"}));
    }
};

QTEST_MAIN(TstDownloadManifest)
#include "tst_downloadmanifest.moc"
