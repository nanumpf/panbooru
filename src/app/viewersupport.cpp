#include "viewersupport.h"
#include "appcontext.h"

#include "apibridge.h"
#include "backend/media/derivativeservice.h"
#include "backend/source/sourceservice.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QFileInfo>
#include <QSet>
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

QVariantMap ViewerSupport::tagMeta(const QStringList &names) const
{
    QVariantMap out;
    const auto known = m_cache.read(names);
    for (auto it = known.cbegin(); it != known.cend(); ++it)
        out.insert(it.key(), QVariantMap{{"category", it->category}, {"count", it->count}});
    return out;
}

void ViewerSupport::ensureTags(const QStringList &names)
{
    auto *source = service<panbooru::backend::SourceService>();
    if (!source)
        return;
    const auto batches = m_cache.planFetch(names);
    for (const QStringList &batch : batches) {
        QPointer<ViewerSupport> self(this);
        source->tags(
            batch, [self, batch](const panbooru::backend::Result &r) {
                // Replies may come from any thread; the cache is touched on the GUI thread only.
                if (!self)
                    return;
                QMetaObject::invokeMethod(self.data(), [self, batch, r]() {
                    if (!self)
                        return;
                    self->m_cache.finishBatch(batch);
                    // A failed lookup announces nothing: the viewer would ask again at once and
                    // loop. The next post or reopen retries.
                    if (!r.ok)
                        return;
                    QList<TagRow> rows;
                    QSet<QString> returned;
                    const auto tags = r.data.toObject().value("tags").toArray();
                    for (const auto &t : tags) {
                        const auto o = t.toObject();
                        rows.push_back({o.value("name").toString(), o.value("category").toString(),
                                        o.value("count").toDouble()});
                        returned.insert(rows.last().name);
                    }
                    // Names Gelbooru does not know (or knows under another spelling) are cached
                    // as unknown, shown like an uncategorized tag, and not fetched again.
                    for (const QString &name : batch)
                        if (!returned.contains(name))
                            rows.push_back({name, QString(), std::nan("")});
                    self->m_cache.write(rows);
                    emit self->tagsChanged();
                });
            });
    }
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
    svc->localSize(ref, this, [cb](qint64 bytes) mutable {
        if (cb.isCallable())
            cb.call({double(bytes)});
    });
}

void ViewerSupport::warm(const QVariantList &)
{
    // Cache warming went with the HTTP layer; media is served from the local store.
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
