#pragma once

#include <QString>
#include <optional>

namespace panbooru::core
{

/// A user id / API key pair as Gelbooru's account options page shows it.
struct GelbooruCredentialPair {
    QString userId;
    QString apiKey;

    bool operator==(const GelbooruCredentialPair &) const = default;
};

/// True when `text` looks like Gelbooru's credential string (it names `api_key=` or `user_id=`),
/// so a field should hand it to `parseGelbooruCredentials` instead of keeping it as typed.
bool looksLikeGelbooruCredentials(const QString &text);

/// Parses `&api_key=XXXX&user_id=YYYY`: either order, an optional leading `&` or `?` (or a whole
/// URL), surrounding whitespace, percent-encoded values. Other parameters are ignored. Returns
/// nothing unless both are present, the user id is all digits and the key is non-empty without
/// whitespace. Pure: never logs.
std::optional<GelbooruCredentialPair> parseGelbooruCredentials(const QString &text);

} // namespace panbooru::core
