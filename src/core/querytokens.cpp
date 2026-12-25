#include "querytokens.h"

#include <algorithm>

namespace panbooru::core
{
namespace
{
bool isPrefixMark(QChar c)
{
    return c == u'{' || c == u'~' || c == u'-';
}

/// Index of the `:` that makes `term` a meta-tag, or -1.
qsizetype metaColon(QStringView term)
{
    const qsizetype colon = term.indexOf(u':');
    return colon > 0 && isQueryMetaKey(term.left(colon)) ? colon : -1;
}

bool unsupportedLocally(QStringView term)
{
    if (isGroupingTerm(term))
        return true;
    if (term.compare(u"or", Qt::CaseInsensitive) == 0)
        return true;
    const qsizetype colon = metaColon(term);
    return colon >= 0 && !isLocalQueryMetaKey(term.left(colon));
}

class Tokenizer
{
public:
    Tokenizer(const QString &text, bool local) : m_text(text), m_local(local) {}

    QList<QuerySpan> run()
    {
        const int n = int(m_text.size());
        int i = 0;
        while (i < n) {
            while (i < n && m_text.at(i).isSpace())
                ++i;
            int end = i;
            while (end < n && !m_text.at(end).isSpace())
                ++end;
            if (end > i)
                word(i, end);
            i = end;
        }
        if (m_open >= 0)
            incomplete(m_open);
        if (m_pendingOr >= 0)
            incomplete(m_pendingOr);
        return m_spans;
    }

private:
    /// Invalid only until typing finishes it (unless it is broken for another reason already).
    void incomplete(qsizetype index)
    {
        QuerySpan &span = m_spans[index];
        if (!span.invalid)
            span.invalid = span.incomplete = true;
    }

    void add(int start, int length, QueryTokenKind kind, const QString &name = {}, bool invalid = false)
    {
        if (length > 0)
            m_spans.append({start, length, kind, name, invalid});
    }

    void word(int from, int to)
    {
        // Leading `{`s, then trailing `}`s, then the term between them.
        int opens = from;
        while (opens < to && m_text.at(opens) == u'{')
            ++opens;
        int closes = to;
        while (closes > opens && m_text.at(closes - 1) == u'}')
            --closes;

        for (int i = from; i < opens; ++i)
            openGroup(i);
        term(opens, closes);
        for (int i = closes; i < to; ++i)
            closeGroup(i);
    }

    void openGroup(int at)
    {
        const bool nested = m_open >= 0;
        add(at, 1, QueryTokenKind::GroupOpen, {}, nested);
        if (nested)
            return;
        m_open = int(m_spans.size()) - 1;
        m_expectTerm = true;
        m_pendingOr = -1;
    }

    void closeGroup(int at)
    {
        if (m_open < 0) {
            add(at, 1, QueryTokenKind::GroupClose, {}, true);
            return;
        }
        // `{}` or `{a ~}`: the group ends where a term is still expected.
        add(at, 1, QueryTokenKind::GroupClose);
        if (m_expectTerm) {
            incomplete(m_spans.size() - 1);
            incomplete(m_open);
        }
        if (m_pendingOr >= 0)
            incomplete(m_pendingOr);
        m_open = -1;
        m_pendingOr = -1;
        m_expectTerm = false;
    }

    void term(int from, int to)
    {
        if (from >= to)
            return;
        const bool inGroup = m_open >= 0;
        int p = from;
        if (m_text.at(p) == u'~') {
            // Inside a group a `~` separates terms; outside one it marks a loose OR term.
            const bool bad = inGroup && m_expectTerm;
            add(p, 1, QueryTokenKind::Or, {}, bad);
            ++p;
            if (inGroup) {
                m_expectTerm = true;
                m_pendingOr = bad ? -1 : int(m_spans.size()) - 1;
            }
            if (p == to) {
                if (!inGroup) // a standalone `~` outside braces joins nothing
                    m_spans.last().invalid = true;
                return;
            }
        }
        const int negation = p;
        if (m_text.at(p) == u'-')
            ++p;
        const QStringView name = QStringView(m_text).mid(p, to - p);
        if (name.isEmpty()) {
            // A bare `-` (or `~-`): ignored by the plain search, broken inside an OR term.
            const bool bad = inGroup || p - from > 1 || m_text.at(from) == u'~';
            add(negation, p - negation, QueryTokenKind::Negation, {}, bad);
            if (bad && from < negation)
                m_spans[m_spans.size() - 2].invalid = true;
            return;
        }
        add(negation, p - negation, QueryTokenKind::Negation);

        bool bad = name.contains(u'{') || name.contains(u'}') || (m_local && unsupportedLocally(name));
        if (inGroup) {
            if (!m_expectTerm)
                bad = true; // `{a b}`: two terms without a `~`
            m_expectTerm = false;
            m_pendingOr = -1;
        }
        const qsizetype colon = metaColon(name);
        if (colon >= 0)
            meta(p, to, int(colon), bad);
        else
            tag(p, to, name.toString(), bad);
    }

