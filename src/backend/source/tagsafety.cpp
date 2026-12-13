#include "tagsafety.h"

#include "backend/backend.h"
#include "backend/source/gelbooruclient.h"
#include "core/safemode.h"

#include <QDateTime>
#include <QPointer>
#include <QSqlQuery>
#include <QTimer>
#include <memory>

namespace panbooru::backend
{

TagSafety::TagSafety(Backend &backend, GelbooruClient &client, QObject *parent)
    : QObject(parent), m_backend(backend), m_client(client)
{
}

void TagSafety::readStored(const QStringList &names,
                           std::function<void(QHash<QString, Stored>)> done)
{
    auto rows = std::make_shared<QHash<QString, Stored>>();
    m_backend.db().read(
        [names, rows](QSqlDatabase &db) {
            QStringList marks;
            for (qsizetype i = 0; i < names.size(); ++i)
                marks << QStringLiteral("?");
            QSqlQuery q(db);
            q.prepare(QStringLiteral("select name, general_count, total, checked_at from tag_safety "
                                     "where source = 'gelbooru' and name in (") +
                      marks.join(QLatin1Char(',')) + QLatin1Char(')'));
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

void TagSafety::fetch(const QString &name, qint64 total, std::function<void(qint64)> done)
{
    QList<std::function<void(qint64)>> &waiting = m_waiting[name];
    waiting.append(std::move(done));
    if (waiting.size() > 1)
        return; // a request for this name is already out
    m_client.request(
        {{"s", "post"}, {"q", "index"}, {"tags", name + QStringLiteral(" rating:general")},
         {"limit", "1"}, {"pid", "0"}},
        this, [this, name, total](UpstreamResult u) {
            const qint64 general = u.ok ? gelbooru::totalCount(u.json).value_or(0) : -1;
            if (general >= 0)
                m_backend.db().run([name, general, total](QSqlDatabase &db) {
                    QSqlQuery q(db);
                    q.prepare(QStringLiteral(
                        "insert into tag_safety (source, name, general_count, total, checked_at) "
                        "values ('gelbooru', ?, ?, ?, ?) on conflict (source, name) do update set "
                        "general_count = excluded.general_count, total = excluded.total, "
                        "checked_at = excluded.checked_at"));
                    q.addBindValue(name);
                    q.addBindValue(general);
                    q.addBindValue(total);
                    q.addBindValue(QDateTime::currentMSecsSinceEpoch());
                    q.exec();
                });
            for (const auto &waiter : m_waiting.take(name))
                waiter(general);
        });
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
        m_lastUserCheckMs = now;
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
