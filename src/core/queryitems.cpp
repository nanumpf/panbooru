#include "core/queryitems.h"

#include "core/querytokens.h"

namespace panbooru::core
{

/// Terms and groups in order; nullopt for broken syntax. Loose `~a ~b` terms form one group, at
/// the place of the first.
std::optional<QList<QueryItem>> parseQueryItems(const QString &query)
{
    for (const QuerySpan &span : tokenizeQuery(query)) {
        if (span.invalid)
            return std::nullopt;
    }

    QList<QueryItem> items;
    qsizetype loose = -1;
    const QStringList pieces = queryPieces(query);
    for (qsizetype i = 0; i < pieces.size(); ++i) {
        const QString &piece = pieces.at(i);
        if (piece == u"{") {
            QueryItem group;
            group.group = true;
            bool expectTerm = true;
            for (++i; i < pieces.size() && pieces.at(i) != u"}"; ++i) {
                const QString &inner = pieces.at(i);
                if (inner == u"{")
                    return std::nullopt;
                if (inner == u"~") {
                    if (expectTerm)
                        return std::nullopt;
                    expectTerm = true;
                    continue;
                }
                // `{a ~b}`: a leading `~` is a separator, as with loose terms.
                QString term = inner;
                if (term.startsWith(u'~')) {
                    if (expectTerm)
                        return std::nullopt;
                    term.remove(0, 1);
                    if (term.startsWith(u'~'))
                        return std::nullopt;
                } else if (!expectTerm) {
                    return std::nullopt;
                }
                expectTerm = false;
                group.terms.append(term);
            }
            if (i >= pieces.size() || expectTerm)
                return std::nullopt;
            items.append(group);
        } else if (piece == u"}" || piece == u"~") {
            return std::nullopt;
        } else if (piece.startsWith(u'~')) {
            const QString term = piece.mid(1);
            if (term.isEmpty() || term.startsWith(u'~'))
                return std::nullopt;
            if (loose < 0) {
                loose = items.size();
                items.append(QueryItem{true, {}});
            }
            items[loose].terms.append(term);
        } else {
            items.append(QueryItem{false, {piece}});
        }
    }
    return items;
}

} // namespace panbooru::core
