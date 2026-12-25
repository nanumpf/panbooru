// Settings in the compact (phone) layout: a list of sections that each open as a screen
// (docs/superpowers/specs/2026-12-22-phone-screens-design.md). Real SettingsPage.qml, offscreen.

#include "phonescene.h"

#include <QQmlExtensionPlugin>

#include <functional>
#include <utility>

Q_IMPORT_QML_PLUGIN(PanbooruPlugin)

using namespace phone;

namespace
{
constexpr const char *kPage = R"(
    property alias page: page
    readonly property int layers: Layers.depth
    readonly property string workspace: Workspace.currentName
    function closeTop() { return Layers.closeTop(); }
    function open(id) { page.params = { section: id }; }
    function pref(key) { return String(Prefs.get(key, "")); }
    function bind(id, key) { Shortcuts.set(id, { key: key }); }
    function unbind(id) { Shortcuts.clear(id); }
    function rebind(id) { Shortcuts.reset(id); }
    function name(text) { Workspace.createWorkspace(text, false); }
    SettingsPage { id: page; anchors.fill: parent }
)";

constexpr const char *kShell = R"(
    readonly property bool ready: Workspace.phase === "ready"
    readonly property string page: Router.page
    function start() { Workspace.createWorkspace("Desktop", false); }
    function go(page, section) { Router.go(page, section ? { section: section } : {}); }
    function pref(key) { return String(Prefs.get(key, "")); }
    AppShell { anchors.fill: parent }
)";

const QStringList kSections{"appearance", "gallery",    "viewer", "playback",  "slideshow", "downloads",
                            "blacklist", "workspaces", "backup",     "developer", "boorus",
                            "image-lookup", "shortcuts"};

class SettingsScene : public PhoneScene
{
public:
    explicit SettingsScene(QSize size = pixel) : PhoneScene(kPage, size) {}
    QQuickItem *page() const { return window()->property("page").value<QQuickItem *>(); }
    QString openSection() const { return page()->property("openSection").toString(); }
    int layers() const { return window()->property("layers").toInt(); }
    void open(const QString &id)
    {
        QMetaObject::invokeMethod(window(), "open", Q_ARG(QVariant, id));
        settle();
    }
    void search(const QString &text)
    {
        walk(page(), [&](QQuickItem *item) {
            if (item->property("placeholderText").toString() == "Search settings")
                item->setProperty("text", text);
        });
        settle();
    }
    /// `bind`, `unbind` or `rebind` (Settings' Clear and Reset) for the shortcut `id`.
    void shortcut(const char *function, const QString &id, const QString &key = {})
    {
        if (key.isEmpty())
            QMetaObject::invokeMethod(window(), function, Q_ARG(QVariant, id));
        else
            QMetaObject::invokeMethod(window(), function, Q_ARG(QVariant, id), Q_ARG(QVariant, key));
    }
    /// The shown texts of the row of the shortcut `id`, its buttons included.
    QStringList shortcutTexts(const QString &id) const
    {
        QStringList out;
        walk(page(), [&](QQuickItem *row) {
            if (row->property("shortcutId").toString() != id)
                return;
            walk(row, [&](QQuickItem *item) {
                if (item->inherits("QQuickText"))
                    out << item->property("text").toString();
            });
        });
        return out;
    }
    /// The visible sections' ids.
    QStringList shown() const
    {
        QStringList ids;
        walk(page(), [&](QQuickItem *item) {
            if (!item->property("sectionId").toString().isEmpty())
                ids << item->property("sectionId").toString();
        });
        return ids;
    }
    QString title() const
    {
        QString text;
        walk(page(), [&](QQuickItem *item) {
            if (item->inherits("QQuickText") && item->property("font").value<QFont>().pixelSize() == 22)
                text = item->property("text").toString();
        });
        return text;
    }
    QQuickItem *text(const QString &saying) const
    {
        QQuickItem *hit = nullptr;
        walk(page(), [&](QQuickItem *item) {
            if (item->inherits("QQuickText") && item->property("text").toString() == saying)
                hit = item;
        });
        return hit;
    }
};
} // namespace

