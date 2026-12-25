#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"
#include "booruscontroller.h"
#include "backend/library/albumservice.h"
#include "backend/library/itemservice.h"
#include "backend/net/gelboorufetcher.h"
#include "fakehttpserver.h"
#include "prefs.h"
#include "selectioncontroller.h"
#include "workspacecontroller.h"
#include "backend/source/booruregistry.h"
#include "backend/source/boorusetup.h"
#include "backend/source/sourceservice.h"
#include "backendtestutil.h"
#include "core/booruprofile.h"
#include "core/exploresearch.h"

#include <QtTest>

#include <QAbstractItemModel>
#include <QBuffer>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QQmlAbstractUrlInterceptor>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQmlListReference>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrlQuery>

#include <algorithm>
#include <functional>
#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

/// Stands in for the app's thumbnails and originals; the refs in `failing` can't be loaded.
class BlankImages : public QQuickImageProvider
{
public:
    BlankImages() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &) override
    {
        {
            const QMutexLocker lock(&mutex); // called on the image loader's thread
            asked << id;
            for (const QString &ref : std::as_const(failing))
                if (id.contains(ref))
                    return {};
        }
        QImage image(1, 1, QImage::Format_RGB32);
        image.fill(Qt::black);
        if (size)
            *size = image.size();
        return image;
    }
    static void fail(const QStringList &refs)
    {
        const QMutexLocker lock(&mutex);
        failing = refs;
        asked.clear();
    }
    /// How often an image of `ref` was asked for since `fail`.
    static qsizetype count(const QString &ref)
    {
        const QMutexLocker lock(&mutex);
        return std::ranges::count_if(asked, [&](const QString &id) { return id.contains(ref); });
    }

private:
    inline static QMutex mutex;
    inline static QStringList failing;
    inline static QStringList asked;
};

/// Takes a SearchRow's corrections as the page does: each save gets a token of its own.
class Saves : public QObject
{
    Q_OBJECT
public:
    QQuickItem *row = nullptr;
    int last = 0;
public slots:
    void start() { QMetaObject::invokeMethod(row, "tagMatchSaving", Q_ARG(QVariant, ++last)); }
};

// The booru menu in the search field (SearchRow's layers icon and the booru at the field's left,
// BooruMenu) and BooruIcon's letter tile, from the real Panbooru module (offscreen). The engine
// gets an empty scratch library, as the app's controllers expect an AppContext. Also which copy of
// a Multi-Booru tile the gallery, the details and the viewer act on.
class TstBooruMenu : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QTemporaryDir m_settingsDir;
    QString m_lastWorkspace; ///< see dropLastWorkspace
    /// What the boorus answer to a post search; no posts unless a test sets some.
    QByteArray m_gelbooruPosts = "[]";
    /// What it answers a search that doesn't leave out `gore`; as `m_gelbooruPosts` when empty.
    QByteArray m_gelbooruGore;
    bool m_holdGelbooru = false; ///< its searches wait for `release`
    QByteArray m_safebooruPosts;
    /// Gelbooru's answer to a tag lookup, and its status.
    QByteArray m_gelbooruTags = "[]";
    int m_gelbooruTagStatus = 200;
    bool m_pictures = false; ///< it has the posts' thumbnails
    std::function<FakeResponse(const FakeRequest &)> m_gelbooruSearch; ///< instead of those
    /// Every booru the Explore tests reach: nothing goes out.
    FakeHttpServer m_gelbooru{[this](const FakeRequest &r) {
        if (r.target.contains("s=tag"))
            return FakeResponse::json(m_gelbooruTagStatus, m_gelbooruTags);
        if (m_pictures && r.target.startsWith("/images/")) {
            FakeResponse picture;
            picture.add("Content-Type", "image/png");
            picture.body = png();
            return picture;
        }
        if (!r.target.contains("s=post"))
            return FakeResponse::json(200, "[]");
        if (m_gelbooruSearch)
            return m_gelbooruSearch(r);
        const bool gore = !m_gelbooruGore.isEmpty() && !r.target.contains("-gore");
        FakeResponse page = FakeResponse::json(200, gore ? m_gelbooruGore : m_gelbooruPosts);
        page.hold = m_holdGelbooru;
        return page;
    }};
    FakeHttpServer m_safebooru{[this](const FakeRequest &r) {
        FakeResponse page = emptyPosts();
        if (r.target.contains("s=post") && !m_safebooruPosts.isEmpty())
            page.body = m_safebooruPosts;
        return page;
    }};
    FakeHttpServer m_tbib{[](const FakeRequest &) { return emptyPosts(); }};

    static FakeResponse emptyPosts()
    {
        FakeResponse r;
        r.add("Content-Type", "text/xml");
        r.body = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><posts count=\"0\" offset=\"0\"></posts>";
        return r;
    }
    std::unique_ptr<panbooru::backend::Backend> m_backend;
    std::unique_ptr<ApiBridge> m_bridge;
    std::unique_ptr<panbooru::app::AppContext> m_context;
    std::unique_ptr<QQmlEngine> m_engine;
    std::vector<std::unique_ptr<QObject>> m_made;

    static QByteArray png()
    {
        QImage image(4, 4, QImage::Format_ARGB32);
        image.fill(Qt::red);
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        return bytes;
    }

    void setIcon(const QString &id, const QByteArray &bytes)
    {
        const auto r = runOn(*m_backend, &panbooru::backend::BooruRegistry::setIcon, id, bytes);
        QVERIFY2(r.ok, qPrintable(r.message));
    }

    /// A general tag Gelbooru has answered before.
    void knowTag(const QString &name)
    {
        m_backend->db().runBlocking([&name](QSqlDatabase &db) {
            QSqlQuery q(db);
            q.prepare("insert or replace into source_tags (source, name, category, count, fetched_at) "
                      "values ('gelbooru', ?, 'general', 100, ?)");
            q.addBindValue(name);
            q.addBindValue(QDateTime::currentMSecsSinceEpoch());
            QVERIFY(q.exec());
        });
    }

    /// A `var` property that holds a map.
    static QVariantMap mapOf(const QObject *object, const char *property)
    {
        const QVariant map = object->property(property);
        return (map.metaType() == QMetaType::fromType<QJSValue>() ? map.value<QJSValue>().toVariant()
                                                                  : map).toMap();
    }

    /// A booru by its id in the table of known sites.
    static panbooru::core::BooruProfile known(const QString &id)
    {
        for (const auto &p : panbooru::core::knownBoorus())
            if (p.id == id)
                return p;
        qFatal("unknown booru");
    }

    QObject *make(const QByteArray &qml)
    {
        QQmlComponent component(m_engine.get());
        component.setData("import QtQuick\nimport Panbooru\n" + qml,
                          QUrl::fromLocalFile(m_dir.filePath("test.qml")));
        QObject *object = component.create();
        if (!object)
            qFatal("%s", qPrintable(component.errorString()));
        m_made.emplace_back(object);
        return object;
    }

    /// Pins the booru filter alone, for the search rows made next.
    static void pinBooru() { QSettings().setValue("panbooru-search-pins", QStringList{"booru"}); }

    /// A window holding a SearchRow with `boorus` (a JS array), on `booru`; Gelbooru is the
    /// default. The booru filter has its item in the bar.
    QQuickItem *row(const QByteArray &boorus, const QByteArray &booru)
    {
        pinBooru();
        QObject *root = make("Window { width: 900; height: 400; visible: true\n"
                             "SearchRow { objectName: 'row'; x: 10; y: 10; width: 860\n"
                             "  defaultBooru: 'gelbooru'\n"
                             "  boorus: " + boorus + "\n"
                             "  booru: '" + booru + "' } }");
        auto *window = qobject_cast<QQuickWindow *>(root);
        if (!window || !QTest::qWaitForWindowExposed(window))
            qFatal("not exposed");
        auto *item = root->findChild<QQuickItem *>("row");
        if (!item)
            qFatal("no row");
        return item;
    }

    /// The API key field's hint: once per set of key fields shown.
    static constexpr const char *kKeyHint = "Validated before it is saved. The stored key cannot be viewed";

    static QByteArray threeBoorus()
    {
        return "[{ id: 'gelbooru', name: 'Gelbooru', icon: '' },"
               " { id: 'safebooru.org', name: 'Safebooru', icon: '' },"
               " { id: 'rule34.xxx', name: 'Rule34.xxx', icon: '' }]";
    }

    static QObject *menuOf(QQuickItem *row)
    {
        QObject *menu = row->findChild<QObject *>("booruMenu");
        if (!menu)
            qFatal("no booru menu");
        return menu;
    }

    static QQuickItem *contentOf(QObject *menu)
    {
        return menu->property("contentItem").value<QQuickItem *>();
    }

    static void collect(QQuickItem *item, const std::function<void(QQuickItem *)> &visit)
    {
        visit(item);
        for (QQuickItem *child : item->childItems())
            collect(child, visit);
    }

    /// The menu's visible rows, in order.
    static QList<QQuickItem *> rows(QObject *menu)
    {
        QList<QQuickItem *> out;
        collect(contentOf(menu), [&](QQuickItem *i) {
            if (i->objectName() == QLatin1String("booruRow") && i->isVisible())
                out << i;
        });
        return out;
    }

    /// Every visible text in the menu, the letter tiles' letters left out.
    static QStringList texts(QObject *menu)
    {
        QStringList out;
        collect(contentOf(menu), [&](QQuickItem *i) {
            if (i->inherits("QQuickText") && i->isVisible() &&
                i->objectName() != QLatin1String("booruLetter"))
                out << i->property("text").toString();
        });
        return out;
    }

    static void open(QQuickItem *row)
    {
        QVERIFY(QMetaObject::invokeMethod(row, "openBooruMenu"));
        QTRY_VERIFY(menuOf(row)->property("opened").toBool());
    }

    static QPoint centerOf(QQuickItem *item)
    {
        return item->mapToScene({item->width() / 2, item->height() / 2}).toPoint();
    }
    static void click(QQuickItem *item, Qt::MouseButton button = Qt::LeftButton)
    {
        QTest::mouseClick(item->window(), button, {}, centerOf(item));
    }
    /// A frame later what was just shown is laid out and takes clicks at its place.
    static bool drawn(QQuickItem *item)
    {
        QSignalSpy frames(item->window(), &QQuickWindow::frameSwapped);
        item->window()->update();
        return frames.wait();
    }
    /// The visible items named `name` below `root`, in tree order.
    static QList<QQuickItem *> shown(QQuickItem *root, const char *name)
    {
        QList<QQuickItem *> out;
        collect(root, [&](QQuickItem *i) {
            if (i->objectName() == QLatin1String(name) && i->isVisible())
                out << i;
        });
        return out;
    }
    static QStringList shownTexts(QQuickItem *root)
    {
        QStringList out;
        collect(root, [&](QQuickItem *i) {
            if (i->isVisible() && i->inherits("QQuickText"))
                out << i->property("text").toString();
        });
        return out;
    }
    static QQuickItem *itemNamed(QQuickItem *root, const char *name)
    {
        QQuickItem *found = nullptr;
        collect(root, [&](QQuickItem *i) {
            if (!found && i->objectName() == QLatin1String(name))
                found = i;
        });
        if (!found)
            qFatal("no %s", name);
        return found;
    }
    /// The booru filter's item in the search bar, shown or not.
    static QQuickItem *booruItem(QQuickItem *row) { return itemNamed(row, "barItem_booru"); }
    static QString tipOf(QQuickItem *barItem)
    {
        return barItem->findChild<QObject *>("barItemTip")->property("text").toString();
    }
    static QVariantMap state(const QString &id, const QString &state, double count = -1)
    {
        return {{"id", id}, {"state", state}, {"code", ""}, {"count", count}};
    }
    /// The open context menu's entries below `owner`.
    static QStringList entries(QObject *owner)
    {
        for (QObject *o : owner->findChildren<QObject *>()) {
            if (!o->inherits("QQuickPopup") || !o->property("visible").toBool())
                continue;
            QStringList out;
            for (const QVariant &item : o->property("items").toList())
                out << item.toMap().value("label").toString();
            QMetaObject::invokeMethod(o, "close");
            return out;
        }
        return {};
    }

    // ---- the card of a tag ----

    static QVariantMap match(const QString &booru, const QString &name, const QString &used,
                             const QString &state)
    {
        return {{"booru", booru}, {"name", name}, {"icon", ""}, {"used", used}, {"state", state},
                {"isDefault", booru == QLatin1String("gelbooru")}};
    }
    /// A Multi-Booru row with `query` applied, where the plain tags `cat` and `dog` have matches.
    QQuickItem *matchedRow(const QString &query)
    {
        QQuickItem *r = row(threeBoorus(), "gelbooru");
        r->setProperty("multi", true);
        QMetaObject::invokeMethod(r, "reset", Q_ARG(QVariant, query), Q_ARG(QVariant, QVariant()),
                                  Q_ARG(QVariant, QVariant()));
        const QVariantList cat{match("gelbooru", "Gelbooru", "cat", "same"),
                               match("safebooru.org", "Safebooru", "cat_(animal)", "translated"),
                               match("rule34.xxx", "Rule34.xxx", "", "missing"),
                               match("tbib.org", "TBIB", "", "unknown"),
                               match("xbooru.com", "Xbooru", "cat", "same")};
        const QVariantList dog{match("gelbooru", "Gelbooru", "dog", "same")};
        r->setProperty("tagMatches", QVariantMap{{"cat", cat}, {"dog", dog}});
        away(r);
        return r;
    }
    static QObject *cardOf(QQuickItem *row)
    {
        QObject *card = row->findChild<QObject *>("tagMatchCard");
        if (!card)
            qFatal("no tag card");
        return card;
    }
    /// Open, and its rows are laid out.
    static bool cardOpen(QQuickItem *row)
    {
        if (!cardOf(row)->property("visible").toBool())
            return false;
        const QList<QQuickItem *> rows = cardRows(row);
        return rows.size() < 2 || rows.last()->y() > rows.first()->y();
    }
    static bool cardClosed(QQuickItem *row) { return !cardOf(row)->property("visible").toBool(); }
    /// The middle of the character at `position` of the query, in the window.
    static QPoint charPos(QQuickItem *row, int position)
    {
        auto *input = row->property("inputItem").value<QQuickItem *>();
        QRectF at;
        QMetaObject::invokeMethod(input, "positionToRectangle", Q_RETURN_ARG(QRectF, at),
                                  Q_ARG(int, position));
        return input->mapToScene(at.center()).toPoint() + QPoint(3, 0);
    }
    /// Rests the pointer on the character at `position` of the query.
    static void hover(QQuickItem *row, int position)
    {
        QTest::mouseMove(row->window(), charPos(row, position) + QPoint(1, 0));
        QTest::mouseMove(row->window(), charPos(row, position));
    }
    /// Moves the pointer below the row, away from the card.
    static void away(QQuickItem *row)
    {
        QTest::mouseMove(row->window(), {row->window()->width() - 200, row->window()->height() - 50});
    }
    static QList<QQuickItem *> cardRows(QQuickItem *row)
    {
        return shown(contentOf(cardOf(row)), "tagMatchRow");
    }
    static QQuickItem *cardField(QQuickItem *row)
    {
        return shown(contentOf(cardOf(row)), "tagMatchField").value(0);
    }

    // ---- the copy a tile acts on ----

    /// A media ref on a site of this test; nothing else is ever fetched.
    static QString ref(const QByteArray &url)
    {
        return "r:" + QString::fromLatin1(url.toBase64(QByteArray::Base64UrlEncoding |
                                                       QByteArray::OmitTrailingEquals));
    }
    static QVariantMap post(const QString &id, const QString &actId = {})
    {
        QVariantMap out{{"id", id}, {"width", 400}, {"height", 300}, {"tags", QStringList{"cat"}},
                        {"rating", "general"}, {"kind", "image"}, {"mediaType", "image/jpeg"},
                        {"mediaRef", ref("https://gelbooru.com/images/" +
                                         QUrl::toPercentEncoding(actId.isEmpty() ? id : actId) +
                                         ".jpg")}};
        if (!actId.isEmpty()) {
            out.insert("actId", actId);
            out.insert("copies",
                       QVariantList{copy(actId), copy(id), copy("tbib.org:3")});
        }
        return out;
    }
    static QVariantMap copy(const QString &key)
    {
        return {{"id", key},
                {"booru", key.contains(':') ? key.section(':', 0, 0) : QString("gelbooru")}};
    }
    /// A window with a gallery of search results: `posts`, in the view "view".
    QQuickItem *gallery(const QVariantList &posts)
    {
        QObject *root = make("Window { width: 1000; height: 600; visible: true\n"
                             "Gallery { objectName: 'gallery'; anchors.fill: parent\n"
                             "  property var notes: []\n"
                             "  onNotify: m => notes = notes.concat([m])\n"
                             "  rowHeight: 200; selectionKey: 'view'; viewId: 'view'\n"
                             "  exhausted: true } }");
        if (!QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)))
            qFatal("not exposed");
        auto *item = root->findChild<QQuickItem *>("gallery");
        item->setProperty("posts", posts);
        return item;
    }
    static QQuickItem *tile(QQuickItem *gallery, const QString &id)
    {
        QVariant out;
        QMetaObject::invokeMethod(gallery, "tileItem", Q_RETURN_ARG(QVariant, out),
                                  Q_ARG(QVariant, id));
        return out.value<QQuickItem *>();
    }
    static QVariantMap rowPost(QQuickItem *gallery, int index)
    {
        QVariantMap out;
        QMetaObject::invokeMethod(gallery->property("rows").value<QObject *>(), "postAt",
                                  Q_RETURN_ARG(QVariantMap, out), Q_ARG(int, index));
        return out;
    }
    template <class T> T *singleton(const char *name)
    {
        return m_engine->singletonInstance<T *>("Panbooru", name);
    }
    /// The post keys favorited and unfavorited while `act` runs and until `count` came.
    QStringList favoriteDeltas(int count, const std::function<void()> &act)
    {
        using panbooru::backend::LibraryDelta;
        QStringList out;
        QObject scope;
        connect(m_backend.get(), &panbooru::backend::Backend::delta, &scope,
                [&out](const LibraryDelta &d) {
                    if (d.kind == LibraryDelta::Kind::FavoriteAdded)
                        out << "+" + d.remoteId;
                    else if (d.kind == LibraryDelta::Kind::FavoriteRemoved)
                        out << "-" + d.remoteId;
                });
        act();
        (void)QTest::qWaitFor([&] { return out.size() >= count; }, 5000);
        QCoreApplication::processEvents(); // the replies follow the deltas
        out.sort();
        return out;
    }

    // ---- tabs of Explore ----

    /// How often Gelbooru was asked for posts with `tag`.
    qsizetype searched(const QByteArray &tag) const
    {
        return std::ranges::count_if(m_gelbooru.requests(), [&](const FakeRequest &r) {
            return r.target.contains("s=post") && r.target.contains(tag);
        });
    }
    /// Gelbooru's page of `r` in a result set of `total` posts, 20 a page.
    static FakeResponse searchPage(const FakeRequest &r, int total)
    {
        QFile fixture(QFileInfo(QStringLiteral(__FILE__)).absolutePath() +
                      "/fixtures/gelbooru/posts.json");
        if (!fixture.open(QIODevice::ReadOnly))
            qFatal("missing fixture posts.json");
        QJsonObject post = QJsonDocument::fromJson(fixture.readAll())
                               .object().value("post").toArray().first().toObject();
        const int pid = QUrlQuery(QUrl(QString::fromUtf8(r.target)).query())
                            .queryItemValue("pid").toInt();
        QJsonArray posts;
        for (int i = pid * 20; i < std::min(total, (pid + 1) * 20); ++i) {
            post.insert("id", 1000 + total - i);
            post.insert("md5", QStringLiteral("%1").arg(1000 + total - i, 32, 10, QChar('0')));
            posts.append(post);
        }
        return FakeResponse::json(
            200, QJsonDocument(QJsonObject{{"@attributes", QJsonObject{{"limit", 20},
                                                                       {"offset", pid * 20},
                                                                       {"count", total}}},
                                           {"post", posts}})
                     .toJson(QJsonDocument::Compact));
    }
    /// A fresh workspace with one view.
    /// Deletes the workspace the last test made with `freshWorkspace` or `app`, now that another is
    /// open: a library holds only so many.
    void dropLastWorkspace()
    {
        WorkspaceController *workspace = m_context->workspace();
        if (!m_lastWorkspace.isEmpty())
            workspace->deleteWorkspace(m_lastWorkspace);
        m_lastWorkspace = workspace->currentId();
    }
    WorkspaceController *freshWorkspace(const QString &name)
    {
        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace(name, false);
        if (!QTest::qWaitFor([&] {
                return workspace->currentId() != before && workspace->phase() == "ready";
            }))
            qFatal("no workspace");
        dropLastWorkspace();
        if (workspace->activeId().isEmpty())
            workspace->startSearch();
        return workspace;
    }
    /// A window with Explore and the sidebar.
    QQuickItem *explore()
    {
        QObject *root = make("Window { width: 1200; height: 900; visible: true\n"
                             "Sidebar { objectName: 'bar'; width: 246; height: parent.height }\n"
                             "ExplorePage { objectName: 'page'; x: 246; width: 954\n"
                             "  height: parent.height } }");
        if (!QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)))
            qFatal("not exposed");
        auto *page = root->findChild<QQuickItem *>("page");
        if (!QTest::qWaitFor([&] { return page->property("ready").toBool(); }))
            qFatal("not ready");
        return page;
    }
    static void search(QQuickItem *page, const QString &query)
    {
        QMetaObject::invokeMethod(
            page, "runSearch", Q_ARG(QVariant, query),
            Q_ARG(QVariant, (QVariantMap{{"rating", QVariantList{}}, {"media", QVariantList{}},
                                         {"sort", "Newest"}})));
    }
    static qsizetype postCount(QQuickItem *page)
    {
        return page->property("posts").toList().size();
    }
    static QQuickItem *galleryOf(QQuickItem *page)
    {
        QQuickItem *out = nullptr;
        collect(page, [&](QQuickItem *i) {
            if (QByteArray(i->metaObject()->className()).startsWith("Gallery_QMLTYPE"))
                out = i;
        });
        if (!out)
            qFatal("no gallery");
        return out;
    }
    /// Saves the active view's search from its sidebar row; the saved search's id.
    QString saveFromSidebar(QQuickItem *page, const QString &view)
    {
        auto *bar = page->window()->findChild<QQuickItem *>("bar");
        QMetaObject::invokeMethod(bar, "saveSearch", Q_ARG(QVariant, view));
        QString id;
        const QString query = m_context->workspace()->viewById(view).value("query").toString();
        (void)QTest::qWaitFor([&] {
            const auto r = runOn(*m_backend, &panbooru::backend::AlbumService::listSavedSearches,
                                 QString(), QString());
            for (const QJsonValue &s : r.data.toObject().value("savedSearches").toArray())
                if (s.toObject().value("query").toString() == query)
                    id = s.toObject().value("id").toString();
            return !id.isEmpty();
        });
        return id;
    }

    // ---- the whole app ----

    /// Gelbooru's answer to a search: these posts, and no more.
    static QByteArray gelbooruPage(const QList<int> &ids, const QString &tags = "cat")
    {
        QFile fixture(QFileInfo(QStringLiteral(__FILE__)).absolutePath() +
                      "/fixtures/gelbooru/posts.json");
        if (!fixture.open(QIODevice::ReadOnly))
            qFatal("missing fixture posts.json");
        QJsonObject post = QJsonDocument::fromJson(fixture.readAll())
                               .object().value("post").toArray().first().toObject();
        QJsonArray posts;
        for (const int id : ids) {
            const QString md5 = QString("%1").arg(id, 32, 16, QLatin1Char('0'));
            post.insert("id", id);
            post.insert("md5", md5);
            post.insert("tags", tags);
            for (const char *key : {"file_url", "preview_url", "sample_url"})
                post.insert(QLatin1String(key), "https://gelbooru.com/images/" + md5 + ".jpg");
            posts << post;
        }
        return QJsonDocument(QJsonObject{
            {"@attributes", QJsonObject{{"limit", 20}, {"offset", 0}, {"count", ids.size()}}},
            {"post", posts}}).toJson(QJsonDocument::Compact);
    }
    /// The app's shell (sidebar and routed page) on Explore, in a new workspace.
    QQuickWindow *app(const QString &workspaceName)
    {
        waitForBoorus(*m_backend);
        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace(workspaceName, false);
        if (!QTest::qWaitFor([&] {
                return workspace->currentId() != before && workspace->phase() == "ready" &&
                       m_backend->blacklistWorkspace() == workspace->currentId();
            }))
            qFatal("no workspace: phase %s, busy %d, changed %d, error \"%s\"",
                   qPrintable(workspace->phase()), workspace->busy(),
                   workspace->currentId() != before, qPrintable(workspace->error()));
        dropLastWorkspace();
        auto *window = qobject_cast<QQuickWindow *>(
            make("import QtQuick.Controls.Basic\n"
                 "ApplicationWindow { width: 1200; height: 800; visible: true\n"
                 "  readonly property string pageName: Router.page\n"
                 "  readonly property bool canGoForward: Shell.canGoForward\n"
                 "  readonly property int toasts: Toasts.count\n"
                 "  function go(page) { Router.go(page); }\n"
                 "  function back() { Shell.back(); }\n"
                 "  function forward() { Shell.forward(); }\n"
                 "  Component.onCompleted: Router.reset('explore')\n"
                 "  AppShell { anchors.fill: parent } }"));
        if (!window || !QTest::qWaitForWindowExposed(window))
            qFatal("not exposed");
        return window;
    }
    /// The shown item of a QML type of the module, or null.
    static QQuickItem *shownOf(QQuickWindow *window, const QByteArray &type)
    {
        QQuickItem *found = nullptr;
        collect(window->contentItem(), [&](QQuickItem *i) {
            if (i->isVisible() &&
                QByteArray(i->metaObject()->className()).startsWith(type + "_QMLTYPE"))
                found = i;
        });
        return found;
    }
    /// Searches from the search row of the open Explore page, and waits for the first page.
    static bool search(QQuickWindow *window, const QString &query, const QVariantMap &filters = {})
    {
        QVariantMap f{{"rating", QStringList{}}, {"media", QStringList{}}, {"sort", "Newest"}};
        f.insert(filters);
        QQuickItem *page = nullptr;
        if (!QTest::qWaitFor([&] {
                page = shownOf(window, "ExplorePage");
                return page && page->property("ready").toBool();
            }))
            return false;
        QMetaObject::invokeMethod(page, "runSearch", Q_ARG(QVariant, query), Q_ARG(QVariant, f));
        return QTest::qWaitFor([&] { return !page->property("posts").toList().isEmpty(); });
    }
    /// The id of a new saved search.
    QString savedSearch(const QJsonObject &body)
    {
        const auto r = runOn(*m_backend, &panbooru::backend::AlbumService::createSavedSearch, body,
                             QString(), QString());
        if (!r.ok)
            qFatal("%s", qPrintable(r.message));
        return r.data.toObject().value("id").toString();
    }
    /// The Saved searches page, once it lists `id`.
    static QQuickItem *savedPage(QQuickWindow *window, const QString &id)
    {
        QMetaObject::invokeMethod(window, "go", Q_ARG(QVariant, "saved"));
        QQuickItem *page = nullptr;
        (void)QTest::qWaitFor([&] {
            page = shownOf(window, "SavedPage");
            return page && std::ranges::any_of(page->property("searches").toList(),
                                               [&](const QVariant &s) {
                                                   return s.toMap().value("id").toString() == id;
                                               });
        });
        return page;
    }
    /// The tags of the searches Gelbooru was asked for with the tag `tag`.
    QList<QStringList> askedTags(const QString &tag) const
    {
        QList<QStringList> out;
        for (const FakeRequest &r : m_gelbooru.requests()) {
            const QUrlQuery query(QUrl(QString::fromUtf8(r.target)).query());
            const QStringList tags = query.queryItemValue("tags", QUrl::FullyDecoded).split(' ');
            if (query.queryItemValue("s") == "post" && tags.contains(tag))
                out << tags;
        }
        return out;
    }

