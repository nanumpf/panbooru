#include "core/numberformat.h"

#include <QByteArray>
#include <QLocale>
#include <cmath>

namespace panbooru::core
{

QString jsNumberString(double value)
{
    if (std::isnan(value))
        return QStringLiteral("NaN");
    if (std::isinf(value))
        return value < 0 ? QStringLiteral("-Infinity") : QStringLiteral("Infinity");
    if (value == 0)
        return QStringLiteral("0");
    const bool negative = value < 0;
    // Shortest digits in exponent form: d[.ddd]e[+-]xx
    const QByteArray text =
        QByteArray::number(std::fabs(value), 'e', QLocale::FloatingPointShortest);
    const qsizetype ePos = text.indexOf('e');
    QByteArray digits = text.left(ePos);
    digits.replace(".", "");
    const int exponent = text.mid(ePos + 1).toInt();
    const int k = int(digits.size());
    const int n = exponent + 1;
    QByteArray out;
    if (k <= n && n <= 21) {
        out = digits + QByteArray(n - k, '0');
    } else if (0 < n && n <= 21) {
        out = digits.left(n) + '.' + digits.mid(n);
    } else if (-6 < n && n <= 0) {
        out = "0." + QByteArray(-n, '0') + digits;
    } else {
        const int e = n - 1;
        const QByteArray sign = e < 0 ? "-" : "+";
        out = digits.left(1);
        if (k > 1)
            out += '.' + digits.mid(1);
        out += "e" + sign + QByteArray::number(std::abs(e));
    }
    return QString::fromLatin1((negative ? "-" : "") + out);
}

QString toFixedJs(double value, int digits)
{
    if (!std::isfinite(value))
        return jsNumberString(value);
    if (digits < 0)
        digits = 0;
    QString text = QString::number(value, 'f', digits);
    // printf rounds exact ties to even; JavaScript picks the larger candidate.
    const double scale = std::pow(10.0, digits) * 2.0;
    const double scaled = std::fabs(value) * scale;
    const double residual = std::fma(std::fabs(value), scale, -scaled);
    if (digits <= 6 && residual == 0 && scaled < 9e15 && std::floor(scaled) == scaled &&
        std::fmod(scaled, 2.0) == 1.0) {
        const qint64 n = qint64((scaled + 1.0) / 2.0); // candidates n-1 and n; larger magnitude
        qint64 pow10 = 1;
        for (int i = 0; i < digits; ++i)
            pow10 *= 10;
        QString out = QString::number(n / pow10);
        if (digits > 0)
            out += QLatin1Char('.') +
                   QStringLiteral("%1").arg(n % pow10, digits, 10, QLatin1Char('0'));
        // toFixed rounds the magnitude, then applies the sign.
        return (value < 0 ? QStringLiteral("-") : QString()) + out;
    }
    return text;
}

QString formatCount(double value)
{
    if (!std::isfinite(value))
        return value < 0 ? QStringLiteral("-∞") : QStringLiteral("∞");
    const bool negative = value < 0;
    double rounded = std::round(std::fabs(value) * 1000.0) / 1000.0;
    QString text = QString::number(rounded, 'f', 3);
    while (text.endsWith(QLatin1Char('0')))
        text.chop(1);
    if (text.endsWith(QLatin1Char('.')))
        text.chop(1);
    const qsizetype dot = text.indexOf(QLatin1Char('.'));
    QString integer = dot < 0 ? text : text.left(dot);
    const QString fraction = dot < 0 ? QString() : text.mid(dot);
    for (qsizetype i = integer.size() - 3; i > 0; i -= 3)
        integer.insert(i, QLatin1Char(','));
    const bool zero = integer == QLatin1String("0") && fraction.isEmpty();
    return (negative && !zero ? QStringLiteral("-") : QString()) + integer + fraction;
}

} // namespace panbooru::core
