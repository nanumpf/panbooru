#pragma once

#include <QByteArray>
#include <QImage>
#include <QIODevice>
#include <QSize>
#include <QString>

namespace panbooru::backend
{

/// Image derivative recipes (docs/NATIVE-PLAN.md section 5). `None` means "the file as is".
enum class Recipe { None, Thumb, Display, Backdrop };

/// Directory name of a recipe under derivatives/ (versioned so a recipe change invalidates cache).
QString recipeName(Recipe recipe);
/// `thumb` / `display` / `sample` / `backdrop`; `sample` is the display recipe. None otherwise.
Recipe recipeFromQuery(const QString &value);
/// Bounding box of a recipe (fit inside, never upscaled). Invalid for None.
QSize recipeBounds(Recipe recipe);

/// Sources over this many pixels or bytes are refused for derivative work.
constexpr qint64 kMaxSourcePixels = 16'777'216;
/// JPEG sources decode at 1/2..1/8 scale when a smaller size is requested, so the full image is
/// never in memory; they get this higher cap instead (decoded pixels still obey kMaxSourcePixels).
constexpr qint64 kMaxScaledJpegPixels = 268'435'456;
constexpr qint64 kMaxSourceBytes = 32LL * 1024 * 1024;

struct RenderResult {
    bool ok = false;
    QString error;      ///< Human-readable, never contains paths or URLs.
    QString errorCode;  ///< TOO_LARGE, DECODE_FAILED, ENCODE_FAILED, UNSUPPORTED.
    QByteArray bytes;   ///< Encoded derivative.
    int width = 0;
    int height = 0;
    QString format;     ///< File extension: "webp" (or "png"/"jpg" when WebP writing is missing).
    QString label;      ///< "static-preview" for animated sources, else empty.
};

/// Extension the encoder writes: "webp" when the Qt WebP plugin can write, else "png" for images
/// with alpha / "jpg" otherwise (see `webpWritable`).
bool webpWritable();

/// Renders `recipe` from the image in `source` (a QFile or QBuffer opened for reading).
/// Applies EXIF orientation, fits inside the recipe box without upscaling, reads only the first
/// frame of animated GIF/WebP/APNG (label "static-preview") and uses `QImageReader::setScaledSize`
/// so a large source is never decoded at full size for a small output. Thread-safe.
RenderResult renderDerivative(QIODevice *source, qint64 sourceBytes, Recipe recipe);

/// True when the bytes start a PNG that carries an animation control chunk (APNG).
bool isAnimatedPng(const QByteArray &head);

/// Gaussian blur used by the backdrop recipe (kept public for tests).
void blurImage(QImage &image, double sigma);

} // namespace panbooru::backend
