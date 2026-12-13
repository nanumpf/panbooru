#include "downloadquery.h"

#include "core/filenametemplate.h"

#include <QRegularExpression>
#include <QStringList>

namespace panbooru::core
{

namespace
{
bool sortTerm(const QString &term)
{
    QString core = term;
    while (core.startsWith(u'{') || core.startsWith(u'-'))
        core.remove(0, 1);
    while (core.endsWith(u'}'))
        core.chop(1);
    const QString lower = core.toLower();
    return lower.startsWith(QLatin1String("sort:")) || lower.startsWith(QLatin1String("order:"));
}
} // namespace

QString stripSortTerms(const QString &query)
{
    static const QRegularExpression space(QStringLiteral("\\s+"));
    const QStringList terms = query.split(space, Qt::SkipEmptyParts);
    QStringList out;
    bool dropNextOr = false;
    for (const QString &term : terms) {
        if (term == QLatin1String("~") && dropNextOr) {
            dropNextOr = false;
            continue;
        }
        dropNextOr = false;
        if (!sortTerm(term)) {
            out << term;
            continue;
        }
        // Keep the braces a term carried, and the group's `~` stays balanced.
        if (term.startsWith(u'{'))
            out << QStringLiteral("{");
        if (!out.isEmpty() && out.last() == QLatin1String("~"))
            out.removeLast();
        else
            dropNextOr = true;
        if (term.endsWith(u'}')) {
            if (!out.isEmpty() && !out.last().endsWith(u'}'))
                out.last().append(u'}');
            else
                out << QStringLiteral("}");
        }
    }
    QString joined = out.join(u' ');
    joined.replace(QStringLiteral("{ "), QStringLiteral("{"));
    return joined.trimmed();
}

QString batchTags(const QString &frozen, std::optional<qint64> fromId, std::optional<qint64> toId,
                  std::optional<qint64> below)
{
    QStringList parts;
    if (!frozen.trimmed().isEmpty())
        parts << frozen.trimmed();
    if (fromId)
        parts << QStringLiteral("id:>=%1").arg(*fromId);
    std::optional<qint64> upper = toId;
    if (below && (!upper || *below < *upper))
        upper = below;
    if (upper)
        parts << QStringLiteral("id:<%1").arg(*upper);
    parts << QStringLiteral("sort:id:desc");
    return parts.join(u' ');
}

QString downloadFolderName(const QString &nameOrQuery)
{
    QString name = safeFileStem(nameOrQuery.simplified(), QStringLiteral("download"));
    if (name.size() > 80)
        name = safeFileStem(name.left(80), QStringLiteral("download"));
    return name;
}

} // namespace panbooru::core
