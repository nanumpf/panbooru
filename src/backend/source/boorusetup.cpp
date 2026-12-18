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
#include <QFuture>
#include <QPromise>
#include <QThreadPool>
#include <QtEndian>
#include <algorithm>

namespace panbooru::backend
{

namespace
{

constexpr int kMaxUserId = 64;
constexpr int kMaxApiKey = 256;
constexpr qint64 kMaxIconBytes = 256 * 1024;
/// Each probe request's reply; 20 posts are far less.
constexpr qint64 kMaxReplyBytes = 1024 * 1024;
constexpr int kIconSize = 32;
/// A favicon frame larger than this, or whose size can't be read first, is not decoded.
constexpr int kMaxIconSide = 256;
/// At most this many frames of an ICO are looked at.
constexpr int kMaxIconFrames = 16;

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

/// True for a dapi `<posts>` reply (converted by GelbooruClient::requestXml).
bool isPostsReply(const UpstreamResult &u)
{
    return u.ok && u.json.toObject().value(QStringLiteral("@attributes")).isObject();
}

/// The posts of a dapi `<posts>` reply; nullopt for anything else (HTML, tags, errors).
std::optional<QList<gelbooru::Post>> postsOf(const UpstreamResult &u,
                                             const core::BooruProfile &profile)
{
    if (!isPostsReply(u))
        return std::nullopt;
    return gelbooru::normalizePosts(u.json, profile);
}

qint64 countOf(const UpstreamResult &u)
{
    return isPostsReply(u) ? gelbooru::totalCount(u.json).value_or(0) : 0;
}

/// A tag that reads the same inside `( a ~ b )` and `{a ~ b}`: no OR or group characters, no
/// wildcard, no metatag and no leading `-`.
bool plainTag(const QString &tag)
{
    static const QRegularExpression bad(QStringLiteral("[\\s{}~*:]"));
    return !tag.isEmpty() && !tag.startsWith(QLatin1Char('-')) &&
           !tag.startsWith(QLatin1Char('(')) && !bad.match(tag).hasMatch();
}

QStringList tagsOf(const gelbooru::Post &post)
{
    QStringList out;
    for (const QJsonValue &v : post.json.value(QStringLiteral("tags")).toArray())
        out << v.toString();
    return out;
}

/// The first plain tag of `mine` that `theirs` lacks; empty when there is none.
QString tagOnlyIn(const QStringList &mine, const QStringList &theirs)
{
    for (const QString &tag : mine)
        if (plainTag(tag) && !theirs.contains(tag))
            return tag;
    return {};
}

/// Tag a from one post that a second post lacks, and tag b from the second post that the first
/// lacks: each tag has a post the other hasn't, so their union is larger than either alone.
/// Nothing when no two posts have such a pair.
std::optional<std::pair<QString, QString>> twoTags(const QList<gelbooru::Post> &posts)
{
    QList<QStringList> tags;
    for (const gelbooru::Post &p : posts)
        tags << tagsOf(p);
    for (qsizetype i = 0; i < tags.size(); ++i)
        for (qsizetype j = i + 1; j < tags.size(); ++j) {
            const QString a = tagOnlyIn(tags[i], tags[j]);
            const QString b = tagOnlyIn(tags[j], tags[i]);
            if (!a.isEmpty() && !b.isEmpty())
                return std::pair{a, b};
        }
    return std::nullopt;
}

const QByteArray &pngSignature()
{
    static const QByteArray signature("\x89PNG\r\n\x1a\n", 8);
    return signature;
}

quint16 le16(const QByteArray &d, qsizetype at)
{
    return qFromLittleEndian<quint16>(d.constData() + at);
}

quint32 le32(const QByteArray &d, qsizetype at)
{
    return qFromLittleEndian<quint32>(d.constData() + at);
}

bool sideFits(qint64 side)
{
    return side >= 1 && side <= kMaxIconSide;
}

/// Reads the reader's current frame only when its size, read first, is at most 256 px a side.
QImage readFrame(QImageReader &reader)
{
    const QSize size = reader.size();
    if (!size.isValid() || !sideFits(size.width()) || !sideFits(size.height()))
        return {};
    const QImage image = reader.read();
    if (image.isNull() || !sideFits(image.width()) || !sideFits(image.height()))
        return {};
    return image;
}

QImage larger(const QImage &a, const QImage &b)
{
    if (b.isNull())
        return a;
    if (a.isNull() || qint64(b.width()) * b.height() > qint64(a.width()) * a.height())
        return b;
    return a;
}

/// The largest frame of `data` in `format` (pinned) that `readFrame` reads; the first
/// `maxFrames` are looked at, or only `only` when it is set.
QImage decodePinned(QByteArray data, const QByteArray &format, int maxFrames,
                    std::optional<int> only = std::nullopt)
{
    QBuffer in(&data);
    if (!in.open(QIODevice::ReadOnly))
        return {};
    QImageReader reader(&in, format);
    reader.setDecideFormatFromContent(false);
    reader.setAutoDetectImageFormat(false);
    if (only)
        return reader.jumpToImage(*only) ? readFrame(reader) : QImage();
    QImage best;
    const int count = std::max(1, reader.imageCount());
    for (int i = 0; i < count && i < maxFrames; ++i) {
        if (i > 0 && !reader.jumpToImage(i))
            break;
        best = larger(best, readFrame(reader));
    }
    return best;
}

/// An ICO read entry by entry from its own directory, since an entry's directory size says
/// nothing about the PNG it may hold. A PNG entry is decoded as PNG from its own bytes, and only
/// when its IHDR says 1 to 256 px a side; a bitmap entry goes through the ICO reader when its
/// BITMAPINFOHEADER says so (height counts the mask too). Entries outside the data, a bad header
/// or more than 16 entries: skipped or no image.
QImage decodeIco(const QByteArray &body)
{
    constexpr qsizetype kHeader = 6, kEntry = 16;
    if (body.size() < kHeader || le16(body, 0) != 0 || le16(body, 2) != 1)
        return {};
    const int count = le16(body, 4);
    const qsizetype directoryEnd = kHeader + kEntry * count;
    if (count < 1 || count > kMaxIconFrames || body.size() < directoryEnd)
        return {};
    QImage best;
    for (int i = 0; i < count; ++i) {
        const qsizetype entry = kHeader + kEntry * i;
        const quint64 size = le32(body, entry + 8);
        const quint64 offset = le32(body, entry + 12);
        if (size == 0 || offset < quint64(directoryEnd) || offset + size > quint64(body.size()))
            continue;
        const QByteArray data = body.mid(qsizetype(offset), qsizetype(size));
        if (data.startsWith(pngSignature())) {
            // Signature (8), IHDR length (4), "IHDR" (4), then width and height, big-endian.
            if (data.size() < 24 || data.mid(12, 4) != "IHDR")
                continue;
            const qint64 width = qFromBigEndian<quint32>(data.constData() + 16);
            const qint64 height = qFromBigEndian<quint32>(data.constData() + 20);
            if (!sideFits(width) || !sideFits(height))
                continue;
            best = larger(best, decodePinned(data, "png", 1));
            continue;
        }
        if (data.size() < 40 || le32(data, 0) < 40)
            continue;
        const qint64 width = qint32(le32(data, 4));
        const qint64 height = qint32(le32(data, 8));
        if (!sideFits(width) || height < 2 || height > 2 * kMaxIconSide)
            continue;
        best = larger(best, decodePinned(body, "ico", 1, i));
    }
    return best;
}

} // namespace

QByteArray booruIconPng(const QByteArray &body)
{
    QByteArray copy = body;
    QBuffer in(&copy);
    if (!in.open(QIODevice::ReadOnly))
        return {};
    static const QList<QByteArray> allowed{"ico", "png", "gif", "bmp", "jpeg", "jpg"};
    const QByteArray format = QImageReader::imageFormat(&in).toLower();
    in.close();
    if (!allowed.contains(format))
        return {};
    const QImage best =
        format == "ico" ? decodeIco(body) : decodePinned(body, format, kMaxIconFrames);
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

struct BooruSetup::Run {
    Reply reply;
    core::BooruProfile candidate;
    Credentials typed;
    /// What the probe sends: nothing, then the typed key once the site was asked with it.
    Credentials sent;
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
        &m_run->sent, kMaxReplyBytes);
}

void BooruSetup::probe()
{
    const Params params{{"s", "post"}, {"q", "index"}, {"limit", "20"}};
    ask(params, [this, params](UpstreamResult u) {
        const QString &name = m_run->candidate.name;
        if (transient(u))
            return finish(SourceService::failureFor(u, name));
        // Only an answer that says "authentication" asks for a key; any other 401 or 403 (a
        // web server's own page) is not a booru's.
        if (u.reason == UpstreamResult::Reason::Auth && u.authReply) {
            if (!m_run->typed.isComplete())
                return finish(Result::error(QStringLiteral("SOURCE_AUTH_REQUIRED"),
                                            name + QStringLiteral(" needs a user id and API key")));
            // A site that wants a key: once more with the typed one.
            m_run->sent = m_run->typed;
            m_run->candidate.needsKey = true;
            ask(params, [this](UpstreamResult keyed) { checkKey(keyed, true); });
            return;
        }
        const auto posts = postsOf(u, m_run->candidate);
        if (!posts || posts->isEmpty())
            return finish(notABooru());
        m_run->candidate.needsKey = false;
        if (!m_run->typed.isComplete())
            return measure(*posts);
        // The site answers without a key, and one was typed: it is tested before it is stored.
        m_run->sent = m_run->typed;
        ask({{"s", "post"}, {"q", "index"}, {"limit", "1"}},
            [this, posts = *posts](UpstreamResult keyed) {
                if (checkKey(keyed, false))
                    measure(posts);
            });
    });
}

bool BooruSetup::checkKey(const UpstreamResult &u, bool measureNext)
{
    const QString &name = m_run->candidate.name;
    if (transient(u)) {
        finish(SourceService::failureFor(u, name));
        return false;
    }
    if (u.reason == UpstreamResult::Reason::Auth && !u.authReply) {
        finish(notABooru());
        return false;
    }
    const auto posts = postsOf(u, m_run->candidate);
    if (!posts || posts->isEmpty()) {
        finish(Result::error(QStringLiteral("SOURCE_AUTH_REQUIRED"),
                             name + QStringLiteral(" rejected the user id and API key")));
        return false;
    }
    if (measureNext)
        measure(*posts);
    return true;
}

void BooruSetup::measure(const QList<gelbooru::Post> &posts)
{
    if (const auto tags = twoTags(posts)) {
        m_run->tagA = tags->first;
        m_run->tagB = tags->second;
        countTags();
    } else {
        m_run->candidate.orStyle = core::OrStyle::None;
        tryGeneral();
    }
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
            // Each tag has a post the other lacks, so a union is more than the larger tag alone
            // and at most both together. Anything else (an AND, only one tag read, a group the
            // site ignored, nothing) is not proven to be an OR.
            const qint64 count = countOf(u);
            const bool works = count > std::max(m_run->countA, m_run->countB) &&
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
            const QString rating =
                posts && !posts->isEmpty()
                    ? posts->first().json.value(QStringLiteral("rating")).toString()
                    : QString();
            m_run->candidate.hasGeneral = rating == QLatin1String("general");
            // Some sites' XML writes General as `q`: asked once more, with the ratings read
            // from the JSON reply (BooruProfile::jsonRatings).
            if (rating == QLatin1String("questionable") && !m_run->candidate.jsonRatings) {
                m_run->candidate.jsonRatings = true;
                m_run->client = std::make_unique<GelbooruClient>(backend(), m_run->candidate);
                return tryGeneral();
            }
            if (!m_run->candidate.hasGeneral)
                m_run->candidate.jsonRatings = false;
            fetchIcon();
        });
}

