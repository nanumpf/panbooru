#include "derivativerender.h"

#include <QBuffer>
#include <QImageIOHandler>
#include <QImageReader>
#include <QImageWriter>
#include <QtMath>
#include <algorithm>
#include <vector>

namespace panbooru::backend
{

QString recipeName(Recipe recipe)
{
    switch (recipe) {
    case Recipe::Thumb:
        return QStringLiteral("thumb-v1");
    case Recipe::Display:
        return QStringLiteral("display-v1");
    case Recipe::Backdrop:
        return QStringLiteral("backdrop-v1");
    case Recipe::None:
        break;
    }
    return {};
}

Recipe recipeFromQuery(const QString &value)
{
    if (value == QLatin1String("thumb"))
        return Recipe::Thumb;
    if (value == QLatin1String("display") || value == QLatin1String("sample"))
        return Recipe::Display;
    if (value == QLatin1String("backdrop"))
        return Recipe::Backdrop;
    return Recipe::None;
}

QSize recipeBounds(Recipe recipe)
{
    switch (recipe) {
    case Recipe::Thumb:
        return {320, 320};
    case Recipe::Display:
        return {1920, 1080};
    case Recipe::Backdrop:
        return {48, 48};
    case Recipe::None:
        break;
    }
    return {};
}

bool webpWritable()
{
    static const bool writable = QImageWriter::supportedImageFormats().contains("webp");
    return writable;
}

bool isAnimatedPng(const QByteArray &head)
{
    static const QByteArray signature("\x89PNG\r\n\x1a\n", 8);
    if (!head.startsWith(signature))
        return false;
    // Walk the chunks: acTL must come before the first IDAT.
    qsizetype pos = 8;
    while (pos + 8 <= head.size()) {
        const quint32 length = (quint8(head[pos]) << 24) | (quint8(head[pos + 1]) << 16) |
                               (quint8(head[pos + 2]) << 8) | quint8(head[pos + 3]);
        const QByteArray type = head.mid(pos + 4, 4);
        if (type == "acTL")
            return true;
        if (type == "IDAT" || type == "IEND")
            return false;
        pos += 12 + qsizetype(length);
    }
    return false;
}

void blurImage(QImage &image, double sigma)
{
    if (image.isNull() || sigma <= 0)
        return;
    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int radius = std::max(1, int(std::ceil(sigma * 3)));
    std::vector<float> kernel(size_t(radius) * 2 + 1);
    float sum = 0;
    for (int i = -radius; i <= radius; ++i) {
        const float v = float(std::exp(-(i * i) / (2 * sigma * sigma)));
        kernel[size_t(i + radius)] = v;
        sum += v;
    }
    for (float &v : kernel)
        v /= sum;
    const int w = image.width();
    const int h = image.height();
    std::vector<float> tmp(size_t(w) * h * 4);
    // Horizontal pass into tmp, vertical pass back into the image; edges clamp.
    for (int y = 0; y < h; ++y) {
        const QRgb *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            float c[4] = {0, 0, 0, 0};
            for (int k = -radius; k <= radius; ++k) {
                const QRgb p = row[std::clamp(x + k, 0, w - 1)];
                const float f = kernel[size_t(k + radius)];
                c[0] += qAlpha(p) * f;
                c[1] += qRed(p) * f;
                c[2] += qGreen(p) * f;
                c[3] += qBlue(p) * f;
            }
            float *out = &tmp[(size_t(y) * w + x) * 4];
            out[0] = c[0];
            out[1] = c[1];
            out[2] = c[2];
            out[3] = c[3];
        }
    }
    for (int y = 0; y < h; ++y) {
        QRgb *row = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < w; ++x) {
            float c[4] = {0, 0, 0, 0};
            for (int k = -radius; k <= radius; ++k) {
                const float *in = &tmp[(size_t(std::clamp(y + k, 0, h - 1)) * w + x) * 4];
                const float f = kernel[size_t(k + radius)];
                for (int i = 0; i < 4; ++i)
                    c[i] += in[i] * f;
            }
            const int a = std::clamp(int(c[0] + 0.5f), 0, 255);
            row[x] = qRgba(std::min(int(c[1] + 0.5f), a), std::min(int(c[2] + 0.5f), a),
                           std::min(int(c[3] + 0.5f), a), a);
        }
    }
}

