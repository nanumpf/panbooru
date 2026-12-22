#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"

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
#include <QTemporaryDir>

#include <algorithm>
#include <functional>
#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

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

private slots:
    void initTestCase()
    {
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
    }

    void blacklistItemTogglesAtOnce()
    {
        pin({"rating", "order", "blacklist"});
        QQuickItem *r = row();
        r->setProperty("blacklistState", "on");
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

    // Until the filter list exists: the item's popover, or one at the filter button.
    void invertedDatesOpenPosted()
    {
        for (const bool pinned : {true, false}) {
            pin(pinned ? QStringList{"posted"} : QStringList{});
            QQuickItem *r = row();
            r->setProperty("draftFrom", "2026-02-01");
            r->setProperty("draftTo", "2026-01-01");
            QVERIFY(drawn(r));
            QSignalSpy spy(r, SIGNAL(search(QString,QVariant)));
            QVERIFY(QMetaObject::invokeMethod(r, "submit"));
            QObject *pop = popup(r, pinned ? "postedItemPop" : "datePop");
            QTRY_VERIFY(opened(pop));
            QCOMPARE(pop->property("anchor").value<QQuickItem *>(),
                     one(r, pinned ? "barItem_posted" : "filterButton"));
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
            QObject *pop = popup(r, pinned ? "postedItemPop" : "datePop");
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
        // The menu button's circle takes no room on desktop.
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
        // The menu button stands on an opaque circle, like the navigation pill, and keeps its touch
        // size; its own fill stays inside.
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
};

QTEST_MAIN(TstSearchBar)
#include "tst_searchbar.moc"
