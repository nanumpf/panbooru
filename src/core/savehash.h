#pragma once

#include <QString>
#include <QStringList>

namespace panbooru::core
{

/// `JSON.stringify(text)`: the quoting stored hashes and snapshots were written with.
QString jsQuote(const QString &text);

/// Tags in UTF-16 code unit order (stable), as the legacy server sorted them before hashing.
QStringList sortedTags(const QStringList &tags);

/// `JSON.stringify(values)` for a list of strings.
QString jsonStringArray(const QStringList &values);

/// A saved item's `metadata_hash`: sha256 hex over
/// `JSON.stringify([source, remoteId, sortedTags, width, height, canonicalUrl])`. `canonicalUrl`
/// must already be canonical (`library::canonicalFileUrl`); width and height must be finite.
QString metadataHash(const QString &source, const QString &remoteId, const QStringList &tags,
                     double width, double height, const QString &canonicalUrl);

} // namespace panbooru::core