public slots:
    void openedUrl(const QUrl &url) { m_opened << url.toString(); }

private:
    QStringList m_opened;
    Saves m_saves;

    // ---- Settings' Boorus section ----

    /// Settings' Boorus section in a window of its own, with TBIB added.
    QQuickItem *boorusSectionWithTbib()
    {
        waitForBoorus(*m_backend);
        if (!runOn(*m_backend, &panbooru::backend::BooruRegistry::add, known("tbib.org"),
                   QByteArray())
                 .ok)
            qFatal("tbib.org not added");
        QObject *root = make("Window { width: 800; height: 1200; visible: true\n"
                             "BoorusSection { objectName: 'section'; width: 760 } }");
        if (!QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)))
            qFatal("not exposed");
        return root->findChild<QQuickItem *>("section");
    }
    void removeTbib()
    {
        m_made.clear();
        runOn(*m_backend, &panbooru::backend::BooruRegistry::remove, QString("tbib.org"));
    }
    /// The shown text fields whose hint is `placeholder`, in tree order.
    static QList<QQuickItem *> fields(QQuickItem *root, const char *placeholder)
    {
        QList<QQuickItem *> out;
        collect(root, [&](QQuickItem *i) {
            if (i->isVisible() && i->inherits("QQuickTextField") &&
                i->property("placeholderText").toString() == QLatin1String(placeholder))
                out << i;
        });
        return out;
    }

