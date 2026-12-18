#include "boorusetup.h"

#include "backend/log.h"
#include "backend/secretstore.h"
#include "backend/source/booruregistry.h"
#include "backend/source/dapixml.h"
#include "backend/source/gelboorunormalize.h"
#include "backend/source/sourceservice.h"
#include "core/postkey.h"

#include <QBuffer>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QRegularExpression>
#include <algorithm>

namespace panbooru::backend
{

namespace
{

constexpr int kMaxUserId = 64;
constexpr int kMaxApiKey = 256;
constexpr qint64 kMaxIconBytes = 256 * 1024;
constexpr int kIconSize = 32;
/// Larger favicons are not decoded.
constexpr int kMaxIconSide = 1024;

Result conflict(const QString &message)
{
    return Result::error(QStringLiteral("CONFLICT"), message);
}

Result notABooru()
{
    return Result::error(QStringLiteral("NOT_A_BOORU"),
                         QStringLiteral("This site doesn't answer like a booru"));
}

bool transient(const UpstreamResult &u)
{
    return u.reason == UpstreamResult::Reason::RateLimited ||
           u.reason == UpstreamResult::Reason::Unavailable;
}

/// The posts of a dapi `<posts>` reply; nullopt for anything else (HTML, tags, errors).
std::optional<QList<gelbooru::Post>> postsOf(const UpstreamResult &u,
                                             const core::BooruProfile &profile)
{
    if (!u.ok)
        return std::nullopt;
    const std::optional<QJsonObject> json = dapiXmlToJson(u.raw, nullptr);
    if (!json || !json->value(QStringLiteral("@attributes")).isObject())
        return std::nullopt;
    return gelbooru::normalizePosts(*json, profile);
}

qint64 countOf(const UpstreamResult &u)
{
    if (!u.ok)
        return 0;
    const std::optional<QJsonObject> json = dapiXmlToJson(u.raw, nullptr);
    if (!json)
        return 0;
    return gelbooru::totalCount(*json).value_or(0);
}

/// A tag that reads the same inside `( a ~ b )` and `{a ~ b}`: no OR or group characters, no
/// wildcard, no metatag and no leading `-`.
bool plainTag(const QString &tag)
{
    static const QRegularExpression bad(QStringLiteral("[\\s{}~*:]"));
    return !tag.isEmpty() && !tag.startsWith(QLatin1Char('-')) &&
           !tag.startsWith(QLatin1Char('(')) && !bad.match(tag).hasMatch();
}

/// Two different plain tags from two different posts, or nothing.
std::optional<std::pair<QString, QString>> twoTags(const QList<gelbooru::Post> &posts)
{
    QString first;
    for (const gelbooru::Post &p : posts) {
        const QJsonArray tags = p.json.value(QStringLiteral("tags")).toArray();
        for (const QJsonValue &v : tags) {
            const QString tag = v.toString();
            if (!plainTag(tag))
                continue;
            if (first.isEmpty()) {
                first = tag;
                break; // the second tag comes from another post
            }
            if (tag != first)
                return std::pair{first, tag};
        }
    }
    return std::nullopt;
}

/// The favicon as a 32 px PNG: the largest image in it that decodes, scaled down (or up); empty
/// when nothing decodes. Only QImage ever reads the download.
QByteArray iconPng(QByteArray body)
{
    QBuffer in(&body);
    if (!in.open(QIODevice::ReadOnly))
        return {};
    QImageReader reader(&in);
    QImage best;
    const int count = std::max(1, reader.imageCount());
    for (int i = 0; i < count && i < 16; ++i) {
        if (i > 0 && !reader.jumpToImage(i))
            break;
        const QSize size = reader.size();
        if (size.isValid() && (size.width() > kMaxIconSide || size.height() > kMaxIconSide))
            continue;
        const QImage image = reader.read();
        if (image.isNull() || image.width() > kMaxIconSide || image.height() > kMaxIconSide)
            continue;
        if (best.isNull() || image.width() * image.height() > best.width() * best.height())
            best = image;
    }
    if (best.isNull())
        return {};
    const QImage scaled =
        best.scaled(kIconSize, kIconSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray out;
    QBuffer buffer(&out);
    if (!buffer.open(QIODevice::WriteOnly) || !scaled.save(&buffer, "PNG"))
        return {};
    return out;
}

} // namespace

struct BooruSetup::Run {
    Reply reply;
    core::BooruProfile candidate;
    Credentials typed;
    /// What the probe sends after the posts: the typed key when the site wants one, else none.
    Credentials sent;
    bool keyChecked = false; ///< the site accepted `typed`
    std::unique_ptr<GelbooruClient> client;
    QString tagA, tagB;
    qint64 countA = 0, countB = 0;
};

BooruSetup::BooruSetup(Backend &backend)
    : Service(backend), m_registry(backend.service<BooruRegistry>())
{
}

BooruSetup::~BooruSetup()
{
    if (m_run && m_registry)
        m_registry->setProbe(std::nullopt);
}

void BooruSetup::stop()
{
    if (m_run)
        finish(Result::error(QStringLiteral("UPSTREAM_UNAVAILABLE"),
                             QStringLiteral("The booru could not be added")));
}

void BooruSetup::add(const QString &address, const QString &rawUserId, const QString &rawApiKey,
                     Reply reply)
{
    if (refuseWrite(reply))
        return;
    if (m_run) {
        reply(conflict(QStringLiteral("Another booru is still being added")));
        return;
    }
    const core::BooruAddress parsed = core::parseBooruAddress(address);
    if (!parsed.ok) {
        reply(Result::badRequest(parsed.reason));
        return;
    }
    const Credentials typed{rawUserId.trimmed(), rawApiKey.trimmed()};
    const bool none = typed.userId.isEmpty() && typed.apiKey.isEmpty();
    if (!none && (!typed.isComplete() || typed.userId.size() > kMaxUserId ||
                  typed.apiKey.size() > kMaxApiKey)) {
        reply(Result::badRequest(QStringLiteral("Enter both the user id and the API key")));
        return;
    }
    if (!m_registry) {
        reply(Result::internal(QStringLiteral("The boorus are not available")));
        return;
    }

    core::BooruProfile candidate;
    candidate.id = candidate.name = candidate.siteHost = candidate.apiHost = parsed.host;
    for (const core::BooruProfile &known : core::knownBoorus())
        if (known.siteHost == parsed.host || known.apiHost == parsed.host)
            candidate = known;

    m_run = std::make_unique<Run>();
    m_run->reply = std::move(reply);
    m_run->candidate = candidate;
    m_run->typed = typed;
    const quint64 generation = ++m_generation;
    m_registry->whenLoaded([this, generation] {
        if (!m_run || generation != m_generation)
            return;
        const core::BooruProfile &c = m_run->candidate;
        if (c.id == core::kGelbooru || m_registry->profile(c.id)) {
            finish(conflict(QStringLiteral("This booru is already added")));
            return;
        }
        if (!m_registry->setProbe(c)) {
            finish(conflict(QStringLiteral("This site belongs to a booru already added")));
            return;
        }
        m_run->client = std::make_unique<GelbooruClient>(backend(), c);
        probe();
    });
}

void BooruSetup::ask(const Params &params, std::function<void(UpstreamResult)> done)
{
    const quint64 generation = m_generation;
    m_run->client->requestXml(
        params, this,
        [this, generation, done = std::move(done)](UpstreamResult u) {
            if (m_run && generation == m_generation)
                done(std::move(u));
        },
        &m_run->sent);
}

void BooruSetup::probe()
{
    const Params params{{"s", "post"}, {"q", "index"}, {"limit", "20"}};
    auto onPosts = [this](const UpstreamResult &u) {
        const QString &name = m_run->candidate.name;
        if (u.reason == UpstreamResult::Reason::Auth) {
            // Without a typed key the site wants one; with it, the site refused it.
            finish(Result::error(QStringLiteral("SOURCE_AUTH_REQUIRED"),
                                 m_run->sent.isComplete()
                                     ? name + QStringLiteral(" rejected the user id and API key")
                                     : name + QStringLiteral(" needs a user id and API key")));
            return;
        }
        if (transient(u)) {
            finish(SourceService::failureFor(u, name));
            return;
        }
        const auto posts = postsOf(u, m_run->candidate);
        if (!posts || posts->isEmpty()) {
            finish(notABooru());
            return;
        }
        if (const auto tags = twoTags(*posts)) {
            m_run->tagA = tags->first;
            m_run->tagB = tags->second;
            countTags();
        } else {
            m_run->candidate.orStyle = core::OrStyle::None;
            tryGeneral();
        }
    };
    ask(params, [this, params, onPosts](UpstreamResult u) {
        // A site that wants a key: once more with the typed one.
        if (u.reason == UpstreamResult::Reason::Auth && m_run->typed.isComplete()) {
            m_run->sent = m_run->typed;
            ask(params, [this, onPosts](UpstreamResult keyed) {
                m_run->keyChecked = keyed.ok;
                m_run->candidate.needsKey = true;
                onPosts(keyed);
            });
            return;
        }
        m_run->candidate.needsKey = false;
        onPosts(u);
    });
}

void BooruSetup::countTags()
{
    ask({{"s", "post"}, {"q", "index"}, {"limit", "1"}, {"tags", m_run->tagA}},
        [this](UpstreamResult a) {
            if (transient(a))
                return finish(SourceService::failureFor(a, m_run->candidate.name));
            m_run->countA = countOf(a);
            ask({{"s", "post"}, {"q", "index"}, {"limit", "1"}, {"tags", m_run->tagB}},
                [this](UpstreamResult b) {
                    if (transient(b))
                        return finish(SourceService::failureFor(b, m_run->candidate.name));
                    m_run->countB = countOf(b);
                    if (m_run->countA > 0 && m_run->countB > 0) {
                        tryOr(0);
                    } else {
                        m_run->candidate.orStyle = core::OrStyle::None;
                        tryGeneral();
                    }
                });
        });
}

void BooruSetup::tryOr(int attempt)
{
    const core::OrStyle style = attempt == 0 ? core::OrStyle::Parens : core::OrStyle::Braces;
    const QString &a = m_run->tagA;
    const QString &b = m_run->tagB;
    const QString tags = style == core::OrStyle::Parens
                             ? QStringLiteral("( %1 ~ %2 )").arg(a, b)
                             : QStringLiteral("{%1 ~ %2}").arg(a, b);
    ask({{"s", "post"}, {"q", "index"}, {"limit", "1"}, {"tags", tags}},
        [this, attempt, style](UpstreamResult u) {
            if (transient(u))
                return finish(SourceService::failureFor(u, m_run->candidate.name));
            // A union: at least the larger tag, at most both together. Anything else (an AND,
            // a group the site ignored, nothing) is not proven to be an OR.
            const qint64 count = countOf(u);
            const bool works = count > 0 && count >= std::max(m_run->countA, m_run->countB) &&
                               count <= m_run->countA + m_run->countB;
            if (works) {
                m_run->candidate.orStyle = style;
                tryGeneral();
            } else if (attempt == 0) {
                tryOr(1);
            } else {
                m_run->candidate.orStyle = core::OrStyle::None;
                tryGeneral();
            }
        });
}

void BooruSetup::tryGeneral()
{
    ask({{"s", "post"}, {"q", "index"}, {"limit", "1"}, {"tags", "rating:general"}},
        [this](UpstreamResult u) {
            if (transient(u))
                return finish(SourceService::failureFor(u, m_run->candidate.name));
            const auto posts = postsOf(u, m_run->candidate);
            m_run->candidate.hasGeneral =
                posts && !posts->isEmpty() &&
                posts->first().json.value(QStringLiteral("rating")).toString() ==
                    QLatin1String("general");
            fetchIcon();
        });
}

void BooruSetup::fetchIcon()
{
    SafeFetcher *fetcher = backend().fetcher();
    if (!fetcher)
        return store({});
    const QUrl url(QStringLiteral("https://") + m_run->candidate.siteHost +
                   QStringLiteral("/favicon.ico"));
    const quint64 generation = m_generation;
    fetcher->fetch(
        url, FetchKind::Icon, this,
        [this, generation](const FetchResult &r) {
            if (!m_run || generation != m_generation)
                return;
            if (!r.ok() || r.body.size() > kMaxIconBytes) {
                qCDebug(lcApi) << "No icon for the booru being added:" << r.errorCode;
                return store({});
            }
            store(iconPng(r.body));
        },
        kMaxIconBytes);
}

void BooruSetup::store(QByteArray icon)
{
    // From here on the booru is reached as a stored one, or not at all.
    m_registry->setProbe(std::nullopt);
    const core::BooruProfile profile = m_run->candidate;
    const quint64 generation = m_generation;
    m_registry->add(profile, icon, Reply([this, generation, profile](const Result &added) {
        if (!m_run || generation != m_generation)
            return;
        if (!added.ok || !m_run->typed.isComplete())
            return finish(added);
        const BooruSecretKeys keys = secretKeys(profile.id);
        const Credentials typed = m_run->typed;
        const bool checked = m_run->keyChecked;
        backend().secrets().apply(
            [keys, typed, checked](SecretStore &s) {
                return s.set(keys.userId, typed.userId) && s.set(keys.apiKey, typed.apiKey) &&
                       s.set(keys.validated, checked ? QStringLiteral("1") : QStringLiteral("0"));
            },
            this, [this, generation, added, id = profile.id](bool stored) {
                if (!m_run || generation != m_generation)
                    return;
                if (stored) {
                    m_registry->credentialsChanged();
                    return finish(added);
                }
                qCWarning(lcApi) << "The key of a booru being added could not be stored";
                // Removing the booru also deletes whatever part of the key was written.
                m_registry->remove(id, Reply([this, generation](const Result &) {
                    if (m_run && generation == m_generation)
                        finish(Result::error(
                            QStringLiteral("SECRET_UNAVAILABLE"),
                            QStringLiteral("The key could not be stored, so the booru was not "
                                           "added")));
                }));
            });
    }));
}

void BooruSetup::finish(const Result &result)
{
    std::unique_ptr<Run> run = std::move(m_run);
    ++m_generation;
    if (m_registry)
        m_registry->setProbe(std::nullopt);
    if (run && run->reply)
        run->reply(result);
}

} // namespace panbooru::backend