    void meta(int from, int to, int colon, bool bad)
    {
        add(from, colon, QueryTokenKind::MetaKey, {}, bad);
        int p = from + colon;
        int op = p + 1;
        while (op < to && (m_text.at(op) == u'<' || m_text.at(op) == u'>' || m_text.at(op) == u'='))
            ++op;
        add(p, op - p, QueryTokenKind::MetaOperator, {}, bad);
        p = op;
        // `a..b` ranges: the `..` is an operator.
        while (p < to) {
            const qsizetype dots = m_text.indexOf(QStringLiteral(".."), p);
            const int stop = dots < 0 || dots >= to ? to : int(dots);
            add(p, stop - p, QueryTokenKind::MetaValue, {}, bad);
            if (stop == to)
                break;
            add(stop, 2, QueryTokenKind::MetaOperator, {}, bad);
            p = stop + 2;
        }
    }

    void tag(int from, int to, const QString &name, bool bad)
    {
        int p = from;
        while (p < to) {
            int stop = p;
            while (stop < to && m_text.at(stop) != u'*')
                ++stop;
            add(p, stop - p, QueryTokenKind::Tag, name, bad);
            if (stop < to)
                add(stop, 1, QueryTokenKind::Wildcard, {}, bad);
            p = stop + 1;
        }
    }

