#include "tagrefresh.h"

#include "backend/backend.h"
#include "backend/library/tags.h"
#include "backend/source/sourceservice.h"

#include <QPointer>
#include <QSqlDatabase>
#include <functional>
#include <memory>

namespace panbooru::backend::library
{
namespace
{
constexpr int kBatch = 500; // SourceService::lookupTags caps one call at 500 names.
constexpr const char *kRunning = "panbooruTagRefreshRunning";

using Step = std::function<void(qsizetype)>;

void runStep(const QPointer<Backend> &backend, const QPointer<SourceService> &source,
             const std::shared_ptr<QStringList> &names, qsizetype start)
{
    if (!backend)
        return;
    if (!source || start >= names->size()) {
        backend->setProperty(kRunning, false);
        return;
    }
    // A failed batch is skipped: categories are cosmetic and the last ones stay.
    source->lookupTags(names->mid(start, kBatch), source, [=](SourceService::TagsResult) {
        runStep(backend, source, names, start + kBatch);
    });
}
} // namespace

void refreshSavedTags(Backend &backend)
{
    SourceService *source = backend.service<SourceService>();
    if (!source || backend.property(kRunning).toBool() ||
        !source->client().storedCredentials().isComplete())
        return;
    backend.setProperty(kRunning, true);
    QPointer<Backend> guard(&backend);
    QPointer<SourceService> sourceGuard(source);
    auto names = std::make_shared<QStringList>();
    backend.db().run(
        [names](QSqlDatabase &db) { *names = savedTagNames(db, QStringLiteral("gelbooru")); },
        source,
        [guard, sourceGuard, names] { runStep(guard, sourceGuard, names, 0); });
}

} // namespace panbooru::backend::library
