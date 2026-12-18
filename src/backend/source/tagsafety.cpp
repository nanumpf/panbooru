#include "tagsafety.h"

#include "backend/backend.h"
#include "backend/net/gelboorufetcher.h"
#include "backend/source/booruregistry.h"
#include "backend/source/gelbooruclient.h"
#include "core/postkey.h"
#include "core/safemode.h"

#include <QDateTime>
#include <QJsonArray>
#include <QPointer>
#include <QSqlQuery>
#include <QTimer>
#include <algorithm>
#include <memory>

namespace panbooru::backend
{

TagSafety::TagSafety(Backend &backend, GelbooruClient &client, QObject *parent)
    : QObject(parent), m_backend(backend), m_client(client), m_source(client.profile().id)
{
    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &TagSafety::tick);
}

namespace
{
constexpr int kPageSize = 100;
constexpr qint64 kYieldMs = 2000;
constexpr int kMaxChecksInFlight = 4;
} // namespace

void TagSafety::setWarmupTimingForTesting(int initialDelayMs, int intervalMs, int maxPages)
{
    m_initialDelayMs = initialDelayMs;
    m_timer.setInterval(intervalMs);
    m_maxPages = maxPages;
    if (m_enabled && !m_done) {
        ++m_generation; // a start scheduled with the old delay does nothing
        m_timer.stop();
        scheduleStart();
    }
}

void TagSafety::scheduleStart()
{
    const int generation = m_generation;
    QTimer::singleShot(m_initialDelayMs, this, [this, generation] {
        if (generation != m_generation || !m_enabled || m_done)
            return;
        m_timer.start();
        tick();
    });
}

void TagSafety::setWarmupEnabled(bool on)
{
    if (m_source != core::kGelbooru)
        return;
    if (on == m_enabled)
        return;
    m_enabled = on;
    ++m_generation;
    m_timer.stop();
    announceProgress(false);
    if (on && !m_done)
        scheduleStart();
}

bool TagSafety::canAsk() const
{
    if (auto *registry = m_backend.service<BooruRegistry>(); registry && !registry->usable(m_source, false))
        return false;
    return m_client.storedCredentials().isComplete();
}

void TagSafety::tick()
{
    if (!m_enabled || m_busy || m_done)
        return;
    if (!m_loaded) {
        m_busy = true;
        auto row = std::make_shared<QPair<int, bool>>(0, false);
        m_backend.db().read(
            [row](QSqlDatabase &db) {
                QSqlQuery q(db);
                if (q.exec(QStringLiteral("select next_page, done from tag_safety_warmup "
                                          "where source = 'gelbooru'")) &&
                    q.next())
                    *row = {q.value(0).toInt(), q.value(1).toBool()};
            },
            this, [this, row] {
                m_busy = false;
                m_loaded = true;
                m_nextPage = row->first;
                m_done = row->second;
                if (m_done)
                    m_timer.stop();
                announceProgress(false);
            });
        return;
    }
    announceProgress(true); // credentials may have come or gone, Gelbooru been switched on or off
    if (!canAsk())
        return;
    if (auto *f = qobject_cast<GelbooruFetcher *>(m_backend.fetcher()); f && f->rateLimit(FetchKind::Api).limited)
        return;
    if (QDateTime::currentMSecsSinceEpoch() - m_client.lastForegroundRequestMs() < kYieldMs)
        return;
    if (m_queue.isEmpty()) {
        fetchPage();
        return;
    }
    const gelbooru::Tag t = m_queue.takeFirst();
    m_busy = true;
    fetch(
        t.name, t.count,
        [this](qint64) {
            m_busy = false;
            if (m_queue.isEmpty())
                saveProgress();
            else
                announceProgress(true);
        },
        true);
}

std::optional<TagSafety::WarmupProgress> TagSafety::warmupProgress() const
{
    if (!m_enabled || !m_loaded || m_done || !canAsk())
        return std::nullopt;
    const int total = m_maxPages * kPageSize;
    const int checked = m_nextPage * kPageSize - int(m_queue.size());
    return WarmupProgress{std::clamp(checked, 0, total), total};
}

void TagSafety::announceProgress(bool throttled)
{
    const std::optional<WarmupProgress> p = warmupProgress();
    const bool shown = p.has_value();
    const int checked = p ? p->checked : -1;
    if (shown == m_announcedShown && checked == m_announcedChecked)
        return;
    if (shown == m_announcedShown && throttled && m_lastAnnounce.isValid() &&
        m_lastAnnounce.elapsed() < 5000)
        return;
    m_announcedShown = shown;
    m_announcedChecked = checked;
    m_lastAnnounce.restart();
    emit warmupProgressChanged();
}

