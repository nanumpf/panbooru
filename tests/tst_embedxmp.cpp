#include <QtTest>

#include "core/embedxmp.h"
#include "core/sidecars.h"

using namespace panbooru::core;

namespace
{
QByteArray be16(int n)
{
    return QByteArray(1, char((n >> 8) & 0xff)) + char(n & 0xff);
}

QByteArray segment(unsigned char marker, const QByteArray &payload)
{
    return QByteArray("\xff") + char(marker) + be16(int(payload.size()) + 2) + payload;
}

/// SOI, JFIF APP0, Exif APP1, a quantization table, SOS with scan data, EOI.
QByteArray jpeg(const QByteArray &extra = {})
{
    return QByteArray("\xff\xd8", 2) + segment(0xe0, QByteArray("JFIF\0\x01\x02\0\0\x01\0\x01\0\0", 14)) +
           segment(0xe1, QByteArray("Exif\0\0MM", 8)) + extra + segment(0xdb, QByteArray(65, '\x01')) +
           segment(0xda, QByteArray("\x01\x01\0\0?\0", 6)) + QByteArray("\x12\x34\xff\x00\x56", 5) +
           QByteArray("\xff\xd9", 2);
}

QByteArray be32(quint32 n)
{
    return be16(int(n >> 16)) + be16(int(n & 0xffff));
}

QByteArray chunk(const QByteArray &type, const QByteArray &data)
{
    // The CRC is not checked by the code under test except for chunks it writes.
    return be32(quint32(data.size())) + type + data + QByteArray(4, '\0');
}

QByteArray png(const QByteArray &extra = {})
{
    return QByteArray("\x89PNG\r\n\x1a\n", 8) + chunk("IHDR", QByteArray(13, '\x01')) + extra +
           chunk("IDAT", QByteArray("pixels")) + chunk("IEND", {});
}

DownloadedPost post()
{
    DownloadedPost p;
    p.id = QStringLiteral("10377120");
    p.md5 = QStringLiteral("0123456789abcdef0123456789abcdef");
    p.tags = {{QStringLiteral("artist"), {QStringLiteral("kantoku")}},
              {QStringLiteral("general"), {QStringLiteral("smile"), QStringLiteral("a&b<c")}}};
    p.file = QStringLiteral("10377120.jpg");
    return p;
}
} // namespace

// Tags embedded into downloaded JPEG and PNG files (docs/features/search-downloads.md).
class TstEmbedXmp : public QObject
{
    Q_OBJECT

private slots:
    void packetIsWrappedAndCarriesIdentifiers()
    {
        const QByteArray packet = xmpPacket(post());
        QVERIFY(packet.startsWith("<?xpacket begin="));
        QVERIFY(packet.trimmed().endsWith("<?xpacket end=\"w\"?>"));
        QVERIFY(!packet.contains("<?xml"));
        QVERIFY(packet.contains("md5:0123456789abcdef0123456789abcdef"));
        QVERIFY(packet.contains("gelbooru:10377120"));
        QVERIFY(packet.contains("a&amp;b&lt;c"));
        QVERIFY(sidecarXmp(post()).contains("md5:0123456789abcdef0123456789abcdef"));
    }

    void jpegGetsOneSegmentAfterJfifAndExif()
    {
        const QByteArray original = jpeg();
        const QByteArray packet = xmpPacket(post());
        const auto embedded = embedXmp(original, packet);
        QVERIFY(embedded);
        QCOMPARE(embedded->size(), original.size() + 4 + 29 + packet.size());
        const QByteArray seg = segment(0xe1, QByteArray("http://ns.adobe.com/xap/1.0/\0", 29) + packet);
        const qsizetype at = embedded->indexOf(seg);
        QVERIFY(at > 0);
        // After APP0 (2 + 16) and the Exif APP1 (2 + 10), right after SOI.
        QCOMPARE(at, 2 + 18 + 12);
        QCOMPARE(embedded->left(at), original.left(at));
        QCOMPARE(embedded->mid(at + seg.size()), original.mid(at));
    }

    void jpegStripRestoresTheOriginal()
    {
        const QByteArray original = jpeg();
        const auto embedded = embedXmp(original, xmpPacket(post()));
        QVERIFY(embedded);
        QCOMPARE(stripXmp(*embedded), std::optional<QByteArray>(original));
        QVERIFY(!stripXmp(original));
    }

    void jpegWithXmpIsLeftAlone()
    {
        const QByteArray withXmp =
            jpeg(segment(0xe1, QByteArray("http://ns.adobe.com/xap/1.0/\0<x/>", 33)));
        QVERIFY(!embedXmp(withXmp, xmpPacket(post())));
    }

    void jpegPacketTooLargeIsRefused()
    {
        QVERIFY(!embedXmp(jpeg(), QByteArray(65535 - 2 - 29 + 1, 'x')));
        QVERIFY(embedXmp(jpeg(), QByteArray(65535 - 2 - 29, 'x')));
    }

    void pngGetsAnItxtChunkAfterIhdr()
    {
        const QByteArray original = png();
        const QByteArray packet = xmpPacket(post());
        const auto embedded = embedXmp(original, packet);
        QVERIFY(embedded);
        const qsizetype at = 8 + 12 + 13;
        QCOMPARE(embedded->left(at), original.left(at));
        const QByteArray data = QByteArray("XML:com.adobe.xmp\0\0\0\0\0", 22) + packet;
        QCOMPARE(embedded->mid(at, 4), be32(quint32(data.size())));
        QCOMPARE(embedded->mid(at + 4, 4), QByteArray("iTXt"));
        QCOMPARE(embedded->mid(at + 8, data.size()), data);
        // CRC-32 over type and data, as zlib computes it.
        QCOMPARE(embedded->mid(at + 8 + data.size(), 4), be32(crc32(QByteArray("iTXt") + data)));
        QCOMPARE(embedded->mid(at + 12 + data.size()), original.mid(at));
    }

    void crcMatchesKnownValues()
    {
        QCOMPARE(crc32(QByteArray("IEND")), 0xae426082u);
        QCOMPARE(crc32(QByteArray("123456789")), 0xcbf43926u);
    }

    void pngStripRestoresTheOriginal()
    {
        const QByteArray original = png();
        const auto embedded = embedXmp(original, xmpPacket(post()));
        QVERIFY(embedded);
        QCOMPARE(stripXmp(*embedded), std::optional<QByteArray>(original));
        QVERIFY(!stripXmp(original));
    }

    void pngWithXmpIsLeftAlone()
    {
        const QByteArray withXmp = png(chunk("iTXt", QByteArray("XML:com.adobe.xmp\0\0\0\0\0<x/>", 26)));
        QVERIFY(!embedXmp(withXmp, xmpPacket(post())));
    }

    void otherAndBrokenFilesAreRefused()
    {
        const QByteArray packet = xmpPacket(post());
        QVERIFY(!embedXmp(QByteArray("GIF89a......"), packet));
        QVERIFY(!embedXmp(QByteArray("bytes-1001"), packet));
        QVERIFY(!embedXmp(QByteArray(), packet));
        QVERIFY(!embedXmp(jpeg().left(25), packet));         // cut inside a segment
        QVERIFY(!embedXmp(png().left(30), packet));          // cut inside IHDR
        QVERIFY(!embedXmp(QByteArray("\xff\xd8\x00\x00", 4), packet)); // no marker
        QVERIFY(!stripXmp(QByteArray("bytes-1001")));
    }
};

QTEST_MAIN(TstEmbedXmp)
#include "tst_embedxmp.moc"
