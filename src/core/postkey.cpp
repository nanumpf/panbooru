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

bool isBooruHost(const QString &booru)
{
    static const QRegularExpression hostName(QStringLiteral("^(?=.*\\.)[a-z0-9.-]+$"));
    return hostName.match(booru).hasMatch();
}

std::optional<QString> normalizedBooru(const QString &text)
{
    const QString booru = booruOrGelbooru(text.trimmed().toLower());
    if (booru == kGelbooru || isBooruHost(booru))
        return booru;
    return std::nullopt;
}

QStringList normalizedBoorus(const QStringList &texts)
{
    QStringList out;
    for (const QString &text : texts) {
        if (text.trimmed().isEmpty())
            continue;
        if (const auto booru = normalizedBooru(text); booru && !out.contains(*booru))
            out.append(*booru);
    }
    return out;
}

QStringList idsOnBooru(const QStringList &keys, const QString &booru)
{
    QStringList out;
    for (const QString &key : keys) {
        const PostKey post = PostKey::parse(key);
        if (post.booru == booruOrGelbooru(booru) && !post.id.isEmpty() && !out.contains(post.id))
            out << post.id;
    }
    return out;
}

QString actedKey(const QVariantMap &post)
{
    const QString acted = post.value(QStringLiteral("actId")).toString();
    return acted.isEmpty() ? post.value(QStringLiteral("id")).toString() : acted;
}

QString postPageUrl(const PostKey &post)
{
    const QString host = post.booru.isEmpty() || post.booru == kGelbooru
                             ? QStringLiteral("gelbooru.com")
                             : post.booru;
    if (host != QLatin1String("gelbooru.com") && !isBooruHost(host))
        return {};
    return QStringLiteral("https://") + host +
           QStringLiteral("/index.php?page=post&s=view&id=") +
           QString::fromLatin1(QUrl::toPercentEncoding(post.id));
}

} // namespace panbooru::core
