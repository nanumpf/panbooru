#include "viewersupport.h"
#include "appcontext.h"

#include "apibridge.h"
#include "mediaimageprovider.h"
#include "reducedmotion.h"
#include "backend/media/derivativeservice.h"
#include "backend/notes/notesservice.h"
#include "backend/source/sourceservice.h"
#include "core/postkey.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QFileInfo>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <QPointer>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>

using namespace panbooru::core;

namespace
{
QString key(const QString &viewKey, const char *name)
{
    return QStringLiteral("viewer/%1/%2")
        .arg(viewKey.isEmpty() ? QStringLiteral("_") : viewKey, QLatin1String(name));
}
} // namespace

QString ViewerSupport::tagBooru(const QString &postKey)
{
    const QString booru = panbooru::core::PostKey::parse(postKey).booru;
    return panbooru::core::isBooruHost(booru) ? booru : panbooru::core::kGelbooru;
}

QString ViewerSupport::actId(const QVariantMap &post) const
{
    return actedKey(post);
}

QStringList ViewerSupport::actIds(const QJSValue &posts) const
{
    const QString actKey = QStringLiteral("actId");
    const QString idKey = QStringLiteral("id");
    const qint64 count = posts.isObject() ? posts.property(QStringLiteral("length")).toInt() : 0;
    QStringList out;
    out.reserve(count);
    for (qint64 i = 0; i < count; ++i) {
        const QJSValue post = posts.property(quint32(i));
        if (!post.isObject())
            continue;
        // actedKey, on the JS values.
        const QJSValue acted = post.property(actKey);
        out.append((acted.toBool() ? acted : post.property(idKey)).toString());
    }
    return out;
}

QVariantMap ViewerSupport::tagMeta(const QStringList &names, const QString &postKey) const
{
    QVariantMap out;
    const auto cache = m_caches.constFind(tagBooru(postKey));
    if (cache == m_caches.constEnd())
        return out;
    const auto known = cache->read(names);
    for (auto it = known.cbegin(); it != known.cend(); ++it) {
        const QVariant count = std::isfinite(it->count) ? QVariant(it->count) : QVariant();
        out.insert(it.key(), QVariantMap{{"category", it->category}, {"count", count}});
    }
    return out;
}

void ViewerSupport::ensureTags(const QStringList &names, const QString &postKey, bool ahead)
{
    auto *source = service<panbooru::backend::SourceService>();
    if (!source)
        return;
    const QString booru = tagBooru(postKey);
    const auto batches = m_caches[booru].planFetch(names);
    if (batches.isEmpty())
        return;
    QPointer<ViewerSupport> self(this);
    if (!source->hasPostTagInfo(booru)) {
        fetchTags(booru, batches);
        return;
    }
    // One request for the post's tags fills the cache the lookups read: they ask for none.
    QStringList all;
    for (const QStringList &batch : batches)
        all << batch;
    source->cachePostTags(postKey, all, ahead, this, [self, booru, batches](bool ok) {
        if (!self)
            return;
        if (ok) {
            self->fetchTags(booru, batches);
            return;
        }
        // Like a failed lookup: nothing announced, the next post or reopen asks again.
        for (const QStringList &batch : batches)
            self->m_caches[booru].finishBatch(batch);
    });
}

void ViewerSupport::fetchTags(const QString &booru, const QList<QStringList> &batches)
{
    auto *source = service<panbooru::backend::SourceService>();
    if (!source)
        return;
    for (const QStringList &batch : batches) {
        QPointer<ViewerSupport> self(this);
        source->tagsOn(
            booru, batch, [self, booru, batch](const panbooru::backend::Result &r) {
                // Replies may come from any thread; the cache is touched on the GUI thread only.
                if (!self)
                    return;
                QMetaObject::invokeMethod(self.data(), [self, booru, batch, r]() {
                    if (!self)
                        return;
                    TagMetaCache &cache = self->m_caches[booru];
                    cache.finishBatch(batch);
                    // A failed lookup announces nothing: the viewer would ask again at once and
                    // loop. The next post or reopen retries.
                    if (!r.ok)
                        return;
                    QList<TagRow> rows;
                    QSet<QString> returned;
                    const auto tags = r.data.toObject().value("tags").toArray();
                    for (const auto &t : tags) {
                        const auto o = t.toObject();
                        // A count the booru doesn't know is null (or -1): no number.
                        const double count = o.value("count").toDouble(-1);
                        rows.push_back({o.value("name").toString(), o.value("category").toString(),
                                        count >= 0 ? count : std::nan("")});
                        returned.insert(rows.last().name);
                    }
                    // Names the booru does not know (or knows under another spelling) are cached
                    // as unknown, shown like an uncategorized tag, and not fetched again. Names whose
                    // request failed are left out: the next post asks for them again.
                    for (const auto &name : r.data.toObject().value("unanswered").toArray())
                        returned.insert(name.toString());
                    for (const QString &name : batch)
                        if (!returned.contains(name))
                            rows.push_back({name, QString(), std::nan("")});
                    cache.write(rows);
                    emit self->tagsChanged();
                });
            });
    }
}

