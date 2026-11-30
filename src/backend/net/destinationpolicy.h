#pragma once

#include "backend/net/safefetcher.h"

#include <QHostAddress>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace panbooru::backend
{

/// Outbound destination rules (docs/NATIVE-PLAN.md section 6, ported from the legacy
/// `media/policy.ts`). Pure functions: no network, no DNS. The DNS answer is checked separately
/// with `checkAddresses` once the fetcher has resolved the host.
struct DestinationOptions {
    /// Hosts that may be called with `FetchKind::Api`.
    QStringList apiHosts{QStringLiteral("gelbooru.com")};
    /// Exact hosts that may serve media (`FetchKind::Media`).
    QStringList mediaHosts{QStringLiteral("gelbooru.com")};
    /// Media hosts of the form `img<N>.<suffix>` (Gelbooru's CDN shards).
    QStringList mediaShardSuffixes{QStringLiteral("gelbooru.com")};
    /// The only path an API call may use.
    QString apiPath{QStringLiteral("/index.php")};
};

struct Verdict {
    bool ok = true;
    /// Machine-readable reason when rejected: invalid-url, scheme, userinfo, fragment, port,
    /// query, ip-literal, host, path, dns, address, redirect.
    QString reason;
    static Verdict accept() { return {}; }
    static Verdict reject(const QString &reason) { return {false, reason}; }
};

/// Syntactic checks on the URL itself: HTTPS only; no userinfo, fragment, explicit port or IP
/// literal; host on the allow-list for `kind`; for `Media` a media path pattern, no `..` and no
/// query; for `Api` the fixed API path.
Verdict checkUrl(const QUrl &url, FetchKind kind, const DestinationOptions &options);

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
