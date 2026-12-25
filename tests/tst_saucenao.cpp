// Image lookup: what is made of a file or picture before it may leave, the form that is sent and
// how SauceNAO's replies are read (tests/fixtures/saucenao; the two limit replies are from its
// documentation, the others were recorded and stripped of account data).

#include "backend/lookup/lookupimage.h"
#include "backend/lookup/saucenaoclient.h"
#include "backend/net/gelboorufetcher.h"
#include "backendtestutil.h"
#include "fakehttpserver.h"

#include <QBuffer>
#include <QColorSpace>
#include <QImageReader>
#include <QImageWriter>
#include <QtTest>

using namespace panbooru::backend;
using Outcome = SauceNaoReply::Outcome;
using Kind = LookupImage::Kind;

namespace
{
const std::atomic_bool kNever{false};

QByteArray fixture(const QString &name)
{
    QFile f(QStringLiteral(VECTORS_DIR "/../fixtures/saucenao/%1.json").arg(name));
    if (!f.open(QIODevice::ReadOnly))
        qFatal("no fixture %s", qPrintable(name));
    return f.readAll();
}

QImage twoTone(QSize size)
{
    QImage image(size, QImage::Format_RGB32);
    image.fill(Qt::red);
    for (int y = 0; y < size.height(); ++y)
        for (int x = size.width() / 2; x < size.width(); ++x)
            image.setPixel(x, y, qRgb(0, 0, 255));
    return image;
}

QByteArray encoded(const QImage &image, const char *format)
{
    QByteArray out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, format))
        qFatal("encode failed");
    return out;
}
} // namespace

class TstSauceNao : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

    QString file(const QString &name, const QByteArray &bytes)
    {
        const QString path = m_dir.filePath(name);
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size())
            qFatal("cannot write");
        return path;
    }

