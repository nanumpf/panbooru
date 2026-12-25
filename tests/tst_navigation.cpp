#include <QtTest>

#include "core/navigation.h"
#include "vectorutil.h"

using namespace panbooru::core;

namespace
{

int counter = 0;

void resetIds()
{
    counter = 0;
    setViewIdGenerator([] { return QStringLiteral("id-%1").arg(++counter); });
}

NavigationState apply(const NavigationState &state, const QJsonObject &step)
{
    const QString op = step.value("op").toString();
    if (op == "newView")
        return newView(state, step.value("query").toString(), step.value("background").toBool());
    if (op == "closeView")
        return closeView(state, step.value("id").toString());
    if (op == "replaceTag")
        return replaceTag(state, step.value("tag").toString());
    if (op == "appendTag")
        return appendTag(state, step.value("tag").toString());
    if (op == "back")
        return back(state);
    if (op == "forward")
        return forward(state);
    if (op == "openPost")
        return openPost(state, step.value("postId").toString());
    if (op == "closeViewer")
        return closeViewer(state);
    if (op == "restore") {
        QList<ExplorationView> views;
        for (const QJsonValue &item : step.value("views").toArray())
            views.append(viewFromJson(item.toObject()));
        return restoreNavigation(views, step.value("activeId").toString());
    }
    qFatal("unknown op %s", qPrintable(op));
    return state;
}

} // namespace

class TstNavigation : public QObject
{
    Q_OBJECT

private slots:
    void cleanupTestCase() { setViewIdGenerator({}); }