class TstPhoneSettings : public QObject
{
    Q_OBJECT

    QTemporaryDir m_settingsDir;

private slots:
    void initTestCase() { isolateSettings(m_settingsDir); }
    void init() { QTest::failOnWarning(QRegularExpression("Error:|Binding loop|Unable to assign")); }

    void slideshowRows()
    {
        SettingsScene scene;
        scene.open("slideshow");
        QCOMPARE(scene.shown(), QStringList{"slideshow"});
        QCOMPARE(smallTargets(scene.page()), QString());
        QCOMPARE(outside(scene.page()), QString());
        const auto pref = [&](const char *key) {
            QVariant out;
            QMetaObject::invokeMethod(scene.window(), "pref", Q_RETURN_ARG(QVariant, out),
                                      Q_ARG(QVariant, key));
            return out.toString();
        };
        QQuickItem *videos = scene.item("slideshowVideosToEnd");
        QVERIFY(videos && scene.item("slideshowLongestVideo"));
        QVERIFY(videos->property("checked").toBool());
        QCOMPARE(scene.item("slideshowLongestVideo")->property("currentIndex").toInt(), 2); // 2 min
        QMetaObject::invokeMethod(scene.item("slideshowLongestVideo"), "activated", Q_ARG(int, 0));
        QCOMPARE(pref("slideshow/longestVideo"), QString("30"));
        scene.tap(videos);
        QCOMPARE(pref("slideshow/videosToEnd"), QString("0"));
    }

    void listFirst()
    {
        SettingsScene scene;
        QCOMPARE(scene.shown(), QStringList());
        QCOMPARE(scene.title(), QString("Settings"));
        QVERIFY(!scene.item("settingsBack"));
        QStringList ids;
        QQuickItem *list = scene.item("settingsList");
        QVERIFY(list);
        walk(list, [&](QQuickItem *item) {
            if (item->objectName() != "settingsRow")
                return;
            ids << item->property("modelData").toMap().value("id").toString();
            QCOMPARE(item->height(), 48.0);
        });
        QCOMPARE(ids, kSections);
        QCOMPARE(outside(scene.window()->contentItem()), QString());
        QCOMPARE(smallTargets(scene.window()->contentItem()), QString());
        scene.shot("settings");
    }

    void openAndBack()
    {
        SettingsScene scene;
        const auto openViewer = [&] {
            QVERIFY(scene.text("Viewer"));
            scene.tap(scene.text("Viewer"));
            PhoneScene::settle();
            QCOMPARE(scene.openSection(), QString("viewer"));
            QCOMPARE(scene.shown(), QStringList{"viewer"});
            QCOMPARE(scene.title(), QString("Viewer"));
            QVERIFY(!scene.item("settingsList"));
            QCOMPARE(scene.layers(), 1);
        };
        openViewer();
        scene.tap(scene.item("settingsBack"));
        PhoneScene::settle();
        QCOMPARE(scene.openSection(), QString());
        QVERIFY(scene.item("settingsList"));
        QCOMPARE(scene.layers(), 0);
        openViewer();
        QMetaObject::invokeMethod(scene.window(), "closeTop");
        PhoneScene::settle();
        QVERIFY(scene.item("settingsList"));
        QCOMPARE(scene.layers(), 0);
    }

