#pragma once

// Adapters from the request bodies the tests were written with to the typed service methods.
// They keep the tests' fixtures readable; each one calls exactly one service method and waits.

#include "backend/library/itemservice.h"
#include "backend/source/sourceservice.h"
#include "backendtestutil.h"

#include <QJsonArray>
#include <QJsonObject>
#include <memory>

namespace svc
{
using panbooru::backend::Backend;
using panbooru::backend::Result;

inline Backend &be(Backend &b) { return b; }
inline Backend &be(Backend *b) { return *b; }
inline Backend &be(std::unique_ptr<Backend> &b) { return *b; }
/// Any fixture with a `backend` (unique_ptr<Backend>) member.
template <class Fixture> Backend &be(Fixture &f) { return *f.backend; }

inline QStringList strings(const QJsonValue &v)
{
    QStringList out;
    for (const QJsonValue &item : v.toArray())
        if (item.isString())
            out << item.toString();
    return out;
}
inline QString str(const QJsonValue &body, const char *key)
{
    return body.toObject().value(QLatin1String(key)).toString();
}

// ---- source --------------------------------------------------------------------------------
using panbooru::backend::SourceService;

inline Result search(Backend &b, const QJsonValue &body)
{
    const QJsonValue page = body.toObject().value("page");
    return runOn(b, &SourceService::search, str(body, "query"),
                 strings(body.toObject().value("ratings")),
                 page.isDouble() ? qint64(page.toDouble()) : qint64(0));
}
inline Result dateBounds(Backend &b, const QJsonValue &body)
{
    return runOn(b, &SourceService::dateBounds, str(body, "from"), str(body, "to"),
                 str(body, "timeZone"));
}
inline Result post(Backend &b, const QString &id) { return runOn(b, &SourceService::postById, id); }
inline Result tags(Backend &b, const QJsonValue &body)
{
    return runOn(b, &SourceService::tags, strings(body.toObject().value("names")));
}
inline Result autocomplete(Backend &b, const QJsonValue &body)
{
    return runOn(b, &SourceService::autocomplete, str(body, "pattern"));
}
inline Result sourceStatus(Backend &b) { return runOn(b, &SourceService::status); }
inline Result settings(Backend &b) { return runOn(b, &SourceService::settings); }
inline Result saveSettings(Backend &b, const QJsonValue &body)
{
    return runOn(b, &SourceService::saveSettings, str(body, "userId"), str(body, "apiKey"));
}
inline Result validateSettings(Backend &b, const QJsonValue &body)
{
    return runOn(b, &SourceService::validateSettings, str(body, "userId"), str(body, "apiKey"));
}
inline Result clearSettings(Backend &b) { return runOn(b, &SourceService::clearSettings); }

// ---- library items: favorites and removals --------------------------------------------------
using panbooru::backend::library::ItemService;

inline Result addFavorite(Backend &b, const QJsonValue &post)
{
    return runOn(b, &ItemService::addFavorite, post.toObject());
}
inline Result removeFavorite(Backend &b, const QString &itemId)
{
    return runOn(b, &ItemService::removeFavorite, itemId);
}
inline Result lookupFavorites(Backend &b, const QStringList &remoteIds)
{
    return runOn(b, &ItemService::lookupFavorites, remoteIds);
}
inline Result favoriteSuggestions(Backend &b, const QString &pattern)
{
    return runOn(b, &ItemService::favoriteSuggestions, pattern);
}
/// The Favorites page object `{favorites, query, searched, explanation, sort}`.
inline Result favoritesPage(Backend &b, const QString &query = {}, const QString &sort = {})
{
    return runOn(b, &ItemService::favoritesPage, query, sort);
}
/// The open removal id ("" when none).
inline QString currentRemoval(Backend &b)
{
    return runOn(b, &ItemService::currentRemoval).data.toObject().value("removalId").toString();
}
inline Result undoRemoval(Backend &b, const QString &removalId)
{
    return runOn(b, &ItemService::undoRemoval, removalId);
}

} // namespace svc
