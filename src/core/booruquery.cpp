#include "core/booruquery.h"

#include "core/postkey.h"
#include "core/querytokens.h"

#include <QList>
#include <QStringList>

namespace panbooru::core
{

namespace
{

/// A term of the query or an OR group of terms.
struct Item {
    bool group = false;
    QStringList terms;
};

/// Terms and groups in order; nullopt for broken syntax. Loose `~a ~b` terms form one group, at
/// the place of the first.
std::optional<QList<Item>> parseItems(const QString &query)
{
    for (const QuerySpan &span : tokenizeQuery(query)) {
        if (span.invalid)
            return std::nullopt;
    }

    QList<Item> items;
    qsizetype loose = -1;
    const QStringList pieces = queryPieces(query);
    for (qsizetype i = 0; i < pieces.size(); ++i) {
        const QString &piece = pieces.at(i);
        if (piece == u"{") {
            Item group;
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
                items.append(Item{true, {}});
            }
            items[loose].terms.append(term);
        } else {
            items.append(Item{false, {piece}});
        }
    }
    return items;
}

/// `term` for a profile that is not Gelbooru: a `rating:` term becomes its equivalent.
QStringList rewriteRating(const QString &term, const BooruProfile &profile)
{
    const bool negated = term.startsWith(u'-');
    const QString body = negated ? term.mid(1) : term;
    const qsizetype colon = body.indexOf(u':');
    if (colon < 0 || body.left(colon).compare(QStringLiteral("rating"), Qt::CaseInsensitive) != 0)
        return {term};

    const QString rating = normalizeBooruRating(body.mid(colon + 1));
    const QString minus = negated ? QStringLiteral("-") : QString();
    const auto rate = [](const QString &value) { return QStringLiteral("rating:") + value; };
    if (rating == u"sensitive") {
        if (negated)
            return {QStringLiteral("-rating:sensitive"), QStringLiteral("-rating:safe")};
        QStringList out;
        if (profile.hasGeneral)
            out.append(QStringLiteral("-rating:general"));
        out.append(QStringLiteral("-rating:questionable"));
        out.append(QStringLiteral("-rating:explicit"));
        return out;
    }
    if (rating == u"general" || rating == u"questionable" || rating == u"explicit")
        return {minus + rate(rating)};
    return {term};
}

} // namespace

QString normalizeBooruRating(const QString &rating)
{
    const QString v = rating.toLower();
    if (v == u"s" || v == u"safe" || v == u"sensitive")
        return QStringLiteral("sensitive");
    if (v == u"g" || v == u"general")
        return QStringLiteral("general");
    if (v == u"q" || v == u"questionable")
        return QStringLiteral("questionable");
    if (v == u"e" || v == u"explicit")
        return QStringLiteral("explicit");
    return rating;
}

std::optional<QString> translateQuery(const QString &query, const BooruProfile &profile)
{
    if (profile.id == kGelbooru)
        return query;

    const auto items = parseItems(query);
    if (!items)
        return std::nullopt;

    QStringList out;
    for (const Item &item : *items) {
        if (!item.group) {
            out.append(rewriteRating(item.terms.first(), profile));
            continue;
        }
        if (item.terms.size() == 1) { // not an OR, so a rating may expand like a plain term
            out.append(rewriteRating(item.terms.first(), profile));
            continue;
        }
        QStringList terms;
        for (const QString &term : item.terms) {
            const QStringList rewritten = rewriteRating(term, profile);
            if (rewritten.size() != 1)
                return std::nullopt;
            terms.append(rewritten);
        }
        switch (profile.orStyle) {
        case OrStyle::None:
            return std::nullopt;
        case OrStyle::Braces:
            out.append(u'{' + terms.join(QStringLiteral(" ~ ")) + u'}');
            break;
        case OrStyle::Parens:
            out.append(QStringLiteral("( ") + terms.join(QStringLiteral(" ~ ")) +
                       QStringLiteral(" )"));
            break;
        }
    }
    return out.join(u' ');
}

} // namespace panbooru::core
