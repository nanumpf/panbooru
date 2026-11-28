#include "query.h"

#include <QByteArray>
#include <QLocale>
#include <QSet>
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
    return QStringLiteral("Local search does not support grouping, or, score:, id:, or date:. "
                          "Posted dates only filter exploration.");
}

bool unsupportedQuery(const QString &query)
{
    for (QChar c : query)
        if (c == u'(' || c == u')' || c == u'{' || c == u'}')
            return true;
    for (const QString &token : splitQuery(query)) {
        const QString name = (token.startsWith(u'-') ? token.mid(1) : token).toLower();
        if (name == QLatin1String("or") || name.startsWith(QLatin1String("score:")) ||
            name.startsWith(QLatin1String("id:")) || name.startsWith(QLatin1String("date:")))
            return true;
    }
    return false;
}

MatchOutcome matchSavedPosts(const QList<MatchCandidate> &posts, const QString &query,
                             const QStringList &ratings)
{
    MatchOutcome out;
    if (unsupportedQuery(query)) {
        out.explanation = unsupportedExplanation();
        return out;
    }
    const QStringList tokens = splitQuery(query);
    const bool open = ratingsOpen(ratings);
    const QSet<QString> chosen = [&] {
        const QStringList list = chosenRatings(ratings);
        return QSet<QString>(list.cbegin(), list.cend());
    }();
    for (int i = 0; i < posts.size(); ++i) {
        const MatchCandidate &post = posts.at(i);
        if (!open && !chosen.contains(post.rating))
            continue;
        bool all = true;
        for (const QString &token : tokens) {
            const bool excluded = token.startsWith(u'-');
            const QString name = excluded ? token.mid(1) : token;
            if (name.isEmpty())
                continue;
            const bool present = post.tags.contains(name);
            if (excluded ? present : !present) {
                all = false;
                break;
            }
        }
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
