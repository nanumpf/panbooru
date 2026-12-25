#include <QtTest>

#include <QQmlComponent>
#include <QQmlEngine>
#include <QTemporaryDir>

// Shell.back()/forward() across the two histories: pages (Router) and Explore queries
// (Workspace). Runs the real Router.qml and Shell.qml in a scratch module next to stub Workspace
// and Library singletons. Each scenario returns "page/albumId:query" after every step.
class TstShellNavigation : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    static QByteArray read(const QString &path)
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            qFatal("cannot read %s", qPrintable(path));
        return f.readAll();
    }

    void write(const QString &name, const QByteArray &data)
    {
        QFile f(m_dir.filePath(QStringLiteral("NavTest/") + name));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }

    QString run(const QString &scenario)
    {
        QQmlEngine engine;
        engine.addImportPath(m_dir.path());
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nimport NavTest\n" + read(m_dir.filePath("driver.qml")),
                          QUrl::fromLocalFile(m_dir.filePath("driver.qml")));
        std::unique_ptr<QObject> driver(component.create());
        if (!driver)
            qFatal("%s", qPrintable(component.errorString()));
        QVariant result;
        QMetaObject::invokeMethod(driver.get(), scenario.toLatin1().constData(),
                                  Q_RETURN_ARG(QVariant, result));
        return result.toString();
    }

