#include "removalscontroller.h"

#include "backendaccess.h"
#include "backend/library/itemservice.h"

using namespace panbooru::app;
namespace backend = panbooru::backend;

namespace
{
RemovalsController *s_instance = nullptr;
}

RemovalsController::RemovalsController(QObject *parent) : QObject(parent)
{
    if (!s_instance)
        s_instance = this;
}

RemovalsController::~RemovalsController()
{
    if (s_instance == this)
        s_instance = nullptr;
}

RemovalsController *RemovalsController::instance()
{
    if (!s_instance)
        s_instance = new RemovalsController();
    return s_instance;
}

RemovalsController *RemovalsController::create(QQmlEngine *, QJSEngine *)
{
    RemovalsController *self = instance();
    QJSEngine::setObjectOwnership(self, QJSEngine::CppOwnership);
    return self;
}

void RemovalsController::note(const QString &id)
{
    if (m_removalId == id)
        return;
    m_removalId = id;
    emit removalIdChanged();
}

void RemovalsController::noteLayout(const QVariantMap &layout)
{
    if (layout.contains(QStringLiteral("removalId")))
        note(layout.value(QStringLiteral("removalId")).toString());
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
        // A used (or expired) removal cannot be undone again either way.
        if (m_removalId == id)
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
