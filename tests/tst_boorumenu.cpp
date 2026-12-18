#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"
#include "booruscontroller.h"
#include "backend/source/booruregistry.h"
#include "backendtestutil.h"
#include "core/booruprofile.h"

#include <QtTest>

#include <QBuffer>
#include <QDir>
#include <QImage>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <functional>
#include <memory>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

// The booru menu in the search field (SearchRow's layers icon and the booru at the field's left,
// BooruMenu) and BooruIcon's letter tile, from the real Panbooru module (offscreen). The engine
// gets an empty scratch library, as the app's controllers expect an AppContext.
class TstBooruMenu : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;
    std::unique_ptr<panbooru::backend::Backend> m_backend;
    std::unique_ptr<ApiBridge> m_bridge;
    std::unique_ptr<panbooru::app::AppContext> m_context;
    std::unique_ptr<QQmlEngine> m_engine;
    std::vector<std::unique_ptr<QObject>> m_made;

    static QString pngUrl()
    {
        QImage image(4, 4, QImage::Format_ARGB32);
        image.fill(Qt::red);
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(bytes.toBase64());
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

    /// A window holding a SearchRow with `boorus` (a JS array), on `booru`; Gelbooru is the
    /// default.
    QQuickItem *row(const QByteArray &boorus, const QByteArray &booru)
    {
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

    void cleanup() { m_made.clear(); }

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
        QQuickItem *button = one->findChild<QQuickItem *>("booruButton");
        QVERIFY(button);
        QVERIFY(!button->isVisible());
        QQuickItem *two = row("[{ id: 'gelbooru', name: 'Gelbooru', icon: '' },"
                              " { id: 'tbib.org', name: 'TBIB', icon: '' }]",
                              "gelbooru");
        QVERIFY(two->findChild<QQuickItem *>("booruButton")->isVisible());
        // The first filter icon: left of the rating button.
        QQuickItem *rating = two->findChild<QQuickItem *>("ratingButton");
        QVERIFY(rating);
        QQuickItem *layers = two->findChild<QQuickItem *>("booruButton");
        QVERIFY(layers->mapToScene({0, 0}).x() < rating->mapToScene({0, 0}).x());
    }

    void defaultShowsNoName()
    {
        QQuickItem *r = row(threeBoorus(), "gelbooru");
        QQuickItem *chip = r->findChild<QQuickItem *>("booruChip");
        QVERIFY(chip);
        QVERIFY(!chip->isVisible());
        // Pages without boorus (Favorites, albums) show none either.
        QQuickItem *plain = row("[]", "");
        QVERIFY(!plain->findChild<QQuickItem *>("booruChip")->isVisible());
        QVERIFY(!plain->findChild<QQuickItem *>("booruButton")->isVisible());
    }

    void otherBooruShowsIconAndName()
    {
        QQuickItem *r = row(threeBoorus(), "rule34.xxx");
        QQuickItem *chip = r->findChild<QQuickItem *>("booruChip");
        QVERIFY(chip->isVisible());
        QQuickItem *name = chip->findChild<QQuickItem *>("booruChipName");
        QVERIFY(name);
        QCOMPARE(name->property("text").toString(), QString("Rule34.xxx"));
        QQuickItem *icon = chip->findChild<QQuickItem *>("booruIcon");
        QVERIFY(icon && icon->isVisible());
        QCOMPARE(icon->property("name").toString(), QString("Rule34.xxx"));
        // Left of the query.
        QQuickItem *input = r->property("inputItem").value<QQuickItem *>();
        QVERIFY(chip->mapToScene({chip->width(), 0}).x() <= input->mapToScene({0, 0}).x());
        // Backspace in the empty field leaves it.
        input->forceActiveFocus();
        QTest::keyClick(r->window(), Qt::Key_Backspace);
        QVERIFY(chip->isVisible());
        QCOMPARE(r->property("draft").toString(), QString());
        // A click on it opens the menu.
        QTest::mouseClick(r->window(), Qt::LeftButton, {},
                          chip->mapToScene({chip->width() / 2, chip->height() / 2}).toPoint());
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
    }

    void menuListsOnlyUsable()
    {
        QQuickItem *r = row(threeBoorus(), "safebooru.org");
        open(r);
        QObject *menu = menuOf(r);
        QCOMPARE(rows(menu).size(), 3);
        QCOMPARE(texts(menu), (QStringList{"Gelbooru", "Safebooru", "Rule34.xxx"}));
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
        // The layers button opens it, like the other filter buttons.
        QQuickItem *button = r->findChild<QQuickItem *>("booruButton");
        QTest::mouseClick(r->window(), Qt::LeftButton, {},
                          button->mapToScene({button->width() / 2, button->height() / 2})
                              .toPoint());
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QTRY_VERIFY(!menuOf(r)->property("visible").toBool());
        QVERIFY(r->property("inputItem").value<QQuickItem *>()->hasActiveFocus());
        // A right-click opens it too.
        QTest::mouseClick(r->window(), Qt::RightButton, {},
                          button->mapToScene({button->width() / 2, button->height() / 2})
                              .toPoint());
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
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

        auto *withIcon = qobject_cast<QQuickItem *>(
            make("BooruIcon { size: 20; name: 'tbib'; icon: '" + pngUrl().toLatin1() + "' }"));
        QCOMPARE(withIcon->width(), 20.0);
        QTRY_VERIFY(withIcon->findChild<QQuickItem *>("booruImage")->isVisible());
        QVERIFY(!withIcon->findChild<QQuickItem *>("booruLetter")->isVisible());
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
        QCOMPARE(sections.last().toMap().value("id").toString(), QString("boorus"));
        QCOMPARE(sections.last().toMap().value("label").toString(), QString("Boorus"));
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
        QVERIFY(runOn(*m_backend, &panbooru::backend::BooruRegistry::remove,
                      QString("tbib.org"))
                    .ok);
    }
};

QTEST_MAIN(TstBooruMenu)
#include "tst_boorumenu.moc"
