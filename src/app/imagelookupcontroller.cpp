#include "imagelookupcontroller.h"
#include "appcontext.h"
#include "lookupimageprovider.h"
#include "lookupinput.h"

#include "backend/lookup/imagelookupservice.h"
#include "core/postkey.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QUrl>
#include <cmath>

using panbooru::app::LookupInput;
using panbooru::backend::ImageLookupService;
using panbooru::backend::Result;
namespace core = panbooru::core;

namespace
{
/// The post's key: a saved item carries it as `remoteId`.
QString keyOf(const QVariantMap &post)
{
    const QString remote = post.value(QStringLiteral("remoteId")).toString();
    return remote.isEmpty() ? core::actedKey(post) : remote;
}
} // namespace

ImageLookupController::ImageLookupController(QObject *parent) : QObject(parent) {}

ImageLookupController::ImageLookupController(panbooru::backend::Backend *backend, QObject *parent)
    : ImageLookupController(parent)
{
    setBackend(backend);
}

ImageLookupController *ImageLookupController::create(QQmlEngine *engine, QJSEngine *)
{
    return new ImageLookupController(panbooru::app::AppContext::backendOf(engine));
}

ImageLookupService *ImageLookupController::lookup() const
{
    return service<ImageLookupService>();
}

void ImageLookupController::backendChanged()
{
    for (const QMetaObject::Connection &c : std::as_const(m_connections))
        disconnect(c);
    m_connections.clear();
    if (ImageLookupService *s = lookup()) {
        m_connections << connect(s, &ImageLookupService::changed, this,
                                 &ImageLookupController::refresh)
                      << connect(s, &ImageLookupService::found, this,
                                 &ImageLookupController::postFound)
                      << connect(s, &ImageLookupService::keyChanged, this,
                                 &ImageLookupController::refreshKeyStatus);
    }
    refresh();
    refreshKeyStatus();
}

void ImageLookupController::refresh()
{
    using State = ImageLookupService::State;
    m_open = m_busy = m_error = m_video = false;
    m_message.clear();
    m_detail.clear();
    m_action.clear();
    m_picture.clear();
    m_matches.clear();
    ImageLookupService *s = lookup();
    if (!s) {
        emit changed();
        return;
    }
    const ImageLookupService::Status &status = s->status();
    m_open = status.state != State::Idle;
    m_busy = s->running();
    m_video = status.video;
    m_picture = LookupImageProvider::urlFor(status.picture);
    const auto failed = [&](const QString &message, const QString &action) {
        m_error = true;
        m_message = message;
        m_action = action;
    };
    // In a safe workspace the file may be there and hidden, which must not show either way.
    const QString noSuchFile = appBackend()->safeMode() ? tr("No match found.")
                                                        : tr("This exact file isn't on Gelbooru.");
    const QString retry = QStringLiteral("retry"), settings = QStringLiteral("settings");
    switch (status.state) {
    case State::Idle:
        break;
    case State::CheckingGelbooru:
        m_message = tr("Checking Gelbooru for this file");
        break;
    case State::AskingSauceNao:
        m_message = tr("Asking SauceNAO");
        break;
    case State::Matches:
        m_message = tr("Possible matches");
        for (const ImageLookupService::Match &m : status.matches) {
            const QVariantMap post = m.post.toVariantMap();
            m_matches.append(QVariantMap{
                {QStringLiteral("id"), post.value(QStringLiteral("id"))},
                {QStringLiteral("similarity"), int(std::floor(m.similarity))},
                {QStringLiteral("width"), post.value(QStringLiteral("width"))},
                {QStringLiteral("height"), post.value(QStringLiteral("height"))},
                {QStringLiteral("video"),
                 post.value(QStringLiteral("kind")).toString() == QLatin1String("video")},
                {QStringLiteral("post"), post}});
        }
        break;
    case State::NoMatch:
        m_message = tr("No match found.");
        break;
    case State::NoMatchVideo:
        m_message = tr("No match found.");
        m_detail = tr("Videos are only found when the exact file is on Gelbooru.");
        break;
    case State::NoKey:
        m_action = settings;
        if (status.exactChecked) {
            m_message = noSuchFile;
            m_detail = tr("To search by image, add a SauceNAO key.");
        } else {
            m_message = tr("To search by image, add a SauceNAO key.");
        }
        break;
    case State::KeyUnreadable:
        failed(tr("The SauceNAO key could not be read."), retry);
        break;
    case State::ShortLimit:
        m_message = tr("SauceNAO's search limit is used up.");
        m_detail = tr("Try again in %1 s.").arg((status.waitMs + 999) / 1000);
        break;
    case State::DailyLimit:
        m_message = tr("SauceNAO's search limit is used up.");
        m_detail = tr("Try again tomorrow.");
        break;
    case State::KeyRefused:
        failed(tr("SauceNAO refused the key."), settings);
        break;
    case State::SauceNaoUnreachable:
        failed(tr("SauceNAO can't be reached."), retry);
        break;
    case State::Failed:
        failed(status.message + QLatin1Char('.'), retry);
        break;
    case State::Unreadable:
        failed(tr("This file can't be read as an image."), {});
        break;
    case State::TooLarge:
        m_message = noSuchFile;
        m_detail = tr("The image is too large to search by image.");
        break;
    }
    emit changed();
}

