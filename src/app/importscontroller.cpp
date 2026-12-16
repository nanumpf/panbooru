#include "importscontroller.h"
#include "appcontext.h"

#include "backendaccess.h"
#include "backend/jobs/collectionimportservice.h"

#include <QJsonObject>
#include <QDateTime>

using namespace panbooru;

namespace
{
constexpr int kFinishedKept = 5;
}

ImportsController::ImportsController(QObject *parent) : QAbstractListModel(parent) {}

int ImportsController::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_views.size());
}

ImportsController::ImportsController(panbooru::backend::Backend *backend, QObject *parent) : ImportsController(parent)
{
    setBackend(backend);
}

void ImportsController::componentComplete()
{
    if (!appBackend())
        setBackend(panbooru::app::AppContext::backendOf(this));
}

void ImportsController::backendChanged()
{
}

QVariant ImportsController::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_views.size())
        return {};
    const QVariantMap v = m_views.at(index.row()).toMap();
    switch (role) {
    case IdRole: return v.value(QStringLiteral("id"));
    case StateRole: return v.value(QStringLiteral("state"));
    case SourceRole: return v.value(QStringLiteral("source"));
    case TitleRole: return v.value(QStringLiteral("title"));
    case StateTextRole: return v.value(QStringLiteral("stateText"));
    case PercentRole: return v.value(QStringLiteral("percent"));
    case NowRole: return v.value(QStringLiteral("now"));
    case MaxRole: return v.value(QStringLiteral("max"));
    case DetailRole: return v.value(QStringLiteral("detail"));
    case FailureRole: return v.value(QStringLiteral("failure"));
    case FailedCountRole: return v.value(QStringLiteral("failedCount"));
    case ToneRole: return v.value(QStringLiteral("tone"));
    }
    return {};
}

QHash<int, QByteArray> ImportsController::roleNames() const
{
    return {{IdRole, "importId"},     {StateRole, "state"},     {SourceRole, "source"},
            {TitleRole, "title"},     {StateTextRole, "stateText"}, {PercentRole, "percent"},
            {NowRole, "now"},         {MaxRole, "max"},         {DetailRole, "detail"},
            {FailureRole, "failure"}, {FailedCountRole, "failedCount"}, {ToneRole, "tone"}};
}

void ImportsController::setSource(JobsModel *source)
{
    if (m_source == source)
        return;
    disconnect(m_tasksConnection);
    disconnect(m_restartedConnection);
    m_source = source;
    if (source) {
        m_tasksConnection = connect(source, &JobsModel::tasksUpdated, this, &ImportsController::onTasks);
        // Finished imports name albums of the old mode.
        m_restartedConnection =
            connect(source, &JobsModel::restarted, this, &ImportsController::clearFinished);
        onTasks(source->tasks());
    } else {
        onTasks({});
    }
    emit sourceChanged();
}

void ImportsController::onTasks(const QVariantMap &tasks)
{
    const QVariantList views = tasks.value(QStringLiteral("imports")).toList();
    if (views != m_views) {
        const bool sizeChanged = views.size() != m_views.size();
        beginResetModel();
        m_views = views;
        endResetModel();
        if (sizeChanged)
            emit countChanged();
    }
    const QVariantList finished = tasks.value(QStringLiteral("finished")).toList();
    if (!finished.isEmpty())
        noteFinished(finished);
}

void ImportsController::noteFinished(const QVariantList &views)
{
    const double now = double(QDateTime::currentMSecsSinceEpoch());
    for (const QVariant &view : views) {
        QVariantMap entry = view.toMap();
        entry.insert(QStringLiteral("finishedAt"), now);
        m_finished.prepend(entry);
    }
    while (m_finished.size() > kFinishedKept)
        m_finished.removeLast();
    emit finishedChanged();
    for (const QVariant &view : views) {
        const QString id = view.toMap().value(QStringLiteral("id")).toString();
        // The last list entry predates the final counts: read the finished import once.
        auto *imports = service<backend::CollectionImportService>();
        if (!imports)
            continue;
        imports->get(id, app::replyOn(this, [this, id](const backend::Result &r) {
                          const QJsonValue imported = r.data.toObject().value(QStringLiteral("import"));
                          if (!r.ok || !m_source || imported.isUndefined())
                              return;
                          QVariantMap fin = m_source->logic()->importView(imported.toVariant());
                          for (QVariant &entry : m_finished) {
                              if (entry.toMap().value(QStringLiteral("id")).toString() == id) {
                                  fin.insert(QStringLiteral("finishedAt"),
                                             entry.toMap().value(QStringLiteral("finishedAt")));
                                  entry = fin;
                                  emit finishedChanged();
                                  break;
                              }
                          }
                      }));
    }
}

void ImportsController::clearFinished()
{
    if (m_finished.isEmpty())
        return;
    m_finished.clear();
    emit finishedChanged();
}

void ImportsController::start(const QVariantMap &body)
{
    auto *imports = service<backend::CollectionImportService>();
    if (!imports)
        return;
    imports->create(QJsonObject::fromVariantMap(body), app::replyOn(this, [this](const backend::Result &r) {
        if (!r.ok) {
            emit startFailed(r.message);
            return;
        }
        refreshSource();
        emit started(r.data.toObject().value(QStringLiteral("import")).toObject().toVariantMap());
    }));
}

void ImportsController::cancel(const QString &id)
{
    if (m_source)
        m_source->logic()->noteCancelled(id);
    act(id, QStringLiteral("cancel"));
}

void ImportsController::act(const QString &id, const QString &action)
{
    using S = backend::CollectionImportService;
    static const QHash<QString, void (S::*)(const QString &, backend::Reply)> actions{
        {QStringLiteral("pause"), &S::pause},   {QStringLiteral("resume"), &S::resume},
        {QStringLiteral("cancel"), &S::cancel}, {QStringLiteral("retry"), &S::retry},
        {QStringLiteral("dismiss"), &S::dismiss}};
    S *imports = service<S>();
    const auto method = actions.value(action);
    if (!imports || !method)
        return;
    (imports->*method)(id, app::replyOn(this, [this](const backend::Result &r) {
        if (r.ok)
            refreshSource();
    }));
}

void ImportsController::all(const QString &action)
{
    auto *imports = service<backend::CollectionImportService>();
    if (!imports || (action != QLatin1String("pause-all") && action != QLatin1String("resume-all")))
        return;
    auto done = app::replyOn(this, [this](const backend::Result &r) {
        if (r.ok)
            refreshSource();
    });
    if (action == QLatin1String("pause-all"))
        imports->pauseAll(std::move(done));
    else
        imports->resumeAll(std::move(done));
}

void ImportsController::refreshSource()
{
    if (m_source)
        m_source->refresh();
}
