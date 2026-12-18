#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <optional>

namespace panbooru::core
{

/// How a booru writes an OR group: not at all, `{a ~ b}` (Gelbooru) or `( a ~ b )`.
enum class OrStyle { None, Braces, Parens };

/// What differs between Gelbooru-engine boorus. The id is "gelbooru" or the site's host and is
/// kept outside the stored JSON.
struct BooruProfile {
    QString id, name;          ///< id: "gelbooru" or the site host
    QString siteHost, apiHost; ///< "rule34.xxx", "api.rule34.xxx"
    bool xml = true;           ///< false only for Gelbooru
    OrStyle orStyle = OrStyle::None;
    bool hasGeneral = false; ///< rating:general exists; required in a safe workspace
    bool needsKey = false;
    /// The XML reply writes General posts as `q`, like Questionable ones (safebooru.org,
    /// tbib.org); the JSON reply names the rating, so a page's `q` posts are asked again there. Measured when
    /// the booru is added; the known sites' table leaves it false.
    bool jsonRatings = false;
    bool operator==(const BooruProfile &) const = default;
};

BooruProfile gelbooruProfile(); ///< json, Braces, hasGeneral, needsKey
/// The five known sites (Safebooru, TBIB, Xbooru, HypnoHub, Rule34.xxx), not Gelbooru.
const QList<BooruProfile> &knownBoorus();

QJsonObject profileToJson(const BooruProfile &profile);
/// Nullopt when `id`, the name or a host is empty or not a plain host name, the API host is
/// neither the site host nor a subdomain of it, or the OR style is unknown. Missing `xml` reads
/// as true, a missing `apiHost` as the site host, a missing `jsonRatings` as false.
std::optional<BooruProfile> profileFromJson(const QString &id, const QJsonObject &json);

struct BooruAddress {
    bool ok = false;
    QString host;   ///< lower case, without "www."
    QString reason; ///< when !ok: a short sentence for the user
};

/// A pasted address as a plain host name. The scheme (http or https) is optional; "www.", path,
/// query and fragment are dropped. Refused: IP addresses, ports, user info, hosts without a dot
/// and anything that is not a plain host name.
BooruAddress parseBooruAddress(const QString &text);

} // namespace panbooru::core
