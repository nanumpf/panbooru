#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"
#include "steadymotion.h"

#include <QtTest>

#include <QDir>
#include <QJSValue>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSettings>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

#define NEEDS_MOTION()                                                                             \
    if (motion()->property("reduced").toBool())                                                    \
    QSKIP("the system asks for reduced motion")

// The search row's filters (pins, the search pill's bar, the filter list), from the real Panbooru
// module (offscreen), with an empty scratch library behind the AppContext.
class TstSearchBar : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    QTemporaryDir m_settingsDir;
    std::unique_ptr<panbooru::backend::Backend> m_backend;
    std::unique_ptr<ApiBridge> m_bridge;
    std::unique_ptr<panbooru::app::AppContext> m_context;
    std::unique_ptr<QQmlEngine> m_engine;
    std::vector<std::unique_ptr<QObject>> m_made;

    // ---- helpers ---------------------------------------------------------------------------

    /// A shown offscreen window holding `body`.
    QQuickWindow *window(const QByteArray &body)
    {
        QQmlComponent component(m_engine.get());
        component.setData("import QtQuick\nimport QtQuick.Controls.Basic\nimport Panbooru\n"
                          "Window { width: 900; height: 700; visible: true\n" +
                              body + "\n}",
                          QUrl::fromLocalFile(m_dir.filePath("test.qml")));
        QObject *object = component.create();
        if (!object)
            qFatal("%s", qPrintable(component.errorString()));
        m_made.emplace_back(object);
        auto *w = qobject_cast<QQuickWindow *>(object);
        if (!w || !QTest::qWaitForWindowExposed(w))
            qFatal("window not exposed");
        return w;
    }

    /// A SearchRow named `name` at `y`, as Explore shows it on the default booru.
    static QByteArray rowQml(const QByteArray &name = "row", int y = 10)
    {
        return "SearchRow { objectName: \"" + name + "\"; x: 10; y: " + QByteArray::number(y) +
               "; width: 860; defaultBooru: \"gelbooru\"; booru: \"gelbooru\" }\n";
    }

    QQuickItem *row() { return one(window(rowQml())->contentItem(), "row"); }

    /// The first item named `name` below `root` (visual tree).
    static QQuickItem *one(QQuickItem *root, const QString &name)
    {
        std::function<QQuickItem *(QQuickItem *)> find = [&](QQuickItem *it) -> QQuickItem * {
            if (it->objectName() == name)
                return it;
            for (QQuickItem *child : it->childItems())
                if (QQuickItem *found = find(child))
                    return found;
            return nullptr;
        };
        QQuickItem *found = find(root);
        if (!found)
            qFatal("no %s", qPrintable(name));
        return found;
    }

    /// Every item named `name` below `root`, in tree order.
    static QList<QQuickItem *> all(QQuickItem *root, const QString &name)
    {
        QList<QQuickItem *> out;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *it) {
            if (it->objectName() == name)
                out << it;
            for (QQuickItem *child : it->childItems())
                walk(child);
        };
        walk(root);
        return out;
    }

    /// Whether an item named `name` is shown below `root`.
    static bool shows(QQuickItem *root, const QString &name)
    {
        return std::ranges::any_of(all(root, name), &QQuickItem::isVisible);
    }

    static QObject *popup(QQuickItem *row, const char *name)
    {
        QObject *pop = row->findChild<QObject *>(name);
        if (!pop)
            qFatal("no %s", name);
        return pop;
    }
    static bool opened(QObject *pop) { return pop->property("opened").toBool(); }
    static QQuickItem *contentOf(QObject *pop)
    {
        return pop->property("contentItem").value<QQuickItem *>();
    }

    /// Two frames later what was just changed is laid out and takes clicks at its place.
    static bool drawn(QQuickItem *item)
    {
        for (int i = 0; i < 2; ++i) {
            QSignalSpy frames(item->window(), &QQuickWindow::frameSwapped);
            item->window()->update();
            if (!frames.wait())
                return false;
        }
        return true;
    }

    /// The accessible name set on `item`, empty without one.
    static QString accessibleName(QQuickItem *item)
    {
        for (QObject *child : item->children())
            if (child->inherits("QQuickAccessibleAttached"))
                return child->property("name").toString();
        return {};
    }

    /// Pins for the next row made.
    static void pin(const QStringList &keys) { QSettings().setValue("panbooru-search-pins", keys); }

    static qreal sceneX(QQuickItem *item) { return item->mapToScene({0, 0}).x(); }

    /// Left, top, right and bottom inset of `inner` inside `outer`.
    static QList<qreal> insets(QQuickItem *inner, QQuickItem *outer)
    {
        const QPointF p = inner->mapToItem(outer, QPointF(0, 0));
        return {p.x(), p.y(), outer->width() - p.x() - inner->width(),
                outer->height() - p.y() - inner->height()};
    }

    static QPoint centerOf(QQuickItem *item)
    {
        return item->mapToScene({item->width() / 2, item->height() / 2}).toPoint();
    }
    static void click(QQuickItem *item, Qt::MouseButton button = Qt::LeftButton)
    {
        QTest::mouseClick(item->window(), button, {}, centerOf(item));
    }

    /// `value` with a JavaScript array or object turned into its Qt form.
    static QVariant plain(const QVariant &value)
    {
        return value.metaType() == QMetaType::fromType<QJSValue>()
                   ? value.value<QJSValue>().toVariant()
                   : value;
    }
    static QStringList list(QObject *object, const char *property)
    {
        return plain(object->property(property)).toStringList();
    }
    static QVariant call(QObject *object, const char *function, const QVariant &argument)
    {
        QVariant result;
        if (!QMetaObject::invokeMethod(object, function, Q_RETURN_ARG(QVariant, result),
                                       Q_ARG(QVariant, argument)))
            qFatal("cannot call %s", function);
        return plain(result);
    }

    // ---- the filter list ---

    /// A SearchRow whose list and sections take their final size at once.
    QQuickItem *listRow()
    {
        QTest::failOnWarning(QRegularExpression("Error:|Binding loop|Unable to assign"));
        return one(window("Component.onCompleted: Motion.forceReduced = true\n"
                          "Component.onDestruction: Motion.forceReduced = false\n" + rowQml())
                       ->contentItem(),
                   "row");
    }

    /// Opens the filter list with a click on the filter button.
    static QQuickItem *openList(QQuickItem *r)
    {
        QObject *list = popup(r, "filterList");
        if (!drawn(r))
            qFatal("not drawn");
        click(one(r, "filterButton"));
        if (!QTest::qWaitFor([list] { return opened(list); }) || !drawn(r))
            qFatal("the filter list did not open");
        return contentOf(list);
    }
    /// The filled rows of the list and its booru section: at most one at any time.
    static QStringList highlighted(QQuickItem *list)
    {
        QStringList out;
        const auto filled = [](QQuickItem *item) {
            return item->isVisible() && item->property("color").value<QColor>() == QColor("#303848");
        };
        for (const char *key : {"rating", "media", "posted", "order", "booru", "blacklist"})
            if (filled(header(list, key)))
                out << key;
        for (QQuickItem *item : all(list, "multiRow") + all(list, "booruRow"))
            if (filled(item))
                out << item->objectName() + accessibleName(item);
        return out;
    }
    static void moveTo(QQuickItem *item)
    {
        QTest::mouseMove(item->window(), centerOf(item) + QPoint(1, 0));
        QTest::mouseMove(item->window(), centerOf(item));
    }
    /// Whether `item` lies inside the window with the panel's edge margin, and inside the scrolled
    /// part of the list when it is one of its rows.
    static bool inView(QQuickItem *item, QQuickItem *list)
    {
        QRectF view(12, 12, item->window()->width() - 24, item->window()->height() - 24);
        QQuickItem *scroll = one(list, "filterListScroll");
        if (scroll->isAncestorOf(item))
            view &= scroll->mapRectToScene({0, 0, scroll->width(), scroll->height()});
        return view.adjusted(-0.01, -0.01, 0.01, 0.01)
            .contains(item->mapRectToScene({0, 0, item->width(), item->height()}));
    }
    static QQuickItem *filterRow(QQuickItem *list, const char *key)
    {
        return one(list, QByteArray("filterRow_") + key);
    }
    static QQuickItem *header(QQuickItem *list, const char *key)
    {
        return one(filterRow(list, key), "filterRowHeader");
    }
    static QString rowName(QQuickItem *list, const char *key)
    {
        return one(filterRow(list, key), "filterRowName")->property("text").toString();
    }
    static QString section(QQuickItem *r)
    {
        return popup(r, "filterList")->property("openSection").toString();
    }
    static qreal yIn(QQuickItem *item, QQuickItem *outer)
    {
        return item->mapToItem(outer, QPointF(0, 0)).y();
    }
    /// A click at (x, y) inside `item`.
    static void clickAt(QQuickItem *item, qreal x, qreal y)
    {
        QTest::mouseClick(item->window(), Qt::LeftButton, {}, item->mapToScene({x, y}).toPoint());
    }
    static void key(QQuickItem *item, Qt::Key k, Qt::KeyboardModifiers modifiers = {})
    {
        QTest::keyClick(item->window(), k, modifiers);
    }
    static void typeText(QQuickItem *item, const char *text)
    {
        for (; *text; ++text)
            QTest::keyClick(item->window(), *text);
    }
    // ---- motion ---

    QObject *motion() { return m_engine->singletonInstance<QObject *>("Panbooru", "Motion"); }

    /// Calls `sample` after every frame, up to and including the first one after which `done`.
    static bool sampleUntil(QQuickWindow *w, const std::function<void()> &sample,
                            const std::function<bool()> &done)
    {
        // In the signal: this is what the frame shows, before animations go on (basic render loop).
        bool finished = false;
        const auto connection = QObject::connect(w, &QQuickWindow::frameSwapped, w, [&] {
            if (finished)
                return;
            sample();
            finished = done();
            w->update();
        });
        w->update();
        const bool ok = QTest::qWaitFor([&] { return finished; }, 3000);
        QObject::disconnect(connection);
        return ok;
    }
    /// `values` go one way only (within `back`), stop in at least `stops` places in between, and end
    /// without a step: the last one that differs from the final value is less than 1 px from it.
    static bool glides(const QList<qreal> &values, int stops = 3, qreal back = 0.01)
    {
        const qreal from = values.first(), to = values.last();
        const qreal dir = to > from ? 1 : -1;
        int between = 0;
        qreal before = from;
        qreal lastMoving = from;
        for (const qreal v : values) {
            if ((v - before) * dir < -back)
                return false;
            before = v;
            if (std::abs(v - to) > 0.001) {
                lastMoving = v;
                between += std::abs(v - from) > 0.001;
            }
        }
        return between >= stops && std::abs(lastMoving - to) < 1;
    }
    static QByteArray text(const QList<qreal> &values)
    {
        QByteArray out;
        for (const qreal v : values)
            out += QByteArray::number(v, 'g', 10) + ' ';
        return out;
    }
    /// Whether every item of the bar is at rest: `keys` at full width, the others gone.
    static bool atRest(QQuickItem *r, const QStringList &keys)
    {
        for (const char *key : {"rating", "media", "posted", "order", "booru", "blacklist"}) {
            QQuickItem *item = one(r, QByteArray("barItem_") + key);
            const qreal full = keys.contains(QLatin1String(key)) ? item->implicitWidth() : 0;
            if (item->width() != full || item->isVisible() != (full > 0) ||
                item->isEnabled() != (full > 0) || (full == 0 && item->parentItem()->width() != 0))
                return false;
        }
        return true;
    }

    /// The opacity `item` is drawn with, relative to that of `outer`.
    static qreal opacityIn(QQuickItem *item, QQuickItem *outer)
    {
        qreal opacity = 1;
        for (; item && item != outer; item = item->parentItem())
            opacity *= item->opacity();
        return opacity;
    }
    static QQuickItem *named(QQuickItem *root, const char *accessible)
    {
        QQuickItem *found = nullptr;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *it) {
            if (!found && it->isVisible() && accessibleName(it) == QLatin1String(accessible))
                found = it;
            for (QQuickItem *child : it->childItems())
                walk(child);
        };
        walk(root);
        if (!found)
            qFatal("nothing named %s", accessible);
        return found;
    }
    static qreal spread(QQuickItem *list, const char *key)
    {
        return filterRow(list, key)->property("spread").toReal();
    }
    static QVariantList twoBoorus()
    {
        return {QVariantMap{{"id", "gelbooru"}, {"name", "Gelbooru"}},
                QVariantMap{{"id", "safebooru"}, {"name", "Safebooru"}}};
    }