namespace
{
RenderResult failure(const QString &code, const QString &message)
{
    RenderResult r;
    r.errorCode = code;
    r.error = message;
    return r;
}

QSize fitInside(QSize size, QSize bound)
{
    if (size.width() <= bound.width() && size.height() <= bound.height())
        return size; // never upscale
    const double scale = std::min(double(bound.width()) / size.width(),
                                  double(bound.height()) / size.height());
    return {std::max(1, int(std::lround(size.width() * scale))),
            std::max(1, int(std::lround(size.height() * scale)))};
}
} // namespace

RenderResult renderDerivative(QIODevice *source, qint64 sourceBytes, Recipe recipe)
{
    if (recipe == Recipe::None)
        return failure(QStringLiteral("UNSUPPORTED"), QStringLiteral("No recipe"));
    if (sourceBytes > kMaxSourceBytes)
        return failure(QStringLiteral("TOO_LARGE"), QStringLiteral("Source file is too large"));

    const bool apng = isAnimatedPng(source->peek(65536));
    QImageReader reader(source);
    reader.setAutoTransform(true);
    reader.setAllocationLimit(0); // pixel count is checked below, against our own limit
    const QSize size = reader.size();
    const qint64 sourcePixels = size.isValid() ? qint64(size.width()) * size.height() : 0;
    // A JPEG bigger than the recipe is decoded scaled down by libjpeg, never at full size.
    const bool scaledJpeg = reader.format() == "jpeg" &&
                            (size.width() > recipeBounds(recipe).width() ||
                             size.height() > recipeBounds(recipe).height());
    if (sourcePixels > (scaledJpeg ? kMaxScaledJpegPixels : kMaxSourcePixels))
        return failure(QStringLiteral("TOO_LARGE"), QStringLiteral("Image has too many pixels"));
    if (!size.isValid() && reader.canRead() == false)
        return failure(QStringLiteral("DECODE_FAILED"), QStringLiteral("Not a readable image"));

    const bool animated = apng || reader.imageCount() > 1;
    if (size.isValid()) {
        // `size()` is the stored size; EXIF rotation by 90 degrees swaps the output axes.
        const auto transform = reader.transformation();
        const bool quarter = transform.testFlag(QImageIOHandler::TransformationRotate90);
        const QSize oriented = quarter ? size.transposed() : size;
        const QSize target = fitInside(oriented, recipeBounds(recipe));
        if (target != oriented)
            reader.setScaledSize(quarter ? target.transposed() : target);
    }
    QImage image = reader.read();
    if (image.isNull())
        return failure(QStringLiteral("DECODE_FAILED"),
                       QStringLiteral("Decode failed: %1").arg(reader.errorString()));
    if (qint64(image.width()) * image.height() > kMaxSourcePixels)
        return failure(QStringLiteral("TOO_LARGE"), QStringLiteral("Image has too many pixels"));
    // Formats without scaled decoding come back full size; fit them now (smooth).
    const QSize fitted = fitInside(image.size(), recipeBounds(recipe));
    if (fitted != image.size())
        image = image.scaled(fitted, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    if (recipe == Recipe::Backdrop)
        blurImage(image, 6.0);

    const bool alpha = image.hasAlphaChannel();
    RenderResult out;
    QByteArray format;
    // Opaque thumbs are JPEG: the gallery decodes them in bulk, and JPEG decodes about twice as
    // fast as WebP at this size (tests/bench_thumbdecode.cpp) for about twice the bytes.
    const bool jpegThumb = recipe == Recipe::Thumb && !alpha;
    if (jpegThumb) {
        format = "jpg";
        out.format = QStringLiteral("jpg");
    } else if (webpWritable()) {
        format = "webp";
        out.format = QStringLiteral("webp");
    } else if (alpha) {
        format = "png";
        out.format = QStringLiteral("png");
    } else {
        format = "jpg";
        out.format = QStringLiteral("jpg");
    }
    QBuffer buffer(&out.bytes);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, format);
    writer.setQuality(recipe == Recipe::Backdrop ? 40 : (jpegThumb ? 85 : 75));
    const QImage toWrite = (format == "jpg" && alpha) ? image.convertToFormat(QImage::Format_RGB32)
                                                      : image;
    if (!writer.write(toWrite))
        return failure(QStringLiteral("ENCODE_FAILED"),
                       QStringLiteral("Encode failed: %1").arg(writer.errorString()));
    out.ok = true;
    out.width = image.width();
    out.height = image.height();
    if (animated)
        out.label = QStringLiteral("static-preview");
    return out;
}

} // namespace panbooru::backend
