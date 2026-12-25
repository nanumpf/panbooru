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
    /// A post reply asked with `json=1&fields=tag_info` lists each post's tags with their
    /// category and count (rule34.xxx), so one request answers a whole post's tags instead of one
    /// `name=` request per tag. Only in JSON, which has no total count: searches stay as they are.
    bool postTagInfo = false;
    /// API requests the booru allows per minute before it answers 429 until the minute is over,
    /// tag lookups included; 0 when unknown. rule34.xxx: 60 (measured 21 December 2026; its 429
    /// has no Retry-After, and refused requests don't lengthen the wait).
    int apiPerMinute = 0;
    /// The same per second, for a booru that counts so; 0 otherwise. Gelbooru: 10 in each second
    /// of the clock, searches and tag lookups together; the count starts over with the next second
    /// and its 429 has no Retry-After (measured 25 December 2026). Built in, not part of the JSON.
    int apiPerSecond = 0;
    bool operator==(const BooruProfile &) const = default;
};

BooruProfile gelbooruProfile(); ///< json, Braces, hasGeneral, needsKey
/// The five known sites (Safebooru, TBIB, Xbooru, HypnoHub, Rule34.xxx), not Gelbooru.
const QList<BooruProfile> &knownBoorus();

QJsonObject profileToJson(const BooruProfile &profile);
/// Nullopt when `id`, the name or a host is empty or not a plain host name, the API host is
/// neither the site host nor a subdomain of it, or the OR style is unknown. Missing `xml` reads
/// as true, a missing `apiHost` as the site host, a missing `jsonRatings` as false, and a
/// missing `postTagInfo` or `apiPerMinute` as the known site's value (`knownBoorus`), else
/// false and 0.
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
