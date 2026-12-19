#include "searchdownloadscontroller.h"

#include "appcontext.h"
#include "backend/downloads/searchdownloadservice.h"
#include "backend/jobs/archiveimport.h"
#include "backend/source/sourceservice.h"
#include "core/downloadquery.h"
#include "core/exploresearch.h"
#include "core/filenametemplate.h"
#include "core/postkey.h"
#include "libraryutil.h"

#include <QDesktopServices>
#include <QDir>
#include <QHash>
#include <QJsonObject>
#include <QPointer>
#include <QSet>
#include <QTimeZone>

using namespace panbooru;

namespace
{
constexpr int kPreviewPosts = 3;

/// Explore posts carry a media type, not a file URL: the preview guesses the extension from it.
QString extensionFor(const QString &mediaType)
{
    static const QHash<QString, QString> known{{"video/mp4", "mp4"},   {"video/webm", "webm"},
                                               {"video/ogg", "ogv"},   {"video/quicktime", "mov"},
                                               {"image/gif", "gif"},   {"image/apng", "png"},
                                               {"image/webp", "webp"}, {"image/png", "png"}};
    return known.value(mediaType.toLower(), QStringLiteral("jpg"));
}

QString categoryName(const QString &category)
{
    if (category == QLatin1String("metadata"))
        return QStringLiteral("meta");
    if (category == QLatin1String("artist") || category == QLatin1String("character") ||
        category == QLatin1String("copyright"))
        return category;
    return QStringLiteral("general");
}

QStringList previewTags(const QVariantList &posts)
{
    QStringList out;
    QSet<QString> seen;
    for (int i = 0; i < qMin(kPreviewPosts, int(posts.size())); ++i)
        for (const QString &t : posts.at(i).toMap().value("tags").toStringList())
            if (!seen.contains(t)) {
                seen.insert(t);
                out << t;
            }
    return out;
}
} // namespace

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

void SearchDownloadsController::preview(const QVariantMap &request, const QJSValue &callback)
{
    auto *downloads = service<backend::SearchDownloadService>();
    if (!downloads)
        return;
    QPointer<QObject> guard(this);
    downloads->preview(QJsonObject::fromVariantMap(request),
                       app::replyOn(this, [this, guard, callback](const backend::Result &r) {
                           if (!guard)
                               return;
                           const QJsonObject data = r.data.toObject();
                           app::library::callJs(
                               this, callback,
                               {QVariantMap{{"ok", r.ok},
                                            {"total", data.value("total").toDouble()},
                                            {"existing", data.value("existing").toInt()},
                                            {"message", r.message}}});
                       }));
}

void SearchDownloadsController::start(const QVariantMap &request)
{
    auto *downloads = service<backend::SearchDownloadService>();
    if (!downloads) {
        emit startFailed(tr("Downloads are not available"));
        return;
    }
    downloads->create(
        QJsonObject::fromVariantMap(request), app::replyOn(this, [this](const backend::Result &r) {
            if (r.ok)
                emit started(r.data.toObject().value("download").toObject().toVariantMap());
            else
                emit startFailed(r.message);
        }));
}

QVariantMap SearchDownloadsController::names(const QString &templateText, const QVariantList &posts,
                                             const QHash<QString, QString> &categories) const
{
    const core::ParsedTemplate tpl = core::parseTemplate(
        templateText.trimmed().isEmpty() ? QStringLiteral("{id}.{ext}") : templateText);
    if (!tpl.ok)
        return {{"ok", false}, {"error", tpl.error}, {"names", QStringList()}, {"unique", false}};
    QStringList out;
    for (int i = 0; i < qMin(kPreviewPosts, int(posts.size())); ++i) {
        const QVariantMap p = posts.at(i).toMap();
        core::TemplatePost tp;
        tp.id = p.value("remoteId").toString();
        if (tp.id.isEmpty())
            tp.id = core::PostKey::parse(p.value("id").toString()).id;
        tp.md5 = p.value("md5").toString();
        tp.ext = extensionFor(p.value("mediaType").toString());
        tp.rating = p.value("rating").toString();
        tp.score = p.value("score").toDouble();
        tp.width = p.value("width").toDouble();
        tp.height = p.value("height").toDouble();
        for (const QString &t : p.value("tags").toStringList())
            tp.tags[categories.value(t, QStringLiteral("general"))].append(t);
        out << core::renderFileName(tpl, tp);
    }
    return {{"ok", true}, {"error", QString()}, {"names", out}, {"unique", tpl.unique}};
}

