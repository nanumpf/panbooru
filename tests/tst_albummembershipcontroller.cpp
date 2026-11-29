#include "albummembershipcontroller.h"
#include "albumscontroller.h"
#include "librarytestutil.h"

#include <QSignalSpy>

using panbooru::backend::Result;

class TstAlbumMembershipController : public QObject
{
    Q_OBJECT

private slots:
    void cleanup() { panbooru::app::setAppBackend(nullptr); }

    void choicesAndApply()
    {
        TestBackend tb;
        panbooru::app::setAppBackend(tb.backend.get());
        AlbumsController albums;
        AlbumMembershipController membership;
        QSignalSpy changed(&membership, &AlbumMembershipController::membershipChanged);

        const QString item = makeItem(tb, "100", "a.jpg");
        const QString album =
            await([&](auto cb) { albums.create("Pick", cb); }).data.toObject().value("id").toString();
        const QVariantMap post{{"remoteId", "100"}, {"itemId", item}};

        QVariantList seenAlbums, seenMemberships;
        bool ok = false, done = false;
        auto load = [&](const QVariantList &posts) {
            done = false;
            membership.loadChoices(posts, [&](bool o, const QVariantList &a, const QVariantList &m) {
                ok = o;
                seenAlbums = a;
                seenMemberships = m;
                done = true;
            });
            QTRY_VERIFY(done);
        };
        load({post});
        QVERIFY(ok);
        QCOMPARE(seenAlbums.size(), 1);
        QVERIFY(seenMemberships.isEmpty());

        // Not a member yet: applying adds it.
        QString kind;
        membership.applyChoice(album, {post}, seenMemberships, [&](const QString &k) { kind = k; });
        QTRY_VERIFY(!kind.isEmpty());
        QCOMPARE(kind, QString("add"));
        QTRY_VERIFY(changed.count() >= 1);

        load({post});
        QCOMPARE(seenMemberships.size(), 1);
        QCOMPARE(seenMemberships.first().toMap().value("albumId").toString(), album);

        const Result lookup = await([&](auto cb) { membership.lookup(album, {"100", "200"}, cb); });
        QVERIFY(lookup.ok);
        QCOMPARE(lookup.data.toObject().value("members").toArray(), QJsonArray{"100"});

        // A member: applying removes it.
        kind.clear();
        membership.applyChoice(album, {post}, seenMemberships, [&](const QString &k) { kind = k; });
        QTRY_VERIFY(!kind.isEmpty());
        QCOMPARE(kind, QString("remove"));
        load({post});
        QVERIFY(seenMemberships.isEmpty());

        // Nothing to do without posts.
        kind.clear();
        membership.applyChoice(album, {}, {}, [&](const QString &k) { kind = k; });
        QTRY_COMPARE(kind, QString("noop"));
        load({});
        QVERIFY(ok);
        QVERIFY(seenMemberships.isEmpty());
    }

    void failingAddReportsFailed()
    {
        TestBackend tb;
        panbooru::app::setAppBackend(tb.backend.get());
        AlbumMembershipController membership;
        QString kind;
        membership.applyChoice("no-such-album", {QVariantMap{{"itemId", "nope"}, {"remoteId", "1"}}}, {},
                               [&](const QString &k) { kind = k; });
        QTRY_VERIFY(!kind.isEmpty());
        QCOMPARE(kind, QString("failed"));
    }
};

QTEST_MAIN(TstAlbumMembershipController)
#include "tst_albummembershipcontroller.moc"
