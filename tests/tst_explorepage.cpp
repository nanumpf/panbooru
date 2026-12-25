// The Explore page in the real shell at a desktop size: quick add and its undo, and
// what the tiles know about the library. Real QML module, offscreen, over posts put into the
// view (no media, no network).

#include "phonescene.h"

#include "backend/library/albumservice.h"

#include <QQmlExtensionPlugin>
#include <QSqlQuery>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

using namespace phone;

namespace
{
constexpr const char *kApp = R"(
    readonly property bool ready: Workspace.phase === "ready"
    readonly property string removalId: Library.removalId
    readonly property int layers: Layers.depth
    property int dropped: 0
    property int removed: 0
    function start() { Router.go("explore"); Workspace.createWorkspace("Explore", false); }
    /// Opens a view that already has all its posts, as one restored at the start.
    function show(posts) {
        const id = Workspace.newView("cat", true);
        Workspace.storeViewPosts(id, posts);
        Workspace.rememberResultsFilled(id, true);
        Workspace.chooseView(id);
    }
    function arm(albumId) { Selection.setQuickTarget(Workspace.activeId, albumId, "Cats"); }
    function quickUndo() { return Selection.quickHasUndo(); }
    function isFavorite(post) { return Favorites.isFavorite(post); }
    /// What the sidebar does with a tile dropped on an album.
    function drop(albumId, post, itemId) {
        Library.addPosts(albumId, [QuickAlbum.dragPost(post, itemId)], ok => dropped += ok);
    }
    /// What the album's page does.
    function takeOut(albumId, itemId) {
        AlbumsController.removeItem(albumId, itemId, r => { if (r.ok) ++removed; });
    }
    AppShell { anchors.fill: parent }
    Toaster {}
)";

class ExploreScene : public PhoneScene
{
public:
    ExploreScene() : PhoneScene(kApp, {1280, 800})
    {
        QMetaObject::invokeMethod(window(), "start");
        if (!QTest::qWaitFor([this] { return window()->property("ready").toBool(); }))
            qFatal("no workspace");
    }

    static QVariantMap post(int id)
    {
        return {{"id", QString::number(id)}, {"width", 200}, {"height", 200}, {"rating", "general"},
                {"tags", QStringList{"cat"}}, {"mediaRef", ""}};
    }
    /// Shows these posts and waits for their tiles.
    void show(const QVariantList &posts)
    {
        QMetaObject::invokeMethod(window(), "show", Q_ARG(QVariant, posts));
        const QString first = posts.first().toMap().value("id").toString();
        if (!QTest::qWaitFor([&] { return tile(first) != nullptr; }))
            qFatal("no tiles");
        settle();
    }
    QString album()
    {
        const auto made = runOn(*backend().backend, &panbooru::backend::AlbumService::createAlbum,
                                QString("Cats"));
        return made.data.toObject().value("id").toString();
    }
    void arm(const QString &album) { QMetaObject::invokeMethod(window(), "arm", Q_ARG(QVariant, album)); }

    bool quickUndo() const
    {
        QVariant on;
        QMetaObject::invokeMethod(window(), "quickUndo", Q_RETURN_ARG(QVariant, on));
        return on.toBool();
    }

    QQuickItem *tile(const QString &id) const
    {
        QQuickItem *hit = nullptr;
        walk(window()->contentItem(), [&](QQuickItem *item) {
            if (item->property("inTarget").isValid()
                && item->property("post").toMap().value("id").toString() == id)
                hit = item;
        });
        return hit;
    }
    bool favorite(const QString &id) const { return tile(id) && tile(id)->property("favorite").toBool(); }
    bool inTarget(const QString &id) const { return tile(id) && tile(id)->property("inTarget").toBool(); }

    /// Moves the pointer onto the tile, as a hand does.
    bool hover(const QString &id)
    {
        const QPoint at = center(tile(id)).toPoint();
        QTest::mouseMove(window(), at - QPoint(12, 12));
        QTest::mouseMove(window(), at);
        return QTest::qWaitFor([&] { return tile(id)->property("hovered").toBool(); });
    }
    void key(Qt::Key key, Qt::KeyboardModifiers modifiers = {})
    {
        QTest::keyClick(window(), key, modifiers);
    }

    int count(const QString &sql, const QVariantList &binds = {})
    {
        int out = -1;
        backend().backend->db().runBlocking([&](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare(sql);
            for (const QVariant &bind : binds)
                q.addBindValue(bind);
            if (q.exec() && q.next())
                out = q.value(0).toInt();
        });
        return out;
    }
    int members(const QString &album) { return count("select count(*) from album_items where album_id = ?", {album}); }
    int favorites(const QString &item) { return count("select count(*) from favorites where item_id = ?", {item}); }
    int saved(const QString &item) { return count("select count(*) from saved_items where id = ?", {item}); }
};
} // namespace

class TstExplorePage : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settingsDir;

