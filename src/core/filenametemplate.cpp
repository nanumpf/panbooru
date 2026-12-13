#include "filenametemplate.h"

#include <QSet>

namespace panbooru::core
{

namespace
{
const QStringList &tagTokens()
{
    static const QStringList names{QStringLiteral("artist"), QStringLiteral("character"),
                                   QStringLiteral("copyright"), QStringLiteral("meta"),
                                   QStringLiteral("general")};
    return names;
}

const QStringList &plainTokens()
{
    static const QStringList names{QStringLiteral("id"),    QStringLiteral("md5"),
                                   QStringLiteral("ext"),   QStringLiteral("rating"),
                                   QStringLiteral("score"), QStringLiteral("width"),
                                   QStringLiteral("height")};
    return names;
}

bool positiveInt(const QString &text, int *out)
{
    bool ok = false;
    const int v = text.toInt(&ok);
    if (!ok || v < 1)
        return false;
    *out = v;
    return true;
}

QString parseToken(const QString &body, TemplateToken *token)
{
    const QStringList pieces = body.split(u':');
    token->name = pieces.first().trimmed();
    if (!plainTokens().contains(token->name) && !tagTokens().contains(token->name))
        return QStringLiteral("Unknown token {%1}").arg(token->name);
    for (qsizetype i = 1; i < pieces.size(); ++i) {
        const QString &option = pieces.at(i);
        const qsizetype eq = option.indexOf(u'=');
        const QString key = eq < 0 ? option : option.left(eq);
        const QString value = eq < 0 ? QString() : option.mid(eq + 1);
        if (key == QLatin1String("n")) {
            if (!positiveInt(value, &token->n))
                return QStringLiteral("{%1}: n must be a number of at least 1").arg(token->name);
        } else if (key == QLatin1String("max")) {
            if (!positiveInt(value, &token->max))
                return QStringLiteral("{%1}: max must be a number of at least 1").arg(token->name);
        } else if (key == QLatin1String("sep") && eq >= 0) {
            token->sep = value;
        } else {
            return QStringLiteral("{%1}: unknown option %2").arg(token->name, key);
        }
    }
    return {};
}

QString number(double value)
{
    return QString::number(value, 'g', 15);
}

QString tokenValue(const TemplateToken &token, const TemplatePost &post)
{
    QString value;
    if (tagTokens().contains(token.name)) {
        QStringList tags = post.tags.value(token.name);
        if (token.n > 0 && tags.size() > token.n)
            tags = tags.mid(0, token.n);
        value = tags.join(token.sep);
    } else if (token.name == QLatin1String("id")) {
        value = post.id;
    } else if (token.name == QLatin1String("md5")) {
        value = post.md5;
    } else if (token.name == QLatin1String("ext")) {
        value = post.ext;
    } else if (token.name == QLatin1String("rating")) {
        value = post.rating;
    } else if (token.name == QLatin1String("score")) {
        value = number(post.score);
    } else if (token.name == QLatin1String("width")) {
        value = number(post.width);
    } else if (token.name == QLatin1String("height")) {
        value = number(post.height);
    }
    if (token.max > 0 && value.size() > token.max)
        value.truncate(token.max);
    return value;
}

bool isExt(const TemplatePart &part)
{
    return part.isToken && part.token.name == QLatin1String("ext");
}

bool reservedDeviceName(const QString &stem)
{
    static const QSet<QString> names = [] {
        QSet<QString> s{QStringLiteral("CON"), QStringLiteral("PRN"), QStringLiteral("AUX"),
                        QStringLiteral("NUL")};
        for (int i = 1; i <= 9; ++i) {
            s.insert(QStringLiteral("COM%1").arg(i));
            s.insert(QStringLiteral("LPT%1").arg(i));
        }
        return s;
    }();
    const qsizetype dot = stem.indexOf(u'.');
    return names.contains((dot < 0 ? stem : stem.left(dot)).toUpper());
}

QString trimSpacesAndDots(const QString &text)
{
    qsizetype start = 0;
    qsizetype end = text.size();
    auto trimmable = [](QChar c) { return c == u' ' || c == u'.'; };
    while (start < end && trimmable(text.at(start)))
        ++start;
    while (end > start && trimmable(text.at(end - 1)))
        --end;
    return text.mid(start, end - start);
}

/// The longest prefix of `text` that fits in `bytes` UTF-8 bytes, cut between code points.
QString cutToBytes(const QString &text, int bytes)
{
    int used = 0;
    qsizetype i = 0;
    while (i < text.size()) {
        const bool pair = text.at(i).isHighSurrogate() && i + 1 < text.size() &&
                          text.at(i + 1).isLowSurrogate();
        const qsizetype length = pair ? 2 : 1;
        const int size = int(text.mid(i, length).toUtf8().size());
        if (used + size > bytes)
            break;
        used += size;
        i += length;
    }
    return text.left(i);
}
} // namespace

ParsedTemplate parseTemplate(const QString &text)
{
    ParsedTemplate out;
    if (text.trimmed().isEmpty()) {
        out.error = QStringLiteral("The template is empty");
        return out;
    }
    QString literal;
    qsizetype i = 0;
    while (i < text.size()) {
        const QChar c = text.at(i);
        if (c != u'{') {
            literal.append(c);
            ++i;
            continue;
        }
        const qsizetype close = text.indexOf(u'}', i + 1);
        if (close < 0) {
            out.error = QStringLiteral("A { is not closed");
            return out;
        }
        if (!literal.isEmpty()) {
            out.parts.append(TemplatePart{false, literal, {}});
            literal.clear();
        }
        TemplatePart part;
        part.isToken = true;
        const QString error = parseToken(text.mid(i + 1, close - i - 1), &part.token);
        if (!error.isEmpty()) {
            out.error = error;
            return out;
        }
        if (part.token.name == QLatin1String("id") || part.token.name == QLatin1String("md5"))
            out.unique = true;
        out.parts.append(part);
        i = close + 1;
    }
    if (!literal.isEmpty())
        out.parts.append(TemplatePart{false, literal, {}});
    out.ok = true;
    return out;
}

QString renderFileName(const ParsedTemplate &tpl, const TemplatePost &post)
{
    QList<TemplatePart> parts = tpl.parts;
    // A trailing `{ext}` (and the dot before it) is the extension, added below.
    if (!parts.isEmpty() && isExt(parts.last())) {
        parts.removeLast();
        if (!parts.isEmpty() && !parts.last().isToken && parts.last().text.endsWith(u'.')) {
            parts.last().text.chop(1);
            if (parts.last().text.isEmpty())
                parts.removeLast();
        }
    }
    QStringList values;
    QList<bool> keep;
    for (const TemplatePart &part : parts) {
        values.append(part.isToken ? tokenValue(part.token, post) : part.text);
        keep.append(true);
    }
    for (qsizetype i = 0; i < parts.size(); ++i) {
        if (!parts.at(i).isToken || !values.at(i).isEmpty())
            continue;
        if (i + 2 < parts.size() && !parts.at(i + 1).isToken && parts.at(i + 2).isToken &&
            !isExt(parts.at(i + 2)))
            keep[i + 1] = false;
        else if (i >= 2 && !parts.at(i - 1).isToken && parts.at(i - 2).isToken)
            keep[i - 1] = false;
    }
    QString stem;
    for (qsizetype i = 0; i < parts.size(); ++i)
        if (keep.at(i))
            stem += values.at(i);
    const QString safe = safeFileStem(stem, post.id);
    return post.ext.isEmpty() ? safe : safe + u'.' + post.ext;
}

QString safeFileStem(const QString &stem, const QString &fallback)
{
    QString text = stem.normalized(QString::NormalizationForm_C);
    static const QString unsafe = QStringLiteral("/\\:*?\"<>|");
    for (QChar &c : text)
        if (c.unicode() < 0x20 || c.unicode() == 0x7f || unsafe.contains(c))
            c = u'_';
    text = trimSpacesAndDots(text);
    if (reservedDeviceName(text))
        text.prepend(u'_');
    text = trimSpacesAndDots(cutToBytes(text, kMaxStemBytes));
    if (text.isEmpty())
        return fallback.isEmpty() ? QStringLiteral("file") : fallback;
    return text;
}

QString numberedName(const QString &fileName, int n)
{
    const qsizetype dot = fileName.lastIndexOf(u'.');
    if (dot <= 0)
        return QStringLiteral("%1 (%2)").arg(fileName).arg(n);
    return QStringLiteral("%1 (%2)%3").arg(fileName.left(dot)).arg(n).arg(fileName.mid(dot));
}

QStringList templateTokenNames()
{
    return plainTokens() + tagTokens();
}

} // namespace panbooru::core
