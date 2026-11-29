#include "backend/library/cover.h"

#include <QBuffer>
#include <QImageReader>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace panbooru::backend::cover
{
namespace
{

double borderInset(double size)
{
    if (size <= 1)
        return size;
    const double fraction = size * borderFraction;
    if (fraction < 1)
        return 1;
    return std::min(size / 2, fraction);
}

int channel(double value)
{
    // Math.round: halves round toward positive infinity.
    const double rounded = std::floor(value + 0.5);
    return int(std::min(255.0, std::max(0.0, rounded)));
}

bool validCandidate(const Candidate &candidate)
{
    return !candidate.id.isEmpty() && (!candidate.bytes.isEmpty() || !candidate.path.isEmpty());
}

} // namespace

double rgbDistance(const Rgb &left, const Rgb &right)
{
    const double red = left.r - right.r;
    const double green = left.g - right.g;
    const double blue = left.b - right.b;
    return std::sqrt(red * red + green * green + blue * blue);
}

std::optional<Rgb> sampleBorderColor(const QImage &source)
{
    if (source.isNull() || source.width() <= 0 || source.height() <= 0)
        return std::nullopt;
    // Non-premultiplied ARGB keeps the color channels untouched, like `removeAlpha()`.
    const QImage image = source.format() == QImage::Format_ARGB32
                             ? source
                             : source.convertToFormat(QImage::Format_ARGB32);
    const int width = image.width();
    const int height = image.height();
    const double insetX = borderInset(width);
    const double insetY = borderInset(height);
    double red = 0;
    double green = 0;
    double blue = 0;
    qint64 count = 0;
    for (int y = 0; y < height; ++y) {
        const bool yEdge = y < insetY || y >= height - insetY;
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < width; ++x) {
            if (!yEdge && x >= insetX && x < width - insetX)
                continue;
            red += qRed(row[x]);
            green += qGreen(row[x]);
            blue += qBlue(row[x]);
            ++count;
        }
    }
    if (count == 0)
        return std::nullopt;
    return Rgb{channel(red / count), channel(green / count), channel(blue / count)};
}

namespace
{
QImage decode(const Candidate &candidate)
{
    QBuffer buffer;
    QImageReader reader;
    if (!candidate.bytes.isEmpty()) {
        buffer.setData(candidate.bytes);
        buffer.open(QIODevice::ReadOnly);
        reader.setDevice(&buffer);
    } else if (!candidate.path.isEmpty()) {
        reader.setFileName(candidate.path);
    } else {
        return {};
    }
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (size.isValid() && qint64(size.width()) * size.height() > limitInputPixels)
        return {};
    return reader.read();
}
} // namespace

std::optional<Rgb> sampleBorderColor(const Candidate &candidate)
{
    return sampleBorderColor(decode(candidate));
}

Match selectSupports(const Rgb &primary, const QList<Scored> &others)
{
    struct Entry {
        QString id;
        double distance;
        int index;
    };
    QList<Entry> scored;
    for (int i = 0; i < others.size(); ++i)
        scored.push_back({others[i].id, rgbDistance(primary, others[i].color), i});
    std::stable_sort(scored.begin(), scored.end(), [](const Entry &a, const Entry &b) {
        if (a.distance != b.distance)
            return a.distance < b.distance;
        return a.index < b.index;
    });
    Match match;
    for (int i = 0; i < scored.size() && i < 3; ++i)
        match.supports.push_back({scored[i].id, scored[i].distance});
    const qsizetype distinct = others.size() + 1;
    const bool withinStop =
        !match.supports.isEmpty() &&
        std::all_of(match.supports.begin(), match.supports.end(),
                    [](const Support &s) { return s.distance <= stopDistance; });
    match.stopped = distinct < 4 || withinStop;
    return match;
}

std::optional<Match> matchCoverColors(const Candidate &primary, const QList<Candidate> &candidates)
{
    if (!validCandidate(primary))
        return std::nullopt;
    QSet<QString> seen{primary.id};
    QList<const Candidate *> others;
    for (const Candidate &candidate : candidates) {
        if (!validCandidate(candidate))
            return std::nullopt;
        if (seen.contains(candidate.id))
            continue;
        seen.insert(candidate.id);
        others.append(&candidate);
    }
    const auto primaryColor = sampleBorderColor(primary);
    if (!primaryColor)
        return std::nullopt;
    QList<Scored> scored;
    for (const Candidate *candidate : others) {
        const auto color = sampleBorderColor(*candidate);
        if (!color)
            return std::nullopt;
        scored.push_back({candidate->id, *color});
    }
    return selectSupports(*primaryColor, scored);
}

QImage makePreview(const Candidate &candidate)
{
    const QImage image = decode(candidate);
    if (image.isNull())
        return {};
    if (image.width() <= previewEdge && image.height() <= previewEdge)
        return image;
    return image.scaled(previewEdge, previewEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

} // namespace panbooru::backend::cover
