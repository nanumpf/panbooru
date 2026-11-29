#include <QtTest>

#include <QSet>
#include <QUrl>

#include "core/quickalbum.h"
#include "core/selection.h"
#include "vectorutil.h"

using namespace panbooru::core;

namespace
{

DragPost postFrom(const QJsonObject &object)
{
    DragPost post;
    post.remoteId = object.value("remoteId").toString();
    post.tags = vectors::strings(object.value("tags"));
    post.width = object.value("width").toDouble();
    post.height = object.value("height").toDouble();
    post.mediaRef = object.value("mediaRef").toString();
    post.rating = object.value("rating").toString();
    if (object.value("score").isDouble())
        post.score = object.value("score").toDouble();
    if (object.value("fileSize").isDouble())
        post.fileSize = object.value("fileSize").toDouble();
    if (object.value("postedAt").isDouble())
        post.postedAt = object.value("postedAt").toDouble();
    post.itemId = object.value("itemId").toString();
    return post;
}

QString enc(const QString &text)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(text));
}

QJsonObject call(const QString &method, const QString &url,
                 const QJsonValue &body = QJsonValue::Undefined)
{
    QJsonObject object{{"method", method}, {"url", url}};
    if (!body.isUndefined())
        object.insert("body", body);
    return object;
}

/// A fake server that behaves like the one the TypeScript spec stubs, and the same request
/// sequence as `quickToggle`/`applyAlbumChoice`, built from the ported decision functions.
struct Driver {
    QuickAlbumState state;
    QSet<QString> members;
    QStringList albums{"a1"};
    qint64 now = 5'000'000;
    QJsonArray calls;

    QList<AlbumMembership> loadMemberships(const DragPost &post)
    {
        calls.append(call("GET", "/api/library/albums"));
        const QString query = membershipQuery(post);
        if (query.isEmpty())
            return {};
        calls.append(call("GET", "/api/library/albums/membership?" + query));
        QList<AlbumMembership> rows;
        QStringList sorted(members.begin(), members.end());
        sorted.sort();
        for (const QString &itemId : members)
            rows.push_back({"a1", itemId});
        return rows;
    }

    QString applyChoice(const QString &albumId, const DragPost &post,
                        const QList<AlbumMembership> &rows)
    {
        const AlbumPlan plan = planAlbumChange(albumId, 1, rows);
        if (plan.kind == AlbumPlan::Kind::Noop)
            return "noop";
        if (plan.kind == AlbumPlan::Kind::Remove) {
            for (const QString &itemId : plan.removeItemIds) {
                calls.append(call("DELETE",
                                  "/api/library/albums/" + enc(albumId) + "/items/" + enc(itemId)));
                members.remove(itemId);
            }
            return "remove";
        }
        const QJsonObject body = membershipPayload(post);
        calls.append(call("POST", "/api/library/albums/" + enc(albumId) + "/items", body));
        members.insert("item-" + post.remoteId);
        return "add";
    }

    QString toggle(const QString &viewId, const DragPost &post)
    {
        calls = {};
        const auto target = state.target(viewId);
        if (!target)
            return "noop";
        const auto rows = loadMemberships(post);
        if (!albums.contains(target->id)) {
            state.setTarget(viewId, std::nullopt);
            return "gone";
        }
        const QString change = applyChoice(target->id, post, rows);
        if (change == "remove") {
            state.afterRemove(target->id);
            return "remove";
        }
        if (change != "add")
            return "noop";
        const auto after = loadMemberships(post);
        std::optional<QString> itemId;
        for (const AlbumMembership &row : after)
            if (row.albumId == target->id) {
                itemId = row.itemId;
                break;
            }
        state.afterAdd(target->id, itemId, now);
        return "add";
    }

    bool undo()
    {
        calls = {};
        const auto last = state.takeUndo(now);
        if (!last)
            return false;
        calls.append(call("DELETE", "/api/library/albums/" + enc(last->albumId) + "/items/" +
                                        enc(last->itemId)));
        members.remove(last->itemId);
        return true;
    }
};

} // namespace

