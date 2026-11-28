#include "core/playable.h"

namespace panbooru::core
{

namespace
{
QString baseType(const QString &type)
{
    return type.section(QLatin1Char(';'), 0, 0).trimmed().toLower();
}
} // namespace

bool playable(const QString &type)
{
    return baseType(type) == QStringLiteral("video/mp4");
}

bool isAnimatedMedia(const QString &type)
{
    const QString base = baseType(type);
    return base == QStringLiteral("image/gif") || base == QStringLiteral("image/apng") ||
           base == QStringLiteral("image/webp");
}

QString mediaTypeForPath(const QString &pathname)
{
    struct Entry {
        const char *suffix;
        const char *type;
    };
    static const Entry entries[] = {
        {".mp4", "video/mp4"},        {".m4v", "video/mp4"}, {".webm", "video/webm"},
        {".ogv", "video/ogg"},        {".ogg", "video/ogg"}, {".mov", "video/quicktime"},
        {".mkv", "video/x-matroska"}, {".gif", "image/gif"}, {".apng", "image/apng"},
        {".webp", "image/webp"},
    };
    const QString path = pathname.toLower();
    for (const Entry &entry : entries) {
        if (path.endsWith(QLatin1StringView(entry.suffix)))
            return QLatin1StringView(entry.type);
    }
    return {};
}

} // namespace panbooru::core
