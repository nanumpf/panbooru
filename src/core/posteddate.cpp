#include "core/posteddate.h"

#include <QDate>
#include <QDateTime>
#include <QRegularExpression>
#include <QTimeZone>

#include <algorithm>

namespace panbooru::core
{

namespace
{

struct Ymd {
    int year = 0;
    int month = 0;
    int date = 0;
};

Ymd parts(const QString &day)
{
    const QStringList pieces = day.split(QLatin1Char('-'));
    if (pieces.size() < 3)
        return {};
    return {pieces[0].toInt(), pieces[1].toInt(), pieces[2].toInt()};
}

QString pad(int value)
{
    return QString::number(value).rightJustified(2, QLatin1Char('0'));
}

QString dayString(const QDate &date)
{
    return QStringLiteral("%1-%2-%3").arg(date.year()).arg(pad(date.month()), pad(date.day()));
}

QDate dateOf(const QString &day, int shift = 0)
{
    const Ymd p = parts(day);
    return QDate(p.year, p.month, p.date).addDays(shift);
}

qint64 zoneOffsetMs(qint64 instant, const QTimeZone &zone)
{
    const QDateTime at = QDateTime::fromMSecsSinceEpoch(instant, QTimeZone::UTC);
    return qint64(zone.offsetFromUtc(at)) * 1000;
}

struct Span {
    QString from;
    QString to;
};

std::optional<Span> span(const QString &text)
{
    static const QRegularExpression dayRe(QStringLiteral(R"(^(\d{4})-(\d{2})-(\d{2})\z)"));
    static const QRegularExpression monthRe(QStringLiteral(R"(^(\d{4})-(\d{2})\z)"));
    static const QRegularExpression yearRe(QStringLiteral(R"(^(\d{4})\z)"));
    if (dayRe.match(text).hasMatch())
        return isCivilDate(text) ? std::optional<Span>(Span{text, text}) : std::nullopt;
    if (const auto match = monthRe.match(text); match.hasMatch()) {
        const int year = match.captured(1).toInt();
        const int month = match.captured(2).toInt();
        if (month < 1 || month > 12)
            return std::nullopt;
        const int last = QDate(year, month, 1).isValid() ? QDate(year, month, 1).daysInMonth() : 31;
        return Span{text + QStringLiteral("-01"), text + QLatin1Char('-') + pad(last)};
    }
    if (yearRe.match(text).hasMatch())
        return Span{text + QStringLiteral("-01-01"), text + QStringLiteral("-12-31")};
    return std::nullopt;
}

} // namespace

bool isCivilDate(const QString &value)
{
    static const QRegularExpression re(QStringLiteral(R"(^(\d{4})-(\d{2})-(\d{2})\z)"));
    if (!re.match(value).hasMatch())
        return false;
    const Ymd p = parts(value);
    // JavaScript maps years 0-99 to 1900-1999, so such days never round-trip there.
    if (p.year < 100)
        return false;
    return QDate::isValid(p.year, p.month, p.date);
}

QString civilDay(qint64 ms)
{
    return dayString(QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::LocalTime).date());
}

QString shiftDay(const QString &day, int count)
{
    return dayString(dateOf(day, count));
}

qint64 dayStartMs(const QString &day, bool after)
{
    const QDate date = dateOf(day, after ? 1 : 0);
    return QDateTime(date, QTime(0, 0), QTimeZone::LocalTime).toMSecsSinceEpoch();
}

QString clientTimeZone()
{
    return QString::fromUtf8(QTimeZone::systemTimeZoneId());
}

QString validTimeZone(const QString &value)
{
    if (value.isEmpty() || value.size() > 64)
        return {};
    const QTimeZone zone(value.toUtf8());
    return zone.isValid() ? value : QString();
}

