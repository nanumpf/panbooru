#include "destinationpolicy.h"

#include <QRegularExpression>

namespace panbooru::backend
{

namespace
{

bool looksLikeIpLiteral(const QString &host)
{
    if (host.contains(QLatin1Char(':')) || host.startsWith(QLatin1Char('[')))
        return true;
    // Dotted quads and the integer/hex/octal spellings ("2130706433", "0x7f.1", "127.1").
    static const QRegularExpression label(QStringLiteral("^(?:0[xX][0-9a-fA-F]*|[0-9]+)$"));
    const QStringList parts = host.split(QLatin1Char('.'));
    for (const QString &part : parts)
        if (!label.match(part).hasMatch())
            return false;
    return !parts.isEmpty();
}

bool mediaHostAllowed(const QString &host, const DestinationOptions &o)
{
    if (o.mediaHosts.contains(host))
        return true;
    static const QRegularExpression shard(QStringLiteral("^img[0-9]+\\.(.+)$"));
    const auto m = shard.match(host);
    return m.hasMatch() && o.mediaShardSuffixes.contains(m.captured(1));
}

bool mediaPathOk(const QString &path)
{
    static const QRegularExpression pattern(QStringLiteral(
        "^/images/[A-Za-z0-9._-]+$|^/(?:images|thumbnails|samples)/[0-9a-f]{2}/[0-9a-f]{2}/"
        "[A-Za-z0-9._-]+$"));
    return pattern.match(path).hasMatch() && !path.contains(QLatin1String(".."));
}

bool inV4(quint32 a, quint32 net, int bits)
{
    const quint32 mask = bits == 0 ? 0 : ~quint32(0) << (32 - bits);
    return (a & mask) == (net & mask);
}

bool blockedV4(quint32 a)
{
    struct Net {
        quint32 net;
        int bits;
    };
    static const Net nets[] = {
        {0x00000000, 8},  // "this" network
        {0x0A000000, 8},  // 10/8
        {0x64400000, 10}, // 100.64/10 CGNAT
        {0x7F000000, 8},  // loopback
        {0xA9FE0000, 16}, // link-local
        {0xAC100000, 12}, // 172.16/12
        {0xC0000000, 24}, // 192.0.0/24 IETF protocol assignments
        {0xC0000200, 24}, // 192.0.2/24 documentation
        {0xC0A80000, 16}, // 192.168/16
        {0xC6120000, 15}, // 198.18/15 benchmarking
        {0xC6336400, 24}, // 198.51.100/24 documentation
        {0xCB007100, 24}, // 203.0.113/24 documentation
        {0xE0000000, 4},  // multicast
        {0xF0000000, 4},  // reserved + broadcast
    };
    for (const Net &n : nets)
        if (inV4(a, n.net, n.bits))
            return true;
    return false;
}

} // namespace

Verdict checkUrl(const QUrl &url, FetchKind kind, const DestinationOptions &options)
{
    if (!url.isValid() || url.isRelative() || url.host().isEmpty())
        return Verdict::reject(QStringLiteral("invalid-url"));
    if (url.scheme() != QLatin1String("https"))
        return Verdict::reject(QStringLiteral("scheme"));
    if (!url.userInfo().isEmpty() || url.authority().contains(QLatin1Char('@')))
        return Verdict::reject(QStringLiteral("userinfo"));
    if (url.hasFragment())
        return Verdict::reject(QStringLiteral("fragment"));
    if (url.port() != -1)
        return Verdict::reject(QStringLiteral("port"));
    const QString host = url.host(QUrl::FullyEncoded);
    if (looksLikeIpLiteral(host) || !QHostAddress(host).isNull())
        return Verdict::reject(QStringLiteral("ip-literal"));
    if (kind == FetchKind::Media) {
        if (url.hasQuery())
            return Verdict::reject(QStringLiteral("query"));
        if (!mediaHostAllowed(host, options))
            return Verdict::reject(QStringLiteral("host"));
        // Check both the encoded and the decoded path so %2e%2e cannot slip through.
        if (!mediaPathOk(url.path(QUrl::FullyEncoded)) || !mediaPathOk(url.path()))
            return Verdict::reject(QStringLiteral("path"));
    } else {
        if (!options.apiHosts.contains(host))
            return Verdict::reject(QStringLiteral("host"));
        if (url.path(QUrl::FullyEncoded) != options.apiPath)
            return Verdict::reject(QStringLiteral("path"));
    }
    return Verdict::accept();
}

bool isBlockedAddress(const QHostAddress &address)
{
    if (address.isNull())
        return true;
    if (address.protocol() == QAbstractSocket::IPv4Protocol)
        return blockedV4(address.toIPv4Address());
    if (address.protocol() != QAbstractSocket::IPv6Protocol)
        return true;
    const Q_IPV6ADDR b = address.toIPv6Address();
    auto embedded = [&](int offset) {
        return quint32(b[offset]) << 24 | quint32(b[offset + 1]) << 16 |
               quint32(b[offset + 2]) << 8 | quint32(b[offset + 3]);
    };
    bool zeroPrefix80 = true;
    for (int i = 0; i < 10; ++i)
        zeroPrefix80 = zeroPrefix80 && b[i] == 0;
    if (zeroPrefix80) {
        if (b[10] == 0xff && b[11] == 0xff) // ::ffff:a.b.c.d
            return blockedV4(embedded(12));
        if (b[10] == 0 && b[11] == 0) { // ::a.b.c.d, :: and ::1
            const quint32 v4 = embedded(12);
            return v4 <= 1 || blockedV4(v4);
        }
    }
    // 64:ff9b::/96 NAT64 and 64:ff9b:1::/48 local-use translation.
    if (b[0] == 0x00 && b[1] == 0x64 && b[2] == 0xff && b[3] == 0x9b) {
        bool zeros = true;
        for (int i = 4; i < 12; ++i)
            zeros = zeros && b[i] == 0;
        if (zeros)
            return blockedV4(embedded(12));
    }
    if (b[0] == 0x00 && b[1] == 0x64 && b[2] == 0xff && b[3] == 0x9b && b[4] == 0x00 && b[5] == 0x01)
        return true;
    if ((b[0] & 0xFE) == 0xFC) // fc00::/7 unique local
        return true;
    if (b[0] == 0xFE && (b[1] & 0x80) == 0x80) // fe80::/10 link-local and fec0::/10 site-local
        return true;
    if (b[0] == 0xFF) // multicast
        return true;
    if (b[0] == 0x20 && b[1] == 0x01 && b[2] == 0x0D && b[3] == 0xB8) // 2001:db8::/32
        return true;
    if (b[0] == 0x20 && b[1] == 0x02) // 6to4: embedded v4 at bytes 2..5
        return blockedV4(embedded(2));
    return false;
}

Verdict checkAddresses(const QList<QHostAddress> &answers)
{
    if (answers.isEmpty())
        return Verdict::reject(QStringLiteral("dns"));
    for (const QHostAddress &a : answers)
        if (isBlockedAddress(a))
            return Verdict::reject(QStringLiteral("address"));
    return Verdict::accept();
}

Verdict checkRedirect(int status)
{
    if (status >= 300 && status < 400)
        return Verdict::reject(QStringLiteral("redirect"));
    return Verdict::accept();
}

QUrl pinnedUrl(const QUrl &url, const QList<QHostAddress> &answers)
{
    if (answers.isEmpty())
        return {};
    QHostAddress chosen = answers.first();
    for (const QHostAddress &a : answers)
        if (a.protocol() == QAbstractSocket::IPv4Protocol) {
            chosen = a;
            break;
        }
    QUrl out = url;
    out.setHost(chosen.toString());
    return out;
}

} // namespace panbooru::backend