private slots:
    void initTestCase()
    {
        qputenv("QSG_RENDER_LOOP", "basic"); // frames on this thread, see sampleUntil
        // Keep the pins out of the user's settings.
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
        QSettings().clear();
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
        panbooru::app::AppContext::attach(m_engine.get(), m_context.get());
    }

    void cleanup()
    {
        m_made.clear();
        QSettings().clear();
    }

    void cleanupTestCase()
    {
        m_made.clear();
        m_engine.reset();
        m_context.reset();
        m_bridge.reset();
        m_backend.reset();
    }

    // ---- filter state ----------------------------------------------------------------------

    void filterKeysFollowThePage()
    {
        QQuickItem *r = row();
        QCOMPARE(list(r, "filterKeys"), QStringList({"rating", "media", "posted", "order"}));
        r->setProperty("showDates", false);
        r->setProperty("showMedia", false);
        QCOMPARE(list(r, "filterKeys"), QStringList({"rating", "order"}));
        r->setProperty("blacklistState", "on");
        QCOMPARE(list(r, "filterKeys"), QStringList({"rating", "order", "blacklist"}));
        r->setProperty("boorus", QVariantList{QVariantMap{{"id", "gelbooru"}, {"name", "Gelbooru"}},
                                              QVariantMap{{"id", "safebooru"}, {"name", "Safebooru"}}});
        QCOMPARE(list(r, "filterKeys"), QStringList({"rating", "order", "booru", "blacklist"}));
    }

    void ratingHiddenInSafeWorkspace()
    {
        pin({"rating"});
        QQuickItem *r = row();
        QVERIFY(list(r, "barKeys").contains("rating"));
        r->setProperty("safeWorkspace", true);
        QVERIFY(!list(r, "filterKeys").contains("rating"));
        QVERIFY(!list(r, "barKeys").contains("rating"));
        QVERIFY(r->property("safeLocked").toBool());
        // Not counted either, also with no pin to show it.
        call(r, "togglePin", "rating");
        QCOMPARE(list(r, "barKeys"), QStringList());
        r->setProperty("draftRating", QStringList{"Explicit"});
        QCOMPARE(r->property("badgeCount").toInt(), 0);
    }

    void barKeysArePinsThePageHas()
    {
        QSettings().setValue("panbooru-search-pins", QStringList{"posted", "order"});
        QQuickItem *r = row();
        QCOMPARE(list(r, "barKeys"), QStringList({"posted", "order"}));
        r->setProperty("showDates", false);
        QCOMPARE(list(r, "barKeys"), QStringList{"order"});
    }

    void badgeCountsChangedUnpinned()
    {
        QQuickItem *r = row();
        QCOMPARE(r->property("badgeCount").toInt(), 0);
        r->setProperty("draftMedia", QStringList{"Videos"});
        r->setProperty("draftFrom", "2026-01-01");
        QCOMPARE(r->property("badgeCount").toInt(), 2);
        r->setProperty("draftRating", QStringList{"General"});
        QCOMPARE(r->property("badgeCount").toInt(), 2);
    }

    void pinTogglesAndPersists()
    {
        auto *w = window(rowQml() + rowQml("other", 100));
        QQuickItem *r = one(w->contentItem(), "row");
        QQuickItem *other = one(w->contentItem(), "other");
        call(r, "togglePin", "media");
        const QStringList all{"rating", "media", "order"};
        QCOMPARE(list(r, "barKeys"), all);
        QCOMPARE(list(other, "barKeys"), all);
        QCOMPARE(QSettings().value("panbooru-search-pins").toStringList(), all);
        call(r, "togglePin", "media");
        QCOMPARE(list(r, "barKeys"), QStringList({"rating", "order"}));
        QCOMPARE(list(other, "barKeys"), QStringList({"rating", "order"}));
    }

    void orderPickSubmitsTheWholeDraft()
    {
        QQuickItem *r = row();
        r->setProperty("draftMedia", QStringList{"Videos"});
        QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
        call(r, "pickOrder", "Oldest");
        QCOMPARE(spy.size(), 1);
        const QVariantMap filters = plain(spy.at(0).at(1)).toMap();
        QCOMPARE(filters.value("sort").toString(), "Oldest");
        QCOMPARE(filters.value("media").toStringList(), QStringList{"Videos"});
    }

    void showGeneralAddsAndSearches()
    {
        QQuickItem *r = row();
        r->setProperty("draftRating", QStringList{"Explicit"});
        QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
        QVERIFY(QMetaObject::invokeMethod(r, "showGeneral"));
        QCOMPARE(spy.size(), 1);
        QCOMPARE(plain(spy.at(0).at(1)).toMap().value("rating").toStringList(),
                 QStringList({"General", "Explicit"}));
    }

    void namesInWords()
    {
        QQuickItem *r = row();
        QCOMPARE(call(r, "orderName", "Highest score").toString(), "Top score");
        QCOMPARE(call(r, "orderName", "Newest").toString(), "Newest");
        QCOMPARE(call(r, "orderIcon", "Date added").toString(), "clock-plus");
        QCOMPARE(call(r, "mediaName", "Animated images").toString(), "Animated");
        QCOMPARE(call(r, "filterValue", "rating").toString(), "All");
        QCOMPARE(call(r, "filterValue", "posted").toString(), "Any time");
        QCOMPARE(call(r, "filterValue", "order").toString(), "Newest");
        r->setProperty("draftMedia", QStringList{"Animated images", "Videos"});
        QCOMPARE(call(r, "filterValue", "media").toString(), "Animated, Videos");
        r->setProperty("draftFrom", "2026-01-01");
        r->setProperty("draftTo", "2026-01-31");
        const QString range = call(r, "filterValue", "posted").toString();
        QVERIFY2(range != "Any time" && range.contains("Jan"), qPrintable(range));
        QCOMPARE(call(r, "filterValue", "booru").toString(), "Gelbooru");
        r->setProperty("multi", true);
        QCOMPARE(call(r, "filterValue", "booru").toString(), "Multi-Booru");
        r->setProperty("blacklistState", "on");
        QCOMPARE(call(r, "filterValue", "blacklist").toString(), "On");
        r->setProperty("blacklistState", "off");
        QCOMPARE(call(r, "filterValue", "blacklist").toString(), "Off");
    }

    void changedFilters()
    {
        QQuickItem *r = row();
        const auto changed = [r](const char *key) { return call(r, "filterChanged", key).toBool(); };
        QVERIFY(!changed("order") && !changed("booru") && !changed("blacklist"));
        r->setProperty("draftSort", "Oldest");
        QVERIFY(changed("order"));
        r->setProperty("multi", true);
        QVERIFY(changed("booru"));
        r->setProperty("multi", false);
        QVERIFY(!changed("booru"));
        r->setProperty("booru", "safebooru.org");
        QVERIFY(changed("booru"));
        r->setProperty("blacklistState", "on");
        QVERIFY(!changed("blacklist"));
        r->setProperty("blacklistState", "off");
        QVERIFY(changed("blacklist"));
    }

    // ---- the bar ---------------------------------------------------------------------------

    void barShowsOnlyPinnedItems()
    {
        QQuickItem *r = row();
        QVERIFY(shows(r, "barItem_rating"));
        QVERIFY(shows(r, "barItem_order"));
        QVERIFY(!shows(r, "barItem_media"));
        QVERIFY(!shows(r, "barItem_posted"));
        QVERIFY(!shows(r, "barItem_booru"));
        QVERIFY(!shows(r, "barItem_blacklist"));
        for (const char *gone : {"blacklistPill", "booruButton", "ratingButton", "booruChip"})
            QVERIFY(all(r, gone).isEmpty());
        // The filters keep their fixed order, then the filter button and Search.
        call(r, "togglePin", "media");
        QTRY_VERIFY(atRest(r, {"rating", "media", "order"}));
        QVERIFY(drawn(r));
        const QList<QQuickItem *> order{one(r, "barItem_rating"), one(r, "barItem_media"),
                                        one(r, "barItem_order"), one(r, "filterButton"),
                                        one(r, "searchButton")};
        for (int i = 1; i < order.size(); ++i)
            QVERIFY(sceneX(order[i - 1]) + order[i - 1]->width() <= sceneX(order[i]));
    }

    void iconOnlyItemIsACircle()
    {
        pin({"posted", "order"});
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        for (const char *name : {"barItem_posted", "barItem_order"}) {
            QQuickItem *item = one(r, name);
            QCOMPARE(item->width(), 30.0);
            QCOMPARE(item->height(), 30.0);
            QCOMPARE(item->property("radius").toReal(), 15.0);
            QCOMPARE(insets(one(item, "barIcon"), item), QList<qreal>({7, 7, 7, 7}));
        }
    }

    void ratingItemGeometry()
    {
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        QQuickItem *item = one(r, "barItem_rating");
        QCOMPARE(item->height(), 30.0);
        QQuickItem *shield = one(item, "barIcon");
        QCOMPARE(insets(shield, item)[0], 7.0);
        const QList<QQuickItem *> dots = all(item, "ratingDot");
        QCOMPARE(dots.size(), 4);
        qreal right = sceneX(shield) + shield->width();
        for (int i = 0; i < dots.size(); ++i) {
            QCOMPARE(dots[i]->width(), 7.0);
            QCOMPARE(dots[i]->height(), 7.0);
            QCOMPARE(sceneX(dots[i]) - right, i == 0 ? 5.0 : 3.0);
            right = sceneX(dots[i]) + dots[i]->width();
        }
        QCOMPARE(insets(dots.last(), item)[2], 7.0);
    }

    void dotsKeepTheirPlaces()
    {
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        const auto places = [r] {
            QList<qreal> out;
            for (QQuickItem *dot : all(one(r, "barItem_rating"), "ratingDot"))
                out << sceneX(dot);
            return out;
        };
        const QList<qreal> before = places();
        r->setProperty("draftRating", QStringList{"General"});
        QVERIFY(drawn(r));
        QCOMPARE(places(), before);
        const QList<QQuickItem *> dots = all(one(r, "barItem_rating"), "ratingDot");
        QVERIFY(dots[0]->property("included").toBool() && !dots[1]->property("included").toBool());
    }

    // The dots and icons in the bar only show: the whole item is the button, for clicks and Tab.
    void barControlsOnlyShow()
    {
        pin({"rating", "media"});
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        click(all(one(r, "barItem_rating"), "ratingDot").at(2));
        QTRY_VERIFY(opened(popup(r, "ratingItemPop")));
        QCOMPARE(list(r, "draftRating").size(), 4);
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QTRY_VERIFY(!popup(r, "ratingItemPop")->property("visible").toBool());
        QVERIFY(one(r, "barItem_rating")->hasActiveFocus());
        for (const char *name : {"ratingDot", "mediaToggle"})
            for (QQuickItem *choice : all(r, name))
                QVERIFY(!choice->activeFocusOnTab());
    }

    void tabWalksTheBar()
    {
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        r->property("inputItem").value<QQuickItem *>()->forceActiveFocus();
        for (const char *name : {"barItem_rating", "barItem_order", "filterButton", "searchButton"}) {
            QTest::keyClick(r->window(), Qt::Key_Tab);
            QVERIFY2(one(r, name)->hasActiveFocus(), name);
        }
        // An item that goes gives the focus up.
        QQuickItem *order = one(r, "barItem_order");
        order->forceActiveFocus();
        call(r, "togglePin", "order");
        QVERIFY(!order->hasActiveFocus());
    }

    void badgeShowsUnpinnedChanges()
    {
        QQuickItem *r = row();
        QQuickItem *badge = one(r, "filterBadge");
        QVERIFY(!badge->isVisible());
        r->setProperty("draftMedia", QStringList{"Videos"});
        QVERIFY(badge->isVisible());
        QCOMPARE(badge->property("count").toInt(), 1);
        call(r, "togglePin", "media");
        QVERIFY(!badge->isVisible());
    }

    void searchButtonStates()
    {
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        QQuickItem *button = one(r, "searchButton");
        const auto color = [button] { return button->property("color").value<QColor>(); };
        const QColor pending = r->property("pendingFill").value<QColor>();
        QVERIFY(button->isVisible());
        QVERIFY(color() != pending);
        QCOMPARE(sceneX(button) - sceneX(one(r, "filterButton")) - one(r, "filterButton")->width(), 4.0);
        r->setProperty("draft", "x");
        QCOMPARE(color(), pending);
        QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
        click(button);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), "x");
        button->forceActiveFocus();
        QTest::keyClick(r->window(), Qt::Key_Space);
        QTest::keyClick(r->window(), Qt::Key_Return);
        QCOMPARE(spy.size(), 3);
        // A key held down searches once.
        QKeyEvent held(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, QString(), true);
        QCoreApplication::sendEvent(r->window(), &held);
        QCOMPARE(spy.size(), 3);
    }

    void blacklistItemTogglesAtOnce()
    {
        pin({"rating", "order", "blacklist"});
        QQuickItem *r = row();
        r->setProperty("blacklistState", "on");
        QTRY_VERIFY(atRest(r, {"rating", "order", "blacklist"}));
        QVERIFY(drawn(r));
        QQuickItem *item = one(r, "barItem_blacklist");
        QCOMPARE(one(item, "barIcon")->property("name").toString(), "eye");
        QSignalSpy spy(r, SIGNAL(blacklistToggleRequested()));
        click(item);
        QCOMPARE(spy.size(), 1);
        QVERIFY(!r->property("menuOpen").toBool());
        // The same item, struck through.
        r->setProperty("blacklistState", "off");
        QCOMPARE(one(r, "barItem_blacklist"), item);
        QCOMPARE(one(item, "barIcon")->property("name").toString(), "eye-off");
        QVERIFY(item->property("changed").toBool());
        // A key held down toggles once.
        item->forceActiveFocus();
        for (const Qt::Key key : {Qt::Key_Space, Qt::Key_Return}) {
            spy.clear();
            for (const bool repeat : {false, true, true}) {
                QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, QString(), repeat);
                QCoreApplication::sendEvent(r->window(), &press);
            }
            QCOMPARE(spy.size(), 1);
        }
    }

    void ratingPopoverStaysOpen()
    {
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        QObject *pop = popup(r, "ratingItemPop");
        click(one(r, "barItem_rating"));
        QTRY_VERIFY(opened(pop));
        QVERIFY(one(r, "barItem_rating")->property("open").toBool());
        QVERIFY(drawn(r));
        const QList<QQuickItem *> dots = all(contentOf(pop), "ratingDot");
        QCOMPARE(dots.size(), 4);
        QCOMPARE(dots[0]->width(), 16.0);
        QCOMPARE(sceneX(dots[1]) - sceneX(dots[0]), 28.0);
        QQuickItem *reset = one(contentOf(pop), "filterReset");
        QQuickItem *title = one(contentOf(pop), "filterTitle");
        const qreal width = pop->property("width").toReal();
        QVERIFY(!reset->isVisible());
        QTest::mouseMove(r->window(), {5, 600});
        QCOMPARE(title->property("text").toString(), "Rating");
        click(dots[2]);
        QCOMPARE(title->property("text").toString(), "Questionable");
        QCOMPARE(list(r, "draftRating"), QStringList({"General", "Sensitive", "Explicit"}));
        QVERIFY(reset->isVisible());
        QCOMPARE(pop->property("width").toReal(), width);
        click(dots[2]);
        QCOMPARE(list(r, "draftRating").size(), 4);
        QVERIFY(!reset->isVisible());
        QTest::qWait(300);
        QVERIFY(opened(pop));
        // Reset selects all, and Escape still closes after it went.
        click(dots[0]);
        QVERIFY(drawn(r));
        click(reset);
        QCOMPARE(list(r, "draftRating").size(), 4);
        QVERIFY(opened(pop));
        // From the keyboard: a focused dot names itself, Right goes to the next.
        dots[0]->forceActiveFocus(Qt::TabFocusReason);
        QTest::mouseMove(r->window(), {5, 600});
        QTRY_COMPARE(title->property("text").toString(), "General");
        QTest::keyClick(r->window(), Qt::Key_Right);
        QCOMPARE(title->property("text").toString(), "Sensitive");
        QTest::keyClick(r->window(), Qt::Key_Space);
        QCOMPARE(list(r, "draftRating"), QStringList({"General", "Questionable", "Explicit"}));
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QTRY_VERIFY(!pop->property("visible").toBool());
    }

    void lastRatingOffSelectsAll()
    {
        QQuickItem *r = row();
        r->setProperty("draftRating", QStringList{"General"});
        QVERIFY(drawn(r));
        QObject *pop = popup(r, "ratingItemPop");
        click(one(r, "barItem_rating"));
        QTRY_VERIFY(opened(pop));
        QVERIFY(drawn(r));
        click(all(contentOf(pop), "ratingDot").at(0));
        QCOMPARE(list(r, "draftRating"),
                 QStringList({"General", "Sensitive", "Questionable", "Explicit"}));
    }

    // Neighbouring hit areas touch halfway between two choices and are as high as the strip.
    void choicesHaveNoDeadStrip()
    {
        auto *w = window("RatingDots { objectName: \"strip\"; x: 20; y: 100; height: 28; interactive: true\n"
                         "dot: 16; gap: 12; selected: choices }");
        QQuickItem *strip = one(w->contentItem(), "strip");
        const QStringList names{"General", "Sensitive", "Questionable", "Explicit"};
        QCOMPARE(strip->width(), 100.0);
        for (int y : {101, 126})
            for (int x = 15; x < 125; ++x) {
                QTest::mouseMove(w, {x, y});
                if ((x - 14) % 28 == 0)
                    continue; // the boundary itself
                QCOMPARE(strip->property("hoveredName").toString(), names.at((x - 14) / 28));
            }
        QTest::mouseMove(w, {300, 300});
        QCOMPARE(strip->property("hoveredName").toString(), QString());
    }

    void mediaPopover()
    {
        pin({"media"});
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        QObject *pop = popup(r, "mediaItemPop");
        click(one(r, "barItem_media"));
        QTRY_VERIFY(opened(pop));
        QVERIFY(drawn(r));
        const QList<QQuickItem *> toggles = all(contentOf(pop), "mediaToggle");
        QCOMPARE(toggles.size(), 3);
        QCOMPARE(toggles[0]->width(), 28.0);
        click(toggles[1]);
        QCOMPARE(list(r, "draftMedia"), QStringList({"Images", "Videos"}));
        QCOMPARE(one(contentOf(pop), "filterTitle")->property("text").toString(), "Animated");
    }

    void orderPopoverPicksAtOnce()
    {
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        QObject *pop = popup(r, "orderItemPop");
        QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
        click(one(r, "barItem_order"));
        QTRY_VERIFY(opened(pop));
        QVERIFY(drawn(r));
        const QList<QQuickItem *> orders = all(contentOf(pop), "orderRow");
        QCOMPARE(orders.size(), 4);
        QCOMPARE(orders[2]->property("text").toString(), "Top score");
        click(orders[2]);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(r->property("draftSort").toString(), "Highest score");
        QTRY_VERIFY(!pop->property("visible").toBool());
    }

    // The order that is applied already, picked again: nothing to search, Random included. With
    // something staged it searches.
    void pickingTheAppliedOrderDoesNothing()
    {
        for (const char *sort : {"Newest", "Random"}) {
            QQuickItem *r = listRow();
            const QVariantMap applied{{"rating", QVariantList{}}, {"media", QVariantList{}}, {"sort", sort}};
            QVERIFY(QMetaObject::invokeMethod(r, "reset", Q_ARG(QVariant, "cat"),
                                              Q_ARG(QVariant, applied), Q_ARG(QVariant, QVariant())));
            QVERIFY(drawn(r));
            QObject *pop = popup(r, "orderItemPop");
            QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
            const int index = list(r, "sorts").indexOf(QLatin1String(sort));
            const auto pick = [&] {
                click(one(r, "barItem_order"));
                if (!QTest::qWaitFor([&] { return opened(pop); }) || !drawn(r))
                    return false;
                click(all(contentOf(pop), "orderRow").at(index));
                return QTest::qWaitFor([&] { return !pop->property("visible").toBool(); });
            };
            QVERIFY(pick());
            QCOMPARE(spy.size(), 0);
            QCOMPARE(r->property("draftSort").toString(), sort);
            QQuickItem *rows = openList(r);
            click(all(filterRow(rows, "order"), "orderChoice").at(index));
            QCOMPARE(spy.size(), 0);
            QVERIFY(QMetaObject::invokeMethod(popup(r, "filterList"), "closeExplicit"));
            QTRY_VERIFY(!popup(r, "filterList")->property("visible").toBool());
            r->setProperty("draftMedia", QStringList{"Videos"});
            QVERIFY(pick());
            QCOMPARE(spy.size(), 1);
        }
    }

    // A search from an item's popover leaves the query, as one from the list or the bar does.
    void searchingFromAPopoverLeavesTheField()
    {
        pin({"posted", "order"});
        for (const bool motion : {true, false}) {
            QQuickItem *r = motion ? row() : listRow();
            auto *input = r->property("inputItem").value<QQuickItem *>();
            QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
            QSignalSpy released(r, SIGNAL(focusReleased()));
            const auto open = [&](const char *key, const char *name) {
                input->forceActiveFocus();
                if (!drawn(r))
                    qFatal("not drawn");
                click(one(r, QByteArray("barItem_") + key));
                QObject *pop = popup(r, name);
                if (!QTest::qWaitFor([&] { return opened(pop); }) || !drawn(r))
                    qFatal("%s did not open", name);
                return pop;
            };
            QObject *orders = open("order", "orderItemPop");
            click(all(contentOf(orders), "orderRow").at(1));
            QTRY_VERIFY(!orders->property("visible").toBool());
            QCOMPARE(spy.size(), 1);
            QCOMPARE(released.size(), 1);
            QVERIFY(!r->property("fieldFocused").toBool());

            QObject *dates = open("posted", "postedItemPop");
            click(named(contentOf(dates), "Search"));
            QTRY_VERIFY(!dates->property("visible").toBool());
            QCOMPARE(spy.size(), 2);
            QCOMPARE(released.size(), 2);
            QVERIFY(!r->property("fieldFocused").toBool());

            // Without a search: Escape goes to the item, a press outside back to the query.
            orders = open("order", "orderItemPop");
            key(r, Qt::Key_Escape);
            QTRY_VERIFY(!orders->property("visible").toBool());
            QVERIFY(one(r, "barItem_order")->hasActiveFocus());
            orders = open("order", "orderItemPop");
            QTest::mouseClick(r->window(), Qt::LeftButton, {}, {5, 690});
            QTRY_VERIFY(!orders->property("visible").toBool());
            QVERIFY(r->property("fieldFocused").toBool());
            QCOMPARE(released.size(), 2);
        }
    }

    // ---- typing in the query ----

    // G48: a date: or rating: token is taken when a space or Enter ends it, also one typed before
    // other tags. What is typed next goes on where the token was.
    void tokenTypedBeforeATagIsTakenWhole()
    {
        QQuickItem *r = row();
        auto *input = r->property("inputItem").value<QQuickItem *>();
        const auto draft = [r] { return r->property("draft").toString().simplified(); };
        const auto typeAfterCat = [&](const char *token) {
            QVERIFY(QMetaObject::invokeMethod(
                r, "reset", Q_ARG(QVariant, "cat dog"), Q_ARG(QVariant, QVariantMap()),
                Q_ARG(QVariant, (QVariantMap{{"from", ""}, {"to", ""}}))));
            input->forceActiveFocus();
            QVERIFY(input->hasActiveFocus());
            input->setProperty("cursorPosition", 3);
            typeText(r, token);
        };
        typeAfterCat(" date:2024-01-05 ");
        QCOMPARE(draft(), QString("cat dog"));
        QCOMPARE(r->property("draftFrom").toString(), QString("2024-01-05"));
        QCOMPARE(r->property("draftTo").toString(), QString("2024-01-05"));
        typeText(r, "bird ");
        QCOMPARE(draft(), QString("cat bird dog"));

        typeAfterCat(" rating:g ");
        QCOMPARE(draft(), QString("cat dog"));
        QCOMPARE(list(r, "draftRating"), QStringList{"General"});
        typeText(r, "bird ");
        QCOMPARE(draft(), QString("cat bird dog"));
    }

    // G48: Search or Enter takes the token the caret is still at the end of, also before other tags.
    void enterTakesATokenBeforeATag()
    {
        QQuickItem *r = row();
        auto *input = r->property("inputItem").value<QQuickItem *>();
        QSignalSpy searches(r, SIGNAL(search(QString,QVariant)));
        QVERIFY(QMetaObject::invokeMethod(
            r, "reset", Q_ARG(QVariant, "cat dog"), Q_ARG(QVariant, QVariantMap()),
            Q_ARG(QVariant, (QVariantMap{{"from", ""}, {"to", ""}}))));
        input->forceActiveFocus();
        input->setProperty("cursorPosition", 3);
        typeText(r, " rating:g date:2024-01-05");
        QCOMPARE(r->property("draft").toString(), QString("cat date:2024-01-05 dog"));
        QCOMPARE(r->property("draftFrom").toString(), QString());
        key(r, Qt::Key_Return);
        QCOMPARE(searches.count(), 1);
        QCOMPARE(searches[0][0].toString(), QString("cat dog"));
        QVariant filters = searches[0][1];
        if (filters.metaType() == QMetaType::fromType<QJSValue>())
            filters = filters.value<QJSValue>().toVariant();
        QCOMPARE(filters.toMap().value("postedFrom").toString(), QString("2024-01-05"));
        QCOMPARE(filters.toMap().value("rating").toStringList(), QStringList{"General"});

        // At the end of the text too.
        input->forceActiveFocus();
        input->setProperty("cursorPosition", input->property("length"));
        typeText(r, " date:2024");
        key(r, Qt::Key_Return);
        QCOMPARE(searches.count(), 2);
        QCOMPARE(searches[1][0].toString(), QString("cat dog"));
        QCOMPARE(r->property("draftTo").toString(), QString("2024-12-31"));
    }

    // G48: a rating: token that came with the query stays in it when only the order changes, also with
    // the caret at its end. Moved into a narrowed Rating filter it would widen the search.
    void searchKeepsALoadedRatingToken()
    {
        QQuickItem *r = row();
        auto *input = r->property("inputItem").value<QQuickItem *>();
        QSignalSpy searches(r, SIGNAL(search(QString,QVariant)));
        const QString query = "cat rating:g dog";
        const QStringList ratings{"General", "Sensitive"};
        for (const int caret : {0, 12, 16}) {
            QVERIFY(QMetaObject::invokeMethod(
                r, "reset", Q_ARG(QVariant, query),
                Q_ARG(QVariant, (QVariantMap{{"rating", ratings}, {"media", QVariantList{}},
                                             {"sort", "Newest"}})),
                Q_ARG(QVariant, (QVariantMap{{"from", ""}, {"to", ""}}))));
            input->setProperty("cursorPosition", caret);
            searches.clear();
            call(r, "pickOrder", "Oldest");
            QCOMPARE(searches.count(), 1);
            QCOMPARE(searches[0][0].toString(), query);
            QCOMPARE(plain(searches[0][1]).toMap().value("rating").toStringList(), ratings);
        }
    }

    // G49: on many Mac keyboard layouts (German, French, Spanish) `{` is typed with Option.
    void braceTypedWithOptionOpensAGroup()
    {
        QQuickItem *r = row();
        auto *input = r->property("inputItem").value<QQuickItem *>();
        input->forceActiveFocus();
        QVERIFY(input->hasActiveFocus());
        for (const Qt::KeyboardModifiers modifiers : {Qt::NoModifier, Qt::AltModifier}) {
            const auto brace = [&] {
                QTest::sendKeyEvent(QTest::Click, r->window(), Qt::Key_BraceLeft, QString("{"),
                                    modifiers);
            };
            const auto load = [r](const char *query) {
                QVERIFY(QMetaObject::invokeMethod(r, "reset", Q_ARG(QVariant, query),
                                                  Q_ARG(QVariant, QVariantMap()),
                                                  Q_ARG(QVariant, QVariantMap())));
            };
            load("cat dog");
            QVERIFY(QMetaObject::invokeMethod(input, "selectAll"));
            brace();
            QCOMPARE(r->property("draft").toString().trimmed(), QString("{cat ~ dog}"));
            load("");
            brace();
            QCOMPARE(r->property("draft").toString(), QString("{ ~ }"));
        }
    }

    // G50: a suggestion replaces the tag it was made for, not one the caret moved to since.
    void suggestionsStayWithTheirTag()
    {
        // As the page: suggestions follow the term the row asks for.
        QQuickItem *r = one(window("SearchRow { objectName: 'row'; x: 10; y: 10; width: 860\n"
                                   "  defaultBooru: 'gelbooru'; booru: 'gelbooru'\n"
                                   "  onQueryEdited: (value, term) => suggestions = term === 'dog_e'\n"
                                   "      ? [{ name: 'dog_ears', category: 'general', count: 1 }] : [] }")
                                ->contentItem(),
                            "row");
        auto *input = r->property("inputItem").value<QQuickItem *>();
        input->forceActiveFocus();
        typeText(r, "cat dog_e");
        QVERIFY(r->property("suggestOpen").toBool());
        // The caret moves with every key too: the list stays open meanwhile.
        QSignalSpy toggled(r, SIGNAL(suggestOpenChanged()));
        key(r, Qt::Key_Backspace);
        typeText(r, "e");
        QVERIFY(r->property("suggestOpen").toBool());
        QCOMPARE(toggled.count(), 2); // no suggestions for `dog_`
        input->setProperty("cursorPosition", 1); // a click into `cat`
        QCoreApplication::processEvents();
        key(r, Qt::Key_Tab);
        const QStringList tags =
            r->property("draft").toString().split(' ', Qt::SkipEmptyParts);
        QVERIFY2(tags.contains("cat"), qPrintable(tags.join(' ')));
    }

    // G51: a date typed halfway stays in its view: another view's Posted shows that view's days.
    void unfinishedDateGoesWithItsView()
    {
        pin({"posted"});
        QQuickItem *r = listRow();
        QVERIFY(QMetaObject::invokeMethod(r, "openItem", Q_ARG(QVariant, "posted")));
        QObject *pop = popup(r, "postedItemPop");
        QTRY_VERIFY(opened(pop));
        QQuickItem *from = named(contentOf(pop), "From day");
        from->forceActiveFocus();
        typeText(r, "2024-1");
        QCOMPARE(from->property("text").toString(), QString("2024-1"));
        QCOMPARE(r->property("draftFrom").toString(), QString());
        QVERIFY(QMetaObject::invokeMethod(pop, "close"));
        QTRY_VERIFY(!pop->property("visible").toBool());

        // The page shows another view, without dates.
        r->setProperty("viewKey", "other");
        QVERIFY(QMetaObject::invokeMethod(
            r, "reset", Q_ARG(QVariant, "dog"), Q_ARG(QVariant, QVariantMap()),
            Q_ARG(QVariant, (QVariantMap{{"from", ""}, {"to", ""}}))));
        QVERIFY(QMetaObject::invokeMethod(r, "openItem", Q_ARG(QVariant, "posted")));
        QTRY_VERIFY(opened(pop));
        QCOMPARE(named(contentOf(pop), "From day")->property("text").toString(), QString());
    }

    // G51: a quick range or Clear dates replaces text that never became a day, also when the draft
    // has those days already.
    void unfinishedDateGoesWithTheDates()
    {
        pin({"posted"});
        QQuickItem *r = listRow();
        QVERIFY(QMetaObject::invokeMethod(r, "openItem", Q_ARG(QVariant, "posted")));
        QObject *pop = popup(r, "postedItemPop");
        QTRY_VERIFY(opened(pop));
        QQuickItem *to = named(contentOf(pop), "To day");
        QQuickItem *today = named(contentOf(pop), "Today");
        QVERIFY(to && today);
        const QString day = r->property("today").toString();
        for (int i = 0; i < 2; ++i) {
            QVERIFY(QMetaObject::invokeMethod(today, "pick"));
            QCOMPARE(to->property("text").toString(), day);
            to->forceActiveFocus();
            QVERIFY(QMetaObject::invokeMethod(to, "selectAll"));
            typeText(r, "2024-1");
            QCOMPARE(r->property("draftTo").toString(), day);
        }
        QQuickItem *clear = named(contentOf(pop), "Clear dates");
        QVERIFY(clear);
        QVERIFY(QMetaObject::invokeMethod(clear, "clicked"));
        QCOMPARE(r->property("draftTo").toString(), QString());
        QCOMPARE(to->property("text").toString(), QString());
    }

    // G51: the day fields stop at today, also when the range ends today already.
    void futureDayBecomesToday()
    {
        pin({"posted"});
        QQuickItem *r = listRow();
        QVERIFY(QMetaObject::invokeMethod(r, "openItem", Q_ARG(QVariant, "posted")));
        QObject *pop = popup(r, "postedItemPop");
        QTRY_VERIFY(opened(pop));
        QQuickItem *to = named(contentOf(pop), "To day");
        const auto type = [&](const char *day) {
            to->forceActiveFocus();
            QVERIFY(QMetaObject::invokeMethod(to, "selectAll"));
            typeText(r, day);
        };
        const QString today = r->property("today").toString();
        type("2099-01-01");
        QCOMPARE(r->property("draftTo").toString(), today);
        QCOMPARE(to->property("text").toString(), today);
        type("2099-01-01");
        QCOMPARE(r->property("draftTo").toString(), today);
        QCOMPARE(to->property("text").toString(), today);
    }

    // So does picking another booru, from its item's menu and from the list. The page searches after
    // a pick and after a tick.
    void pickingABooruLeavesTheField()
    {
        const SteadyMotion steady;
        NEEDS_MOTION();
        for (const bool pinned : {true, false}) {
            pin(pinned ? QStringList{"booru", "posted"} : QStringList{"posted"});
            QQuickItem *r = row();
            r->setProperty("boorus", twoBoorus());
            QVERIFY(connect(r, SIGNAL(booruPicked(QString)), r, SLOT(submit())));
            QVERIFY(connect(r, SIGNAL(leftOutToggled(QString,bool)), r, SLOT(submit())));
            QTRY_VERIFY(atRest(r, pinned ? QStringList{"posted", "booru"} : QStringList{"posted"}));
            QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
            QSignalSpy released(r, SIGNAL(focusReleased()));
            QObject *pop = popup(r, pinned ? "booruMenu" : "filterList");
            const auto open = [&] {
                r->property("inputItem").value<QQuickItem *>()->forceActiveFocus();
                if (!drawn(r))
                    return false;
                if (pinned) {
                    click(one(r, "barItem_booru"));
                } else {
                    openList(r);
                    click(one(filterRow(contentOf(pop), "booru"), "filterRowName"));
                    if (!QTest::qWaitFor([&] { return spread(contentOf(pop), "booru") == 1; }))
                        return false;
                }
                return QTest::qWaitFor([&] { return opened(pop); }) && drawn(r);
            };
            const auto pick = [&](int index) { click(all(contentOf(pop), "booruRow").at(index)); };
            const auto closed = [&] {
                return QTest::qWaitFor([&] { return !pop->property("visible").toBool(); });
            };

            // The current one searches nothing: back to the query.
            QVERIFY(open());
            pick(0);
            QVERIFY(closed());
            QCOMPARE(spy.size(), 0);
            QVERIFY(r->property("fieldFocused").toBool());

            QVERIFY(open());
            pick(1);
            if (!pinned) { // the Search button doesn't slide in on the way out
                QQuickItem *slot = one(contentOf(pop), "listSearch")->parentItem();
                qreal highest = slot->height();
                QVERIFY(sampleUntil(r->window(), [&] { highest = qMax(highest, slot->height()); },
                                    [&] { return !pop->property("visible").toBool(); }));
                QCOMPARE(highest, 0.0);
            }
            QVERIFY(closed());
            QCOMPARE(spy.size(), 1);
            QCOMPARE(released.size(), 1);
            QVERIFY(!r->property("fieldFocused").toBool());

            // Escape, and a tick with Multi-Booru on, which leaves it open.
            r->setProperty("multi", true);
            QVERIFY(open());
            pick(1);
            QCOMPARE(spy.size(), 2);
            QVERIFY(opened(pop));
            key(r, Qt::Key_Escape);
            if (!pinned)
                key(r, Qt::Key_Escape);
            QVERIFY(closed());
            QCOMPARE(released.size(), 1);
            QVERIFY(pinned ? one(r, "barItem_booru")->hasActiveFocus()
                           : r->property("fieldFocused").toBool());
            QVERIFY(open());
            pick(1);
            QTest::mouseClick(r->window(), Qt::LeftButton, {}, {5, 690});
            QVERIFY(closed());
            QCOMPARE(released.size(), 1);
            QVERIFY(r->property("fieldFocused").toBool());
            r->setProperty("multi", false);
            QTest::qWait(450); // for that long the item takes a click for the press that closed it

            // From after To: nothing is searched, and the dates that open keep the keys.
            r->setProperty("draftFrom", "2026-02-01");
            r->setProperty("draftTo", "2026-01-01");
            QVERIFY(open());
            pick(1);
            QObject *dates = popup(r, "postedItemPop");
            QVERIFY(QTest::qWaitFor([&] { return opened(dates); }) && closed());
            QCOMPARE(released.size(), 1);
            QVERIFY(contentOf(dates)->hasActiveFocus() ||
                    contentOf(dates)->isAncestorOf(r->window()->activeFocusItem()));
        }
    }

    void orderChoicesAreASingleChoice()
    {
        auto *w = window(rowQml() + "OrderChoices { objectName: \"orders\"; x: 20; y: 100; height: 34\n"
                                    "property string got; row: parent.children[0]; current: \"Oldest\"\n"
                                    "sorts: [\"Newest\", \"Oldest\", \"Highest score\"]; onPicked: sort => got = sort }");
        QQuickItem *orders = one(w->contentItem(), "orders");
        const QList<QQuickItem *> choices = all(orders, "orderChoice");
        QCOMPARE(choices.size(), 3);
        QCOMPARE(choices[0]->width(), 28.0);
        QVERIFY(!choices[0]->property("isCurrent").toBool() && choices[1]->property("isCurrent").toBool());
        QCOMPARE(accessibleName(choices[2]), "Top score");
        click(choices[2]);
        QCOMPARE(orders->property("got").toString(), "Highest score");
        QCOMPARE(orders->property("hoveredName").toString(), "Highest score");
    }

    // Posted's editor shows the message: the item's popover when pinned, else the list's section.
    void invertedDatesOpenPosted()
    {
        for (const bool pinned : {true, false}) {
            pin(pinned ? QStringList{"posted"} : QStringList{});
            QQuickItem *r = listRow();
            r->setProperty("draftFrom", "2026-02-01");
            r->setProperty("draftTo", "2026-01-01");
            QVERIFY(drawn(r));
            QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
            QVERIFY(QMetaObject::invokeMethod(r, "submit"));
            QObject *pop = popup(r, pinned ? "postedItemPop" : "filterList");
            QTRY_VERIFY(opened(pop));
            QCOMPARE(pop->property("anchor").value<QQuickItem *>(),
                     one(r, pinned ? "barItem_posted" : "filterButton"));
            QCOMPARE(section(r), pinned ? QString() : QString("posted"));
            QVERIFY(!opened(popup(r, "datePop")));
            QCOMPARE(spy.size(), 0);
        }
    }

    // The press on Search that closes the popover is swallowed; a second one right after opens it
    // again.
    void searchReopensInvertedDatesAtOnce()
    {
        for (const bool pinned : {true, false}) {
            pin(pinned ? QStringList{"posted"} : QStringList{});
            QQuickItem *r = row();
            r->setProperty("draftFrom", "2026-02-01");
            r->setProperty("draftTo", "2026-01-01");
            QVERIFY(drawn(r));
            QObject *pop = popup(r, pinned ? "postedItemPop" : "filterList");
            QQuickItem *search = one(r, "searchButton");
            click(search);
            QTRY_VERIFY(opened(pop));
            click(search);
            QVERIFY(!opened(pop));
            QTRY_VERIFY(!pop->property("visible").toBool()); // faded out, well within 400 ms
            click(search);
            QTRY_VERIFY(opened(pop));
        }
    }

    void openBooruMenuRightAfterAnOutsidePress()
    {
        pin({"booru"});
        QQuickItem *r = row();
        r->setProperty("booru", "safebooru.org");
        QVERIFY(drawn(r));
        QObject *menu = popup(r, "booruMenu");
        QVERIFY(QMetaObject::invokeMethod(r, "openBooruMenu"));
        QTRY_VERIFY(opened(menu));
        QTest::mouseClick(r->window(), Qt::LeftButton, {}, {5, 600});
        QVERIFY(!opened(menu));
        QVERIFY(QMetaObject::invokeMethod(r, "openBooruMenu"));
        QTRY_VERIFY(opened(menu));
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QVERIFY(one(r, "barItem_booru")->hasActiveFocus());
    }

    // ---- entry points ----------------------------------------------------------------------

    void chooseABooruOpensTheSection()
    {
        for (const bool pinned : {true, false}) {
            pin(pinned ? QStringList{"booru"} : QStringList{});
            QQuickItem *r = listRow();
            r->setProperty("boorus", twoBoorus());
            QVERIFY(drawn(r));
            QVERIFY(QMetaObject::invokeMethod(r, "openBooruMenu"));
            QObject *pop = popup(r, pinned ? "booruMenu" : "filterList");
            QTRY_VERIFY(opened(pop));
            QCOMPARE(section(r), pinned ? QString() : QString("booru"));
            QCOMPARE(opened(popup(r, "booruMenu")), pinned);
            // Escape gives the focus back.
            QVERIFY(drawn(r));
            key(r, Qt::Key_Escape);
            if (!pinned)
                key(r, Qt::Key_Escape);
            QTRY_VERIFY(!pop->property("visible").toBool());
            QVERIFY(pinned ? one(r, "barItem_booru")->hasActiveFocus()
                           : r->property("inputItem").value<QQuickItem *>()->hasActiveFocus());
        }
    }

    void failedBooruOpensTheSection()
    {
        for (const bool pinned : {true, false}) {
            pin(pinned ? QStringList{"booru"} : QStringList{});
            QQuickItem *r = listRow();
            r->setProperty("boorus", twoBoorus());
            r->setProperty("multi", true);
            r->setProperty("booruStates",
                           QVariantList{QVariantMap{{"id", "safebooru"}, {"state", "failed"}}});
            QVERIFY(drawn(r));
            QQuickItem *failed = nullptr;
            for (QQuickItem *item : all(r, "failedBooru"))
                if (item->isVisible())
                    failed = item;
            QVERIFY(failed);
            QObject *pop = popup(r, pinned ? "booruMenu" : "filterList");
            click(failed);
            QTRY_VERIFY(opened(pop));
            QCOMPARE(section(r), pinned ? QString() : QString("booru"));
            // Again right after a press beside the panel closed it.
            QTest::mouseClick(r->window(), Qt::LeftButton, {}, {5, 690});
            QVERIFY(!opened(pop));
            QTRY_VERIFY(!pop->property("visible").toBool()); // faded out, well within 400 ms
            click(failed);
            QTRY_VERIFY(opened(pop));
            QCOMPARE(section(r), pinned ? QString() : QString("booru"));
        }
    }

    // No booru filter (the view's booru is the default and the only usable one): "Choose a booru"
    // still shows what there is; other missing filters open nothing.
    void missingFiltersOpenNothingElse()
    {
        QQuickItem *r = listRow();
        r->setProperty("showDates", false);
        QVERIFY(drawn(r));
        const auto open = [r](const char *key) {
            QVERIFY(QMetaObject::invokeMethod(r, "openFilterSection", Q_ARG(QVariant, key)));
        };
        open("posted");
        open("booru"); // no boorus at all
        QVERIFY(!r->property("menuOpen").toBool());
        r->setProperty("boorus", twoBoorus().mid(0, 1));
        QVERIFY(!list(r, "filterKeys").contains("booru"));
        open("booru");
        QTRY_VERIFY(opened(popup(r, "booruMenu")));
        QVERIFY(!opened(popup(r, "filterList")));
    }

    void compactEntryPointsOpenPopovers()
    {
        pin({"booru", "posted"});
        auto *w = window("Component.onCompleted: Shell.window = this\n"
                         "Component.onDestruction: Shell.window = null\n" + rowQml());
        QQuickItem *r = one(w->contentItem(), "row");
        w->setWidth(500);
        r->setWidth(480);
        QTRY_COMPARE(list(r, "barKeys"), QStringList());
        r->setProperty("boorus", twoBoorus());
        QVERIFY(drawn(r));
        QVERIFY(QMetaObject::invokeMethod(r, "openBooruMenu"));
        QObject *menu = popup(r, "booruMenu");
        QTRY_VERIFY(opened(menu));
        QCOMPARE(menu->property("anchor").value<QQuickItem *>(), one(r, "filterButton"));
        QVERIFY(QMetaObject::invokeMethod(menu, "closeExplicit"));
        r->setProperty("draftFrom", "2026-02-01");
        r->setProperty("draftTo", "2026-01-01");
        QVERIFY(QMetaObject::invokeMethod(r, "submit"));
        QObject *dates = popup(r, "datePop");
        QTRY_VERIFY(opened(dates));
        QCOMPARE(dates->property("anchor").value<QQuickItem *>(), one(r, "filterButton"));
        QVERIFY(!opened(popup(r, "filterList")));
    }

    // ---- thumbnail size --------------------------------------------------------------------

    void thumbnailStepsStayInRange()
    {
        auto *w = window("function step(rowHeight: int, steps: int): int {\n"
                         "    Prefs.rowHeight = rowHeight; Shell.resizeThumbnails(steps);\n"
                         "    return Prefs.rowHeight }\n");
        const auto step = [w](int rowHeight, int steps) {
            int result = 0;
            if (!QMetaObject::invokeMethod(w, "step", Q_RETURN_ARG(int, result),
                                           Q_ARG(int, rowHeight), Q_ARG(int, steps)))
                qFatal("cannot call step");
            return result;
        };
        QCOMPARE(step(190, 1), 205);
        QCOMPARE(step(190, -1), 175);
        QCOMPARE(step(295, 1), 300);
        QCOMPARE(step(110, -1), 110);
        step(190, 0);
    }

    void narrowBarHidesCountThenItems()
    {
        QTest::failOnWarning(QRegularExpression("TypeError|ReferenceError|Binding loop"));
        QQuickItem *r = row();
        r->setProperty("resultTotal", 42);
        r->setProperty("draftRating", QStringList{"General"});
        QVERIFY(drawn(r));
        QQuickItem *count = nullptr;
        for (QQuickItem *item : all(r, "resultTotal"))
            count = item;
        QVERIFY(count);
        QQuickItem *pill = one(r, "searchPill");
        QQuickItem *query = r->property("inputItem").value<QQuickItem *>()->parentItem()->parentItem();
        const QStringList pinned{"rating", "order"};
        QVERIFY(count->isVisible());
        QCOMPARE(list(r, "barKeys"), pinned);
        QCOMPARE(r->property("badgeCount").toInt(), 0);

        // What shows at a width depends on the width alone, on the way down and back up.
        const auto step = [&](int width) {
            r->setWidth(width);
            const bool items = list(r, "barKeys") == pinned;
            if (!drawn(r) || pill->width() != width || query->width() < 120)
                return -1;
            // Nothing sticks out of the pill, and the choice was final at once.
            if (insets(one(r, "searchButton"), pill)[2] != 4.0 ||
                items != (list(r, "barKeys") == pinned) || items != shows(r, "barItem_rating"))
                return -1;
            if (r->property("badgeCount").toInt() != (items ? 0 : 1))
                return -1;
            return (count->isVisible() ? 2 : 0) + (items ? 1 : 0);
        };
        QList<int> down;
        for (int width = 560; width >= 240; width -= 10)
            down << step(width);
        QVERIFY2(!down.contains(-1), qPrintable(QString::number(down.indexOf(-1))));
        QList<int> stages = down;
        stages.erase(std::unique(stages.begin(), stages.end()), stages.end());
        QCOMPARE(stages, QList<int>({3, 1, 0}));
        QList<int> up;
        for (int width = 240; width <= 560; width += 10)
            up.prepend(step(width));
        QCOMPARE(up, down);
    }

    void compactHasNoItems()
    {
        auto *w = window("Component.onCompleted: Shell.window = this\n"
                         "Component.onDestruction: Shell.window = null\n" + rowQml());
        QQuickItem *r = one(w->contentItem(), "row");
        // The menu button's circle takes no room where the navigation pill has the toggle.
        QQuickItem *circle = one(r, "menuCircle");
        QVERIFY(drawn(r));
        QVERIFY(!circle->isVisible());
        QCOMPARE(insets(one(r, "searchPill"), r)[0], 0.0);
        w->setWidth(500);
        r->setWidth(480);
        QTRY_COMPARE(list(r, "barKeys"), QStringList());
        QVERIFY(!shows(r, "barItem_rating"));
        QQuickItem *filters = one(r, "filterButton");
        QQuickItem *search = one(r, "searchButton");
        QVERIFY(filters->isVisible());
        QVERIFY(!search->isVisible());
        search->forceActiveFocus();
        QVERIFY(!search->hasActiveFocus());
        r->setProperty("draft", "x");
        QVERIFY(search->isVisible());
        QVERIFY(drawn(r));
        QCOMPARE(insets(search, one(r, "searchPill"))[2], 4.0);
        QVERIFY(!circle->isVisible());
        QCOMPARE(insets(one(r, "searchPill"), r)[0], 0.0);
        // Too narrow for the navigation pill: the menu button stands on an opaque circle like it,
        // and keeps its touch size; its own fill stays inside.
        w->setWidth(470);
        r->setWidth(450);
        QTRY_VERIFY(circle->isVisible());
        QVERIFY(drawn(r));
        QVERIFY(circle->isVisible());
        QCOMPARE(insets(circle, r)[0], 0.0);
        QCOMPARE(circle->width(), 38.0);
        QCOMPARE(circle->height(), 38.0);
        QCOMPARE(circle->property("radius").toReal(), 19.0);
        QCOMPARE(circle->property("color").value<QColor>(), QColor("#1d222b"));
        QCOMPARE(sceneX(one(r, "searchPill")) - sceneX(circle) - circle->width(), 8.0);
        QQuickItem *menu = one(circle, "menuButton");
        QCOMPARE(menu->width(), 48.0);
        QCOMPARE(insets(menu->property("background").value<QQuickItem *>(), circle),
                 QList<qreal>({4, 4, 4, 4}));
        // So do the selection buttons' fills in their pill.
        r->setProperty("selecting", true);
        QVERIFY(drawn(r));
        QQuickItem *exit = one(r, "exitSelection");
        QCOMPARE(exit->height(), 48.0);
        const auto fill = insets(exit->property("background").value<QQuickItem *>(), one(r, "selectionPill"));
        QCOMPARE(fill[1], 4.0);
        QCOMPARE(fill[3], 4.0);
        r->setProperty("selecting", false);
        QVERIFY(drawn(r));
        click(filters);
        QObject *sheet = nullptr;
        for (QObject *o : r->findChildren<QObject *>())
            if (o->inherits("QQuickPopup") && o->property("title").toString() == "Filters")
                sheet = o;
        QVERIFY(sheet);
        QTRY_VERIFY(opened(sheet));
        QVERIFY(filters->property("active").toBool());
        // Its rows open the same controls, 190 wide.
        QVERIFY(QMetaObject::invokeMethod(r, "openFilter", Q_ARG(QVariant, "rating"),
                                          Q_ARG(QVariant, QVariant::fromValue(filters))));
        QObject *pop = popup(r, "ratingPop");
        QTRY_VERIFY(opened(pop));
        QCOMPARE(all(contentOf(pop), "ratingDot").size(), 4);
        QCOMPARE(contentOf(pop)->implicitWidth(), 190.0);
    }

    void selectionBarSitsInAPill()
    {
        QQuickItem *r = row();
        QVERIFY(!one(r, "selectionPill")->isVisible());
        r->setProperty("selecting", true);
        QVERIFY(drawn(r));
        QQuickItem *pill = one(r, "selectionPill");
        QVERIFY(pill->isVisible());
        QCOMPARE(pill->width(), r->width());
        QCOMPARE(pill->height(), 38.0);
        QCOMPARE(pill->property("radius").toReal(), 19.0);
        QVERIFY(!one(r, "searchPill")->isVisible());
    }

    void controlsNameThemselves()
    {
        QQuickItem *r = row();
        QList<QQuickItem *> controls = all(r, "ratingDot") + all(r, "mediaToggle");
        QCOMPARE(controls.size(), 7);
        for (const char *key : {"rating", "media", "posted", "order", "booru", "blacklist"})
            controls << one(r, QByteArray("barItem_") + key);
        controls << one(r, "filterButton") << one(r, "searchButton");
        for (QQuickItem *control : std::as_const(controls))
            QVERIFY2(!accessibleName(control).isEmpty(), qPrintable(control->objectName()));
        QCOMPARE(accessibleName(one(r, "barItem_rating")), "Rating: All");
        r->setProperty("draftRating", QStringList{"General"});
        QCOMPARE(accessibleName(one(r, "barItem_rating")), "Rating: General");
    }

    // ---- the filter list -------------------------------------------------------------------

    void listRowsFollowThePage()
    {
        QQuickItem *r = listRow();
        QQuickItem *list = openList(r);
        QVERIFY(r->property("menuOpen").toBool());
        for (const char *key : {"rating", "media", "posted", "order"})
            QVERIFY2(filterRow(list, key)->isVisible(), key);
        for (const char *key : {"booru", "blacklist"}) {
            QVERIFY2(!filterRow(list, key)->isVisible(), key);
            QVERIFY2(!filterRow(list, key)->isEnabled(), key);
        }
        QCOMPARE(all(filterRow(list, "order"), "orderChoice").size(), 4);
        // Favorites and albums.
        r->setProperty("showDates", false);
        r->setProperty("sorts", QStringList{"Date added", "Newest", "Oldest", "Highest score", "Random"});
        QVERIFY(drawn(r));
        QVERIFY(!filterRow(list, "posted")->isVisible());
        QCOMPARE(all(filterRow(list, "order"), "orderChoice").size(), 5);
        QCOMPARE(yIn(filterRow(list, "order"), filterRow(list, "media")), 34.0);
        // Every order's name fits next to five icons.
        for (QQuickItem *choice : all(filterRow(list, "order"), "orderChoice")) {
            QTest::mouseMove(r->window(), centerOf(choice));
            QQuickItem *name = one(filterRow(list, "order"), "filterRowName");
            QVERIFY2(name->implicitWidth() <= name->width(),
                     qPrintable(QStringLiteral("%1: %2 in %3").arg(rowName(list, "order"))
                                    .arg(name->implicitWidth()).arg(name->width())));
        }
    }

    void listEvenPadding()
    {
        QQuickItem *r = listRow();
        r->setProperty("blacklistState", "on");
        QQuickItem *list = openList(r);
        QQuickItem *panel = list->parentItem();
        QCOMPARE(panel->width(), 304.0);
        const auto first = insets(one(filterRow(list, "rating"), "filterRowIcon"), panel);
        QCOMPARE(first[0], 16.0);
        QCOMPARE(first[1], 16.0);
        QCOMPARE(insets(one(filterRow(list, "blacklist"), "filterRowIcon"), panel)[3], 16.0);
        for (const char *key : {"rating", "media", "posted", "order", "blacklist"}) {
            QQuickItem *head = header(list, key);
            QCOMPARE(head->height(), 34.0);
            QQuickItem *pinButton = one(head, "filterPin");
            const auto in = insets(pinButton, head);
            QCOMPARE(in.mid(1), QList<qreal>({3, 3, 3}));
            QQuickItem *glyph = pinButton->property("contentItem").value<QQuickItem *>()->childItems().at(0);
            QCOMPARE(insets(glyph, panel)[2], 16.0);
        }
        // Right edge on the search pill's, below the bar.
        QCOMPARE(sceneX(panel) + panel->width(), sceneX(one(r, "searchPill")) + 860);
        QVERIFY(panel->mapToScene({0, 0}).y() >= one(r, "filterButton")->mapToScene({0, 30}).y());
        // The Search button: as far from the bottom as from the sides.
        r->setProperty("draft", "x");
        QVERIFY(drawn(r));
        const auto search = insets(one(list, "listSearch"), panel);
        QCOMPARE(search[0], 6.0);
        QCOMPARE(search[2], 6.0);
        QCOMPARE(search[3], 6.0);
    }

    void pinInTheListAddsABarItem()
    {
        QQuickItem *r = listRow();
        QQuickItem *list = openList(r);
        QQuickItem *pinButton = one(filterRow(list, "media"), "filterPin");
        click(pinButton);
        QVERIFY(shows(r, "barItem_media"));
        QVERIFY(QSettings().value("panbooru-search-pins").toStringList().contains("media"));
        click(pinButton);
        QVERIFY(!shows(r, "barItem_media"));
        QVERIFY(opened(popup(r, "filterList")));
    }

    void hoverNameReplacesTheRowName()
    {
        QQuickItem *r = listRow();
        QQuickItem *list = openList(r);
        QQuickItem *rating = filterRow(list, "rating");
        QQuickItem *name = one(rating, "filterRowName");
        const qreal x = sceneX(name);
        const qreal width = rating->width();
        const qreal dot = sceneX(all(rating, "ratingDot").at(0));
        QTest::mouseMove(r->window(), centerOf(all(rating, "ratingDot").at(2)));
        QCOMPARE(rowName(list, "rating"), "Questionable");
        QVERIFY(name->implicitWidth() <= name->width());
        QCOMPARE(sceneX(name), x);
        QCOMPARE(rating->width(), width);
        QCOMPARE(sceneX(all(rating, "ratingDot").at(0)), dot);
        QTest::mouseMove(r->window(), {5, 600});
        QCOMPARE(rowName(list, "rating"), "Rating");
        QTest::mouseMove(r->window(), centerOf(all(filterRow(list, "media"), "mediaToggle").at(1)));
        QCOMPARE(rowName(list, "media"), "Animated");
        QTest::mouseMove(r->window(), centerOf(all(filterRow(list, "order"), "orderChoice").at(2)));
        QCOMPARE(rowName(list, "order"), "Top score");
    }

    // From the first choice to the last the row always names one, up to the row's edges, and the
    // name changes halfway between two.
    void listChoicesHaveNoDeadStrip()
    {
        QQuickItem *r = listRow();
        QQuickItem *list = openList(r);
        const QList<std::tuple<const char *, const char *, QStringList>> strips{
            {"rating", "ratingDot", {"General", "Sensitive", "Questionable", "Explicit"}},
            {"media", "mediaToggle", {"Images", "Animated", "Videos"}},
            {"order", "orderChoice", {"Newest", "Oldest", "Top score", "Random"}}};
        for (const auto &[key, choice, names] : strips) {
            const QList<QQuickItem *> choices = all(filterRow(list, key), choice);
            QCOMPARE(choices.size(), names.size());
            const auto middle = [&](int i) { return sceneX(choices[i]) + choices[i]->width() / 2; };
            const qreal top = header(list, key)->mapToScene({0, 0}).y();
            for (const qreal y : {top + 1, top + 33}) {
                int at = 0;
                for (int x = qRound(middle(0)); x <= qRound(middle(names.size() - 1)); ++x) {
                    QTest::mouseMove(r->window(), {x, qRound(y)});
                    const QString name = rowName(list, key);
                    if (at + 1 < names.size() && name == names[at + 1]) {
                        QVERIFY(qAbs(x - (middle(at) + middle(at + 1)) / 2) <= 1);
                        ++at;
                    }
                    QCOMPARE(name, names[at]);
                }
                QCOMPARE(at, names.size() - 1);
            }
        }
    }

    // The box moves down by its space above; the row keeps its place in it, and rows above stay.
    void sectionOpensWithoutMovingItsRow()
    {
        QQuickItem *r = listRow();
        QQuickItem *list = one(openList(r), "filterListContent");
        QQuickItem *head = header(list, "posted");
        const qreal x = sceneX(head);
        const qreal y = yIn(head, list);
        const qreal mediaY = yIn(header(list, "media"), list);
        clickAt(head, 2, 17);
        QCOMPARE(section(r), "posted");
        QVERIFY(drawn(r));
        QQuickItem *box = one(filterRow(list, "posted"), "filterBox");
        QQuickItem *clip = one(filterRow(list, "posted"), "filterSection");
        QVERIFY(clip->height() > 100);
        QCOMPARE(sceneX(head), x);
        QCOMPARE(yIn(head, list), y + 6);
        QCOMPARE(yIn(box, list), yIn(head, list));
        QCOMPARE(yIn(header(list, "media"), list), mediaY);
        QCOMPARE(box->height(), 34 + clip->height());
        QCOMPARE(yIn(filterRow(list, "order"), box), box->height() + 6);
        // Closed again from anywhere on the row, also right next to its value and chevron.
        clickAt(head, sceneX(one(head, "filterChevron")) - sceneX(head) - 3, 2);
        QCOMPARE(section(r), QString());
        QVERIFY(drawn(r));
        QCOMPARE(yIn(head, list), y);
        QCOMPARE(clip->height(), 0.0);
        QVERIFY(!clip->isEnabled());
    }

    void oneSectionAtATime()
    {
        QQuickItem *r = listRow();
        r->setProperty("boorus", twoBoorus());
        QQuickItem *list = openList(r);
        click(one(filterRow(list, "posted"), "filterRowName"));
        QCOMPARE(section(r), "posted");
        QVERIFY(drawn(r));
        click(one(filterRow(list, "booru"), "filterRowName"));
        QCOMPARE(section(r), "booru");
        QCOMPARE(one(filterRow(list, "posted"), "filterSection")->height(), 0.0);
        QVERIFY(one(filterRow(list, "booru"), "filterSection")->height() > 0);
        // openWith switches the section of an open list, and a new list starts with none.
        QObject *pop = popup(r, "filterList");
        QVERIFY(QMetaObject::invokeMethod(pop, "openWith",
                                          Q_ARG(QVariant, QVariant::fromValue(one(r, "filterButton"))),
                                          Q_ARG(QVariant, "posted")));
        QCOMPARE(section(r), "posted");
        QVERIFY(QMetaObject::invokeMethod(pop, "closeExplicit"));
        QTRY_VERIFY(!pop->property("visible").toBool());
        QCOMPARE(section(r), QString());
        QVERIFY(QMetaObject::invokeMethod(pop, "openWith",
                                          Q_ARG(QVariant, QVariant::fromValue(one(r, "filterButton"))),
                                          Q_ARG(QVariant, "booru")));
        QTRY_VERIFY(opened(pop));
        QCOMPARE(section(r), "booru");
    }

    void orderInTheListSearchesAtOnce()
    {
        QQuickItem *r = listRow();
        r->setProperty("draftMedia", QStringList{"Videos"});
        r->property("inputItem").value<QQuickItem *>()->forceActiveFocus();
        QQuickItem *list = openList(r);
        QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
        QSignalSpy released(r, SIGNAL(focusReleased()));
        const QList<QQuickItem *> orders = all(filterRow(list, "order"), "orderChoice");
        click(orders[1]);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(plain(spy.at(0).at(1)).toMap().value("sort").toString(), "Oldest");
        // From the keyboard: the choice keeps the focus.
        orders[1]->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Right);
        key(r, Qt::Key_Space);
        QCOMPARE(spy.size(), 2);
        QCOMPARE(plain(spy.at(1).at(1)).toMap().value("sort").toString(), "Highest score");
        QTest::qWait(300);
        QVERIFY(opened(popup(r, "filterList")));
        QVERIFY(orders[2]->hasActiveFocus());
        QCOMPARE(released.size(), 0);
    }

    // The gaps in and around the controls of Rating, Media and Order do nothing.
    void clicksBesideTheControls()
    {
        QQuickItem *r = listRow();
        r->setProperty("blacklistState", "on");
        QQuickItem *list = openList(r);
        QSignalSpy search(r, SIGNAL(search(QString,QVariant)));
        QSignalSpy flip(r, SIGNAL(blacklistToggleRequested()));
        for (const char *key : {"rating", "media", "order"}) {
            QQuickItem *head = header(list, key);
            clickAt(head, 2, 17);
            click(one(head, "filterRowName"));
            clickAt(head, one(head, "filterPin")->x() - 1, 17);
        }
        QCOMPARE(search.size() + flip.size(), 0);
        QCOMPARE(list->window()->activeFocusItem(), one(list, "filterListContent"));
        QVERIFY(!r->property("dirty").toBool());
        QQuickItem *head = header(list, "blacklist");
        clickAt(head, one(head, "filterPin")->x() - 1, 17);
        clickAt(head, sceneX(one(head, "blacklistSwitch")) - sceneX(head) + 20, 1);
        QCOMPARE(flip.size(), 2);
    }

    void blacklistRowFlipsOnAnyClick()
    {
        QQuickItem *r = listRow();
        r->setProperty("blacklistState", "on");
        QQuickItem *list = openList(r);
        QQuickItem *toggle = one(list, "blacklistSwitch");
        QSignalSpy spy(r, SIGNAL(blacklistToggleRequested()));
        click(one(filterRow(list, "blacklist"), "filterRowName"));
        QCOMPARE(spy.size(), 1);
        // The switch shows what it is given, also after a click on itself.
        click(toggle);
        QCOMPARE(spy.size(), 2);
        QVERIFY(toggle->property("checked").toBool());
        r->setProperty("blacklistState", "off");
        QVERIFY(!toggle->property("checked").toBool());
        click(toggle);
        QVERIFY(!toggle->property("checked").toBool());
        r->setProperty("blacklistState", "on");
        QVERIFY(toggle->property("checked").toBool());
        // From the keyboard, once per press; the list and the focus stay.
        QQuickItem *head = header(list, "blacklist");
        head->forceActiveFocus(Qt::TabFocusReason);
        spy.clear();
        for (const bool repeat : {false, true}) {
            QKeyEvent press(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, QString(), repeat);
            QCoreApplication::sendEvent(r->window(), &press);
        }
        QCOMPARE(spy.size(), 1);
        QVERIFY(head->hasActiveFocus());
        QVERIFY(opened(popup(r, "filterList")));
    }

    void searchButtonAppearsWhenDirty()
    {
        QQuickItem *r = listRow();
        r->property("inputItem").value<QQuickItem *>()->forceActiveFocus();
        QQuickItem *list = openList(r);
        QQuickItem *button = one(list, "listSearch");
        QCOMPARE(button->parentItem()->height(), 0.0);
        QVERIFY(!button->isEnabled());
        click(all(filterRow(list, "rating"), "ratingDot").at(3));
        QCOMPARE(button->parentItem()->height(), 40.0);
        QVERIFY(drawn(r));
        QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
        QSignalSpy released(r, SIGNAL(focusReleased()));
        click(button);
        QCOMPARE(spy.size(), 1);
        QCOMPARE(plain(spy.at(0).at(1)).toMap().value("rating").toStringList(),
                 QStringList({"General", "Sensitive", "Questionable"}));
        QObject *pop = popup(r, "filterList");
        QTRY_VERIFY(!pop->property("visible").toBool());
        // As after Search in the bar, the query is left.
        QTRY_COMPARE(released.size(), 1);
        QVERIFY(!r->property("fieldFocused").toBool());
    }

    // Staged choices outlive the list.
    void closingKeepsStagedChanges()
    {
        QQuickItem *r = listRow();
        QQuickItem *list = openList(r);
        click(all(filterRow(list, "media"), "mediaToggle").at(0));
        QTest::mouseClick(r->window(), Qt::LeftButton, {}, {5, 600});
        QTRY_VERIFY(!popup(r, "filterList")->property("visible").toBool());
        QCOMPARE(this->list(r, "draftMedia"), QStringList({"Animated images", "Videos"}));
        QVERIFY(r->property("dirty").toBool());
    }

    // Searching with From after To from the list: it stays, with Posted open.
    void invertedDatesKeepTheListOpen()
    {
        QQuickItem *r = listRow();
        r->setProperty("draftFrom", "2026-02-01");
        r->setProperty("draftTo", "2026-01-01");
        QQuickItem *list = openList(r);
        QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
        click(one(list, "listSearch"));
        QCOMPARE(section(r), "posted");
        QTest::qWait(200);
        QVERIFY(opened(popup(r, "filterList")));
        QVERIFY(!opened(popup(r, "datePop")));
        QCOMPARE(spy.size(), 0);
        // Clear dates, then Enter in a date field searches and closes the list.
        QVERIFY(drawn(r));
        click(one(list, "clearDates"));
        QCOMPARE(r->property("dateCount").toInt(), 0);
        named(list, "From day")->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Return);
        QCOMPARE(spy.size(), 1);
        QTRY_VERIFY(!popup(r, "filterList")->property("visible").toBool());
    }

    void booruPicksInTheList()
    {
        QQuickItem *r = listRow();
        r->setProperty("boorus", twoBoorus());
        QQuickItem *list = openList(r);
        QObject *pop = popup(r, "filterList");
        click(one(filterRow(list, "booru"), "filterRowName"));
        QVERIFY(drawn(r));
        QQuickItem *toggle = one(list, "multiSwitch");
        QSignalSpy multi(r, SIGNAL(multiToggled(bool)));
        QSignalSpy leftOut(r, SIGNAL(leftOutToggled(QString,bool)));
        QSignalSpy picked(r, SIGNAL(booruPicked(QString)));
        // The page did not follow: the switch still shows its state.
        click(toggle);
        QCOMPARE(multi.size(), 1);
        QVERIFY(!toggle->property("checked").toBool());
        r->setProperty("multi", true);
        QVERIFY(toggle->property("checked").toBool());
        click(all(list, "booruRow").at(1));
        QCOMPARE(leftOut.size(), 1);
        // The pages search after either.
        QVERIFY(QMetaObject::invokeMethod(r, "submit"));
        QTest::qWait(200);
        QVERIFY(opened(pop));
        QCOMPARE(section(r), "booru");
        r->setProperty("multi", false);
        click(all(list, "booruRow").at(1));
        QCOMPARE(picked.size(), 1);
        QCOMPARE(picked.at(0).at(0).toString(), "safebooru");
        QTRY_VERIFY(!pop->property("visible").toBool());
    }

    void booruSectionClosesWhenTheChoiceGoes()
    {
        QQuickItem *r = listRow();
        r->setProperty("boorus", twoBoorus());
        QQuickItem *list = openList(r);
        header(list, "booru")->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Return);
        QCOMPARE(section(r), "booru");
        key(r, Qt::Key_Tab);
        QVERIFY(one(filterRow(list, "booru"), "filterSection")->isAncestorOf(r->window()->activeFocusItem()));
        r->setProperty("boorus", twoBoorus().mid(0, 1));
        QCOMPARE(section(r), QString());
        QVERIFY(!filterRow(list, "booru")->isVisible());
        // The keys still work.
        key(r, Qt::Key_Down);
        QVERIFY(header(list, "rating")->hasActiveFocus());
        r->setProperty("boorus", twoBoorus());
        QVERIFY(filterRow(list, "booru")->isVisible());
        QCOMPARE(one(filterRow(list, "booru"), "filterSection")->height(), 0.0);
    }

    void keyboardWalksTheList()
    {
        QQuickItem *r = listRow();
        QVERIFY(drawn(r));
        QObject *pop = popup(r, "filterList");
        one(r, "filterButton")->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Space);
        QTRY_VERIFY(opened(pop));
        QQuickItem *list = contentOf(pop);
        key(r, Qt::Key_Down);
        key(r, Qt::Key_Down);
        QVERIFY(header(list, "media")->hasActiveFocus());
        QVERIFY(header(list, "media")->property("current").toBool());
        key(r, Qt::Key_Right);
        QCOMPARE(rowName(list, "media"), "Images");
        key(r, Qt::Key_Space);
        QCOMPARE(this->list(r, "draftMedia"), QStringList({"Animated images", "Videos"}));
        // To the pin and back.
        QQuickItem *pinButton = one(filterRow(list, "media"), "filterPin");
        for (int i = 0; i < 4; ++i)
            key(r, Qt::Key_Right);
        QVERIFY(pinButton->hasActiveFocus());
        QCOMPARE(rowName(list, "media"), "Media");
        key(r, Qt::Key_Return);
        QVERIFY(shows(r, "barItem_media"));
        key(r, Qt::Key_Space);
        QVERIFY(!shows(r, "barItem_media"));
        key(r, Qt::Key_Left);
        QCOMPARE(rowName(list, "media"), "Videos");
        for (int i = 0; i < 3; ++i)
            key(r, Qt::Key_Left);
        QVERIFY(header(list, "media")->hasActiveFocus());
        // Down to the Search button (the draft is changed) and around.
        for (int i = 0; i < 3; ++i)
            key(r, Qt::Key_Down);
        QVERIFY(one(list, "listSearch")->hasActiveFocus());
        key(r, Qt::Key_Down);
        QVERIFY(header(list, "rating")->hasActiveFocus());
        // Posted: Enter opens it, Tab goes in, Escape closes the section and then the list.
        key(r, Qt::Key_Down);
        key(r, Qt::Key_Down);
        key(r, Qt::Key_Return);
        QCOMPARE(section(r), "posted");
        key(r, Qt::Key_Tab);
        QVERIFY(one(filterRow(list, "posted"), "filterSection")->isAncestorOf(r->window()->activeFocusItem()));
        key(r, Qt::Key_Escape);
        QCOMPARE(section(r), QString());
        QVERIFY(opened(pop));
        QVERIFY(header(list, "posted")->hasActiveFocus());
        // A closed section takes no focus.
        key(r, Qt::Key_Tab);
        QVERIFY(header(list, "order")->hasActiveFocus());
        key(r, Qt::Key_Escape);
        QTRY_VERIFY(!pop->property("visible").toBool());
        QVERIFY(r->property("fieldFocused").toBool());
    }

    // A low window: the rows scroll, Search stays below them.
    void lowWindowScrollsTheRows()
    {
        QQuickItem *r = listRow();
        r->setProperty("blacklistState", "on");
        r->setProperty("boorus", twoBoorus());
        r->setProperty("draftFrom", "2026-01-01");
        r->window()->resize(900, 420);
        QTRY_COMPARE(r->window()->contentItem()->height(), 420.0);
        QQuickItem *list = openList(r);
        QQuickItem *scroll = one(list, "filterListScroll");
        QVERIFY(!scroll->property("interactive").toBool());
        QVERIFY(!scroll->clip());
        QCOMPARE(insets(one(filterRow(list, "rating"), "filterRowIcon"), list->parentItem())[1], 16.0);
        click(one(filterRow(list, "posted"), "filterRowName"));
        QVERIFY(drawn(r));
        QVERIFY(scroll->property("interactive").toBool());
        QVERIFY(inView(list->parentItem(), list));
        QVERIFY(inView(one(list, "listSearch"), list));
        QVERIFY(inView(one(filterRow(list, "posted"), "filterBox"), list));
        // The keys bring what they reach into view, both ways.
        for (int i = 0; i < 3; ++i)
            key(r, Qt::Key_Down);
        QVERIFY(header(list, "blacklist")->hasActiveFocus());
        QVERIFY(inView(header(list, "blacklist"), list));
        key(r, Qt::Key_Down);
        QVERIFY(one(list, "listSearch")->hasActiveFocus());
        key(r, Qt::Key_Down);
        QVERIFY(inView(header(list, "rating"), list));
    }

    void manyBoorusScroll()
    {
        QQuickItem *r = listRow();
        QVariantList boorus;
        for (int i = 0; i < 30; ++i)
            boorus << QVariantMap{{"id", i ? QString("b%1").arg(i) : "gelbooru"}, {"name", QString("Booru %1").arg(i)}};
        r->setProperty("boorus", boorus);
        r->setProperty("draft", "x");
        QQuickItem *list = openList(r);
        header(list, "booru")->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Return);
        QVERIFY(drawn(r));
        QVERIFY(inView(list->parentItem(), list));
        QVERIFY(inView(one(list, "listSearch"), list));
        QVERIFY(inView(header(list, "booru"), list));
        // The panel grew over the resting mouse: that is no mouse movement.
        QVERIFY(list->parentItem()->contains(list->parentItem()->mapFromScene(centerOf(one(r, "filterButton")))));
        QTRY_COMPARE(highlighted(list), QStringList{"booru"});
        QTest::qWait(100);
        QCOMPARE(highlighted(list), QStringList{"booru"});
        key(r, Qt::Key_Tab);
        const QList<QQuickItem *> rows = all(list, "booruRow");
        QCOMPARE(rows.size(), 30);
        for (int i = 1; i < rows.size(); ++i) {
            key(r, Qt::Key_Down);
            QCOMPARE(highlighted(list), QStringList{QString("booruRowBooru %1").arg(i)});
            QVERIFY2(inView(rows[i], list), qPrintable(QString::number(i)));
        }
        // Rows that scrolled under the resting pointer took nothing over.
        QVERIFY(drawn(r));
        QCOMPARE(highlighted(list), QStringList{"booruRowBooru 29"});
    }

    void oneHighlightInTheList()
    {
        QQuickItem *r = listRow();
        r->setProperty("boorus", twoBoorus());
        QQuickItem *list = openList(r);
        QCOMPARE(highlighted(list), QStringList());
        const QList<QQuickItem *> dots = all(filterRow(list, "rating"), "ratingDot");
        moveTo(dots.at(2));
        QCOMPARE(highlighted(list), QStringList{"rating"});
        QCOMPARE(rowName(list, "rating"), "Questionable");
        // A key takes over from the resting mouse, its choice's name too.
        key(r, Qt::Key_Down);
        key(r, Qt::Key_Down);
        QCOMPARE(highlighted(list), QStringList{"media"});
        QCOMPARE(rowName(list, "rating"), "Rating");
        key(r, Qt::Key_Right);
        QCOMPARE(rowName(list, "media"), "Images");
        QVERIFY(drawn(r));
        QCOMPARE(highlighted(list), QStringList{"media"});
        // The mouse takes over when it moves, and a key on a choice takes it back.
        moveTo(dots.at(1));
        QCOMPARE(highlighted(list), QStringList{"rating"});
        QCOMPARE(rowName(list, "rating"), "Sensitive");
        QCOMPARE(rowName(list, "media"), "Media");
        key(r, Qt::Key_Space);
        QCOMPARE(highlighted(list), QStringList{"media"});
        key(r, Qt::Key_Space);
        // Booru section: its current row only shows with the focus in it, or under the pointer.
        click(one(filterRow(list, "booru"), "filterRowName"));
        QVERIFY(drawn(r));
        QCOMPARE(highlighted(list), QStringList());
        const QList<QQuickItem *> rows = all(list, "booruRow");
        moveTo(rows.at(1));
        QCOMPARE(highlighted(list), QStringList{"booruRowSafebooru"});
        key(r, Qt::Key_Tab);
        QCOMPARE(highlighted(list), QStringList{"booruRowSafebooru"});
        key(r, Qt::Key_Up);
        QCOMPARE(highlighted(list), QStringList{"booruRowGelbooru"});
        // Moving on within the row under the pointer makes that one the current row again.
        QTest::mouseMove(r->window(), centerOf(rows.at(1)) + QPoint(3, 0));
        QCOMPARE(highlighted(list), QStringList{"booruRowSafebooru"});
        key(r, Qt::Key_Up);
        QCOMPARE(highlighted(list), QStringList{"booruRowGelbooru"});
        key(r, Qt::Key_Escape);
        QCOMPARE(highlighted(list), QStringList{"booru"});
    }

    // Enter in a date field with From after To: the field keeps the focus to be corrected.
    void enterWithInvertedDatesStaysInTheField()
    {
        QQuickItem *r = listRow();
        r->setProperty("draftFrom", "2026-02-01");
        r->setProperty("draftTo", "2026-01-01");
        QQuickItem *list = openList(r);
        click(one(filterRow(list, "posted"), "filterRowName"));
        QVERIFY(drawn(r));
        named(list, "From day")->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Tab);
        QPointer<QQuickItem> field = r->window()->activeFocusItem();
        QCOMPARE(accessibleName(field), "To day");
        QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
        key(r, Qt::Key_Return);
        QCOMPARE(r->window()->activeFocusItem(), field.get());
        QCOMPARE(section(r), "posted");
        QCOMPARE(spy.size(), 0);
        // From another row by keyboard: Posted's header takes the focus and shows it.
        QQuickItem *order = all(filterRow(list, "order"), "orderChoice").at(1);
        order->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Space);
        QCOMPARE(spy.size(), 0);
        QVERIFY(header(list, "posted")->hasActiveFocus());
        QCOMPARE(highlighted(list), QStringList{"posted"});
    }

    void listStaysInsideTheWindow()
    {
        QQuickItem *r = listRow();
        r->setX(38); // ends 2 px from the window's edge
        QQuickItem *panel = openList(r)->parentItem();
        QCOMPARE(sceneX(panel) + panel->width(), 888.0);
    }

    void sectionsAreBuiltWhenOpened()
    {
        QQuickItem *r = listRow();
        r->setProperty("boorus", twoBoorus());
        r->setProperty("booru", "safebooru");
        QQuickItem *list = openList(r);
        QVERIFY(all(list, "booruRow").isEmpty());
        QVERIFY(all(list, "clearDates").isEmpty());
        header(list, "booru")->forceActiveFocus(Qt::TabFocusReason);
        for (int i = 0; i < 2; ++i) { // the second time it is there already
            key(r, Qt::Key_Return);
            QCOMPARE(all(list, "booruRow").size(), 2);
            QVERIFY(all(list, "clearDates").isEmpty());
            key(r, Qt::Key_Tab);
            QCOMPARE(highlighted(list), QStringList{"booruRowSafebooru"});
            key(r, Qt::Key_Up);
            key(r, Qt::Key_Escape);
            QCOMPARE(all(list, "booruRow").size(), 2);
        }
    }

    // Nothing of the field stays open behind the list.
    void listClosesWhatIsOpenAtTheField()
    {
        QQuickItem *r = listRow();
        r->property("inputItem").value<QQuickItem *>()->forceActiveFocus();
        r->setProperty("suggestions", QVariantList{QVariantMap{{"name", "cat"}, {"category", "general"}, {"count", 1}}});
        r->setProperty("dismissed", false);
        QVERIFY(r->property("suggestOpen").toBool());
        r->setProperty("selecting", true);
        QSignalSpy exits(r, SIGNAL(exitSelection()));
        QVERIFY(QMetaObject::invokeMethod(popup(r, "filterList"), "openWith",
                                          Q_ARG(QVariant, QVariant::fromValue(one(r, "filterButton"))),
                                          Q_ARG(QVariant, "posted")));
        QVERIFY(!r->property("suggestOpen").toBool());
        QVERIFY(r->property("dismissed").toBool());
        QCOMPARE(exits.size(), 1);
    }

    void listControlsNameThemselves()
    {
        QQuickItem *r = listRow();
        r->setProperty("blacklistState", "on");
        QQuickItem *list = openList(r);
        const QList<QQuickItem *> controls = all(list, "filterPin") + all(list, "filterRowHeader") +
                                             all(list, "ratingDot") + all(list, "mediaToggle") +
                                             all(list, "orderChoice") + all(list, "listSearch");
        QCOMPARE(controls.size(), 6 + 6 + 4 + 3 + 4 + 1);
        for (QQuickItem *control : controls)
            QVERIFY2(!accessibleName(control).isEmpty(), qPrintable(control->objectName()));
        QCOMPARE(accessibleName(header(list, "posted")), "Posted: Any time");
    }

    // ---- the order icon --------------------------------------------------------------------

    void orderIconRestsAsAPlainIcon()
    {
        pin({"order"});
        QQuickItem *r = listRow(); // reduced motion
        QVERIFY(drawn(r));
        QQuickItem *item = one(r, "barItem_order");
        QQuickItem *icon = one(item, "orderIconRest"), *glyph = one(item, "orderIconGlyph");
        const auto rests = [&](const char *name) {
            return icon->isVisible() && icon->property("name").toString() == name &&
                   !glyph->isVisible();
        };
        QVERIFY(rests("sort"));
        r->setProperty("draftSort", "Random");
        QVERIFY(rests("shuffle"));

        motion()->setProperty("forceReduced", false);
        const bool animated = !motion()->property("reduced").toBool(); // the system's setting
        r->setProperty("draftSort", "Highest score");
        if (animated) {
            QVERIFY(glyph->isVisible());
            QVERIFY(!icon->isVisible());
            QCOMPARE(glyph->property("from").toString(), "shuffle");
            QCOMPARE(glyph->property("to").toString(), "star");
            QCOMPARE(glyph->property("progress").toReal(), 0.0);
            // In the plain icon's exact place.
            QCOMPARE(glyph->mapRectToScene(glyph->boundingRect()),
                     icon->mapRectToScene(icon->boundingRect()));
            // A change on the way starts over from the icon that was the target.
            QTRY_VERIFY(glyph->property("progress").toReal() > 0);
            r->setProperty("draftSort", "Oldest");
            QCOMPARE(glyph->property("from").toString(), "star");
            QCOMPARE(glyph->property("to").toString(), "up");
            QCOMPARE(glyph->property("progress").toReal(), 0.0);
        } else {
            r->setProperty("draftSort", "Oldest");
        }
        QTRY_VERIFY_WITH_TIMEOUT(rests("up"), 2000);

        // Nothing plays for an item out of sight.
        r->setVisible(false);
        r->setProperty("draftSort", "Newest");
        r->setVisible(true);
        QVERIFY(rests("sort"));
        // Hidden in the middle of a change, it is back at rest.
        QVERIFY(drawn(r));
        r->setProperty("draftSort", "Random");
        if (animated) {
            QTRY_VERIFY(glyph->property("progress").toReal() > 0);
            QVERIFY(glyph->isVisible());
        }
        r->setVisible(false);
        r->setVisible(true);
        QVERIFY(rests("shuffle"));
    }

    // ---- motion ----------------------------------------------------------------------------

    void barItemLeavesWithoutAJump()
    {
        const SteadyMotion steady;
        NEEDS_MOTION();
        QQuickItem *r = row();
        r->setProperty("resultTotal", 42);
        QVERIFY(drawn(r));
        QQuickItem *order = one(r, "barItem_order"), *rating = one(r, "barItem_rating");
        QQuickItem *filters = one(r, "filterButton"), *count = one(r, "resultTotal");
        const qreal filtersX = sceneX(filters), ratingX = sceneX(rating), countX = sceneX(count);
        r->setProperty("draftSort", "Random"); // counts in the badge at once
        call(r, "togglePin", "order");
        QCOMPARE(r->property("badgeCount").toInt(), 1);
        QVERIFY(order->isVisible());
        QVERIFY(!order->isEnabled());
        QList<qreal> filterXs, ratingXs, countXs;
        QVERIFY(sampleUntil(
            r->window(),
            [&] {
                filterXs << sceneX(filters);
                ratingXs << sceneX(rating);
                countXs << sceneX(count);
            },
            [&] { return !order->isVisible(); }));
        ratingXs.prepend(ratingX);
        countXs.prepend(countX);
        for (const qreal x : filterXs)
            QVERIFY2(std::abs(x - filtersX) < 0.01, text(filterXs));
        QVERIFY2(glides(ratingXs), text(ratingXs));
        QVERIFY2(glides(countXs), text(countXs));
        QCOMPARE(ratingXs.last(), ratingX + 32);
        QCOMPARE(countXs.last(), countX + 32);
        QVERIFY(drawn(r)); // that was the resting layout
        QCOMPARE(sceneX(rating), ratingXs.last());
        QCOMPARE(sceneX(count), countXs.last());
    }

    void barItemEntersFromZero()
    {
        const SteadyMotion steady;
        NEEDS_MOTION();
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        QQuickItem *media = one(r, "barItem_media"), *rating = one(r, "barItem_rating");
        const qreal ratingX = sceneX(rating);
        QList<qreal> widths, ratingXs;
        call(r, "togglePin", "media");
        QVERIFY(media->width() < 1);
        QVERIFY(sampleUntil(
            r->window(), [&] { widths << media->width(); ratingXs << sceneX(rating); },
            [&] { return media->width() == media->implicitWidth(); }));
        QVERIFY(media->implicitWidth() > 30);
        widths.prepend(0);
        ratingXs.prepend(ratingX);
        QVERIFY2(glides(widths), text(widths));
        QVERIFY2(glides(ratingXs), text(ratingXs));
        QCOMPARE(ratingXs.last(), ratingX - media->implicitWidth() - 2);
        QCOMPARE(media->parentItem()->opacity(), 1.0);
        QVERIFY(!media->clip());
    }

    void narrowingIsInstant()
    {
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        QVERIFY(atRest(r, {"rating", "order"}));
        r->setWidth(260);
        QCOMPARE(list(r, "barKeys"), QStringList());
        QVERIFY(atRest(r, {}));
        r->setWidth(860);
        QVERIFY(atRest(r, {"rating", "order"}));
        // Also in the middle of a change.
        QVERIFY(drawn(r));
        call(r, "togglePin", "media");
        r->setWidth(260);
        QVERIFY(atRest(r, {}));
    }

    // One pin too many for the row: all items go at once, and are back at once.
    void pinThatDoesNotFitIsInstant()
    {
        QQuickItem *r = row();
        r->setWidth(r->property("bareWidth").toReal() + r->property("pinnedWidth").toReal() + 10);
        QVERIFY(drawn(r));
        QVERIFY(atRest(r, {"rating", "order"}));
        call(r, "togglePin", "media");
        QVERIFY(atRest(r, {}));
        QVERIFY(drawn(r));
        call(r, "togglePin", "media");
        QVERIFY(atRest(r, {"rating", "order"}));
    }

    // The query keeps its 120 px while an item goes; the count comes when there is room for it.
    void countWaitsForTheLeavingItem()
    {
        const SteadyMotion steady;
        NEEDS_MOTION();
        QQuickItem *r = row();
        r->setProperty("resultTotal", 42);
        r->setWidth(r->property("bareWidth").toReal() + r->property("pinnedWidth").toReal() +
                    r->property("countWidth").toReal() - 1);
        QVERIFY(drawn(r));
        QQuickItem *count = one(r, "resultTotal"), *order = one(r, "barItem_order");
        QQuickItem *query = r->property("inputItem").value<QQuickItem *>()->parentItem()->parentItem();
        QVERIFY(!count->isVisible());
        call(r, "togglePin", "order");
        QList<qreal> widths;
        QList<bool> shown;
        QVERIFY(sampleUntil(
            r->window(), [&] { widths << query->width(); shown << (count->isVisible() && order->isVisible()); },
            [&] { return !order->isVisible(); }));
        QVERIFY2(*std::ranges::min_element(widths) >= 120, text(widths));
        QVERIFY(!shown.contains(true));
        QVERIFY(count->isVisible());
    }

    // Another view's filters are there at once; a filter that comes in the same view slides in.
    void switchingTheViewIsInstant()
    {
        pin({"rating", "blacklist"});
        QQuickItem *r = row();
        r->setProperty("viewKey", "a");
        QVERIFY(drawn(r));
        QVERIFY(atRest(r, {"rating"}));
        for (const bool viewFirst : {true, false}) {
            const char *state = viewFirst ? "on" : "";
            if (viewFirst)
                r->setProperty("viewKey", "b");
            r->setProperty("blacklistState", state);
            if (!viewFirst)
                r->setProperty("viewKey", "a");
            QVERIFY(atRest(r, viewFirst ? QStringList{"rating", "blacklist"} : QStringList{"rating"}));
            QVERIFY(drawn(r));
        }
        NEEDS_MOTION();
        r->setProperty("blacklistState", "on");
        QVERIFY(one(r, "barItem_blacklist")->width() < 30);
        QTRY_VERIFY(atRest(r, {"rating", "blacklist"}));
        // Out of sight (a selection stands in the row's place) nothing moves.
        r->setProperty("selecting", true);
        r->setProperty("blacklistState", "");
        r->setProperty("selecting", false);
        QVERIFY(atRest(r, {"rating"}));
    }

    // Another view's order is there at once too, whichever changes first.
    void switchingTheViewSwapsTheOrderIcon()
    {
        NEEDS_MOTION();
        pin({"order"});
        QQuickItem *r = row();
        r->setProperty("viewKey", "a");
        QVERIFY(drawn(r));
        QQuickItem *icon = one(r, "orderIconRest"), *glyph = one(r, "orderIconGlyph");
        const auto rests = [&](const char *name) {
            return icon->isVisible() && !glyph->isVisible() && icon->property("name").toString() == name;
        };
        r->setProperty("viewKey", "b");
        r->setProperty("draftSort", "Random");
        QVERIFY(rests("shuffle"));
        QVERIFY(drawn(r));
        r->setProperty("draftSort", "Oldest");
        r->setProperty("viewKey", "a");
        QVERIFY(rests("up"));
        QVERIFY(drawn(r));
        QVERIFY(rests("up"));
        r->setProperty("draftSort", "Newest"); // in the same view it plays
        QVERIFY(glyph->isVisible());
    }

    void leavingItemGivesUpTheFocus()
    {
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        QQuickItem *order = one(r, "barItem_order"), *filters = one(r, "filterButton");
        order->forceActiveFocus(Qt::TabFocusReason);
        const QPoint place = centerOf(order);
        call(r, "togglePin", "order");
        QVERIFY(filters->hasActiveFocus());
        QTest::mouseClick(r->window(), Qt::LeftButton, {}, place);
        QVERIFY(!opened(popup(r, "orderItemPop")) && !r->property("menuOpen").toBool());
        QTRY_VERIFY(!order->isVisible());
        // It had the focus before the list opened: the list keeps the keys, then the button has it.
        QQuickItem *rating = one(r, "barItem_rating");
        rating->forceActiveFocus(Qt::TabFocusReason);
        QQuickItem *list = openList(r);
        click(one(filterRow(list, "rating"), "filterPin"));
        QVERIFY(list->isAncestorOf(r->window()->activeFocusItem()));
        QVERIFY(QMetaObject::invokeMethod(popup(r, "filterList"), "closeExplicit"));
        QTRY_VERIFY(!popup(r, "filterList")->property("visible").toBool());
        QVERIFY(filters->hasActiveFocus());
    }

    void sectionAnimatesAsOne()
    {
        const SteadyMotion steady;
        NEEDS_MOTION();
        QQuickItem *r = row();
        QQuickItem *list = one(openList(r), "filterListContent");
        QQuickItem *head = header(list, "posted"), *next = filterRow(list, "order");
        QQuickItem *box = one(filterRow(list, "posted"), "filterBox");
        QQuickItem *clip = one(filterRow(list, "posted"), "filterSection");
        QQuickItem *chevron = one(head, "filterChevron");
        const qreal x = sceneX(head), y = yIn(head, list), nextY = yIn(next, list);
        const qreal mediaY = yIn(header(list, "media"), list);
        const qreal ratingY = yIn(header(list, "rating"), list);
        const qreal top = list->mapToScene({0, 0}).y();
        // The first time its contents are only just made; then closing, and opening again.
        for (const bool open : {true, false, true}) {
            QList<qreal> spreads{spread(list, "posted")}, nextYs{yIn(next, list)}, panel{list->height()};
            QList<qreal> contents;
            QByteArray wrong;
            click(one(head, "filterRowName"));
            QCOMPARE(section(r), open ? "posted" : "");
            QVERIFY(std::abs(spread(list, "posted") - spreads.first()) < 0.5);
            QVERIFY(sampleUntil(
                r->window(),
                [&] {
                    const qreal s = spread(list, "posted");
                    spreads << s;
                    nextYs << yIn(next, list);
                    panel << list->height();
                    if (s > 0)
                        contents << clip->height() / s;
                    if (std::abs(yIn(head, list) - (y + 6 * s)) > 0.5)
                        wrong += "header y ";
                    if (sceneX(head) != x)
                        wrong += "header x ";
                    if (std::abs(yIn(box, list) - yIn(head, list)) > 0.01)
                        wrong += "box top ";
                    if (std::abs(box->opacity() - s) > 0.01 ||
                        std::abs(chevron->rotation() - 180 * s) > 0.01)
                        wrong += "box or chevron ";
                    if (std::abs(yIn(next, list) - (nextY + 12 * s + clip->height())) > 0.01)
                        wrong += "next row ";
                    if (yIn(header(list, "media"), list) != mediaY ||
                        yIn(header(list, "rating"), list) != ratingY ||
                        list->mapToScene({0, 0}).y() != top)
                        wrong += "rows above ";
                },
                [&] { return spread(list, "posted") == (open ? 1 : 0); }));
            QVERIFY2(wrong.isEmpty(), wrong);
            QVERIFY2(glides(nextYs), text(nextYs));
            QVERIFY2(glides(panel), text(panel));
            QVERIFY(spreads.size() > 4);
            // The contents have their size from the first frame on.
            for (const qreal h : contents)
                QVERIFY2(std::abs(h - contents.first()) < 0.01, text(contents));
            const qreal last = nextYs.last(), height = panel.last();
            QVERIFY(open ? clip->height() > 100 : clip->height() == 0);
            QVERIFY(drawn(r));
            QCOMPARE(yIn(next, list), last);
            QCOMPARE(list->height(), height);
        }
    }

    // One section closes while the other opens, and the panel goes straight to its new height.
    void switchingSectionsIsOneMovement()
    {
        const SteadyMotion steady;
        NEEDS_MOTION();
        QQuickItem *r = row();
        r->setProperty("boorus", twoBoorus());
        QQuickItem *list = one(openList(r), "filterListContent");
        click(one(filterRow(list, "posted"), "filterRowName"));
        QTRY_COMPARE(spread(list, "posted"), 1.0);
        QVERIFY(drawn(r));
        QList<qreal> panel{list->height()};
        qreal worst = 0;
        click(one(filterRow(list, "booru"), "filterRowName"));
        QVERIFY(sampleUntil(
            r->window(),
            [&] {
                panel << list->height();
                worst = qMax(worst, std::abs(spread(list, "posted") + spread(list, "booru") - 1));
            },
            [&] { return spread(list, "booru") == 1 && spread(list, "posted") == 0; }));
        QVERIFY2(worst < 0.01, QByteArray::number(worst));
        QVERIFY2(glides(panel), text(panel));
    }

    // A closing section looks as it did open, and nothing in it can be used any more.
    void closingSectionKeepsItsLook()
    {
        const SteadyMotion steady;
        NEEDS_MOTION();
        QQuickItem *r = row();
        r->setProperty("boorus", twoBoorus());
        r->setProperty("draftFrom", "2026-01-01");
        QQuickItem *list = one(openList(r), "filterListContent");
        const struct { const char *key, *control, *press, *next; } sections[]{
            {"posted", "From day", "Clear dates", "order"},
            {"booru", "", "", ""}};
        for (const auto &[name, control, press, next] : sections) {
            const bool posted = qstrcmp(name, "posted") == 0;
            click(one(filterRow(list, name), "filterRowName"));
            QTRY_COMPARE(spread(list, name), 1.0);
            QVERIFY(drawn(r));
            QQuickItem *clip = one(filterRow(list, name), "filterSection");
            QQuickItem *shown = posted ? named(clip, control) : one(clip, "multiSwitch");
            QQuickItem *button = posted ? named(clip, press) : shown;
            QCOMPARE(opacityIn(shown, clip), 1.0);
            QSignalSpy multi(r, SIGNAL(multiToggled(bool)));
            // Closed with the focus inside: the row's header takes it.
            if (posted)
                shown->forceActiveFocus(Qt::TabFocusReason);
            popup(r, "filterList")->setProperty("openSection", "");
            if (posted)
                QVERIFY(header(list, name)->hasActiveFocus());
            click(button);
            QTest::wheelEvent(r->window(), centerOf(shown), {0, -120});
            QCOMPARE(r->property("draftFrom").toString(), "2026-01-01");
            QCOMPARE(multi.size(), 0);
            QVERIFY(!clip->isAncestorOf(r->window()->activeFocusItem()));
            // Tab goes past it, both ways.
            header(list, name)->forceActiveFocus(Qt::TabFocusReason);
            key(r, Qt::Key_Tab);
            QVERIFY(posted ? header(list, next)->hasActiveFocus()
                           : one(list, "listSearch")->hasActiveFocus());
            key(r, Qt::Key_Backtab);
            QVERIFY(header(list, name)->hasActiveFocus());
            QVERIFY(spread(list, name) > 0);
            QList<qreal> opacities;
            QVERIFY(sampleUntil(
                r->window(),
                [&] {
                    if (spread(list, name) > 0)
                        opacities << opacityIn(shown, clip) << opacityIn(button, clip);
                },
                [&] { return spread(list, name) == 0; }));
            QVERIFY(opacities.size() > 4);
            QVERIFY2(opacities.count(1.0) == opacities.size(), text(opacities));
            QVERIFY(!clip->isEnabled());
        }
    }

    // Where Tab only goes to text fields (a macOS setting), the closing section has the only ones.
    void tabPastAClosingSectionWithTextFieldsOnly()
    {
        NEEDS_MOTION();
        const auto before = QGuiApplication::styleHints()->tabFocusBehavior();
        const auto restore = qScopeGuard([&] { QGuiApplication::styleHints()->setTabFocusBehavior(before); });
        QQuickItem *r = row();
        QQuickItem *list = openList(r);
        click(one(filterRow(list, "posted"), "filterRowName"));
        QTRY_COMPARE(spread(list, "posted"), 1.0);
        QGuiApplication::styleHints()->setTabFocusBehavior(Qt::TabFocusTextControls);
        popup(r, "filterList")->setProperty("openSection", "");
        header(list, "posted")->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Tab);
        QVERIFY(spread(list, "posted") > 0);
        QVERIFY(header(list, "posted")->hasActiveFocus());
    }

    // Nor does what else fades out turn pale first.
    void closingPopoverKeepsItsLook()
    {
        const SteadyMotion steady;
        NEEDS_MOTION();
        pin({"posted"});
        QQuickItem *r = row();
        r->setProperty("draftFrom", "2026-01-01");
        QVERIFY(drawn(r));
        QObject *pop = popup(r, "postedItemPop");
        click(one(r, "barItem_posted"));
        QTRY_VERIFY(opened(pop));
        QQuickItem *content = contentOf(pop);
        QQuickItem *field = named(content, "From day"), *button = named(content, "Search");
        QVERIFY(QMetaObject::invokeMethod(pop, "closeExplicit"));
        QList<qreal> opacities;
        QVERIFY(sampleUntil(
            r->window(),
            [&] {
                if (pop->property("visible").toBool())
                    opacities << opacityIn(field, content) << opacityIn(button, content);
            },
            [&] { return !pop->property("visible").toBool(); }));
        QVERIFY2(!opacities.isEmpty() && opacities.count(1.0) == opacities.size(), text(opacities));
    }

    // Toggled with the mouse, the header's hover fill and the box fade into each other.
    void hoverFillFadesIntoTheBox()
    {
        const SteadyMotion steady;
        NEEDS_MOTION();
        QQuickItem *r = row();
        QQuickItem *list = openList(r);
        QQuickItem *head = header(list, "posted"), *box = one(filterRow(list, "posted"), "filterBox");
        moveTo(one(head, "filterRowName"));
        const auto fill = [head] { return qreal(head->property("color").value<QColor>().alphaF()); };
        QCOMPARE(fill(), 1.0);
        for (const bool open : {true, false}) {
            click(one(head, "filterRowName"));
            QList<qreal> sums{fill() + box->opacity()};
            QVERIFY(sampleUntil(r->window(), [&] { sums << fill() + box->opacity(); },
                                [&] { return spread(list, "posted") == (open ? 1 : 0); }));
            QVERIFY2(std::ranges::all_of(sums, [](qreal v) { return std::abs(v - 1) < 0.01; }), text(sums));
            QCOMPARE(fill(), open ? 0.0 : 1.0);
        }
    }

    // Setting or clearing dates leaves the section's height alone.
    void clearDatesHasItsPlace()
    {
        QQuickItem *r = listRow();
        QQuickItem *list = openList(r);
        click(one(filterRow(list, "posted"), "filterRowName"));
        QVERIFY(drawn(r));
        QQuickItem *clip = one(filterRow(list, "posted"), "filterSection");
        QQuickItem *clear = one(clip, "clearDates");
        const qreal height = clip->height();
        QVERIFY(!clear->isVisible());
        const std::pair<const char *, const char *> ranges[]{
            {"2026-12-20", ""}, {"", "2026-12-20"}, {"2025-12-20", "2026-11-20"}, {"2026-11-20", "2026-10-20"}};
        for (const auto &[from, to] : ranges) {
            r->setProperty("draftFrom", from);
            r->setProperty("draftTo", to);
            QVERIFY(drawn(r));
            QVERIFY(clear->isVisible());
            QCOMPARE(clip->height(), height);
            QQuickItem *summary = one(clip, "postedSummary");
            QVERIFY(!summary->property("truncated").toBool());
            QVERIFY(clear->x() >= summary->property("contentWidth").toReal());
            QVERIFY(inView(clear, list));
        }
        click(clear);
        QCOMPARE(r->property("dateCount").toInt(), 0);
        QVERIFY(drawn(r));
        QVERIFY(!clear->isVisible());
        QCOMPARE(clip->height(), height);
    }

    void quickRangesFromTheKeyboard()
    {
        QQuickItem *r = listRow();
        QQuickItem *list = openList(r);
        header(list, "posted")->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Return);
        QVERIFY(drawn(r));
        QQuickItem *clip = one(filterRow(list, "posted"), "filterSection");
        const QList<QQuickItem *> chips = all(clip, "datePreset");
        QCOMPARE(chips.size(), 6);
        const auto from = [r] { return r->property("draftFrom").toString(); };
        const auto rangeOf = [](QQuickItem *chip) {
            return plain(chip->property("modelData")).toMap().value("from").toString();
        };
        key(r, Qt::Key_Tab);
        QVERIFY(chips[0]->hasActiveFocus());
        key(r, Qt::Key_Left); // nothing before it
        QVERIFY(chips[0]->hasActiveFocus());
        key(r, Qt::Key_Right);
        key(r, Qt::Key_Tab);
        QVERIFY(chips[2]->hasActiveFocus());
        key(r, Qt::Key_Left);
        QVERIFY(chips[1]->hasActiveFocus());
        key(r, Qt::Key_Space);
        QCOMPARE(from(), rangeOf(chips[1]));
        QVERIFY(chips[1]->property("on").toBool());
        key(r, Qt::Key_Right);
        key(r, Qt::Key_Return);
        QCOMPARE(from(), rangeOf(chips[2]));
        QVERIFY(!chips[1]->property("on").toBool());
        // A key held down picks once.
        r->setProperty("draftFrom", "");
        for (const Qt::Key held : {Qt::Key_Space, Qt::Key_Return}) {
            QKeyEvent repeat(QEvent::KeyPress, held, Qt::NoModifier, QString(), true);
            QCoreApplication::sendEvent(r->window(), &repeat);
        }
        QCOMPARE(from(), QString());
        // The last one, then the fields.
        for (int i = 0; i < 3; ++i)
            key(r, Qt::Key_Right);
        QVERIFY(chips[5]->hasActiveFocus());
        key(r, Qt::Key_Right);
        QVERIFY(chips[5]->hasActiveFocus());
        key(r, Qt::Key_Tab);
        QQuickItem *field = named(clip, "From day");
        QVERIFY(field->hasActiveFocus());

        // Hover fills only while the mouse leads.
        r->setProperty("draftFrom", "2026-01-01");
        QVERIFY(drawn(r));
        QQuickItem *clear = one(clip, "clearDates");
        const QColor hover("#303848");
        const auto fill = [](QQuickItem *item) { return item->property("color").value<QColor>(); };
        auto *clearFill = clear->property("background").value<QQuickItem *>();
        for (QQuickItem *item : {chips[0], clear}) {
            QQuickItem *filled = item == clear ? clearFill : item;
            moveTo(item);
            QCOMPARE(fill(filled), hover);
            key(r, Qt::Key_Shift);
            QVERIFY2(fill(filled) != hover, qPrintable(item->objectName()));
            QTest::mouseMove(r->window(), centerOf(item) + QPoint(2, 0));
            QCOMPARE(fill(filled), hover);
        }
        // Clear dates goes with the dates: the field before it has the focus.
        clear->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Space);
        QCOMPARE(r->property("dateCount").toInt(), 0);
        QVERIFY(field->hasActiveFocus());

        // Out of reach once the section is closed.
        chips[3]->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Escape);
        QCOMPARE(section(r), QString());
        QVERIFY(header(list, "posted")->hasActiveFocus());
        key(r, Qt::Key_Tab);
        QVERIFY(header(list, "order")->hasActiveFocus());
    }

    void quickRangesOfAClosingSection()
    {
        NEEDS_MOTION();
        QQuickItem *r = row();
        QQuickItem *list = openList(r);
        click(one(filterRow(list, "posted"), "filterRowName"));
        QTRY_COMPARE(spread(list, "posted"), 1.0);
        QQuickItem *clip = one(filterRow(list, "posted"), "filterSection");
        QQuickItem *chip = all(clip, "datePreset").at(1);
        chip->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Escape);
        QVERIFY(header(list, "posted")->hasActiveFocus());
        chip->forceActiveFocus(Qt::TabFocusReason);
        key(r, Qt::Key_Space);
        QVERIFY(spread(list, "posted") > 0);
        QVERIFY(!clip->isAncestorOf(r->window()->activeFocusItem()));
        QCOMPARE(r->property("draftFrom").toString(), QString());
    }

    // The view's booru can't be used and no other can: the list and the menu say so.
    void noBooruAvailable()
    {
        for (const bool pinned : {true, false}) {
            pin(pinned ? QStringList{"booru"} : QStringList{});
            QQuickItem *r = listRow();
            r->setProperty("defaultBooru", "");
            QVERIFY(list(r, "filterKeys").contains("booru"));
            QVERIFY(drawn(r));
            QVERIFY(QMetaObject::invokeMethod(r, "openBooruMenu"));
            QObject *pop = popup(r, pinned ? "booruMenu" : "filterList");
            QTRY_VERIFY(opened(pop));
            QVERIFY(drawn(r));
            QQuickItem *none = one(contentOf(pop), "noBooru");
            QVERIFY(none->isVisible());
            QCOMPARE(none->property("text").toString(), "No booru available");
            QVERIFY(none->width() >= none->implicitWidth());
            for (const Qt::Key k : {Qt::Key_Tab, Qt::Key_Down, Qt::Key_End, Qt::Key_Return})
                key(r, k);
            r->setProperty("boorus", twoBoorus());
            QVERIFY(!none->isVisible());
        }
    }

    // ---- open popovers and what changes around them ------------------------------------------

    void destroyedRowLeavesNoLayers()
    {
        auto *layers = m_engine->singletonInstance<QObject *>("Panbooru", "Layers");
        const auto depth = [layers] { return layers->property("depth").toInt(); };
        const int before = depth();
        pin({"rating", "media", "posted", "order", "booru"});
        const char *popovers[] = {"filterList", "ratingItemPop", "mediaItemPop", "postedItemPop",
                                  "orderItemPop", "booruMenu", "ratingPop", "mediaPop", "sortPop",
                                  "datePop", "optionsPop", "filtersSheet", "tagMatchCard"};
        for (const char *name : popovers) {
            QQuickItem *r = listRow();
            r->setProperty("boorus", twoBoorus());
            QObject *pop = popup(r, name);
            if (pop->metaObject()->indexOfMethod("openFor(QVariant)") >= 0)
                QVERIFY(QMetaObject::invokeMethod(
                    pop, "openFor", Q_ARG(QVariant, QVariant::fromValue(one(r, "filterButton")))));
            else
                QVERIFY(QMetaObject::invokeMethod(pop, "open"));
            QTRY_VERIFY2(opened(pop), name);
            m_made.clear();
            QVERIFY2(depth() == before, name);
        }
        QQuickItem *r = listRow();
        r->property("inputItem").value<QQuickItem *>()->forceActiveFocus();
        r->setProperty("suggestions", QVariantList{QVariantMap{{"name", "cat"}, {"category", "general"}, {"count", 1}}});
        r->setProperty("dismissed", false);
        QVERIFY(r->property("suggestOpen").toBool());
        QCOMPARE(depth(), before + 1);
        m_made.clear();
        QCOMPARE(depth(), before);
    }

    void layoutChangesCloseThePopovers()
    {
        pin({"rating", "booru"});
        auto *w = window("Component.onCompleted: Shell.window = this\n"
                         "Component.onDestruction: Shell.window = null\n" + rowQml());
        QQuickItem *r = one(w->contentItem(), "row");
        r->setProperty("boorus", twoBoorus());
        const std::pair<const char *, std::function<void(bool)>> changes[]{
            {"selecting", [&](bool on) { r->setProperty("selecting", on); }},
            {"safe", [&](bool on) { r->setProperty("safeWorkspace", on); }},
            {"compact", [&](bool on) { w->setWidth(on ? 500 : 900); }}};
        for (const auto &[what, change] : changes) {
            for (const char *name : {"filterList", "ratingItemPop", "booruMenu"}) {
                QVERIFY(drawn(r));
                QObject *pop = popup(r, name);
                QVERIFY(QMetaObject::invokeMethod(
                    pop, "openFor", Q_ARG(QVariant, QVariant::fromValue(one(r, "filterButton")))));
                QTRY_VERIFY(opened(pop));
                change(true);
                QTRY_VERIFY2(!pop->property("visible").toBool(), what);
                change(false);
            }
        }
        // Back from the compact layout its sheet goes too.
        w->setWidth(500);
        QTRY_COMPARE(list(r, "barKeys"), QStringList());
        QObject *sheet = popup(r, "filtersSheet");
        QVERIFY(QMetaObject::invokeMethod(sheet, "open"));
        QTRY_VERIFY(opened(sheet));
        w->setWidth(900);
        QTRY_VERIFY(!sheet->property("visible").toBool());
    }

    // The sheet's Blacklist row says its state; the desktop tooltip's text is not repeated there.
    void sheetHasNoBlacklistText()
    {
        auto *w = window(rowQml());
        w->setWidth(411);
        QQuickItem *r = one(w->contentItem(), "row");
        r->setProperty("blacklistState", "on");
        r->setProperty("blacklistTooltip", "Left out: cat");
        QObject *sheet = popup(r, "filtersSheet");
        QVERIFY(QMetaObject::invokeMethod(sheet, "open"));
        QTRY_VERIFY(opened(sheet));
        QStringList texts;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
            if (item->isVisible() && item->inherits("QQuickText"))
                texts << item->property("text").toString();
            for (QQuickItem *child : item->childItems())
                walk(child);
        };
        walk(sheet->property("contentItem").value<QQuickItem *>());
        QVERIFY2(texts.contains("Tap to turn off"), qPrintable(texts.join("|")));
        QVERIFY2(!texts.contains("Left out: cat"), qPrintable(texts.join("|")));
    }

    void listFollowsTheRow()
    {
        auto *w = window("Item { objectName: \"page\"; width: 900; height: 700\n" + rowQml() + "}");
        QQuickItem *r = one(w->contentItem(), "row");
        QQuickItem *panel = openList(r)->parentItem();
        const auto off = [&] {
            return std::abs(sceneX(panel) + panel->width() - sceneX(r) - r->width());
        };
        QVERIFY(off() < 0.01);
        r->setWidth(700);
        QVERIFY2(off() < 0.01, QByteArray::number(off()));
        one(w->contentItem(), "page")->setX(60);
        QVERIFY2(off() < 0.01, QByteArray::number(off()));
        QVERIFY(opened(popup(r, "filterList")));
    }

    // What is revealed is followed until something else scrolls, to the end too.
    void revealFollowsUntilScrolled()
    {
        auto *w = window("RevealFlickable { id: flick; objectName: \"flick\"; width: 200; height: 100\n"
                         "contentHeight: column.height\n"
                         "function show() { reveal(target) }\n"
                         "Column { id: column; width: 200\n"
                         "Rectangle { objectName: \"above\"; width: 200; height: 200 }\n"
                         "Rectangle { id: target; width: 200; height: 30 }\n"
                         "Rectangle { objectName: \"below\"; width: 200; height: 300 } } }");
        QQuickItem *flick = one(w->contentItem(), "flick");
        QQuickItem *above = one(flick, "above"), *below = one(flick, "below");
        const auto y = [flick] { return flick->property("contentY").toReal(); };
        const auto revealed = [flick] { return flick->property("revealed").value<QQuickItem *>(); };
        const auto show = [flick] { return QMetaObject::invokeMethod(flick, "show"); };
        QVERIFY(drawn(flick));
        QVERIFY(show());
        QCOMPARE(y(), 140.0);
        above->setHeight(250);
        QTRY_COMPARE(y(), 190.0);
        // The content shrinks below the view: Flickable scrolls, not the user.
        below->setHeight(0);
        QTRY_COMPARE(y(), 180.0);
        QVERIFY(revealed());
        below->setHeight(300);
        QTRY_COMPARE(flick->property("contentHeight").toReal(), 580.0);
        QVERIFY(revealed());
        // By hand to the very end.
        flick->setProperty("contentY", 480);
        QVERIFY(!revealed());
        above->setHeight(200);
        QTRY_COMPARE(flick->property("contentHeight").toReal(), 530.0);
        QTRY_COMPARE(y(), 430.0);
        // A wheel motion under way ends where the item is shown.
        flick->setProperty("contentY", 0);
        QTest::wheelEvent(w, centerOf(flick), {0, -120});
        QTRY_VERIFY(y() > 5);
        QVERIFY(show());
        const qreal at = y();
        QTest::qWait(300);
        QCOMPARE(y(), at);
        QVERIFY(revealed());
    }

    // In a low window the rows scroll along with the section, without a step either way.
    void sectionGlidesInALowWindow()
    {
        const SteadyMotion steady;
        NEEDS_MOTION();
        QQuickItem *r = row();
        r->setProperty("blacklistState", "on");
        r->setProperty("boorus", twoBoorus());
        r->window()->resize(900, 300);
        QTRY_COMPARE(r->window()->contentItem()->height(), 300.0);
        QQuickItem *list = openList(r);
        QQuickItem *scroll = one(list, "filterListScroll");
        header(list, "booru")->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(drawn(r));
        for (const bool open : {true, false}) {
            QList<qreal> ys{scroll->property("contentY").toReal()};
            key(r, open ? Qt::Key_Return : Qt::Key_Escape);
            QVERIFY(sampleUntil(
                r->window(), [&] { ys << scroll->property("contentY").toReal(); },
                [&] { return spread(list, "booru") == (open ? 1 : 0); }));
            // Flickable rounds on the way. Closing, the rows fit again long before the end.
            QVERIFY2(open ? glides(ys, 3, 0.5) : std::ranges::is_sorted(ys, std::greater<qreal>()),
                     text(ys));
            QCOMPARE(ys.last(), open ? 50.5 : 0.0);
            QVERIFY(drawn(r));
            QCOMPARE(scroll->property("contentY").toReal(), ys.last());
            QVERIFY(inView(header(list, "booru"), list));
        }
    }

    // The booru menu fades out while the dates' message opens: that one has the keyboard.
    void nextPopoverKeepsTheFocus()
    {
        pin({"posted", "booru"});
        QQuickItem *r = row();
        r->setProperty("boorus", twoBoorus());
        r->setProperty("draftFrom", "2026-02-01");
        r->setProperty("draftTo", "2026-01-01");
        QVERIFY(drawn(r));
        QObject *menu = popup(r, "booruMenu"), *dates = popup(r, "postedItemPop");
        QVERIFY(QMetaObject::invokeMethod(r, "openBooruMenu"));
        QTRY_VERIFY(opened(menu));
        QVERIFY(QMetaObject::invokeMethod(r, "submit"));
        QTRY_VERIFY(opened(dates) && !menu->property("visible").toBool());
        QVERIFY(contentOf(dates)->hasActiveFocus() ||
                contentOf(dates)->isAncestorOf(r->window()->activeFocusItem()));
        key(r, Qt::Key_Escape);
        QTRY_VERIFY(!dates->property("visible").toBool());
        QVERIFY(one(r, "barItem_posted")->hasActiveFocus());
    }

    void searchButtonSlidesIn()
    {
        const SteadyMotion steady;
        NEEDS_MOTION();
        QQuickItem *r = row();
        QQuickItem *list = one(openList(r), "filterListContent");
        QQuickItem *slot = one(list, "listSearch")->parentItem();
        QList<qreal> panel{list->height()};
        click(all(filterRow(list, "rating"), "ratingDot").at(3));
        QVERIFY(slot->isEnabled());
        QVERIFY(sampleUntil(r->window(), [&] { panel << list->height(); },
                            [&] { return slot->height() == 40; }));
        QVERIFY2(glides(panel), text(panel));
        // It stays while the list fades out after its search, and is gone when it opens again.
        QObject *pop = popup(r, "filterList");
        click(one(list, "listSearch"));
        QVERIFY(QMetaObject::invokeMethod(r, "reset", Q_ARG(QVariant, QString()),
                                          Q_ARG(QVariant, QVariant()), Q_ARG(QVariant, QVariant())));
        QVERIFY(!r->property("dirty").toBool());
        QList<qreal> heights;
        QVERIFY(sampleUntil(
            r->window(),
            [&] {
                if (pop->property("visible").toBool())
                    heights << slot->height();
            },
            [&] { return !pop->property("visible").toBool(); }));
        QVERIFY2(!heights.isEmpty() && heights.count(40.0) == heights.size(), text(heights));
        openList(r);
        QCOMPARE(slot->height(), 0.0);
    }

    // A list opened for a section grows as a whole; one closed with a section open forgets it.
    void sectionsAreSetWhenTheListOpens()
    {
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        QObject *pop = popup(r, "filterList");
        QVERIFY(QMetaObject::invokeMethod(pop, "openWith",
                                          Q_ARG(QVariant, QVariant::fromValue(one(r, "filterButton"))),
                                          Q_ARG(QVariant, "posted")));
        QQuickItem *list = one(contentOf(pop), "filterListContent");
        QCOMPARE(spread(list, "posted"), 1.0);
        QTRY_VERIFY(opened(pop));
        QVERIFY(QMetaObject::invokeMethod(pop, "closeExplicit"));
        QTRY_VERIFY(!pop->property("visible").toBool());
        QCOMPARE(spread(list, "posted"), 0.0);
    }

    void livelyPopoversGrowFromTheOpener()
    {
        const SteadyMotion steady;
        NEEDS_MOTION();
        pin({"rating", "media", "posted", "order", "booru"});
        QQuickItem *r = row();
        r->setProperty("boorus", twoBoorus());
        QVERIFY(drawn(r));
        const QList<QPair<const char *, const char *>> popovers{
            {"filterList", "filterButton"},    {"ratingItemPop", "barItem_rating"},
            {"mediaItemPop", "barItem_media"}, {"postedItemPop", "barItem_posted"},
            {"orderItemPop", "barItem_order"}, {"booruMenu", "barItem_booru"}};
        for (const auto &[name, opener] : popovers) {
            QObject *pop = popup(r, name);
            click(one(r, opener));
            QVERIFY2(pop->property("visible").toBool(), name);
            QVERIFY2(pop->property("lively").toBool(), name);
            const auto place = [pop] {
                return QRectF(pop->property("x").toReal(), pop->property("y").toReal(),
                              pop->property("width").toReal(), pop->property("height").toReal());
            };
            QList<QRectF> places;
            QList<int> origins;
            QQuickItem *panel = contentOf(pop)->parentItem();
            QList<qreal> opacities, scales, tops;
            QVERIFY(sampleUntil(
                r->window(),
                [&] {
                    places << place();
                    origins << pop->property("transformOrigin").toInt();
                    opacities << panel->opacity();
                    scales << panel->scale();
                    tops << pop->property("background").value<QQuickItem *>()->mapToScene({0, 0}).y();
                },
                [&] { return opened(pop); }));
            QVERIFY2(opacities.first() < 1, text(opacities));
            opacities.prepend(0);
            QVERIFY2(glides(opacities), text(opacities));
            // QQuickItem ignores a change of its scale this small.
            QVERIFY2(scales.first() < 1 && qFuzzyCompare(scales.last(), 1.0), text(scales));
            // x and y are the resting place from the first frame on.
            const QRectF at = places.last();
            QCOMPARE(places.count(at), places.size());
            const bool right = centerOf(one(r, opener)).x() > at.center().x();
            QCOMPARE(origins.count(right ? QQuickItem::TopRight : QQuickItem::TopLeft), origins.size());
            tops.prepend(at.y() + 6);
            QVERIFY2(glides(tops), text(tops));
            QCOMPARE(tops.last(), at.y());
            // Out by an outside press.
            QTest::mouseClick(r->window(), Qt::LeftButton, {}, {5, 690});
            QVERIFY(r->property("menuOpen").toBool());
            qreal smallest = 1;
            QVERIFY(sampleUntil(r->window(), [&] { smallest = qMin(smallest, panel->scale()); },
                                [&] { return !pop->property("visible").toBool(); }));
            QVERIFY(!r->property("menuOpen").toBool());
            QVERIFY2(smallest < 1 && smallest >= 0.98, QByteArray::number(smallest));
        }
    }

    // Opened again while it fades out, a popover goes on from where it is.
    void reopeningGoesOnFromWhereItIs()
    {
        NEEDS_MOTION();
        pin({"booru"});
        QQuickItem *r = row();
        r->setProperty("boorus", twoBoorus());
        QVERIFY(drawn(r));
        QObject *menu = popup(r, "booruMenu");
        QVERIFY(QMetaObject::invokeMethod(r, "openBooruMenu"));
        QTRY_VERIFY(opened(menu));
        QQuickItem *panel = contentOf(menu)->parentItem();
        QVERIFY(QMetaObject::invokeMethod(menu, "closeExplicit"));
        QTRY_VERIFY(panel->opacity() < 0.9);
        const qreal opacity = panel->opacity();
        QVERIFY(QMetaObject::invokeMethod(r, "openBooruMenu"));
        QVERIFY(panel->opacity() >= opacity - 0.01);
        QTRY_VERIFY(opened(menu));
        QCOMPARE(panel->opacity(), 1.0);
        // Closed in the middle of opening, it is whole when it opens without motion.
        QVERIFY(QMetaObject::invokeMethod(menu, "closeExplicit"));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(r, "openBooruMenu"));
        QTRY_VERIFY(panel->opacity() > 0);
        QVERIFY(QMetaObject::invokeMethod(menu, "closeExplicit"));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(menu, "openFor",
                                          Q_ARG(QVariant, QVariant::fromValue(one(r, "filterButton")))));
        QVERIFY(!menu->property("lively").toBool());
        QVERIFY(opened(menu));
        QCOMPARE(panel->opacity(), 1.0);
        QCOMPARE(panel->scale(), 1.0);
        QCOMPARE(menu->property("background").value<QQuickItem *>()->mapToScene({0, 0}).y(),
                 menu->property("y").toReal());
    }

    void reducedMotionIsInstant()
    {
        const SteadyMotion steady;
        QQuickItem *r = listRow();
        QVERIFY(drawn(r));
        QObject *pop = popup(r, "filterList");
        click(one(r, "filterButton"));
        QCoreApplication::processEvents();
        QVERIFY(opened(pop));
        QQuickItem *list = one(contentOf(pop), "filterListContent");
        QCOMPARE(contentOf(pop)->parentItem()->opacity(), 1.0);
        QVERIFY(drawn(r));
        click(one(filterRow(list, "media"), "filterPin"));
        click(one(filterRow(list, "posted"), "filterRowName"));
        QCoreApplication::processEvents();
        QVERIFY(atRest(r, {"rating", "media", "order"}));
        QCOMPARE(spread(list, "posted"), 1.0);
        // The first frame shows it in full.
        QQuickItem *clip = one(filterRow(list, "posted"), "filterSection");
        QList<qreal> heights;
        QVERIFY(sampleUntil(r->window(), [&] { heights << clip->height(); },
                            [&] { return heights.size() == 5; }));
        QVERIFY2(heights.first() > 100 && heights.count(heights.first()) == 5, text(heights));
        QVERIFY(QMetaObject::invokeMethod(pop, "closeExplicit"));
        QCoreApplication::processEvents();
        QVERIFY(!pop->property("visible").toBool());
    }

    // Durations that are bindings follow the setting.
    void fadesFollowReducedMotion()
    {
        NEEDS_MOTION();
        QQuickItem *r = row();
        QVERIFY(drawn(r));
        QQuickItem *fill = all(one(r, "barItem_rating"), "ratingDot").at(3)->childItems().last();
        const auto alpha = [fill] { return fill->property("color").value<QColor>().alphaF(); };
        QCOMPARE(alpha(), 1.0f);
        motion()->setProperty("forceReduced", true);
        r->setProperty("draftRating", QStringList{"General"});
        const float at = alpha();
        motion()->setProperty("forceReduced", false);
        QCOMPARE(at, 0.0f);
        r->setProperty("draftRating", QStringList{"General", "Explicit"});
        QVERIFY(alpha() < 1);
        QTRY_COMPARE(alpha(), 1.0f);
    }
};

QTEST_MAIN(TstSearchBar)
#include "tst_searchbar.moc"
