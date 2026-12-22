#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"

#include <QtTest>

#include <QDir>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>

#include <algorithm>
#include <functional>
#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

// Even padding (docs/features/mockups/even-padding): a leading icon, cover or checkbox is
// centred in a square as tall as its container, so its left inset equals its top and bottom
// insets; popups pad the same on every side. Real Panbooru QML, offscreen, with an empty
// scratch library behind the AppContext.
class TstEvenPadding : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<panbooru::backend::Backend> m_backend;
    std::unique_ptr<ApiBridge> m_bridge;
    std::unique_ptr<panbooru::app::AppContext> m_context;
    std::unique_ptr<QQmlEngine> m_engine;
    std::vector<std::unique_ptr<QObject>> m_made;

    QObject *make(const QByteArray &qml)
    {
        QQmlComponent component(m_engine.get());
        component.setData("import QtQuick\nimport QtQuick.Controls.Basic\nimport Panbooru\n" + qml,
                          QUrl::fromLocalFile(m_dir.filePath("test.qml")));
        QObject *object = component.create();
        if (!object)
            qFatal("%s", qPrintable(component.errorString()));
        m_made.emplace_back(object);
        return object;
    }

    QQuickItem *item(const QByteArray &qml)
    {
        auto *it = qobject_cast<QQuickItem *>(make(qml));
        if (!it)
            qFatal("not an item");
        return it;
    }

    /// A shown offscreen window holding `body`; `pop` must name a popup in it.
    QQuickWindow *window(const QByteArray &body)
    {
        auto *w = qobject_cast<QQuickWindow *>(
            make("Window { width: 900; height: 700; visible: true\n" + body + "\n}"));
        if (!w)
            qFatal("not a window");
        if (!QTest::qWaitForWindowExposed(w))
            qFatal("window not exposed");
        return w;
    }

    /// Every item under `root` (visual tree) whose objectName is `name`.
    static QList<QQuickItem *> named(QQuickItem *root, const QString &name)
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

    // Items named `name` that are shown (delegates of other kinds keep theirs hidden).
    static QList<QQuickItem *> shown(QQuickItem *root, const QString &name)
    {
        QList<QQuickItem *> out = named(root, name);
        out.removeIf([](QQuickItem *item) { return !item->isVisible(); });
        return out;
    }

    static QQuickItem *one(QQuickItem *root, const QString &name)
    {
        const auto all = named(root, name);
        if (all.isEmpty())
            qFatal("no %s", qPrintable(name));
        return all.first();
    }

    static QPointF at(QQuickItem *item, QQuickItem *in) { return item->mapToItem(in, QPointF(0, 0)); }

    /// Left, top, right and bottom inset of `inner` inside `outer`.
    static QList<qreal> insets(QQuickItem *inner, QQuickItem *outer)
    {
        const QPointF p = at(inner, outer);
        return {p.x(), p.y(), outer->width() - p.x() - inner->width(), outer->height() - p.y() - inner->height()};
    }

    static QQuickItem *popupItem(QObject *popup)
    {
        // QQuickPopup's visual root: the item that holds background and contentItem.
        auto *bg = popup->property("background").value<QQuickItem *>();
        if (!bg || !bg->parentItem())
            qFatal("popup has no background");
        return bg->parentItem();
    }

    QObject *openPicker(QQuickWindow *w, const QVariantMap &options, const QVariantList &albums)
    {
        QObject *picker = w->property("picker").value<QObject *>();
        const QVariant anchor = QVariant::fromValue(w->contentItem());
        const QVariant posts = QVariantList{QVariantMap{{"remoteId", "1"}}};
        const QVariant opts = options;
        QMetaObject::invokeMethod(picker, "openFor", Q_ARG(QVariant, anchor), Q_ARG(QVariant, posts),
                                  Q_ARG(QVariant, opts));
        if (!QTest::qWaitFor([picker] { return picker->property("opened").toBool() && picker->property("loaded").toBool(); }, 5000))
            qFatal("album picker did not open");
        picker->setProperty("albums", albums);
        return picker;
    }