bool ViewerSupport::reducedMotion() const
{
    return panbooru::app::systemReducedMotion();
}

bool ViewerSupport::panelOpen(const QString &viewKey) const
{
    return QSettings().value(key(viewKey, "panelOpen"), false).toBool();
}

void ViewerSupport::setPanelOpen(const QString &viewKey, bool open)
{
    QSettings().setValue(key(viewKey, "panelOpen"), open);
}

int ViewerSupport::panelWidth(const QString &viewKey) const
{
    return QSettings().value(key(viewKey, "panelWidth"), 310).toInt();
}

void ViewerSupport::setPanelWidth(const QString &viewKey, int width)
{
    QSettings().setValue(key(viewKey, "panelWidth"), width);
}

void ViewerSupport::probeSize(const QString &path, const QJSValue &callback)
{
    // The size of the original once it is on disk (saved, or downloaded for viewing); -1 before.
    // Never downloads anything itself.
    QJSValue cb = callback;
    auto *svc = service<panbooru::backend::DerivativeService>();
    const QString ref = mediaRefForPath(path);
    if (!svc || ref.isEmpty()) {
        if (cb.isCallable())
            cb.call({-1});
        return;
    }
    // The lookup copies and drops its callback on a database thread (replyOn).
    const auto reply =
        panbooru::app::replyOn(this, [cb](const panbooru::backend::Result &r) mutable {
            if (cb.isCallable())
                cb.call({r.data.toDouble()});
        });
    svc->localSize(ref, this, [reply](qint64 bytes) {
        reply(panbooru::backend::Result::success(double(bytes)));
    });
}

void ViewerSupport::notes(const QVariantMap &post, const QJSValue &callback)
{
    QJSValue cb = callback;
    auto *svc = service<panbooru::backend::NotesService>();
    if (!svc) {
        if (cb.isCallable())
            cb.call({qjsEngine(this) ? qjsEngine(this)->newArray() : QJSValue()});
        return;
    }
    QPointer<ViewerSupport> self(this);
    QJsonObject asked = QJsonObject::fromVariantMap(post);
    asked.insert(QStringLiteral("id"), actedKey(post));
    svc->notes(asked,
               panbooru::app::replyOn(this, [self, cb](const panbooru::backend::Result &r) mutable {
                   if (!self || !cb.isCallable())
                       return;
                   QJSEngine *engine = qjsEngine(self.data());
                   if (!engine)
                       return;
                   const QVariantList notes =
                       r.ok ? r.data.toObject().value(QStringLiteral("notes")).toArray().toVariantList()
                            : QVariantList();
                   cb.call({engine->toScriptValue(notes)});
               }));
}

void ViewerSupport::warm(const QVariantList &requests, const QString &stillPath, double width,
                         double height, bool decode, double dpr)
{
    const auto providerId = [](QString path) {
        return path.startsWith(QLatin1String("/api/")) ? path.mid(5) : path;
    };
    if (!stillPath.isEmpty()) {
        // Image scales sourceSize (ViewerStage: the post's size, at most 4096) by the window's
        // device pixel ratio before asking the provider; the preview thumb asks for 320x320.
        const qreal scale = dpr > 0 ? dpr : 1.0;
        const QSize stage = (QSizeF(std::min(std::max(width, 1.0), 4096.0),
                                    std::min(std::max(height, 1.0), 4096.0)) * scale).toSize();
        MediaImageProvider::preload(appBackend(), providerId(stillPath), stage, decode);
        if (!decode)
            return;
        const QSize thumb = (QSizeF(320, 320) * scale).toSize();
        for (const QVariant &value : requests) {
            const QString url = value.toMap().value("url").toString();
            if (url.contains(QLatin1String("recipe=thumb")))
                MediaImageProvider::preload(appBackend(), providerId(url), thumb, true);
        }
        return;
    }
    // Video or animated: fetch the original file into the media cache, once per session.
    auto *svc = service<panbooru::backend::DerivativeService>();
    for (const QVariant &value : requests) {
        const QString url = value.toMap().value("url").toString();
        const QString ref = mediaRefForPath(url);
        if (!svc || ref.isEmpty() || url.contains(QLatin1String("recipe=")) || m_fetched.contains(ref))
            continue;
        m_fetched.insert(ref);
        panbooru::backend::DerivativeService::Request req;
        req.ref = ref;
        req.priority = -1;
        svc->request(req, this, [](const panbooru::backend::DerivativeService::Result &) {});
    }
}

void ViewerSupport::fetchToFile(const QString &path, const QJSValue &callback)
{
    // The original is a local file (stored, or cached after a policy-checked fetch).
    if (m_bridge)
        m_bridge->resolveFile(path, callback);
}

ViewerSupport *ViewerSupport::create(QQmlEngine *engine, QJSEngine *)
{
    auto *context = panbooru::app::AppContext::of(engine);
    auto *support = new ViewerSupport(context ? context->backend() : nullptr);
    support->m_bridge = context ? context->bridge() : nullptr;
    return support;
}

void ViewerSupport::backendChanged()
{
}