    // G88: a number typed into a field is saved when Back leaves the section, without Done.
    void typedNumberIsSavedOnBack()
    {
        SettingsScene scene;
        const auto saved = [&] {
            QVariant out;
            QMetaObject::invokeMethod(scene.window(), "pref", Q_RETURN_ARG(QVariant, out),
                                      Q_ARG(QVariant, "panbooru-viewer-min-width"));
            return out.toString();
        };
        const auto field = [&] {
            QQuickItem *hit = nullptr;
            walk(scene.page(), [&](QQuickItem *item) {
                if (item->inherits("QQuickTextField")
                    && item->property("prefKey").toString() == "panbooru-viewer-min-width")
                    hit = item;
            });
            return hit;
        };
        scene.open("viewer");
        QVERIFY(field());
        QCOMPARE(field()->property("text").toString(), "1920");
        QTRY_VERIFY([&] { // the section has slid in
            const QPointF at = PhoneScene::center(field());
            QTest::qWait(60);
            return PhoneScene::center(field()) == at;
        }());
        scene.tap(field());
        QTRY_VERIFY(field()->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(field(), "selectAll"));
        for (const char digit : {'2', '5', '0', '0'})
            QTest::keyClick(scene.window(), digit);
        QCOMPARE(field()->property("text").toString(), "2500");
        QMetaObject::invokeMethod(scene.window(), "closeTop"); // Android's Back
        QTRY_VERIFY(scene.item("settingsList"));
        QTRY_COMPARE(saved(), "2500");
    }

    // G88: so is one typed on desktop when the sidebar leads away from Settings.
    void typedNumberIsSavedOnLeavingThePage()
    {
        PhoneScene scene(kShell, {1280, 900});
        QMetaObject::invokeMethod(scene.window(), "start");
        QTRY_VERIFY(scene.window()->property("ready").toBool());
        QMetaObject::invokeMethod(scene.window(), "go", Q_ARG(QVariant, "settings"), Q_ARG(QVariant, "viewer"));
        const auto find = [&](const std::function<bool(QQuickItem *)> &test) {
            QQuickItem *hit = nullptr;
            walk(scene.window()->contentItem(), [&](QQuickItem *item) {
                if (test(item))
                    hit = item;
            });
            return hit;
        };
        const auto field = [&] {
            return find([](QQuickItem *item) {
                return item->inherits("QQuickTextField")
                    && item->property("prefKey").toString() == "panbooru-viewer-min-height";
            });
        };
        const auto click = [&](QQuickItem *item) {
            QTest::mouseClick(scene.window(), Qt::LeftButton, {}, PhoneScene::center(item).toPoint());
        };
        // Scrolled there, and at rest.
        qreal last = -1;
        QTRY_VERIFY(field());
        QTRY_VERIFY(([&] {
            const qreal y = PhoneScene::center(field()).y();
            return std::exchange(last, y) == y && y > 60 && y < 900;
        }()));
        click(field());
        QTRY_VERIFY(field()->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(field(), "selectAll"));
        for (const char digit : {'1', '4', '4', '0'})
            QTest::keyClick(scene.window(), digit);
        QCOMPARE(field()->property("text").toString(), "1440");
        QQuickItem *albums = find([](QQuickItem *item) {
            return QByteArray(item->metaObject()->className()).startsWith("DockButton")
                && item->property("label").toString() == "Albums";
        });
        QVERIFY(albums);
        click(albums);
        QTRY_COMPARE(scene.window()->property("page").toString(), "albums");
        QTRY_VERIFY(!field());
        const auto saved = [&] {
            QVariant out;
            QMetaObject::invokeMethod(scene.window(), "pref", Q_RETURN_ARG(QVariant, out),
                                      Q_ARG(QVariant, "panbooru-viewer-min-height"));
            return out.toString();
        };
        QTRY_COMPARE(saved(), "1440");
    }

