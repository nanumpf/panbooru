#include "lookupinput.h"

#include <QFileInfo>
#include <QMimeData>
#include <QRegularExpression>
#include <QUrl>
#include <algorithm>

namespace panbooru::app
{

namespace
{
/// By its name; a name without an extension is looked into later.
bool mayBeMedia(const QString &path)
{
    static const QStringList known{
        "jpg", "jpeg", "jfif", "png",  "gif", "webp", "bmp", "avif", "jxl", "heic", "heif", "tif",
        "tiff", "mp4", "webm", "mkv", "mov", "m4v",  "ogv", "avi"};
    const QString suffix = QFileInfo(path).suffix().toLower();
    return suffix.isEmpty() || known.contains(suffix);
}

bool hasWords(const QMimeData *data)
{
    if (!data->hasFormat(QStringLiteral("text/plain")))
        return false;
    static const QRegularExpression address(QStringLiteral("^(?:https?|data|blob|file):\\S*$"),
                                            QRegularExpression::CaseInsensitiveOption);
    const QString text = data->text().trimmed();
    return !text.isEmpty() && !address.match(text).hasMatch();
}
} // namespace

LookupInput LookupInput::of(const QMimeData *data)
{
    LookupInput out;
    if (!data || data->hasFormat(QStringLiteral("application/x-panbooru-posts")))
        return out;
    bool files = false;
    const QList<QUrl> urls = data->urls();
    for (const QUrl &url : urls) {
        if (!url.isLocalFile())
            continue;
        files = true;
        const QString path = url.toLocalFile();
        if (path.endsWith(QLatin1Char('/')) || !mayBeMedia(path)) // a folder, another file
            continue;
        out.kind = Kind::File;
        out.path = path;
        return out;
    }
    // Next to a file, image data is only its icon; next to words, a picture of them (copied table
    // cells). A copied image may come with its address.
    if (!files && data->hasImage() && !hasWords(data))
        out.kind = Kind::Image;
    return out;
}

QImage LookupInput::image(const QMimeData *data)
{
    return data ? qvariant_cast<QImage>(data->imageData()) : QImage();
}

} // namespace panbooru::app
