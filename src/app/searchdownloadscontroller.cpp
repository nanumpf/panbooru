#include "searchdownloadscontroller.h"

#include "appcontext.h"
#include "backend/downloads/searchdownloadservice.h"

#include <QDesktopServices>
#include <QHash>
#include <QUrl>

using namespace panbooru;

SearchDownloadsController::SearchDownloadsController(QObject *parent) : QObject(parent) {}

SearchDownloadsController::SearchDownloadsController(backend::Backend *backend, QObject *parent)
    : SearchDownloadsController(parent)
{
    setBackend(backend);
}

void SearchDownloadsController::componentComplete()
{
    if (!appBackend())
        setBackend(app::AppContext::backendOf(this));
}

void SearchDownloadsController::act(const QString &id, const QString &action)
{
    if (action == QLatin1String("show")) {
        reveal(id);
        return;
    }
    using S = backend::SearchDownloadService;
    static const QHash<QString, void (S::*)(const QString &, backend::Reply)> actions{
        {QStringLiteral("pause"), &S::pause},
        {QStringLiteral("resume"), &S::resume},
        {QStringLiteral("cancel"), &S::cancel},
        {QStringLiteral("retry"), &S::retry},
        {QStringLiteral("retry-skipped"), &S::retrySkipped},
        {QStringLiteral("dismiss"), &S::dismiss}};
    S *downloads = service<S>();
    const auto method = actions.value(action);
    if (!downloads || !method)
        return;
    (downloads->*method)(id, app::replyOn(this, [this](const backend::Result &r) {
                             if (!r.ok)
                                 emit actionFailed(r.message);
                         }));
}

void SearchDownloadsController::reveal(const QString &id)
{
    auto *downloads = service<backend::SearchDownloadService>();
    if (!downloads)
        return;
    downloads->folderOf(id, this, [this](const QString &folder) {
        if (folder.isEmpty() || !QDesktopServices::openUrl(QUrl::fromLocalFile(folder)))
            emit actionFailed(tr("The folder could not be opened"));
    });
}
