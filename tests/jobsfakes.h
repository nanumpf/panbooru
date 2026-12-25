#pragma once

// Shared fakes for the jobs tests (collection imports, archive import, backup).

#include "backend/backend.h"
#include "backend/net/safefetcher.h"

#include <QCryptographicHash>
#include <QFile>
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
    QList<QUrl> urls; ///< Every request's URL (its host tells the booru), in order.
    bool hold = false;
    /// Holds only the requests it returns true for (as `hold` does for all of them).
    std::function<bool(const QUrlQuery &)> holdIf;

    struct Pending {
        QPointer<QObject> context;
        Done done;
        QByteArray body;
    };
    QList<Pending> pending;
    /// Overrides the answer to a request (a picture, NETWORK); nullopt goes on to `handler`.
    std::function<std::optional<panbooru::backend::FetchResult>(const QUrl &)> fetchResult;
    /// The next this many requests are refused as the real fetcher does in its backoff
    /// (RATE_LIMITED, wait `rateLimitWaitMs`).
    int rateLimitedRequests = 0;
    qint64 rateLimitWaitMs = 0;

    void fetch(const QUrl &url, panbooru::backend::FetchKind, QObject *context, Done done, qint64) override
    {
        const QUrlQuery query(url);
        requests.append(query);
        urls.append(url);
        if (const auto forced = fetchResult ? fetchResult(url) : std::nullopt) {
            QTimer::singleShot(0, context, [done = std::move(done), r = *forced] { done(r); });
            return;
        }
        if (rateLimitedRequests > 0) {
            --rateLimitedRequests;
            panbooru::backend::FetchResult r;
            r.status = 429;
            r.errorCode = QStringLiteral("RATE_LIMITED");
            r.retryAfterMs = rateLimitWaitMs;
            QTimer::singleShot(0, context, [done = std::move(done), r] { done(r); });
            return;
        }
        const auto body = handler ? handler(query) : std::optional<QByteArray>();
        if (!body)
            return;
        if (hold || (holdIf && holdIf(query))) {
            pending.push_back({context, std::move(done), *body});
            return;
        }
        deliver(context, std::move(done), *body);
    }
    /// Media bytes for a download (nullopt answers 404). With `holdMedia`, downloads never answer.
    std::function<std::optional<QByteArray>(const QUrl &)> mediaHandler;
    /// Overrides the result of a download (e.g. RATE_LIMITED); nullopt uses `mediaHandler`.
    std::function<std::optional<panbooru::backend::FetchResult>(const QUrl &)> mediaResult;
    QList<QUrl> downloads;
    bool holdMedia = false;

    void download(const QUrl &url, panbooru::backend::FetchKind, const QString &destFile, QObject *context,
                  Progress, Done done, std::function<bool()>) override
    {
        downloads.append(url);
        if (holdMedia)
            return;
        panbooru::backend::FetchResult r;
        if (const auto forced = mediaResult ? mediaResult(url) : std::nullopt) {
            r = *forced;
        } else if (const auto bytes = mediaHandler ? mediaHandler(url) : std::nullopt) {
            QFile f(destFile);
            if (f.open(QIODevice::WriteOnly) && f.write(*bytes) == bytes->size()) {
                r.status = 200;
            } else {
                r.error = QStringLiteral("could not write");
                r.errorCode = QStringLiteral("NETWORK");
            }
        } else {
            r.status = 404;
            r.error = QStringLiteral("not found");
            r.errorCode = QStringLiteral("HTTP_404");
        }
        QTimer::singleShot(0, context, [done = std::move(done), r] { done(r); });
    }
    int downloadsOf(const QString &fileName) const
    {
        int n = 0;
        for (const QUrl &u : downloads)
            if (u.fileName() == fileName)
                ++n;
        return n;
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
/// The bytes FakeFetcher serves for post `id` (see mediaHandler).
/// Bytes a test wants served for an id instead of `bytes-<id>` (real image headers, say).
inline QHash<int, QByteArray> &mediaOverrides()
{
    static QHash<int, QByteArray> overrides;
    return overrides;
}

inline QByteArray mediaBytes(int id)
{
    if (const auto it = mediaOverrides().constFind(id); it != mediaOverrides().cend())
        return *it;
    return QByteArray("bytes-") + QByteArray::number(id);
}

inline QJsonObject gelbooruPost(int id)
{
    return {{"id", id},
            {"md5", QString::fromLatin1(QCryptographicHash::hash(mediaBytes(id), QCryptographicHash::Md5).toHex())},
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

/// One post of a Gelbooru-engine XML reply on `host` (a booru other than Gelbooru), its file
/// `https://<host>/images/1/<id>.jpg` serving `mediaBytes(id)`.
inline QByteArray booruPostXml(const QString &host, int id, const QString &rating = "g",
                               const QString &tags = {})
{
    const QString md5 = QString::fromLatin1(
        QCryptographicHash::hash(mediaBytes(id), QCryptographicHash::Md5).toHex());
    return QStringLiteral("<post id=\"%1\" rating=\"%2\" tags=\"%3\" md5=\"%4\" "
                          "file_url=\"https://%5/images/1/%1.jpg\" "
                          "preview_url=\"https://%5/thumbnails/1/thumbnail_%1.jpg\" "
                          "width=\"100\" height=\"200\" score=\"3\" "
                          "created_at=\"Thu Dec 17 20:26:08 +0100 2026\"/>")
        .arg(id)
        .arg(rating, tags.isEmpty() ? QStringLiteral("cat tag%1").arg(id) : tags, md5, host)
        .toUtf8();
}

/// An XML posts reply: `count` matching posts, these on this page.
inline QByteArray booruPostsXml(qint64 count, const QList<QByteArray> &posts)
{
    QByteArray out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><posts count=\"" +
                     QByteArray::number(count) + "\" offset=\"0\">";
    for (const QByteArray &p : posts)
        out += p;
    return out + "</posts>";
}

/// One page of an XML search on `host` over `total` posts with ids base..base+total-1.
inline QByteArray booruPostsPage(const QString &host, int pid, int total, int base = 1000)
{
    QList<QByteArray> posts;
    for (int i = pid * 20; i < qMin(total, (pid + 1) * 20); ++i)
        posts.append(booruPostXml(host, base + i));
    return booruPostsXml(total, posts);
}

/// An XML tags reply.
inline QByteArray booruTagsXml(const QList<std::pair<QString, int>> &tags)
{
    QByteArray out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><tags type=\"array\">";
    for (const auto &[name, type] : tags)
        out += QStringLiteral(
                   "<tag type=\"%1\" count=\"5\" name=\"%2\" ambiguous=\"false\" id=\"1\"/>")
                   .arg(type)
                   .arg(name)
                   .toUtf8();
    return out + "</tags>";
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
