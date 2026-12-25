#pragma once

#include "core/postkey.h"

#include <QJsonArray>
#include <QJsonValue>
#include <QString>
#include <QStringList>

#include <optional>

namespace panbooru::backend::collection
{

/// Input parsing for albums and saved searches. Port of the pure functions in `collections.ts`
/// (`readAppliedSearch`, `parseCoverSlots`, `readSavedSearchType`, `readSavedSearchName`,
/// `bookmarkLabel`); `tests/vectors/cover.json` pins them against the TypeScript originals.

inline constexpr int queryLimit = 2000;
inline constexpr int nameLimit = 2000;
inline constexpr int albumNameLimit = 80;
inline constexpr int slotLimit = 200;

const QStringList &ratingChoices();
const QStringList &mediaChoices();
const QStringList &sortChoices();
const QStringList &savedSearchTypes();

struct AppliedSearch {
    QString query;
    QStringList rating;
    QStringList media;
    QString sort;
    QString postedFrom; ///< `YYYY-MM-DD`, empty means open.
    QString postedTo;
    /// Native: the booru the search runs on (core::PostKey::booru).
    QString booru = core::kGelbooru;
    /// Native: the search asks every usable booru; `leftOut` (sorted booru ids) are not asked.
    /// `leftOut` is empty unless `multi`.
    bool multi = false;
    QStringList leftOut;
};

struct AppliedParse {
    bool ok = false;
    AppliedSearch applied;
    QString message;
};

/// Validates and normalizes a request body into an applied search (choices in canonical order,
/// "all selected" collapsed to the full list). Native: `booru` names the booru (missing, null or
/// empty: Gelbooru), lower-cased; one that is neither "gelbooru" nor a plain host name
/// (core::normalizedBooru) is invalid.
AppliedParse readAppliedSearch(const QJsonValue &body);

/// A stored JSON list column; anything unreadable means "all choices".
QStringList readStoredList(const QString &stored, const QStringList &allowed);

struct TypeParse {
    bool ok = false;
    QString type; ///< Empty when the field was absent.
};
/// Undefined = absent (ok, empty type); otherwise a case-insensitive trimmed match.
TypeParse readSavedSearchType(const QJsonValue &value);

struct NameParse {
    bool ok = false;
    QString name; ///< Null when the field was absent.
};
NameParse readSavedSearchName(const QJsonValue &value);

/// Four slots `[itemId|null x4]`: slot 0 is the primary, ids distinct, at least one set. Entries may
/// be `{itemId}` objects; an id is a library item's or a post key (core::PostKey). Returns nullopt when invalid; unset slots are null QStrings.
std::optional<QList<QString>> parseCoverSlots(const QJsonValue &input);

QString bookmarkLabel(const QString &type);

} // namespace panbooru::backend::collection
