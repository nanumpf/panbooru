#pragma once

// A booru of the older kind (XML, keyless) on a FakeHttpServer: a list of posts, newest first,
// answered by page like the real sites, with the id and sort tags the app sends.

#include "backend/net/gelboorufetcher.h"
#include "backend/source/booruregistry.h"
#include "backendtestutil.h"
#include "core/booruprofile.h"
#include "fakehttpserver.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QLocale>
#include <QSqlQuery>
#include <QTimeZone>
#include <QUrlQuery>

#include <algorithm>

struct SitePost {
    int id = 0;
    QString file;      ///< posts with the same file have the same md5
    qint64 minute = 0; ///< uploaded this many minutes after `FakeSite::epoch`
    QString tags = QStringLiteral("cat");
    QString rating = QStringLiteral("g");
};

class FakeSite
{
public:
    explicit FakeSite(const QString &booru)
        : id(booru), server([this](const FakeRequest &r) { return answer(r); })
    {
    }

    /// Adds the known booru to `tb` and points its API host here. Its tag `cat` is known, so a
    /// search for it needs no tag lookup (which this site can't answer).
    bool join(TestBackend &tb)
    {
        for (const auto &profile : panbooru::core::knownBoorus()) {
            if (profile.id != id)
                continue;
            if (!runOn(*tb.backend, &panbooru::backend::BooruRegistry::add, profile, QByteArray())
                     .ok)
                return false;
            qobject_cast<panbooru::backend::GelbooruFetcher *>(tb.backend->fetcher())
                ->setTestHostOverride(profile.apiHost, QUrl(server.baseUrl()));
            return know(tb, "cat", "cat");
        }
        return false;
    }

    /// Stores `match` as this booru's tag for `name`, "" for a tag it doesn't have.
    bool know(TestBackend &tb, const QString &name, const QString &match)
    {
        bool ok = false;
        tb.backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("insert or replace into tag_matches (source, name, match, how, checked_at) "
                      "values (?, ?, ?, ?, ?)");
            q.addBindValue(id);
            q.addBindValue(name);
            q.addBindValue(match.isEmpty() ? QVariant(QMetaType::fromType<QString>())
                                           : QVariant(match));
            q.addBindValue(match.isEmpty() ? "missing" : "folded");
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            ok = q.exec();
        });
        return ok;
    }

    static QDateTime epoch() { return QDateTime(QDate(2026, 1, 1), QTime(0, 0), QTimeZone::UTC); }
    static QString md5(const QString &file)
    {
        return QString::fromLatin1(
            QCryptographicHash::hash(file.toUtf8(), QCryptographicHash::Md5).toHex());
    }
    QString key(int postId) const { return id + QLatin1Char(':') + QString::number(postId); }

    /// `count` posts of files `<prefix><id>` with the ids `first`, `first` - 1, ..., one every two
    /// minutes back from `minute`.
    void fill(int count, int first, qint64 minute, const QString &prefix)
    {
        for (int i = 0; i < count; ++i)
            posts.append({first - i, prefix + QString::number(first - i), minute - 2 * i});
    }

    static QUrlQuery queryOf(const FakeRequest &r)
    {
        return QUrlQuery(QUrl(QString::fromUtf8(r.target)).query());
    }
    static QString tagsOf(const FakeRequest &r)
    {
        return queryOf(r).queryItemValue("tags", QUrl::FullyDecoded).replace('+', ' ');
    }
    QList<int> pids() const
    {
        QList<int> out;
        for (const FakeRequest &r : server.requests())
            out.append(queryOf(r).queryItemValue("pid").toInt());
        return out;
    }

    QString id;
    QList<SitePost> posts; ///< newest first
    int status = 200;
    int failFromPage = 0; ///< `status` applies from this page on
    bool hold = false;    ///< answers wait for `server.release()`
    FakeHttpServer server;

private:
    FakeResponse answer(const FakeRequest &r) const
    {
        const QUrlQuery query = queryOf(r);
        const int pid = query.queryItemValue("pid").toInt();
        const int limit = query.queryItemValue("limit").toInt();
        FakeResponse out;
        out.hold = hold;
        if (status != 200 && pid >= failFromPage) {
            out.status = status;
            return out;
        }
        QList<SitePost> found = posts;
        for (const QString &tag : tagsOf(r).split(' ', Qt::SkipEmptyParts)) {
            if (tag.startsWith("id:>="))
                found.removeIf([&](const SitePost &p) { return p.id < tag.mid(5).toInt(); });
            else if (tag.startsWith("id:<"))
                found.removeIf([&](const SitePost &p) { return p.id >= tag.mid(4).toInt(); });
            else if (tag == "sort:id:asc")
                std::reverse(found.begin(), found.end());
        }
        QString body = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
                                      "<posts count=\"%1\" offset=\"%2\">")
                           .arg(found.size())
                           .arg(pid * limit);
        for (const SitePost &p : found.mid(std::min<qsizetype>(pid * limit, found.size()), limit))
            body += QStringLiteral("<post id=\"%1\" rating=\"%2\" tags=\"%3\" md5=\"%4\" "
                                   "file_url=\"https://%5/images/1/%4.jpg\" "
                                   "preview_url=\"https://%5/thumbnails/1/thumbnail_%4.jpg\" "
                                   "width=\"10\" height=\"10\" created_at=\"%6\"/>")
                        .arg(QString::number(p.id), p.rating, p.tags, md5(p.file), id,
                             QLocale::c().toString(epoch().addSecs(p.minute * 60),
                                                   "ddd MMM dd HH:mm:ss +0000 yyyy"));
        out.add("Content-Type", "text/xml");
        out.body = (body + "</posts>").toUtf8();
        return out;
    }
};