private slots:
    void aFileIsHashedAndDecoded()
    {
        const QByteArray png = encoded(twoTone({40, 20}), "png");
        const LookupImage got = prepareLookupFile(file("a.png", png), kNever);
        QCOMPARE(got.kind, Kind::Image);
        QVERIFY(!got.tooLarge);
        QCOMPARE(got.md5, QCryptographicHash::hash(png, QCryptographicHash::Md5).toHex());
        QCOMPARE(got.picture.size(), QSize(40, 20));
        // The name says nothing about the content.
        QCOMPARE(prepareLookupFile(file("b.txt", png), kNever).kind, Kind::Image);
        QCOMPARE(prepareLookupFile(file("c.mp4", png), kNever).kind, Kind::Image);
    }

    void whatIsNoImageIsUnreadable()
    {
        const auto kind = [&](const QString &path) {
            const LookupImage got = prepareLookupFile(path, kNever);
            return got.md5.isEmpty() && got.picture.isNull() ? got.kind : Kind::Image;
        };
        QCOMPARE(kind(m_dir.path()), Kind::Unreadable);
        QCOMPARE(kind(m_dir.filePath("missing.png")), Kind::Unreadable);
        QCOMPARE(kind(file("empty.png", {})), Kind::Unreadable);
        QCOMPARE(kind(file("text.png", "just some words\n")), Kind::Unreadable);
        QCOMPARE(kind(file("broken.png", "\x89PNG\r\n\x1a\nxxxxxxxxxxxxxxxx")), Kind::Unreadable);
        QCOMPARE(kind(file("doc.pdf", "%PDF-1.4\n%abc\n")), Kind::Unreadable);
    }

    void aVideoHasOnlyItsHash()
    {
        const QByteArray mp4 = QByteArray("\0\0\0\x18" "ftypmp42\0\0\0\0mp42isom", 24) + "data";
        const LookupImage got = prepareLookupFile(file("noname", mp4), kNever);
        QCOMPARE(got.kind, Kind::Video);
        QCOMPARE(got.md5, QCryptographicHash::hash(mp4, QCryptographicHash::Md5).toHex());
        QVERIFY(got.picture.isNull());
    }

    void aGifGivesItsFirstFrame()
    {
        // Two 1x1 frames: red, then blue.
        const QByteArray gif = QByteArray::fromHex(
            "47494638396101000100910000ff00000000ffffffff000000"
            "21f90400010000002c000000000100010000020244010021f9"
            "0400010000002c00000000010001000002024c01003b");
        const LookupImage got = prepareLookupFile(file("a.gif", gif), kNever);
        QCOMPARE(got.kind, Kind::Image);
        QCOMPARE(got.picture.pixelColor(0, 0), QColor(Qt::red));
    }

    void overTheLimitsOnlyTheHashIsKnown()
    {
        // 17 million pixels; Qt writes such a one-colour PNG small.
        QImage big(4200, 4100, QImage::Format_Grayscale8);
        big.fill(0);
        const LookupImage got = prepareLookupFile(file("big.png", encoded(big, "png")), kNever);
        QCOMPARE(got.kind, Kind::Image);
        QVERIFY(got.tooLarge);
        QCOMPARE(got.md5.size(), 32);
        QVERIFY(got.picture.isNull());
        // A JPEG of that size is decoded small.
        const LookupImage jpeg = prepareLookupFile(file("big.jpg", encoded(big, "jpg")), kNever);
        QVERIFY(!jpeg.tooLarge);
        QCOMPARE(jpeg.picture.width(), kLookupSide);
    }

    void cancelledItStops()
    {
        const std::atomic_bool cancelled{true};
        const QString path = file("x.png", encoded(twoTone({4, 4}), "png"));
        QVERIFY(prepareLookupFile(path, cancelled).md5.isEmpty());
    }

    void nothingButPixelsIsSent()
    {
        QImage image = twoTone({3000, 1500}).convertToFormat(QImage::Format_ARGB32);
        image.setText("Comment", "secret-text");
        image.setText("Author", "secret-text");
        image.setColorSpace(QColorSpace::AdobeRgb);
        image.setDotsPerMeterX(12345);
        const QByteArray jpeg = lookupJpeg(lookupPicture(image));
        QImage back = QImage::fromData(jpeg, "jpg");
        QCOMPARE(back.size(), QSize(kLookupSide, kLookupSide / 2));
        QVERIFY(back.textKeys().isEmpty());
        QVERIFY(back.dotsPerMeterX() != 12345);
        QVERIFY(!jpeg.contains("secret-text"));
        // The segments: no APP1..APP15 (EXIF, ICC, XMP) and no comment.
        qsizetype at = 2;
        while (at + 4 <= jpeg.size() && quint8(jpeg[at]) == 0xff && quint8(jpeg[at + 1]) != 0xda) {
            const quint8 marker = quint8(jpeg[at + 1]);
            QVERIFY2(!(marker >= 0xe1 && marker <= 0xef) && marker != 0xfe,
                     qPrintable(QString::number(marker, 16)));
            at += 2 + (quint8(jpeg[at + 2]) << 8 | quint8(jpeg[at + 3]));
        }
        QVERIFY(at > 2);
    }

    void neverUpscaledNorEmpty()
    {
        QCOMPARE(lookupPicture(twoTone({10, 6})).size(), QSize(10, 6));
        QCOMPARE(lookupPicture(twoTone({1, 5000})).size(), QSize(1, kLookupSide));
        QVERIFY(lookupPicture({}).isNull());
        QVERIFY(lookupJpeg({}).isEmpty());
    }

    void transparencyIsWhite()
    {
        QImage clear(8, 8, QImage::Format_ARGB32);
        clear.fill(Qt::transparent);
        QCOMPARE(lookupPicture(clear).pixelColor(4, 4), QColor(Qt::white));
    }

    void exifRotationIsApplied()
    {
        // Orientation 6 (turn right), spliced in after the start marker.
        QByteArray jpeg = encoded(twoTone({64, 32}), "jpg");
        const QByteArray exif = QByteArray::fromHex(
            "ffe100224578696600004d4d002a00000008000101120003000000010006000000000000");
        jpeg.insert(2, exif);
        const LookupImage got = prepareLookupFile(file("turned.jpg", jpeg), kNever);
        QCOMPARE(got.picture.size(), QSize(32, 64));
        QVERIFY(got.picture.pixelColor(16, 8).red() > 200);
        QVERIFY(got.picture.pixelColor(16, 56).blue() > 200);
        QVERIFY(!lookupJpeg(got.picture).contains("Exif"));
    }

    void repliesAreRead()
    {
        SauceNaoReply r = parseSauceNao(200, fixture("strong"));
        QCOMPARE(r.outcome, Outcome::Ok);
        QCOMPARE(r.matches.size(), 1); // the others are under its minimum of 46.17
        QCOMPARE(r.matches.first().postId, "12438576");
        QCOMPARE(r.matches.first().similarity, 92.41);
        QCOMPARE(r.dailyLeft, 87);

        r = parseSauceNao(200, fixture("crop"));
        QCOMPARE(r.matches.size(), 1);
        QCOMPARE(r.matches.first().similarity, 65.18);

        r = parseSauceNao(200, fixture("none"));
        QCOMPARE(r.outcome, Outcome::Ok);
        QVERIFY(r.matches.isEmpty());
        QCOMPARE(parseSauceNao(200, fixture("weak-wrong")).matches.size(), 3);

        QCOMPARE(parseSauceNao(403, fixture("key-refused")).outcome, Outcome::KeyRefused);

        r = parseSauceNao(429, fixture("short-limit"));
        QCOMPARE(r.outcome, Outcome::ShortLimit);
        QCOMPARE(r.waitMs, 30'000);
        r = parseSauceNao(429, fixture("daily-limit"));
        QCOMPARE(r.outcome, Outcome::DailyLimit);
        QCOMPARE(r.dailyLeft, 0);
        // The same told with a plain 200.
        QCOMPARE(parseSauceNao(200, fixture("short-limit")).outcome, Outcome::ShortLimit);
        QCOMPARE(parseSauceNao(200, fixture("daily-limit")).outcome, Outcome::DailyLimit);
    }

    void unreadableRepliesAreNoAnswer()
    {
        const QByteArray html = "<!DOCTYPE html><title>Just a moment...</title>";
        for (const int status : {200, 403, 429, 503})
            QCOMPARE(parseSauceNao(status, html).outcome, Outcome::Unreachable);
        QCOMPARE(parseSauceNao(0, {}).outcome, Outcome::Unreachable);
        QCOMPARE(parseSauceNao(200, fixture("strong").left(700)).outcome, Outcome::Unreachable);
        QCOMPARE(parseSauceNao(200, "[]").outcome, Outcome::Unreachable);
        QCOMPARE(parseSauceNao(200, "{}").outcome, Outcome::Unreachable);
        QCOMPARE(parseSauceNao(200, R"({"header":{"status":2},"results":[]})").outcome,
                 Outcome::Unreachable); // its index is down
        QCOMPARE(parseSauceNao(200, R"({"header":{"status":-3}})").outcome, Outcome::Unreachable);
        QCOMPARE(parseSauceNao(200, R"({"header":{"status":0},"results":[]})").outcome, Outcome::Ok);
    }

    void onlyGelbooruPostsAreTaken()
    {
        const auto ids = [](const QByteArray &results) {
            QStringList out;
            for (const auto &m : parseSauceNao(200, "{\"header\":{\"status\":0,\"minimum_similarity\":"
                                                    "\"40\"},\"results\":[" + results + "]}").matches)
                out << m.postId;
            return out;
        };
        const auto one = [](const QByteArray &similarity, const QByteArray &data) {
            return "{\"header\":{\"similarity\":" + similarity + "},\"data\":{" + data + "}}";
        };
        const QByteArray link = "\"ext_urls\":[\"https://danbooru.donmai.us/post/show/9\","
                                "\"https://gelbooru.com/index.php?page=post&s=view&id=77\"]";
        QCOMPARE(ids(one("\"50\"", link)), QStringList{"77"});
        QCOMPARE(ids(one("50", "\"gelbooru_id\":\"5\"")), QStringList{"5"});
        QCOMPARE(ids(one("50", "\"danbooru_id\":5")), QStringList());
        QCOMPARE(ids(one("50", "\"ext_urls\":[\"https://gelbooru.com.evil.example/index.php?page="
                               "post&s=view&id=7\"]")), QStringList());
        QCOMPARE(ids(one("50", "\"gelbooru_id\":-4")), QStringList());
        // Twice the same post, worse first; one under the minimum.
        QCOMPARE(ids(one("50", "\"gelbooru_id\":1") + "," + one("60", "\"gelbooru_id\":2") + "," +
                     one("70", "\"gelbooru_id\":1") + "," + one("39.9", "\"gelbooru_id\":3")),
                 QStringList({"1", "2"}));
    }

    void theForm()
    {
        const QByteArray form = SauceNaoClient::form("JPEG", "abc123", "B");
        const auto field = [](const QByteArray &name, const QByteArray &value) {
            return "--B\r\nContent-Disposition: form-data; name=\"" + name + "\"\r\n\r\n" + value +
                   "\r\n";
        };
        QCOMPARE(form, field("output_type", "2") + field("api_key", "abc123") +
                           field("dbmask", "16777216") + field("numres", "4") + field("hide", "0") +
                           "--B\r\nContent-Disposition: form-data; name=\"file\"; "
                           "filename=\"image.jpg\"\r\nContent-Type: image/jpeg\r\n\r\nJPEG\r\n"
                           "--B--\r\n");
        QVERIFY(SauceNaoClient::isKey("abc123"));
        for (const QString &bad : {QString(), QString("a b"), QString("a\r\nb"), QString(257, 'a'),
                                   QString::fromUtf8("ä")})
            QVERIFY(!SauceNaoClient::isKey(bad));
    }

    void overTheWire()
    {
        TestBackend tb;
        FakeResponse answer = FakeResponse::json(200, fixture("strong"));
        FakeHttpServer server([&](const FakeRequest &) { return answer; });
        auto *fetcher = qobject_cast<GelbooruFetcher *>(tb.backend->fetcher());
        fetcher->setTestHostOverride("saucenao.com", QUrl(server.baseUrl()));
        fetcher->setBackoff(60'000, 60'000);
        SauceNaoClient client(*tb.backend);
        const auto ask = [&] {
            SauceNaoReply reply;
            bool done = false;
            QObject context;
            client.search("JPEG", "k3y", &context, [&](const SauceNaoReply &r) {
                reply = r;
                done = true;
            });
            if (!QTest::qWaitFor([&] { return done; }, 10000))
                qFatal("no answer");
            return reply;
        };
        QCOMPARE(ask().matches.size(), 1);
        QCOMPARE(server.requests().size(), 1);
        QCOMPARE(server.requests().first().target, "/search.php"); // no key in the address
        QVERIFY(server.requests().first().body.contains("k3y"));

        // Used up: the second time the fetcher answers alone, and the answer is the same.
        answer = FakeResponse::json(429, fixture("daily-limit"));
        QCOMPARE(ask().outcome, Outcome::DailyLimit);
        QCOMPARE(ask().outcome, Outcome::DailyLimit);
        QCOMPARE(server.requests().size(), 2);
    }

    void aSearchCanBeStopped()
    {
        TestBackend tb;
        FakeHttpServer server([&](const FakeRequest &) {
            FakeResponse r = FakeResponse::json(200, fixture("strong"));
            r.hold = true;
            return r;
        });
        qobject_cast<GelbooruFetcher *>(tb.backend->fetcher())
            ->setTestHostOverride("saucenao.com", QUrl(server.baseUrl()));
        SauceNaoClient client(*tb.backend);
        int answers = 0;
        const auto stop = client.search("JPEG", "k3y", this, [&](const SauceNaoReply &) { ++answers; });
        QTRY_COMPARE(server.requests().size(), 1);
        stop();
        server.release();
        QTest::qWait(50);
        QCOMPARE(answers, 0);
        // A key that can't be one never leaves.
        client.search("JPEG", "a\r\nb", this, [&](const SauceNaoReply &r) {
            ++answers;
            QCOMPARE(r.outcome, Outcome::Unreachable);
        });
        QTRY_COMPARE(answers, 1);
        QCOMPARE(server.requests().size(), 1);
    }
};

QTEST_MAIN(TstSauceNao)
#include "tst_saucenao.moc"
