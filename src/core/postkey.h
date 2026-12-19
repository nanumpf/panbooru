#pragma once

#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <optional>

namespace panbooru::core
{

inline const QString kGelbooru = QStringLiteral("gelbooru");

/// A post's identity across boorus: its booru and the booru's own id. The text form is the
/// opaque key used outside `src/backend/source/`: `123` on Gelbooru, `rule34.xxx:123` elsewhere.
struct PostKey {
    QString booru = kGelbooru; ///< "gelbooru", else the site's host ("rule34.xxx")
    QString id;                ///< the booru's own id

    /// No ':' (or an empty booru before it) means Gelbooru; splits at the last ':'.
    static PostKey parse(const QString &key);
    /// The bare id on Gelbooru; "" when the id is empty.
    QString toString() const;
    bool operator==(const PostKey &) const = default;
};

/// A booru id as views, saved searches and requests use it: "gelbooru" for an empty one (data from
/// before boorus).
inline QString booruOrGelbooru(const QString &booru)
{
    return booru.isEmpty() ? kGelbooru : booru;
}
/// A booru id as views and checkpoints store it: empty for Gelbooru.
inline QString storedBooru(const QString &booru)
{
    return booru == kGelbooru ? QString() : booru;
}
/// A plain lower-case host name with a dot ("rule34.xxx"): no scheme, port, path or user.
bool isBooruHost(const QString &booru);
/// `text` trimmed and lower-cased: "gelbooru" when empty, else "gelbooru" or a host name
/// (`isBooruHost`); nullopt for anything else.
std::optional<QString> normalizedBooru(const QString &text);

/// `texts` as booru ids (`normalizedBooru`), in order and without repeats; empty or unusable
/// entries are dropped. For the boorus a view or saved search leaves out.
QStringList normalizedBoorus(const QStringList &texts);

/// The ids of the `keys` (PostKey::parse) that are posts of `booru`, in order and without repeats:
/// a key of another booru is left out, and a bare id counts only on Gelbooru.
QStringList idsOnBooru(const QStringList &keys, const QString &booru);

/// The key of the copy that actions on a post map use (saving, notes, tags, links, downloads): its
/// `actId` (a Multi-Booru tile whose better copy came later), else its `id`. The map's `id` stays
/// the post's identity in views, selections and progress.
QString actedKey(const QVariantMap &post);

/// `https://gelbooru.com/...` or `https://<booru>/index.php?page=post&s=view&id=<id>`; "" when the
/// booru is neither "gelbooru" nor a host name (a foreign source from an imported archive).
QString postPageUrl(const PostKey &post);

} // namespace panbooru::core