class TstQuickAlbum : public QObject
{
    Q_OBJECT

private slots:
    void storedTargets_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        for (const QJsonValue &item : vectors::load("quickalbum").value("stored").toArray())
            QTest::newRow(qPrintable(item.toObject().value("name").toString())) << item.toObject();
    }

    void storedTargets()
    {
        QFETCH(QJsonObject, testCase);
        QuickAlbumState state;
        const QJsonValue raw = testCase.value("albums");
        QJsonValue parsed;
        if (raw.isString()) {
            const auto doc = QJsonDocument::fromJson(raw.toString().toUtf8());
            parsed = doc.isObject() ? QJsonValue(doc.object()) : QJsonValue(doc.array());
        }
        state.setTargets(readQuickTargets(parsed));
        const QJsonObject expected = testCase.value("targets").toObject();
        for (auto it = expected.begin(); it != expected.end(); ++it) {
            const auto target = state.target(it.key());
            const QJsonValue actual =
                target ? QJsonValue(QJsonObject{{"id", target->id}, {"name", target->name}})
                       : QJsonValue();
            QVERIFY2(vectors::same(actual, it.value()), qPrintable(it.key()));
        }
        // Advance: stored as "0" when off, anything else (or nothing) means on.
        state.setAdvance(testCase.value("advance").toString() != "0");
        QCOMPARE(state.advance(), testCase.value("quickAdvance").toBool());
    }

    void targetsRoundTripThroughJson()
    {
        QHash<QString, QuickAlbum> targets{{"v1", {"a", "A"}}, {"v2", {"b", "B"}}};
        QCOMPARE(readQuickTargets(quickTargetsToJson(targets)), targets);
    }

    void flows_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        QCOMPARE(qint64(vectors::load("quickalbum").value("undoMs").toDouble()), kQuickUndoMs);
        for (const QJsonValue &item : vectors::load("quickalbum").value("flows").toArray())
            QTest::newRow(qPrintable(item.toObject().value("name").toString())) << item.toObject();
    }

    void flows()
    {
        QFETCH(QJsonObject, testCase);
        Driver driver;
        const DragPost post = postFrom(testCase.value("post").toObject());
        const QString view = "view-1";
        int index = 0;
        for (const QJsonValue &item : testCase.value("steps").toArray()) {
            const QJsonObject step = item.toObject();
            const QString op = step.value("op").toString();
            QJsonValue result;
            driver.calls = {};
            if (op == "target")
                driver.state.setTarget(view, QuickAlbum{"a1", "Target"});
            else if (op == "untarget")
                driver.state.setTarget(view, std::nullopt);
            else if (op == "toggle")
                result = driver.toggle(view, post);
            else if (op == "undo")
                result = driver.undo();
            else if (op == "albumsGone")
                driver.albums.clear();
            else if (op == "albumBack")
                driver.albums = {"a1"};
            else if (op == "wait")
                driver.now += qint64(step.value("ms").toDouble());
            else
                QFAIL(qPrintable("unknown op " + op));

            const QString where = QStringLiteral("step %1 (%2)").arg(index++).arg(op);
            QVERIFY2(vectors::same(result, step.value("result")), qPrintable(where + " result"));
            QVERIFY2(vectors::same(driver.calls, step.value("calls")),
                     qPrintable(where + " calls"));
            QCOMPARE(driver.state.hasUndo(driver.now), step.value("hasUndo").toBool());
            const auto target = driver.state.target(view);
            QVERIFY2(vectors::same(target ? QJsonValue(QJsonObject{{"id", target->id},
                                                                   {"name", target->name}})
                                          : QJsonValue(),
                                   step.value("target")),
                     qPrintable(where + " target"));
            QStringList members(driver.members.begin(), driver.members.end());
            members.sort();
            QStringList want = vectors::strings(step.value("members"));
            want.sort();
            QCOMPARE(members, want);
        }
    }

    void plans_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        for (const QJsonValue &item : vectors::load("quickalbum").value("plans").toArray())
            QTest::newRow(qPrintable(item.toObject().value("name").toString())) << item.toObject();
    }

    void plans()
    {
        QFETCH(QJsonObject, testCase);
        const QString albumId = testCase.value("albumId").toString();
        QList<DragPost> posts;
        for (const QJsonValue &item : testCase.value("posts").toArray())
            posts.append(postFrom(item.toObject()));
        QList<AlbumMembership> memberships;
        for (const QJsonValue &item : testCase.value("memberships").toArray())
            memberships.push_back({item.toObject().value("albumId").toString(),
                                item.toObject().value("itemId").toString()});
        const AlbumPlan plan = planAlbumChange(albumId, posts.size(), memberships);
        QJsonArray calls;
        QString result = "noop";
        if (plan.kind == AlbumPlan::Kind::Remove) {
            result = "remove";
            for (const QString &itemId : plan.removeItemIds)
                calls.append(call("DELETE",
                                  "/api/library/albums/" + enc(albumId) + "/items/" + enc(itemId)));
        } else if (plan.kind == AlbumPlan::Kind::Add) {
            result = "add";
            for (const DragPost &post : posts)
                calls.append(call("POST", "/api/library/albums/" + enc(albumId) + "/items",
                                  membershipPayload(post)));
        }
        QCOMPARE(result, testCase.value("result").toString());
        VERIFY_SAME(calls, testCase.value("calls"));
    }

    void lookups_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        int i = 0;
        for (const QJsonValue &item : vectors::load("quickalbum").value("lookups").toArray())
            QTest::newRow(qPrintable(QString::number(i++))) << item.toObject();
    }

    void lookups()
    {
        QFETCH(QJsonObject, testCase);
        const DragPost post = postFrom(testCase.value("post").toObject());
        const QString query = membershipQuery(post);
        QStringList urls;
        if (!query.isEmpty())
            urls.append("/api/library/albums/membership?" + query);
        QCOMPARE(urls, vectors::strings(testCase.value("urls")));
    }
};

QTEST_APPLESS_MAIN(TstQuickAlbum)
#include "tst_quickalbum.moc"
