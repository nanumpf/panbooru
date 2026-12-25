// "Find on Gelbooru" on the app side: what of a drop or the clipboard counts, which posts offer
// it, what each outcome says, and that nothing private reaches QML.

#include "backend/lookup/imagelookupservice.h"
#include "backend/net/gelboorufetcher.h"
#include "backendtestutil.h"
#include "fakehttpserver.h"
#include "imagelookupcontroller.h"
#include "lookupimageprovider.h"
#include "lookupinput.h"

#include <QBuffer>
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QSignalSpy>
#include <QtTest>

using namespace panbooru::backend;
using panbooru::app::LookupInput;
using Kind = LookupInput::Kind;

namespace
{
QImage red()
{
    QImage image(30, 20, QImage::Format_RGB32);
    image.fill(Qt::red);
    return image;
}
const QString kKey = QStringLiteral("sauce-key-0123456789");
} // namespace

class TstImageLookupController : public QObject
{
    Q_OBJECT
private slots:
    void whatCounts()
    {
        const auto of = [](const QStringList &urls, bool image = false, const QString &text = {}) {
            QMimeData data;
            QList<QUrl> list;
            for (const QString &u : urls)
                list << QUrl(u);
            if (!urls.isEmpty())
                data.setUrls(list);
            if (image)
                data.setImageData(red());
            if (!text.isEmpty())
                data.setText(text);
            return LookupInput::of(&data);
        };
        QCOMPARE(of({"file:///a/b%20c.PNG"}).kind, Kind::File);
        QCOMPARE(of({"file:///a/b%20c.PNG"}).path, "/a/b c.PNG");
        QCOMPARE(of({"file:///a/clip.webm"}).kind, Kind::File);
        QCOMPARE(of({"file:///a/download"}).kind, Kind::File); // looked into later
        QCOMPARE(of({"file:///a/x.pdf", "file:///a/2.jpg", "file:///a/3.jpg"}).path, "/a/2.jpg");
        QCOMPARE(of({}, true).kind, Kind::Image);
        QCOMPARE(of({"https://example.com/a.png"}, true).kind, Kind::Image);
        // A file next to its icon.
        QCOMPARE(of({"file:///a/1.jpg"}, true).kind, Kind::File);
        QCOMPARE(of({"file:///a/x.pdf"}, true).kind, Kind::None);
        QCOMPARE(of({}, true, "https://example.com/a.png").kind, Kind::Image);
        // Copied words and table cells come with a picture of themselves.
        QCOMPARE(of({}, true, "Name\tAmount").kind, Kind::None);
        QCOMPARE(of({}, true, "see https://example.com/a.png").kind, Kind::None);
        // Not these.
        QCOMPARE(of({"https://gelbooru.com/index.php?page=post&s=view&id=1"}).kind, Kind::None);
        QCOMPARE(of({"https://example.com/a.png"}).kind, Kind::None);
        QCOMPARE(of({"file:///a/folder/"}).kind, Kind::None);
        QCOMPARE(of({"file:///a/x.pdf"}).kind, Kind::None);
        QCOMPARE(of({}, false, "words").kind, Kind::None);
        QCOMPARE(of({}).kind, Kind::None);
        QCOMPARE(LookupInput::of(nullptr).kind, Kind::None);
        // A tile dragged in the app carries its original file.
        QMimeData tile;
        tile.setData("application/x-panbooru-posts", "{}");
        tile.setUrls({QUrl("file:///a/1.jpg")});
        QCOMPARE(LookupInput::of(&tile).kind, Kind::None);
    }

    void whichPostsOfferIt()
    {
        TestBackend tb;
        ImageLookupController c(tb.backend.get());
        QVERIFY(!c.offers({{"id", "123"}}));
        QVERIFY(c.offers({{"id", "rule34.xxx:123"}}));
        QVERIFY(!c.offers({}));
        // Saved items: the key is `remoteId`.
        QVERIFY(!c.offers({{"id", "0a1b-item"}, {"remoteId", "123"}}));
        QVERIFY(c.offers({{"id", "0a1b-item"}, {"remoteId", "tbib.org:5"}}));
        // A merged tile that acts on Gelbooru's copy, or has one.
        QVERIFY(!c.offers({{"id", "tbib.org:5"}, {"actId", "7"}}));
        const QVariantMap other{{"id", "tbib.org:5"}, {"booru", "tbib.org"}};
        QVERIFY(!c.offers({{"id", "tbib.org:5"},
                           {"copies", QVariantList{other, QVariantMap{{"id", "7"}}}}}));
        QVERIFY(c.offers({{"id", "tbib.org:5"},
                          {"copies", QVariantList{other, QVariantMap{{"id", "rule34.xxx:7"}}}}}));
        // Asking for one that doesn't offer it does nothing.
        c.findPost({{"id", "123"}, {"md5", QString(32, 'a')}});
        QVERIFY(!c.isOpen());
    }