private slots:
    void initTestCase()
    {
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

    void cleanupTestCase()
    {
        m_made.clear();
        m_engine.reset();
        m_context.reset();
        m_bridge.reset();
        m_backend.reset();
    }

    // ---- popups and menus ------------------------------------------------------------------

    void themeTokens()
    {
        auto *t = item("Item { property int a: Theme.popupPadding; property int b: Theme.menuRowHeight\n"
                       "property int c: Theme.menuIconSize; property int d: Theme.menuTextX }");
        QCOMPARE(t->property("a").toInt(), 6);
        QCOMPARE(t->property("b").toInt(), 32);
        QCOMPARE(t->property("c").toInt(), 16);
        QCOMPARE(t->property("d").toInt(), 36);
    }

    // A popover's own padding applies to every side (it used to pin top and bottom to 9).
    void popoverPadsEvenly()
    {
        auto *w = window("property alias pop: p\nPopover { id: p; Item { width: 100; height: 40 } }\n"
                         "property alias wide: q\nPopover { id: q; padding: 11; Item { width: 100; height: 40 } }");
        for (const char *name : {"pop", "wide"}) {
            QObject *pop = w->property(name).value<QObject *>();
            QMetaObject::invokeMethod(pop, "openAt", Q_ARG(QVariant, QVariant::fromValue(w->contentItem())),
                                      Q_ARG(QVariant, 50), Q_ARG(QVariant, 50));
            QTRY_VERIFY(pop->property("opened").toBool());
            const qreal pad = pop->property("padding").toReal();
            QCOMPARE(pad, qstrcmp(name, "pop") == 0 ? 6.0 : 11.0);
            QCOMPARE(pop->property("leftPadding").toReal(), pad);
            QCOMPARE(pop->property("rightPadding").toReal(), pad);
            QCOMPARE(pop->property("topPadding").toReal(), pad);
            QCOMPARE(pop->property("bottomPadding").toReal(), pad);
            QMetaObject::invokeMethod(pop, "closeExplicit");
            QTRY_VERIFY(!pop->property("visible").toBool());
        }
    }

    // Context menu: 6 around the items; in a 32 px item a 16 px icon sits 8 from the left, top
    // and bottom, and the label starts at 36. Text-only menus keep their label at 10.
    void contextMenuEvenPadding()
    {
        auto *w = window("property alias menu: m\nContextMenu { id: m }");
        QObject *menu = w->property("menu").value<QObject *>();
        const QVariantList items{QVariantMap{{"id", "album"}, {"label", "Add to album"}, {"icon", "book-image"}},
                                 QVariantMap{{"id", "fav"}, {"label", "Favorite"}, {"icon", "heart"}}};
        QMetaObject::invokeMethod(menu, "show", Q_ARG(QVariant, QVariant::fromValue(w->contentItem())),
                                  Q_ARG(QVariant, 40), Q_ARG(QVariant, 40), Q_ARG(QVariant, items),
                                  Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(menu->property("opened").toBool());
        QQuickItem *root = popupItem(menu);

        const auto entries = named(root, "menuEntry");
        QCOMPARE(entries.size(), 2);
        QQuickItem *first = entries.first();
        QTRY_COMPARE(at(first, root), QPointF(6, 6));
        QCOMPARE(first->height(), 32.0);
        QCOMPARE(root->width() - at(first, root).x() - first->width(), 6.0);
        QQuickItem *last = entries.last();
        QCOMPARE(root->height() - at(last, root).y() - last->height(), 6.0);

        QQuickItem *icon = one(first, "menuIcon");
        QCOMPARE(icon->width(), 16.0);
        const auto in = insets(icon, first);
        QCOMPARE(in[0], 8.0);
        QCOMPARE(in[1], 8.0);
        QCOMPARE(in[3], 8.0);
        QCOMPARE(at(one(first, "menuLabel"), first).x(), 36.0);

        QMetaObject::invokeMethod(menu, "closeExplicit");
        QTRY_VERIFY(!menu->property("visible").toBool());
        const QVariantList plain{QVariantMap{{"id", "a"}, {"label", "Newest first"}}};
        QMetaObject::invokeMethod(menu, "show", Q_ARG(QVariant, QVariant::fromValue(w->contentItem())),
                                  Q_ARG(QVariant, 40), Q_ARG(QVariant, 40), Q_ARG(QVariant, plain),
                                  Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(menu->property("opened").toBool());
        QQuickItem *entry = one(popupItem(menu), "menuEntry");
        QTRY_COMPARE(at(one(entry, "menuLabel"), entry).x(), 10.0);
        QMetaObject::invokeMethod(menu, "closeExplicit");
        QTRY_VERIFY(!menu->property("visible").toBool());
    }

    // ---- album picker and checkboxes -------------------------------------------------------------

    // A checkbox's box sits as far from its left as from its top and bottom.
    void checkBoxEvenPadding()
    {
        auto *box = item("PbCheckBox { text: \"General\" }");
        auto *indicator = box->property("indicator").value<QQuickItem *>();
        QVERIFY(indicator);
        QCOMPARE(box->height(), 28.0);
        const auto in = insets(indicator, box);
        QCOMPARE(in[0], 5.0);
        QCOMPARE(in[1], 5.0);
        QCOMPARE(in[3], 5.0);
    }

    // Album picker: 6 around everything; a 28 px find field on top; 28 px rows with the 20 px
    // cover 4 from the row's left, top and bottom and the name at 32; no marks: albums the posts
    // are in come first, then a separator, then the rest; the quick add button 2 from the right,
    // top and bottom, shown only on the highlighted row or the quick add album; a name no album
    // has offers a create row of the same height (icon 6 on every side, label at 32).
    void albumPickerEvenPadding()
    {
        auto *w = window("property alias picker: pk\nAlbumPicker { id: pk }");
        QObject *picker = openPicker(w, {{"viewId", "v1"}},
                                     {QVariantMap{{"id", "a1"}, {"name", "Cats"}},
                                      QVariantMap{{"id", "a2"}, {"name", "Dogs"}}});
        QCOMPARE(picker->property("padding").toReal(), 6.0);
        QCOMPARE(picker->property("topPadding").toReal(), 6.0);
        QQuickItem *root = popupItem(picker);

        QQuickItem *find = one(root, "pickerFind");
        QCOMPARE(find->height(), 28.0);
        QTRY_VERIFY(find->hasActiveFocus());

        QTRY_VERIFY(shown(root, "pickerRow").size() == 2);
        QVERIFY(named(root, "pickerCheck").isEmpty());
        QQuickItem *row = shown(root, "pickerRow").first();
        QTRY_COMPARE(row->height(), 28.0);
        QQuickItem *cover = one(row, "pickerCover");
        QCOMPARE(cover->width(), 20.0);
        QCOMPARE(cover->height(), 20.0);
        auto in = insets(cover, row);
        QCOMPARE(in[0], 4.0);
        QCOMPARE(in[1], 4.0);
        QCOMPARE(in[3], 4.0);
        QCOMPARE(at(one(row, "pickerLabel"), row).x(), 32.0);

        // Nothing in an album: no separator, the given order.
        auto labels = [root] {
            QStringList out;
            QList<QQuickItem *> rows = shown(root, "pickerRow");
            std::sort(rows.begin(), rows.end(), [root](QQuickItem *x, QQuickItem *y) {
                return x->mapToItem(root, QPointF()).y() < y->mapToItem(root, QPointF()).y();
            });
            for (QQuickItem *r : rows)
                out << r->property("text").toString();
            return out;
        };
        auto separatorShown = [root] { return !shown(root, "pickerSeparator").isEmpty(); };
        QCOMPARE(labels(), (QStringList{"Cats", "Dogs"}));
        QVERIFY(!separatorShown());

        // The post is in Dogs: Dogs first, then the line, then Cats.
        picker->setProperty("memberships", QVariantList{QVariantMap{{"albumId", "a2"}, {"itemId", "i1"}}});
        QTRY_COMPARE(labels(), (QStringList{"Dogs", "Cats"}));
        QTRY_VERIFY(separatorShown());
        QQuickItem *separator = shown(root, "pickerSeparator").first();
        QCOMPARE(separator->parentItem()->height(), 9.0);
        QCOMPARE(separator->height(), 1.0);

        // Two posts, one in Dogs: Dogs stays on top and says how many.
        picker->setProperty("posts", QVariantList{QVariantMap{{"remoteId", "1"}}, QVariantMap{{"remoteId", "2"}}});
        QQuickItem *dogs = nullptr;
        for (QQuickItem *r : shown(root, "pickerRow"))
            if (r->property("text").toString() == "Dogs")
                dogs = r;
        QVERIFY(dogs);
        QQuickItem *count = one(dogs, "pickerCount");
        QTRY_VERIFY(count->isVisible());
        QCOMPARE(count->property("text").toString(), QStringLiteral("1 of 2"));
        QCOMPARE(labels(), (QStringList{"Dogs", "Cats"}));

        // The quick add button: 2 from the row's right, top and bottom, hidden at rest.
        QQuickItem *target = shown(root, "pickerTarget").first();
        QVERIFY(target->isVisible());
        QCOMPARE(target->opacity(), 0.0);
        in = insets(target, target->parentItem());
        QCOMPARE(in[1], 2.0);
        QCOMPARE(in[2], 2.0);
        QCOMPARE(in[3], 2.0);
        // Highlighted (Down from the field): shown.
        picker->setProperty("highlighted", 0);
        QTRY_COMPARE(target->opacity(), 1.0);
        // The name ends before the button.
        QQuickItem *label = one(dogs, "pickerLabel");
        QVERIFY(at(label, dogs).x() + label->width() + one(dogs, "pickerCount")->width()
                <= at(target, target->parentItem()).x());

        // A name no album has: the create row, highlighted, with the plus where the cover is.
        picker->setProperty("filterText", "Birds");
        QTRY_VERIFY(!shown(root, "pickerCreate").isEmpty());
        QTRY_VERIFY(shown(root, "pickerRow").isEmpty());
        QQuickItem *create = shown(root, "pickerCreate").first();
        QCOMPARE(create->height(), 28.0);
        QCOMPARE(create->property("text").toString(), QStringLiteral("Create album \u201cBirds\u201d"));
        in = insets(one(create, "pickerCreateIcon"), create);
        QCOMPARE(in[0], 6.0);
        QCOMPARE(in[1], 6.0);
        QCOMPARE(in[3], 6.0);
        QCOMPARE(at(one(create, "pickerCreateLabel"), create).x(), 32.0);
        QTRY_COMPARE(picker->property("highlighted").toInt(), 0);
        // An exact name (any case) offers no create row.
        picker->setProperty("filterText", "cats");
        QTRY_VERIFY(shown(root, "pickerCreate").isEmpty());

        QMetaObject::invokeMethod(picker, "closeExplicit");
        QTRY_VERIFY(!picker->property("visible").toBool());
    }

    // Query mode (a whole-query selection): the same rows without a quick add button.
    void albumPickerQueryRows()
    {
        auto *w = window("property alias picker: pk\nAlbumPicker { id: pk }");
        QObject *picker = openPicker(w, {{"whole", true}, {"selectionKey", "k"}},
                                     {QVariantMap{{"id", "a1"}, {"name", "Cats"}}});
        QQuickItem *root = popupItem(picker);
        QTRY_VERIFY(!named(root, "pickerRow").isEmpty());
        QQuickItem *row = named(root, "pickerRow").first();
        QTRY_COMPARE(row->height(), 28.0);
        QQuickItem *cover = one(row, "pickerCover");
        QCOMPARE(cover->width(), 20.0);
        const auto in = insets(cover, row);
        QCOMPARE(in[0], 4.0);
        QCOMPARE(in[1], 4.0);
        QCOMPARE(in[3], 4.0);
        QCOMPARE(at(one(row, "pickerLabel"), row).x(), 32.0);
        QVERIFY(!one(row, "pickerCount")->isVisible());
        QVERIFY(!one(root, "pickerTarget")->isVisible());
        QMetaObject::invokeMethod(picker, "closeExplicit");
        QTRY_VERIFY(!picker->property("visible").toBool());
    }

    // Clicks show at once and queue their saves: two quick clicks both move their rows above the
    // line. Saving fails here (the albums do not exist): nothing stays pending and it says so.
    void albumPickerQueuesClicks()
    {
        auto *w = window("property alias picker: pk\nAlbumPicker { id: pk }");
        QObject *picker = openPicker(w, {{"viewId", "v1"}},
                                     {QVariantMap{{"id", "a1"}, {"name", "Cats"}},
                                      QVariantMap{{"id", "a2"}, {"name", "Dogs"}},
                                      QVariantMap{{"id", "a3"}, {"name", "Fish"}}});
        QQuickItem *root = popupItem(picker);
        auto order = [root] {
            QList<QQuickItem *> rows = shown(root, "pickerRow");
            std::sort(rows.begin(), rows.end(), [root](QQuickItem *x, QQuickItem *y) {
                return x->mapToItem(root, QPointF()).y() < y->mapToItem(root, QPointF()).y();
            });
            QStringList out;
            for (QQuickItem *r : rows)
                out << r->property("text").toString();
            return out;
        };
        QTRY_COMPARE(order(), (QStringList{"Cats", "Dogs", "Fish"}));
        QMetaObject::invokeMethod(picker, "toggleAlbum", Q_ARG(QVariant, "a3"));
        QMetaObject::invokeMethod(picker, "toggleAlbum", Q_ARG(QVariant, "a2"));
        QCOMPARE(order(), (QStringList{"Dogs", "Fish", "Cats"}));
        QVERIFY(!shown(root, "pickerSeparator").isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!picker->property("busy").toBool()
                                     && picker->property("pending").toMap().isEmpty(), 5000);
        QCOMPARE(picker->property("message").toString(), QStringLiteral("Album could not be updated"));
        QMetaObject::invokeMethod(picker, "closeExplicit");
        QTRY_VERIFY(!picker->property("visible").toBool());
    }

    // Opened with a point (from the tile's context menu) the picker's corner is where the menu's
    // was: 4 right of and below the point, not below the anchor item.
    void albumPickerOpensAtPoint()
    {
        auto *w = window("property alias picker: pk\nAlbumPicker { id: pk }\n"
                         "property alias menu: m\nContextMenu { id: m }\n"
                         "property alias tile: t\nItem { id: t; x: 100; y: 60; width: 200; height: 150 }");
        auto *tile = w->property("tile").value<QQuickItem *>();
        QObject *menu = w->property("menu").value<QObject *>();
        const QVariant anchor = QVariant::fromValue(tile);
        const QVariant items = QVariantList{QVariantMap{{"id", "a"}, {"label", "Add to album"}}};
        QMetaObject::invokeMethod(menu, "show", Q_ARG(QVariant, anchor), Q_ARG(QVariant, 30), Q_ARG(QVariant, 20),
                                  Q_ARG(QVariant, items), Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(menu->property("opened").toBool());
        const QPointF menuAt(menu->property("x").toReal(), menu->property("y").toReal());
        QCOMPARE(menuAt, QPointF(134, 84));
        QMetaObject::invokeMethod(menu, "closeExplicit");

        QObject *picker = w->property("picker").value<QObject *>();
        const QVariant posts = QVariantList{QVariantMap{{"remoteId", "1"}}};
        const QVariant options = QVariantMap{{"viewId", "v1"}, {"at", QPointF(30, 20)}};
        QMetaObject::invokeMethod(picker, "openFor", Q_ARG(QVariant, anchor), Q_ARG(QVariant, posts),
                                  Q_ARG(QVariant, options));
        QTRY_VERIFY(picker->property("opened").toBool());
        QCOMPARE(QPointF(picker->property("x").toReal(), picker->property("y").toReal()), menuAt);
        QMetaObject::invokeMethod(picker, "closeExplicit");
        QTRY_VERIFY(!picker->property("visible").toBool());
    }

    // ---- scrolling behind a popup --------------------------------------------------------------

    // While a popover (context menu, album picker) is open, the wheel does not scroll the page
    // behind it; an outside press still closes it.
    void popoverBlocksScrollingBehind()
    {
        auto *w = window("property alias pop: p\nPopover { id: p; Item { width: 100; height: 40 } }\n"
                         "property alias view: f\n"
                         "Flickable { id: f; anchors.fill: parent; contentHeight: 5000\n"
                         "WheelScroller { flickable: f } }");
        auto *view = w->property("view").value<QQuickItem *>();
        QObject *pop = w->property("pop").value<QObject *>();
        const QPointF outside(w->width() - 20, w->height() - 20);
        auto wheel = [&] {
            QWheelEvent e(outside, w->mapToGlobal(outside), QPoint(), QPoint(0, -120), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(w, &e);
        };

        wheel();
        QTRY_VERIFY(view->property("contentY").toReal() > 0);
        view->setProperty("contentY", 0);
        QTest::qWait(250); // let the scroller's ease finish
        view->setProperty("contentY", 0);

        const QVariant anchor = QVariant::fromValue(w->contentItem());
        QMetaObject::invokeMethod(pop, "openFor", Q_ARG(QVariant, anchor));
        QTRY_VERIFY(pop->property("opened").toBool());
        wheel();
        QTest::qWait(250);
        QCOMPARE(view->property("contentY").toReal(), 0.0);

        QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, outside.toPoint());
        QTRY_VERIFY(!pop->property("visible").toBool());
        wheel();
        QTRY_VERIFY(view->property("contentY").toReal() > 0);
    }

    // While a context menu is open, what is behind it shows no hover effect, and the press that
    // closes the menu does not reach it. The next press does.
    void contextMenuShieldsWhatIsBehind()
    {
        auto *w = window("property alias menu: m\nContextMenu { id: m }\n"
                         "property int clicks: 0\n"
                         "property alias area: a\nproperty alias hover: h\n"
                         "MouseArea { id: a; anchors.fill: parent; hoverEnabled: true\n"
                         "acceptedButtons: Qt.AllButtons; onPressed: clicks++\n"
                         "HoverHandler { id: h } }");
        QObject *menu = w->property("menu").value<QObject *>();
        QObject *area = w->property("area").value<QObject *>();
        QObject *hover = w->property("hover").value<QObject *>();
        const QPoint outside(w->width() - 20, w->height() - 20);

        QTest::mouseMove(w, outside - QPoint(10, 10));
        QTest::mouseMove(w, outside);
        QTRY_VERIFY(area->property("containsMouse").toBool());
        QTRY_VERIFY(hover->property("hovered").toBool());

        const QVariant anchor = QVariant::fromValue(w->contentItem());
        const QVariant items = QVariantList{QVariantMap{{"id", "a"}, {"label", "Open"}}};
        QMetaObject::invokeMethod(menu, "show", Q_ARG(QVariant, anchor), Q_ARG(QVariant, 30), Q_ARG(QVariant, 20),
                                  Q_ARG(QVariant, items), Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(menu->property("opened").toBool());
        QTest::mouseMove(w, outside - QPoint(10, 10));
        QTest::mouseMove(w, outside);
        QTRY_VERIFY(!area->property("containsMouse").toBool());
        QTRY_VERIFY(!hover->property("hovered").toBool());

        QTest::mouseClick(w, Qt::RightButton, Qt::NoModifier, outside);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QCOMPARE(w->property("clicks").toInt(), 0);

        QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, outside);
        QCOMPARE(w->property("clicks").toInt(), 1);
        QTRY_VERIFY(area->property("containsMouse").toBool());
    }

    // A menu item is highlighted while the pointer is on it and not after the pointer leaves
    // the menu.
    void contextMenuHighlightEndsWhenPointerLeaves()
    {
        auto *w = window("property alias menu: m\nContextMenu { id: m }");
        QObject *menu = w->property("menu").value<QObject *>();
        const QVariant anchor = QVariant::fromValue(w->contentItem());
        const QVariant items = QVariantList{QVariantMap{{"id", "a"}, {"label", "Open"}},
                                            QVariantMap{{"id", "b"}, {"label", "Close"}}};
        QMetaObject::invokeMethod(menu, "show", Q_ARG(QVariant, anchor), Q_ARG(QVariant, 30), Q_ARG(QVariant, 20),
                                  Q_ARG(QVariant, items), Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(menu->property("opened").toBool());
        const auto entries = named(w->contentItem()->parentItem() ? w->contentItem()->parentItem() : w->contentItem(),
                                   "menuEntry");
        QCOMPARE(entries.size(), 2);
        const QPoint on = entries[1]->mapToScene(QPointF(20, 10)).toPoint();
        QTest::mouseMove(w, on - QPoint(2, 2));
        QTest::mouseMove(w, on);
        QTRY_COMPARE(menu->property("currentIndex").toInt(), 1);

        const QPoint outside(w->width() - 20, w->height() - 20);
        QTest::mouseMove(w, outside - QPoint(10, 10));
        QTest::mouseMove(w, outside);
        QTRY_COMPARE(menu->property("currentIndex").toInt(), -1);
        QMetaObject::invokeMethod(menu, "closeExplicit");
        QTRY_VERIFY(!menu->property("visible").toBool());
    }

    // ---- buttons and text fields ---------------------------------------------------------------

    // A text button's leading icon is as far from the left as from the top and bottom; text-only
    // buttons keep 16 on both sides.
    void buttonIconEvenPadding()
    {
        auto *b = item("PbButton { iconName: \"plus\"; text: \"Create album\" }");
        QCOMPARE(b->height(), 34.0);
        auto in = insets(one(b, "buttonIcon"), b);
        QCOMPARE(in[0], 9.0);
        QCOMPARE(in[1], 9.0);
        QCOMPARE(in[3], 9.0);
        QCOMPARE(b->property("rightPadding").toReal(), 16.0);

        auto *small = item("PbButton { iconName: \"plus\"; text: \"Add\"; implicitHeight: 30 }");
        in = insets(one(small, "buttonIcon"), small);
        QCOMPARE(in[0], 7.0);
        QCOMPARE(in[1], 7.0);

        auto *plain = item("PbButton { text: \"Cancel\" }");
        QCOMPARE(plain->property("leftPadding").toReal(), 16.0);
        QCOMPARE(plain->property("rightPadding").toReal(), 16.0);
    }

    // A text field's leading icon: (height - 16) / 2 from the left, top and bottom.
    void fieldIconEvenPadding()
    {
        for (int h : {30, 32, 36}) {
            auto *f = item("PbTextField { width: 240; leadingIcon: \"search\"; implicitHeight: "
                           + QByteArray::number(h) + " }");
            QCOMPARE(f->height(), qreal(h));
            const auto in = insets(one(f, "fieldIcon"), f);
            const qreal want = (h - 16) / 2.0;
            QCOMPARE(in[0], want);
            QCOMPARE(in[1], want);
            QCOMPARE(in[3], want);
            QCOMPARE(f->property("leftPadding").toReal(), want + 16 + 8);
        }
    }

    // ---- toast and search pill -----------------------------------------------------------------

    // Toast: the icon 10 from the left, top and bottom; the Undo button 5 from the right, top and
    // bottom.
    void toastEvenPadding()
    {
        auto *w = window("property alias pill: p\nToastPill { id: p; x: 20; y: 20; width: implicitWidth\n"
                         "tid: \"t\"; message: \"Added to Wallpapers\"; tone: \"success\"; actionLabel: \"Undo\" }");
        auto *pill = w->property("pill").value<QQuickItem *>();
        QCOMPARE(pill->height(), 36.0);
        QQuickItem *icon = one(pill, "toastIcon");
        QTRY_COMPARE(at(icon, pill).x(), 10.0);
        auto in = insets(icon, pill);
        QCOMPARE(in[1], 10.0);
        QCOMPARE(in[3], 10.0);
        in = insets(one(pill, "toastAction"), pill);
        QCOMPARE(in[1], 5.0);
        QCOMPARE(in[2], 5.0);
        QCOMPARE(in[3], 5.0);
    }

    // Search pill: its buttons 4 from the top and bottom, save-search 4 from the left end and Search
    // 4 from the right end.
    void searchPillEvenPadding()
    {
        auto *w = window("property alias row: r\nSearchRow { id: r; x: 10; y: 10; width: 860 }");
        auto *row = w->property("row").value<QQuickItem *>();
        QQuickItem *pill = one(row, "searchPill");
        QTRY_COMPARE(pill->width(), 860.0);
        QCOMPARE(pill->height(), 38.0);
        QCOMPARE(at(pill, row).y(), 3.0);
        QTRY_COMPARE(insets(one(row, "searchButton"), pill)[2], 4.0);
        QCOMPARE(insets(one(row, "saveButton"), pill)[0], 4.0);
        for (const char *name : {"saveButton", "filterButton", "searchButton"}) {
            QQuickItem *button = one(row, name);
            QCOMPARE(button->width(), 30.0);
            const auto in = insets(button, pill);
            QCOMPARE(in[1], 4.0);
            QCOMPARE(in[3], 4.0);
        }
        // Without save-search the query starts 14 from the end.
        row->setProperty("showSaveSearch", false);
        auto *input = row->property("inputItem").value<QQuickItem *>();
        QTRY_COMPARE(at(input, pill).x(), 14.0);
    }

    // ---- back / forward pill -------------------------------------------------------------------

    // Sidebar toggle, back and forward side by side, 30 px each and 4 px from every edge; back
    // and forward follow the history, and a press on a dimmed one does not reach what is under
    // the pill.
    void navPill()
    {
        auto *w = window("property alias pill: p\nproperty int under: 0\n"
                         "function go(page) { Router.go(page); }\nfunction reset() { Router.reset(\"explore\"); }\n"
                         "function page() { return Router.page; }\n"
                         "MouseArea { anchors.fill: parent; onClicked: parent.Window.window.under++ }\n"
                         "NavPill { id: p; x: 26; y: 13 }");
        auto *pill = w->property("pill").value<QQuickItem *>();
        QQuickItem *toggle = one(pill, "sidebarToggle");
        QQuickItem *back = one(pill, "navBack");
        QQuickItem *forward = one(pill, "navForward");
        QTRY_COMPARE(at(forward, pill).x(), 64.0);
        QCOMPARE(pill->width(), 98.0);
        for (QQuickItem *button : {toggle, back, forward}) {
            QVERIFY(button->isVisible());
            QCOMPARE(button->width(), 30.0);
            QCOMPARE(button->height(), 30.0);
        }
        const auto left = insets(toggle, pill);
        QCOMPARE(left[0], 4.0);
        QCOMPARE(left[1], 4.0);
        QCOMPARE(left[3], 4.0);
        QCOMPARE(insets(forward, pill)[2], 4.0);
        QCOMPARE(at(back, pill).x(), at(toggle, pill).x() + toggle->width());

        const auto click = [&](QQuickItem *item) {
            QTest::mouseClick(w, Qt::LeftButton, {}, item->mapToScene(item->boundingRect().center()).toPoint());
        };
        const auto page = [&] {
            QVariant out;
            QMetaObject::invokeMethod(w, "page", Q_RETURN_ARG(QVariant, out));
            return out.toString();
        };
        QMetaObject::invokeMethod(w, "reset");
        QVERIFY(!back->isEnabled());
        QVERIFY(!forward->isEnabled());
        click(back);
        QCOMPARE(w->property("under").toInt(), 0);
        QMetaObject::invokeMethod(w, "go", Q_ARG(QVariant, QStringLiteral("albums")));
        QVERIFY(back->isEnabled());
        click(back);
        QCOMPARE(page(), QStringLiteral("explore"));
        QVERIFY(!back->isEnabled());
        QVERIFY(forward->isEnabled());
        click(forward);
        QCOMPARE(page(), QStringLiteral("albums"));
        QMetaObject::invokeMethod(w, "reset");
    }

    // The pill's sidebar toggle: each click flips the sidebar, in a narrow window its drawer.
    void sidebarToggle()
    {
        auto *w = window("property alias pill: p\nreadonly property bool shown: Shell.sidebarShown\n"
                         "readonly property bool drawer: Shell.drawerOpen\n"
                         "Component.onCompleted: Shell.window = this\nComponent.onDestruction: Shell.window = null\n"
                         "NavPill { id: p; x: 26; y: 13 }");
        auto *pill = w->property("pill").value<QQuickItem *>();
        QQuickItem *button = one(pill, "sidebarToggle");
        const QPoint center = button->mapToScene(button->boundingRect().center()).toPoint();
        QVERIFY(w->property("shown").toBool());
        QTest::mouseClick(w, Qt::LeftButton, {}, center);
        QVERIFY(!w->property("shown").toBool());
        QTest::mouseClick(w, Qt::LeftButton, {}, center);
        QVERIFY(w->property("shown").toBool());

        w->setWidth(500);
        QTRY_VERIFY(!w->property("shown").toBool()); // the drawer is closed
        QTest::mouseClick(w, Qt::LeftButton, {}, center);
        QVERIFY(w->property("drawer").toBool());
        QVERIFY(w->property("shown").toBool());
        QTest::mouseClick(w, Qt::LeftButton, {}, center);
        QVERIFY(!w->property("drawer").toBool());
        w->setWidth(900); // later tests measure the desktop layout
    }

    // A page's top row starts 6 px after the pill, also in the compact layout, where the pill
    // is the same.
    void navInsetLeavesSixPixels()
    {
        auto *w = window("property alias pill: p\n"
                         "readonly property int inset: Shell.navInset\n"
                         "readonly property int pillWidth: Shell.navPillWidth\n"
                         "readonly property bool compact: Shell.compact\n"
                         "Component.onCompleted: Shell.window = this\nComponent.onDestruction: Shell.window = null\n"
                         "NavPill { id: p; x: 26; y: 13 }");
        auto *pill = w->property("pill").value<QQuickItem *>();
        QCOMPARE(w->property("pillWidth").toInt(), 98);
        QCOMPARE(w->property("inset").toInt() - w->property("pillWidth").toInt(), 6);

        w->setWidth(500);
        QTRY_VERIFY(w->property("compact").toBool());
        QCOMPARE(w->property("pillWidth").toInt(), 98);
        QCOMPARE(w->property("inset").toInt() - w->property("pillWidth").toInt(), 6);
        QVERIFY(one(pill, "sidebarToggle")->isVisible());
        QCOMPARE(at(one(pill, "sidebarToggle"), pill).x(), 4.0);
        QCOMPARE(at(one(pill, "navBack"), pill).x(), 34.0);
        QCOMPARE(insets(one(pill, "navForward"), pill)[2], 4.0);
        w->setWidth(900); // later tests measure the desktop layout
        QTRY_VERIFY(!w->property("compact").toBool());
    }

    // ---- workspace chip and picker row ---------------------------------------------------------

    // Sidebar workspace chip: the 14 px shield 7 from the left, top and bottom, like the log-out
    // icon on the right; without the shield the name starts 9 from the left.
    void workspaceChipEvenPadding()
    {
        auto *chip = item("WorkspaceChip { name: \"Default\"; safe: true; room: 200 }");
        QCOMPARE(chip->height(), 28.0);
        QQuickItem *shield = one(chip, "chipShield");
        QCOMPARE(shield->width(), 14.0);
        auto in = insets(shield, chip);
        QCOMPARE(in[0], 7.0);
        QCOMPARE(in[1], 7.0);
        QCOMPARE(in[3], 7.0);
        in = insets(one(chip, "chipLeave"), chip);
        QCOMPARE(in[1], 7.0);
        QCOMPARE(in[2], 7.0);
        QCOMPARE(in[3], 7.0);

        auto *plain = item("WorkspaceChip { name: \"Default\"; safe: false; room: 200 }");
        QCOMPARE(at(one(plain, "chipName"), plain).x(), 9.0);
    }

    // Workspace picker row: the buttons as far from the right as from the top and bottom, the
    // name block as far from the left.
    void workspaceRowEvenPadding()
    {
        auto *w = window("property alias row: r\nWorkspaceRow { id: r; width: 468; name: \"Default\"; "
                         "detail: \"Last used 3 min ago\" }");
        auto *row = w->property("row").value<QQuickItem *>();
        QCOMPARE(row->height(), 56.0);
        QQuickItem *buttons = one(row, "rowButtons");
        QTRY_VERIFY(buttons->width() > 0);
        const auto in = insets(buttons, row);
        QCOMPARE(buttons->height(), 30.0);
        QCOMPARE(in[1], 13.0);
        QCOMPARE(in[2], 13.0);
        QCOMPARE(in[3], 13.0);
        QCOMPARE(at(one(row, "rowText"), row).x(), 13.0);
    }
};

QTEST_MAIN(TstEvenPadding)
#include "tst_evenpadding.moc"
