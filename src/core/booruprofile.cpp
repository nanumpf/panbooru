#include "core/booruprofile.h"

#include "core/postkey.h"

#include <QJsonValue>
#include <QRegularExpression>

namespace panbooru::core
{

namespace
{

BooruProfile known(const char *host, const char *name, OrStyle orStyle, bool hasGeneral,
                   const char *apiHost = nullptr, bool needsKey = false)
{
    BooruProfile p;
    p.id = QString::fromLatin1(host);
    p.name = QString::fromLatin1(name);
    p.siteHost = p.id;
    p.apiHost = QString::fromLatin1(apiHost ? apiHost : host);
    p.orStyle = orStyle;
    p.hasGeneral = hasGeneral;
    p.needsKey = needsKey;
    return p;
}

QString orStyleName(OrStyle style)
{
    switch (style) {
    case OrStyle::Braces:
        return QStringLiteral("braces");
    case OrStyle::Parens:
        return QStringLiteral("parens");
    case OrStyle::None:
        break;
    }
    return QStringLiteral("none");
}

std::optional<OrStyle> orStyleFromName(const QString &name)
{
    if (name == u"none")
        return OrStyle::None;
    if (name == u"braces")
        return OrStyle::Braces;
    if (name == u"parens")
        return OrStyle::Parens;
    return std::nullopt;
}

} // namespace

BooruProfile gelbooruProfile()
{
    BooruProfile p;
    p.id = kGelbooru;
    p.name = QStringLiteral("Gelbooru");
    p.siteHost = p.apiHost = QStringLiteral("gelbooru.com");
    p.xml = false;
    p.orStyle = OrStyle::Braces;
    p.hasGeneral = true;
    p.needsKey = true;
    p.apiPerSecond = 10;
    return p;
}

const QList<BooruProfile> &knownBoorus()
{
    static const QList<BooruProfile> list{
        known("safebooru.org", "Safebooru", OrStyle::Parens, true),
        known("tbib.org", "TBIB", OrStyle::None, true),
        known("xbooru.com", "Xbooru", OrStyle::Parens, false),
        known("hypnohub.net", "HypnoHub", OrStyle::Parens, false),
        [] {
            BooruProfile p =
                known("rule34.xxx", "Rule34.xxx", OrStyle::Parens, false, "api.rule34.xxx", true);
            p.postTagInfo = true;
            p.apiPerMinute = 60;
            return p;
        }(),
    };
    return list;
}

QJsonObject profileToJson(const BooruProfile &profile)
{
    return QJsonObject{
        {QStringLiteral("name"), profile.name},
        {QStringLiteral("siteHost"), profile.siteHost},
        {QStringLiteral("apiHost"), profile.apiHost},
        {QStringLiteral("xml"), profile.xml},
        {QStringLiteral("orStyle"), orStyleName(profile.orStyle)},
        {QStringLiteral("hasGeneral"), profile.hasGeneral},
        {QStringLiteral("needsKey"), profile.needsKey},
        {QStringLiteral("jsonRatings"), profile.jsonRatings},
        {QStringLiteral("postTagInfo"), profile.postTagInfo},
        {QStringLiteral("apiPerMinute"), profile.apiPerMinute},
    };
}

std::optional<BooruProfile> profileFromJson(const QString &id, const QJsonObject &json)
{
    const QString name = json.value(QStringLiteral("name")).toString();
    const QString siteHost = json.value(QStringLiteral("siteHost")).toString();
    const QString apiHost = json.contains(QStringLiteral("apiHost"))
                                ? json.value(QStringLiteral("apiHost")).toString()
                                : siteHost;
    const auto style = orStyleFromName(json.value(QStringLiteral("orStyle")).toString());
    if ((id != kGelbooru && id != siteHost) || name.isEmpty() || !style)
        return std::nullopt;
    // Hosts end up in URLs: only plain, lower case host names are kept.
    for (const QString &host : {siteHost, apiHost}) {
        const BooruAddress address = parseBooruAddress(host);
        if (!address.ok || address.host != host)
            return std::nullopt;
    }
    // Credentials go to the API host: it is the site itself or one of its subdomains.
    if (apiHost != siteHost && !apiHost.endsWith(QLatin1Char('.') + siteHost))
        return std::nullopt;
    BooruProfile p;
    p.id = id;
    p.name = name;
    p.siteHost = siteHost;
    p.apiHost = apiHost;
    p.xml = json.value(QStringLiteral("xml")).toBool(true);
    p.orStyle = *style;
    p.hasGeneral = json.value(QStringLiteral("hasGeneral")).toBool(false);
    p.needsKey = json.value(QStringLiteral("needsKey")).toBool(false);
    p.jsonRatings = json.value(QStringLiteral("jsonRatings")).toBool(false);
    // Stored before these were known: the site's own values.
    BooruProfile site;
    for (const BooruProfile &k : knownBoorus())
        if (k.id == id)
            site = k;
    p.postTagInfo = json.value(QStringLiteral("postTagInfo")).toBool(site.postTagInfo);
    p.apiPerMinute = qMax(0, json.value(QStringLiteral("apiPerMinute")).toInt(site.apiPerMinute));
    if (p.id == kGelbooru)
        p.apiPerSecond = gelbooruProfile().apiPerSecond;
    return p;
}

BooruAddress parseBooruAddress(const QString &text)
{
    const auto refuse = [](const QString &reason) {
        BooruAddress a;
        a.reason = reason;
        return a;
    };

    QString rest = text.trimmed();
    if (rest.isEmpty())
        return refuse(QStringLiteral("Enter the address of a booru."));
    const qsizetype scheme = rest.indexOf(QStringLiteral("://"));
    const qsizetype firstSlash = rest.indexOf(QRegularExpression(QStringLiteral("[/?#]")));
    if (scheme >= 0 && (firstSlash < 0 || scheme < firstSlash)) {
        const QString name = rest.left(scheme).toLower();
        if (name != u"http" && name != u"https")
            return refuse(QStringLiteral("Only http and https addresses work."));
        rest = rest.mid(scheme + 3);
    }
    const qsizetype end = rest.indexOf(QRegularExpression(QStringLiteral("[/?#]")));
    QString host = end < 0 ? rest : rest.left(end);

    if (host.contains(u'@'))
        return refuse(QStringLiteral("The address must not contain a user name."));
    if (host.contains(u'[') || host.contains(u':')) {
        if (host.startsWith(u'[') || host.count(u':') > 1)
            return refuse(QStringLiteral("An IP address is not accepted, use the booru's name."));
        return refuse(QStringLiteral("The address must not contain a port."));
    }
    host = host.toLower();
    if (host.endsWith(u'.'))
        host.chop(1);
    if (host.startsWith(QStringLiteral("www.")))
        host.remove(0, 4);

    static const QRegularExpression ipv4(QStringLiteral("^[0-9.]+$"));
    if (ipv4.match(host).hasMatch())
        return refuse(QStringLiteral("An IP address is not accepted, use the booru's name."));
    static const QRegularExpression hostName(QStringLiteral(
        "^(?:[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?\\.)+[a-z](?:[a-z0-9-]{0,61}[a-z0-9])?$"));
    if (host.size() > 253 || !hostName.match(host).hasMatch()) {
        if (!host.contains(u'.') && !host.contains(u' '))
            return refuse(QStringLiteral("The address needs a full host name such as rule34.xxx."));
        return refuse(QStringLiteral("That is not a valid host name."));
    }

    BooruAddress a;
    a.ok = true;
    a.host = host;
    return a;
}

} // namespace panbooru::core