    void matchesTypeScript_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        const QJsonArray cases = vectors::load("navigation").value("cases").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &item : cases)
            QTest::newRow(qPrintable(item.toObject().value("name").toString())) << item.toObject();
    }

    void matchesTypeScript()
    {
        QFETCH(QJsonObject, testCase);
        resetIds();
        NavigationState state = createNavigation();
        VERIFY_SAME(navigationToJson(state), testCase.value("initial"));
        int index = 0;
        // Native (G59): Back into another view's step goes to that view. The original wrote its query
        // into the active one, so these cases end there (historyStepsStayInTheirView covers it).
        static const QHash<QString, int> endsAt = {{"replace-append-back-forward", 9},
                                                   {"new-view-clears-future", 5}};
        const int end = endsAt.value(testCase.value("name").toString(), INT_MAX);
        for (const QJsonValue &item : testCase.value("steps").toArray()) {
            if (index == end)
                break;
            const QJsonObject step = item.toObject();
            const NavigationState next = apply(state, step);
            QVERIFY2(
                vectors::same(navigationToJson(next), step.value("state")),
                qPrintable(
                    QStringLiteral("step %1 (%2)").arg(index).arg(step.value("op").toString())));
            // `same` is object identity in TypeScript: it implies equal values, not the reverse.
            if (step.value("same").toBool())
                QVERIFY(next == state);
            state = next;
            ++index;
        }
    }

    void viewJsonRoundTrips()
    {
        resetIds();
        ExplorationView view;
        view.id = "v";
        view.query = "q";
        view.posts = QJsonArray{QJsonObject{{"id", "p"}}};
        view.postId = "p";
        view.mode = ViewMode::Viewer;
        view.scroll = 12.5;
        view.scrollAnchor = ScrollAnchor{"p", 3};
        view.furthest = 4;
        view.total = 90;
        view.applied = AppliedView{"q",          {"General"},  {"Images"}, "Random", 7,
                                   "2024-01-02", "2024-02-03", 10,         20, {}, false};
        QCOMPARE(viewFromJson(viewToJson(view)), view);
        // Native: the blacklist fixed with the search.
        view.applied->blacklist = BlacklistList{{"gore"}, {"explicit"}};
        view.applied->blacklistOff = true;
        QCOMPARE(viewFromJson(viewToJson(view)), view);
    }

    // Native: closing the active view selects the most recently used one (Zen), not the first.
    // Native: the view's Multi-Booru state is written only when set, and old views have none.
    void multiStateRoundTrips()
    {
        resetIds();
        ExplorationView view;
        view.id = "v";
        view.query = "q";
        const QJsonObject plain = viewToJson(view);
        QVERIFY(!plain.contains("multi"));
        QVERIFY(!plain.contains("leftOut"));
        const ExplorationView old = viewFromJson(plain);
        QVERIFY(!old.multi);
        QVERIFY(old.leftOut.isEmpty());

        view.multi = true;
        view.leftOut = {"rule34.xxx", "safebooru.org"};
        const QJsonObject json = viewToJson(view);
        QCOMPARE(json.value("multi"), QJsonValue(true));
        QCOMPARE(json.value("leftOut").toArray(),
                 (QJsonArray{"rule34.xxx", "safebooru.org"}));
        QCOMPARE(viewFromJson(json), view);

        // Left-out boorus are kept without Multi-Booru, and the state is not mistaken.
        view.multi = false;
        const QJsonObject kept = viewToJson(view);
        QVERIFY(!kept.contains("multi"));
        QCOMPARE(viewFromJson(kept), view);

        // Unreadable values are dropped.
        const ExplorationView odd = viewFromJson({{"id", "x"},
                                                  {"multi", "yes"},
                                                  {"leftOut", QJsonArray{"rule34.xxx", 5, "bad host",
                                                                         "RULE34.xxx", ""}}});
        QVERIFY(!odd.multi);
        QCOMPARE(odd.leftOut, QStringList{"rule34.xxx"});
    }

    void closeActiveSelectsMostRecentlyUsed()
    {
        resetIds();
        NavigationState state = createNavigation();  // id-1
        state = newView(state, "a");                 // id-2, list: 2 1
        state = newView(state, "b");                 // id-3, list: 3 2 1
        state = newView(state, "c", true);           // id-4 after id-3: 3 4 2 1
        state = chooseView(state, "id-1");
        state = chooseView(state, "id-3");
        QCOMPARE(state.recent, (QStringList{"id-1", "id-2"}));
        state = closeView(state, "id-3");
        QCOMPARE(state.activeId, QStringLiteral("id-1"));
        state = closeView(state, "id-1");
        QCOMPARE(state.activeId, QStringLiteral("id-2"));
        QVERIFY(state.recent.isEmpty());
    }

    // Native: back and forward bring the applied search back with its query, without the post ids
    // its posted days were resolved to. The blacklist switch stays as it is in the view.
    void historyKeepsTheAppliedSearch()
    {
        resetIds();
        const auto search = [](NavigationState state, const QString &query, const AppliedView &a) {
            state = replaceTag(state, query);
            state.views[0].applied = a;
            return state;
        };
        AppliedView first{"a", {"General"}, {"Videos"}, "Random", 7, "2024-01-02", {}, 10, 20,
                          BlacklistList{{"gore"}, {}}, false};
        const AppliedView oldest{"a", {"General"}, {"Images"}, "Oldest", {}, {}, {}, {}, {}, {}, false};
        AppliedView off{"b", {}, {}, "Newest", {}, {}, {}, {}, {}, {}, true};
        NavigationState state = search(createNavigation(), "a", first);
        state = search(state, "a", oldest); // the same query, other filters: a step of its own
        state = search(state, "b", off);
        first.fromId.reset();
        first.toId.reset();

        state = back(state);
        QCOMPARE(activeView(state).query, "a");
        AppliedView expected = oldest;
        expected.blacklistOff = true;
        QCOMPARE(activeView(state).applied, expected);
        state = back(state);
        QCOMPARE(activeView(state).query, "a");
        expected = first;
        expected.blacklistOff = true;
        QCOMPARE(activeView(state).applied, expected);
        state = back(state);
        QCOMPARE(activeView(state).query, "");
        state = forward(forward(forward(state)));
        QCOMPARE(activeView(state).query, "b");
        QCOMPARE(activeView(state).applied, off);

        // Only an applied search of the entry's own query counts.
        state = replaceTag(state, "c");
        state = replaceTag(state, "d");
        QCOMPARE(state.past.last().query, "c");
        QVERIFY(!state.past.last().applied);
        QVERIFY(state.past.first().query.isEmpty() && !state.past.first().applied);
    }

    // Native (G59): a step belongs to its entry's view and is taken there; other views keep their
    // searches, and Forward undoes each step exactly.
    // A step to the search the view shows is none, whether or not the blacklist was switched since:
    // the switch stays as it is.
    void theBlacklistSwitchMakesNoStep()
    {
        NavigationState state;
        state.views.resize(1);
        ExplorationView &view = state.views.first();
        view.id = state.activeId = "v";
        view.query = "cat";
        view.applied = AppliedView{};
        view.applied->query = "cat";
        state.past = {{view.id, "cat", view.applied}};
        QCOMPARE(backLength(state), 0);
        view.applied->blacklistOff = true;
        QCOMPARE(backLength(state), 0);
        view.applied->sort = "Oldest";
        QCOMPARE(backLength(state), 1);
    }

    void historyStepsStayInTheirView()
    {
        resetIds();
        const auto queries = [](const NavigationState &s) {
            QStringList out;
            for (const ExplorationView &v : s.views)
                out << v.id + "=" + v.query + (v.id == s.activeId ? "*" : "");
            out.sort();
            return out.join(' ');
        };
        NavigationState state = replaceTag(createNavigation(), "cat"); // id-1
        state = newView(state, "bird");                                // id-2
        state = replaceTag(state, "dog");
        state = chooseView(state, "id-1");
        state.views[indexOfView(state, "id-1")].scroll = 50;
        const NavigationState start = state;

        QCOMPARE(backLength(state), 3);
        state = back(state); // dog -> bird, in its own view
        QCOMPARE(queries(state), "id-1=cat id-2=bird*");
        state = back(state); // the view was opened from id-1
        QCOMPARE(queries(state), "id-1=cat* id-2=bird");
        QCOMPARE(activeView(state).scroll, 50); // only shown again, nothing restored
        state = back(state);
        QCOMPARE(queries(state), "id-1=* id-2=bird");
        QCOMPARE(backLength(state), 0);
        state = forward(state);
        QCOMPARE(queries(state), "id-1=cat* id-2=bird");
        state = forward(state);
        QCOMPARE(queries(state), "id-1=cat id-2=bird*");
        state = forward(state);
        QCOMPARE(queries(state), "id-1=cat id-2=dog*");
        QCOMPARE(forwardLength(state), 0);
        QCOMPARE(state.past.size(), start.past.size());

        // Steps of a closed view lead nowhere, and neither does the one back to what is shown.
        state = closeView(start, "id-2");
        QCOMPARE(backLength(state), 1);
        state = back(state);
        QCOMPARE(queries(state), "id-1=*");
        QCOMPARE(back(state), state);
        state = forward(state);
        QCOMPARE(queries(state), "id-1=cat*");
    }

    void closeActiveFallsBackToNextThenPrevious()
    {
        resetIds();
        QList<ExplorationView> views;
        for (const char *id : {"x", "y", "z"}) {
            ExplorationView view;
            view.id = id;
            views.append(view);
        }
        NavigationState state = restoreNavigation(views, "y");
        QCOMPARE(closeView(state, "y").activeId, QStringLiteral("z"));
        state = restoreNavigation(views, "z");
        QCOMPARE(closeView(state, "z").activeId, QStringLiteral("y"));
    }

    void closeInactiveForgetsIt()
    {
        resetIds();
        NavigationState state = newView(newView(createNavigation(), "a"), "b");
        QCOMPARE(state.recent, (QStringList{"id-2", "id-1"}));
        state = closeView(state, "id-2");
        QCOMPARE(state.activeId, QStringLiteral("id-3"));
        QCOMPARE(state.recent, QStringList{"id-1"});
        QCOMPARE(chooseView(state, "id-3"), state);
        QCOMPARE(chooseView(state, "nope"), state);
    }

    void generatedIdsAreUuids()
    {
        setViewIdGenerator({});
        const QString id = createNavigation().activeId;
        QVERIFY2(
            QRegularExpression(
                QStringLiteral("^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$"))
                .match(id)
                .hasMatch(),
            qPrintable(id));
    }
};

QTEST_APPLESS_MAIN(TstNavigation)
#include "tst_navigation.moc"
