#include "jobsmodel.h"
#include "appcontext.h"

#include "backendaccess.h"
#include "backend/jobs/jobservice.h"

#include <QJsonArray>
#include <QJsonObject>

using namespace panbooru;

JobsModel::JobsModel(QObject *parent) : QAbstractListModel(parent) {}

int JobsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_jobs.size());
}

JobsModel::JobsModel(panbooru::backend::Backend *backend, QObject *parent) : JobsModel(parent)
{
    setBackend(backend);
}

void JobsModel::componentComplete()
{
    if (!appBackend())
        setBackend(panbooru::app::AppContext::backendOf(this));
}

void JobsModel::backendChanged()
{
}

QVariant JobsModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_jobs.size())
        return {};
    const Job &j = m_jobs.at(index.row());
    switch (role) {
    case IdRole: return j.id;
    case StateRole: return j.state;
    case ProgressRole: return j.progress;
    case ErrorRole: return j.error;
    case ItemIdRole: return j.itemId;
    }
    return {};
}

QHash<int, QByteArray> JobsModel::roleNames() const
{
    return {{IdRole, "jobId"},     {StateRole, "state"},   {ProgressRole, "progress"},
            {ErrorRole, "error"},  {ItemIdRole, "itemId"}};
}

void JobsModel::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    if (active) {
        if (auto *be = appBackend()) {
            m_changedConnection =
                connect(be, &backend::Backend::changed, this, [this](const QString &kind) {
                    if (kind == QLatin1String("safeMode"))
                        restart();
                    else if (kind == QLatin1String("jobs") || kind == QLatin1String("imports") ||
                             kind == QLatin1String("downloads") || kind == QLatin1String("tagCheck") ||
                             kind == QLatin1String("blacklist")) // marks the failed originals' posts
                        refresh();
                });
        }
        refresh();
    } else {
        disconnect(m_changedConnection);
        ++m_generation;
        m_dirty = false;
        beginResetModel();
        m_jobs.clear();
        endResetModel();
        m_logic.reset();
        m_tasks = {};
        m_paused = false;
        emit countChanged();
        emit pausedChanged();
        emit tasksChanged();
    }
    emit activeChanged();
}

void JobsModel::refresh()
{
    auto *jobs = service<backend::JobService>();
    if (!m_active || !jobs)
        return;
    if (m_inflight) {
        m_dirty = true;
        return;
    }
    m_inflight = true;
    jobs->list(app::replyOn(this, [this, generation = m_generation](const backend::Result &r) {
        m_inflight = false;
        if (m_active && r.ok && generation == m_generation)
            apply(r.data);
        if (m_dirty) {
            m_dirty = false;
            refresh();
        }
    }));
}

void JobsModel::restart()
{
    // The service filters jobs, imports and search downloads by safe mode when it lists them, so
    // a snapshot (in flight or applied) from the other mode is not compared with the next one:
    // what the new mode hides has not finished.
    ++m_generation;
    m_logic.reset();
    emit restarted();
    refresh();
}

void JobsModel::apply(const QJsonValue &data)
{
    QList<Job> jobs;
    for (const QJsonValue &v : data.toObject().value(QStringLiteral("jobs")).toArray()) {
        const QJsonObject o = v.toObject();
        jobs.push_back({o.value(QStringLiteral("id")).toString(), o.value(QStringLiteral("state")).toString(),
                     o.value(QStringLiteral("error")).toString(), o.value(QStringLiteral("itemId")).toString(),
                     o.value(QStringLiteral("progress")).toDouble()});
    }
    const bool sizeChanged = jobs.size() != m_jobs.size();
    beginResetModel();
    m_jobs = jobs;
    endResetModel();
    if (sizeChanged)
        emit countChanged();
    const bool paused = data.toObject().value(QStringLiteral("paused")).toBool();
    if (paused != m_paused) {
        m_paused = paused;
        emit pausedChanged();
    }
    m_tasks = m_logic.update(data.toVariant());
    emit tasksChanged();
    emit tasksUpdated(m_tasks);
}

void JobsModel::cancel(const QString &id)
{
    m_logic.noteJobCancelled();
    act(id, QStringLiteral("cancel"));
}

std::function<void(const backend::Result &)> JobsModel::refreshOnSuccess()
{
    return [this](const backend::Result &r) {
        if (r.ok)
            refresh();
    };
}

void JobsModel::act(const QString &id, const QString &action)
{
    auto *jobs = service<backend::JobService>();
    if (!jobs)
        return;
    auto done = app::replyOn(this, refreshOnSuccess());
    if (action == QLatin1String("retry"))
        jobs->retry(id, std::move(done));
    else if (action == QLatin1String("dismiss"))
        jobs->dismiss(id, std::move(done));
    else if (action == QLatin1String("cancel"))
        jobs->cancel(id, std::move(done));
}

void JobsModel::pauseAll()
{
    if (auto *jobs = service<backend::JobService>())
        jobs->pauseAll(app::replyOn(this, refreshOnSuccess()));
}

void JobsModel::resumeAll()
{
    if (auto *jobs = service<backend::JobService>())
        jobs->resumeAll(app::replyOn(this, refreshOnSuccess()));
}

void JobsModel::actOn(const QStringList &ids, const QString &action)
{
    for (const QString &id : ids)
        act(id, action);
}

void JobsModel::actOnFailed(const QString &action)
{
    const QVariantList ids = m_tasks.value(QStringLiteral("failedJobIds")).toList();
    for (const QVariant &id : ids)
        act(id.toString(), action);
}
