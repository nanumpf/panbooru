#include "backend/library/collectioninput.h"

#include "core/posteddate.h"
#include "core/postkey.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

namespace panbooru::backend::collection
{

const QStringList &ratingChoices()
{
    static const QStringList list{"General", "Sensitive", "Questionable", "Explicit"};
    return list;
}

const QStringList &mediaChoices()
{
    static const QStringList list{"Images", "Animated images", "Videos"};
    return list;
}

const QStringList &sortChoices()
{
    static const QStringList list{"Newest", "Oldest", "Highest score", "Random"};
    return list;
}

const QStringList &savedSearchTypes()
{
    static const QStringList list{"search", "artist", "character"};
    return list;
}

namespace
{

/// `readChoiceList` of the original. Nullopt means invalid; a missing value means "all".
std::optional<QStringList> readChoiceList(const QJsonValue &value, const QStringList &allowed)
{
    if (value.isUndefined())
        return allowed;
    if (!value.isArray())
        return std::nullopt;
    QStringList chosen;
    for (const QJsonValue &item : value.toArray()) {
        if (!item.isString())
            return std::nullopt;
        const QString text = item.toString().trimmed();
        QString match;
        for (const QString &option : allowed) {
            if (option.compare(text, Qt::CaseInsensitive) == 0) {
                match = option;
                break;
            }
        }
        if (match.isEmpty())
            return std::nullopt;
        if (!chosen.contains(match))
            chosen.append(match);
    }
    if (chosen.isEmpty() || chosen.size() == allowed.size())
        return allowed;
    QStringList ordered;
    for (const QString &option : allowed)
        if (chosen.contains(option))
            ordered.append(option);
    return ordered;
}

} // namespace

AppliedParse readAppliedSearch(const QJsonValue &body)
{
    const auto fail = [](const QString &message) {
        AppliedParse out;
        out.message = message;
        return out;
    };
    if (!body.isObject())
        return fail(QStringLiteral("Applied query is invalid"));
    const QJsonObject record = body.toObject();
    const QJsonValue queryValue = record.value("query");
    if (!queryValue.isString())
        return fail(QStringLiteral("Applied query is invalid"));
    const QString query = queryValue.toString().trimmed();
    if (query.size() > queryLimit)
        return fail(QStringLiteral("Applied query is invalid"));
    const QJsonValue ratingInput =
        record.contains("rating") ? record.value("rating") : record.value("ratings");
    const auto rating = readChoiceList(ratingInput, ratingChoices());
    if (!rating)
        return fail(QStringLiteral("Rating is invalid"));
    const auto media = readChoiceList(record.value("media"), mediaChoices());
    if (!media)
        return fail(QStringLiteral("Media is invalid"));

    QString sort = QStringLiteral("Newest");
    const QJsonValue sortValue = record.value("sort");
    if (!sortValue.isUndefined()) {
        if (!sortValue.isString())
            return fail(QStringLiteral("Sort is invalid"));
        sort.clear();
        for (const QString &option : sortChoices()) {
            if (option.compare(sortValue.toString().trimmed(), Qt::CaseInsensitive) == 0) {
                sort = option;
                break;
            }
        }
        if (sort.isEmpty())
            return fail(QStringLiteral("Sort is invalid"));
    }

    QString days[2];
    const char *keys[2] = {"postedFrom", "postedTo"};
    for (int i = 0; i < 2; ++i) {
        const QJsonValue value = record.value(keys[i]);
        if (value.isUndefined())
            continue;
        if (!value.isString())
            return fail(QStringLiteral("Posted dates are invalid"));
        days[i] = value.toString();
        if (!days[i].isEmpty() && !core::isCivilDate(days[i]))
            return fail(QStringLiteral("Posted dates are invalid"));
    }
    if (core::rangeInverted(days[0], days[1]))
        return fail(QStringLiteral("Posted dates are invalid"));

    // Native (not in collections.ts): the booru.
    QString booru = core::kGelbooru;
    const QJsonValue booruValue = record.value("booru");
    if (!booruValue.isUndefined() && !booruValue.isNull()) {
        const auto normalized =
            booruValue.isString() ? core::normalizedBooru(booruValue.toString()) : std::nullopt;
        if (!normalized)
            return fail(QStringLiteral("Booru is invalid"));
        booru = *normalized;
    }

    // Native: Multi-Booru. Boorus left out count only with it; unknown text is dropped.
    bool multi = false;
    QStringList leftOut;
    const QJsonValue multiValue = record.value("multi");
    if (!multiValue.isUndefined() && !multiValue.isNull()) {
        if (!multiValue.isBool())
            return fail(QStringLiteral("Multi-Booru is invalid"));
        multi = multiValue.toBool();
    }
    const QJsonValue leftOutValue = record.value("leftOut");
    if (!leftOutValue.isUndefined() && !leftOutValue.isNull()) {
        if (!leftOutValue.isArray())
            return fail(QStringLiteral("Boorus left out are invalid"));
        QStringList texts;
        for (const QJsonValue &item : leftOutValue.toArray())
            if (item.isString())
                texts.append(item.toString());
        if (multi) {
            leftOut = core::normalizedBoorus(texts);
            leftOut.sort();
        }
    }

    AppliedParse out;
    out.ok = true;
    out.applied = {query, *rating, *media, sort, days[0], days[1], booru, multi, leftOut};
    return out;
}

QStringList readStoredList(const QString &stored, const QStringList &allowed)
{
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(stored.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isArray())
        return allowed;
    return readChoiceList(doc.array(), allowed).value_or(allowed);
}

TypeParse readSavedSearchType(const QJsonValue &value)
{
    if (value.isUndefined())
        return {true, {}};
    if (!value.isString())
        return {};
    const QString text = value.toString().trimmed();
    for (const QString &type : savedSearchTypes())
        if (type.compare(text, Qt::CaseInsensitive) == 0)
            return {true, type};
    return {};
}

NameParse readSavedSearchName(const QJsonValue &value)
{
    if (value.isUndefined())
        return {true, QString()};
    if (!value.isString())
        return {};
    const QString name = value.toString().trimmed();
    if (name.isEmpty() || name.size() > nameLimit)
        return {};
    return {true, name};
}

/// A library item id, or a post key of any booru (native: the original knew Gelbooru's bare ids only).
static bool isSlotId(const QString &id)
{
    static const QRegularExpression word(QStringLiteral(R"(^[A-Za-z0-9_-]+\z)"));
    if (word.match(id).hasMatch())
        return true;
    const core::PostKey key = core::PostKey::parse(id);
    return core::isBooruHost(key.booru) && word.match(key.id).hasMatch();
}

std::optional<QList<QString>> parseCoverSlots(const QJsonValue &input)
{
    if (!input.isArray())
        return std::nullopt;
    const QJsonArray array = input.toArray();
    if (array.size() != 4)
        return std::nullopt;
    QList<QString> slotIds;
    QStringList ids;
    for (const QJsonValue &entry : array) {
        QJsonValue raw = entry;
        if (entry.isObject() && entry.toObject().contains("itemId"))
            raw = entry.toObject().value("itemId");
        if (raw.isNull()) {
            slotIds.append(QString());
            continue;
        }
        if (!raw.isString())
            return std::nullopt;
        const QString id = raw.toString().trimmed();
        if (id.isEmpty() || id.size() > slotLimit || !isSlotId(id))
            return std::nullopt;
        slotIds.append(id);
        ids.append(id);
    }
    if (ids.isEmpty() || QSet<QString>(ids.begin(), ids.end()).size() != ids.size())
        return std::nullopt;
    return slotIds;
}

QString bookmarkLabel(const QString &type)
{
    if (type == QLatin1String("artist"))
        return QStringLiteral("Save artist");
    if (type == QLatin1String("character"))
        return QStringLiteral("Save character");
    return QStringLiteral("Save search");
}

} // namespace panbooru::backend::collection