void BooruSetup::fetchFavicon(const QString &siteHost, std::function<void(QByteArray)> done)
{
    SafeFetcher *fetcher = backend().fetcher();
    if (!fetcher)
        return done({});
    const QUrl url(QStringLiteral("https://") + siteHost + QStringLiteral("/favicon.ico"));
    fetcher->fetch(
        url, FetchKind::Icon, this,
        [this, done](const FetchResult &r) {
            if (!r.ok() || r.body.size() > kMaxIconBytes) {
                qCDebug(lcApi) << "No booru icon:" << r.errorCode;
                return done({});
            }
            // Decoded off the GUI thread. The continuation runs on this object's thread, and not
            // at all once it is gone.
            auto promise = std::make_shared<QPromise<QByteArray>>();
            QFuture<QByteArray> future = promise->future();
            promise->start();
            QThreadPool::globalInstance()->start([promise, body = r.body] {
                promise->addResult(booruIconPng(body));
                promise->finish();
            });
            future.then(this, [done](const QByteArray &png) { done(png); });
        },
        kMaxIconBytes);
}

void BooruSetup::fetchIcon()
{
    const quint64 generation = m_generation;
    // A result for a run that ended meanwhile is dropped.
    fetchFavicon(m_run->candidate.siteHost, [this, generation](QByteArray png) {
        if (m_run && generation == m_generation)
            store(std::move(png));
    });
}

