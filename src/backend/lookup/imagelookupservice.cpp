#include "imagelookupservice.h"

#include "backend/media/derivativeservice.h"
#include "backend/secretstore.h"
#include "backend/source/gelboorunormalize.h"
#include "backend/source/sourceservice.h"
#include "core/postkey.h"

#include <QRegularExpression>
#include <algorithm>

namespace panbooru::backend
{

namespace
{
const QString kKey = QStringLiteral("saucenao.api_key");

QString hexMd5(const QString &text)
{
    static const QRegularExpression hex(QStringLiteral("^[0-9a-fA-F]{32}$"));
    return hex.match(text).hasMatch() ? text.toLower() : QString();
}

/// A deleted post has no file to show.
bool gone(const QJsonObject &post)
{
    return post.value(QLatin1String("deleted")).toBool() ||
           post.value(QLatin1String("mediaRef")).toString().isEmpty();
}

QString failureText(const Result &r, const QString &booru)
{
    return r.code == QLatin1String("UPSTREAM_UNAVAILABLE")
               ? booru + QStringLiteral(" can't be reached")
               : QString(r.message).remove(QRegularExpression(QStringLiteral("\\.$")));
}
} // namespace

ImageLookupService::ImageLookupService(Backend &backend) : Service(backend), m_client(backend)
{
    m_pool.setMaxThreadCount(1);
}

ImageLookupService::~ImageLookupService()
{
    ImageLookupService::stop();
}

void ImageLookupService::start()
{
    connect(&backend(), &Backend::changed, this, [this](const QString &kind) {
        if (kind == QLatin1String("safeMode"))
            cancel();
    });
}

void ImageLookupService::stop()
{
    begin();
    m_pool.waitForDone();
}

bool ImageLookupService::running() const
{
    return m_status.state == State::CheckingGelbooru || m_status.state == State::AskingSauceNao;
}

void ImageLookupService::begin()
{
    ++m_run;
    m_cancelled->store(true);
    m_cancelled = std::make_shared<std::atomic_bool>(false);
    if (const auto abort = std::exchange(m_abortUpload, {}))
        abort();
    if (m_pictureRequest)
        if (auto *media = backend().service<DerivativeService>())
            media->cancel(m_pictureRequest);
    m_pictureRequest = 0;
    m_status = {};
    m_failed = Step::None;
    m_md5.clear();
    m_tooLarge = false;
    m_keepHere = false;
    m_post = {};
    m_candidates.clear();
}

void ImageLookupService::cancel()
{
    const bool was = m_status.state != State::Idle;
    begin();
    if (was)
        emit changed();
}

void ImageLookupService::set(State state, const QString &message)
{
    m_status.state = state;
    m_status.message = message;
    emit changed();
}

void ImageLookupService::fail(Step step, State state, const QString &message)
{
    m_failed = step;
    set(state, message);
}

void ImageLookupService::prepare(std::function<LookupImage(const std::atomic_bool &)> work,
                                 Prepared then)
{
    m_pool.start([this, run = m_run, cancelled = m_cancelled, work = std::move(work),
                  then = std::move(then)] {
        if (cancelled->load())
            return;
        LookupImage image = work(*cancelled);
        // `stop` waits for the pool before `this` goes.
        QMetaObject::invokeMethod(this, [this, run, then, image = std::move(image)] {
            if (current(run))
                then(image);
        }, Qt::QueuedConnection);
    });
}

void ImageLookupService::lookUpFile(const QString &path)
{
    begin();
    set(State::CheckingGelbooru);
    prepare([path](const std::atomic_bool &c) { return prepareLookupFile(path, c); },
            [this](const LookupImage &image) {
                if (image.kind == LookupImage::Kind::Unreadable) {
                    set(State::Unreadable);
                    return;
                }
                m_md5 = image.md5;
                m_tooLarge = image.tooLarge;
                m_status.video = image.kind == LookupImage::Kind::Video;
                m_status.picture = image.picture;
                emit changed();
                checkGelbooru();
            });
}

void ImageLookupService::lookUpImage(const QImage &image)
{
    begin();
    if (image.isNull()) {
        set(State::Unreadable);
        return;
    }
    set(State::AskingSauceNao);
    prepare([image](const std::atomic_bool &) {
        LookupImage out;
        out.picture = lookupPicture(image);
        return out;
    }, [this](const LookupImage &image) {
        m_status.picture = image.picture;
        emit changed();
        afterExactMiss();
    });
}

void ImageLookupService::lookUpPost(const PostSource &post)
{
    begin();
    m_post = post;
    m_status.video = post.video;
    m_md5 = hexMd5(post.md5);
    set(State::CheckingGelbooru);
    if (!m_md5.isEmpty()) {
        loadPostPicture(); // for the window; the check doesn't wait for it
        checkGelbooru();
        return;
    }
    // That booru gave no md5: a file already on disk has one.
    auto *media = backend().service<DerivativeService>();
    if (!media) {
        fail(Step::Picture, State::Failed, QStringLiteral("The image couldn't be loaded"));
        return;
    }
    media->localFile(post.fileRef, this, [this, run = m_run](const QString &path) {
        if (!current(run))
            return;
        prepare([path](const std::atomic_bool &c) {
            return path.isEmpty() ? LookupImage() : prepareLookupFile(path, c);
        }, [this](const LookupImage &image) {
            m_md5 = image.md5;
            m_status.picture = image.picture;
            loadPostPicture();
            if (m_md5.isEmpty())
                afterExactMiss();
            else
                checkGelbooru();
        });
    });
}

void ImageLookupService::loadPostPicture()
{
    auto *media = backend().service<DerivativeService>();
    if (!media || !m_status.picture.isNull() || m_pictureRequest)
        return;
    DerivativeService::Request request;
    request.ref = m_post.pictureRef.isEmpty() ? m_post.fileRef : m_post.pictureRef;
    request.recipe = Recipe::Display;
    request.priority = 5;
    const auto missing = [this] {
        m_pictureRequest = 0;
        if (m_status.state == State::AskingSauceNao) // waited for
            fail(Step::Picture, State::Failed, QStringLiteral("The image couldn't be loaded"));
    };
    m_pictureRequest = media->request(request, this, [this, run = m_run, missing](
                                                         const DerivativeService::Result &r) {
        if (!current(run))
            return;
        if (!r.ok) {
            missing();
            return;
        }
        prepare([path = r.path](const std::atomic_bool &c) { return prepareLookupFile(path, c); },
                [this, missing](const LookupImage &image) {
                    if (image.picture.isNull()) {
                        missing();
                        return;
                    }
                    m_pictureRequest = 0;
                    m_status.picture = image.picture;
                    emit changed();
                    if (m_status.state == State::AskingSauceNao)
                        afterExactMiss();
                });
    });
}

void ImageLookupService::checkGelbooru()
{
    set(State::CheckingGelbooru);
    auto *source = backend().service<SourceService>();
    GelbooruClient *client = source ? source->clientFor(core::kGelbooru) : nullptr;
    if (!client) {
        fail(Step::Exact, State::Failed,
             source ? source->unusableReason(core::kGelbooru) : QStringLiteral("Gelbooru can't be reached"));
        return;
    }
    // Asked without any rating: a post that safe mode hides is an exact match too, and the image
    // must not be sent for it.
    client->request(
        {{"s", "post"}, {"q", "index"}, {"tags", QStringLiteral("md5:") + m_md5}, {"limit", "1"}},
        this, [this, run = m_run](const UpstreamResult &u) {
            if (!current(run))
                return;
            const QString name = QStringLiteral("Gelbooru");
            if (!u.ok) {
                fail(Step::Exact, State::Failed, failureText(SourceService::failureFor(u), name));
                return;
            }
            const auto posts = gelbooru::normalizePosts(u.json);
            if (posts.isEmpty()) {
                // Only a list that says it is empty counts as "Gelbooru doesn't have it".
                if (!u.json.toObject().value(QLatin1String("@attributes")).isObject() ||
                    gelbooru::totalCount(u.json) != 0) {
                    fail(Step::Exact, State::Failed,
                         QStringLiteral("Gelbooru returned an unreadable response"));
                    return;
                }
                m_status.exactChecked = true;
                afterExactMiss();
                return;
            }
            if (posts.first().md5.toLower() != m_md5) {
                fail(Step::Exact, State::Failed,
                     QStringLiteral("Gelbooru returned an unreadable response"));
                return;
            }
            openExact(posts.first().id);
        });
}

void ImageLookupService::openExact(const QString &postId)
{
    // Asked again by its id: this applies the rules of a safe workspace.
    backend().service<SourceService>()->postById(postId, [this, run = m_run](const Result &r) {
        if (!current(run))
            return;
        const QJsonObject post = r.data.toObject().value(QLatin1String("post")).toObject();
        if (r.ok && !gone(post))
            open(post.value(QLatin1String("id")).toString());
        else if (r.ok || r.code == QLatin1String("NOT_FOUND")) {
            // Goes on as a miss does, up to the upload, so that nothing tells a hidden post apart.
            m_status.exactChecked = true;
            m_keepHere = true;
            afterExactMiss();
        } else
            fail(Step::Exact, State::Failed, failureText(r, QStringLiteral("Gelbooru")));
    });
}

void ImageLookupService::afterExactMiss()
{
    if (m_status.video) {
        set(State::NoMatchVideo);
        return;
    }
    if (m_tooLarge) {
        set(State::TooLarge);
        return;
    }
    set(State::AskingSauceNao);
    SecretStore &secrets = backend().secrets();
    secrets.preload({kKey});
    secrets.whenLoaded({kKey}, this, [this, run = m_run] {
        if (!current(run) || m_status.state != State::AskingSauceNao)
            return;
        SecretStore &store = backend().secrets();
        emit keyChanged();
        if (!store.readable(kKey)) {
            fail(Step::SauceNao, State::KeyUnreadable);
            return;
        }
        const QString key = store.get(kKey);
        if (key.isEmpty()) {
            fail(Step::SauceNao, State::NoKey);
            return;
        }
        if (m_status.picture.isNull()) {
            if (m_post.fileRef.isEmpty() && m_post.pictureRef.isEmpty())
                set(State::Unreadable);
            else
                loadPostPicture(); // comes back here with it, or fails
            return;
        }
        if (m_keepHere)
            set(State::NoMatch);
        else
            sendImage(key);
    });
}

void ImageLookupService::sendImage(const QString &key)
{
    if (m_abortUpload || m_keepHere)
        return; // one request per lookup
    m_abortUpload = [] {};
    const QImage picture = m_status.picture;
    auto jpeg = std::make_shared<QByteArray>();
    prepare([picture, jpeg](const std::atomic_bool &) {
        *jpeg = lookupJpeg(picture);
        return LookupImage();
    }, [this, jpeg, key](const LookupImage &) {
        if (jpeg->isEmpty()) {
            m_abortUpload = {};
            set(State::Unreadable);
            return;
        }
        m_abortUpload = m_client.search(*jpeg, key, this, [this](const SauceNaoReply &reply) {
            m_abortUpload = {};
            answered(reply);
        });
    });
}

void ImageLookupService::answered(const SauceNaoReply &reply)
{
    using Outcome = SauceNaoReply::Outcome;
    if (reply.dailyLeft >= 0 && reply.dailyLeft != m_searchesLeft) {
        m_searchesLeft = reply.dailyLeft;
        emit keyChanged();
    }
    switch (reply.outcome) {
    case Outcome::Ok:
        m_candidates = reply.matches.mid(0, kLoadedMatches);
        loadMatches();
        return;
    case Outcome::KeyRefused:
        fail(Step::SauceNao, State::KeyRefused);
        return;
    case Outcome::ShortLimit:
        m_status.waitMs = reply.waitMs;
        fail(Step::SauceNao, State::ShortLimit);
        return;
    case Outcome::DailyLimit:
        fail(Step::SauceNao, State::DailyLimit);
        return;
    case Outcome::Unreachable:
        fail(Step::SauceNao, State::SauceNaoUnreachable);
        return;
    }
}

void ImageLookupService::loadMatches()
{
    if (m_candidates.isEmpty()) {
        set(State::NoMatch);
        return;
    }
    set(State::AskingSauceNao);
    struct Loading {
        QList<Match> matches; ///< by candidate; no post when gone or hidden
        qsizetype left = 0;
        QString failure;
    };
    auto loading = std::make_shared<Loading>();
    loading->matches.resize(m_candidates.size());
    loading->left = m_candidates.size();
    auto *source = backend().service<SourceService>();
    for (qsizetype i = 0; i < m_candidates.size(); ++i) {
        loading->matches[i].similarity = m_candidates.at(i).similarity;
        source->postById(m_candidates.at(i).postId, [this, loading, i, run = m_run](const Result &r) {
            if (!current(run))
                return;
            const QJsonObject post = r.data.toObject().value(QLatin1String("post")).toObject();
            if (r.ok && !gone(post))
                loading->matches[i].post = post;
            else if (!r.ok && r.code != QLatin1String("NOT_FOUND"))
                loading->failure = failureText(r, QStringLiteral("Gelbooru"));
            if (--loading->left > 0)
                return;
            if (!loading->failure.isEmpty()) {
                fail(Step::Matches, State::Failed, loading->failure);
                return;
            }
            loading->matches.removeIf([](const Match &m) { return m.post.isEmpty(); });
            decide(loading->matches);
        });
    }
}

void ImageLookupService::decide(QList<Match> matches)
{
    if (matches.isEmpty()) {
        set(State::NoMatch);
        return;
    }
    const auto strong = std::count_if(matches.cbegin(), matches.cend(),
                                      [](const Match &m) { return m.similarity >= kStrong; });
    if (strong == 1) {
        open(matches.first().post.value(QLatin1String("id")).toString());
        return;
    }
    m_status.matches = matches.mid(0, kShownMatches);
    set(State::Matches);
}

void ImageLookupService::open(const QString &postKey)
{
    begin();
    emit changed();
    emit found(postKey);
}

void ImageLookupService::retry()
{
    const Step step = std::exchange(m_failed, Step::None);
    m_status.waitMs = 0;
    switch (step) {
    case Step::None:
        return;
    case Step::Exact:
        checkGelbooru();
        return;
    case Step::SauceNao:
        if (m_status.state == State::KeyUnreadable)
            backend().secrets().retryUnreadable();
        afterExactMiss();
        return;
    case Step::Picture:
        set(State::AskingSauceNao);
        afterExactMiss();
        return;
    case Step::Matches:
        loadMatches();
        return;
    }
}

ImageLookupService::KeyStatus ImageLookupService::keyStatus() const
{
    KeyStatus out;
    SecretStore &secrets = backend().secrets();
    out.unreadable = !secrets.readable(kKey) && !secrets.pending(kKey);
    out.saved = secrets.readable(kKey) && !secrets.get(kKey).isEmpty();
    out.searchesLeft = m_searchesLeft;
    return out;
}

void ImageLookupService::refreshKey(bool retry)
{
    SecretStore &secrets = backend().secrets();
    secrets.preload({kKey});
    if (retry)
        secrets.retryUnreadable();
    secrets.whenLoaded({kKey}, this, [this] { emit keyChanged(); });
}

void ImageLookupService::saveKey(const QString &key, Reply reply)
{
    const QString trimmed = key.trimmed();
    if (!SauceNaoClient::isKey(trimmed)) {
        reply(Result::badRequest(QStringLiteral("This can't be a SauceNAO key")));
        return;
    }
    backend().secrets().preload({kKey});
    backend().secrets().apply([trimmed](SecretStore &s) { return s.set(kKey, trimmed); }, this,
                              [this, reply](bool ok) {
                                  if (ok)
                                      m_searchesLeft = -1; // maybe another account's
                                  emit keyChanged();
                                  reply(ok ? Result::success()
                                           : Result::error("SECRET_UNAVAILABLE",
                                                           "The key could not be stored"));
                              });
}

void ImageLookupService::removeKey(Reply reply)
{
    backend().secrets().apply([](SecretStore &s) { return s.remove(kKey); }, this,
                              [this, reply](bool ok) {
                                  if (ok)
                                      m_searchesLeft = -1;
                                  emit keyChanged();
                                  reply(ok ? Result::success()
                                           : Result::error("SECRET_UNAVAILABLE",
                                                           "The key could not be removed"));
                              });
}

} // namespace panbooru::backend
