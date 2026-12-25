#include "removalscontroller.h"
#include "appcontext.h"

#include "backendaccess.h"
#include "backend/library/itemservice.h"

using namespace panbooru::app;
namespace backend = panbooru::backend;

RemovalsController::RemovalsController(QObject *parent) : QObject(parent)
{
    m_refresh.setSingleShot(true);
    m_refresh.setInterval(60);
    connect(&m_refresh, &QTimer::timeout, this, [this] { refresh(std::function<void(const QString &)>()); });
}

RemovalsController::RemovalsController(panbooru::backend::Backend *backend, QObject *parent) : RemovalsController(parent)
{
    setBackend(backend);
}

void RemovalsController::backendChanged()
{
    // Removals and undos announce themselves as favorite, album or item changes.
    if (backend::Backend *be = appBackend()) {
        connect(be, &backend::Backend::changed, this, [this](const QString &kind) {
            if (kind == QLatin1String("favorites") || kind == QLatin1String("albums")
                || kind == QLatin1String("items"))
                m_refresh.start();
        });
        // Its time to undo goes on after a backup, also when it seemed over during that.
        connect(be, &backend::Backend::maintenanceChanged, this, [this](bool on) {
            if (!on)
                m_refresh.start();
        });
    }
    m_refresh.start();
}

RemovalsController::~RemovalsController() = default;

RemovalsController *RemovalsController::create(QQmlEngine *engine, QJSEngine *)
{
    return new RemovalsController(panbooru::app::AppContext::backendOf(engine));
}

void RemovalsController::note(const QString &id)
{
    if (m_removalId == id)
        return;
    m_removalId = id;
    emit removalIdChanged();
}

void RemovalsController::refresh(std::function<void(const QString &)> done)
{
    auto *items = service<backend::library::ItemService>();
    if (!items)
        return;
    items->currentRemoval(replyOn(this, [this, done = std::move(done)](const backend::Result &r) {
        if (r.ok)
            note(r.data.toObject().value(QStringLiteral("removalId")).toString());
        if (done)
            done(m_removalId);
    }));
}

void RemovalsController::refresh(const QJSValue &callback)
{
    refresh([this, callback](const QString &id) { library::callJs(this, callback, {id}); });
}

void RemovalsController::undo(const QString &id, library::Done done)
{
    if (id.isEmpty()) {
        QMetaObject::invokeMethod(
            this, [done] { done(backend::Result::notFound(QStringLiteral("Nothing to undo"))); },
            Qt::QueuedConnection);
        return;
    }
    auto *items = service<backend::library::ItemService>();
    if (!items)
        return;
    items->undoRemoval(id, replyOn(this, [this, id, done = std::move(done)](const backend::Result &r) {
        // A used (or expired) removal cannot be undone again; one whose undo could not be stored can.
        if (m_removalId == id && (r.ok || r.code == QLatin1String("NOT_FOUND")))
            note(QString());
        if (r.ok)
            emit undone();
        done(r);
    }));
}

void RemovalsController::undo(const QString &id, const QJSValue &callback)
{
    undo(id, library::jsDone(this, callback));
}
