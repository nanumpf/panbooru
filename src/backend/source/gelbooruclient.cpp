#include "gelbooruclient.h"

#include "backend/backend.h"
#include "backend/log.h"
#include "backend/source/dapixml.h"
#include "core/postkey.h"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QRegularExpression>
#include <QTimer>
#include <algorithm>
#include <utility>

namespace panbooru::backend
{

BooruSecretKeys secretKeys(const QString &booru)
{
    if (booru == core::kGelbooru)
        return {gelbooru_keys::userId, gelbooru_keys::apiKey, gelbooru_keys::validated};
    const QString prefix = QStringLiteral("booru.") + booru + QLatin1Char('.');
    return {prefix + QStringLiteral("userId"), prefix + QStringLiteral("apiKey"),
            prefix + QStringLiteral("validated")};
}

GelbooruClient::GelbooruClient(Backend &backend, QObject *parent)
    : GelbooruClient(backend, core::gelbooruProfile(), parent)
{
}

GelbooruClient::GelbooruClient(Backend &backend, core::BooruProfile profile, QObject *parent)
    : QObject(parent), m_backend(backend), m_profile(std::move(profile))
{
    const BooruSecretKeys keys = secretKeys(m_profile.id);
    m_backend.secrets().preload({keys.userId, keys.apiKey, keys.validated});
}

Credentials GelbooruClient::storedCredentials() const
{
    const BooruSecretKeys keys = secretKeys(m_profile.id);
    Credentials c;
    do { // again when new credentials came in between the two reads
        c.userId = m_backend.secrets().get(keys.userId);
        c.apiKey = m_backend.secrets().get(keys.apiKey);
    } while (c.isComplete() && m_backend.secrets().get(keys.userId) != c.userId);
    return c;
}

bool GelbooruClient::hasStoredCredentials() const
{
    const SecretStore &secrets = m_backend.secrets();
    const BooruSecretKeys keys = secretKeys(m_profile.id);
    return !secrets.pending(keys.userId) && !secrets.pending(keys.apiKey) &&
           storedCredentials().isComplete();
}

void GelbooruClient::appendCredentials(Params &params, const Credentials &credentials)
{
    if (!credentials.isComplete())
        return;
    params.push_back({QStringLiteral("user_id"), credentials.userId});
    params.push_back({QStringLiteral("api_key"), credentials.apiKey});
}

QUrl GelbooruClient::buildUrl(const Params &params) const
{
    QUrl url(QStringLiteral("https://") + m_profile.apiHost + QStringLiteral("/index.php"));
    QStringList parts{QStringLiteral("page=dapi")};
    if (!m_profile.xml)
        parts << QStringLiteral("json=1");
    for (const auto &p : params)
        parts << QString::fromLatin1(QUrl::toPercentEncoding(p.first)) + QLatin1Char('=') +
                     QString::fromLatin1(QUrl::toPercentEncoding(p.second));
    url.setQuery(parts.join(QLatin1Char('&')), QUrl::StrictMode);
    return url;
}

QString GelbooruClient::redactedUrl(const QUrl &url)
{
    return redact(url.toString(QUrl::FullyEncoded));
}

void GelbooruClient::request(const Params &params, QObject *context,
                             std::function<void(UpstreamResult)> done,
                             const Credentials *override)
{
    m_lastForegroundMs = QDateTime::currentMSecsSinceEpoch();
    send(params, Format::Json, context, std::move(done), override);
}

void GelbooruClient::requestInBackground(const Params &params, QObject *context,
                                         std::function<void(UpstreamResult)> done)
{
    send(params, Format::Json, context, std::move(done), nullptr);
}

void GelbooruClient::requestXml(const Params &params, QObject *context,
                                std::function<void(UpstreamResult)> done,
                                const Credentials *override, qint64 maxBytes)
{
    m_lastForegroundMs = QDateTime::currentMSecsSinceEpoch();
    send(params, Format::Xml, context, std::move(done), override, maxBytes);
}

void GelbooruClient::requestTagInfo(const Params &params, QObject *context,
                                    std::function<void(UpstreamResult)> done)
{
    m_lastForegroundMs = QDateTime::currentMSecsSinceEpoch();
    Params all = params;
    if (m_profile.xml)
        all.push_back({QStringLiteral("json"), QStringLiteral("1")});
    all.push_back({QStringLiteral("fields"), QStringLiteral("tag_info")});
    send(all, Format::TagInfo, context, std::move(done), nullptr);
}

namespace
{

bool isPostQuery(const Params &params)
{
    for (const auto &p : params)
        if (p.first == QLatin1String("s"))
            return p.second == QLatin1String("post");
    return false;
}

QJsonArray postRecords(const QJsonValue &reply)
{
    const QJsonValue posts =
        reply.isArray() ? reply : reply.toObject().value(QStringLiteral("post"));
    return posts.isObject() ? QJsonArray{posts} : posts.toArray();
}

bool unclearRating(const QJsonValue &post)
{
    return post.toObject().value(QStringLiteral("rating")).toString() == QLatin1String("q");
}

/// True when a converted XML page has a post rated `q`.
bool hasUnclearRating(const QJsonValue &xml)
{
    const QJsonArray posts = postRecords(xml);
    return std::any_of(posts.begin(), posts.end(), unclearRating);
}

/// `xml` (a converted XML page) with each `q` post's rating as `json` (the same page asked with
/// `json=1`) names it. A post the JSON page lacks keeps `q`, the stricter reading.
QJsonValue withJsonRatings(const QJsonValue &xml, const QJsonValue &json)
{
    QHash<QString, QString> ratings;
    for (const QJsonValue &v : postRecords(json)) {
        const QJsonObject o = v.toObject();
        const QString rating = o.value(QStringLiteral("rating")).toString();
        if (!rating.isEmpty())
            ratings.insert(o.value(QStringLiteral("id")).toVariant().toString(), rating);
    }
    QJsonArray posts = postRecords(xml);
    for (qsizetype i = 0; i < posts.size(); ++i) {
        if (!unclearRating(posts.at(i)))
            continue;
        QJsonObject o = posts.at(i).toObject();
        const auto it = ratings.constFind(o.value(QStringLiteral("id")).toVariant().toString());
        if (it == ratings.constEnd())
            continue;
        o.insert(QStringLiteral("rating"), *it);
        posts[i] = o;
    }
    QJsonObject out = xml.toObject();
    out.insert(QStringLiteral("post"), posts);
    return out;
}

} // namespace

void GelbooruClient::send(const Params &params, Format format, QObject *context,
                          std::function<void(UpstreamResult)> done, const Credentials *override,
                          qint64 maxBytes)
{
    SafeFetcher *fetcher = m_backend.fetcher();
    if (!fetcher) {
        UpstreamResult r;
        r.reason = UpstreamResult::Reason::Unavailable;
        done(r);
        return;
    }
    Credentials credentials;
    if (override) {
        credentials = *override;
    } else {
        SecretStore &secrets = m_backend.secrets();
        const BooruSecretKeys keys = secretKeys(m_profile.id);
        if (secrets.pending(keys.userId) || secrets.pending(keys.apiKey)) {
            // The keys are still being read on the loader thread (a client built just now, or
            // the app just started): send once they are in, or answer Credentials after
            // `keyWaitCap` (an unanswered keychain prompt). A client destroyed meanwhile answers
            // Unavailable.
            QPointer<GelbooruClient> self(this);
            auto answered = std::make_shared<bool>(false);
            auto callback = std::make_shared<std::function<void(UpstreamResult)>>(std::move(done));
            QObject *target = context ? context : this;
            secrets.whenLoaded({keys.userId, keys.apiKey}, target,
                               [self, params, format, context, maxBytes, answered, callback] {
                                   if (std::exchange(*answered, true))
                                       return;
                                   if (!self) {
                                       UpstreamResult r;
                                       r.reason = UpstreamResult::Reason::Unavailable;
                                       (*callback)(r);
                                       return;
                                   }
                                   self->send(params, format, context, std::move(*callback),
                                              nullptr, maxBytes);
                               });
            QTimer::singleShot(m_keyWaitCap, target, [answered, callback] {
                if (std::exchange(*answered, true))
                    return;
                UpstreamResult r;
                r.reason = UpstreamResult::Reason::Credentials;
                (*callback)(r);
            });
            return;
        }
        credentials = storedCredentials();
        const bool unknown = !secrets.readable(keys.userId) || !secrets.readable(keys.apiKey);
        const bool partial = credentials.userId.isEmpty() != credentials.apiKey.isEmpty();
        if (unknown || partial) {
            QMetaObject::invokeMethod(
                context ? context : this,
                [done = std::move(done)] {
                    UpstreamResult r;
                    r.reason = UpstreamResult::Reason::Credentials;
                    done(r);
                },
                Qt::QueuedConnection);
            return;
        }
    }
    Params all = params;
    appendCredentials(all, credentials);
    const QUrl url = buildUrl(all);
    if (!m_profile.jsonRatings || !isPostQuery(params) || format == Format::TagInfo) {
        fetch(url, format, context, std::move(done), maxBytes);
        return;
    }
    // This booru's XML writes General as `q`: such posts' ratings come from the same page as
    // JSON. Without that answer (also when this client is gone by then: the booru was switched
    // off) nothing is delivered, so a General post is never taken for a Questionable one for
    // lack of it, nor the other way round.
    QUrl jsonUrl = url;
    jsonUrl.setQuery(url.query(QUrl::FullyEncoded) + QStringLiteral("&json=1"), QUrl::StrictMode);
    QPointer<GelbooruClient> self(this);
    fetch(
        url, format, context,
        [self, jsonUrl, context, maxBytes, done = std::move(done)](UpstreamResult xml) mutable {
            if (!xml.ok || !hasUnclearRating(xml.json))
                return done(std::move(xml));
            if (!self) {
                UpstreamResult gone;
                gone.reason = UpstreamResult::Reason::Unavailable;
                return done(std::move(gone));
            }
            self->fetch(
                jsonUrl, Format::Json, context,
                [xml = std::move(xml), done = std::move(done)](UpstreamResult json) mutable {
                    if (!json.ok) {
                        json.json = {};
                        return done(std::move(json));
                    }
                    xml.json = withJsonRatings(xml.json, json.json);
                    done(std::move(xml));
                },
                maxBytes);
        },
        maxBytes);
}

void GelbooruClient::requestAutocomplete(const QString &text, QObject *context,
                                         std::function<void(UpstreamResult)> done)
{
    m_lastForegroundMs = QDateTime::currentMSecsSinceEpoch();
    if (!m_backend.fetcher()) {
        UpstreamResult r;
        r.reason = UpstreamResult::Reason::Unavailable;
        done(r);
        return;
    }
    if (m_profile.id == core::kGelbooru) {
        // Gelbooru has its own tag search; its autocomplete.php is not an allowed destination.
        QMetaObject::invokeMethod(
            context ? context : this,
            [done = std::move(done)] {
                UpstreamResult r;
                r.reason = UpstreamResult::Reason::Invalid;
                done(r);
            },
            Qt::QueuedConnection);
        return;
    }
    QUrl url(QStringLiteral("https://") + m_profile.apiHost + QStringLiteral("/autocomplete.php"));
    url.setQuery(QStringLiteral("q=") + QString::fromLatin1(QUrl::toPercentEncoding(text)),
                 QUrl::StrictMode);
    fetch(url, Format::Json, context, std::move(done));
}

namespace
{

/// A successful reply's body as the result for `format`. `xmlBooru`: XML posts and tags are the
/// booru's answer and are converted; otherwise only an authentication error is recognized in XML.
UpstreamResult parseBody(const QByteArray &body, bool xmlFormat, bool xmlBooru)
{
    using Reason = UpstreamResult::Reason;
    UpstreamResult r;
    const QByteArray trimmed = body.trimmed();
    if (trimmed.startsWith('<')) {
        bool auth = false;
        const std::optional<QJsonObject> json = dapiXmlToJson(trimmed, &auth);
        if (auth) {
            r.reason = Reason::Auth;
            r.authReply = true;
        } else if (xmlFormat) {
            r.ok = true;
            r.raw = trimmed;
            if (json)
                r.json = *json;
        } else if (json && xmlBooru) {
            r.ok = true;
            r.json = *json;
        } else {
            r.reason = Reason::Invalid;
        }
        return r;
    }
    if (trimmed.startsWith('"')) {
        // A bare JSON string is how some boorus say "Missing authentication." to `json=1`.
        const QJsonDocument doc = QJsonDocument::fromJson("[" + trimmed + "]");
        const QString text = doc.array().at(0).toString();
        r.authReply = mentionsAuthentication(text);
        r.reason = r.authReply ? Reason::Auth : Reason::Invalid;
        return r;
    }
    if (xmlFormat) {
        r.reason = Reason::Invalid;
        return r;
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(trimmed, &err);
    if (err.error != QJsonParseError::NoError) {
        r.reason = Reason::Invalid;
    } else {
        r.ok = true;
        r.json = doc.isObject() ? QJsonValue(doc.object()) : QJsonValue(doc.array());
    }
    return r;
}

} // namespace

void GelbooruClient::fetch(const QUrl &url, Format format, QObject *context,
                           std::function<void(UpstreamResult)> done, qint64 maxBytes)
{
    qCDebug(lcApi) << m_profile.id << "request" << redactedUrl(url);
    const bool xmlBooru = m_profile.xml;
    auto handle = [format, xmlBooru, done = std::move(done)](const FetchResult &fr) {
        UpstreamResult r;
        using Reason = UpstreamResult::Reason;
        if (!fr.ok())
            qCDebug(lcApi) << "booru request failed:" << fr.status << fr.errorCode << fr.error;
        if (fr.errorCode == QLatin1String("RATE_LIMITED")) {
            r.reason = Reason::RateLimited;
            r.retryAfterMs = fr.retryAfterMs;
        } else if (fr.status == 401 || fr.status == 403) {
            r.reason = Reason::Auth;
            r.authReply = parseBody(fr.body, format == Format::Xml, xmlBooru).authReply;
        } else if (!fr.errorCode.isEmpty() && fr.status == 0) {
            r.reason = Reason::Unavailable;
        } else if (!fr.ok()) {
            r.reason = Reason::Invalid;
        } else {
            r = parseBody(fr.body, format == Format::Xml, xmlBooru);
            if (format == Format::TagInfo) {
                // No post is an empty body; anything but a list of posts is no answer.
                if (fr.body.trimmed().isEmpty()) {
                    r = UpstreamResult();
                    r.ok = true;
                    r.json = QJsonArray();
                } else if (r.ok && !r.json.isArray()) {
                    r.ok = false;
                    r.reason = Reason::Invalid;
                }
            }
        }
        done(r);
    };
    if (maxBytes > 0)
        m_backend.fetcher()->fetch(url, FetchKind::Api, context, std::move(handle), maxBytes);
    else
        m_backend.fetcher()->fetch(url, FetchKind::Api, context, std::move(handle));
}

} // namespace panbooru::backend