    void outcomes()
    {
        TestBackend tb;
        FakeResponse sauce;
        int gelbooruStatus = 200;
        FakeHttpServer gelbooru([&](const FakeRequest &) {
            return FakeResponse::json(gelbooruStatus, R"({"@attributes":{"count":0}})");
        });
        FakeHttpServer saucenao([&](const FakeRequest &) { return sauce; });
        auto *f = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        f->setTestHostOverride("gelbooru.com", QUrl(gelbooru.baseUrl()));
        f->setTestHostOverride("saucenao.com", QUrl(saucenao.baseUrl()));
        f->setBackoff(1, 1);
        LookupImageProvider provider(tb.backend.get());
        ImageLookupController c(tb.backend.get());
        QTemporaryDir dir;
        const QString path = dir.filePath("private-name.png");
        QVERIFY(red().save(path));
        QMimeData file;
        file.setUrls({QUrl::fromLocalFile(path)});
        QMimeData image;
        image.setImageData(red());
        const auto run = [&](const QMimeData &data) {
            QTest::qWait(5);
            if (!c.lookUp(&data))
                qFatal("not taken");
            if (!c.isOpen() || !c.busy())
                qFatal("the window is not open at once");
            if (!QTest::qWaitFor([&] { return !c.busy(); }))
                qFatal("no end");
            return QStringList{c.message(), c.detail(), c.action(), c.error() ? "error" : ""};
        };

        QCOMPARE(run(file), (QStringList{"This exact file isn't on Gelbooru.",
                                         "To search by image, add a SauceNAO key.", "settings", ""}));
        QCOMPARE(run(image),
                 (QStringList{"To search by image, add a SauceNAO key.", "", "settings", ""}));

        // A safe workspace doesn't say whether Gelbooru has the file.
        tb.backend->setSafeMode(true);
        QCOMPARE(run(file), (QStringList{"No match found.", "To search by image, add a SauceNAO key.",
                                         "settings", ""}));
        tb.backend->setSafeMode(false);

        QSignalSpy stored(&c, &ImageLookupController::keyStored);
        QSignalSpy keyFailed(&c, &ImageLookupController::keyFailed);
        c.saveKey("not a key");
        QTRY_COMPARE(keyFailed.size(), 1);
        c.saveKey(kKey);
        QTRY_COMPARE(stored.size(), 1);
        QVERIFY(c.keySaved());

        sauce = FakeResponse::json(200, R"({"header":{"status":0,"long_remaining":61},"results":[]})");
        QCOMPARE(run(image), (QStringList{"No match found.", "", "", ""}));
        QCOMPARE(c.searchesLeft(), 61);

        // The picture, for as long as the lookup is shown.
        QVERIFY(c.picture().startsWith("image://lookup/"));
        const QString id = c.picture().section('/', -1);
        QCOMPARE(provider.requestImage(id, nullptr, {}).size(), QSize(30, 20));
        QVERIFY(provider.requestImage("1", nullptr, {}).isNull());

        // Nothing private in anything QML can read.
        const QMetaObject *meta = c.metaObject();
        for (int i = 0; i < meta->propertyCount(); ++i) {
            const QString value =
                QJsonDocument::fromVariant(QVariantList{meta->property(i).read(&c)}).toJson();
            for (const QString &secret : {kKey, QString("private-name"), QString("http")})
                QVERIFY2(!value.contains(secret), meta->property(i).name());
        }
        c.close();
        QVERIFY(!c.isOpen());
        QVERIFY(provider.requestImage(id, nullptr, {}).isNull());

        sauce = FakeResponse::json(403, R"({"header":{"status":-1,"message":"no"}})");
        QCOMPARE(run(image), (QStringList{"SauceNAO refused the key.", "", "settings", "error"}));
        sauce = FakeResponse::json(
            429, R"({"header":{"status":-2,"message":"Daily Search Limit Exceeded"}})");
        QCOMPARE(run(image),
                 (QStringList{"SauceNAO's search limit is used up.", "Try again tomorrow.", "", ""}));
        sauce = FakeResponse::json(429, R"({"header":{"status":-2,"message":"Search Rate Too High"}})");
        QCOMPARE(run(image),
                 (QStringList{"SauceNAO's search limit is used up.", "Try again in 30 s.", "", ""}));
        sauce = FakeResponse::json(503, "");
        QCOMPARE(run(image), (QStringList{"SauceNAO can't be reached.", "", "retry", "error"}));
        gelbooruStatus = 503;
        QCOMPARE(run(file), (QStringList{"Gelbooru is rate limiting requests. Try again shortly.", "",
                                         "retry", "error"}));
        gelbooru.close();
        QCOMPARE(run(file), (QStringList{"Gelbooru can't be reached.", "", "retry", "error"}));

        QFile text(dir.filePath("words.png"));
        QVERIFY(text.open(QIODevice::WriteOnly));
        text.write("words");
        text.close();
        QMimeData words;
        words.setUrls({QUrl::fromLocalFile(text.fileName())});
        QCOMPARE(run(words),
                 (QStringList{"This file can't be read as an image.", "", "", "error"}));
        QVERIFY(c.picture().isEmpty());
    }

    void theClipboard()
    {
        TestBackend tb;
        ImageLookupController c(tb.backend.get());
        QGuiApplication::clipboard()->setText("https://gelbooru.com/");
        QVERIFY(!c.paste());
        QVERIFY(!c.isOpen());
        QGuiApplication::clipboard()->setImage(red());
        QVERIFY(c.paste());
        QVERIFY(c.isOpen());
        c.close();
        QGuiApplication::clipboard()->clear();
    }
};

QTEST_MAIN(TstImageLookupController)
#include "tst_imagelookupcontroller.moc"