    // G132: a row under Keyboard shortcuts shows the keys the action has now, on the compiled-in
    // QML too (as a release build runs it).
    void shortcutRowFollowsAChange()
    {
        SettingsScene scene;
        const auto restore = qScopeGuard([&] { scene.shortcut("rebind", "favorite"); });
        scene.open("shortcuts");
        QVERIFY(scene.shortcutTexts("favorite").contains("W"));
        QVERIFY(scene.shortcutTexts("favorite").contains("Clear"));
        scene.shortcut("bind", "favorite", "g");
        QTRY_VERIFY2_WITH_TIMEOUT(scene.shortcutTexts("favorite").contains("G"),
                                  qPrintable(scene.shortcutTexts("favorite").join(" | ")), 2000);
        QVERIFY(!scene.shortcutTexts("favorite").contains("W"));
        scene.shortcut("unbind", "favorite");
        QTRY_VERIFY2_WITH_TIMEOUT(scene.shortcutTexts("favorite").contains("Unassigned"),
                                  qPrintable(scene.shortcutTexts("favorite").join(" | ")), 2000);
        QVERIFY(!scene.shortcutTexts("favorite").contains("Clear"));
    }

    // G141: Reset shows as soon as a shortcut is no longer the default one, and goes with it.
    void resetShowsForAChangedShortcut()
    {
        SettingsScene scene;
        const auto restore = qScopeGuard([&] { scene.shortcut("rebind", "favorite"); });
        scene.open("shortcuts");
        const auto reset = [&] { return scene.shortcutTexts("favorite").contains("Reset"); };
        QVERIFY(!scene.shortcutTexts("favorite").isEmpty());
        QVERIFY(!reset());
        for (int round = 0; round < 2; ++round) {
            scene.shortcut("bind", "favorite", "g");
            QTRY_VERIFY2_WITH_TIMEOUT(reset(), "no Reset after a change", 2000);
            scene.shortcut("rebind", "favorite");
            QTRY_VERIFY_WITH_TIMEOUT(!reset(), 2000);
        }
        scene.shortcut("unbind", "favorite");
        QTRY_VERIFY2_WITH_TIMEOUT(reset(), "no Reset after Clear", 2000);
    }

    void paramsOpenSection()
    {
        SettingsScene scene;
        scene.open("blacklist");
        QCOMPARE(scene.shown(), QStringList{"blacklist"});
        QCOMPARE(scene.title(), QString("Blacklist"));
    }

    void searchFindsRows()
    {
        SettingsScene scene;
        scene.search("thumbnail");
        QVERIFY(scene.shown().contains("gallery"));
        QVERIFY(scene.text("Thumbnail size"));
        QVERIFY(!scene.item("settingsList"));
        QCOMPARE(outside(scene.window()->contentItem()), QString());
        scene.shot("settings-search");
        scene.search("");
        QCOMPARE(scene.shown(), QStringList());
        QVERIFY(scene.item("settingsList"));
        // Back ends a search too.
        scene.search("thumbnail");
        QMetaObject::invokeMethod(scene.window(), "closeTop");
        PhoneScene::settle();
        QVERIFY(scene.item("settingsList"));
        scene.search("no such setting");
        QVERIFY(scene.text(QString("No settings match “no such setting”.")));
    }

    void sectionsFit_data()
    {
        QTest::addColumn<QString>("section");
        QTest::addColumn<int>("width");
        for (const QString &section : kSections)
            for (int width : {411, 360})
                QTest::addRow("%s %d", qPrintable(section), width) << section << width;
    }
    void sectionsFit()
    {
        QFETCH(QString, section);
        QFETCH(int, width);
        SettingsScene scene({width, 918});
        const QString name = QString("A workspace with a long name ").repeated(3).left(80);
        QMetaObject::invokeMethod(scene.window(), "name", Q_ARG(QVariant, name));
        QTRY_COMPARE(scene.window()->property("workspace").toString(), name.trimmed());
        scene.open(section);
        QCOMPARE(scene.shown(), QStringList{section});
        QCOMPARE(outside(scene.window()->contentItem()), QString());
        QCOMPARE(smallTargets(scene.window()->contentItem()), QString());
        scene.shot("settings-" + section);
    }

