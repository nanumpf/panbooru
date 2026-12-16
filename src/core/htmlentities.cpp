#include "core/htmlentities.h"

#include <QRegularExpression>

namespace panbooru::core
{

QString decodeEntities(const QString &text)
{
    if (!text.contains(QLatin1Char('&')))
        return text;
    static const QRegularExpression entity(
        QStringLiteral("&(#[0-9]{1,7}|#[xX][0-9a-fA-F]{1,6}|amp|quot|apos|lt|gt);"));
    QString out;
    qsizetype at = 0;
    auto it = entity.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        out += QStringView(text).mid(at, m.capturedStart() - at);
        const QString e = m.captured(1);
        char32_t code = 0;
        if (e == QLatin1String("amp"))
            code = '&';
        else if (e == QLatin1String("quot"))
            code = '"';
        else if (e == QLatin1String("apos"))
            code = '\'';
        else if (e == QLatin1String("lt"))
            code = '<';
        else if (e == QLatin1String("gt"))
            code = '>';
        else if (e.startsWith(QLatin1String("#x")) || e.startsWith(QLatin1String("#X")))
            code = char32_t(e.mid(2).toUInt(nullptr, 16));
        else
            code = char32_t(e.mid(1).toUInt());
        if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF))
            out += m.captured(0);
        else
            out += QString::fromUcs4(&code, 1);
        at = m.capturedEnd();
    }
    out += QStringView(text).mid(at);
    return out;
}

} // namespace panbooru::core