private slots:
    void initTestCase() { isolateSettings(m_settingsDir); }
    void init() { QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop")); }

    // G99: taking back a quick add is no removal of its own. The post unfavorited just before stays
    // recoverable for its 60 seconds, and the next undo brings it back.
    void quickUndoKeepsTheRemovalBeforeIt()
    {
        ExploreScene scene;
        const QString removed = makeItem(scene.backend(), "101", "a.jpg");
        const QString added = makeItem(scene.backend(), "102", "b.jpg");
        const QString album = scene.album();
        scene.show({ExploreScene::post(101), ExploreScene::post(102)});
        QTRY_VERIFY(scene.favorite("101") && scene.favorite("102"));
        scene.arm(album);

        QVERIFY(scene.hover("101"));
        scene.key(Qt::Key_W);
        QTRY_COMPARE(scene.favorites(removed), 0);
        QTRY_VERIFY(!scene.window()->property("removalId").toString().isEmpty());
        QVERIFY(scene.hover("102"));
        scene.key(Qt::Key_S);
        QTRY_COMPARE(scene.members(album), 1);
        QTRY_VERIFY(scene.quickUndo());
        QCOMPARE(scene.saved(removed), 1);

        scene.key(Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(scene.members(album), 0);
        QCOMPARE(scene.saved(removed), 1);
        QVERIFY(!scene.quickUndo());
        QTRY_VERIFY(!scene.window()->property("removalId").toString().isEmpty());
        scene.key(Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(scene.favorites(removed), 1);
        QCOMPARE(scene.members(album), 0);
        QCOMPARE(scene.favorites(added), 1);
    }

    // G101: with posts selected in Explore, the keys act on the selection too: S opens the
    // picker for it, W takes both out of the favorites.
    void keysActOnTheSelection()
    {
        ExploreScene scene;
        const QStringList items{makeItem(scene.backend(), "101", "a.jpg"),
                                makeItem(scene.backend(), "102", "b.jpg")};
        scene.show({ExploreScene::post(101), ExploreScene::post(102), ExploreScene::post(103)});
        QTRY_VERIFY(scene.favorite("101") && scene.favorite("102"));
        for (const char *id : {"101", "102"}) {
            QVERIFY(scene.hover(id));
            QTest::mouseClick(scene.window(), Qt::LeftButton, Qt::ControlModifier,
                              PhoneScene::center(scene.tile(id)).toPoint());
            QTRY_VERIFY(scene.tile(id)->property("selected").toBool());
        }
        const auto layers = [&] { return scene.window()->property("layers").toInt(); };
        QTRY_COMPARE(layers(), 1);
        scene.key(Qt::Key_S);
        QTRY_COMPARE(layers(), 2);
        scene.key(Qt::Key_Escape);
        QTRY_COMPARE(layers(), 1);
        scene.key(Qt::Key_W);
        QTRY_VERIFY(scene.favorites(items[0]) == 0 && scene.favorites(items[1]) == 0);
    }

    // G102: a view restored with more than 200 posts knows the favorites among all of them.
    void restoredViewKnowsEveryFavorite()
    {
        ExploreScene scene;
        makeItem(scene.backend(), "1001", "a.jpg");
        makeItem(scene.backend(), "1300", "b.jpg");
        QVariantList posts;
        for (int i = 1; i <= 300; ++i)
            posts << ExploreScene::post(1000 + i);
        scene.show(posts);
        const auto known = [&](int id) {
            QVariant on;
            QMetaObject::invokeMethod(scene.window(), "isFavorite", Q_RETURN_ARG(QVariant, on),
                                      Q_ARG(QVariant, ExploreScene::post(id)));
            return on.toBool();
        };
        QTRY_VERIFY(known(1300)); // the lookup has answered
        QTRY_VERIFY(known(1001));
        QVERIFY(scene.favorite("1001"));
    }

    // G103: a post dropped on the armed album in the sidebar gets its "in the album" mark.
    void postDroppedOnTheArmedAlbumIsMarked()
    {
        ExploreScene scene;
        const QString item = makeItem(scene.backend(), "101", "a.jpg");
        const QString album = scene.album();
        scene.show({ExploreScene::post(101), ExploreScene::post(102)});
        QTRY_VERIFY(scene.favorite("101"));
        scene.arm(album);
        QVERIFY(!scene.inTarget("101"));
        QMetaObject::invokeMethod(scene.window(), "drop", Q_ARG(QVariant, album),
                                  Q_ARG(QVariant, ExploreScene::post(101)), Q_ARG(QVariant, item));
        QTRY_COMPARE(scene.window()->property("dropped").toInt(), 1);
        QCOMPARE(scene.members(album), 1);
        QTRY_VERIFY(scene.inTarget("101"));
        QVERIFY(!scene.inTarget("102"));
    }

    // G103: a post taken out of the armed album on the album's page loses the mark.
    void postTakenOutOfTheArmedAlbumLosesTheMark()
    {
        ExploreScene scene;
        const QString item = makeItem(scene.backend(), "101", "a.jpg");
        const QString album = scene.album();
        scene.show({ExploreScene::post(101)});
        QTRY_VERIFY(scene.favorite("101"));
        scene.arm(album);
        QVERIFY(scene.hover("101"));
        scene.key(Qt::Key_S);
        QTRY_VERIFY(scene.inTarget("101"));
        QMetaObject::invokeMethod(scene.window(), "takeOut", Q_ARG(QVariant, album), Q_ARG(QVariant, item));
        QTRY_COMPARE(scene.window()->property("removed").toInt(), 1);
        QCOMPARE(scene.members(album), 0);
        QTRY_VERIFY(!scene.inTarget("101"));
    }
};

QTEST_MAIN(TstExplorePage)
#include "tst_explorepage.moc"