void BooruSetup::refreshIcon(const QString &id, Reply reply)
{
    if (!m_registry) {
        reply(Result::internal(QStringLiteral("The boorus are not available")));
        return;
    }
    m_registry->whenLoaded([this, id, reply] {
        const auto profile = m_registry->profile(id);
        if (!profile) {
            reply(Result::notFound(QStringLiteral("No such booru")));
            return;
        }
        fetchFavicon(profile->siteHost, [this, id, reply](QByteArray png) {
            if (!m_registry) {
                reply(Result::internal(QStringLiteral("The boorus are not available")));
                return;
            }
            if (!png.isEmpty())
                return m_registry->setIcon(id, png, reply);
            // Remembered, so later starts don't ask again.
            m_registry->setIcon(id, {}, [reply](const Result &) {
                reply(Result::error(QStringLiteral("UPSTREAM_UNAVAILABLE"),
                                    QStringLiteral("No icon")));
            });
        });
    });
}

void BooruSetup::fetchMissingIcons()
{
    if (m_iconsAsked || !m_registry)
        return;
    m_iconsAsked = true;
    m_registry->whenLoaded([this] {
        for (const BooruRegistry::Entry &e : m_registry->entries())
            if (e.enabled && !e.iconTried)
                refreshIcon(e.profile.id, [](const Result &) {});
    });
}

