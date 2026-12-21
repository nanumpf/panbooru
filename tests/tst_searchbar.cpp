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
        QQuickItem *r = row();
        r->setProperty("safeWorkspace", true);
        QVERIFY(!list(r, "filterKeys").contains("rating"));
        QVERIFY(!list(r, "barKeys").contains("rating"));
        QVERIFY(r->property("safeLocked").toBool());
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
    }
};

QTEST_MAIN(TstSearchBar)
#include "tst_searchbar.moc"