    const QString &m_text;
    const bool m_local;
    QList<QuerySpan> m_spans;
    int m_open = -1;        ///< span index of the open group's `{`
    int m_pendingOr = -1;   ///< span index of a group's `~` still waiting for its term
    bool m_expectTerm = false;
};
} // namespace

bool isQueryMetaKey(QStringView key)
{
    static const QStringList keys = {
        QStringLiteral("rating"), QStringLiteral("score"),  QStringLiteral("id"),
        QStringLiteral("date"),   QStringLiteral("sort"),   QStringLiteral("order"),
        QStringLiteral("width"),  QStringLiteral("height"), QStringLiteral("md5"),
        QStringLiteral("user"),   QStringLiteral("fav"),    QStringLiteral("pool"),
        QStringLiteral("parent"), QStringLiteral("source"), QStringLiteral("filetype"),
        QStringLiteral("ratio"),  QStringLiteral("favcount"), QStringLiteral("updated"),
        QStringLiteral("status"), QStringLiteral("title"),
    };
    for (const QString &k : keys)
        if (key.compare(k, Qt::CaseInsensitive) == 0)
            return true;
    return false;
}

bool isLocalQueryMetaKey(QStringView key)
{
    static const QStringList keys = {QStringLiteral("rating"), QStringLiteral("score"),
                                     QStringLiteral("width"),  QStringLiteral("height"),
                                     QStringLiteral("id"),     QStringLiteral("md5")};
    for (const QString &k : keys)
        if (key.compare(k, Qt::CaseInsensitive) == 0)
            return true;
    return false;
}

bool isGroupingTerm(QStringView term)
{
    int open = 0;
    bool any = false, unbalanced = false, onlyParentheses = true, word = false, letter = false;
    bool wrapped = term.startsWith(u'(') && term.endsWith(u')');
    for (qsizetype i = 0; i < term.size(); ++i) {
        const QChar c = term.at(i);
        if (c == u'(') {
            any = true;
            ++open;
        } else if (c == u')') {
            any = true;
            unbalanced |= --open < 0;
            wrapped &= open > 0 || i == term.size() - 1;
        } else {
            onlyParentheses = false;
            word |= c.isLetterOrNumber();
            letter |= c.isLetter();
        }
    }
    return any && (onlyParentheses || (word && (unbalanced || open != 0)) ||
                   (wrapped && letter));
}

QList<QuerySpan> tokenizeQuery(const QString &text, bool local)
{
    return Tokenizer(text, local).run();
}

QueryWord queryWordAt(const QString &text, int cursor)
{
    QueryWord out;
    const int n = int(text.size());
    cursor = std::clamp(cursor, 0, n);
    int start = cursor;
    while (start > 0 && !text.at(start - 1).isSpace())
        --start;
    int end = cursor;
    while (end < n && !text.at(end).isSpace())
        ++end;
    out.start = start;
    out.end = end;
    int nameFrom = start;
    while (nameFrom < end && isPrefixMark(text.at(nameFrom)))
        ++nameFrom;
    int nameTo = end;
    while (nameTo > nameFrom && text.at(nameTo - 1) == u'}')
        --nameTo;
    out.prefix = text.mid(start, nameFrom - start);
    out.name = text.mid(nameFrom, nameTo - nameFrom);
    out.closing = text.mid(nameTo, end - nameTo);
    out.typed = text.mid(nameFrom, std::clamp(cursor, nameFrom, nameTo) - nameFrom);
    return out;
}

namespace
{
/// True when `cursor` sits inside a `{`: the nearest brace before it is an opening one.
bool insideGroup(const QString &text, int cursor)
{
    for (int i = cursor - 1; i >= 0; --i) {
        if (text.at(i) == u'}')
            return false;
        if (text.at(i) == u'{')
            return true;
    }
    return false;
}

bool isQueryMark(const QString &piece)
{
    return piece == u"{" || piece == u"}" || piece == u"~";
}
} // namespace

QueryEdit replaceQueryWord(const QString &text, int cursor, const QString &name)
{
    const QueryWord word = queryWordAt(text, cursor);
    const QString replaced = text.left(word.start) + word.prefix + name + word.closing + text.mid(word.end);
    const int afterName = int(word.start + word.prefix.size() + name.size());
    if (const auto moved = advanceQueryGroup(replaced, afterName); moved && moved->cursor != afterName)
        return *moved;
    const int wordEnd = int(afterName + word.closing.size());
    QString rest = replaced.mid(wordEnd);
    if (rest.startsWith(u' '))
        rest.remove(0, 1);
    return {replaced.left(wordEnd) + u' ' + rest, wordEnd + 1};
}

std::optional<QueryEdit> openQueryGroup(const QString &text, int cursor)
{
    if (cursor < 0 || cursor > text.size())
        return std::nullopt;
    if (cursor < text.size() && !text.at(cursor).isSpace())
        return std::nullopt;
    return QueryEdit{text.left(cursor) + QStringLiteral("{ ~ }") + text.mid(cursor), cursor + 1};
}

std::optional<QueryEdit> advanceQueryGroup(const QString &text, int cursor)
{
    if (cursor <= 0 || cursor > text.size() || !insideGroup(text, cursor))
        return std::nullopt;
    const QStringView before = QStringView(text).left(cursor);
    const QStringView after = QStringView(text).mid(cursor);
    if (after.startsWith(u" ~ ")) {
        if (before.endsWith(u'{'))
            return QueryEdit{text, cursor}; // first slot still empty
        return QueryEdit{text, cursor + 3};
    }
    if (after.startsWith(u'}')) {
        if (before.endsWith(u"~ ") || before.endsWith(u'{'))
            return QueryEdit{text, cursor}; // second slot still empty
        const int past = cursor + 1;
        if (past < text.size() && text.at(past) == u' ')
            return QueryEdit{text, past + 1};
        return QueryEdit{text.left(past) + u' ' + text.mid(past), past + 1};
    }
    return std::nullopt;
}

std::optional<QueryEdit> wrapQueryGroup(const QString &text, int selectionStart, int selectionEnd)
{
    const int n = int(text.size());
    int from = std::clamp(std::min(selectionStart, selectionEnd), 0, n);
    int to = std::clamp(std::max(selectionStart, selectionEnd), 0, n);
    // Widen to whole words.
    while (from > 0 && !text.at(from - 1).isSpace())
        --from;
    while (to < n && !text.at(to).isSpace())
        ++to;
    QStringList terms;
    for (const QString &piece : queryPieces(text.mid(from, to - from))) {
        QString term = piece;
        while (term.startsWith(u'~'))
            term.remove(0, 1);
        if (term.isEmpty() || term == u"{" || term == u"}")
            continue;
        terms.append(term);
    }
    if (terms.isEmpty())
        return std::nullopt;
    if (terms.size() == 1) {
        const QString group = u'{' + terms.first() + QStringLiteral(" ~ }");
        return QueryEdit{text.left(from) + group + text.mid(to), int(from + group.size() - 1)};
    }
    const QString group = u'{' + terms.join(QStringLiteral(" ~ ")) + u'}';
    return QueryEdit{text.left(from) + group + text.mid(to), int(from + group.size())};
}

std::optional<QueryEdit> removeEmptyQueryGroup(const QString &text, int cursor)
{
    if (cursor <= 0 || cursor > text.size() || text.at(cursor - 1) != u'{' ||
        !QStringView(text).mid(cursor).startsWith(u" ~ }"))
        return std::nullopt;
    return QueryEdit{text.left(cursor - 1) + text.mid(cursor + 4), cursor - 1};
}

QStringList queryPieces(const QString &query)
{
    QStringList out;
    const int n = int(query.size());
    int i = 0;
    while (i < n) {
        while (i < n && query.at(i).isSpace())
            ++i;
        int end = i;
        while (end < n && !query.at(end).isSpace())
            ++end;
        int start = i;
        int stop = end;
        while (start < stop && query.at(start) == u'{')
            out.append(QStringLiteral("{")), ++start;
        int closing = 0;
        while (stop > start && query.at(stop - 1) == u'}')
            ++closing, --stop;
        if (stop > start)
            out.append(query.mid(start, stop - start));
        for (int c = 0; c < closing; ++c)
            out.append(QStringLiteral("}"));
        i = end;
    }
    return out;
}

QString tidyQueryGroups(const QString &query)
{
    QStringList list = queryPieces(query);

    // Tidy until stable: a "~" needs a term (or group) on both sides; "{}" groups are empty.
    bool changed = true;
    while (changed) {
        changed = false;
        QStringList next;
        for (int i = 0; i < list.size(); ++i) {
            const QString &piece = list.at(i);
            if (piece == u"~") {
                const QString prev = next.isEmpty() ? QString() : next.last();
                const QString after = i + 1 < list.size() ? list.at(i + 1) : QString();
                if (prev.isEmpty() || prev == u"{" || prev == u"~" || after.isEmpty() ||
                    after == u"}" || after == u"~") {
                    changed = true;
                    continue;
                }
            }
            if (piece == u"}" && !next.isEmpty() && next.last() == u"{") {
                next.removeLast();
                changed = true;
                continue;
            }
            // A group left with a single term is just that term ("{a}" -> "a").
            if (piece == u"}" && next.size() >= 2 && !isQueryMark(next.last()) &&
                next.at(next.size() - 2) == u"{") {
                const QString term = next.takeLast();
                next.last() = term;
                changed = true;
                continue;
            }
            next.append(piece);
        }
        list = next;
    }

    // Glue braces back onto their neighbouring terms ("{a ~ b}").
    QString out;
    for (int i = 0; i < list.size(); ++i) {
        const QString &piece = list.at(i);
        const bool glue = !out.isEmpty() && (out.endsWith(QLatin1Char('{')) || piece == u"}");
        if (!out.isEmpty() && !glue)
            out += QLatin1Char(' ');
        out += piece;
    }
    return out;
}

QString leadingQueryTag(const QString &query)
{
    const QString trimmed = query.trimmed();
    const QueryWord word = queryWordAt(trimmed, 0);
    if (word.name.isEmpty() || metaColon(word.name) >= 0)
        return {};
    return word.name;
}

} // namespace panbooru::core
