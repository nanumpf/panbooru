#include "removalscontroller.h"

#include "backendaccess.h"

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
    // The removal id rides on every page-data layout; `/saved` is the cheapest page.
    dispatch(this, QStringLiteral("PAGEDATA"), QStringLiteral("/saved"), QJsonValue::Undefined,
             [this, done = std::move(done)](const backend::Result &r) {
                 if (r.ok)
                     noteLayout(r.data.toObject().value(QStringLiteral("layout")).toObject().toVariantMap());
                 if (done)
                     done(m_removalId);
             });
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
    dispatch(this, QStringLiteral("POST"),
             QStringLiteral("/api/library/removals/") + encodeSegment(id) + QStringLiteral("/undo"),
             QJsonValue::Undefined, [this, id, done = std::move(done)](const backend::Result &r) {
                 // A used (or expired) removal cannot be undone again either way.
                 if (m_removalId == id)
                     note(QString());
                 if (r.ok)
                     emit undone();
                 done(r);
             });
}

void RemovalsController::undo(const QString &id, const QJSValue &callback)
{
    undo(id, library::jsDone(this, callback));
}
