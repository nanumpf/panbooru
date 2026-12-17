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
    Icon   ///< A booru's icon: `https://<siteHost>/favicon.ico` only.
};

struct DestinationOptions;

struct FetchResult {
    int status = 0;       ///< HTTP status, 0 if no response.
    QByteArray body;      ///< For fetch(); empty for download().
    QString error;        ///< Empty on success. Redacted, safe to log.
    QString errorCode;    ///< POLICY_REJECTED, NETWORK, TIMEOUT, RATE_LIMITED, HTTP_<n>, ABORTED.
    qint64 retryAfterMs = 0; ///< From Retry-After on 429/503, else 0.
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
};

} // namespace panbooru::backend
