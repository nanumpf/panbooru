#include "apibridge.h"
#include "appcontext.h"
#include "backend/backend.h"
#include "booruscontroller.h"
#include "backend/net/gelboorufetcher.h"
#include "fakehttpserver.h"
#include "workspacecontroller.h"
#include "backend/source/booruregistry.h"
#include "backend/source/boorusetup.h"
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
#include <QSettings>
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
    QTemporaryDir m_settingsDir;
    /// Every booru the Explore tests reach: no posts, nothing goes out.
    FakeHttpServer m_gelbooru{[](const FakeRequest &) { return FakeResponse::json(200, "[]"); }};
    FakeHttpServer m_safebooru{[](const FakeRequest &) { return emptyPosts(); }};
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
        // Like the other filter popovers: focus goes back to the button that opened it.
        QVERIFY(button->hasActiveFocus());
        // A right-click opens it too.
        QTest::mouseClick(r->window(), Qt::RightButton, {},
                          button->mapToScene({button->width() / 2, button->height() / 2})
                              .toPoint());
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
    }

    void escapeFromTheFieldReturnsToTheQuery()
    {
        // Opened from the booru at the field's left: focus goes back to the query.
        QQuickItem *r = row(threeBoorus(), "rule34.xxx");
        QQuickItem *chip = r->findChild<QQuickItem *>("booruChip");
        QTest::mouseClick(r->window(), Qt::LeftButton, {},
                          chip->mapToScene({chip->width() / 2, chip->height() / 2}).toPoint());
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QTRY_VERIFY(!menuOf(r)->property("visible").toBool());
        QVERIFY(r->property("inputItem").value<QQuickItem *>()->hasActiveFocus());
        // The layers button after it: back to the button.
        QQuickItem *button = r->findChild<QQuickItem *>("booruButton");
        QTest::mouseClick(r->window(), Qt::LeftButton, {},
                          button->mapToScene({button->width() / 2, button->height() / 2})
                              .toPoint());
        QTRY_VERIFY(menuOf(r)->property("opened").toBool());
        QTest::keyClick(r->window(), Qt::Key_Escape);
        QTRY_VERIFY(!menuOf(r)->property("visible").toBool());
        QVERIFY(button->hasActiveFocus());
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
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("QQuickImage: No icon"));
        auto *none = qobject_cast<QQuickItem *>(
            make("BooruIcon { name: 'tbib'; icon: 'image://booru/tbib.org?r=1' }"));
        QTest::qWait(50);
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

    // ---- Explore ----

    void exploreSearchesThePickedBoorus()
    {
        using panbooru::backend::BooruRegistry;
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
        QTest::mouseClick(qobject_cast<QQuickWindow *>(root), Qt::LeftButton, {},
                          toGelbooru->mapToScene({toGelbooru->width() / 2, toGelbooru->height() / 2})
                              .toPoint());
        QTRY_COMPARE(booru(), QString("gelbooru"));
        QTRY_VERIFY(!safeOnly->isVisible());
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
        // The view keeps its booru, shown at the field's left; the button opens the menu.
        QCOMPARE(booru(), QString("tbib.org"));
        QVERIFY(row->findChild<QQuickItem *>("booruChip")->isVisible());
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
        QCOMPARE(texts(menuOf(row)), (QStringList{"Gelbooru", "Safebooru"}));
        QMetaObject::invokeMethod(menuOf(row), "close");
        // A removed booru is named by its id.
        QVERIFY(runOn(*m_backend, &BooruRegistry::remove, QString("tbib.org")).ok);
        QTRY_COMPARE(unavailable->property("title").toString(), QString("tbib.org isn't available"));
        QVERIFY(runOn(*m_backend, &BooruRegistry::remove, QString("safebooru.org")).ok);
    }
};

QTEST_MAIN(TstBooruMenu)
#include "tst_boorumenu.moc"