void TagSafety::fetchPage()
{
    if (m_nextPage >= m_maxPages) {
        m_lastPage = true;
        saveProgress();
        return;
    }
    m_busy = true;
    m_client.requestInBackground(
        {{"s", "tag"}, {"q", "index"}, {"orderby", "count"}, {"limit", QString::number(kPageSize)},
         {"pid", QString::number(m_nextPage)}},
        this, [this](UpstreamResult u) {
            if (!u.ok) {
                m_busy = false; // tried again on a later tick; the fetcher backs off on 429
                return;
            }
            const QList<gelbooru::Tag> page = gelbooru::normalizeTags(u.json);
            ++m_nextPage;
            m_lastPage = page.size() < kPageSize || m_nextPage >= m_maxPages;
            QStringList names;
            for (const gelbooru::Tag &t : page)
                if (core::isLiteralSearchTag(t.name))
                    names << t.name;
            if (names.isEmpty()) {
                m_busy = false;
                saveProgress();
                return;
            }
            readStored(names, [this, page](const QHash<QString, Stored> &rows) {
                const qint64 now = QDateTime::currentMSecsSinceEpoch();
                for (const gelbooru::Tag &t : page) {
                    if (!core::isLiteralSearchTag(t.name))
                        continue;
                    const auto it = rows.constFind(t.name);
                    if (it == rows.constEnd() ||
                        !core::isTagCheckFresh(it->total, t.count, it->checkedAt, now))
                        m_queue.append(t);
                }
                m_busy = false;
                if (m_queue.isEmpty())
                    saveProgress();
            });
        });
}

void TagSafety::saveProgress()
{
    const int nextPage = m_nextPage;
    const bool done = m_lastPage;
    if (done) {
        m_done = true;
        m_timer.stop();
    }
    announceProgress(!done);
    m_backend.db().run([nextPage, done](QSqlDatabase &db) {
        QSqlQuery q(db);
        q.prepare(QStringLiteral("insert into tag_safety_warmup (source, next_page, done) values "
                                 "('gelbooru', ?, ?) on conflict (source) do update set "
                                 "next_page = excluded.next_page, done = excluded.done"));
        q.addBindValue(nextPage);
        q.addBindValue(done ? 1 : 0);
        q.exec();
    });
}

void TagSafety::readStored(const QStringList &names,
                           std::function<void(QHash<QString, Stored>)> done)
{
    auto rows = std::make_shared<QHash<QString, Stored>>();
    m_backend.db().read(
        [names, rows, source = m_source](QSqlDatabase &db) {
            QStringList marks;
            for (qsizetype i = 0; i < names.size(); ++i)
                marks << QStringLiteral("?");
            QSqlQuery q(db);
            q.prepare(QStringLiteral("select name, general_count, total, checked_at from tag_safety "
                                     "where source = ? and name in (") +
                      marks.join(QLatin1Char(',')) + QLatin1Char(')'));
            q.addBindValue(source);
            for (const QString &n : names)
                q.addBindValue(n);
            if (q.exec())
                while (q.next())
                    rows->insert(q.value(0).toString(), {q.value(1).toLongLong(),
                                                         q.value(2).toLongLong(),
                                                         q.value(3).toLongLong()});
        },
        this, [rows, done = std::move(done)] { done(*rows); });
}

void TagSafety::fetch(const QString &name, qint64 total, std::function<void(qint64)> done,
                      bool background)
{
    QList<std::function<void(qint64)>> &waiting = m_waiting[name];
    waiting.append(std::move(done));
    if (waiting.size() > 1)
        return; // a check of this name is already out or queued
    if (m_inFlight < kMaxChecksInFlight)
        sendCheck(name, total, background);
    else
        m_checkQueue.prepend({name, total, background});
}