private slots:
    void initTestCase()
    {
        // Keep WorkspaceController's "last workspace" out of the user's settings.
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
        QVERIFY(m_dir.isValid());
        panbooru::backend::DataPaths paths;
        paths.root = m_dir.filePath("data");
        paths.cache = m_dir.filePath("cache");
        QDir().mkpath(paths.root);
        m_backend = std::make_unique<panbooru::backend::Backend>(paths);
        QString error;
        QVERIFY2(m_backend->open(&error), qPrintable(error));
        m_bridge = std::make_unique<ApiBridge>(m_backend.get());
        m_context = std::make_unique<panbooru::app::AppContext>(m_backend.get(), m_bridge.get());
        m_engine = std::make_unique<QQmlEngine>();
        m_engine->addImageProvider("api", new BlankImages);
        panbooru::app::AppContext::attach(m_engine.get(), m_context.get());
        auto *fetcher = qobject_cast<panbooru::backend::GelbooruFetcher *>(m_backend->fetcher());
        QVERIFY(fetcher);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("test host override active"));
        fetcher->setTestHostOverride("gelbooru.com", QUrl(m_gelbooru.baseUrl()));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("test host override active"));
        fetcher->setTestHostOverride("safebooru.org", QUrl(m_safebooru.baseUrl()));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("test host override active"));
        fetcher->setTestHostOverride("tbib.org", QUrl(m_tbib.baseUrl()));
    }

    void cleanup()
    {
        m_made.clear();
        BlankImages::fail({});
        m_holdGelbooru = false;
        m_gelbooruSearch = {};
        m_gelbooruPosts = "[]";
        m_gelbooruGore.clear();
        m_gelbooruTags = "[]";
        m_gelbooruTagStatus = 200;
        m_safebooruPosts.clear();
        QSettings().remove("panbooru-search-pins");
    }

    void cleanupTestCase()
    {
        m_made.clear();
        m_engine.reset();
        m_context.reset();
        m_bridge.reset();
        m_backend.reset();
    }

    void hiddenWithOneBooru()
    {
        QQuickItem *one = row("[{ id: 'gelbooru', name: 'Gelbooru', icon: '' }]", "gelbooru");
        QVERIFY(!booruItem(one)->isVisible());
        QQuickItem *two = row("[{ id: 'gelbooru', name: 'Gelbooru', icon: '' },"
                              " { id: 'tbib.org', name: 'TBIB', icon: '' }]",
                              "gelbooru");
        QVERIFY(booruItem(two)->isVisible());
    }

    // A Multi-Booru view keeps the way to its boorus, however few are usable.
    void multiKeepsTheIconWithOneBooru()
    {
        QQuickItem *r = row("[{ id: 'gelbooru', name: 'Gelbooru', icon: '' }]", "gelbooru");
        r->setProperty("multi", true);
        r->setProperty("leftOut", QStringList{"gelbooru"});
        QQuickItem *button = booruItem(r);
        QVERIFY(button->isVisible());
        QTRY_COMPARE(button->width(), 30.0); // slid in
        QVERIFY(drawn(r));
        QSignalSpy toggled(r, SIGNAL(multiToggled(bool)));
        QSignalSpy leftOut(r, SIGNAL(leftOutToggled(QString, bool)));
        click(button);
        QObject *menu = menuOf(r);
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(drawn(r));
        QCOMPARE(texts(menu), (QStringList{"Multi-Booru", "Gelbooru"}));
        click(rows(menu).at(0));
        QCOMPARE(leftOut.count(), 1);
        QCOMPARE(leftOut.first(), (QVariantList{"gelbooru", false}));
        click(shown(contentOf(menu), "multiSwitch").at(0));
        QCOMPARE(toggled.count(), 1);
        QCOMPARE(toggled.first().first().toBool(), false);
        // Off: there is nothing to switch any more.
        r->setProperty("multi", false);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTRY_VERIFY(!button->isVisible());

        // None usable: the switch alone.
        r->setProperty("boorus", QVariantList());
        r->setProperty("multi", true);
        QVERIFY(button->isVisible());
        open(r);
        QCOMPARE(texts(menu), QStringList{"Multi-Booru"});
        QCOMPARE(shown(contentOf(menu), "multiSeparator").size(), 0);
        QMetaObject::invokeMethod(menu, "close");
        QTRY_VERIFY(!menu->property("visible").toBool());

        // A safe workspace shows none of it.
        m_backend->setSafeMode(true);
        QTRY_VERIFY(!button->isVisible());
        m_backend->setSafeMode(false);
        QTRY_VERIFY(button->isVisible());
    }

    void defaultShowsNoName()
    {
        QQuickItem *r = row(threeBoorus(), "gelbooru");
        QQuickItem *item = booruItem(r);
        QVERIFY(item->isVisible());
        QCOMPARE(shown(item, "barIcon").size(), 1);
        QCOMPARE(itemNamed(item, "barIcon")->property("name").toString(), QString("layers"));
        QCOMPARE(shown(item, "booruIcon").size(), 0);
        QVERIFY(!item->property("changed").toBool());
        QCOMPARE(tipOf(item), QString("Booru: Gelbooru"));
        // Pages without boorus (Favorites, albums) show none.
        QVERIFY(!booruItem(row("[]", ""))->isVisible());
    }

    void otherBooruShowsItsIcon()
    {
        QQuickItem *r = row(threeBoorus(), "safebooru.org");
        QQuickItem *item = booruItem(r);
        QVERIFY(item->isVisible());
        QCOMPARE(shown(item, "barIcon").size(), 0);
        QCOMPARE(shown(item, "booruIcon").size(), 1);
        QCOMPARE(itemNamed(item, "booruIcon")->property("name").toString(), QString("Safebooru"));
        QVERIFY(item->property("changed").toBool());
        // Its name is in the tooltip, not in the bar.
        QCOMPARE(tipOf(item), QString("Booru: Safebooru"));
        QVERIFY(!shownTexts(r).contains("Safebooru"));
        // Backspace in the empty field leaves it.
        r->property("inputItem").value<QQuickItem *>()->forceActiveFocus();
        QTest::keyClick(r->window(), Qt::Key_Backspace);
        QVERIFY(item->isVisible());
        QCOMPARE(r->property("draft").toString(), QString());
        // A click on it opens the menu.
        QVERIFY(drawn(r));
        click(item);
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
        // A view on a booru that is no longer usable keeps its item, to be moved.
        QVERIFY(booruItem(row("[{ id: 'gelbooru', name: 'Gelbooru', icon: '' }]", "tbib.org"))
                    ->isVisible());
    }

    void menuListsOnlyUsable()
    {
        QQuickItem *r = row(threeBoorus(), "safebooru.org");
        open(r);
        QObject *menu = menuOf(r);
        QCOMPARE(rows(menu).size(), 3);
        QCOMPARE(texts(menu), (QStringList{"Multi-Booru", "Gelbooru", "Safebooru", "Rule34.xxx"}));
        // A check mark on the current booru only.
        const QList<QQuickItem *> all = rows(menu);
        for (int i = 0; i < all.size(); ++i) {
            QQuickItem *check = all[i]->findChild<QQuickItem *>("booruCheck");
            QVERIFY(check);
            QCOMPARE(check->isVisible(), i == 1);
        }
        // No animation: fully shown at once.
        QCOMPARE(menu->property("opacity").toDouble(), 1.0);
    }

    void pickEmitsTheId()
    {
        QQuickItem *r = row(threeBoorus(), "gelbooru");
        QSignalSpy picked(r, SIGNAL(booruPicked(QString)));
        // Keyboard: from the current booru, Down then Enter.
        open(r);
        QTest::keyClick(r->window(), Qt::Key_Down);
        QTest::keyClick(r->window(), Qt::Key_Return);
        QCOMPARE(picked.count(), 1);
        QCOMPARE(picked.takeFirst().first().toString(), QString("safebooru.org"));
        QTRY_VERIFY(!menuOf(r)->property("visible").toBool());
        // Mouse: a click on a row.
        open(r);
        QQuickItem *last = rows(menuOf(r)).last();
        QTest::mouseClick(r->window(), Qt::LeftButton, {},
                          last->mapToScene({last->width() / 2, last->height() / 2}).toPoint());
        QCOMPARE(picked.count(), 1);
        QCOMPARE(picked.takeFirst().first().toString(), QString("rule34.xxx"));
    }

    void escapeReturnsToTheField()
    {
        QQuickItem *r = row(threeBoorus(), "gelbooru");
        QQuickItem *button = booruItem(r);
        QVERIFY(drawn(r));
        click(button);
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QTRY_VERIFY(!menuOf(r)->property("visible").toBool());
        // Like the other filter popovers: focus goes back to the item that opened it.
        QVERIFY(button->hasActiveFocus());
        // From the keyboard: Space or Enter on the focused item.
        for (const Qt::Key key : {Qt::Key_Space, Qt::Key_Return}) {
            QTest::keyClick(r->window(), key);
            QTRY_VERIFY(menuOf(r)->property("opened").toBool());
            QTest::keyClick(r->window(), Qt::Key_Escape);
            QTRY_VERIFY(!menuOf(r)->property("visible").toBool());
            QVERIFY(button->hasActiveFocus());
        }
    }

    void escapeFromTheFieldReturnsToTheQuery()
    {
        // Asked by the page ("Choose a booru") with nothing pinned, the filter list opens at Booru:
        // focus goes back to the query.
        QQuickItem *r = row(threeBoorus(), "rule34.xxx");
        QVERIFY(QMetaObject::invokeMethod(r, "togglePin", Q_ARG(QVariant, "booru")));
        QTRY_VERIFY(!booruItem(r)->isVisible());
        QVERIFY(drawn(r));
        QObject *list = r->findChild<QObject *>("filterList");
        QVERIFY(QMetaObject::invokeMethod(r, "openBooruMenu"));
        QTRY_VERIFY(list->property("opened").toBool());
        QCOMPARE(list->property("openSection").toString(), "booru");
        QVERIFY(drawn(r));
        QTest::keyClick(r->window(), Qt::Key_Escape); // the section
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QTRY_VERIFY(!list->property("visible").toBool());
        QVERIFY(r->property("inputItem").value<QQuickItem *>()->hasActiveFocus());
        // The booru item after it: back to the item.
        QVERIFY(QMetaObject::invokeMethod(r, "togglePin", Q_ARG(QVariant, "booru")));
        QQuickItem *button = booruItem(r);
        QTRY_COMPARE(button->width(), 30.0); // slid in
        QVERIFY(drawn(r));
        click(button);
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QTRY_VERIFY(!menuOf(r)->property("visible").toBool());
        QVERIFY(button->hasActiveFocus());
    }

    void layersIconOpensTheMenu()
    {
        QQuickItem *r = row(threeBoorus(), "gelbooru");
        QQuickItem *button = booruItem(r);
        QObject *menu = menuOf(r);
        QSignalSpy toggled(r, SIGNAL(multiToggled(bool)));
        QVERIFY(drawn(r));
        QVERIFY(!button->property("open").toBool());
        click(button);
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(button->property("open").toBool());
        QCOMPARE(toggled.count(), 0);
        // The switch in the menu toggles; the item shows the view's state, not the click.
        QVERIFY(drawn(r));
        click(shown(contentOf(menu), "multiSwitch").at(0));
        QCOMPARE(toggled.count(), 1);
        QCOMPARE(toggled.takeFirst().first().toBool(), true);
        QVERIFY(!button->property("changed").toBool());
        r->setProperty("multi", true);
        QVERIFY(button->property("changed").toBool());
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(!button->property("open").toBool());
        // A tap opens it too.
        std::unique_ptr<QPointingDevice> touch(QTest::createTouchDevice());
        QTest::touchEvent(r->window(), touch.get()).press(0, centerOf(button), r->window());
        QTest::touchEvent(r->window(), touch.get()).release(0, centerOf(button), r->window());
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(toggled.count(), 0);
    }

    void multiHidesTheViewsBooru()
    {
        QQuickItem *r = row(threeBoorus(), "rule34.xxx");
        QQuickItem *item = booruItem(r);
        QCOMPARE(shown(item, "booruIcon").size(), 1);
        r->setProperty("multi", true);
        QCOMPARE(shown(item, "booruIcon").size(), 0);
        QCOMPARE(shown(item, "barIcon").size(), 1);
        QQuickItem *layers = itemNamed(item, "barIcon");
        QCOMPARE(layers->property("name").toString(), QString("layers"));
        QCOMPARE(layers->property("color").value<QColor>(), QColor("#8fb5e5"));
        QCOMPARE(tipOf(item), QString("Booru: Multi-Booru"));
        r->setProperty("multi", false);
        QCOMPARE(shown(item, "booruIcon").size(), 1);
        QVERIFY(layers->property("color").value<QColor>() != QColor("#8fb5e5"));
    }

    // Phones have no layers icon: the filters sheet names the state and opens the menu.
    void phoneLayoutNamesMultiBooru()
    {
        QQuickItem *r = row(threeBoorus(), "safebooru.org");
        auto *shell = m_engine->singletonInstance<QObject *>("Panbooru", "Shell");
        QVERIFY(shell);
        const QVariant before = shell->property("window");
        r->window()->resize(400, 800);
        r->setWidth(380);
        shell->setProperty("window", QVariant::fromValue<QObject *>(r->window()));
        const auto restore = qScopeGuard([&] { shell->setProperty("window", before); });
        QTRY_VERIFY(shell->property("compact").toBool());
        QVERIFY(!booruItem(r)->isVisible());
        QObject *sheet = nullptr;
        for (QObject *o : r->findChildren<QObject *>())
            if (o->inherits("QQuickPopup") && o->property("title") == QVariant("Filters"))
                sheet = o;
        QVERIFY(sheet);
        QVERIFY(QMetaObject::invokeMethod(sheet, "open"));
        QTRY_VERIFY(sheet->property("opened").toBool());
        QVERIFY(shownTexts(contentOf(sheet)).contains("Safebooru"));
        r->setProperty("multi", true);
        QVERIFY(shownTexts(contentOf(sheet)).contains("Multi-Booru"));
        QVERIFY(!shownTexts(contentOf(sheet)).contains("Safebooru"));
        QVERIFY(QMetaObject::invokeMethod(r, "openFilter", Q_ARG(QVariant, "booru"),
                                          Q_ARG(QVariant, QVariant::fromValue(r))));
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
        QCOMPARE(shown(contentOf(menuOf(r)), "multiSwitch").size(), 1);
        QMetaObject::invokeMethod(menuOf(r), "close");
        // Also with one usable booru, but only while Multi-Booru is on.
        r->setProperty("booru", "gelbooru");
        r->setProperty("boorus", QVariantList{QVariantMap{
                                     {"id", "gelbooru"}, {"name", "Gelbooru"}, {"icon", ""}}});
        QVERIFY(shownTexts(contentOf(sheet)).contains("Multi-Booru"));
        r->setProperty("multi", false);
        QVERIFY(!shownTexts(contentOf(sheet)).contains("Booru"));
    }

    void menuSwitchTogglesAndStaysOpen()
    {
        QQuickItem *r = row(threeBoorus(), "safebooru.org");
        QSignalSpy toggled(r, SIGNAL(multiToggled(bool)));
        QSignalSpy picked(r, SIGNAL(booruPicked(QString)));
        open(r);
        QObject *menu = menuOf(r);
        const QList<QQuickItem *> switches = shown(contentOf(menu), "multiSwitch");
        QCOMPARE(switches.size(), 1);
        QVERIFY(!switches[0]->property("checked").toBool());
        // Above a separator and the boorus.
        const auto y = [](QQuickItem *i) { return i->mapToScene({0, 0}).y(); };
        const QList<QQuickItem *> lines = shown(contentOf(menu), "multiSeparator");
        QCOMPARE(lines.size(), 1);
        QVERIFY(y(switches[0]) < y(lines[0]) && y(lines[0]) < y(rows(menu)[0]));
        click(switches[0]);
        QCOMPARE(toggled.count(), 1);
        QCOMPARE(toggled.takeFirst().first().toBool(), true);
        QVERIFY(menu->property("opened").toBool());
        QVERIFY(!switches[0]->property("checked").toBool()); // shows the view's state
        r->setProperty("multi", true);
        QVERIFY(switches[0]->property("checked").toBool());
        // The row beside the switch, then the keyboard.
        QQuickItem *row = shown(contentOf(menu), "multiRow").value(0);
        QVERIFY(row);
        QTest::mouseClick(r->window(), Qt::LeftButton, {}, row->mapToScene({12, 12}).toPoint());
        QCOMPARE(toggled.takeFirst().first().toBool(), false);
        QTest::keyClick(r->window(), Qt::Key_Home);
        QTest::keyClick(r->window(), Qt::Key_Space);
        QCOMPARE(toggled.takeFirst().first().toBool(), false);
        // Up from the switch wraps to the last booru and back.
        QTest::keyClick(r->window(), Qt::Key_Up);
        QCOMPARE(menu->property("currentIndex").toInt(), 2);
        QTest::keyClick(r->window(), Qt::Key_Down);
        QTest::keyClick(r->window(), Qt::Key_Return);
        QCOMPARE(toggled.count(), 1);
        QCOMPARE(picked.count(), 0);
    }

    // With one usable booru there is nothing to search together (a safe workspace).
    void menuWithOneBooruHasNoSwitch()
    {
        QQuickItem *r = row("[{ id: 'gelbooru', name: 'Gelbooru', icon: '' }]", "tbib.org");
        open(r);
        QCOMPARE(texts(menuOf(r)), QStringList{"Gelbooru"});
        QTest::keyClick(r->window(), Qt::Key_Up);
        QCOMPARE(menuOf(r)->property("currentIndex").toInt(), 0);
    }

    void menuTicksBoorusWithMulti()
    {
        QQuickItem *r = row(threeBoorus(), "safebooru.org");
        r->setProperty("multi", true);
        r->setProperty("leftOut", QStringList{"safebooru.org"});
        r->setProperty("booruStates", QVariantList{state("gelbooru", "ok", 1234567),
                                                   state("rule34.xxx", "failed")});
        QSignalSpy left(r, SIGNAL(leftOutToggled(QString, bool)));
        QSignalSpy retried(r, SIGNAL(booruRetried(QString)));
        QSignalSpy picked(r, SIGNAL(booruPicked(QString)));
        open(r);
        QObject *menu = menuOf(r);
        const QList<QQuickItem *> all = rows(menu);
        QCOMPARE(all.size(), 3);
        const auto ticked = [&](int i) {
            return all[i]->findChild<QQuickItem *>("booruCheck")->isVisible();
        };
        QVERIFY(ticked(0) && !ticked(1) && ticked(2));
        QCOMPARE(texts(menu), (QStringList{"Multi-Booru", "Gelbooru", "1,234,567", "Safebooru",
                                           "Rule34.xxx", "Retry"}));
        // The slashed icon on the failed row alone; nothing where a booru gave no count.
        QCOMPARE(shown(contentOf(menu), "booruFailed").size(), 1);
        QCOMPARE(shown(all[2], "booruFailed").size(), 1);
        r->setProperty("booruStates", QVariantList{state("gelbooru", "loading", 5),
                                                   state("rule34.xxx", "ended", -1)});
        QCOMPARE(texts(menu),
                 (QStringList{"Multi-Booru", "Gelbooru", "Safebooru", "Rule34.xxx"}));
        r->setProperty("booruStates", QVariantList{state("gelbooru", "ended", 0),
                                                   state("rule34.xxx", "failed")});
        QCOMPARE(shownTexts(all[0]).last(), QString("0"));

        // A click ticks or unticks, the menu stays.
        click(all[1]);
        QCOMPARE(left.takeFirst(), (QVariantList{"safebooru.org", false}));
        QTest::mouseClick(r->window(), Qt::LeftButton, {}, all[0]->mapToScene({40, 10}).toPoint());
        QCOMPARE(left.takeFirst(), (QVariantList{"gelbooru", true}));
        QVERIFY(menu->property("opened").toBool());
        // Retry asks the booru again and nothing else.
        click(shown(all[2], "booruRetry").value(0));
        QCOMPARE(retried.takeFirst().first().toString(), QString("rule34.xxx"));
        QCOMPARE(left.count(), 0);
        // From the keyboard: Right goes to Retry, moving on leaves it.
        QTest::keyClick(r->window(), Qt::Key_End);
        QTest::keyClick(r->window(), Qt::Key_Right);
        QTest::keyClick(r->window(), Qt::Key_Return);
        QCOMPARE(retried.takeFirst().first().toString(), QString("rule34.xxx"));
        QTest::keyClick(r->window(), Qt::Key_Left);
        QTest::keyClick(r->window(), Qt::Key_Space);
        QCOMPARE(left.takeFirst(), (QVariantList{"rule34.xxx", true}));
        QTest::keyClick(r->window(), Qt::Key_Right);
        // Retry goes while chosen (the booru answered): the row itself is left.
        r->setProperty("booruStates", QVariantList{state("rule34.xxx", "ok", 3)});
        QTest::keyClick(r->window(), Qt::Key_Return);
        QCOMPARE(left.takeFirst(), (QVariantList{"rule34.xxx", true}));
        QCOMPARE(retried.count(), 0);

        // The last ticked booru stays ticked; an unusable one left out doesn't count.
        r->setProperty("leftOut", QStringList{"safebooru.org", "gelbooru", "tbib.org"});
        QVERIFY(!ticked(0) && !ticked(1) && ticked(2));
        QTest::keyClick(r->window(), Qt::Key_Return);
        QCOMPARE(left.count(), 0);
        QTest::mouseClick(r->window(), Qt::LeftButton, {}, all[2]->mapToScene({40, 10}).toPoint());
        QCOMPARE(left.count(), 0);
        QVERIFY(ticked(2));
        QCOMPARE(picked.count(), 0);
    }

    void failedBoorusStandLeftOfTheItems()
    {
        QQuickItem *r = row(threeBoorus(), "gelbooru");
        r->setProperty("multi", true);
        QQuickItem *button = booruItem(r);
        const auto x = [](QQuickItem *i) { return i->mapToScene({0, 0}).x(); };
        const auto names = [&] {
            QStringList out;
            for (QQuickItem *i : shown(r, "failedBooru"))
                out << i->findChild<QQuickItem *>("booruIcon")->property("name").toString();
            return out;
        };
        QVERIFY(drawn(r));
        const double before = x(button);
        QCOMPARE(names(), QStringList());
        // Their order is the menu's, whatever the states' is. One that found nothing, one still
        // loading and one left out are not marked.
        r->setProperty("booruStates", QVariantList{state("rule34.xxx", "failed"),
                                                   state("gelbooru", "failed"),
                                                   state("safebooru.org", "ended", 0)});
        QCOMPARE(names(), (QStringList{"Gelbooru", "Rule34.xxx"}));
        const QList<QQuickItem *> failed = shown(r, "failedBooru");
        QCOMPARE(failed.size(), 2);
        QTRY_VERIFY(x(failed[0]) < x(failed[1])); // laid out
        QTest::qWait(50);
        QVERIFY(failed[0]->findChild<QQuickItem *>("booruIcon")->property("failed").toBool());
        QVERIFY(x(failed[0]) < x(failed[1]));
        QVERIFY(x(failed[1]) + failed[1]->width() <= x(button));
        QCOMPARE(x(button), before);
        // With nothing pinned: left of the filter button.
        QVERIFY(QMetaObject::invokeMethod(r, "togglePin", Q_ARG(QVariant, "booru")));
        QTest::qWait(50);
        QVERIFY(x(failed[1]) + failed[1]->width() <= x(itemNamed(r, "filterButton")));
        QVERIFY(x(failed[1]) > before - 30);
        QVERIFY(QMetaObject::invokeMethod(r, "togglePin", Q_ARG(QVariant, "booru")));
        QTest::qWait(50);
        // A click opens the menu.
        click(failed[0]);
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
        QMetaObject::invokeMethod(menuOf(r), "close");
        QTRY_VERIFY(!menuOf(r)->property("visible").toBool());
        r->setProperty("booruStates", QVariantList{state("gelbooru", "loading")});
        QCOMPARE(names(), QStringList());
        QTest::qWait(50);
        QCOMPARE(x(button), before);
        r->setProperty("booruStates", QVariantList{state("gelbooru", "failed")});
        r->setProperty("multi", false);
        QCOMPARE(names(), QStringList());
    }

    void suggestionsAndColoursComeFromTheDefault()
    {
        QQuickItem *r = row(threeBoorus(), "rule34.xxx");
        const auto learned = [r](const char *booru) {
            return r->property("categoryCache").toMap().value(booru).toMap().value("cat").toString();
        };
        r->setProperty("suggestions", QVariantList{QVariantMap{{"name", "cat"}, {"category", "artist"}}});
        QCOMPARE(learned("rule34.xxx"), QString("artist"));
        r->setProperty("multi", true);
        QVERIFY(!r->property("tagCategories").toMap().contains("cat"));
        r->setProperty("suggestions", QVariantList{QVariantMap{{"name", "cat"}, {"category", "general"}}});
        QCOMPARE(learned("gelbooru"), QString("general"));
        QCOMPARE(r->property("tagCategories").toMap().value("cat").toString(), QString("general"));
        QCOMPARE(learned("rule34.xxx"), QString("artist"));
    }

    void selectionBarHasNoSelectAllWithMulti()
    {
        QQuickItem *r = row(threeBoorus(), "gelbooru");
        r->setProperty("selecting", true);
        QCOMPARE(shown(r, "selectAll").size(), 1);
        r->setProperty("multi", true);
        QCOMPARE(shown(r, "selectAll").size(), 0);
    }

    void tagCardShowsWhatEachBooruUses()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        QQuickItem *r = matchedRow("cat rating:general");
        auto *input = r->property("inputItem").value<QQuickItem *>();
        input->forceActiveFocus();
        QVERIFY(cardClosed(r));
        hover(r, 1);
        QTRY_VERIFY(cardOpen(r));
        QVERIFY(input->hasActiveFocus()); // keys still go to the query
        const QList<QQuickItem *> rows = cardRows(r);
        QCOMPARE(rows.size(), 5);
        QStringList texts;
        QList<QColor> colors;
        for (QQuickItem *row : rows) {
            QCOMPARE(shown(row, "booruIcon").size(), 1);
            QCOMPARE(shownTexts(row).size(), 2); // the letter tile's and the tag: no other text
            QQuickItem *used = shown(row, "tagMatchUsed").value(0);
            texts << used->property("text").toString();
            colors << used->property("color").value<QColor>();
        }
        QCOMPARE(texts, (QStringList{"cat", "cat_(animal)", QString(QChar(0x2013)), "", "cat"}));
        QVERIFY(colors.at(1) != colors.at(0));
        QCOMPARE(colors.at(4), colors.at(0));
        // Below the tag, and no shield over the page.
        QVERIFY(rows.first()->mapToScene({0, 0}).y() > input->mapToScene({0, input->height()}).y());
        QVERIFY(!cardOf(r)->property("modal").toBool());

        // The pointer may go to the card; it closes after leaving both.
        QTest::mouseMove(r->window(), centerOf(rows.at(1)));
        QTest::qWait(400);
        QVERIFY(cardOpen(r));
        away(r);
        QTRY_VERIFY(cardClosed(r));
        QVERIFY(input->hasActiveFocus());
    }

    void tagCardOnlyOnPlainTags_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<int>("position");
        QTest::addColumn<QString>("tag"); // "" for no card
        QTest::newRow("metatag") << "rating:general cat" << 9 << "";
        QTest::newRow("metatag key") << "rating:general cat" << 2 << "";
        QTest::newRow("wildcard") << "ca* cat" << 1 << "";
        QTest::newRow("not searched") << "bird cat" << 2 << "";
        QTest::newRow("a name every object has") << "constructor cat" << 3 << "";
        QTest::newRow("empty space") << "cat" << 3 << "";
        QTest::newRow("negated") << "bird -cat" << 7 << "cat";
        QTest::newRow("OR group") << "{bird ~ cat}" << 9 << "cat";
        QTest::newRow("repeated") << "cat bird cat" << 10 << "cat";
        QTest::newRow("second tag") << "cat dog" << 5 << "dog";
    }
    void tagCardOnlyOnPlainTags()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        QFETCH(QString, query);
        QFETCH(int, position);
        QFETCH(QString, tag);
        QQuickItem *r = matchedRow(query);
        hover(r, position);
        if (tag.isEmpty()) {
            QTest::qWait(600);
            QVERIFY(cardClosed(r));
            return;
        }
        QTRY_VERIFY(cardOpen(r));
        QCOMPARE(cardOf(r)->property("tag").toString(), tag);
    }

    void tagCardStaysOutOfTheWay()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        QQuickItem *r = matchedRow("cat dog");
        // From one tag to the next.
        hover(r, 1);
        QTRY_VERIFY(cardOpen(r));
        hover(r, 5);
        QTRY_VERIFY(cardOpen(r) && cardOf(r)->property("tag").toString() == "dog");
        // Typing closes it, and a pointer that stays doesn't bring it back.
        QMetaObject::invokeMethod(r, "focusInput");
        QTest::keyClick(r->window(), 'x');
        QVERIFY(cardClosed(r));
        QTest::qWait(600);
        QVERIFY(cardClosed(r));
        // Never together with the suggestions.
        const QVariantList suggestions{QVariantMap{{"name", "dogx"}, {"count", 1}}};
        r->setProperty("suggestions", suggestions);
        QVERIFY(r->property("suggestOpen").toBool());
        hover(r, 1);
        QTest::qWait(600);
        QVERIFY(cardClosed(r));
        r->setProperty("suggestions", QVariantList{});
        away(r);
        hover(r, 1);
        QTRY_VERIFY(cardOpen(r));
        r->setProperty("suggestions", suggestions);
        QVERIFY(cardClosed(r));
        r->setProperty("suggestions", QVariantList{});
        // Nor with the booru menu, and not for a single booru.
        away(r);
        hover(r, 1);
        QTRY_VERIFY(cardOpen(r));
        open(r);
        QVERIFY(cardClosed(r));
        QMetaObject::invokeMethod(menuOf(r), "close");
        away(r);
        r->setProperty("multi", false);
        hover(r, 1);
        QTest::qWait(600);
        QVERIFY(cardClosed(r));
    }

    void tagCardNeedsAPointerThatHovers()
    {
        QQuickItem *r = matchedRow("cat dog");
        static QPointingDevice *finger = QTest::createTouchDevice();
        const QPoint at = charPos(r, 1);
        QTest::touchEvent(r->window(), finger).press(0, at, r->window());
        QTest::touchEvent(r->window(), finger).move(0, at + QPoint(1, 0), r->window());
        QTest::qWait(600);
        QVERIFY(cardClosed(r));
        QTest::touchEvent(r->window(), finger).release(0, at, r->window());
        QTest::qWait(600);
        QVERIFY(cardClosed(r));
    }

    void tagCardEditsARow()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        QQuickItem *r = matchedRow("cat -dog");
        QSignalSpy edited(r, SIGNAL(tagMatchEdited(QString, QString, QString)));
        auto *input = r->property("inputItem").value<QQuickItem *>();
        input->forceActiveFocus();
        int token = 0; // a new one for each save, as from SourceController
        connect(r, SIGNAL(tagMatchEdited(QString, QString, QString)), &m_saves, SLOT(start()));
        const auto disconnected = qScopeGuard([&] { r->disconnect(&m_saves); });
        m_saves.row = r;
        const auto answer = [&](int to, bool ok) {
            QMetaObject::invokeMethod(r, "tagMatchSaved", Q_ARG(QVariant, to), Q_ARG(QVariant, ok));
        };
        const auto saved = [&](bool ok) { answer(m_saves.last, ok); };
        const auto type = [&](const QByteArray &text) {
            for (char ch : text)
                QTest::keyClick(r->window(), ch);
        };
        const auto show = [&] {
            away(r);
            hover(r, 1);
            return QTest::qWaitFor([&] { return cardOpen(r); });
        };
        // The booru searched as typed goes by the rows: the default may be another by now.
        r->setProperty("defaultBooru", "safebooru.org");
        QVERIFY(show());
        click(cardRows(r).at(0));
        QVERIFY(!cardField(r));
        click(cardRows(r).at(1));
        QVERIFY(cardField(r) && cardField(r)->hasActiveFocus());
        QCOMPARE(cardField(r)->property("text").toString(), QString("cat_(animal)"));

        const QVariant before = r->property("tagMatches");
        // It stays without the pointer, and the feed's news leave the typed text alone.
        away(r);
        type("kitty");
        r->setProperty("tagMatches",
                       QVariantMap{{"cat", QVariantList{match("safebooru.org", "Safebooru", "other",
                                                              "translated")}}});
        QTest::qWait(400);
        QVERIFY(cardOpen(r));
        QCOMPARE(cardField(r)->property("text").toString(), QString("kitty"));
        QCOMPARE(input->property("text").toString(), QString("cat -dog"));

        // Refused: the field stays as it is. Stored: the card is done.
        QTest::keyClick(r->window(), Qt::Key_Return);
        QTest::keyClick(r->window(), Qt::Key_Return); // the answer is still to come
        QCOMPARE(edited.size(), 1);
        QCOMPARE(edited.takeFirst(), (QVariantList{"safebooru.org", "cat", "kitty"}));
        saved(false);
        QVERIFY(cardField(r) && cardField(r)->hasActiveFocus());
        QCOMPARE(cardField(r)->property("text").toString(), QString("kitty"));
        type("2");
        QTest::keyClick(r->window(), Qt::Key_Return);
        QCOMPARE(edited.size(), 1);
        QCOMPARE(edited.takeFirst().at(2).toString(), QString("kitty2"));
        saved(true);
        QTRY_VERIFY(cardClosed(r));
        QTRY_VERIFY(input->hasActiveFocus());

        // Escape cancels; the rows are the current ones again.
        QVERIFY(show());
        QCOMPARE(cardRows(r).size(), 1);
        click(cardRows(r).first());
        type("x");
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QTRY_VERIFY(cardClosed(r));
        QTRY_VERIFY(input->hasActiveFocus());
        // So does a click outside.
        QVERIFY(show());
        QVERIFY(!cardField(r));
        click(cardRows(r).first());
        QVERIFY(cardField(r));
        QTest::mouseClick(r->window(), Qt::LeftButton, {}, {700, 350});
        QTRY_VERIFY(cardClosed(r));
        QCOMPARE(edited.size(), 0);
        // An empty field removes the correction.
        QVERIFY(show());
        click(cardRows(r).first());
        QTest::keyClick(r->window(), Qt::Key_Backspace);
        QTest::keyClick(r->window(), Qt::Key_Return);
        QCOMPARE(edited.size(), 1);
        QCOMPARE(edited.takeFirst(), (QVariantList{"safebooru.org", "cat", ""}));
        saved(true);
        QTRY_VERIFY(cardClosed(r));

        // Enter on the text as it was: nothing to store or remove.
        r->setProperty("tagMatches", before);
        for (int index : {1, 3}) { // translated, not answered yet
            QVERIFY(show());
            click(cardRows(r).at(index));
            QVERIFY(cardField(r));
            QTest::keyClick(r->window(), Qt::Key_Return);
            QTRY_VERIFY(cardClosed(r));
            QCOMPARE(edited.size(), 0);
        }

        // The answer to an edit given up doesn't end the next one.
        QVERIFY(show());
        click(cardRows(r).at(1));
        type("one");
        QTest::keyClick(r->window(), Qt::Key_Return);
        token = m_saves.last;
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QVERIFY(show());
        click(cardRows(r).at(3));
        type("two");
        QTest::keyClick(r->window(), Qt::Key_Return);
        QCOMPARE(edited.size(), 2);
        answer(token, true);
        QVERIFY(cardField(r));
        QVERIFY(cardOf(r)->property("saving").toBool());
        QCOMPARE(cardField(r)->property("text").toString(), QString("two"));
        saved(true);
        QTRY_VERIFY(cardClosed(r));
    }

    // The press that ends an edit does nothing else, as with the other popovers.
    void pressOutsideOnlyEndsTheEdit()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        QQuickItem *r = matchedRow("cat");
        QSignalSpy edited(r, SIGNAL(tagMatchEdited(QString, QString, QString)));
        QQuickItem *button = booruItem(r);
        hover(r, 1);
        QTRY_VERIFY(cardOpen(r));
        click(cardRows(r).at(1));
        QVERIFY(cardField(r) && cardField(r)->hasActiveFocus());
        QTest::keyClick(r->window(), 'x');
        click(button);
        QTRY_VERIFY(cardClosed(r));
        QVERIFY(!menuOf(r)->property("visible").toBool());
        click(button);
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QTRY_VERIFY(!menuOf(r)->property("visible").toBool());
        QCOMPARE(edited.size(), 0);
        // A card nobody edits is in nobody's way.
        away(r);
        hover(r, 1);
        QTRY_VERIFY(cardOpen(r));
        click(button);
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
        QTRY_VERIFY(cardClosed(r));
    }

    // Typing before the tag moves it, but the pointer is still on the same one.
    void typingBeforeTheTagKeepsTheCardAway()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        QQuickItem *r = matchedRow("bird cat");
        auto *input = r->property("inputItem").value<QQuickItem *>();
        input->forceActiveFocus();
        hover(r, 6);
        QTRY_VERIFY(cardOpen(r));
        input->setProperty("cursorPosition", 0);
        QTest::keyClick(r->window(), 'i');
        QCOMPARE(input->property("text").toString(), QString("ibird cat"));
        QVERIFY(cardClosed(r));
        hover(r, 7);
        QTest::qWait(600);
        QVERIFY(cardClosed(r));
        away(r);
        hover(r, 7);
        QTRY_VERIFY(cardOpen(r));
    }

    void letterTileWithoutIcon()
    {
        auto *tile = qobject_cast<QQuickItem *>(make("BooruIcon { name: 'tbib' }"));
        QVERIFY(tile);
        QCOMPARE(tile->width(), 16.0);
        QQuickItem *letter = tile->findChild<QQuickItem *>("booruLetter");
        QVERIFY(letter && letter->isVisible());
        QCOMPARE(letter->property("text").toString(), QString("T"));
        QVERIFY(!tile->findChild<QQuickItem *>("booruImage")->isVisible());

        setIcon("gelbooru", png());
        auto *withIcon = qobject_cast<QQuickItem *>(
            make("BooruIcon { size: 20; name: 'tbib'; icon: 'image://booru/gelbooru?r=1' }"));
        QCOMPARE(withIcon->width(), 20.0);
        QTRY_VERIFY(withIcon->findChild<QQuickItem *>("booruImage")->isVisible());
        QVERIFY(!withIcon->findChild<QQuickItem *>("booruLetter")->isVisible());
        // An id without an icon keeps the letter.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(": No icon"));
        auto *none = qobject_cast<QQuickItem *>(
            make("BooruIcon { name: 'tbib'; icon: 'image://booru/tbib.org?r=1' }"));
        QTRY_COMPARE(none->findChild<QQuickItem *>("booruImage")->property("status").toInt(), 3); // Image.Error
        QVERIFY(none->findChild<QQuickItem *>("booruLetter")->isVisible());
    }

    void qmlFetchesNothingButBooruIcons()
    {
        // The engine's network guard: QML loads nothing on its own; the booru icons come from
        // the image provider.
        setIcon("gelbooru", png());
        const QByteArray dataPng = "data:image/png;base64," + png().toBase64();
        // Each refusal is logged.
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("^data:text/plain.*Access denied"));
        for (int i = 0; i < 3; ++i)
            QTest::ignoreMessage(QtWarningMsg,
                                 QRegularExpression("Network access from QML is disabled"));
        QObject *root = make("Item {\n"
                             "property var xhr: ({})\n"
                             "Image { objectName: 'https'; source: 'https://example.com/a.png' }\n"
                             "Image { objectName: 'http'; source: 'http://example.com/a.png' }\n"
                             "Image { objectName: 'dataPng'; source: '" + dataPng + "' }\n"
                             "Image { objectName: 'booru'; source: 'image://booru/gelbooru?r=2' }\n"
                             "Loader { objectName: 'component'; source: "
                             "'data:text/plain,import QtQuick; Item {}' }\n"
                             "function get(url) {\n"
                             "  const x = new XMLHttpRequest();\n"
                             "  x.onreadystatechange = function () {\n"
                             "    if (x.readyState === XMLHttpRequest.DONE) {\n"
                             "      const next = Object.assign({}, xhr);\n"
                             "      next[url] = x.status + ':' + x.responseText; xhr = next; } };\n"
                             "  x.open('GET', url); x.send(); }\n"
                             "}");
        const auto status = [root](const char *name) {
            return root->findChild<QObject *>(name)->property("status").toInt();
        };
        enum { Null, Ready, Loading, Error };
        QTRY_COMPARE(status("booru"), int(Ready));
        for (const char *name : {"https", "http", "dataPng"})
            QTRY_COMPARE_WITH_TIMEOUT(status(name), int(Error), 2000);
        QTRY_VERIFY(status("component") != int(Loading));
        QCOMPARE(status("component"), int(Error));
        QVERIFY(!root->findChild<QObject *>("component")->property("item").value<QObject *>());
        for (const char *url : {"data:text/plain,hello", "https://example.com/"}) {
            QVERIFY(QMetaObject::invokeMethod(root, "get", Q_ARG(QVariant, QString(url))));
            QTRY_VERIFY(root->property("xhr").toMap().contains(url));
            QVERIFY2(!root->property("xhr").toMap().value(url).toString().contains("hello"), url);
            QVERIFY2(!root->property("xhr").toMap().value(url).toString().startsWith("200"), url);
        }
    }

    // ---- Settings' Boorus section ----

    void settingsListsGelbooru()
    {
        QTest::failOnWarning(QRegularExpression("BoorusSection|qrc:/qt/qml/Panbooru"));
        QObject *root = make("Window { width: 800; height: 900; visible: true\n"
                             "BoorusSection { objectName: 'section'; width: 760 } }");
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *section = root->findChild<QQuickItem *>("section");
        QVERIFY(section);
        QStringList shown;
        QQuickItem *gelbooruSwitch = nullptr;
        collect(section, [&](QQuickItem *i) {
            if (!i->isVisible())
                return;
            if (i->inherits("QQuickText"))
                shown << i->property("text").toString();
            if (i->inherits("QQuickSwitch"))
                gelbooruSwitch = i;
        });
        // Gelbooru, the default: "Default", its switch locked on, its credentials open, no Remove.
        QVERIFY(shown.contains("Gelbooru"));
        QVERIFY(shown.contains("Default"));
        QVERIFY(!shown.contains("Make default"));
        QVERIFY(!shown.contains("Remove"));
        QVERIFY(shown.contains("User ID"));
        QVERIFY(shown.contains("Import favorites"));
        QVERIFY(gelbooruSwitch);
        QVERIFY(gelbooruSwitch->property("checked").toBool());
        QVERIFY(!gelbooruSwitch->isEnabled());
        // The add form: the address alone, no key fields yet.
        QVERIFY(shown.contains("Add booru"));
        QCOMPARE(shown.count(kKeyHint), 1);
    }

    void settingsPageFindsTheSection()
    {
        QTest::failOnWarning(QRegularExpression("SettingsPage|BoorusSection|qrc:/qt/qml/Panbooru"));
        QObject *root = make("Window { width: 1200; height: 900; visible: true\n"
                             "SettingsPage { objectName: 'page'; anchors.fill: parent } }");
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *page = root->findChild<QQuickItem *>("page");
        QVERIFY(page);
        const QVariantList sections = page->property("sections").toList();
        // The last but Image lookup.
        const QVariantMap section = sections.at(sections.size() - 2).toMap();
        QCOMPARE(section.value("id").toString(), QString("boorus"));
        QCOMPARE(section.value("label").toString(), QString("Boorus"));
        // The old keywords still find it; an unrelated word doesn't.
        const auto shown = [page](const QString &query) {
            page->setProperty("query", query);
            QVariant out;
            QMetaObject::invokeMethod(page, "sectionShown", Q_RETURN_ARG(QVariant, out),
                                      Q_ARG(QVariant, QString("boorus")));
            return out.toBool();
        };
        QVERIFY(shown("gelbooru"));
        QVERIFY(shown("credentials"));
        QVERIFY(shown("api key"));
        QVERIFY(shown("Boorus"));
        QVERIFY(!shown("thumbnail"));
        page->setProperty("query", QString());
    }

    void addFormShowsTheFailureAndTheKeyFields()
    {
        QObject *root = make("Window { width: 800; height: 900; visible: true\n"
                             "BoorusSection { objectName: 'section'; width: 760 } }");
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *section = root->findChild<QQuickItem *>("section");
        QQuickItem *address = nullptr;
        collect(section, [&](QQuickItem *i) {
            if (i->property("placeholderText").toString() == QLatin1String("Booru address"))
                address = i;
        });
        QVERIFY(address);
        const auto visibleTexts = [section] {
            QStringList out;
            collect(section, [&](QQuickItem *i) {
                if (i->isVisible() && i->inherits("QQuickText"))
                    out << i->property("text").toString();
            });
            return out;
        };
        // A private address is refused at once: one line under the field, cleared by an edit.
        address->forceActiveFocus();
        for (char ch : QByteArray("192.168.0.1"))
            QTest::keyClick(window, ch);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!section->property("addError").toString().isEmpty());
        QVERIFY(visibleTexts().contains(section->property("addError").toString()));
        QTest::keyClick(window, Qt::Key_Backspace);
        QCOMPARE(section->property("addError").toString(), QString());

        // The site asked for a key: the key fields appear, and go with another address.
        auto *controller = m_engine->singletonInstance<BoorusController *>("Panbooru",
                                                                          "BoorusController");
        QVERIFY(controller);
        emit controller->keyRequired();
        QCOMPARE(visibleTexts().count(kKeyHint), 2);
        QTest::keyClick(window, Qt::Key_X);
        QCOMPARE(visibleTexts().count(kKeyHint), 1);
        // Added: the form clears.
        emit controller->keyRequired();
        emit controller->added("rule34.xxx");
        QCOMPARE(address->property("text").toString(), QString());
        QCOMPARE(visibleTexts().count(kKeyHint), 1);
    }

    void removeAsksFirst()
    {
        QTest::failOnWarning(QRegularExpression("BoorusSection|qrc:/qt/qml/Panbooru"));
        waitForBoorus(*m_backend);
        panbooru::core::BooruProfile tbib;
        for (const auto &p : panbooru::core::knownBoorus())
            if (p.id == QLatin1String("tbib.org"))
                tbib = p;
        const auto added = runOn(*m_backend, &panbooru::backend::BooruRegistry::add, tbib,
                                 QByteArray());
        QVERIFY2(added.ok, qPrintable(added.message));
        QObject *root = make("Window { width: 800; height: 1200; visible: true\n"
                             "BoorusSection { objectName: 'section'; width: 760 } }");
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *section = root->findChild<QQuickItem *>("section");
        QList<QQuickItem *> disclosures;
        collect(section, [&](QQuickItem *i) {
            if (i->objectName() == QLatin1String("booruDisclosure"))
                disclosures << i;
        });
        QCOMPARE(disclosures.size(), 2);
        // TBIB: "Make default", an enabled switch; its disclosure holds Remove (no key fields).
        QQuickItem *open = disclosures[1];
        QTest::mouseClick(window, Qt::LeftButton, {},
                          open->mapToScene({open->width() / 2, open->height() / 2}).toPoint());
        QQuickItem *remove = nullptr;
        QStringList shown;
        collect(section, [&](QQuickItem *i) {
            if (!i->isVisible())
                return;
            if (i->inherits("QQuickText"))
                shown << i->property("text").toString();
            if (i->inherits("QQuickAbstractButton") &&
                i->property("text").toString() == QLatin1String("Remove"))
                remove = i;
        });
        QVERIFY(shown.contains("Make default"));
        QCOMPARE(shown.count(kKeyHint), 1); // Gelbooru's alone
        QVERIFY(remove);
        QTest::mouseClick(window, Qt::LeftButton, {},
                          remove->mapToScene({remove->width() / 2, remove->height() / 2}).toPoint());
        QObject *dialog = nullptr;
        for (QObject *o : section->findChildren<QObject *>())
            if (o->inherits("QQuickPopup") && o->property("title").isValid())
                dialog = o;
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("visible").toBool());
        QCOMPARE(dialog->property("title").toString(), QString("Remove TBIB?"));
        QCOMPARE(dialog->property("message").toString(),
                 QString("Saved posts stay in your library."));
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));

        // While a booru is being added, the rows' actions wait.
        FakeHttpServer hanging([](const FakeRequest &) {
            FakeResponse r;
            r.hang = true;
            return r;
        });
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("test host override active"));
        qobject_cast<panbooru::backend::GelbooruFetcher *>(m_backend->fetcher())
            ->setTestHostOverride("xbooru.com", QUrl(hanging.baseUrl()));
        auto *controller = m_engine->singletonInstance<BoorusController *>("Panbooru",
                                                                          "BoorusController");
        // Make default, Remove and both switches (Gelbooru's is the default's: always off).
        const auto actions = [section] {
            QList<QQuickItem *> out;
            collect(section, [&](QQuickItem *i) {
                if (!i->isVisible())
                    return;
                const QString text = i->property("text").toString();
                if (i->inherits("QQuickSwitch") ||
                    (i->inherits("QQuickAbstractButton") &&
                     (text == QLatin1String("Make default") || text == QLatin1String("Remove"))))
                    out << i;
            });
            return out;
        };
        int enabledBefore = 0;
        for (QQuickItem *i : actions())
            enabledBefore += i->isEnabled();
        QCOMPARE(actions().size(), 4);
        controller->add("xbooru.com", {}, {});
        QVERIFY(controller->busy());
        for (QQuickItem *i : actions())
            QVERIFY2(!i->isEnabled(), qPrintable(i->property("text").toString()));
        m_backend->service<panbooru::backend::BooruSetup>()->stop();
        QTRY_VERIFY(!controller->busy());
        int enabled = 0;
        for (QQuickItem *i : actions())
            enabled += i->isEnabled();
        QCOMPARE(enabled, enabledBefore);
        QVERIFY(enabledBefore >= 3);
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::remove,
                      QString("tbib.org"))
                    .ok);
    }

    // G16: switching one booru off must not empty the key being typed for another.
    void typedKeySurvivesAnotherBoorusChange()
    {
        QQuickItem *section = boorusSectionWithTbib();
        const auto tidy = qScopeGuard([this] { removeTbib(); });
        QCOMPARE(fields(section, "API key").size(), 1); // Gelbooru's
        QQuickItem *key = fields(section, "API key").first();
        key->forceActiveFocus();
        for (char ch : QByteArray("half"))
            QTest::keyClick(section->window(), ch);
        QCOMPARE(key->property("text").toString(), QString("half"));
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::setEnabled,
                      QString("tbib.org"), false).ok);
        QCOMPARE(fields(section, "API key").size(), 1);
        QCOMPARE(fields(section, "API key").first()->property("text").toString(), QString("half"));
    }

    // G16: a booru's open details stay open when it is switched off.
    void openDetailsSurviveABooruChange()
    {
        QQuickItem *section = boorusSectionWithTbib();
        const auto tidy = qScopeGuard([this] { removeTbib(); });
        const auto disclosures = shown(section, "booruDisclosure");
        QCOMPARE(disclosures.size(), 2);
        QVERIFY(!shownTexts(section).contains("Remove"));
        click(disclosures.at(1));
        QTRY_VERIFY(shownTexts(section).contains("Remove"));
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::setEnabled,
                      QString("tbib.org"), false).ok);
        QVERIFY(shownTexts(section).contains("Remove"));
    }

    // G17: the line the site shows, pasted into the add form's User ID, fills both fields as it
    // does for a booru's stored key, so the API key does not stand there readable.
    void pastedCredentialLineFillsTheAddFormsFields()
    {
        QObject *root = make("Window { width: 800; height: 1200; visible: true\n"
                             "BoorusSection { objectName: 'section'; width: 760 } }");
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *section = root->findChild<QQuickItem *>("section");
        auto *controller = m_engine->singletonInstance<BoorusController *>("Panbooru",
                                                                          "BoorusController");
        emit controller->keyRequired();
        QCOMPARE(fields(section, "API key").size(), 2); // Gelbooru's, then the add form's
        QQuickItem *user = fields(section, "User ID").last();
        QQuickItem *key = fields(section, "API key").last();
        user->forceActiveFocus();
        QGuiApplication::clipboard()->setText("&api_key=KEY1&user_id=42");
        QTest::keySequence(window, QKeySequence::Paste);
        QTRY_VERIFY(!user->property("text").toString().isEmpty());
        QCOMPARE(user->property("text").toString(), QString("42"));
        QCOMPARE(key->property("text").toString(), QString("KEY1"));
    }

    // G17: the paste only fills the add form; adding the booru takes a press of Add.
    void pastedCredentialLineDoesNotStartTheAdd()
    {
        QObject *root = make("Window { width: 800; height: 1200; visible: true\n"
                             "BoorusSection { objectName: 'section'; width: 760 } }");
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)));
        auto *section = root->findChild<QQuickItem *>("section");
        auto *controller = m_engine->singletonInstance<BoorusController *>("Panbooru",
                                                                          "BoorusController");
        fields(section, "Booru address").first()->setProperty("text", "localhost");
        emit controller->keyRequired();
        QSignalSpy busy(controller, &BoorusController::busyChanged);
        fields(section, "User ID").last()->setProperty("text", "&api_key=KEY1&user_id=42");
        QCOMPARE(fields(section, "User ID").last()->property("text").toString(), QString("42"));
        QTest::qWait(50);
        QCOMPARE(busy.size(), 0);
        // Half of the line fills nothing and is said so.
        fields(section, "User ID").last()->setProperty("text", "&api_key=KEY2");
        QVERIFY(shownTexts(section).join('\n').contains("Paste the whole"));
        QCOMPARE(fields(section, "API key").last()->property("text").toString(), QString("KEY1"));
    }

    // G24: a switched-off booru can't check a key, so its fields wait, with what was typed.
    void keyFieldsOfASwitchedOffBooruWait()
    {
        waitForBoorus(*m_backend);
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::add, known("rule34.xxx"),
                      QByteArray()).ok);
        const auto tidy = qScopeGuard([this] {
            m_made.clear();
            runOn(*m_backend, &panbooru::backend::BooruRegistry::remove, QString("rule34.xxx"));
        });
        QObject *root = make("Window { width: 800; height: 1200; visible: true\n"
                             "BoorusSection { objectName: 'section'; width: 760 } }");
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)));
        auto *section = root->findChild<QQuickItem *>("section");
        click(shown(section, "booruDisclosure").at(1));
        QTRY_COMPARE(fields(section, "API key").size(), 2);
        QQuickItem *key = fields(section, "API key").last();
        key->setProperty("text", "half");
        QVERIFY(key->isEnabled());
        const auto setEnabled = [this](bool on) {
            return runOn(*m_backend, &panbooru::backend::BooruRegistry::setEnabled,
                         QString("rule34.xxx"), on).ok;
        };
        QVERIFY(setEnabled(false));
        QVERIFY(!key->isEnabled());
        QVERIFY(fields(section, "API key").first()->isEnabled()); // Gelbooru's
        QVERIFY(setEnabled(true));
        QVERIFY(key->isEnabled());
        QCOMPARE(key->property("text").toString(), QString("half"));
    }

    // G163: Gelbooru switched off is not asked for its favorites, so the import waits too.
    void favoritesImportFollowsGelboorusSwitch()
    {
        waitForBoorus(*m_backend);
        const auto keys = panbooru::backend::secretKeys("gelbooru");
        m_backend->secrets().set(keys.userId, "42");
        m_backend->secrets().set(keys.apiKey, "KEY");
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::add, known("safebooru.org"),
                      QByteArray()).ok);
        const auto enable = [this](bool on) {
            return runOn(*m_backend, &panbooru::backend::BooruRegistry::setEnabled, QString("gelbooru"), on).ok;
        };
        const auto setDefault = [this](const QString &id) {
            return runOn(*m_backend, &panbooru::backend::BooruRegistry::setDefault, id).ok;
        };
        const auto tidy = qScopeGuard([&] {
            m_made.clear();
            enable(true);
            setDefault("gelbooru");
            runOn(*m_backend, &panbooru::backend::BooruRegistry::remove, QString("safebooru.org"));
            m_backend->secrets().remove(keys.userId);
            m_backend->secrets().remove(keys.apiKey);
        });
        QVERIFY(setDefault("safebooru.org")); // the default can't be switched off
        QObject *root = make("Window { width: 800; height: 1200; visible: true\n"
                             "BoorusSection { objectName: 'section'; width: 760 } }");
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)));
        auto *section = root->findChild<QQuickItem *>("section");
        // Below the key's, whose placeholder says that one is stored.
        QCOMPARE(fields(section, "User ID").size(), 1);
        QQuickItem *account = fields(section, "User ID").first();
        QTRY_VERIFY(account->isEnabled());
        account->setProperty("text", "42");
        const auto button = [section] {
            QQuickItem *hit = nullptr;
            collect(section, [&](QQuickItem *i) {
                if (i->inherits("QQuickAbstractButton") && i->property("text").toString() == "Import")
                    hit = i;
            });
            return hit;
        };
        QVERIFY(button());
        QVERIFY(button()->isEnabled());
        QVERIFY(enable(false));
        QTRY_VERIFY(!button()->isEnabled());
        QVERIFY(!account->isEnabled());
        QVERIFY(enable(true));
        QTRY_VERIFY(button()->isEnabled());
        QVERIFY(account->isEnabled());
        QCOMPARE(account->property("text").toString(), QString("42"));
    }

    // G16: rows are added and removed by booru, so a removal leaves the others as they are.
    void removedBooruLeavesOtherRowsAlone()
    {
        QQuickItem *section = boorusSectionWithTbib();
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::add, known("xbooru.com"),
                      QByteArray()).ok);
        const auto tidy = qScopeGuard([this] {
            m_made.clear();
            runOn(*m_backend, &panbooru::backend::BooruRegistry::remove, QString("xbooru.com"));
        });
        QTRY_COMPARE(shown(section, "booruDisclosure").size(), 3);
        click(shown(section, "booruDisclosure").at(2));
        QTRY_VERIFY(shownTexts(section).contains("Remove"));
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::remove,
                      QString("tbib.org")).ok);
        QTRY_COMPARE(shown(section, "booruDisclosure").size(), 2);
        QVERIFY(shownTexts(section).contains("Remove"));
        QVERIFY(shownTexts(section).contains(known("xbooru.com").name));
    }

    // ---- the copy a tile acts on ----

    void tilesShowTheirBoorus()
    {
        waitForBoorus(*m_backend);
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::add, known("safebooru.org"),
                      QByteArray()).ok);
        QQuickItem *g = gallery({post("safebooru.org:7", "101"), post("202"),
                                 post("safebooru.org:8")});
        QTRY_VERIFY(tile(g, "safebooru.org:7") && tile(g, "202") && tile(g, "safebooru.org:8"));
        const auto badge = [&](const QString &id) {
            return tile(g, id)->findChild<QQuickItem *>("booruBadge");
        };
        const auto icon = [&](const QString &id) {
            return badge(id)->findChild<QQuickItem *>("booruIcon")->property("name").toString();
        };
        const auto count = [&](const QString &id) {
            QQuickItem *text = badge(id)->findChild<QQuickItem *>("booruCount");
            return text->isVisible() ? text->property("text").toString() : QString();
        };
        const auto names = [&](const QString &id) { return badge(id)->property("names").toString(); };
        // A search on one booru shows none.
        QVERIFY(!badge("202"));

        g->setProperty("showBoorus", true);
        QTRY_VERIFY(badge("202") && badge("202")->isVisible());
        QCOMPARE(icon("202"), QString("Gelbooru"));
        QCOMPARE(count("202"), QString());
        QCOMPARE(icon("safebooru.org:8"), QString("Safebooru"));
        // The acted copy's icon and how many other boorus have the post; an unknown one by its id.
        QCOMPARE(icon("safebooru.org:7"), QString("Gelbooru"));
        QCOMPARE(count("safebooru.org:7"), QString("+2"));
        QCOMPARE(names("safebooru.org:7"), QString("Gelbooru, Safebooru, tbib.org"));

        // Right of the selection badge.
        const auto left = [&] { return badge("202")->mapToItem(tile(g, "202"), {0, 0}).x(); };
        QCOMPARE(left(), 8.0);
        tile(g, "202")->setProperty("selected", true);
        QCOMPARE(left(), 36.0);

        g->setProperty("showBoorus", false);
        QTRY_VERIFY(!badge("202"));
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::remove,
                      QString("safebooru.org")).ok);
    }

    void galleryActsOnTheBetterCopy()
    {
        QQuickItem *g = gallery({post("safebooru.org:7", "101"), post("202")});
        QTRY_VERIFY(tile(g, "safebooru.org:7") && tile(g, "202"));
        const auto heart = [&](const QString &id) {
            return tile(g, id)->property("favorite").toBool();
        };
        const auto call = [&](const char *method, const QVariant &arg) {
            QVariant out;
            QMetaObject::invokeMethod(g, method, Q_RETURN_ARG(QVariant, out),
                                      Q_ARG(QVariant, arg));
            return out;
        };
        const QVariantMap better = rowPost(g, 0);

        // The heart saves the acted copy, marks the tile and takes it off again.
        QCOMPARE(favoriteDeltas(1, [&] { call("toggleFavorite", better); }), QStringList{"+101"});
        QTRY_VERIFY(heart("safebooru.org:7"));
        QVERIFY(!heart("202"));
        QCOMPARE(favoriteDeltas(1, [&] { call("toggleFavorite", better); }), QStringList{"-101"});
        QTRY_VERIFY(!heart("safebooru.org:7"));

        // Saved elsewhere: the mark follows the acted copy's key.
        const QJsonObject body{{"remoteId", "101"}, {"tags", QJsonArray{"cat"}}, {"width", 400},
                               {"height", 300},
                               {"mediaRef", better.value("mediaRef").toString()}};
        const auto saved = runOn(*m_backend, &panbooru::backend::library::ItemService::addFavorite,
                                 body);
        QVERIFY2(saved.ok, qPrintable(saved.message));
        QTRY_VERIFY(heart("safebooru.org:7"));
        QVERIFY(runOn(*m_backend, &panbooru::backend::library::ItemService::removeFavorite,
                      saved.data.toObject().value("itemId").toString())
                    .ok);
        QTRY_VERIFY(!heart("safebooru.org:7"));

        // A selection holds the tiles' ids; favorites, albums, drags and exports get the keys.
        auto *selection = singleton<SelectionController>("Selection");
        QVERIFY(selection);
        selection->selectLoaded("view", {"safebooru.org:7", "202"}, {});
        QCOMPARE(g->property("selectedCount").toInt(), 2);
        QCOMPARE(favoriteDeltas(2, [&] { QMetaObject::invokeMethod(g, "bulkFavorite"); }),
                 (QStringList{"+101", "+202"}));
        QTRY_VERIFY(heart("safebooru.org:7") && heart("202"));
        QCOMPARE(favoriteDeltas(2, [&] { QMetaObject::invokeMethod(g, "bulkFavorite"); }),
                 (QStringList{"-101", "-202"}));
        QStringList carried;
        for (const QVariant &p : call("dragPayload", better).toList())
            carried << p.toMap().value("remoteId").toString();
        QCOMPARE(carried, (QStringList{"101", "202"}));
        QCOMPARE(call("shareItems", better).toList().first().toMap().value("name").toString(),
                 QString("101"));
        QVariant keys;
        QMetaObject::invokeMethod(g, "exportIds", Q_RETURN_ARG(QVariant, keys));
        QCOMPARE(keys.toStringList(), (QStringList{"101", "202"}));
        QCOMPARE(selection->selectedIds("view", {"safebooru.org:7", "202"}),
                 (QStringList{"safebooru.org:7", "202"}));
        selection->exit("view");

        // The page link.
        QVERIFY(QMetaObject::invokeMethod(g, "copyLink", Q_ARG(QVariant, better)));
        QCOMPARE(QGuiApplication::clipboard()->text(),
                 QString("https://gelbooru.com/index.php?page=post&s=view&id=101"));
    }

    void developerModeOffersCopyMd5()
    {
        auto *prefs = singleton<Prefs>("Prefs");
        QVERIFY(prefs);
        const auto restore = qScopeGuard([prefs] { prefs->setDeveloperMode(false); });
        prefs->setDeveloperMode(false);
        const QString md5 = "0123456789abcdef0123456789abcdef";
        QVariantMap known = post("202");
        known.insert("md5", md5);
        QQuickItem *g = gallery({known, post("303")});
        const auto offered = [&](int index) {
            QVariant items;
            QMetaObject::invokeMethod(g, "_menuItems", Q_RETURN_ARG(QVariant, items),
                                      Q_ARG(QVariant, rowPost(g, index)));
            for (const QVariant &item : items.toList())
                if (item.toMap().value("id").toString() == "copy-md5")
                    return true;
            return false;
        };
        QVERIFY(!offered(0));
        prefs->setDeveloperMode(true);
        QVERIFY(offered(0));
        QVERIFY(!offered(1)); // its md5 is unknown
        QVERIFY(QMetaObject::invokeMethod(g, "copyMd5", Q_ARG(QVariant, rowPost(g, 0))));
        QCOMPARE(QGuiApplication::clipboard()->text(), md5);

        // The viewer's icon bar.
        QObject *root = make("Window { width: 800; height: 600; visible: true\n"
                             "ViewerChrome { anchors.fill: parent; canCopyMd5: Prefs.developerMode } }");
        const auto button = [&] {
            bool shown = false;
            collect(qobject_cast<QQuickWindow *>(root)->contentItem(), [&](QQuickItem *i) {
                if (i->property("label").toString() == "Copy MD5")
                    shown = i->isVisible();
            });
            return shown;
        };
        QTRY_VERIFY(button());
        prefs->setDeveloperMode(false);
        QTRY_VERIFY(!button());
    }

    void quickAlbumTakesTheBetterCopy()
    {
        const auto made = runOn(*m_backend, &panbooru::backend::AlbumService::createAlbum,
                                QString("Cats"));
        QVERIFY2(made.ok, qPrintable(made.message));
        const QString album = made.data.toObject().value("id").toString();
        auto *selection = singleton<SelectionController>("Selection");
        selection->setQuickTarget("view", album, "Cats");
        QQuickItem *g = gallery({post("safebooru.org:7", "101"), post("202")});
        QTRY_VERIFY(tile(g, "safebooru.org:7"));
        const auto members = [&] {
            const auto r = runOn(*m_backend, &panbooru::backend::AlbumService::albumLookup, album,
                                 QStringList{"101", "safebooru.org:7", "202"});
            return r.data.toObject().value("members").toVariant().toStringList();
        };
        const auto toggle = [&] {
            QMetaObject::invokeMethod(g, "tileAlbum", Q_ARG(QVariant, rowPost(g, 0)),
                                      Q_ARG(QVariant, QVariant()));
        };
        toggle();
        QTRY_VERIFY(tile(g, "safebooru.org:7")->property("inTarget").toBool());
        QVERIFY(!tile(g, "202")->property("inTarget").toBool());
        QCOMPARE(members(), QStringList{"101"});
        toggle();
        QTRY_VERIFY(!tile(g, "safebooru.org:7")->property("inTarget").toBool());
        QCOMPARE(members(), QStringList());
        selection->clearQuickTarget("view");
    }

    // A better copy arrives for a tile on screen: nothing moves, the selection stays, and the
    // tile's marks and actions use the copy from then on.
    void inPlaceUpdateReachesTheTiles()
    {
        QVariantList posts;
        for (int i = 0; i < 60; ++i)
            posts << post(i == 30 ? QString("safebooru.org:7") : QString::number(1000 + i));
        QQuickItem *g = gallery(posts);
        auto *rows = g->property("rows").value<QAbstractItemModel *>();
        QVERIFY(rows);
        QMetaObject::invokeMethod(g, "scrollToIndex", Q_ARG(QVariant, 30));
        QTRY_VERIFY(tile(g, "safebooru.org:7"));
        auto *selection = singleton<SelectionController>("Selection");
        selection->galleryClick("view", "safebooru.org:7", {"safebooru.org:7"}, {{"ctrl", true}});
        QQuickItem *shown = tile(g, "safebooru.org:7");
        QVERIFY(shown->property("selected").toBool());
        const double at = g->property("contentY").toDouble();
        QVERIFY(at > 0);
        const QUrl thumb = shown->property("thumbSource").toUrl();
        const QRectF box(shown->mapToScene({0, 0}), shown->size());
        // The better copy is a favorite already.
        const QVariantMap better = post("safebooru.org:7", "303");
        const auto saved = runOn(*m_backend, &panbooru::backend::library::ItemService::addFavorite,
                                 QJsonObject{{"remoteId", "303"}, {"tags", QJsonArray{"cat"}},
                                             {"width", 400}, {"height", 300},
                                             {"mediaRef", better.value("mediaRef").toString()}});
        QVERIFY2(saved.ok, qPrintable(saved.message));
        QVERIFY(!shown->property("favorite").toBool());

        QSignalSpy reset(rows, &QAbstractItemModel::modelReset);
        posts[30] = better;
        g->setProperty("posts", posts);
        QVERIFY(QMetaObject::invokeMethod(g, "updatePosts",
                                          Q_ARG(QVariant, QVariant(QVariantList{better}))));
        QTRY_VERIFY(shown->property("favorite").toBool());
        QCOMPARE(tile(g, "safebooru.org:7"), shown);
        QCOMPARE(reset.count(), 0);
        QCOMPARE(g->property("contentY").toDouble(), at);
        QCOMPARE(QRectF(shown->mapToScene({0, 0}), shown->size()), box);
        QVERIFY(shown->property("selected").toBool());
        QCOMPARE(shown->property("thumbSource").toUrl(), thumb); // the same file: not loaded again
        QCOMPARE(rowPost(g, 30), better);
        QCOMPARE(g->property("selectedCount").toInt(), 1);
        QCOMPARE(favoriteDeltas(1, [&] { QMetaObject::invokeMethod(g, "bulkFavorite"); }),
                 QStringList{"-303"});
        selection->exit("view");
    }

    // A tile keeps its thumbnail only while it works: a failed one takes the better copy's.
    void failedThumbnailTakesTheBetterCopys()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        const auto old = [](int i) { return post(QString("safebooru.org:%1").arg(i)); };
        const auto better = [](int i) {
            return post(QString("safebooru.org:%1").arg(i), QString::number(i));
        };
        const auto refOf = [](const QVariantMap &p) { return p.value("mediaRef").toString(); };
        const auto update = [](QQuickItem *g, const QVariantMap &p) {
            QVERIFY(QMetaObject::invokeMethod(g, "updatePosts",
                                              Q_ARG(QVariant, QVariant(QVariantList{p}))));
        };
        // 901's fails until its copy comes, 902's fails after it came, 903's copy fails as well,
        // 904's works.
        BlankImages::fail({refOf(old(901)), refOf(old(902)), refOf(old(903)), refOf(better(903))});
        QQuickItem *g = gallery({old(901), old(902), old(903), old(904)});
        QTRY_VERIFY(tile(g, "safebooru.org:904"));
        // Looked up each time: a relayout rebuilds the tiles.
        const auto at = [&](int i) { return tile(g, QString("safebooru.org:%1").arg(i)); };
        const auto broken = [&](int i) { return at(i) && at(i)->property("broken").toBool(); };
        const auto shows = [&](int i, const QVariantMap &p) {
            return at(i) && at(i)->property("thumbReady").toBool() &&
                   at(i)->property("thumbSource").toUrl().toString().contains(refOf(p));
        };
        QVERIFY(!broken(902));
        update(g, better(902)); // the old one has not failed for good yet
        QTRY_VERIFY(shows(902, better(902)));
        QTRY_VERIFY(broken(901));
        QTRY_VERIFY(broken(903));
        QTRY_VERIFY(shows(904, old(904)));

        const qsizetype loads = BlankImages::count(refOf(old(904)));
        for (int i : {901, 903, 904})
            update(g, better(i));
        QTRY_VERIFY(shows(901, better(901)));
        QVERIFY(!broken(901));
        // The copy's fails twice as well: Retry asks for the copy's again, not for the old one.
        QTRY_VERIFY(BlankImages::count(refOf(better(903))) >= 2);
        QTRY_VERIFY(broken(903));
        // The working one is neither swapped nor loaded again.
        QVERIFY(shows(904, old(904)));
        QCOMPARE(BlankImages::count(refOf(old(904))), loads);
        QCOMPARE(BlankImages::count(refOf(better(904))), 0);
        BlankImages::fail({refOf(old(903))});
        auto *retry = at(903)->findChild<QQuickItem *>("retryThumbnail");
        QVERIFY(retry && retry->isVisible());
        QTest::mouseClick(at(903)->window(), Qt::LeftButton, {},
                          retry->mapToScene({retry->width() / 2, retry->height() / 2}).toPoint());
        QTRY_VERIFY(shows(903, better(903)));
        QCOMPARE(BlankImages::count(refOf(old(903))), 0);
    }

    void detailsListTheOtherCopies()
    {
        waitForBoorus(*m_backend);
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::add, known("safebooru.org"),
                      QByteArray()).ok);
        QObject *root = make("Window { width: 400; height: 400; visible: true\n"
                             "DetailsPanel { objectName: 'details'; width: 300 } }");
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *details = root->findChild<QQuickItem *>("details");
        const auto links = [&] {
            QList<QQuickItem *> out;
            collect(details, [&](QQuickItem *i) {
                if (i->objectName() == QLatin1String("postLink") && i->isVisible())
                    out << i;
            });
            return out;
        };
        const auto names = [&] {
            QStringList out;
            for (QQuickItem *i : links())
                out << i->property("text").toString();
            return out;
        };
        const auto click = [&](QQuickItem *i) {
            for (QQuickItem *p = i; p; p = p->parentItem())
                p->ensurePolished(); // the new post's rows are laid out
            QTest::mouseClick(window, Qt::LeftButton, {}, i->mapToScene({4, 4}).toPoint());
        };
        QSignalSpy original(details, SIGNAL(openOriginalPost()));
        QSignalSpy copies(details, SIGNAL(openCopy(QString)));

        // One post, one link, as before.
        details->setProperty("post", post("101"));
        QCOMPARE(names(), QStringList{"Gelbooru"});
        click(links().first());
        QCOMPARE(original.count(), 1);
        // Named after the booru its link opens.
        details->setProperty("post", post("safebooru.org:7"));
        QCOMPARE(names(), QStringList{"Safebooru"});
        details->setProperty("post", post("tbib.org:3"));
        QCOMPARE(names(), QStringList{"tbib.org"});

        // Acting on safebooru.org's copy of a tile first shown from Gelbooru. tbib.org is not
        // set up here: it goes by its id.
        details->setProperty("post", post("101", "safebooru.org:7"));
        QCOMPARE(names(), (QStringList{"Safebooru", "Gelbooru", "tbib.org"}));
        QTRY_VERIFY(links().at(2)->mapToScene({0, 0}).y() > links().at(1)->mapToScene({0, 0}).y());
        click(links().at(0));
        QCOMPARE(original.count(), 2);
        click(links().at(1));
        click(links().at(2));
        QCOMPARE(copies.count(), 2);
        QCOMPARE(copies.at(0).first().toString(), QString("101"));
        QCOMPARE(copies.at(1).first().toString(), QString("tbib.org:3"));
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::remove,
                      QString("safebooru.org")).ok);
    }

    // ---- Explore ----

    void exploreSearchesThePickedBoorus()
    {
        using panbooru::backend::BooruRegistry;
        pinBooru();
        waitForBoorus(*m_backend);
        QVERIFY(runOn(*m_backend, &BooruRegistry::add, known("safebooru.org"), QByteArray()).ok);
        QVERIFY(runOn(*m_backend, &BooruRegistry::add, known("tbib.org"), QByteArray()).ok);
        WorkspaceController *workspace = m_context->workspace();
        workspace->createWorkspace("Test", false);
        QTRY_COMPARE(workspace->phase(), QString("ready"));
        QObject *root = make("Window { width: 1200; height: 900; visible: true\n"
                             "ExplorePage { objectName: 'page'; anchors.fill: parent } }");
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)));
        auto *page = root->findChild<QQuickItem *>("page");
        auto *row = root->findChild<QQuickItem *>("searchRow");
        QVERIFY(page && row);
        QTRY_VERIFY(page->property("ready").toBool());
        const QString viewId = workspace->activeId();
        const auto booru = [workspace] {
            return workspace->activeViewMap().value("booru").toString();
        };
        QCOMPARE(booru(), QString("gelbooru"));

        // Picked in the menu: the view moves and searches the new booru at once.
        QVERIFY(QMetaObject::invokeMethod(row, "booruPicked", Q_ARG(QString, "safebooru.org")));
        QCOMPARE(booru(), QString("safebooru.org"));
        QCOMPARE(workspace->activeId(), viewId);
        QTRY_VERIFY(!m_safebooru.requests().isEmpty());
        QVERIFY(m_safebooru.requests().first().target.startsWith("/index.php?"));

        auto *unavailable = root->findChild<QQuickItem *>("booruUnavailable");
        auto *unsupported = root->findChild<QQuickItem *>("booruUnsupported");
        QVERIFY(unavailable && unsupported);
        QVERIFY(!unavailable->isVisible());
        QVERIFY(!unsupported->isVisible());
        const auto visibleTexts = [](QQuickItem *item) {
            QStringList out;
            collect(item, [&](QQuickItem *i) {
                if (i->isVisible() && i->inherits("QQuickText"))
                    out << i->property("text").toString();
            });
            return out;
        };
        const QVariantMap filters{{"rating", QVariantList{}}, {"media", QVariantList{}},
                                  {"sort", "Newest"}};

        // TBIB has no OR: the title alone, no second line, no button.
        QVERIFY(QMetaObject::invokeMethod(row, "booruPicked", Q_ARG(QString, "tbib.org")));
        // The pick searched TBIB at once. Its request has to be in before TBIB's are counted below.
        QTRY_VERIFY(!m_tbib.requests().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(page, "runSearch", Q_ARG(QVariant, "{cat ~ dog}"),
                                          Q_ARG(QVariant, filters)));
        QTRY_VERIFY(unsupported->isVisible());
        QVERIFY(!unavailable->isVisible());
        QCOMPARE(visibleTexts(unsupported), QStringList{"TBIB can't run this search"});

        // A safe workspace searches Gelbooru only: it says so, with a way back to Gelbooru.
        auto *safeOnly = root->findChild<QQuickItem *>("booruSafeOnly");
        QVERIFY(safeOnly);
        QVERIFY(!safeOnly->isVisible());
        const qsizetype tbibAsked = m_tbib.requests().size();
        m_backend->setSafeMode(true);
        QVERIFY(QMetaObject::invokeMethod(page, "runSearch", Q_ARG(QVariant, "cat"),
                                          Q_ARG(QVariant, filters)));
        QTRY_VERIFY(safeOnly->isVisible());
        QVERIFY(!unavailable->isVisible());
        QCOMPARE(m_tbib.requests().size(), tbibAsked);
        QCOMPARE(visibleTexts(safeOnly),
                 (QStringList{"Safe workspaces search Gelbooru only", "This search is set to TBIB.",
                              "Search Gelbooru"}));
        QQuickItem *toGelbooru = nullptr;
        collect(safeOnly, [&](QQuickItem *i) {
            if (i->inherits("QQuickAbstractButton"))
                toGelbooru = i;
        });
        QVERIFY(toGelbooru);
        const qsizetype gelbooruBefore = m_gelbooru.requests().size();
        QTest::mouseClick(qobject_cast<QQuickWindow *>(root), Qt::LeftButton, {},
                          toGelbooru->mapToScene({toGelbooru->width() / 2, toGelbooru->height() / 2})
                              .toPoint());
        QTRY_COMPARE(booru(), QString("gelbooru"));
        QTRY_VERIFY(!safeOnly->isVisible());
        // Gelbooru was asked after that, so a request to TBIB would be in by now.
        QTRY_VERIFY(m_gelbooru.requests().size() > gelbooruBefore);
        QCOMPARE(m_tbib.requests().size(), tbibAsked);
        m_backend->setSafeMode(false);
        QVERIFY(QMetaObject::invokeMethod(row, "booruPicked", Q_ARG(QString, "tbib.org")));
        QCOMPARE(booru(), QString("tbib.org"));

        // Switched off: not available, with a way to pick another.
        QVERIFY(runOn(*m_backend, &BooruRegistry::setEnabled, QString("tbib.org"), false).ok);
        QVERIFY(QMetaObject::invokeMethod(page, "runSearch", Q_ARG(QVariant, "cat"),
                                          Q_ARG(QVariant, filters)));
        QTRY_VERIFY(unavailable->isVisible());
        QVERIFY(!unsupported->isVisible());
        QCOMPARE(visibleTexts(unavailable),
                 (QStringList{"TBIB isn't available", "Choose a booru"}));
        // The view keeps its booru, shown in the bar; the button opens the menu.
        QCOMPARE(booru(), QString("tbib.org"));
        QVERIFY(shown(booruItem(row), "booruIcon").size() == 1);
        QQuickItem *choose = nullptr;
        collect(unavailable, [&](QQuickItem *i) {
            if (i->inherits("QQuickAbstractButton"))
                choose = i;
        });
        QVERIFY(choose);
        QTest::mouseClick(qobject_cast<QQuickWindow *>(root), Qt::LeftButton, {},
                          choose->mapToScene({choose->width() / 2, choose->height() / 2}).toPoint());
        QTRY_VERIFY(menuOf(row)->property("opened").toBool());
        // Only the usable boorus: TBIB is off.
        QCOMPARE(texts(menuOf(row)), (QStringList{"Multi-Booru", "Gelbooru", "Safebooru"}));
        QMetaObject::invokeMethod(menuOf(row), "close");
        // A removed booru is named by its id.
        QVERIFY(runOn(*m_backend, &BooruRegistry::remove, QString("tbib.org")).ok);
        QTRY_COMPARE(unavailable->property("title").toString(), QString("tbib.org isn't available"));
        QVERIFY(runOn(*m_backend, &BooruRegistry::remove, QString("safebooru.org")).ok);
    }

    // The toggle and the menu on the page: the typed text is searched at once, a booru that can't
    // run it is marked, and only all of them failing is an error.
    void exploreTogglesMultiBooru()
    {
        using panbooru::backend::BooruRegistry;
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        pinBooru();
        waitForBoorus(*m_backend);
        QVERIFY(runOn(*m_backend, &BooruRegistry::add, known("safebooru.org"), QByteArray()).ok);
        QVERIFY(runOn(*m_backend, &BooruRegistry::add, known("tbib.org"), QByteArray()).ok);
        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace("Toggle", false);
        QTRY_VERIFY(workspace->currentId() != before && workspace->phase() == "ready");
        QObject *root = make("Window { width: 1200; height: 900; visible: true\n"
                             "ExplorePage { objectName: 'page'; anchors.fill: parent } }");
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *page = root->findChild<QQuickItem *>("page");
        auto *row = root->findChild<QQuickItem *>("searchRow");
        QTRY_VERIFY(page->property("ready").toBool());
        workspace->setViewBooru(workspace->activeId(), "safebooru.org");
        const auto view = [workspace] { return workspace->activeViewMap(); };
        const auto asked = [](const FakeHttpServer &site, const QByteArray &tags) {
            return std::ranges::any_of(site.requests(), [&](const FakeRequest &r) {
                return r.target.contains("s=post") && r.target.contains(tags);
            });
        };
        const auto type = [&](const QByteArray &text) {
            row->property("inputItem").value<QQuickItem *>()->forceActiveFocus();
            for (char ch : text)
                QTest::keyClick(window, ch);
        };
        QQuickItem *button = booruItem(row);

        // Multi-Booru is switched in the item's menu.
        const auto toggle = [&] {
            click(button);
            if (!QTest::qWaitFor([&] { return menuOf(row)->property("opened").toBool(); }) ||
                !drawn(page))
                return false;
            click(shown(contentOf(menuOf(row)), "multiSwitch").at(0));
            QTest::keyClick(window, Qt::Key_Escape);
            return QTest::qWaitFor([&] { return !menuOf(row)->property("visible").toBool(); });
        };

        // Typed but not searched; the switch searches it on every booru. Suggestions come from the
        // default booru then.
        type("blue_sky");
        QVERIFY(toggle());
        QCOMPARE(view().value("multi").toBool(), true);
        QCOMPARE(view().value("query").toString(), QString("blue_sky"));
        QVERIFY(button->property("changed").toBool());
        QTRY_VERIFY(asked(m_gelbooru, "blue_sky") && asked(m_safebooru, "blue_sky") &&
                    asked(m_tbib, "blue_sky"));
        QTRY_VERIFY(shownTexts(page).contains("No results"));
        QCOMPARE(shown(row, "failedBooru").size(), 0);
        type("x");
        QTRY_VERIFY(std::ranges::any_of(m_gelbooru.requests(), [](const FakeRequest &r) {
            return r.target.contains("name_pattern") && r.target.contains("skyx");
        }));

        // TBIB has no OR: marked, the others go on.
        const QVariantMap filters{{"rating", QVariantList{}}, {"media", QVariantList{}},
                                  {"sort", "Newest"}};
        QVERIFY(QMetaObject::invokeMethod(page, "runSearch", Q_ARG(QVariant, "{cat ~ dog}"),
                                          Q_ARG(QVariant, filters)));
        QTRY_COMPARE(shown(row, "failedBooru").size(), 1);
        QTRY_VERIFY(shownTexts(page).contains("No results"));
        auto *unsupported = root->findChild<QQuickItem *>("booruUnsupported");
        auto *unavailable = root->findChild<QQuickItem *>("booruUnavailable");
        QVERIFY(!unsupported->isVisible() && !unavailable->isVisible());

        // Unticked in the menu: searched without them at once, and the menu stays open.
        click(button);
        QObject *menu = menuOf(row);
        QTRY_VERIFY(menu->property("opened").toBool());
        const qsizetype gelbooruAsked = m_gelbooru.requests().size();
        click(rows(menu).at(1));
        QCOMPARE(view().value("leftOut").toStringList(), QStringList{"safebooru.org"});
        QTRY_VERIFY(m_gelbooru.requests().size() > gelbooruAsked);
        QVERIFY(menu->property("opened").toBool());
        QTest::mouseClick(window, Qt::LeftButton, {},
                          rows(menu).at(0)->mapToScene({40, 10}).toPoint());
        QCOMPARE(view().value("leftOut").toStringList(),
                 (QStringList{"safebooru.org", "gelbooru"}));
        // TBIB alone is left and failed: the normal error state, no panel about the view's booru.
        QTRY_VERIFY(shownTexts(page).contains("Retry"));
        QVERIFY(!unsupported->isVisible() && !unavailable->isVisible());
        QVERIFY(!shownTexts(page).contains("No results"));
        // The last one can't be unticked.
        QTest::mouseClick(window, Qt::LeftButton, {},
                          rows(menu).at(2)->mapToScene({40, 10}).toPoint());
        QCOMPARE(view().value("leftOut").toStringList().size(), 2);
        click(rows(menu).at(0));
        QCOMPARE(view().value("leftOut").toStringList(), QStringList{"safebooru.org"});
        QTRY_VERIFY(shownTexts(page).contains("No results"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!menu->property("visible").toBool());

        // No whole-search action starts from here.
        QQuickItem *g = nullptr;
        collect(page, [&](QQuickItem *i) {
            if (QByteArray(i->metaObject()->className()).startsWith("Gallery_QMLTYPE"))
                g = i;
        });
        QVERIFY(g);
        auto *selection = singleton<SelectionController>("Selection");
        QMetaObject::invokeMethod(g, "toggleSelectAll");
        QVERIFY(selection->selectionQuery(workspace->activeId()).isNull());
        QVERIFY(!selection->snapshot(workspace->activeId()).value("allQuery").toBool());
        selection->exit(workspace->activeId());

        // Off again: the view's own booru alone, with its whole-search actions.
        QVERIFY(toggle());
        QCOMPARE(view().value("multi").toBool(), false);
        QCOMPARE(view().value("booru").toString(), QString("safebooru.org"));
        QVERIFY(shown(booruItem(row), "booruIcon").size() == 1);
        QMetaObject::invokeMethod(g, "toggleSelectAll");
        QVERIFY(!selection->selectionQuery(workspace->activeId()).isNull());
        // Toggled with dates that can't be searched: the whole selection goes all the same. (By the
        // menu's signal: the selection controls are in the bar's place.)
        row->setProperty("draftFrom", "2026-02-01");
        row->setProperty("draftTo", "2026-01-01");
        QVERIFY(QMetaObject::invokeMethod(row, "multiToggled", Q_ARG(bool, true)));
        QCOMPARE(view().value("multi").toBool(), true);
        QVERIFY(selection->selectionQuery(workspace->activeId()).isNull());
        QMetaObject::invokeMethod(g, "toggleSelectAll");
        QVERIFY(selection->selectionQuery(workspace->activeId()).isNull());
        selection->exit(workspace->activeId());

        // A safe workspace has no layers icon.
        m_backend->setSafeMode(true);
        QTRY_VERIFY(!button->isVisible());
        QCOMPARE(shown(row, "failedBooru").size(), 0);
        m_backend->setSafeMode(false);
        QTRY_VERIFY(button->isVisible());

        m_made.clear();
        QVERIFY(runOn(*m_backend, &BooruRegistry::remove, QString("tbib.org")).ok);
        QVERIFY(runOn(*m_backend, &BooruRegistry::remove, QString("safebooru.org")).ok);
    }

    // The view leaves Gelbooru out and its other booru goes: it says so, and both ways out search
    // at once.
    void exploreWithoutAnyBooruLeft()
    {
        using panbooru::backend::BooruRegistry;
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        pinBooru();
        waitForBoorus(*m_backend);
        QVERIFY(runOn(*m_backend, &BooruRegistry::add, known("tbib.org"), QByteArray()).ok);
        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace("None left", false);
        QTRY_VERIFY(workspace->currentId() != before && workspace->phase() == "ready");
        const QString viewId = workspace->activeId();
        workspace->setViewMulti(viewId, true);
        workspace->setViewLeftOut(viewId, {"gelbooru"});
        QObject *root = make("Window { width: 1200; height: 900; visible: true\n"
                             "ExplorePage { objectName: 'page'; anchors.fill: parent } }");
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *page = root->findChild<QQuickItem *>("page");
        auto *row = root->findChild<QQuickItem *>("searchRow");
        QTRY_VERIFY(page->property("ready").toBool());
        const auto search = [&] {
            return QMetaObject::invokeMethod(
                page, "runSearch", Q_ARG(QVariant, "walrus"),
                Q_ARG(QVariant, (QVariantMap{{"rating", QVariantList{}}, {"media", QVariantList{}},
                                             {"sort", "Newest"}})));
        };
        const auto asked = [this] {
            return std::ranges::count_if(m_gelbooru.requests(), [](const FakeRequest &r) {
                return r.target.contains("s=post") && r.target.contains("walrus");
            });
        };
        auto *none = root->findChild<QQuickItem *>("noBooruLeft");
        QVERIFY(none);
        QVERIFY(search());
        QTRY_VERIFY(shownTexts(page).contains("No results"));
        QVERIFY(!none->isVisible());

        QVERIFY(runOn(*m_backend, &BooruRegistry::setEnabled, QString("tbib.org"), false).ok);
        QTRY_VERIFY(none->isVisible());
        QVERIFY(search());
        QTRY_VERIFY(none->isVisible());
        QCOMPARE(shownTexts(none), (QStringList{"No booru left to search", "Choose a booru"}));
        QVERIFY(!shownTexts(page).contains("Retry") && !shownTexts(page).contains("No results"));
        QCOMPARE(asked(), 0);
        QQuickItem *button = booruItem(row);
        QVERIFY(button->isVisible());
        const auto choose = [&] {
            if (!drawn(page))
                return false;
            collect(none, [&](QQuickItem *i) {
                if (i->inherits("QQuickAbstractButton"))
                    click(i);
            });
            return QTest::qWaitFor([&] { return menuOf(row)->property("opened").toBool(); }) &&
                   drawn(page);
        };
        QVERIFY(choose());
        QCOMPARE(texts(menuOf(row)), (QStringList{"Multi-Booru", "Gelbooru"}));

        // A safe workspace searches Gelbooru whatever is left out, and has no icon.
        QMetaObject::invokeMethod(menuOf(row), "closeExplicit");
        m_backend->setSafeMode(true);
        QTRY_VERIFY(!none->isVisible() && !button->isVisible());
        m_backend->setSafeMode(false);
        QTRY_VERIFY(button->isVisible());
        QVERIFY(search());
        QTRY_VERIFY(none->isVisible());

        // Ticked again: searched at once, and with one booru the switch stays in reach.
        auto count = asked();
        QVERIFY(choose());
        click(rows(menuOf(row)).at(0));
        QCOMPARE(workspace->activeViewMap().value("leftOut").toStringList(), QStringList());
        QTRY_VERIFY(asked() > count);
        QTRY_VERIFY(shownTexts(page).contains("No results"));
        QVERIFY(!none->isVisible() && button->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!menuOf(row)->property("visible").toBool()); // faded out, clicks go to the page

        // Switched off instead: the view's own booru is searched at once.
        workspace->setViewLeftOut(viewId, {"gelbooru"});
        QVERIFY(search());
        QTRY_VERIFY(none->isVisible());
        count = asked();
        QVERIFY(choose());
        click(shown(contentOf(menuOf(row)), "multiSwitch").at(0));
        QCOMPARE(workspace->activeViewMap().value("multi").toBool(), false);
        QTRY_VERIFY(asked() > count);
        QTRY_VERIFY(shownTexts(page).contains("No results"));
        QVERIFY(!none->isVisible());
        QTRY_VERIFY(!button->isVisible());
        QTRY_VERIFY(!menuOf(row)->property("visible").toBool());

        m_made.clear();
        QVERIFY(runOn(*m_backend, &BooruRegistry::remove, QString("tbib.org")).ok);
    }

    // A safe workspace and a view whose own rating filter has no General: the empty state offers
    // to add it, on Explore and in a collection.
    void showGeneralLeavesTheEmptySafeFilter()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        waitForBoorus(*m_backend);
        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace("Safe filter", true);
        QTRY_VERIFY(workspace->currentId() != before && workspace->phase() == "ready");
        const QVariantMap explicitOnly{{"rating", QStringList{"Explicit"}},
                                       {"media", QVariantList{}},
                                       {"sort", "Newest"}};
        for (const bool explore : {true, false}) {
            QObject *root = make(
                "Window { width: 1200; height: 900; visible: true\n" +
                QByteArray(explore ? "ExplorePage { objectName: 'page'; anchors.fill: parent } }"
                                   : "Component.onCompleted: Router.go('favorites', {})\n"
                                     "CollectionView { objectName: 'page'; anchors.fill: parent\n"
                                     "  kind: 'favorites'; route: Router.params } }"));
            auto *window = qobject_cast<QQuickWindow *>(root);
            QVERIFY(QTest::qWaitForWindowExposed(window));
            auto *page = root->findChild<QQuickItem *>("page");
            auto *row = root->findChild<QQuickItem *>(explore ? "searchRow" : "collectionSearch");
            QVERIFY(row);
            if (explore) {
                QTRY_VERIFY(page->property("ready").toBool());
                QVERIFY(QMetaObject::invokeMethod(page, "runSearch", Q_ARG(QVariant, "narwhal"),
                                                  Q_ARG(QVariant, explicitOnly)));
            } else {
                QVERIFY(QMetaObject::invokeMethod(
                    page, "search", Q_ARG(QVariant, ""), Q_ARG(QVariant, "Date added"),
                    Q_ARG(QVariant, QStringList{"Explicit"}), Q_ARG(QVariant, QVariantList{})));
            }
            const QString message = "This filter has no General ratings, and this is a safe workspace.";
            QTRY_VERIFY(shownTexts(page).contains(message));
            const auto button = [page] {
                QQuickItem *found = nullptr;
                collect(page, [&](QQuickItem *i) {
                    if (i->objectName() == QLatin1String("showGeneral") && i->isVisible())
                        found = i;
                });
                return found;
            };
            QTRY_VERIFY(button());
            QCOMPARE(button()->property("text").toString(), "Show General");
            QVERIFY(drawn(page));
            click(button());
            QTRY_VERIFY(!button());
            QTRY_VERIFY(!shownTexts(page).contains(message));
            QCOMPARE(row->property("draftRating").toStringList(),
                     (QStringList{"General", "Explicit"}));
            m_made.clear();
        }
    }

    // What a search would reset, on the page: the blacklist flipped with changes staged keeps them,
    // and the applied order picked again keeps the posts and the place.
    void stagedChangesAndPlaceStay()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        QSettings().setValue("panbooru-search-pins", QStringList{"order"});
        waitForBoorus(*m_backend);
        QFile fixture(QFileInfo(QStringLiteral(__FILE__)).absolutePath() +
                      "/fixtures/gelbooru/posts.json");
        QVERIFY(fixture.open(QIODevice::ReadOnly));
        QJsonObject sample = QJsonDocument::fromJson(fixture.readAll())
                                 .object().value("post").toArray().first().toObject();
        QJsonArray posts;
        for (int i = 0; i < 40; ++i) {
            const QString md5 = QString("%1").arg(i, 32, 16, QLatin1Char('0'));
            sample.insert("id", 500 - i);
            sample.insert("md5", md5);
            sample.insert("width", 1000);
            sample.insert("height", 1000);
            for (const char *key : {"file_url", "preview_url", "sample_url"})
                sample.insert(QLatin1String(key), "https://gelbooru.com/images/" + md5 + ".jpg");
            posts << sample;
        }
        m_gelbooruPosts = QJsonDocument(QJsonObject{
            {"@attributes", QJsonObject{{"limit", 100}, {"offset", 0}, {"count", 40}}},
            {"post", posts}}).toJson(QJsonDocument::Compact);

        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace("Staged", false);
        QTRY_VERIFY(workspace->currentId() != before && workspace->phase() == "ready");
        if (workspace->activeId().isEmpty())
            workspace->startSearch();
        QTRY_COMPARE(m_backend->blacklistWorkspace(), workspace->currentId());
        const auto noBlacklist = qScopeGuard([this] {
            m_backend->setBlacklist(m_backend->blacklistWorkspace(), {});
        });
        m_backend->setBlacklist(workspace->currentId(), {{"gore"}, {}});
        QObject *root = make("Window { width: 1200; height: 700; visible: true\n"
                             "ExplorePage { objectName: 'page'; anchors.fill: parent } }");
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *page = root->findChild<QQuickItem *>("page");
        auto *row = root->findChild<QQuickItem *>("searchRow");
        QTRY_VERIFY(page->property("ready").toBool());
        QVERIFY(QMetaObject::invokeMethod(
            page, "runSearch", Q_ARG(QVariant, "cat"),
            Q_ARG(QVariant, (QVariantMap{{"rating", QVariantList{}}, {"media", QVariantList{}},
                                         {"sort", "Newest"}}))));
        const auto loaded = [page] { return page->property("posts").toList().size() == 40; };
        QTRY_VERIFY(loaded());
        QTRY_COMPARE(row->property("blacklistState").toString(), "on");

        // Scrolled down a little, the applied order picked in its popover.
        QQuickItem *gallery = nullptr;
        collect(page, [&](QQuickItem *i) {
            if (QByteArray(i->metaObject()->className()).startsWith("Gallery_QMLTYPE"))
                gallery = i;
        });
        QVERIFY(gallery);
        const auto top = [gallery] { return gallery->property("scrollTop").toReal(); };
        const qreal start = top();
        QVERIFY(drawn(page));
        gallery->property("flick").value<QQuickItem *>()->setProperty("contentY", start + 80);
        QVERIFY(drawn(page));
        const qreal place = top();
        QVERIFY(place > start + 50);
        // Searches started: their first pages. The gallery may load a page ahead at any time, and
        // limit=1 only counts what the blacklist hid.
        const auto asked = [this] {
            return std::ranges::count_if(m_gelbooru.requests(), [](const FakeRequest &r) {
                const QByteArray target = r.target + '&';
                return target.contains("s=post&") && target.contains("&pid=0&") &&
                       !target.contains("&limit=1&");
            });
        };
        const auto count = asked();
        QVERIFY(count > 0);
        QSignalSpy searches(row, SIGNAL(search(QString,QVariant)));
        QObject *orders = row->findChild<QObject *>("orderItemPop");
        click(itemNamed(row, "barItem_order"));
        QTRY_VERIFY(orders->property("opened").toBool());
        QVERIFY(drawn(page));
        click(shown(contentOf(orders), "orderRow").at(0));
        QTRY_VERIFY(!orders->property("visible").toBool());
        QTest::qWait(100);
        QVERIFY(loaded());
        QCOMPARE(top(), place);
        QCOMPARE(asked(), count);
        QCOMPARE(searches.size(), 0);

        // Another one, with the query focused: searched, and the keys are the page's again.
        row->property("inputItem").value<QQuickItem *>()->forceActiveFocus();
        click(itemNamed(row, "barItem_order"));
        QTRY_VERIFY(orders->property("opened").toBool());
        QVERIFY(drawn(page));
        click(shown(contentOf(orders), "orderRow").at(1));
        QTRY_VERIFY(!orders->property("visible").toBool());
        QCOMPARE(searches.size(), 1);
        QVERIFY(!row->property("fieldFocused").toBool());
        QVERIFY(page->hasActiveFocus());
        QTRY_VERIFY(loaded());

        // Staged changes, then the blacklist off and on again from the list.
        row->property("inputItem").value<QQuickItem *>()->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_X);
        const QString typed = row->property("draft").toString();
        QVERIFY(typed.contains('x'));
        QObject *list = row->findChild<QObject *>("filterList");
        QVERIFY(drawn(page));
        click(itemNamed(row, "filterButton"));
        QTRY_VERIFY(list->property("opened").toBool());
        QVERIFY(drawn(page));
        click(shown(contentOf(list), "ratingDot").at(3));
        const QStringList rating{"General", "Sensitive", "Questionable"};
        QCOMPARE(row->property("draftRating").toStringList(), rating);
        for (const char *state : {"off", "on"}) {
            QVERIFY(drawn(page));
            click(itemNamed(contentOf(list), "blacklistSwitch"));
            QTRY_COMPARE(row->property("blacklistState").toString(), state);
            QTRY_VERIFY(loaded());
            QCOMPARE(row->property("draft").toString(), typed);
            QCOMPARE(row->property("draftRating").toStringList(), rating);
            QVERIFY(row->property("dirty").toBool());
            QCOMPARE(searches.size(), 1);
        }
    }

    // Moving between albums is another view to the search row.
    void albumsAreViewsOfTheirOwn()
    {
        QObject *root = make("Window { width: 1200; height: 700; visible: true\n"
                             "CollectionView { objectName: 'page'; anchors.fill: parent\n"
                             "  kind: 'album'; albumId: 'a' } }");
        auto *row = root->findChild<QQuickItem *>("collectionSearch");
        QVERIFY(row);
        QCOMPARE(row->property("viewKey").toString(), "album:a");
        root->findChild<QQuickItem *>("page")->setProperty("albumId", "b");
        QCOMPARE(row->property("viewKey").toString(), "album:b");
    }

    // The View menu's two entries with their keys, and Ctrl+= for Ctrl++ (layouts where + needs
    // Shift).
    void thumbnailViewMenuAndKeys()
    {
        waitForBoorus(*m_backend);
        // Offscreen has no native menu; the items are still there.
        QTest::ignoreMessage(QtCriticalMsg, QRegularExpression("No native Menu implementation"));
        QQmlComponent component(m_engine.get());
        component.loadFromModule("Panbooru", "Main");
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *main = qobject_cast<QQuickWindow *>(object.get());
        QVERIFY(main);
        main->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(main));
        WorkspaceController *workspace = m_context->workspace();
        if (workspace->phase() != "ready")
            workspace->createWorkspace("Keys", false);
        QTRY_COMPARE(workspace->phase(), "ready");

        const auto singleton = [this](const char *name) {
            auto *found = m_engine->singletonInstance<QObject *>("Panbooru", name);
            if (!found)
                qFatal("no %s", name);
            return found;
        };
        QObject *prefs = singleton("Prefs");
        QObject *shell = singleton("Shell");
        QObject *shortcuts = singleton("Shortcuts");
        const auto size = [prefs] { return prefs->property("rowHeight").toInt(); };
        const auto item = [&](const QString &text) {
            for (QObject *bar : object->findChildren<QObject *>()) {
                if (!bar->inherits("QQuickLabsPlatformMenuBar"))
                    continue;
                const QQmlListReference menus(bar, "menus");
                for (qsizetype m = 0; m < menus.count(); ++m) {
                    const QQmlListReference items(menus.at(m), "items");
                    for (qsizetype i = 0; i < items.count(); ++i)
                        if (items.at(i)->property("text").toString() == text)
                            return items.at(i);
                }
            }
            qFatal("no menu item %s", qPrintable(text));
        };
        QObject *larger = item("Larger thumbnails");
        QObject *smaller = item("Smaller thumbnails");

        prefs->setProperty("rowHeight", 190);
        QCOMPARE(larger->property("shortcut").toString(), "Ctrl++");
        QCOMPARE(smaller->property("shortcut").toString(), "Ctrl+-");
        QTRY_VERIFY(larger->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(larger, "triggered"));
        QCOMPARE(size(), 205);
        QVERIFY(QMetaObject::invokeMethod(smaller, "triggered"));
        QCOMPARE(size(), 190);
        const auto press = [main](Qt::Key key) { QTest::keyClick(main, key, Qt::ControlModifier); };
        press(Qt::Key_Equal);
        QCOMPARE(size(), 205);
        press(Qt::Key_Plus);
        QCOMPARE(size(), 220);
        press(Qt::Key_Minus);
        QCOMPARE(size(), 205);
        const auto nothingHappens = [&] {
            for (const Qt::Key key : {Qt::Key_Equal, Qt::Key_Plus, Qt::Key_Plus, Qt::Key_Minus}) {
                press(key);
                if (size() != 205)
                    return false;
            }
            return true;
        };

        shell->setProperty("viewerCovers", true);
        QVERIFY(!larger->property("enabled").toBool());
        QVERIFY(!smaller->property("enabled").toBool());
        QVERIFY(nothingHappens());
        shell->setProperty("viewerCovers", false);

        // Settings records a shortcut: the keys are its own.
        shortcuts->setProperty("capturing", true);
        QCOMPARE(larger->property("shortcut").toString(), QString());
        QVERIFY(nothingHappens());
        shortcuts->setProperty("capturing", false);
    }

    // A tag corrected on its card: stored, and the view is searched again with it at once.
    void exploreSearchesWithACorrectedTag()
    {
        using panbooru::backend::BooruRegistry;
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        waitForBoorus(*m_backend);
        QVERIFY(runOn(*m_backend, &BooruRegistry::add, known("safebooru.org"), QByteArray()).ok);
        const auto correct = [this](const QString &match) {
            return awaitReply([&](panbooru::backend::Reply reply) {
                       m_backend->service<panbooru::backend::SourceService>()
                           ->tagMatcher()
                           .setUserMatch("safebooru.org", "zebra", match, std::move(reply));
                   }).ok;
        };
        QVERIFY(correct("horse"));
        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace("Matches", false);
        QTRY_VERIFY(workspace->currentId() != before && workspace->phase() == "ready");
        workspace->setViewMulti(workspace->activeId(), true);
        QObject *root = make("Window { width: 1200; height: 900; visible: true\n"
                             "ExplorePage { objectName: 'page'; anchors.fill: parent } }");
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *page = root->findChild<QQuickItem *>("page");
        auto *row = root->findChild<QQuickItem *>("searchRow");
        QTRY_VERIFY(page->property("ready").toBool());
        QVERIFY(QMetaObject::invokeMethod(
            page, "runSearch", Q_ARG(QVariant, "zebra"),
            Q_ARG(QVariant, (QVariantMap{{"rating", QVariantList{}}, {"media", QVariantList{}},
                                         {"sort", "Newest"}}))));
        const auto asked = [](const FakeHttpServer &site, const QByteArray &tag) {
            return std::ranges::count_if(site.requests(), [&](const FakeRequest &r) {
                return r.target.contains("s=post") && r.target.contains(tag);
            });
        };
        const auto used = [&] {
            QStringList out;
            for (QQuickItem *r : cardRows(row))
                out << shown(r, "tagMatchUsed").value(0)->property("text").toString();
            return out;
        };
        QTRY_VERIFY(asked(m_safebooru, "horse") > 0);
        QTRY_VERIFY(shownTexts(page).contains("No results"));
        // The tag colors are looked up once nothing was asked for a while.
        auto requests = m_gelbooru.requests().size() + m_safebooru.requests().size();
        QElapsedTimer quiet;
        quiet.start();
        while (quiet.elapsed() < 500) {
            QTest::qWait(20);
            const auto now = m_gelbooru.requests().size() + m_safebooru.requests().size();
            if (now != requests)
                quiet.start();
            requests = now;
        }
        away(row);
        hover(row, 2);
        QTRY_VERIFY(cardOpen(row));
        QCOMPARE(used(), (QStringList{"zebra", "horse"}));
        QTest::qWait(300);
        QCOMPARE(m_gelbooru.requests().size() + m_safebooru.requests().size(), requests);

        const auto gelbooruAsked = asked(m_gelbooru, "zebra");
        click(cardRows(row).at(1));
        for (char ch : QByteArray("two words"))
            QTest::keyClick(window, ch);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!cardOf(row)->property("saving").toBool()); // refused
        QVERIFY(cardField(row));
        QCOMPARE(asked(m_gelbooru, "zebra"), gelbooruAsked);
        cardField(row)->setProperty("text", "okapi");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(cardClosed(row));
        QTRY_VERIFY(asked(m_safebooru, "okapi") > 0);
        QTRY_VERIFY(asked(m_gelbooru, "zebra") > gelbooruAsked);
        QCOMPARE(workspace->activeViewMap().value("query").toString(), QString("zebra"));
        QTRY_VERIFY(shownTexts(page).contains("No results"));
        away(row);
        hover(row, 2);
        QTRY_VERIFY(cardOpen(row));
        QCOMPARE(used(), (QStringList{"zebra", "okapi"}));

        // An earlier correction is stored while a row is edited: searched, and the edit goes on,
        // also when the search tidies the typed text.
        auto *input = row->property("inputItem").value<QQuickItem *>();
        QMetaObject::invokeMethod(row, "focusInput");
        QTest::keyClick(window, ' ');
        QTest::keyClick(window, '{');
        QCOMPARE(input->property("text").toString(), QString("zebra { ~ }"));
        away(row);
        hover(row, 2);
        QTRY_VERIFY(cardOpen(row));
        click(cardRows(row).at(1));
        QVERIFY(cardField(row));
        QTest::keyClick(window, 'q');
        const auto store = [&](const QString &match) {
            QMetaObject::invokeMethod(page, "setTagMatch", Q_ARG(QVariant, "safebooru.org"),
                                      Q_ARG(QVariant, "zebra"), Q_ARG(QVariant, match));
        };
        store("lion");
        QTRY_VERIFY(asked(m_safebooru, "lion") > 0);
        QVERIFY(cardField(row) && cardField(row)->hasActiveFocus());
        QCOMPARE(cardField(row)->property("text").toString(), QString("q"));
        QCOMPARE(input->property("text").toString(), QString("zebra"));
        // Another view shown by then: the edit is over and nothing is searched again.
        store("quagga");
        const QString other = workspace->newView("lemur", true, "gelbooru");
        workspace->setViewMulti(other, true);
        workspace->chooseView(other);
        QVERIFY(cardClosed(row));
        QTRY_VERIFY(asked(m_gelbooru, "lemur") > 0);
        QTest::qWait(500);
        QCOMPARE(asked(m_safebooru, "quagga"), 0);

        m_made.clear();
        QVERIFY(correct(""));
        QVERIFY(runOn(*m_backend, &BooruRegistry::remove, QString("safebooru.org")).ok);
    }

    // G52: a failed lookup says nothing about the tag: searching again asks again and colors it.
    // G145: also when another tag of the search was known already.
    void failedTagLookupIsAskedAgain_data()
    {
        QTest::addColumn<QString>("query");
        QTest::addColumn<QString>("tag");
        QTest::newRow("alone") << "quokka_girl" << "quokka_girl";
        QTest::newRow("next to a known one") << "known_quokka quokka_boy" << "quokka_boy";
    }

    void failedTagLookupIsAskedAgain()
    {
        QFETCH(QString, query);
        QFETCH(QString, tag);
        knowTag("known_quokka");
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        waitForBoorus(*m_backend);
        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace("Colors", false);
        QTRY_VERIFY(workspace->currentId() != before && workspace->phase() == "ready");
        // `watch` counts the row's lookups that were answered.
        QObject *root = make("Window { width: 1200; height: 900; visible: true\n"
                             "property int answered: 0\n"
                             "function watch(row) {\n"
                             "    const lookup = row.categoryLookup;\n"
                             "    row.categoryLookup = (names, done) => lookup(names, (...found) => {\n"
                             "        done(...found);\n"
                             "        ++answered;\n"
                             "    });\n"
                             "}\n"
                             "ExplorePage { objectName: 'page'; anchors.fill: parent } }");
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)));
        auto *page = root->findChild<QQuickItem *>("page");
        auto *row = root->findChild<QQuickItem *>("searchRow");
        QVERIFY(page && row);
        QTRY_VERIFY(page->property("ready").toBool());
        const auto search = [page, query] {
            QVERIFY(QMetaObject::invokeMethod(
                page, "runSearch", Q_ARG(QVariant, query),
                Q_ARG(QVariant, (QVariantMap{{"rating", QVariantList{}}, {"media", QVariantList{}},
                                             {"sort", "Newest"}}))));
        };
        QVERIFY(QMetaObject::invokeMethod(root, "watch",
                                          Q_ARG(QVariant, QVariant::fromValue<QObject *>(row))));
        m_gelbooruTagStatus = 403;
        search();
        QTRY_VERIFY_WITH_TIMEOUT(root->property("answered").toInt() > 0, 20'000);

        m_gelbooruTagStatus = 200;
        m_gelbooruTags = R"({"tag": [{"id": 7, "name": "TAG", "count": 10, "type": 4}]})";
        m_gelbooruTags.replace("TAG", tag.toUtf8());
        search();
        QTRY_COMPARE(mapOf(row, "tagCategories").value(tag).toString(), QString("character"));
    }

    // G145: the same for the blacklisted tags in the tooltip.
    void failedBlacklistTagLookupIsAskedAgain()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        waitForBoorus(*m_backend);
        knowTag("known_gore");
        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace("Tooltip", false);
        QTRY_VERIFY(workspace->currentId() != before && workspace->phase() == "ready");
        QTRY_COMPARE(m_backend->blacklistWorkspace(), workspace->currentId());
        const auto noBlacklist = qScopeGuard([this] {
            m_backend->setBlacklist(m_backend->blacklistWorkspace(), {});
        });
        m_backend->setBlacklist(workspace->currentId(), {{"known_gore", "quokka_gore"}, {}});
        QObject *root = make("Window { width: 1200; height: 900; visible: true\n"
                             "ExplorePage { objectName: 'page'; anchors.fill: parent } }");
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)));
        auto *page = root->findChild<QQuickItem *>("page");
        QVERIFY(page);
        QTRY_VERIFY(page->property("ready").toBool());
        const auto search = [page](const QString &query) {
            QVERIFY(QMetaObject::invokeMethod(
                page, "runSearch", Q_ARG(QVariant, query),
                Q_ARG(QVariant, (QVariantMap{{"rating", QVariantList{}}, {"media", QVariantList{}},
                                             {"sort", "Newest"}}))));
        };
        const auto categories = [page] { return mapOf(page, "blacklistCategories"); };
        m_gelbooruTagStatus = 403;
        search("lynx");
        QTRY_COMPARE_WITH_TIMEOUT(categories().value("gelbooru\nknown_gore").toString(),
                                  QString("general"), 20'000);
        QVERIFY(!categories().contains("gelbooru\nquokka_gore"));

        m_gelbooruTagStatus = 200;
        m_gelbooruTags = R"({"tag": [{"id": 9, "name": "quokka_gore", "count": 10, "type": 1}]})";
        search("ocelot");
        QTRY_COMPARE_WITH_TIMEOUT(categories().value("gelbooru\nquokka_gore").toString(),
                                  QString("artist"), 20'000);
    }

    // G138: the same for the sidebar: the next view for that tag asks again and gets its icon.
    // G145: also when another view's tag was known already.
    void failedSidebarTagLookupIsAskedAgain_data()
    {
        QTest::addColumn<QString>("tag");
        QTest::addColumn<bool>("known");
        QTest::newRow("alone") << "numbat_artist" << false;
        QTest::newRow("next to a known one") << "numbat_painter" << true;
    }

    void failedSidebarTagLookupIsAskedAgain()
    {
        QFETCH(QString, tag);
        QFETCH(bool, known);
        knowTag("known_numbat");
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        waitForBoorus(*m_backend);
        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace("Icons", false);
        QTRY_VERIFY(workspace->currentId() != before && workspace->phase() == "ready");
        const auto asked = [this, tag] {
            const QList<FakeRequest> requests = m_gelbooru.requests();
            return std::ranges::count_if(requests, [tag](const FakeRequest &r) {
                return r.target.contains("s=tag") && r.target.contains(tag.toUtf8());
            });
        };
        m_gelbooruTagStatus = 403;
        workspace->newView(tag, true, "gelbooru");
        if (known)
            workspace->newView("known_numbat", true, "gelbooru");
        QObject *root = make("Window { width: 300; height: 900; visible: true\n"
                             "property int answered: 0\n"
                             "function lookUp(tag) {\n"
                             "    SourceController.tagCategories([tag], () => ++answered, 'gelbooru');\n"
                             "}\n"
                             "Sidebar { objectName: 'bar'; width: 246; height: 900 } }");
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)));
        QTRY_VERIFY(asked() > 0);
        // A lookup after the sidebar's is answered after it.
        QVERIFY(QMetaObject::invokeMethod(root, "lookUp", Q_ARG(QVariant, tag)));
        QTRY_COMPARE_WITH_TIMEOUT(root->property("answered").toInt(), 1, 20'000);

        m_gelbooruTagStatus = 200;
        m_gelbooruTags = R"({"tag": [{"id": 8, "name": "TAG", "count": 10, "type": 1}]})";
        m_gelbooruTags.replace("TAG", tag.toUtf8());
        const QString second = workspace->newView(tag, true, "gelbooru");
        const auto icon = [&] {
            QString name;
            collect(root->findChild<QQuickItem *>("bar"), [&](QQuickItem *i) {
                if (i->property("progressKnown").isValid() && i->property("id").toString() == second)
                    name = i->property("iconName").toString();
            });
            return name;
        };
        QTRY_VERIFY(!icon().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(icon(), QString("artist"), 15'000);
    }

    void sidebarOffersNoDownloadOfAMultiBooruView()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace("Sidebar", false);
        QTRY_VERIFY(workspace->currentId() != before && workspace->phase() == "ready");
        const QString multi = workspace->newView("dog", true, "gelbooru");
        workspace->setViewLeftOut(multi, {"tbib.org"});
        workspace->setViewMulti(multi, true);
        const QString single = workspace->newView("cat", true, "gelbooru");
        QObject *root = make("Window { width: 300; height: 900; visible: true\n"
                             "Sidebar { objectName: 'bar'; width: 246; height: 900 } }");
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)));
        auto *bar = root->findChild<QQuickItem *>("bar");
        const auto menuFor = [&](const QString &id) {
            QQuickItem *row = nullptr;
            collect(bar, [&](QQuickItem *i) {
                if (i->property("progressKnown").isValid() && i->property("id").toString() == id)
                    row = i;
            });
            if (!row)
                return QStringList{"no row"};
            QMetaObject::invokeMethod(row, "contextRequested", Q_ARG(double, 5), Q_ARG(double, 5));
            return entries(bar);
        };
        QTRY_COMPARE(menuFor(single), (QStringList{"Save search", "Download all…",
                                                  "Duplicate in new view", "Close view"}));
        QCOMPARE(menuFor(multi),
                 (QStringList{"Save search", "Duplicate in new view", "Close view"}));
        // A copy of the view searches what the view searches.
        QVariant copy;
        QVERIFY(QMetaObject::invokeMethod(bar, "duplicateView", Q_RETURN_ARG(QVariant, copy),
                                          Q_ARG(QVariant, multi)));
        const QVariantMap made = workspace->viewById(copy.toString());
        QVERIFY(copy.toString() != multi);
        QCOMPARE(made.value("query").toString(), QString("dog"));
        QCOMPARE(made.value("multi").toBool(), true);
        QCOMPARE(made.value("leftOut").toStringList(), QStringList{"tbib.org"});
        // So does the saved search.
        QVERIFY(QMetaObject::invokeMethod(bar, "saveSearch", Q_ARG(QVariant, multi)));
        const auto saved = [&] {
            const auto r = runOn(*m_backend, &panbooru::backend::AlbumService::listSavedSearches,
                                 QString(), QString());
            return r.data.toObject().value("savedSearches").toArray().first().toObject();
        };
        QTRY_COMPARE(saved().value("query").toString(), QString("dog"));
        QCOMPARE(saved().value("multi").toBool(), true);
        QCOMPARE(saved().value("leftOut").toArray(), QJsonArray{"tbib.org"});
        QCoreApplication::processEvents(); // the sidebar hears of it
    }

    void savedMultiBooruSearchOffersNoWholeActions()
    {
        QObject *root = make("Window { width: 900; height: 700; visible: true\n"
                             "SavedPage { objectName: 'page'; anchors.fill: parent } }");
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)));
        auto *page = root->findChild<QQuickItem *>("page");
        QTRY_VERIFY(page->property("loaded").toBool());
        const auto menuFor = [&](bool multi) {
            QMetaObject::invokeMethod(
                page, "showMenu", Q_ARG(QVariant, QVariant::fromValue(page)), Q_ARG(QVariant, 5),
                Q_ARG(QVariant, 5),
                Q_ARG(QVariant, (QVariantMap{{"id", "s"}, {"type", "search"}, {"multi", multi}})));
            return entries(page);
        };
        const QStringList all = menuFor(false);
        QVERIFY(all.contains("Create album") && all.contains("Download…"));
        QStringList rest = all;
        rest.removeAll("Create album");
        rest.removeAll("Download…");
        QCOMPARE(menuFor(true), rest);
    }

    // The whole way: a Multi-Booru search shows safebooru.org's post, the viewer opens on it, and
    // then Gelbooru's copy of the file (the default booru, so the better one) arrives.
    void lateCopyReachesGalleryAndViewer()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        waitForBoorus(*m_backend);
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::add, known("safebooru.org"),
                      QByteArray()).ok);
        const QByteArray md5 = "0123456789abcdef0123456789abcdef";
        m_safebooruPosts =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?><posts count=\"1\" offset=\"0\">"
            "<post id=\"7\" rating=\"g\" tags=\"old_tag\" md5=\"" + md5 + "\" "
            "file_url=\"https://safebooru.org/images/1/" + md5 + ".jpg\" "
            "preview_url=\"https://safebooru.org/thumbnails/1/thumbnail_" + md5 + ".jpg\" "
            "width=\"3000\" height=\"2000\" created_at=\"Thu Dec 17 20:26:08 +0100 2026\"/>"
            "</posts>";
        QFile fixture(QFileInfo(QStringLiteral(__FILE__)).absolutePath() +
                      "/fixtures/gelbooru/posts.json");
        QVERIFY(fixture.open(QIODevice::ReadOnly));
        QJsonObject sample = QJsonDocument::fromJson(fixture.readAll())
                                 .object().value("post").toArray().first().toObject();
        sample.insert("id", 101);
        sample.insert("md5", QString::fromLatin1(md5));
        sample.insert("tags", "new_tag");
        sample.insert("width", 3000);
        sample.insert("height", 2000);
        sample.insert("has_notes", "true");
        for (const char *key : {"file_url", "preview_url", "sample_url"})
            sample.insert(QLatin1String(key),
                          "https://gelbooru.com/images/" + QString::fromLatin1(md5) + ".jpg");
        m_gelbooruPosts = QJsonDocument(QJsonObject{
            {"@attributes", QJsonObject{{"limit", 20}, {"offset", 0}, {"count", 1}}},
            {"post", QJsonArray{sample}}}).toJson(QJsonDocument::Compact);
        m_holdGelbooru = true;

        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace("Copies", false);
        QTRY_VERIFY(workspace->currentId() != before && workspace->phase() == "ready");
        if (workspace->activeId().isEmpty())
            workspace->startSearch();
        const QString view = workspace->activeId();
        workspace->setViewMulti(view, true);
        QObject *root = make("Window { width: 1200; height: 900; visible: true\n"
                             "ExplorePage { objectName: 'page'; anchors.fill: parent } }");
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root)));
        auto *page = root->findChild<QQuickItem *>("page");
        QTRY_VERIFY(page->property("ready").toBool());
        QVERIFY(QMetaObject::invokeMethod(
            page, "runSearch", Q_ARG(QVariant, "cat"),
            Q_ARG(QVariant, (QVariantMap{{"rating", QVariantList{}}, {"media", QVariantList{}},
                                         {"sort", "Newest"}}))));
        const QString id = "safebooru.org:7";
        QTRY_COMPARE(page->property("posts").toList().size(), 1);
        QCOMPARE(page->property("posts").toList().first().toMap().value("id").toString(), id);

        QQuickItem *g = nullptr;
        collect(page, [&](QQuickItem *i) {
            if (QByteArray(i->metaObject()->className()).startsWith("Gallery_QMLTYPE"))
                g = i;
        });
        QVERIFY(g);
        workspace->showPost(id);
        QQuickItem *viewer = nullptr;
        QTRY_VERIFY((collect(page, [&](QQuickItem *i) {
                         if (QByteArray(i->metaObject()->className()).startsWith("Viewer_QMLTYPE"))
                             viewer = i;
                     }),
                     viewer));
        const auto current = [&] { return viewer->property("current").toMap(); };
        QTRY_COMPARE(current().value("id").toString(), id);
        QTRY_COMPARE(viewer->property("morphPhase").toString(), QString());
        QVERIFY(QMetaObject::invokeMethod(viewer, "toggleDetails"));
        auto *stage = viewer->property("stage").value<QQuickItem *>();
        QTRY_VERIFY(stage->property("ready").toBool());
        auto *zoom = stage->property("zoom").value<QObject *>();
        QVERIFY(QMetaObject::invokeMethod(zoom, "zoomTo", Q_ARG(double, 2.0), Q_ARG(double, 10.0),
                                          Q_ARG(double, 10.0)));
        const double scale = zoom->property("scale").toDouble();
        QVERIFY(!zoom->property("atBaseline").toBool());
        const QString media = stage->property("mediaBase").toString();
        QSignalSpy stepped(viewer, SIGNAL(indexMoved(int)));

        m_gelbooru.release();
        QTRY_COMPARE(current().value("actId").toString(), QString("101"));
        QCOMPARE(current().value("id").toString(), id);
        QCOMPARE(stepped.count(), 0);
        QCOMPARE(workspace->activeViewMap().value("postId").toString(), id);
        QCOMPARE(zoom->property("scale").toDouble(), scale);
        QCOMPARE(stage->property("mediaBase").toString(), media); // the same file: not reloaded
        QVERIFY(current().value("mediaRef").toString() != media.section('/', -1));
        QCOMPARE(current().value("tags").toStringList(), QStringList{"new_tag"});
        QTRY_VERIFY(std::ranges::any_of(m_gelbooru.requests(), [](const FakeRequest &r) {
            return r.target.contains("s=note") && r.target.contains("post_id=101");
        }));
        QStringList links;
        collect(viewer, [&](QQuickItem *i) {
            if (i->objectName() == QLatin1String("postLink") && i->isVisible())
                links << i->property("text").toString();
        });
        QCOMPARE(links, (QStringList{"Gelbooru", "Safebooru"}));
        QCOMPARE(rowPost(g, 0).value("actId").toString(), QString("101"));

        // Favorite, link and a copy's link from the viewer.
        QCOMPARE(favoriteDeltas(1, [&] { QMetaObject::invokeMethod(viewer, "toggleFavorite"); }),
                 QStringList{"+101"});
        QVariant favorite;
        QMetaObject::invokeMethod(viewer, "isFavorite", Q_RETURN_ARG(QVariant, favorite));
        QVERIFY(favorite.toBool());
        QTRY_VERIFY(tile(g, id)->property("favorite").toBool());
        QDesktopServices::setUrlHandler("https", this, "openedUrl");
        m_opened.clear();
        QMetaObject::invokeMethod(viewer, "openExternal", Q_ARG(QVariant, true));
        QMetaObject::invokeMethod(viewer, "openCopy", Q_ARG(QVariant, id));
        QDesktopServices::unsetUrlHandler("https");
        QCOMPARE(m_opened,
                 (QStringList{
                     "https://gelbooru.com/index.php?page=post&s=view&id=101#panbooru-edit",
                     "https://safebooru.org/index.php?page=post&s=view&id=7"}));
        workspace->hideViewer();

        // Another view with the same posts by id, but Gelbooru's copy unknown there: each view
        // shows its own.
        const QString other = workspace->newView("cat", true);
        QVariantMap plain = post(id);
        plain.insert("tags", QStringList{"plain"});
        workspace->storeViewPosts(other, {plain});
        workspace->chooseView(other);
        QTRY_COMPARE(rowPost(g, 0).value("tags").toStringList(), QStringList{"plain"});
        workspace->chooseView(view);
        QTRY_COMPARE(rowPost(g, 0).value("actId").toString(), QString("101"));

        m_made.clear();
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::remove,
                      QString("safebooru.org")).ok);
    }

    // ---- tabs of Explore ----

    // G108: a finished search has nothing more to ask for when its tab is shown again.
    void finishedTabAsksForNothingOnReturn()
    {
        m_gelbooruSearch = [](const FakeRequest &r) { return searchPage(r, 5); };
        freshWorkspace("Finished");
        QQuickItem *page = explore();
        search(page, "few_posts");
        QTRY_COMPARE(postCount(page), 5);
        QTRY_VERIFY(!galleryOf(page)->property("loading").toBool());
        QVERIFY(galleryOf(page)->property("exhausted").toBool());
        const qsizetype asked = searched("few_posts");
        QCOMPARE(asked, 1);

        // To another page and back.
        m_made.clear();
        page = explore();
        QTRY_COMPARE(postCount(page), 5);
        (void)QTest::qWaitFor([&] { return searched("few_posts") > asked; }, 500);
        QCOMPARE(searched("few_posts"), asked);
    }

    // G108: a search left while its second page was on the way goes on when its tab is shown
    // again, whatever the tab shown in between had left.
    void unfinishedTabGoesOnAfterAFinishedOne()
    {
        bool hold = true;
        m_gelbooruSearch = [&hold](const FakeRequest &r) {
            if (!r.target.contains("many_posts"))
                return searchPage(r, 5);
            FakeResponse page = searchPage(r, 60);
            page.hold = hold && r.target.contains("pid=1");
            return page;
        };
        WorkspaceController *workspace = freshWorkspace("Unfinished");
        QQuickItem *page = explore();
        const QString finished = workspace->activeId();
        search(page, "few_posts");
        QTRY_COMPARE(postCount(page), 5);
        workspace->startSearch();
        const QString unfinished = workspace->activeId();
        search(page, "many_posts");
        // Its second page is asked for and held. (`held` may still count one of an earlier test.)
        QTRY_COMPARE(searched("many_posts&limit=20&pid=1"), 1);
        QCOMPARE(postCount(page), 20);
        hold = false;

        workspace->chooseView(finished);
        QTRY_COMPARE(postCount(page), 5);
        QTRY_VERIFY(galleryOf(page)->property("exhausted").toBool());
        QTRY_VERIFY(!galleryOf(page)->property("loading").toBool());
        workspace->chooseView(unfinished);
        QTRY_COMPARE(postCount(page), 60);
    }

    // G110: the search row's bookmark fills when its search is saved from the sidebar.
    void bookmarkNoticesASearchSavedInTheSidebar()
    {
        WorkspaceController *workspace = freshWorkspace("Bookmark");
        QQuickItem *page = explore();
        search(page, "bookmark_a");
        QTRY_COMPARE(workspace->activeViewMap().value("query").toString(), QString("bookmark_a"));
        QTRY_VERIFY(!galleryOf(page)->property("loading").toBool());
        QVERIFY(!page->property("savedMatch").toBool());
        const QString id = saveFromSidebar(page, workspace->activeId());
        QVERIFY(!id.isEmpty());
        QTRY_VERIFY(page->property("savedMatch").toBool());
        QTRY_COMPARE(page->property("savedId").toString(), id);
    }

    // G110: once the bookmark shows a search as saved, it can remove it, also when a click on it
    // is what found the search saved already.
    void bookmarkOfAnAlreadySavedSearchCanRemoveIt()
    {
        WorkspaceController *workspace = freshWorkspace("Bookmark again");
        QQuickItem *page = explore();
        search(page, "bookmark_b");
        QTRY_COMPARE(workspace->activeViewMap().value("query").toString(), QString("bookmark_b"));
        QTRY_VERIFY(!galleryOf(page)->property("loading").toBool());
        const QString id = saveFromSidebar(page, workspace->activeId());
        QVERIFY(!id.isEmpty());
        if (!page->property("savedMatch").toBool())
            QVERIFY(QMetaObject::invokeMethod(page, "requestSaveSearch")); // the bookmark's click
        QTRY_VERIFY(page->property("savedMatch").toBool());
        QTRY_COMPARE(page->property("savedId").toString(), id);
    }

    // G111: a tab left right after scrolling comes back where it was.
    void tabLeftWhileScrollingKeepsItsPlace_data()
    {
        QTest::addColumn<QString>("left");
        QTest::newRow("another tab") << "tab";
        QTest::newRow("another page") << "page";
        QTest::newRow("closed and reopened") << "closed";
    }
    void tabLeftWhileScrollingKeepsItsPlace()
    {
        QFETCH(QString, left);
        m_gelbooruSearch = [](const FakeRequest &r) {
            return searchPage(r, r.target.contains("many_posts") ? 60 : 5);
        };
        WorkspaceController *workspace = freshWorkspace("Scroll");
        QQuickItem *page = explore();
        const QString scrolled = workspace->activeId();
        const QString other = workspace->newView("few_posts", true, "gelbooru");
        search(page, "many_posts");
        QTRY_COMPARE(postCount(page), 60);
        const auto flick = [&] {
            return galleryOf(page)->property("flick").value<QQuickItem *>();
        };
        QTRY_VERIFY(flick()->property("contentHeight").toDouble() > 1500 + flick()->height());
        QTRY_VERIFY(page->property("acceptScroll").toBool());
        flick()->setProperty("contentY", 1500);

        if (left == "closed") {
            workspace->removeView(scrolled);
            QTRY_COMPARE(postCount(page), 5);
            QTRY_VERIFY(page->property("acceptScroll").toBool());
            workspace->reopenClosed();
        } else if (left == "tab") {
            workspace->chooseView(other);
            QTRY_COMPARE(postCount(page), 5);
            QTRY_VERIFY(page->property("acceptScroll").toBool());
            workspace->chooseView(scrolled);
        } else {
            m_made.clear();
            page = explore();
        }
        QTRY_COMPARE(postCount(page), 60);
        QTRY_VERIFY(page->property("acceptScroll").toBool());
        const double y = flick()->property("contentY").toDouble();
        QVERIFY2(qAbs(y - 1500) < 100, qPrintable("back at " + QString::number(y)));
    }

    // Next to G69: arming quick add for the view shows on the page at once (the pill and the
    // progress follow `quickTarget`).
    void quickAddShowsOnThePage()
    {
        waitForBoorus(*m_backend);
        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace("Quick add", false);
        QTRY_VERIFY(workspace->currentId() != before && workspace->phase() == "ready");
        if (workspace->activeId().isEmpty())
            workspace->startSearch();
        QObject *root = make("Window { width: 1200; height: 900; visible: true\n"
                             "function arm() { Selection.setQuickTarget(Workspace.activeId, 'a1', 'Cats'); }\n"
                             "function disarm() { Selection.clearQuickTarget(Workspace.activeId); }\n"
                             "ExplorePage { objectName: 'page'; anchors.fill: parent } }");
        auto *page = root->findChild<QQuickItem *>("page");
        QVERIFY(!page->property("tracking").toBool());
        QMetaObject::invokeMethod(root, "arm");
        QTRY_COMPARE_WITH_TIMEOUT(page->property("quickTarget").toMap().value("name").toString(),
                                  QString("Cats"), 1000);
        QVERIFY(page->property("tracking").toBool());
        QMetaObject::invokeMethod(root, "disarm");
        QTRY_VERIFY_WITH_TIMEOUT(!page->property("tracking").toBool(), 1000);
    }

    // G69: two Explore views, each left with a post open. Closing the one in front (Cmd/Ctrl+W)
    // shows the other with its own post, and the arrow keys step through its posts.
    void eachViewOpensItsOwnPost_data()
    {
        QTest::addColumn<int>("opened");
        QTest::addColumn<QStringList>("others");
        const QStringList others{"21", "22", "23", "24"};
        QTest::newRow("same place in both") << 1 << others;
        QTest::newRow("another place") << 2 << others;
        // G133: also when the post open in the closed view is a result of the other view too.
        QTest::newRow("a post of both views") << 2 << QStringList{"21", "22", "13", "23"};
        // Then the index stays the same when the views change.
        QTest::newRow("a post of both views, same place") << 1 << QStringList{"21", "13", "22", "23"};
    }
    void eachViewOpensItsOwnPost()
    {
        QFETCH(int, opened);
        QFETCH(QStringList, others);
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        waitForBoorus(*m_backend);
        WorkspaceController *workspace = m_context->workspace();
        const QString before = workspace->currentId();
        workspace->createWorkspace(QString("Views %1").arg(QTest::currentDataTag()), false);
        QTRY_VERIFY(workspace->currentId() != before && workspace->phase() == "ready");
        if (workspace->activeId().isEmpty())
            workspace->startSearch();
        const QString first = workspace->activeId();
        workspace->storeViewPosts(first, {post("11"), post("12"), post("13"), post("14")});
        QObject *root = make("Window { width: 1200; height: 900; visible: true\n"
                             "ExplorePage { objectName: 'page'; anchors.fill: parent } }");
        auto *window = qobject_cast<QQuickWindow *>(root);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *page = root->findChild<QQuickItem *>("page");
        QTRY_COMPARE(page->property("posts").toList().size(), 4);
        const auto viewer = [&] {
            QQuickItem *found = nullptr;
            collect(page, [&](QQuickItem *i) {
                if (QByteArray(i->metaObject()->className()).startsWith("Viewer_QMLTYPE"))
                    found = i;
            });
            return found;
        };
        const auto shownId = [&] {
            QQuickItem *v = viewer();
            return v ? v->property("current").toMap().value("id").toString() : QString();
        };
        workspace->showPost("12");
        QTRY_COMPARE(shownId(), QString("12"));

        const QString second = workspace->newView("dog", true);
        workspace->storeViewPosts(second, {post(others[0]), post(others[1]), post(others[2]),
                                           post(others[3])});
        workspace->chooseView(second);
        QTRY_COMPARE(page->property("posts").toList().first().toMap().value("id").toString(),
                     QString("21"));
        QTRY_VERIFY(!viewer());
        const QString other = others[opened];
        workspace->showPost(other);
        QTRY_COMPARE(shownId(), other);
        QTRY_VERIFY(viewer()->property("chromeIn").toBool()
                    && viewer()->property("morphPhase").toString().isEmpty());

        QSignalSpy shown(viewer(), SIGNAL(currentChanged()));
        workspace->removeView(second);
        QCOMPARE(workspace->activeId(), first);
        QTRY_COMPARE(page->property("posts").toList().first().toMap().value("id").toString(),
                     QString("11"));
        QCOMPARE(workspace->activeViewMap().value("postId").toString(), QString("12"));
        QTRY_COMPARE_WITH_TIMEOUT(shownId(), QString("12"), 2000);
        QCOMPARE(shown.count(), 1); // straight there: no other post is loaded on the way
        QTRY_VERIFY(viewer()->property("morphPhase").toString().isEmpty());
        QTest::keyClick(window, Qt::Key_Right);
        QTRY_COMPARE(shownId(), QString("13"));

        // G104: a view whose open post is not in its list (safe mode hides it) keeps its place.
        const QString hidden = workspace->newView("bird", true);
        workspace->storeViewPosts(hidden, {post("31"), post("32")});
        workspace->chooseView(hidden);
        workspace->showPost("999");
        workspace->chooseView(first);
        QTRY_COMPARE(shownId(), QString("13"));
        QTRY_VERIFY(viewer()->property("chromeIn").toBool()
                    && viewer()->property("morphPhase").toString().isEmpty());
        workspace->chooseView(hidden);
        QTRY_COMPARE(page->property("posts").toList().first().toMap().value("id").toString(),
                     QString("31"));
        QTest::qWait(100); // the viewer reacts to its new list a moment later
        QCOMPARE(workspace->activeViewMap().value("postId").toString(), QString("999"));
    }

    // G55: a search opened from the Saved searches page leaves the blacklisted tags out, as every
    // new search does (docs/features/tag-blacklist.md, "Explore: left out upstream").
    void openedSavedSearchLeavesOutTheBlacklist()
    {
        QSettings().setValue("panbooru-search-pins", QStringList{"blacklist"});
        m_gelbooruPosts = gelbooruPage({501});
        m_gelbooruGore = gelbooruPage({502, 501}, "cat gore");
        const QString id = savedSearch({{"query", "g55_cat"}});
        QQuickWindow *window = app("G55");
        const auto noBlacklist = qScopeGuard([this] {
            m_backend->setBlacklist(m_backend->blacklistWorkspace(), {});
        });
        m_backend->setBlacklist(m_backend->blacklistWorkspace(), {{"gore"}, {}});
        QQuickItem *saved = savedPage(window, id);
        QVERIFY(saved);
        QVERIFY(QMetaObject::invokeMethod(saved, "openSearch", Q_ARG(QVariant, id)));
        QTRY_VERIFY(shownOf(window, "ExplorePage"));
        QQuickItem *page = shownOf(window, "ExplorePage");
        QTRY_VERIFY(!page->property("posts").toList().isEmpty());
        QCOMPARE(m_context->workspace()->activeViewMap().value("query").toString(), "g55_cat");
        QStringList shownIds;
        for (const QVariant &post : page->property("posts").toList())
            shownIds << post.toMap().value("id").toString();
        QCOMPARE(shownIds, QStringList{"501"});
        QCOMPARE(itemNamed(window->contentItem(), "searchRow")->property("blacklistState").toString(),
                 "on");
    }

    // G56: "Save search" in a view's sidebar menu saves the view's filters and order too, "as a
    // reusable saved search" (docs/spec/Panbooru-UI-Decisions.md).
    void sidebarSaveSearchKeepsTheFilters()
    {
        m_gelbooruPosts = gelbooruPage({501});
        QQuickWindow *window = app("G56");
        QVERIFY(search(window, "g56_cat", {{"rating", QStringList{"General"}},
                                           {"media", QStringList{"Videos"}},
                                           {"sort", "Highest score"}}));
        QQuickItem *bar = shownOf(window, "Sidebar");
        QVERIFY(bar);
        QVERIFY(QMetaObject::invokeMethod(
            bar, "saveSearch", Q_ARG(QVariant, m_context->workspace()->activeId())));
        const auto saved = [&] {
            const auto r = runOn(*m_backend, &panbooru::backend::AlbumService::listSavedSearches,
                                 QString(), QString());
            for (const QJsonValue &v : r.data.toObject().value("savedSearches").toArray())
                if (v.toObject().value("query") == QLatin1String("g56_cat"))
                    return v.toObject();
            return QJsonObject();
        };
        QTRY_COMPARE(saved().value("query").toString(), "g56_cat");
        const auto lower = [&](const char *key) {
            QStringList out;
            for (const QJsonValue &v : saved().value(QLatin1String(key)).toArray())
                out << v.toString().toLower();
            return out;
        };
        QCOMPARE(lower("rating"), QStringList{"general"});
        QCOMPARE(lower("media"), QStringList{"videos"});
        QCOMPARE(saved().value("sort").toString().toLower(), "highest score");

        // "Duplicate in new view" keeps them too, and the blacklist switch.
        WorkspaceController *workspace = m_context->workspace();
        const QString original = workspace->activeId();
        QVariantMap applied = workspace->activeViewMap().value("applied").toMap();
        applied.insert("blacklistOff", true);
        workspace->setApplied(original, applied);
        QVariant copy;
        QVERIFY(QMetaObject::invokeMethod(bar, "duplicateView", Q_RETURN_ARG(QVariant, copy),
                                          Q_ARG(QVariant, original)));
        const QVariantMap made = workspace->viewById(copy.toString()).value("applied").toMap();
        QVERIFY(copy.toString() != original);
        for (const char *key : {"query", "rating", "media", "sort", "blacklistOff"})
            QCOMPARE(made.value(QLatin1String(key)), applied.value(QLatin1String(key)));
        workspace->removeView(copy.toString());
    }

    // G59: Back to a step of another tab shows that tab with the search and the posts from before,
    // and the tab left keeps its own.
    void backGoesToTheTabOfTheStep()
    {
        m_gelbooruPosts = gelbooruPage({501, 502});
        QQuickWindow *window = app("G59");
        WorkspaceController *workspace = m_context->workspace();
        QVERIFY(search(window, "g59_cat"));
        const QString cat = workspace->activeId();
        const QString other = workspace->newView("g59_bird");
        QTRY_COMPARE(askedTags("g59_bird").size(), 1);
        QVERIFY(search(window, "g59_dog"));
        workspace->chooseView(cat);
        const int asked = int(askedTags("g59_cat").size());
        QMetaObject::invokeMethod(window, "back");
        QCOMPARE(workspace->activeId(), other);
        QCOMPARE(workspace->viewById(cat).value("query").toString(), "g59_cat");
        QTRY_COMPARE(askedTags("g59_bird").size(), 2); // searched again: its posts were g59_dog's
        QVERIFY(window->property("canGoForward").toBool());
        QMetaObject::invokeMethod(window, "back"); // where the tab was opened from
        QCOMPARE(workspace->activeId(), cat);
        QTest::qWait(100);
        QCOMPARE(int(askedTags("g59_cat").size()), asked); // as it was, not searched again
        QMetaObject::invokeMethod(window, "forward");
        QMetaObject::invokeMethod(window, "forward");
        QCOMPARE(workspace->activeId(), other);
        QCOMPARE(workspace->activeViewMap().value("query").toString(), "g59_dog");

        // The steps keep their order when a tab in between is closed: Forward opens Favorites next,
        // and only then the other tab's later search.
        workspace->chooseView(cat);
        QVERIFY(search(window, "g59_cow"));
        QMetaObject::invokeMethod(window, "go", Q_ARG(QVariant, "favorites"));
        QMetaObject::invokeMethod(window, "go", Q_ARG(QVariant, "explore"));
        workspace->chooseView(other);
        QVERIFY(search(window, "g59_fox"));
        const auto page = [&] { return window->property("pageName").toString(); };
        for (int i = 0; i < 20 && workspace->viewById(cat).value("query") != "g59_cat"; ++i)
            QMetaObject::invokeMethod(window, "back");
        QCOMPARE(workspace->viewById(cat).value("query").toString(), "g59_cat");
        workspace->removeView(cat);
        QCOMPARE(page(), "explore");
        QMetaObject::invokeMethod(window, "forward");
        QCOMPARE(page(), "favorites");
        QMetaObject::invokeMethod(window, "forward");
        QCOMPARE(page(), "explore");
        QMetaObject::invokeMethod(window, "forward");
        QCOMPARE(workspace->activeViewMap().value("query").toString(), "g59_fox");
        QVERIFY(!window->property("canGoForward").toBool());
    }

    // A page that goes away with a dialog open leaves nothing for Back to close.
    void leavingAPageWithADialogOpenLeavesNoLayer()
    {
        m_gelbooruPosts = gelbooruPage({501, 502, 503, 504});
        const QString id = savedSearch({{"query", "g78_cat"}});
        QQuickWindow *window = app("G78");
        QQuickItem *page = savedPage(window, id);
        QVERIFY(page);
        auto *layers = m_engine->singletonInstance<QObject *>("Panbooru", "Layers");
        QVERIFY(layers);
        QCOMPARE(layers->property("depth").toInt(), 0);
        QVERIFY(QMetaObject::invokeMethod(page, "editCover", Q_ARG(QVariant, id)));
        QTRY_COMPARE(layers->property("depth").toInt(), 1);
        QMetaObject::invokeMethod(window, "go", Q_ARG(QVariant, "explore"));
        QTRY_VERIFY(shownOf(window, "ExplorePage"));
        QTRY_COMPARE(layers->property("depth").toInt(), 0);
    }

    // G57: the sample posts of a saved search's card and cover editor are from the results of that
    // search: only its media, in its order.
    void savedSearchPreviewUsesMediaAndOrder()
    {
        const QString id = savedSearch({{"query", "g57_cat"},
                                        {"media", QJsonArray{"Videos"}},
                                        {"sort", "Highest score"}});
        QVERIFY(savedPage(app("G57"), id));
        QTRY_VERIFY(!askedTags("g57_cat").isEmpty());
        const QStringList tags = askedTags("g57_cat").first();
        QVERIFY2(tags.contains("video") && tags.contains("sort:score"), qPrintable(tags.join(' ')));
    }

    // G58: after Back, opening and closing a post is no new navigation: Forward still leads to the
    // page that was left.
    void forwardSurvivesOpeningAPost()
    {
        m_gelbooruPosts = gelbooruPage({501, 502});
        QQuickWindow *window = app("G58");
        QVERIFY(search(window, "g58_cat"));
        QMetaObject::invokeMethod(window, "go", Q_ARG(QVariant, "favorites"));
        QMetaObject::invokeMethod(window, "back");
        QCOMPARE(window->property("pageName").toString(), "explore");
        QVERIFY(window->property("canGoForward").toBool());
        m_context->workspace()->showPost("501");
        m_context->workspace()->hideViewer();
        QVERIFY(window->property("canGoForward").toBool());
        QMetaObject::invokeMethod(window, "forward");
        QCOMPARE(window->property("pageName").toString(), "favorites");
    }

    // G60: Back brings the earlier search back as it was, with its filters.
    void backRestoresTheFilters()
    {
        m_gelbooruPosts = gelbooruPage({501});
        QQuickWindow *window = app("G60");
        QVERIFY(search(window, "g60_cat", {{"rating", QStringList{"General"}}, {"sort", "Oldest"}}));
        QQuickItem *row = itemNamed(window->contentItem(), "searchRow");
        QCOMPARE(row->property("draftRating").toStringList(), QStringList{"General"});
        QVERIFY(search(window, "g60_dog"));
        QVERIFY(row->property("draftRating").toStringList() != QStringList{"General"});
        QMetaObject::invokeMethod(window, "back");
        WorkspaceController *workspace = m_context->workspace();
        QTRY_COMPARE(workspace->activeViewMap().value("query").toString(), "g60_cat");
        QTRY_COMPARE(workspace->activeViewMap().value("applied").toMap().value("query").toString(),
                     "g60_cat");
        QCOMPARE(row->property("draftRating").toStringList(), QStringList{"General"});
        QCOMPARE(workspace->activeViewMap().value("sort").toString(), "Oldest");
        // Searched again with them.
        QTRY_COMPARE(askedTags("g60_cat").size(), 2);
        QCOMPARE(askedTags("g60_cat").last(), askedTags("g60_cat").first());
    }

    // G60: Back also keeps the blacklist that search was made with (docs/features/tag-blacklist.md).
    void backKeepsTheBlacklistOfThatSearch()
    {
        m_gelbooruPosts = gelbooruPage({501});
        QQuickWindow *window = app("G60 blacklist");
        const auto noBlacklist = qScopeGuard([this] {
            m_backend->setBlacklist(m_backend->blacklistWorkspace(), {});
        });
        m_backend->setBlacklist(m_backend->blacklistWorkspace(), {{"gore"}, {}});
        QVERIFY(search(window, "g60_fish"));
        m_backend->setBlacklist(m_backend->blacklistWorkspace(), {{"guro"}, {}});
        QVERIFY(search(window, "g60_crab"));
        QVERIFY(askedTags("g60_crab").first().contains("-guro"));
        const auto pages = [this] { // without the counts of what was left out
            QList<QStringList> out = askedTags("g60_fish");
            out.removeIf([](const QStringList &tags) { return tags.size() == 1; });
            return out;
        };
        QCOMPARE(pages().size(), 1);
        QMetaObject::invokeMethod(window, "back");
        QTRY_COMPARE(pages().size(), 2);
        QVERIFY(pages().last().contains("-gore"));
        QVERIFY(!pages().last().contains("-guro"));
    }

    // G60: a Back step always leads somewhere: after a search that changed only the order, it does
    // not leave the same search in place.
    void backAfterAFilterChangeLeavesThatSearch()
    {
        m_gelbooruPosts = gelbooruPage({501});
        QQuickWindow *window = app("G60 filters");
        QVERIFY(search(window, "g60_bird"));
        QVERIFY(search(window, "g60_bird", {{"sort", "Oldest"}}));
        const auto shownSearch = [this] {
            const QVariantMap view = m_context->workspace()->activeViewMap();
            return view.value("query").toString() + ", " + view.value("sort").toString();
        };
        QCOMPARE(shownSearch(), "g60_bird, Oldest");
        QMetaObject::invokeMethod(window, "back");
        QTRY_VERIFY2(shownSearch() != "g60_bird, Oldest", "Back changed nothing");
        QCOMPARE(shownSearch(), "g60_bird, Newest");
        QTRY_COMPARE(askedTags("g60_bird").size(), 3);
        QVERIFY(!askedTags("g60_bird").last().contains("sort:id:asc"));
        QMetaObject::invokeMethod(window, "forward");
        QCOMPARE(shownSearch(), "g60_bird, Oldest");
        QTRY_COMPARE(askedTags("g60_bird").size(), 4);
        QVERIFY(askedTags("g60_bird").last().contains("sort:id:asc"));
    }

    // G61: a workspace too large to be saved says so (docs/spec/Panbooru-UI-Decisions.md: "A save
    // the server refuses as too large shows a visible notice").
    void tooLargeWorkspaceShowsANotice()
    {
        m_gelbooruPosts = gelbooruPage({501});
        QQuickWindow *window = app("G61");
        QVERIFY(search(window, "g61_cat"));
        WorkspaceController *workspace = m_context->workspace();
        QVariantMap post = workspace->postsFor(workspace->activeId()).first().toMap();
        QStringList tags;
        for (int i = 0; i < 40; ++i)
            tags << QString("a_tag_of_usual_length_%1").arg(i);
        post.insert("tags", tags);
        QVariantList posts;
        for (int i = 0; i < 9000; ++i) {
            post.insert("id", QString::number(10'000'000 + i));
            posts << post;
        }
        QTRY_COMPARE_WITH_TIMEOUT(window->property("toasts").toInt(), 0, 10000);
        const QString view = workspace->newView("g61_dog", true);
        workspace->storeViewPosts(view, posts);
        workspace->flushCheckpoint();
        QTRY_VERIFY_WITH_TIMEOUT(workspace->saveFailed(), 60000);
        QTRY_VERIFY(window->property("toasts").toInt() > 0);
    }

    // G63: opening a saved search with Random order is a new search with a fresh sequence
    // (docs/spec/Panbooru-UI-Decisions.md, section 2), not the same one every time.
    void openedRandomSearchGetsAFreshOrder()
    {
        m_gelbooruPosts = gelbooruPage({501});
        const QString id = savedSearch({{"query", "g63_cat"}, {"sort", "Random"}});
        QQuickWindow *window = app("G63");
        WorkspaceController *workspace = m_context->workspace();
        QSet<QString> orders;
        // Seeds are drawn from 0 to 10000: four equal ones by chance are ruled out in practice.
        for (int i = 0; i < 4; ++i) {
            QQuickItem *saved = savedPage(window, id);
            QVERIFY(saved);
            const QString before = workspace->activeId();
            QVERIFY(QMetaObject::invokeMethod(saved, "openSearch", Q_ARG(QVariant, id)));
            QTRY_VERIFY(workspace->activeId() != before && shownOf(window, "ExplorePage"));
            QTRY_VERIFY(workspace->postCount(workspace->activeId()) > 0);
            const QVariantMap view = workspace->activeViewMap();
            const QString asked = panbooru::core::upstreamQuery(view.value("query").toString(),
                                                                panbooru::core::viewFilters(view));
            QVERIFY2(asked.startsWith("g63_cat sort:random:"), qPrintable(asked));
            orders << asked;
        }
        QVERIFY2(orders.size() > 1, qPrintable("every time: " + orders.values().join(", ")));
    }

    // G64: leaving Explore with posts selected leaves nothing for Back to close: the next Back
    // press goes back.
    // G113: on the compiled-in QML, as in a release build. Qt 6.12's compiler drops a property read
    // whose value is unused, and `Gallery.selection` then never noticed that a selection began.
    void backWorksAfterLeavingASelection()
    {
        m_gelbooruPosts = gelbooruPage({501, 502, 503});
        QQuickWindow *window = app("G64");
        QVERIFY(search(window, "g64_cat"));
        QQuickItem *gallery = shownOf(window, "Gallery");
        QVERIFY(gallery);
        QTRY_VERIFY(tile(gallery, "501"));
        QVERIFY(drawn(gallery));
        QTest::mouseClick(window, Qt::LeftButton, Qt::ControlModifier,
                          centerOf(tile(gallery, "501")));
        QTRY_VERIFY(gallery->property("selecting").toBool());
        auto *layers = m_engine->singletonInstance<QObject *>("Panbooru", "Layers");
        QVERIFY(layers);
        QCOMPARE(layers->property("depth").toInt(), 1);
        QMetaObject::invokeMethod(window, "go", Q_ARG(QVariant, "favorites"));
        QTRY_VERIFY(!shownOf(window, "ExplorePage"));
        const int left = layers->property("depth").toInt();
        QTest::mouseClick(window, Qt::BackButton, {}, {600, 400});
        const QString page = window->property("pageName").toString();
        QCOMPARE(page, "explore");
        QCOMPARE(left, 0);
        // The view kept its selection: it is a layer again.
        QTRY_VERIFY(shownOf(window, "Gallery"));
        QTRY_VERIFY(shownOf(window, "Gallery")->property("selecting").toBool());
        QTRY_COMPARE(layers->property("depth").toInt(), 1);
    }

    // G66: a cover saved for a saved search shows the chosen images on its card.
    void savedSearchCoverShowsItsImages()
    {
        m_gelbooruPosts = gelbooruPage({501, 502, 503, 504});
        m_pictures = true;
        const auto noPictures = qScopeGuard([&] { m_pictures = false; });
        for (const auto &r : runOn(*m_backend, &panbooru::backend::AlbumService::listSavedSearches,
                                   QString(), QString())
                                 .data.toObject().value("savedSearches").toArray())
            QVERIFY(runOn(*m_backend, &panbooru::backend::AlbumService::deleteSavedSearch,
                          r.toObject().value("id").toString()).ok);
        const QString id = savedSearch({{"query", "g66_cat"}});
        QQuickWindow *window = app("G66");
        QQuickItem *page = savedPage(window, id);
        QVERIFY(page);
        // The images on the only card.
        const auto images = [&] {
            int count = 0;
            if (QQuickItem *fan = shownOf(window, "AlbumFan"))
                collect(fan, [&](QQuickItem *i) {
                    if (i->isVisible() && i->property("face").isValid() &&
                        !i->property("url").toString().isEmpty())
                        ++count;
                });
            return count;
        };
        QTRY_COMPARE(images(), 4);
        QVERIFY(QMetaObject::invokeMethod(page, "editCover", Q_ARG(QVariant, id)));
        QObject *editor = nullptr;
        for (QObject *o : page->findChildren<QObject *>())
            if (QByteArray(o->metaObject()->className()).startsWith("CoverEditor_QMLTYPE"))
                editor = o;
        QVERIFY(editor);
        QTRY_VERIFY(editor->property("opened").toBool());
        QVERIFY(editor->property("canSave").toBool());
        QVERIFY(QMetaObject::invokeMethod(editor, "confirmRequested"));
        const auto coverSaved = [&] {
            const QVariantList searches = page->property("searches").toList();
            return searches.size() == 1 &&
                   searches.first().toMap().value("cover").toMap().value("saved").toBool();
        };
        QTRY_VERIFY(coverSaved());
        QCOMPARE(editor->property("error").toString(), "");
        QTRY_COMPARE(images(), 4);

        // Its pictures are stored: they stay when the first results are other posts.
        const auto stored = [&] {
            const QVariantList searches = page->property("searches").toList();
            if (searches.size() != 1)
                return 0;
            int count = 0;
            for (const QVariant &slot : searches.first().toMap().value("cover").toMap().value("slots").toList())
                count += slot.toMap().value("src").toString().startsWith("/api/library/cover-previews/");
            return count;
        };
        QTRY_COMPARE_WITH_TIMEOUT(stored(), 4, 10000);
        m_gelbooruPosts = gelbooruPage({601, 602, 603, 604});
        QMetaObject::invokeMethod(window, "go", Q_ARG(QVariant, "favorites"));
        page = savedPage(window, id);
        QVERIFY(page);
        QTRY_COMPARE(images(), 4);
        // The editor offers the current results.
        QVERIFY(QMetaObject::invokeMethod(page, "editCover", Q_ARG(QVariant, id)));
        const auto sampled = [&] {
            const QVariantList picks = page->property("previews").toMap().value(id).toList();
            return picks.isEmpty() ? QString() : picks.first().toMap().value("itemId").toString();
        };
        QTRY_COMPARE(sampled(), "601");
        QCOMPARE(images(), 4);
    }

    // The first results' pictures are stored with a search and stay its cover: the page opens
    // with them from disk and asks the booru nothing.
    void savedSearchKeepsItsFirstCover()
    {
        m_gelbooruPosts = gelbooruPage({501, 502, 503, 504});
        m_pictures = true;
        const auto noPictures = qScopeGuard([&] { m_pictures = false; });
        const QString id = savedSearch({{"query", "kept_cat"}});
        QQuickWindow *window = app("Kept cover");
        QVERIFY(savedPage(window, id));
        const auto storedPosts = [&] {
            QStringList out;
            const auto r = runOn(*m_backend, &panbooru::backend::AlbumService::getSavedSearch, id);
            for (const auto &slot : r.data.toObject().value("cover").toObject().value("slots").toArray())
                if (slot.toObject().value("src").toString().startsWith("/api/library/cover-previews/"))
                    out.append(slot.toObject().value("itemId").toString());
            return out;
        };
        QTRY_COMPARE_WITH_TIMEOUT(storedPosts(), QStringList({"501", "502", "503", "504"}), 10000);
        const auto asked = askedTags("kept_cat").size();
        QCOMPARE(asked, 1);

        m_gelbooruPosts = gelbooruPage({601, 602, 603, 604});
        QMetaObject::invokeMethod(window, "go", Q_ARG(QVariant, "favorites"));
        QQuickItem *page = savedPage(window, id);
        QVERIFY(page);
        QTest::qWait(100);
        QCOMPARE(askedTags("kept_cat").size(), asked);
        QCOMPARE(storedPosts(), QStringList({"501", "502", "503", "504"}));
        QVERIFY(!page->property("previews").toMap().contains(id));
    }
};

QTEST_MAIN(TstBooruMenu)
#include "tst_boorumenu.moc"
