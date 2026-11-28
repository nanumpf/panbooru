#pragma once

#include <QList>
#include <QLocale>
#include <QString>

#include <optional>

namespace panbooru::core
{

/// Port of `posted-date.ts`. A "day" is a civil calendar day as `YYYY-MM-DD`; the empty string
/// means no bound. Functions without an explicit time zone use the process-local zone (TZ).

/// True for a real calendar day in `YYYY-MM-DD` form.
bool isCivilDate(const QString &value);
/// `YYYY-MM-DD` of the local calendar day containing `ms` (Unix milliseconds).
QString civilDay(qint64 ms);
/// The day `count` days after `day` (negative goes back).
QString shiftDay(const QString &day, int count);
/// Local midnight starting `day`, or the start of the next day when `after` is set.
qint64 dayStartMs(const QString &day, bool after = false);
/// The system IANA zone id, or an empty string when unknown.
QString clientTimeZone();
/// `value` when the runtime knows the zone, otherwise an empty string.
QString validTimeZone(const QString &value);
/// Midnight starting `day` (or the next day when `after`) in `timeZone`; local when empty.
qint64 zonedDayStartMs(const QString &day, const QString &timeZone = {}, bool after = false);

struct DateBound {
    std::optional<QString> from;
    std::optional<QString> to;
    bool operator==(const DateBound &other) const = default;
};

/// Parses a `date:` token into bounds; nullopt keeps the token in the query.
std::optional<DateBound> dateToken(const QString &token);
/// True when both bounds are set and From is after To.
bool rangeInverted(const QString &from, const QString &to);

struct DatePreset {
    QString label;
    QString from;
    QString to;
};
/// Quick ranges ending `today`, as absolute days.
QList<DatePreset> datePresets(const QString &today);

/// `May 1, 2024 – May 31, 2024`, `Since May 1, 2024`, `Until ...`; empty when open. The day
/// format is "MMM d, yyyy" for en-US and "d MMM yyyy" elsewhere (Intl's per-locale ordering is
/// not reproduced).
QString describeRange(const QString &from, const QString &to, const QLocale &locale = QLocale());

} // namespace panbooru::core
