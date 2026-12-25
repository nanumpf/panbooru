#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace panbooru::core
{

/// A term of a query or an OR group of terms. Internal to src/core: the item parser of
/// `translateQuery`, `applyTagMatches` and `upstreamTerms`.
struct QueryItem {
    bool group = false;
    QStringList terms;
};

/// Terms and groups in order; nullopt for broken syntax. Loose `~a ~b` terms form one group, at
/// the place of the first.
std::optional<QList<QueryItem>> parseQueryItems(const QString &query);

} // namespace panbooru::core
