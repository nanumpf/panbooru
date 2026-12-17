#include "core/postkey.h"

#include <QRegularExpression>
#include <QUrl>

namespace panbooru::core
{

PostKey PostKey::parse(const QString &key)
{
    const qsizetype colon = key.lastIndexOf(u':');
    if (colon <= 0)
        return {kGelbooru, colon == 0 ? key.mid(1) : key};
    return {key.left(colon), key.mid(colon + 1)};
}

QString PostKey::toString() const
{
    if (id.isEmpty())
        return {};
    return booru == kGelbooru || booru.isEmpty() ? id : booru + u':' + id;
}

QString postPageUrl(const PostKey &post)
{
    static const QRegularExpression hostName(QStringLiteral("^(?=.*\\.)[a-z0-9.-]+$"));
    const QString host = post.booru.isEmpty() || post.booru == kGelbooru
                             ? QStringLiteral("gelbooru.com")
                             : post.booru;
    if (host != QLatin1String("gelbooru.com") && !hostName.match(host).hasMatch())
        return {};
    return QStringLiteral("https://") + host +
           QStringLiteral("/index.php?page=post&s=view&id=") +
           QString::fromLatin1(QUrl::toPercentEncoding(post.id));
}

} // namespace panbooru::core
