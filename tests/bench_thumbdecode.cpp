// Thumbnail decode cost by derivative format (docs/NATIVE-PLAN.md decision N7). Not part of the
// default ctest run (label "bench"):
//
//   ctest --preset bench -R thumbdecode     (or ./build/dev/tests/bench_thumbdecode)
//
// Encodes photo-like 320 px thumbnails as WebP q75 (today's thumb recipe) and JPEG q85, then
// decodes them the way MediaImageProvider does (QImageReader, auto-transform, scaled size) and
// prints the per-image decode time and the average file size.

#include <QBuffer>
#include <QElapsedTimer>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>
#include <QRandomGenerator>
#include <QtTest>

namespace
{
constexpr int kImages = 1000;

/// A 320 px image with gradients, shapes and grain, so the encoders see photo-like detail.
QImage photoLike(int seed)
{
    QRandomGenerator rng(quint32(seed) + 1);
    const QSize size = seed % 3 == 0 ? QSize(320, 240) : (seed % 3 == 1 ? QSize(240, 320) : QSize(320, 180));
    QImage image(size, QImage::Format_RGB32);
    QPainter p(&image);
    QLinearGradient g(0, 0, size.width(), size.height());
    g.setColorAt(0, QColor::fromHsv(rng.bounded(360), 120, 220));
    g.setColorAt(1, QColor::fromHsv(rng.bounded(360), 200, 80));
    p.fillRect(image.rect(), g);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < 12; ++i) {
        p.setBrush(QColor::fromHsv(rng.bounded(360), rng.bounded(256), rng.bounded(256), 160));
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(rng.bounded(size.width()), rng.bounded(size.height())),
                      10 + rng.bounded(60), 10 + rng.bounded(60));
    }
    p.end();
    for (int y = 0; y < image.height(); ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const int n = int(rng.bounded(17)) - 8;
            const QRgb c = line[x];
            line[x] = qRgb(qBound(0, qRed(c) + n, 255), qBound(0, qGreen(c) + n, 255),
                           qBound(0, qBlue(c) + n, 255));
        }
    }
    return image;
}

QByteArray encode(const QImage &image, const char *format, int quality)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, format);
    writer.setQuality(quality);
    if (!writer.write(image))
        qFatal("encode %s failed: %s", format, qPrintable(writer.errorString()));
    return bytes;
}

/// Decodes like MediaResponse::decode: tiles ask for about their own size, here 75 % of the thumb.
double decodeMs(const QList<QByteArray> &files)
{
    QElapsedTimer t;
    t.start();
    for (const QByteArray &bytes : files) {
        QBuffer buffer;
        buffer.setData(bytes);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer);
        reader.setAutoTransform(true);
        const QSize size = reader.size();
        reader.setScaledSize(size * 3 / 4);
        if (reader.read().isNull())
            qFatal("decode failed: %s", qPrintable(reader.errorString()));
    }
    return t.nsecsElapsed() / 1e6 / files.size();
}
} // namespace

class BenchThumbDecode : public QObject
{
    Q_OBJECT
private slots:
    void webpVersusJpeg()
    {
        if (!QImageWriter::supportedImageFormats().contains("webp"))
            QSKIP("No WebP writer in this Qt");
        QList<QByteArray> webp, jpeg;
        qint64 webpBytes = 0, jpegBytes = 0;
        for (int i = 0; i < kImages; ++i) {
            const QImage image = photoLike(i);
            webp.append(encode(image, "webp", 75));
            jpeg.append(encode(image, "jpg", 85));
            webpBytes += webp.last().size();
            jpegBytes += jpeg.last().size();
        }
        decodeMs(webp); // warm up both decoders
        decodeMs(jpeg);
        const double w = decodeMs(webp);
        const double j = decodeMs(jpeg);
        qInfo().noquote() << QStringLiteral("thumb decode, WebP q75 : %1 ms  %2 KB avg")
                                 .arg(w, 7, 'f', 3).arg(webpBytes / 1024.0 / kImages, 6, 'f', 1);
        qInfo().noquote() << QStringLiteral("thumb decode, JPEG q85 : %1 ms  %2 KB avg")
                                 .arg(j, 7, 'f', 3).arg(jpegBytes / 1024.0 / kImages, 6, 'f', 1);
        qInfo().noquote() << QStringLiteral("JPEG saves %1 % per decode").arg((1 - j / w) * 100, 0, 'f', 0);
    }
};

QTEST_GUILESS_MAIN(BenchThumbDecode)
#include "bench_thumbdecode.moc"
