#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QUrl>
#include <functional>

namespace panbooru::backend
{

enum class FetchKind {
    Api,   ///< A booru's API (host allow-list: api hosts; fixed paths).
    Media, ///< Media files (host allow-list: media hosts; path pattern; no query).
    Icon,  ///< A booru's icon: `https://<siteHost>/favicon.ico` only.
    /// Image lookup: a POST to `https://saucenao.com/search.php` and nothing else (`post`). The
    /// address is fixed in the destination policy; the boorus' destinations have no say in it.
    ImageLookup
};

struct DestinationOptions;

struct FetchResult {
    int status = 0;       ///< HTTP status, 0 if no response.
    QByteArray body;      ///< For fetch(); empty for download().
    QString error;        ///< Empty on success. Redacted, safe to log.
    QString errorCode;    ///< POLICY_REJECTED, NETWORK, TIMEOUT, RATE_LIMITED, HTTP_<n>, ABORTED, NO_RANGES.
    qint64 retryAfterMs = 0; ///< From Retry-After on 429/503, else 0.
    /// Nothing was sent: the host's name could not be looked up or no connection was made (offline,
    /// a server that is down or doesn't answer the connection attempt). `errorCode` is NETWORK or
    /// TIMEOUT.
    bool hostUnreached = false;
    bool ok() const { return error.isEmpty() && status >= 200 && status < 300; }
};

/// The ONLY way backend code reaches the network (docs/NATIVE-PLAN.md section 6): HTTPS only,
/// host allow-list, DNS result checked against private/loopback/link-local/CGNAT/documentation
/// ranges, no redirects, no userinfo/fragment/explicit port/IP literals, redacting logs.
/// Implemented by the source service (`GelbooruFetcher`); tests install a fake with
/// `Backend::setFetcher`. All callbacks run on the thread that owns `context` (or the caller's
/// thread when `context` is null).
class SafeFetcher : public QObject
{
    Q_OBJECT
public:
    using Done = std::function<void(const FetchResult &)>;
    using Progress = std::function<void(qint64 received, qint64 total)>;

    /// GET into memory (JSON APIs, small images). `maxBytes` bounds the body.
    virtual void fetch(const QUrl &url, FetchKind kind, QObject *context, Done done,
                       qint64 maxBytes = 32 * 1024 * 1024) = 0;
    /// GET streamed to `destFile` (written as a temp file by the caller's convention, not
    /// promoted here). Aborts when `shouldCancel()` returns true.
    virtual void download(const QUrl &url, FetchKind kind, const QString &destFile, QObject *context,
                          Progress progress, Done done,
                          std::function<bool()> shouldCancel = {}) = 0;
    /// The boorus that may be contacted, one entry each (`DestinationOptions::forProfile`). A URL
    /// goes to the first entry whose own hosts accept it. Until this is called only Gelbooru is
    /// allowed; an empty list allows nothing.
    virtual void setDestinations(const QList<DestinationOptions> &destinations)
    {
        Q_UNUSED(destinations);
    }

    /// One piece of a ranged download: `bytes` belong at `offset` of a file of `total` bytes.
    struct RangeChunk {
        qint64 offset = 0;
        qint64 total = 0;
        QByteArray bytes;
    };
    using OnChunk = std::function<void(const RangeChunk &)>;
    /// GET of `length` bytes (clipped to the file) from `offset`, handed over as they arrive. A
    /// server that ignores ranges answers with the whole file: fine from offset 0, `NO_RANGES`
    /// otherwise. Fails with `TIMEOUT` after `stallMs` without a byte. The returned function
    /// aborts the request (any thread; `done` then still runs, with `ABORTED`).
    virtual std::function<void()> fetchRange(const QUrl &url, FetchKind kind, qint64 offset,
                                             qint64 length, int stallMs, QObject *context,
                                             OnChunk onChunk, Done done);
    /// POST of `body`, for `FetchKind::ImageLookup` only; the GETs above refuse that kind. The
    /// reply of a 429 keeps its body. The returned function aborts (as `fetchRange`'s).
    virtual std::function<void()> post(const QUrl &url, FetchKind kind, const QByteArray &contentType,
                                       const QByteArray &body, QObject *context, Done done,
                                       qint64 maxBytes);
};

} // namespace panbooru::backend