qint64 zonedDayStartMs(const QString &day, const QString &timeZone, bool after)
{
    if (timeZone.isEmpty())
        return dayStartMs(day, after);
    const QTimeZone zone(timeZone.toUtf8());
    if (!zone.isValid())
        return dayStartMs(day, after);
    const QDate date = dateOf(day, after ? 1 : 0);
    const qint64 wall = QDateTime(date, QTime(0, 0), QTimeZone::UTC).toMSecsSinceEpoch();
    qint64 instant = wall - zoneOffsetMs(wall, zone);
    instant = wall - zoneOffsetMs(instant, zone);
    return instant;
}

std::optional<DateBound> dateToken(const QString &token)
{
    static const QRegularExpression re(
        QStringLiteral(R"(^date:(>=|<=|>|<)?([\d-]+(?:\.\.[\d-]*)?|\.\.[\d-]+)\z)"),
        QRegularExpression::CaseInsensitiveOption);
    const auto match = re.match(token);
    if (!match.hasMatch())
        return std::nullopt;
    const QString op = match.captured(1);
    const QString value = match.captured(2);
    if (value.contains(QStringLiteral(".."))) {
        if (!op.isEmpty())
            return std::nullopt;
        const qsizetype at = value.indexOf(QStringLiteral(".."));
        const QString left = value.left(at);
        const QString right = value.mid(at + 2);
        const auto fromSpan = left.isEmpty() ? std::nullopt : span(left);
        const auto toSpan = right.isEmpty() ? std::nullopt : span(right);
        if ((!left.isEmpty() && !fromSpan) || (!right.isEmpty() && !toSpan))
            return std::nullopt;
        if (fromSpan && toSpan && fromSpan->from > toSpan->to)
            return std::nullopt;
        DateBound bound;
        if (fromSpan)
            bound.from = fromSpan->from;
        if (toSpan)
            bound.to = toSpan->to;
        return bound;
    }
    const auto covered = span(value);
    if (!covered)
        return std::nullopt;
    DateBound bound;
    if (op.isEmpty()) {
        bound.from = covered->from;
        bound.to = covered->to;
    } else if (op == QStringLiteral(">=")) {
        bound.from = covered->from;
    } else if (op == QStringLiteral(">")) {
        bound.from = shiftDay(covered->to, 1);
    } else if (op == QStringLiteral("<=")) {
        bound.to = covered->to;
    } else {
        bound.to = shiftDay(covered->from, -1);
    }
    return bound;
}

bool rangeInverted(const QString &from, const QString &to)
{
    return !from.isEmpty() && !to.isEmpty() && from > to;
}

QList<DatePreset> datePresets(const QString &today)
{
    const Ymd p = parts(today);
    const QString year = QString::number(p.year);
    return {
        {QStringLiteral("Today"), today, today},
        {QStringLiteral("Past 7 days"), shiftDay(today, -6), today},
        {QStringLiteral("Past 30 days"), shiftDay(today, -29), today},
        {QStringLiteral("This month"), QStringLiteral("%1-%2-01").arg(year, pad(p.month)), today},
        {QStringLiteral("Past year"), shiftDay(today, -364), today},
        {QStringLiteral("This year"), QStringLiteral("%1-01-01").arg(year), today},
    };
}

QString describeRange(const QString &from, const QString &to, const QLocale &locale)
{
    const bool monthFirst = locale.territory() == QLocale::UnitedStates;
    const QString format =
        monthFirst ? QStringLiteral("MMM d, yyyy") : QStringLiteral("d MMM yyyy");
    const auto label = [&](const QString &day) { return locale.toString(dateOf(day), format); };
    if (!from.isEmpty() && !to.isEmpty()) {
        return from == to ? label(from) : label(from) + QStringLiteral(" – ") + label(to);
    }
    if (!from.isEmpty())
        return QStringLiteral("Since ") + label(from);
    if (!to.isEmpty())
        return QStringLiteral("Until ") + label(to);
    return {};
}

} // namespace panbooru::core