void ImageLookupController::refreshKeyStatus()
{
    ImageLookupService::KeyStatus status;
    if (const ImageLookupService *s = lookup())
        status = s->keyStatus();
    if (status.saved == m_keySaved && status.unreadable == m_keyUnreadable &&
        status.searchesLeft == m_searchesLeft)
        return;
    m_keySaved = status.saved;
    m_keyUnreadable = status.unreadable;
    m_searchesLeft = status.searchesLeft;
    emit keyChanged();
}

bool ImageLookupController::offers(const QVariantMap &post) const
{
    const QString key = keyOf(post);
    if (key.isEmpty() || core::PostKey::parse(key).booru == core::kGelbooru)
        return false;
    for (const QVariant &copy : post.value(QStringLiteral("copies")).toList())
        if (core::PostKey::parse(copy.toMap().value(QStringLiteral("id")).toString()).booru ==
            core::kGelbooru)
            return false;
    return true;
}

void ImageLookupController::findPost(const QVariantMap &post)
{
    ImageLookupService *s = lookup();
    if (!s || !offers(post))
        return;
    const auto text = [&](const char *name) {
        return post.value(QLatin1String(name)).toString();
    };
    ImageLookupService::PostSource source;
    source.md5 = text("md5");
    if (source.md5.isEmpty())
        source.md5 = appBackend()->postHashes().md5(keyOf(post));
    source.fileRef = text("mediaRef");
    if (source.fileRef.isEmpty() && !text("remoteId").isEmpty()) // a saved item
        source.fileRef = QStringLiteral("i:") + text("id");
    source.video = text("kind") == QLatin1String("video");
    source.pictureRef = source.video ? text("previewRef") : text("sampleRef");
    s->lookUpPost(source);
}

bool ImageLookupController::paste()
{
    const QClipboard *clipboard = QGuiApplication::clipboard();
    return clipboard && lookUp(clipboard->mimeData());
}

bool ImageLookupController::lookUp(const QMimeData *data)
{
    ImageLookupService *s = lookup();
    if (!s)
        return false;
    const LookupInput input = LookupInput::of(data);
    switch (input.kind) {
    case LookupInput::Kind::None:
        return false;
    case LookupInput::Kind::File:
        s->lookUpFile(input.path);
        return true;
    case LookupInput::Kind::Image:
        s->lookUpImage(LookupInput::image(data));
        return true;
    }
    return false;
}

void ImageLookupController::retry()
{
    if (ImageLookupService *s = lookup())
        s->retry();
}

void ImageLookupController::close()
{
    if (ImageLookupService *s = lookup())
        s->cancel();
}

void ImageLookupController::refreshKey(bool retry)
{
    if (ImageLookupService *s = lookup())
        s->refreshKey(retry);
}

void ImageLookupController::saveKey(const QString &key)
{
    if (ImageLookupService *s = lookup())
        s->saveKey(key, panbooru::app::replyOn(this, [this](const Result &r) {
            if (r.ok)
                emit keyStored();
            else
                emit keyFailed(r.message);
        }));
}

void ImageLookupController::removeKey()
{
    if (ImageLookupService *s = lookup())
        s->removeKey(panbooru::app::replyOn(this, [this](const Result &r) {
            if (!r.ok)
                emit keyFailed(r.message);
        }));
}

void ImageLookupController::openKeyPage()
{
    QDesktopServices::openUrl(QUrl(QStringLiteral("https://saucenao.com/user.php?page=search-api")));
}