void BooruSetup::store(QByteArray icon)
{
    // From here on the booru is reached as a stored one, or not at all.
    m_registry->setProbe(std::nullopt);
    const core::BooruProfile profile = m_run->candidate;
    const quint64 generation = m_generation;
    // Takes the booru out again when the run ended (`stop`) before the add came back: the
    // caller was told it failed.
    auto undoIfGone = [this, generation, id = profile.id](bool added) {
        if (m_run && generation == m_generation)
            return false;
        if (added && m_registry)
            m_registry->remove(id, [](const Result &) {});
        return true;
    };
    auto onAdded = [this, profile, generation, undoIfGone](const Result &added) {
        if (undoIfGone(added.ok))
            return;
        if (!added.ok || !m_run->typed.isComplete())
            return finish(added);
        const BooruSecretKeys keys = secretKeys(profile.id);
        const Credentials typed = m_run->typed;
        backend().secrets().apply(
            [keys, typed](SecretStore &s) {
                return s.set(keys.userId, typed.userId) && s.set(keys.apiKey, typed.apiKey) &&
                       s.set(keys.validated, QStringLiteral("1"));
            },
            this, [this, generation, added, undoIfGone, id = profile.id](bool stored) {
                if (undoIfGone(true))
                    return;
                if (stored) {
                    m_registry->credentialsChanged();
                    return finish(added);
                }
                qCWarning(lcApi) << "The key of a booru being added could not be stored";
                // Removing the booru also deletes whatever part of the key was written.
                m_registry->remove(id, Reply([this, generation](const Result &removed) {
                    if (!m_run || generation != m_generation)
                        return;
                    if (removed.ok)
                        return finish(Result::error(
                            QStringLiteral("SECRET_UNAVAILABLE"),
                            QStringLiteral("The key could not be stored, so the booru was not "
                                           "added")));
                    qCWarning(lcApi) << "A booru whose key could not be stored stays listed";
                    finish(Result::internal(QStringLiteral(
                        "The key could not be stored. The booru is listed without its key")));
                }));
            });
    };
    m_registry->add(profile, icon, onAdded);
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
