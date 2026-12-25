#pragma once

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QString>

#include <optional>

namespace panbooru::backend::cover
{

/// Port of `cover-color.ts`. The primary cover image is fixed by the caller; supports are the
/// other distinct images whose border color is closest to it, at most three.

/// Outer band, as a fraction of each image edge, averaged into the border color.
constexpr double borderFraction = 0.08;
/// Chosen supports at or inside this Euclidean RGB distance freeze automatic updates.
constexpr double stopDistance = 30;
/// Same decode ceiling as the derivative pipeline (16.7 megapixels).
constexpr qint64 limitInputPixels = 16'777'216;

struct Rgb {
    int r = 0;
    int g = 0;
    int b = 0;
    bool operator==(const Rgb &) const = default;
};

/// Image bytes or a file path. Exactly one is used; bytes win when both are set.
struct Candidate {
    QString id;
    QString path;
    QByteArray bytes;
};

struct Support {
    QString id;
    double distance = 0;
};

struct Match {
    QList<Support> supports;
    bool stopped = false;
};

/// A candidate whose border color has already been sampled.
struct Scored {
    QString id;
    Rgb color;
};

double rgbDistance(const Rgb &left, const Rgb &right);

/// Averages the outer band of `image` (already upright, sRGB; alpha is dropped, not composited).
/// Nullopt when the image is empty.
std::optional<Rgb> sampleBorderColor(const QImage &image);

/// Decodes a file or bytes (EXIF orientation applied, first frame only, over-limit images
/// refused) and samples it.
std::optional<Rgb> sampleBorderColor(const Candidate &candidate);

/// The pure selection step of `matchCoverColors`: `others` must already be distinct and exclude
/// the primary. Stable by input order for equal distances. `stopped` is true with fewer than four
/// distinct images, or when every chosen support is within `stopDistance`.
Match selectSupports(const Rgb &primary, const QList<Scored> &others);

/// Samples the primary and every other distinct candidate, then selects. Nullopt when any image
/// cannot be read (the TypeScript original throws, leaving the stored cover untouched).
std::optional<Match> matchCoverColors(const Candidate &primary, const QList<Candidate> &candidates);

/// Edge of the stored cover preview (96 px, fit inside, never enlarged).
constexpr int previewEdge = 96;
/// Edge of the previews of a saved search's cover: its card shows nothing sharper.
constexpr int cardPreviewEdge = 320;

/// Decodes `candidate` and returns a preview image (EXIF applied, fit inside `edge` x `edge`).
QImage makePreview(const Candidate &candidate, int edge = previewEdge);

} // namespace panbooru::backend::cover
