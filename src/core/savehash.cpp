#include "core/savehash.h"

#include "core/numberformat.h"
#include "core/sha.h"

#include <algorithm>

namespace panbooru::core
{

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
        case '"':
            out.append(QLatin1String("\\\""));
            continue;
        case '\\':
            out.append(QLatin1String("\\\\"));
            continue;
        case '\b':
            out.append(QLatin1String("\\b"));
            continue;
        case '\f':
            out.append(QLatin1String("\\f"));
            continue;
        case '\n':
            out.append(QLatin1String("\\n"));
            continue;
        case '\r':
            out.append(QLatin1String("\\r"));
            continue;
        case '\t':
            out.append(QLatin1String("\\t"));
            continue;
        default:
            break;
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

QStringList sortedTags(const QStringList &tags)
{
    QStringList sorted = tags;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const QString &a, const QString &b) { return QString::compare(a, b) < 0; });
    return sorted;
}

QString jsonStringArray(const QStringList &values)
{
    QStringList quoted;
    for (const QString &v : values)
        quoted.append(jsQuote(v));
    return QLatin1Char('[') + quoted.join(QLatin1Char(',')) + QLatin1Char(']');
}

QString metadataHash(const QString &source, const QString &remoteId, const QStringList &tags,
                     double width, double height, const QString &canonicalUrl)
{
    const QString canonical = QStringLiteral("[") + jsQuote(source) + u',' + jsQuote(remoteId) +
                              u',' + jsonStringArray(sortedTags(tags)) + u',' +
                              jsNumberString(width) + u',' + jsNumberString(height) + u',' +
                              jsQuote(canonicalUrl) + u']';
    return QString::fromLatin1(sha256(canonical.toUtf8()).toHex());
}

} // namespace panbooru::core
