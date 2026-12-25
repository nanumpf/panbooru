#include "lookupimage.h"

#include "backend/jobs/originalstore.h"
#include "backend/media/derivativerender.h"

#include <QBuffer>
#include <QColorSpace>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QPainter>

namespace panbooru::backend
{

namespace
{
QSize fitted(const QSize &size)
{
    if (size.width() <= kLookupSide && size.height() <= kLookupSide)
        return size;
    return size.scaled(kLookupSide, kLookupSide, Qt::KeepAspectRatio).expandedTo({1, 1});
}

/// The decode limits of `renderDerivative`.
void decode(const QString &path, LookupImage *out)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    if (file.size() > kMaxSourceBytes) {
        out->kind = LookupImage::Kind::Image;
        out->tooLarge = true;
        return;
    }
    QImageReader reader(&file);
    reader.setDecideFormatFromContent(true);
    reader.setAutoTransform(true);
    reader.setAllocationLimit(0); // the pixels are counted here
    if (!reader.canRead())
        return;
    const QSize size = reader.size();
    if (size.isValid()) {
        const QSize target = fitted(size);
        const bool scaledJpeg = reader.format() == "jpeg" && target != size;
        if (qint64(size.width()) * size.height() >
            (scaledJpeg ? kMaxScaledJpegPixels : kMaxSourcePixels)) {
            out->kind = LookupImage::Kind::Image;
            out->tooLarge = true;
            return;
        }
        if (target != size)
            reader.setScaledSize(target); // both sides have the same limit: rotation is no matter
    }
    const QImage image = reader.read();
    if (image.isNull())
        return;
    out->kind = LookupImage::Kind::Image;
    out->picture = lookupPicture(image);
}
} // namespace

LookupImage prepareLookupFile(const QString &path, const std::atomic_bool &cancelled)
{
    LookupImage out;
    const QFileInfo info(path);
    if (!info.isFile() || info.size() == 0)
        return out;
    const QString mime = OriginalStore::sniffMediaMime(path);
    if (mime.isEmpty())
        return out;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return out;
    QCryptographicHash hash(QCryptographicHash::Md5);
    QByteArray chunk(1 << 20, Qt::Uninitialized);
    qint64 got = 0;
    while ((got = file.read(chunk.data(), chunk.size())) > 0) {
        if (cancelled.load())
            return out;
        hash.addData(QByteArrayView(chunk.constData(), got));
    }
    if (got < 0)
        return out;
    file.close();
    if (mime.startsWith(QLatin1String("video/")))
        out.kind = LookupImage::Kind::Video;
    else
        decode(path, &out);
    if (out.kind != LookupImage::Kind::Unreadable)
        out.md5 = QString::fromLatin1(hash.result().toHex());
    return out;
}

QImage lookupPicture(const QImage &image)
{
    if (image.isNull())
        return {};
    QImage source = image;
    const QColorSpace srgb(QColorSpace::SRgb);
    if (source.colorSpace().isValid() && source.colorSpace() != srgb) {
        const QImage converted = source.convertedToColorSpace(srgb, QImage::Format_ARGB32);
        if (!converted.isNull())
            source = converted;
    }
    source.setDevicePixelRatio(1);
    const QSize size = fitted(source.size());
    if (size != source.size())
        source = source.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QImage out(size, QImage::Format_RGB32);
    if (out.isNull())
        return {};
    out.fill(Qt::white);
    out.setDotsPerMeterX(2835);
    out.setDotsPerMeterY(2835);
    QPainter painter(&out);
    painter.drawImage(QRect(QPoint(), size), source);
    painter.end();
    return out;
}

QByteArray lookupJpeg(const QImage &picture)
{
    QByteArray out;
    if (picture.isNull())
        return out;
    QBuffer buffer(&out);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, "jpg");
    writer.setQuality(85);
    if (!writer.write(picture))
        return {};
    return out;
}

} // namespace panbooru::backend