void TagSafety::sendCheck(const QString &name, qint64 total, bool background)
{
    ++m_inFlight;
    const Params params{{"s", "post"},
                        {"q", "index"},
                        {"tags", name + QStringLiteral(" rating:general")},
                        {"limit", "1"},
                        {"pid", "0"}};
    auto onReply = [this, name, total](UpstreamResult u) {
        --m_inFlight;
        qint64 general = u.ok ? gelbooru::totalCount(u.json).value_or(0) : -1;
        // The booru searches an aliased tag as its target (Gelbooru: yuri_sex finds yuri's posts),
        // so the count is the target's. The post the check got then lacks the tag: none of the
        // tag's own posts were counted.
        if (general > 0) {
            const QList<gelbooru::Post> posts = gelbooru::normalizePosts(u.json, m_client.profile());
            if (!posts.isEmpty() &&
                !posts.first().json.value(QStringLiteral("tags")).toArray().contains(name))
                general = 0;
        }
        if (general >= 0)
            m_backend.db().run([source = m_source, name, general, total](QSqlDatabase &db) {
                QSqlQuery q(db);
                q.prepare(QStringLiteral(
                    "insert into tag_safety (source, name, general_count, total, checked_at) "
                    "values (?, ?, ?, ?, ?) on conflict (source, name) do update set "
                    "general_count = excluded.general_count, total = excluded.total, "
                    "checked_at = excluded.checked_at"));
                q.addBindValue(source);
                q.addBindValue(name);
                q.addBindValue(general);
                q.addBindValue(total);
                q.addBindValue(QDateTime::currentMSecsSinceEpoch());
                q.exec();
            });
        for (const auto &waiter : m_waiting.take(name))
            waiter(general);
        while (m_inFlight < kMaxChecksInFlight && !m_checkQueue.isEmpty()) {
            const QueuedCheck next = m_checkQueue.takeFirst();
            sendCheck(next.name, next.total, next.background);
        }
    };
    if (background)
        m_client.requestInBackground(params, this, onReply);
    else
        m_client.request(params, this, onReply);
}

void TagSafety::check(const QString &name, qint64 total, QObject *context,
                      std::function<void(qint64)> done)
{
    QPointer<QObject> guard(context);
    auto deliver = [guard, done = std::move(done)](qint64 general) {
        if (guard)
            done(general);
    };
    if (!core::isLiteralSearchTag(name)) {
        deliver(0);
        return;
    }
    readStored({name}, [this, name, total, deliver](const QHash<QString, Stored> &rows) {
        const auto it = rows.constFind(name);
        if (it != rows.constEnd() &&
            core::isTagCheckFresh(it->total, total, it->checkedAt,
                                  QDateTime::currentMSecsSinceEpoch())) {
            deliver(it->general);
            return;
        }
        fetch(name, total, deliver);
    });
}

void TagSafety::filter(const QList<gelbooru::Tag> &tags, QObject *context,
                       std::function<void(QList<gelbooru::Tag>)> done)
{
    struct Round {
        QList<gelbooru::Tag> tags;
        QHash<QString, qint64> general; ///< by name; < 0 = failed
        int pending = 0;
        bool finished = false;
    };
    auto round = std::make_shared<Round>();
    round->tags = tags;
    QPointer<QObject> guard(context);
    auto finish = [round, guard, done = std::move(done)] {
        if (round->finished)
            return;
        round->finished = true;
        if (!guard)
            return;
        QList<gelbooru::Tag> out;
        for (const gelbooru::Tag &t : round->tags) {
            const qint64 general = round->general.value(t.name, -1);
            if (core::isTagShownInSafeMode(general, t.count)) {
                gelbooru::Tag shown = t;
                shown.count = general;
                out.append(shown);
            }
        }
        done(out);
    };

    QStringList names;
    for (const gelbooru::Tag &t : tags)
        if (core::isLiteralSearchTag(t.name) && !names.contains(t.name))
            names << t.name;
    if (names.isEmpty()) {
        finish();
        return;
    }
    readStored(names, [this, round, finish](const QHash<QString, Stored> &rows) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QList<gelbooru::Tag> missing;
        for (const gelbooru::Tag &t : round->tags) {
            if (!core::isLiteralSearchTag(t.name) || round->general.contains(t.name))
                continue;
            const auto it = rows.constFind(t.name);
            if (it != rows.constEnd() && core::isTagCheckFresh(it->total, t.count, it->checkedAt, now)) {
                round->general.insert(t.name, it->general);
            } else {
                round->general.insert(t.name, -1);
                missing.append(t);
            }
        }
        if (missing.isEmpty()) {
            finish();
            return;
        }
        round->pending = int(missing.size());
        QTimer::singleShot(m_timeoutMs, this, finish);
        for (const gelbooru::Tag &t : missing)
            fetch(t.name, t.count, [round, finish, name = t.name](qint64 general) {
                if (round->finished)
                    return;
                round->general.insert(name, general);
                if (--round->pending == 0)
                    finish();
            });
    });
}

} // namespace panbooru::backend
