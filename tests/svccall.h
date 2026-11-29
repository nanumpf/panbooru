#pragma once

// Adapters from the request bodies the tests were written with to the typed service methods.
// They keep the tests' fixtures readable; each one calls exactly one service method and waits.

#include "backend/source/sourceservice.h"
#include "backend/jobs/collectionimportservice.h"
#include "backend/jobs/jobservice.h"
#include "backend/jobs/originalstore.h"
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

// ---- jobs, imports, originals ----------------------------------------------------------------
using panbooru::backend::CollectionImportService;
using panbooru::backend::JobService;
using panbooru::backend::OriginalStore;

inline Result jobs(Backend &b) { return runOn(b, &JobService::list); }
inline Result jobAction(Backend &b, const QString &id, const QString &action)
{
    if (action == "retry")
        return runOn(b, &JobService::retry, id);
    if (action == "dismiss")
        return runOn(b, &JobService::dismiss, id);
    if (action == "cancel")
        return runOn(b, &JobService::cancel, id);
    qFatal("unknown job action");
}
inline Result pauseJobs(Backend &b) { return runOn(b, &JobService::pauseAll); }
inline Result resumeJobs(Backend &b) { return runOn(b, &JobService::resumeAll); }
inline Result original(Backend &b, const QString &itemId) { return runOn(b, &OriginalStore::info, itemId); }

inline Result createImport(Backend &b, const QJsonValue &body)
{
    return runOn(b, &CollectionImportService::create, body.toObject());
}
inline Result getImport(Backend &b, const QString &id) { return runOn(b, &CollectionImportService::get, id); }
/// `action`: pause, resume, cancel, retry or dismiss.
inline Result importAction(Backend &b, const QString &id, const QString &action)
{
    using S = CollectionImportService;
    void (S::*m)(const QString &, panbooru::backend::Reply) =
        action == "pause"    ? &S::pause
        : action == "resume" ? &S::resume
        : action == "cancel" ? &S::cancel
        : action == "retry"  ? &S::retry
        : action == "dismiss" ? &S::dismiss
                             : nullptr;
    if (!m)
        qFatal("unknown import action");
    return runOn(b, m, id);
}
inline Result pauseImports(Backend &b) { return runOn(b, &CollectionImportService::pauseAll); }
inline Result resumeImports(Backend &b) { return runOn(b, &CollectionImportService::resumeAll); }
inline Result importFavorites(Backend &b, const QJsonValue &body)
{
    return runOn(b, &CollectionImportService::importGelbooruFavorites, str(body, "userId"));
}
inline Result removeFavoriteImports(Backend &b)
{
    return runOn(b, &CollectionImportService::removeGelbooruFavorites);
}

} // namespace svc