QVariantMap SearchDownloadsController::previewNames(const QString &templateText,
                                                    const QVariantList &posts) const
{
    return names(templateText, posts, {});
}

void SearchDownloadsController::previewNamesAsync(const QString &templateText,
                                                  const QVariantList &posts, const QString &booru,
                                                  const QJSValue &callback)
{
    auto *source = service<backend::SourceService>();
    const QStringList tags = previewTags(posts);
    if (!source || tags.isEmpty()) {
        app::library::callJs(this, callback, {previewNames(templateText, posts)});
        return;
    }
    QPointer<SearchDownloadsController> guard(this);
    source->lookupTagsOn(
        core::booruOrGelbooru(booru), tags, this,
        [guard, templateText, posts, callback](backend::SourceService::TagsResult r) {
            if (!guard)
                return;
            QHash<QString, QString> categories;
            for (const auto &t : r.tags)
                categories.insert(t.name, categoryName(t.category));
            app::library::callJs(guard, callback, {guard->names(templateText, posts, categories)});
        });
}

QVariantMap SearchDownloadsController::viewRequest(const QVariantMap &view) const
{
    QVariantMap body = core::searchScope(view.value("query").toString(), core::viewFilters(view),
                                         core::viewMulti(view));
    body.remove("sort"); // a download walks newest first
    body.remove("seed");
    body.remove("sourceAlbumId");
    body.insert("timeZone", QString::fromUtf8(QTimeZone::systemTimeZoneId()));
    return body;
}

QString SearchDownloadsController::folderFor(const QUrl &parent, const QString &name) const
{
    const QString base = parent.isLocalFile() ? parent.toLocalFile() : parent.toString();
    if (base.isEmpty())
        return {};
    return QDir::cleanPath(base + QLatin1Char('/') + core::downloadFolderName(name));
}

QString SearchDownloadsController::displayFolder(const QString &path) const
{
    const QString home = QDir::homePath();
    if (path == home)
        return QStringLiteral("~");
    if (path.startsWith(home + QLatin1Char('/')))
        return QLatin1Char('~') + path.mid(home.size());
    return path;
}

namespace
{
QString localFolder(const QUrl &folder)
{
    return folder.isLocalFile() ? folder.toLocalFile() : folder.toString();
}
} // namespace

void SearchDownloadsController::previewImport(const QUrl &folder, const QJSValue &callback)
{
    auto *archives = service<backend::jobs::ArchiveImportService>();
    if (!archives)
        return;
    QPointer<SearchDownloadsController> guard(this);
    archives->previewDownloadFolder(
        localFolder(folder), this,
        [guard, callback](const backend::jobs::DownloadFolderPreview &p) {
            if (!guard)
                return;
            app::library::callJs(guard, callback,
                                 {QVariantMap{{"ok", p.ok},
                                              {"error", p.error},
                                              {"name", p.name},
                                              {"posts", p.posts},
                                              {"existing", p.existing},
                                              {"missingFiles", p.missingFiles}}});
        });
}

void SearchDownloadsController::importFolder(const QUrl &folder, const QString &destination,
                                             const QString &albumName, const QJSValue &callback)
{
    auto *archives = service<backend::jobs::ArchiveImportService>();
    if (!archives)
        return;
    QPointer<SearchDownloadsController> guard(this);
    archives->importDownloadFolder(localFolder(folder), destination, albumName, this,
                                   [guard, callback](const backend::jobs::ArchiveImportResult &r) {
                                       if (!guard)
                                           return;
                                       app::library::callJs(guard, callback,
                                                            {QVariantMap{{"ok", r.ok},
                                                                         {"imported", r.imported},
                                                                         {"existing", r.existing},
                                                                         {"originals", r.originals},
                                                                         {"skipped", r.skipped},
                                                                         {"message", r.error}}});
                                   });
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
