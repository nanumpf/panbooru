#include "core/tagmatch.h"

#include "core/queryitems.h"
#include "core/querytokens.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace panbooru::core
{

namespace
{

/// `term` without its `-`.
QString bareName(const QString &term)
{
    return term.startsWith(u'-') ? term.mid(1) : term;
}

/// Whether `term` is a plain tag: not a metatag (`key:value` with a known key), not a wildcard.
bool isMatchable(const QString &term)
{
    const QString name = bareName(term);
    if (name.isEmpty() || name.contains(u'*'))
        return false;
    const qsizetype colon = name.indexOf(u':');
    return !(colon > 0 && isQueryMetaKey(QStringView(name).left(colon)));
}

bool knownCategory(const QString &category)
{
    return !category.isEmpty() && category.compare(u"unknown", Qt::CaseInsensitive) != 0;
}

} // namespace

QString foldTagName(const QString &name)
{
    QString out;
    out.reserve(name.size());
    for (const QChar c : name) {
        if (c != u' ' && c != u'_' && c != u'-')
            out.append(c.toLower());
    }
    return out;
}

QString withoutQualifier(const QString &name)
{
    static const QRegularExpression qualifier(QStringLiteral("^(.+)_\\([^()]*\\)$"));
    const QRegularExpressionMatch m = qualifier.match(name);
    return m.hasMatch() ? m.captured(1) : name;
}

TagMatch pickTagMatch(const QString &typed, const QString &typedCategory, bool sameExists,
                      const QList<TagCandidate> &candidates)
{
    if (sameExists)
        return {TagMatch::How::Same, typed};

    const QString folded = foldTagName(typed);
    const TagCandidate *best = nullptr;
    for (const TagCandidate &c : candidates) {
        if (foldTagName(c.name) == folded && (!best || c.count > best->count))
            best = &c;
    }
    if (best)
        return {TagMatch::How::Folded, best->name};

    if (knownCategory(typedCategory)) {
        // A qualifier is added or removed, never swapped: `saber` may match `saber_(fate)`,
        // `saber_(fate)` only `saber`.
        const QString lower = typed.toLower();
        const QString base = withoutQualifier(lower);
        const bool typedQualified = base != lower;
        const TagCandidate *only = nullptr;
        int found = 0;
        for (const TagCandidate &c : candidates) {
            const QString name = c.name.toLower();
            const bool related = typedQualified ? name == base
                                                : name != lower && withoutQualifier(name) == base;
            if (related && c.category.compare(typedCategory, Qt::CaseInsensitive) == 0) {
                only = &c;
                ++found;
            }
        }
        if (found == 1)
            return {TagMatch::How::Qualifier, only->name};
    }
    return {};
}

QStringList matchableTags(const QString &query)
{
    const auto items = parseQueryItems(query);
    if (!items)
        return {};
    QStringList out;
    QSet<QString> seen;
    for (const QueryItem &item : *items) {
        for (const QString &term : item.terms) {
            if (!isMatchable(term))
                continue;
            const QString name = bareName(term);
            if (!seen.contains(name)) {
                seen.insert(name);
                out.append(name);
            }
        }
    }
    return out;
}

MatchedQuery applyTagMatches(const QString &query, const QHash<QString, TagMatch> &matches)
{
    MatchedQuery result;
    const auto items = parseQueryItems(query);
    if (!items) {
        result.kind = MatchedQuery::Kind::Broken;
        return result;
    }

    // The term as the booru takes it; false when it has no match (missing: left out).
    const auto rewrite = [&](const QString &term, QString *out) {
        if (!isMatchable(term)) {
            *out = term;
            return true;
        }
        const QString name = bareName(term);
        const auto it = matches.constFind(name);
        if (it == matches.constEnd()) {
            *out = term;
            return true;
        }
        if (it->how == TagMatch::How::Missing || it->name.isEmpty()) {
            result.used.insert(name, QString());
            return false;
        }
        result.used.insert(name, it->name);
        *out = (term.startsWith(u'-') ? QStringLiteral("-") : QString()) + it->name;
        return true;
    };
    const auto addMissing = [&](const QString &term) {
        const QString name = bareName(term);
        if (!result.missing.contains(name))
            result.missing.append(name);
    };

    QStringList out;
    for (const QueryItem &item : *items) {
        QStringList kept;
        QStringList lost;
        for (const QString &term : item.terms) {
            QString rewritten;
            if (rewrite(term, &rewritten))
                kept.append(rewritten);
            else
                lost.append(term);
        }
        if (!item.group) {
            // A plain term: required and missing fails, excluded and missing is left out.
            if (!lost.isEmpty() && !lost.first().startsWith(u'-'))
                addMissing(lost.first());
        } else if (kept.isEmpty()) {
            for (const QString &term : lost)
                addMissing(term);
        }
        if (kept.size() == 1)
            out.append(kept.first());
        else if (kept.size() > 1)
            out.append(u'{' + kept.join(QStringLiteral(" ~ ")) + u'}');
    }

    if (!result.missing.isEmpty()) {
        result.kind = MatchedQuery::Kind::MissingRequired;
        return result;
    }
    result.query = out.join(u' ');
    return result;
}

bool everyPostHas(const QString &query, const QSet<QString> &names)
{
    const auto items = parseQueryItems(query);
    if (!items)
        return false;
    // Excluded terms and metatags keep their prefix, so they are never one of the names.
    return std::any_of(items->cbegin(), items->cend(), [&](const QueryItem &item) {
        return !item.terms.isEmpty() &&
               std::all_of(item.terms.cbegin(), item.terms.cend(), [&](const QString &term) {
                   return isMatchable(term) && names.contains(term.toLower());
               });
    });
}

QSet<QString> excludedTags(const QString &query)
{
    QSet<QString> out;
    const auto items = parseQueryItems(query.toLower());
    if (!items)
        return out;
    for (const QueryItem &item : *items)
        if (item.terms.size() == 1 && item.terms.first().startsWith(u'-'))
            out.insert(bareName(item.terms.first()));
    return out;
}

} // namespace panbooru::core
