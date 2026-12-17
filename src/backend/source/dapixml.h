#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <optional>

namespace panbooru::backend
{

/// A dapi XML reply (the boorus other than Gelbooru answer XML) in the JSON shape Gelbooru's
/// `json=1` replies have, so `gelboorunormalize` reads both: `<posts count="N" offset="M">` becomes
/// `{"@attributes": {count, offset}, "post": [...]}`, `<tags>` (or an empty `<tag/>`) becomes
/// `{"tag": [...]}`. Each element's attributes become one object. Attributes that are numbers in
/// Gelbooru's JSON (ids, sizes, `score`, `parent_id`, ...) become JSON numbers, and are left out
/// when empty (`score=""`); the rest stay strings, entities in them decoded once by the XML parser
/// as in Gelbooru's JSON (tags still carry `&#039;`). Nullopt when the body is not such XML.
/// `authError` (may be null) is set when the reply is an `<error>` that mentions authentication,
/// which boorus answer with HTTP 200 for a missing or wrong key.
std::optional<QJsonObject> dapiXmlToJson(const QByteArray &xml, bool *authError);

/// True when an error text from a booru is about authentication ("Missing authentication. ...").
bool mentionsAuthentication(const QString &text);

} // namespace panbooru::backend
