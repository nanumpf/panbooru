#pragma once

#include <QImage>
#include <QString>

class QMimeData;

namespace panbooru::app
{

/// What a drop or the clipboard holds for "Find on Gelbooru": an image or video file, or an image.
/// Nothing else counts: a web address is never fetched, and folders, texts and other files are
/// left alone.
struct LookupInput {
    enum class Kind { None, File, Image };
    Kind kind = Kind::None;
    QString path; ///< File; the first when there are several

    /// Decides by formats and names only: nothing is read or decoded.
    static LookupInput of(const QMimeData *data);
    /// The image of an `Image` input.
    static QImage image(const QMimeData *data);
};

} // namespace panbooru::app