private slots:
    void initTestCase()
    {
        QVERIFY(m_dir.isValid());
        QVERIFY(QDir(m_dir.path()).mkdir("NavTest"));
        const QString qml = QStringLiteral(VECTORS_DIR "/../../src/app/qml/");
        write("Router.qml", read(qml + "Router.qml").replace("import Panbooru\n", "import NavTest\n"));
        write("Shell.qml", read(qml + "shell/Shell.qml").replace("import Panbooru\n", "import NavTest\n"));
        write("qmldir", "module NavTest\n"
                        "singleton Router 1.0 Router.qml\n"
                        "singleton Shell 1.0 Shell.qml\n"
                        "singleton Workspace 1.0 Workspace.qml\n"
                        "singleton Library 1.0 Library.qml\n");
        write("Workspace.qml", R"(pragma Singleton
import QtQuick
QtObject {
    property string query: "a"
    property var past: []
    property var future: []
    readonly property bool canGoBack: past.length > 0
    readonly property bool canGoForward: future.length > 0
    readonly property int historyLength: past.length
    readonly property int backLength: past.length
    readonly property int forwardSkipped: 0
    signal historyChanged()
    function replaceTag(q) { past = past.concat([query]); future = []; query = q; historyChanged(); }
    function back() {
        future = [query].concat(future); query = past[past.length - 1];
        past = past.slice(0, past.length - 1); historyChanged();
    }
    function dropForward(count) {}
    function forward() {
        past = past.concat([query]); query = future[0]; future = future.slice(1); historyChanged();
    }
}
)");
        write("Library.qml", R"(pragma Singleton
import QtQuick
QtObject {
    property var albums: ({})
    function albumById(id) { return albums[id] || null; }
    function isTemporary(id) { return false; }
    function isPinned(id) { return !!albums[id]; }
}
)");
        QFile driver(m_dir.filePath("driver.qml"));
        QVERIFY(driver.open(QIODevice::WriteOnly));
        driver.write(R"(QtObject {
    property var steps: []
    function at() {
        const search = Router.params.search ? "?" + Router.params.search.query : "";
        steps.push(Router.page + "/" + (Router.params.id || "") + search + ":" + Workspace.query);
    }
    function find(q) { Router.go("favorites", { search: { query: q } }); }
    function start() { steps = []; Library.albums = { x: {} }; Router.reset("explore"); }

    // Back over a page and a query, then forward through both in order.
    function mixed() {
        start();
        Workspace.replaceTag("b");
        Router.go("album", { id: "x" });
        Shell.back(); at();
        Shell.back(); at();
        Shell.forward(); at();
        Shell.forward(); at();
        Shell.forward(); at();
        steps.push(Shell.canGoForward);
        return steps.join(" ");
    }

    // G109: a page opened after some queries is the first step back once Explore is open again.
    function backIntoExplore() {
        start();
        Workspace.replaceTag("b");
        Router.go("album", { id: "x" });
        Router.go("explore");
        Shell.back(); at();
        Shell.back(); at();
        Shell.back(); at();
        return steps.join(" ");
    }

    // G109: and forward goes through the same steps again.
    function forwardIntoExplore() {
        start();
        Workspace.replaceTag("b");
        Router.go("album", { id: "x" });
        Router.go("explore");
        Workspace.replaceTag("c");
        Shell.back(); at();
        Shell.back(); at();
        Shell.back(); at();
        Shell.back(); at();
        Shell.forward(); at();
        Shell.forward(); at();
        Shell.forward(); at();
        Shell.forward(); at();
        steps.push(Shell.canGoForward);
        return steps.join(" ");
    }

    // G109: another workspace starts without queries: the ones made in it are newer than the
    // pages opened before.
    function backInAnotherWorkspace() {
        start();
        Workspace.replaceTag("b");
        Workspace.replaceTag("c");
        Router.go("album", { id: "x" });
        Router.go("explore");
        Workspace.past = []; Workspace.query = "d"; Workspace.historyChanged();
        Workspace.replaceTag("e");
        Shell.back(); at();
        Shell.back(); at();
        return steps.join(" ");
    }

    // G114: Forward is off as soon as the only page to go forward to is closed, and on again when
    // it reopens.
    function forwardOffWithoutAnotherPage() {
        start();
        Router.go("album", { id: "x" });
        Shell.back();
        steps.push(Shell.canGoForward);
        Library.albums = {};
        steps.push(Shell.canGoForward);
        Shell.forward(); at();
        Library.albums = { x: {} };
        Router.go("album", { id: "x" });
        Router.go("explore");
        Shell.back(); Shell.back();
        Library.albums = {}; // now only the page already shown is behind it
        steps.push(Shell.canGoForward);
        Library.albums = { x: {} };
        steps.push(Shell.canGoForward);
        return steps.join(" ");
    }

    // A new query clears every forward step, pages included.
    function newQuery() {
        start();
        Workspace.replaceTag("b");
        Router.go("album", { id: "x" });
        Shell.back(); Shell.back(); at();
        Workspace.replaceTag("c");
        steps.push(Shell.canGoForward);
        Shell.forward(); at();
        return steps.join(" ");
    }

    // Opening a page clears every forward step.
    function newPage() {
        start();
        Router.go("album", { id: "x" });
        Shell.back(); at();
        Router.go("settings");
        Shell.forward(); at();
        return steps.join(" ");
    }

    // Favorites searches are history steps, interleaved with Explore queries.
    function collectionSearch() {
        start();
        Workspace.replaceTag("b");
        find("f1");
        find("f2");
        Shell.back(); at();
        Shell.back(); at();
        Shell.back(); at();
        Shell.forward(); at();
        Shell.forward(); at();
        Shell.forward(); at();
        return steps.join(" ");
    }

    // Closing a page leaves all of its searches at once.
    function closeLeavesPage() {
        start();
        find("f1");
        find("f2");
        Shell.closeActive(); at();
        return steps.join(" ");
    }

    // Back skips an album deleted meanwhile.
    function backSkipsDeleted() {
        start();
        Router.go("album", { id: "x" });
        find("f1");
        Library.albums = {};
        Shell.back(); at();
        return steps.join(" ");
    }

    // The album between two visits of the Albums page was closed.
    function backSkipsSamePage() {
        start();
        Router.go("albums");
        Router.go("album", { id: "x" });
        Router.go("albums");
        Library.albums = {};
        Shell.back(); at();
        return steps.join(" ");
    }

    // The same with nothing else left: the page stays, and there is no step to go forward to.
    function backStaysWithoutAnotherPage() {
        steps = []; Library.albums = { x: {} }; Router.reset("albums");
        Router.go("album", { id: "x" });
        Router.go("albums");
        Library.albums = {};
        Shell.back(); at();
        steps.push(Shell.canGoBack, Shell.canGoForward);
        return steps.join(" ");
    }

    // Back is off as soon as the only page to go back to is closed, and on again when it reopens.
    function backOffWithoutAnotherPage() {
        start();
        Router.go("album", { id: "x" });
        Router.go("explore");
        steps.push(Shell.canGoBack);
        Library.albums = {};
        steps.push(Shell.canGoBack);
        Library.albums = { x: {} };
        steps.push(Shell.canGoBack);
        Shell.back(); at();
        return steps.join(" ");
    }

    // A closed album with another page behind it leaves Back on, and it goes there.
    function backOnWithAnotherPage() {
        start();
        Router.go("settings");
        Router.go("album", { id: "x" });
        Router.go("explore");
        Library.albums = {};
        steps.push(Shell.canGoBack);
        Shell.back(); at();
        steps.push(Shell.canGoBack);
        return steps.join(" ");
    }

    // Skipping a closed album and the page already shown, going forward.
    function forwardSkipsSamePage() {
        start();
        Router.go("albums");
        Router.go("album", { id: "x" });
        Router.go("albums");
        Router.go("settings");
        Shell.back(); Shell.back(); Shell.back(); at();
        Library.albums = {};
        Shell.forward(); at();
        return steps.join(" ");
    }

    // Forward skips an album deleted meanwhile.
    function deletedAlbum() {
        start();
        Router.go("album", { id: "x" });
        Router.go("settings");
        Shell.back(); Shell.back(); at();
        Library.albums = {};
        Shell.forward(); at();
        return steps.join(" ");
    }

    // Shell.compact follows the window's width: below 700 logical pixels is compact.
    function compactByWidth() {
        const w = Qt.createQmlObject("import QtQuick\nQtObject { property real width: 1280 }", this);
        Shell.window = w;
        const out = [String(Shell.compact)];
        w.width = 699; out.push(String(Shell.compact));
        w.width = 700; out.push(String(Shell.compact));
        return out.join(" ");
    }
    function compactWithoutWindow() { Shell.window = null; return String(Shell.compact); }

    // The sidebar is a drawer in compact: navigating closes it, the sidebar toggle opens it.
    function phone() {
        const w = Qt.createQmlObject("import QtQuick\nQtObject { property real width: 400 }", this);
        Shell.window = w;
        start();
        return w;
    }
    function navigationClosesDrawer() {
        phone();
        Shell.openDrawer(); steps.push(Shell.drawerOpen);
        Shell.go("settings"); steps.push(Shell.drawerOpen);
        return steps.join(" ");
    }
    function toggleSidebarCompact() {
        phone();
        Shell.toggleSidebar(); steps.push(Shell.drawerOpen); steps.push(Shell.sidebarVisible);
        Shell.toggleSidebar(); steps.push(Shell.drawerOpen);
        return steps.join(" ");
    }
    function widenClosesDrawer() {
        const w = phone();
        Shell.openDrawer();
        w.width = 1280; steps.push(Shell.drawerOpen);
        return steps.join(" ");
    }
}
)");
    }

    void compactByWidth() { QCOMPARE(run("compactByWidth"), "false true false"); }
    void compactWithoutWindow() { QCOMPARE(run("compactWithoutWindow"), "false"); }
    void navigationClosesDrawer() { QCOMPARE(run("navigationClosesDrawer"), "true false"); }
    void toggleSidebarCompact() { QCOMPARE(run("toggleSidebarCompact"), "true true false"); }
    void widenClosesDrawer() { QCOMPARE(run("widenClosesDrawer"), "false"); }

    void mixed()
    {
        QCOMPARE(run("mixed"), "explore/:b explore/:a explore/:b album/x:b album/x:b false");
    }
    // G109: Back retraces pages and queries in the order they happened (Router.qml).
    void backRetracesPagesAndQueriesInOrder()
    {
        QCOMPARE(run("backIntoExplore"), "album/x:b explore/:b explore/:a");
    }
    void forwardIntoExplore()
    {
        QCOMPARE(run("forwardIntoExplore"),
                 "explore/:b album/x:b explore/:b explore/:a "
                 "explore/:b album/x:b explore/:b explore/:c false");
    }
    void backInAnotherWorkspace()
    {
        QCOMPARE(run("backInAnotherWorkspace"), "explore/:d album/x:d");
    }
    void forwardOffWithoutAnotherPage()
    {
        QCOMPARE(run("forwardOffWithoutAnotherPage"), "true false explore/:a false true");
    }
    void newQuery() { QCOMPARE(run("newQuery"), "explore/:a false explore/:c"); }
    void newPage() { QCOMPARE(run("newPage"), "explore/:a settings/:a"); }
    void collectionSearch()
    {
        QCOMPARE(run("collectionSearch"),
                 "favorites/?f1:b explore/:b explore/:a explore/:b favorites/?f1:b favorites/?f2:b");
    }
    void closeLeavesPage() { QCOMPARE(run("closeLeavesPage"), "explore/:a"); }
    void backSkipsDeleted() { QCOMPARE(run("backSkipsDeleted"), "explore/:a"); }
    // G62: Back over an album closed meanwhile leaves the page: it does not land on the page
    // already shown.
    void backSkipsSamePage() { QCOMPARE(run("backSkipsSamePage"), "explore/:a"); }
    void backStaysWithoutAnotherPage()
    {
        QCOMPARE(run("backStaysWithoutAnotherPage"), "albums/:a false false");
    }
    void backOffWithoutAnotherPage()
    {
        QCOMPARE(run("backOffWithoutAnotherPage"), "true false true album/x:a");
    }
    void backOnWithAnotherPage()
    {
        QCOMPARE(run("backOnWithAnotherPage"), "true settings/:a true");
    }
    void forwardSkipsSamePage() { QCOMPARE(run("forwardSkipsSamePage"), "albums/:a settings/:a"); }
    void deletedAlbum() { QCOMPARE(run("deletedAlbum"), "explore/:a settings/:a"); }
};

QTEST_MAIN(TstShellNavigation)
#include "tst_shellnavigation.moc"