    void labelsAboveControls()
    {
        SettingsScene scene;
        scene.open("viewer");
        int checked = 0;
        for (const char *label : {"Enlarge from width", "Viewer image size", "Next after add"}) {
            QQuickItem *text = scene.text(label);
            QVERIFY(text);
            QQuickItem *row = text->parentItem()->parentItem();
            const qreal bottom = text->mapToScene({0, text->height()}).y();
            walk(row, [&](QQuickItem *item) {
                if (!isControl(item))
                    return;
                ++checked;
                QVERIFY2(item->mapToScene({0, 0}).y() >= bottom, qPrintable(describe(item)));
                QVERIFY2(item->mapToScene({0, 0}).x() <= text->mapToScene({0, 0}).x() + 1, qPrintable(describe(item)));
            });
        }
        QVERIFY(checked >= 3);
    }

    void wideningKeepsSection()
    {
        SettingsScene scene;
        scene.open("backup");
        scene.resize({1280, 900});
        QTRY_COMPARE(scene.page()->property("activeSection").toString(), QString("backup"));
        QTest::qWait(500);
        QCOMPARE(scene.page()->property("activeSection").toString(), QString("backup"));
        QCOMPARE(scene.layers(), 0);
        QCOMPARE(scene.shown().size(), kSections.size());
        QCOMPARE(scene.title(), QString("Settings"));
        QVERIFY(!scene.item("settingsBack"));
        // The section itself is in sight.
        const qreal y = scene.text("Back up library")->mapToScene({0, 0}).y();
        QVERIFY2(y > 64 && y < 900, qPrintable(QString::number(y)));
    }

    /// Rows centre their contents as anchors do, on whole pixels.
    void desktopRowsOnWholePixels()
    {
        SettingsScene scene({1280, 900});
        QStringList off;
        walk(scene.page(), [&](QQuickItem *item) {
            const qreal y = item->mapToScene({0, 0}).y();
            if ((isControl(item) || item->inherits("QQuickText")) && y != std::floor(y))
                off << describe(item);
        });
        QCOMPARE(off.join('\n'), QString());
    }
    void centredLikeAnchors()
    {
        PhoneScene scene(R"(
            property string wrong: ""
            Item { id: box; Item { id: inner; anchors.verticalCenter: parent.verticalCenter } }
            function check() {
                for (const outer of [44, 47, 48, 64])
                    for (const h of [18, 28, 30.5, 31, 35, 36]) {
                        box.height = outer; inner.height = h;
                        if (inner.y !== Theme.centred(outer, h)) wrong += outer + "/" + h + " ";
                    }
            })", {1280, 800});
        QMetaObject::invokeMethod(scene.window(), "check");
        QCOMPARE(scene.window()->property("wrong").toString(), QString());
    }

    void desktopUnchanged()
    {
        SettingsScene scene({1280, 900});
        QCOMPARE(scene.shown().size(), kSections.size());
        QVERIFY(!scene.item("settingsList"));
        QQuickItem *field = nullptr;
        walk(scene.page(), [&](QQuickItem *item) {
            if (item->property("placeholderText").toString() == "Search settings")
                field = item;
        });
        QVERIFY(field);
        QCOMPARE(field->mapRectToScene(QRectF(0, 0, field->width(), field->height())), QRectF(988, 14, 260, 36));
        QQuickItem *navLabel = nullptr;
        walk(scene.page(), [&](QQuickItem *item) {
            if (item->inherits("QQuickText") && item->property("text").toString() == "Gallery" && !navLabel)
                navLabel = item;
        });
        QVERIFY(navLabel);
        QCOMPARE(navLabel->parentItem()->width(), 180.0);
        QCOMPARE(navLabel->parentItem()->height(), 32.0);
        QQuickItem *label = scene.text("Thumbnail size");
        QVERIFY(label);
        walk(label->parentItem()->parentItem(), [&](QQuickItem *item) {
            if (item->inherits("QQuickSlider"))
                QVERIFY(item->mapToScene({0, 0}).x() > label->mapToScene({label->width(), 0}).x());
        });
    }
};

QTEST_MAIN(TstPhoneSettings)
#include "tst_phonesettings.moc"
