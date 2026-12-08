#include "query.h"

#include "core/querytokens.h"

#include <QByteArray>
#include <QLocale>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace panbooru::backend::library
{
namespace
{
// ECMAScript WhiteSpace and LineTerminator (what `\s` and `String.prototype.trim` use).
bool jsSpace(QChar c)
{
    const ushort u = c.unicode();
    switch (u) {
    case 0x09: case 0x0a: case 0x0b: case 0x0c: case 0x0d: case 0x20: case 0xa0: case 0x1680:
    case 0x2028: case 0x2029: case 0x202f: case 0x205f: case 0x3000: case 0xfeff:
        return true;
    default:
        return u >= 0x2000 && u <= 0x200a;
    }
}
} // namespace

const QStringList &ratingOrder()
{
    static const QStringList order = {QStringLiteral("general"), QStringLiteral("sensitive"),
                                      QStringLiteral("questionable"), QStringLiteral("explicit")};
    return order;
}

static QStringList chosenRatings(const QStringList &selected)
{
    QStringList chosen;
    for (const QString &rating : ratingOrder())
        if (selected.contains(rating))
            chosen.append(rating);
    return chosen;
}

bool ratingsOpen(const QStringList &selected)
{
    const int n = int(chosenRatings(selected).size());
    return n == 0 || n == ratingOrder().size();
}

QString compileRatingTags(const QStringList &selected)
{
    const QStringList chosen = chosenRatings(selected);
    if (chosen.isEmpty() || chosen.size() == ratingOrder().size())
        return {};
    if (chosen.size() == 1)
        return QStringLiteral("rating:") + chosen.first();
    QStringList out;
    const QStringList order = ratingOrder();
    for (auto it = order.crbegin(); it != order.crend(); ++it)
        if (!chosen.contains(*it))
            out.append(QStringLiteral("-rating:") + *it);
    return out.join(QLatin1Char(' '));
}

QStringList splitQuery(const QString &query)
{
    QStringList tokens;
    QString current;
    for (QChar c : query) {
        if (jsSpace(c)) {
            if (!current.isEmpty())
                tokens.append(std::exchange(current, QString()));
        } else {
            current.append(c);
        }
    }
    if (!current.isEmpty())
        tokens.append(current);
    return tokens;
}

QString unsupportedExplanation()
{
    return QStringLiteral("Local search does not support parentheses, or, date:, sort:, user:, fav: "
                          "or pool:. For either of two tags, write {a ~ b}. Posted dates only filter "
                          "exploration.");
}

QString malformedGroupExplanation()
{
    return QStringLiteral("Local search could not read this OR group. Write it as {a ~ b ~ c}: "
                          "terms separated by ~, one level of braces.");
}

QString malformedValueExplanation(const QString &term)
{
    const QString key = term.section(u':', 0, 0).toLower();
    QString hint;
    if (key == QLatin1String("rating"))
        hint = QStringLiteral("Ratings are general, sensitive, questionable or explicit.");
    else if (key == QLatin1String("md5"))
        hint = QStringLiteral("Write an MD5 as md5:<hex digits>, or md5:<prefix>* for its start.");
    else
        hint = QStringLiteral("Compare numbers like score:>=10, width:<1000 or id:12345.");
    return QStringLiteral("Local search could not read %1. %2").arg(term, hint);
}

bool unsupportedQuery(const QString &query)
{
    for (QChar c : query)
        if (c == u'(' || c == u')')
            return true;
    for (const QString &token : splitQuery(query)) {
        QStringView name(token);
        while (!name.isEmpty() && (name.front() == u'{' || name.front() == u'~' || name.front() == u'-'))
            name = name.mid(1);
        while (!name.isEmpty() && name.back() == u'}')
            name.chop(1);
        if (name.compare(u"or", Qt::CaseInsensitive) == 0)
            return true;
        const qsizetype colon = name.indexOf(u':');
        if (colon > 0 && core::isQueryMetaKey(name.left(colon)) &&
            !core::isLocalQueryMetaKey(name.left(colon)))
            return true;
    }
    return false;
}

QString md5FromFileUrl(const QString &fileUrl)
{
    QStringView path(fileUrl);
    const qsizetype cut = path.indexOf(u'?');
    if (cut >= 0)
        path = path.left(cut);
    QStringView file = path.mid(path.lastIndexOf(u'/') + 1);
    const qsizetype dot = file.indexOf(u'.');
    if (dot >= 0)
        file = file.left(dot);
    if (file.size() != 32)
        return {};
    for (QChar c : file)
        if (!c.isDigit() && !(c.toLower() >= u'a' && c.toLower() <= u'f'))
            return {};
    return file.toString().toLower();
}

namespace
{
using Kind = QueryTerm::Kind;

/// `*` matches any run of characters; nothing else is special. Case-sensitive, like exact tags.
bool globMatch(QStringView pattern, QStringView text)
{
    const qsizetype star = pattern.indexOf(u'*');
    if (star < 0)
        return pattern == text;
    if (!text.startsWith(pattern.left(star)))
        return false;
    QStringView rest = pattern.mid(star + 1);
    QStringView subject = text.mid(star);
    // Each later piece must appear in order; the last must end the text.
    while (true) {
        const qsizetype next = rest.indexOf(u'*');
        if (next < 0)
            return subject.size() >= rest.size() && subject.endsWith(rest);
        const QStringView piece = rest.left(next);
        const qsizetype at = subject.indexOf(piece);
        if (at < 0)
            return false;
        subject = subject.mid(at + piece.size());
        rest = rest.mid(next + 1);
    }
}

QString ratingValue(const QString &value)
{
    const QString v = value.toLower();
    if (v == u"general" || v == u"g" || v == u"safe")
        return QStringLiteral("general");
    if (v == u"sensitive" || v == u"s")
        return QStringLiteral("sensitive");
    if (v == u"questionable" || v == u"q")
        return QStringLiteral("questionable");
    if (v == u"explicit" || v == u"e")
        return QStringLiteral("explicit");
    return {};
}

/// Parses one term (without its group marks). `*bad` is set to the term when its meta-tag value
/// cannot be read.
QueryTerm termOf(const QString &text, QString *bad)
{
    QueryTerm term;
    term.negated = text.startsWith(u'-');
    term.name = term.negated ? text.mid(1) : text;
    const qsizetype colon = term.name.indexOf(u':');
    const QString key = colon > 0 ? term.name.left(colon).toLower() : QString();
    if (colon <= 0 || !core::isLocalQueryMetaKey(key)) {
        term.kind = term.name.contains(u'*') ? Kind::Pattern : Kind::Tag;
        return term;
    }
    const QString value = term.name.mid(colon + 1);
    if (key == u"rating") {
        term.kind = Kind::Rating;
        term.text = ratingValue(value);
        if (term.text.isEmpty())
            *bad = term.name;
        return term;
    }
    if (key == u"md5") {
        term.kind = Kind::Md5;
        term.text = value.toLower();
        bool ok = !term.text.isEmpty();
        for (QChar c : term.text)
            ok = ok && (c.isDigit() || (c >= u'a' && c <= u'f') || c == u'*');
        if (!ok)
            *bad = term.name;
        return term;
    }
    term.kind = key == u"score" ? Kind::Score : key == u"width" ? Kind::Width
              : key == u"height" ? Kind::Height : Kind::Id;
    static const QStringList ops = {QStringLiteral(">="), QStringLiteral("<="), QStringLiteral(">"),
                                    QStringLiteral("<"), QStringLiteral("=")};
    QString rest = value;
    term.op = QStringLiteral("=");
    for (const QString &op : ops) {
        if (rest.startsWith(op)) {
            term.op = op;
            rest = rest.mid(op.size());
            break;
        }
    }
    bool ok = false;
    term.number = rest.toDouble(&ok);
    if (!ok || !std::isfinite(term.number))
        *bad = term.name;
    return term;
}

bool compare(const std::optional<double> &value, const QString &op, double number)
{
    if (!value)
        return false;
    const double v = *value;
    if (op == u">=")
        return v >= number;
    if (op == u"<=")
        return v <= number;
    if (op == u">")
        return v > number;
    if (op == u"<")
        return v < number;
    return v == number;
}

bool termMatches(const QueryTerm &term, const MatchCandidate &post)
{
    switch (term.kind) {
    case Kind::Tag: return post.tags.contains(term.name);
    case Kind::Pattern:
        return std::any_of(post.tags.cbegin(), post.tags.cend(),
                           [&](const QString &tag) { return globMatch(term.name, tag); });
    case Kind::Rating: return post.rating.compare(term.text, Qt::CaseInsensitive) == 0;
    case Kind::Score: return compare(post.score, term.op, term.number);
    case Kind::Width: return compare(post.width, term.op, term.number);
    case Kind::Height: return compare(post.height, term.op, term.number);
    case Kind::Id: return compare(post.id, term.op, term.number);
    case Kind::Md5: return !post.md5.isEmpty() && globMatch(term.text, post.md5);
    }
    return false;
}
} // namespace

LocalQuery parseLocalQuery(const QString &query)
{
    LocalQuery out;
    if (unsupportedQuery(query)) {
        out.explanation = unsupportedExplanation();
        return out;
    }
    auto malformed = [&] {
        out.groups.clear();
        out.explanation = malformedGroupExplanation();
        return out;
    };
    QString bad; // a meta-tag value that cannot be read
    QList<QueryTerm> loose; // `~a ~b` outside braces
    QList<QueryTerm> group;
    bool inGroup = false;
    bool expectTerm = false; // inside a group: at its start or right after a `~`
    for (const QString &token : splitQuery(query)) {
        int from = 0;
        int to = int(token.size());
        int opens = 0;
        int closes = 0;
        while (from < to && token.at(from) == u'{')
            ++opens, ++from;
        while (to > from && token.at(to - 1) == u'}')
            ++closes, --to;
        QString core = token.mid(from, to - from);
        if (opens > 1 || closes > 1 || core.contains(u'{') || core.contains(u'}'))
            return malformed();
        if (opens) {
            if (inGroup)
                return malformed();
            inGroup = true;
            expectTerm = true;
            group.clear();
        }
        if (!core.isEmpty()) {
            if (inGroup) {
                if (core.startsWith(u'~')) {
                    if (expectTerm)
                        return malformed();
                    expectTerm = true;
                    core.remove(0, 1);
                }
                if (!core.isEmpty()) {
                    const QueryTerm term = termOf(core, &bad);
                    if (!expectTerm || term.name.isEmpty())
                        return malformed();
                    group.append(term);
                    expectTerm = false;
                }
            } else if (core.startsWith(u'~')) {
                const QueryTerm term = termOf(core.mid(1), &bad);
                if (term.name.isEmpty())
                    return malformed();
                loose.append(term);
            } else {
                const QueryTerm term = termOf(core, &bad);
                if (!term.name.isEmpty()) // a lone "-" is ignored, as in the legacy matcher
                    out.groups.append({term});
            }
        }
        if (closes) {
            if (!inGroup || expectTerm)
                return malformed();
            out.groups.append(group);
            inGroup = false;
        }
    }
    if (inGroup)
        return malformed();
    if (!bad.isEmpty()) {
        out.groups.clear();
        out.explanation = malformedValueExplanation(bad);
        return out;
    }
    if (!loose.isEmpty())
        out.groups.append(loose);
    return out;
}

MatchOutcome matchSavedPosts(const QList<MatchCandidate> &posts, const QString &query,
                             const QStringList &ratings)
{
    MatchOutcome out;
    const LocalQuery parsed = parseLocalQuery(query);
    if (!parsed.explanation.isEmpty()) {
        out.explanation = parsed.explanation;
        return out;
    }
    const bool open = ratingsOpen(ratings);
    const QSet<QString> chosen = [&] {
        const QStringList list = chosenRatings(ratings);
        return QSet<QString>(list.cbegin(), list.cend());
    }();
    for (int i = 0; i < posts.size(); ++i) {
        const MatchCandidate &post = posts.at(i);
        if (!open && !chosen.contains(post.rating))
            continue;
        const bool all = std::all_of(parsed.groups.cbegin(), parsed.groups.cend(), [&](const QList<QueryTerm> &group) {
            return std::any_of(group.cbegin(), group.cend(), [&](const QueryTerm &term) {
                return termMatches(term, post) != term.negated;
            });
        });
        if (all)
            out.indexes.append(i);
    }
    return out;
}

QString jsQuote(const QString &text)
{
    QString out;
    out.reserve(text.size() + 2);
    out.append(u'"');
    const int n = int(text.size());
    for (int i = 0; i < n; ++i) {
        const QChar c = text.at(i);
        const ushort u = c.unicode();
        switch (u) {
        case '"': out.append(QLatin1String("\\\"")); continue;
        case '\\': out.append(QLatin1String("\\\\")); continue;
        case '\b': out.append(QLatin1String("\\b")); continue;
        case '\f': out.append(QLatin1String("\\f")); continue;
        case '\n': out.append(QLatin1String("\\n")); continue;
        case '\r': out.append(QLatin1String("\\r")); continue;
        case '\t': out.append(QLatin1String("\\t")); continue;
        default: break;
        }
        bool lone = false;
        if (c.isHighSurrogate()) {
            if (i + 1 < n && text.at(i + 1).isLowSurrogate()) {
                out.append(c);
                out.append(text.at(++i));
                continue;
            }
            lone = true;
        } else if (c.isLowSurrogate()) {
            lone = true;
        }
        if (u < 0x20 || lone)
            out.append(QStringLiteral("\\u%1").arg(u, 4, 16, QLatin1Char('0')));
        else
            out.append(c);
    }
    out.append(u'"');
    return out;
}

QString jsNumber(double value)
{
    if (value == 0)
        return QStringLiteral("0");
    const bool negative = value < 0;
    // Shortest round-trip digits, e.g. "1.5e+00" -> digits "15", exponent 0.
    const QByteArray sci = QByteArray::number(std::fabs(value), 'e', QLocale::FloatingPointShortest);
    const int ePos = int(sci.indexOf('e'));
    QByteArray digits = sci.left(ePos);
    digits.remove(digits.indexOf('.') < 0 ? digits.size() : digits.indexOf('.'), 1);
    const int exponent = sci.mid(ePos + 1).toInt();
    const int k = int(digits.size());
    const int n = exponent + 1; // value = 0.digits * 10^n
    QString out;
    if (k <= n && n <= 21) {
        out = QString::fromLatin1(digits) + QString(n - k, u'0');
    } else if (0 < n && n <= 21) {
        out = QString::fromLatin1(digits.left(n)) + u'.' + QString::fromLatin1(digits.mid(n));
    } else if (-6 < n && n <= 0) {
        out = QStringLiteral("0.") + QString(-n, u'0') + QString::fromLatin1(digits);
    } else {
        const int e = n - 1;
        const QString sign = e < 0 ? QStringLiteral("-") : QStringLiteral("+");
        out = QString::fromLatin1(digits.left(1));
        if (k > 1)
            out += u'.' + QString::fromLatin1(digits.mid(1));
        out += u'e' + sign + QString::number(std::abs(e));
    }
    return negative ? u'-' + out : out;
}

} // namespace panbooru::backend::library
