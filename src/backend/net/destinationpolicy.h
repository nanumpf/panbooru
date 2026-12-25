#pragma once

#include "backend/net/safefetcher.h"

#include <QHostAddress>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace panbooru::core
{
struct BooruProfile;
}

namespace panbooru::backend
{

/// Outbound destination rules (docs/NATIVE-PLAN.md section 6, ported from the legacy
/// `media/policy.ts`). Pure functions: no network, no DNS. The DNS answer is checked separately
/// with `checkAddresses` once the fetcher has resolved the host.
///
/// One booru's destinations. The defaults are Gelbooru's.
struct DestinationOptions {
    /// The booru these hosts belong to: backoff state and the Gelbooru Referer follow it.
    QString booru{QStringLiteral("gelbooru")};
    /// Hosts that may be called with `FetchKind::Api`.
    QStringList apiHosts{QStringLiteral("gelbooru.com")};
    /// Exact hosts that may serve media (`FetchKind::Media`).
    QStringList mediaHosts{QStringLiteral("gelbooru.com")};
    /// Media hosts of the form `img<N>.<suffix>` (Gelbooru's CDN shards).
    QStringList mediaShardSuffixes{QStringLiteral("gelbooru.com")};
    /// Media hosts that are the domain itself or any subdomain of it (other boorus).
    QStringList mediaDomains;
    /// The only path an API call may use.
    QString apiPath{QStringLiteral("/index.php")};
    /// Further API paths on the API hosts ("/autocomplete.php").
    QStringList extraApiPaths;
    /// The only host `FetchKind::Icon` may call (`/favicon.ico`); empty: no icon.
    QString iconHost;
    /// Media paths are `/<root>/<digits>/<file>` or `/<root>/xx/yy/<file>` instead of Gelbooru's.
    bool numberedMediaDirs = false;
    /// Only media is allowed: a switched-off booru whose saved posts still download.
    bool mediaOnly = false;
    /// `BooruProfile::apiPerMinute`: the fetcher keeps the booru's API requests under it.
    int apiPerMinute = 0;
    /// `BooruProfile::apiPerSecond`, likewise. Gelbooru's, as the other defaults.
    int apiPerSecond = 10;

    bool operator==(const DestinationOptions &) const = default;

    /// Gelbooru's profile gives the defaults with `iconHost` gelbooru.com. Another booru: API on its API host (`/index.php`,
    /// `/autocomplete.php`), media on its site host and subdomains, the icon on its site host.
    static DestinationOptions forProfile(const core::BooruProfile &profile);
};

struct Verdict {
    bool ok = true;
    /// Machine-readable reason when rejected: invalid-url, scheme, userinfo, fragment, port,
    /// query, ip-literal, host, path, media-only, dns, address, redirect.
    QString reason;
    static Verdict accept() { return {}; }
    static Verdict reject(const QString &reason) { return {false, reason}; }
};

/// Syntactic checks on the URL itself: HTTPS only; no userinfo, fragment, explicit port or IP
/// literal; host on the allow-list for `kind`; for `Media` a media path pattern, no `..` and no
/// query; for `Api` the fixed API paths; for `Icon` `/favicon.ico` without a query. With
/// `mediaOnly`, `Api` and `Icon` are refused (`media-only`). `ImageLookup` accepts exactly
/// `kImageLookupUrl`, whatever `options` say, and no other kind accepts that site's hosts.
inline const QString kImageLookupUrl = QStringLiteral("https://saucenao.com/search.php");
Verdict checkUrl(const QUrl &url, FetchKind kind, const DestinationOptions &options);

struct Routed {
    Verdict verdict;
    QString booru; ///< the accepting options' booru; empty when rejected
};

/// The verdict of the first options in `all` that get past the host check (accept or reject), so
/// a URL only ever goes to the booru that owns its host and a later booru never accepts what
/// that one refuses (wrong path, media only). `host` when none does or `all` is empty.
Routed route(const QUrl &url, FetchKind kind, const QList<DestinationOptions> &all);

/// True for loopback, private, link-local, CGNAT, documentation, multicast, reserved and
/// unspecified addresses (IPv4 and IPv6, including IPv4-mapped and NAT64 forms).
bool isBlockedAddress(const QHostAddress &address);

/// Verdict for a DNS answer: empty answers and any blocked address reject (`dns` / `address`).
Verdict checkAddresses(const QList<QHostAddress> &answers);

/// The URL to connect to once `answers` passed `checkAddresses`: `url` with its host replaced by
/// the first answer (IPv4 preferred), so the connection goes to the address that was checked and
/// a second lookup cannot redirect it (DNS rebinding). The caller sends the original host as the
/// Host header and TLS peer name. Invalid when there is no answer.
QUrl pinnedUrl(const QUrl &url, const QList<QHostAddress> &answers);

/// Any 3xx status is refused.
Verdict checkRedirect(int status);

} // namespace panbooru::backend
