#pragma once

// Shared fakes for the jobs tests (collection imports, archive import, backup).

#include "backend/backend.h"
#include "backend/net/safefetcher.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrlQuery>
#include <functional>
#include <memory>
#include <optional>

/// A SafeFetcher that answers from a handler. The handler returns the JSON body, or nullopt to
/// leave the request hanging (a crash or a pause is then tested mid-request). With `hold` set,
/// every request waits for `flush()`.
class FakeFetcher : public panbooru::backend::SafeFetcher
{
public:
    std::function<std::optional<QByteArray>(const QUrlQuery &)> handler;
    QList<QUrlQuery> requests;
    bool hold = false;

    struct Pending {
        QPointer<QObject> context;
        Done done;
        QByteArray body;
    };
    QList<Pending> pending;

    void fetch(const QUrl &url, panbooru::backend::FetchKind, QObject *context, Done done, qint64) override
    {
        const QUrlQuery query(url);
        requests.append(query);
        const auto body = handler ? handler(query) : std::optional<QByteArray>();
        if (!body)
            return;
        if (hold) {
            pending.push_back({context, std::move(done), *body});
            return;
        }
        deliver(context, std::move(done), *body);
    }
    void download(const QUrl &, panbooru::backend::FetchKind, const QString &, QObject *, Progress, Done,
                  std::function<bool()>) override
    {
    }
    void flush()
    {
        const auto list = pending;
        pending.clear();
        for (const Pending &p : list)
            deliver(p.context, p.done, p.body);
    }
    QList<int> pids() const
    {
        QList<int> out;
        for (const QUrlQuery &q : requests)
            if (q.hasQueryItem(QStringLiteral("pid")) && q.queryItemValue(QStringLiteral("s")) == "post")
                out.append(q.queryItemValue(QStringLiteral("pid")).toInt());
        return out;
    }

private:
    static void deliver(QObject *context, Done done, const QByteArray &body)
    {
        QTimer::singleShot(0, context, [done = std::move(done), body] {
            panbooru::backend::FetchResult r;
            r.status = 200;
            r.body = body;
            done(r);
        });
    }
};

namespace jobstest
{
inline QJsonObject gelbooruPost(int id)
{
    return {{"id", id},
            {"file_url", QStringLiteral("https://img3.gelbooru.com/images/ab/cd/%1.jpg").arg(id)},
            {"preview_url", QStringLiteral("https://img3.gelbooru.com/thumbnails/ab/cd/thumbnail_%1.jpg").arg(id)},
            {"tags", QStringLiteral("cat tag%1").arg(id)},
            {"width", 100},
            {"height", 200},
            {"rating", "general"},
            {"score", id % 7},
            {"file_size", 1000},
            {"created_at", "Sat Dec 14 04:00:44 -0600 2024"}};
}

/// One page of a Gelbooru search over `total` posts with ids base..base+total-1.
inline QByteArray postsPage(int pid, int total, int base = 1000)
{
    QJsonArray posts;
    for (int i = pid * 20; i < qMin(total, (pid + 1) * 20); ++i)
        posts.append(gelbooruPost(base + i));
    QJsonObject o{{"@attributes", QJsonObject{{"limit", 20}, {"offset", pid * 20}, {"count", total}}}};
    if (!posts.isEmpty())
        o.insert("post", posts);
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

/// A scratch data dir that outlives several Backends (crash and restart tests).
struct DataDir {
    QTemporaryDir dir;
    panbooru::backend::DataPaths paths() const { return {dir.path() + "/data", dir.path() + "/cache"}; }
    std::unique_ptr<panbooru::backend::Backend> open() const
    {
        auto b = std::make_unique<panbooru::backend::Backend>(paths());
        QString err;
        if (!b->open(&err))
            qFatal("backend open failed: %s", qPrintable(err));
        return b;
    }
};

inline QVariant scalar(panbooru::backend::Backend &b, const QString &sql)
{
    QVariant out;
    b.db().runBlocking([&](QSqlDatabase &db) {
        QSqlQuery q(db);
        if (q.exec(sql) && q.next())
            out = q.value(0);
    });
    return out;
}

inline void exec(panbooru::backend::Backend &b, const QString &sql)
{
    b.db().runBlocking([&](QSqlDatabase &db) {
        QSqlQuery q(db);
        if (!q.exec(sql))
            qWarning("sql failed: %s", qPrintable(q.lastError().text()));
    });
}
} // namespace jobstest
