#include <QtTest>

#include "core/workspace.h"
#include "vectorutil.h"

using namespace panbooru::core;

namespace
{

QJsonObject jsonOf(const WorkspaceCheckpoint &checkpoint)
{
    return checkpointToJson(checkpoint);
}

QJsonValue jsonOf(const std::optional<WorkspaceCheckpoint> &checkpoint)
{
    return checkpoint ? QJsonValue(checkpointToJson(*checkpoint)) : QJsonValue();
}

std::optional<WorkspaceCheckpoint> storedFrom(const QJsonValue &draft)
{
    if (draft.isNull() || draft.isUndefined())
        return std::nullopt;
    return sanitizeCheckpoint(draft.toObject());
}

QJsonArray viewsJson(const QList<ExplorationView> &views)
{
    QJsonArray array;
    for (const ExplorationView &view : views)
        array.append(viewToJson(view));
    return array;
}

} // namespace

class TstWorkspace : public QObject
{
    Q_OBJECT

    static QJsonObject vec() { return vectors::load("workspace"); }

    static void rows(const char *group)
    {
        QTest::addColumn<QJsonObject>("testCase");
        const QJsonArray cases = vec().value(group).toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &item : cases)
            QTest::newRow(qPrintable(item.toObject().value("name").toString())) << item.toObject();
    }

private slots:
    void emptyCheckpointMatches() { VERIFY_SAME(jsonOf(emptyCheckpoint()), vec().value("empty")); }

    void sanitize_data() { rows("drafts"); }
    void sanitize()
    {
        QFETCH(QJsonObject, testCase);
        const WorkspaceCheckpoint saved = sanitizeCheckpoint(testCase.value("draft").toObject());
        VERIFY_SAME(jsonOf(saved), testCase.value("expected"));
        // Sanitizing a sanitized checkpoint changes nothing.
        VERIFY_SAME(jsonOf(sanitizeCheckpoint(jsonOf(saved))), testCase.value("expected"));
    }

    void parse_data() { rows("parseInputs"); }
    void parse()
    {
        QFETCH(QJsonObject, testCase);
        VERIFY_SAME(jsonOf(parseCheckpoint(testCase.value("value"))), testCase.value("parsed"));
        VERIFY_SAME(jsonOf(readCheckpoint(testCase.value("value"))), testCase.value("read"));
    }

    void fromLiveViews_data() { rows("liveCases"); }
    void fromLiveViews()
    {
        QFETCH(QJsonObject, testCase);
        QList<ExplorationView> views;
        for (const QJsonValue &item : testCase.value("views").toArray())
            views.append(viewFromJson(item.toObject()));
        const QString activeId = testCase.value("activeId").toString();
        const WorkspaceCheckpoint saved = sanitizeCheckpoint(checkpointFromViews(views, activeId));
        VERIFY_SAME(jsonOf(saved), testCase.value("checkpoint"));
        const QList<ExplorationView> restoredViews = explorationViews(saved.views);
        VERIFY_SAME(viewsJson(restoredViews), testCase.value("explorationViews"));
        const NavigationState nav = restoreNavigation(restoredViews, saved.activeId);
        VERIFY_SAME(navigationToJson(nav), testCase.value("restored"));
    }

    void patch_data() { rows("patches"); }
    void patch()
    {
        QFETCH(QJsonObject, testCase);
        QJsonObject patch = testCase.value("patch").toObject();
        const WorkspaceCheckpoint result =
            patchCheckpoint(storedFrom(testCase.value("initial")), patch);
        VERIFY_SAME(jsonOf(result), testCase.value("expected"));
    }

    void retain_data() { rows("retains"); }
    void retain()
    {
        QFETCH(QJsonObject, testCase);
        const WorkspaceCheckpoint result = retainTemporaryAlbums(
            storedFrom(testCase.value("initial")), vectors::strings(testCase.value("ids")));
        VERIFY_SAME(jsonOf(result), testCase.value("expected"));
    }

    void temporaryAlbumLookup_data() { rows("lookups"); }
    void temporaryAlbumLookup()
    {
        QFETCH(QJsonObject, testCase);
        const auto album =
            temporaryAlbum(storedFrom(testCase.value("initial")), testCase.value("id").toString());
        const QJsonValue actual = album ? QJsonValue(temporaryAlbumToJson(*album)) : QJsonValue();
        VERIFY_SAME(actual, testCase.value("expected"));
    }

    void closedLimitIsThirty()
    {
        QJsonArray closed;
        for (int i = 0; i < 45; ++i)
            closed.append(QJsonObject{{"kind", "album"}, {"id", QString::number(i)}});
        const auto checkpoint = sanitizeCheckpoint({{"closed", closed}});
        QCOMPARE(checkpoint.closed.size(), kClosedLimit);
        QCOMPARE(checkpoint.closed.first().album.id, QString("0"));
    }

    void backAndForwardStayOnRestoredEntry()
    {
        const QJsonObject draft{
            {"views", QJsonArray{QJsonObject{{"id", "f"}, {"query", "forest"}}}},
            {"activeId", "f"}};
        const auto saved = sanitizeCheckpoint(draft);
        const NavigationState restored =
            restoreNavigation(explorationViews(saved.views), saved.activeId);
        QCOMPARE(back(restored), restored);
        QCOMPARE(forward(restored), restored);
        const NavigationState changed = replaceTag(restored, "night");
        QCOMPARE(activeView(changed).query, QString("night"));
        QCOMPARE(activeView(back(changed)).query, QString("forest"));
        QCOMPARE(activeView(forward(back(changed))).query, QString("night"));
    }

    // Native-only fields: restored remote tiles keep Gelbooru's preview and sample files.
    void checkpointKeepsPreviewAndSampleRefs()
    {
        const QJsonObject post{{"id", "1"},           {"width", 4000},
                               {"height", 6000},      {"tags", QJsonArray{"a"}},
                               {"mediaRef", "r:file"}, {"previewRef", "r:preview"},
                               {"sampleRef", "r:sample"}};
        const QJsonObject draft{
            {"views", QJsonArray{QJsonObject{{"id", "v"}, {"query", "a"}, {"posts", QJsonArray{post}}}}},
            {"activeId", "v"}};
        QList<ExplorationView> views = explorationViews(sanitizeCheckpoint(draft).views);
        QCOMPARE(views.size(), 1);
        const WorkspaceCheckpoint saved = sanitizeCheckpoint(checkpointFromViews(views, "v"));
        const QJsonObject restored = jsonOf(saved).value("views").toArray().at(0).toObject()
                                         .value("posts").toArray().at(0).toObject();
        QCOMPARE(restored.value("previewRef").toString(), QString("r:preview"));
        QCOMPARE(restored.value("sampleRef").toString(), QString("r:sample"));
    }

    // Multi-Booru feed: a tile keeps its md5, the copy actions use and its list of copies.
    void checkpointKeepsMd5CopiesAndActId()
    {
        const QJsonArray copies{QJsonObject{{"id", "9"}, {"booru", "gelbooru"}},
                                QJsonObject{{"id", "safebooru.org:5"}, {"booru", "safebooru.org"}}};
        const QJsonObject post{{"id", "9"},
                               {"width", 4000},
                               {"height", 6000},
                               {"tags", QJsonArray{"a"}},
                               {"mediaRef", "r:file"},
                               {"md5", "44b684d3e13469bfcaefe087bf43983c"},
                               {"actId", "safebooru.org:5"},
                               {"copies", copies}};
        const QJsonObject draft{
            {"views", QJsonArray{QJsonObject{{"id", "v"}, {"query", "a"}, {"posts", QJsonArray{post}}}}},
            {"activeId", "v"}};
        QList<ExplorationView> views = explorationViews(sanitizeCheckpoint(draft).views);
        const WorkspaceCheckpoint saved = sanitizeCheckpoint(checkpointFromViews(views, "v"));
        const QJsonObject restored = jsonOf(saved).value("views").toArray().at(0).toObject()
                                         .value("posts").toArray().at(0).toObject();
        QCOMPARE(restored, post);
    }

    // Native-only field: the last viewed post survives a save and restore.
    void checkpointKeepsLastViewed()
    {
        const QJsonObject draft{
            {"views", QJsonArray{QJsonObject{{"id", "v"}, {"query", "a"}, {"lastViewedId", "7"}},
                                 QJsonObject{{"id", "w"}, {"query", "b"}}}},
            {"activeId", "v"}};
        QList<ExplorationView> views = explorationViews(sanitizeCheckpoint(draft).views);
        QCOMPARE(views.size(), 2);
        QCOMPARE(views.at(0).lastViewedId, std::optional<QString>("7"));
        QCOMPARE(views.at(1).lastViewedId, std::nullopt);
        const QList<ExplorationView> restored =
            explorationViews(sanitizeCheckpoint(checkpointFromViews(views, "v")).views);
        QCOMPARE(restored.at(0).lastViewedId, std::optional<QString>("7"));
        QVERIFY(!checkpointFromViews(views, "v")
                     .value("views").toArray().at(1).toObject().contains("lastViewedId"));
    }

    // Native-only fields (tag blacklist): the view's fixed list and "Blacklist off" survive a
    // save and restore; old checkpoints load with an empty list.
    void checkpointKeepsBlacklist()
    {
        const QJsonObject applied{{"query", "a"},
                                  {"rating", QJsonArray{}},
                                  {"media", QJsonArray{}},
                                  {"sort", "Newest"}};
        QJsonObject fixed = applied;
        fixed.insert("blacklist", QJsonObject{{"tags", QJsonArray{"gore"}},
                                              {"ratings", QJsonArray{"explicit"}}});
        QJsonObject off = applied;
        off.insert("blacklistOff", true);
        const QJsonObject draft{
            {"views", QJsonArray{QJsonObject{{"id", "v"}, {"query", "a"}, {"applied", fixed}},
                                 QJsonObject{{"id", "w"}, {"query", "a"}, {"applied", off}},
                                 QJsonObject{{"id", "x"}, {"query", "a"}, {"applied", applied}}}},
            {"activeId", "v"}};
        const QList<ExplorationView> views = explorationViews(sanitizeCheckpoint(draft).views);
        QCOMPARE(views.size(), 3);
        QCOMPARE(views.at(0).applied->blacklist, (BlacklistList{{"gore"}, {"explicit"}}));
        QVERIFY(!views.at(0).applied->blacklistOff);
        QVERIFY(views.at(1).applied->blacklist.isEmpty());
        QVERIFY(views.at(1).applied->blacklistOff);
        QVERIFY(views.at(2).applied->blacklist.isEmpty());
        QVERIFY(!views.at(2).applied->blacklistOff);

        const QJsonObject saved = checkpointFromViews(views, "v");
        const QList<ExplorationView> restored =
            explorationViews(sanitizeCheckpoint(saved).views);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(restored.at(i).applied, views.at(i).applied);
        const QJsonObject plain =
            saved.value("views").toArray().at(2).toObject().value("applied").toObject();
        QVERIFY(!plain.contains("blacklist"));
        QVERIFY(!plain.contains("blacklistOff"));
    }

    // Native-only field: a view's booru survives a save and restore (closed views too). A
    // Gelbooru view is written without it, so older checkpoints and vectors stay as they were.
    void booruSurvivesTheCheckpoint()
    {
        ExplorationView other;
        other.id = "o";
        other.query = "cat";
        other.booru = "rule34.xxx";
        ExplorationView plain;
        plain.id = "p";
        plain.query = "dog";
        ExplorationView named = plain;
        named.id = "n";
        named.booru = "gelbooru";

        WorkspaceCheckpoint saved =
            sanitizeCheckpoint(checkpointFromViews({other, plain, named}, "o"));
        QCOMPARE(saved.views.at(0).booru, QString("rule34.xxx"));
        QVERIFY(saved.views.at(1).booru.isEmpty());
        QVERIFY(saved.views.at(2).booru.isEmpty());
        ClosedCheckpoint closed;
        closed.view = toCheckpointView(other);
        saved.closed.append(closed);

        const QJsonObject json = jsonOf(saved);
        const QJsonArray views = json.value("views").toArray();
        QCOMPARE(views.at(0).toObject().value("booru").toString(), QString("rule34.xxx"));
        QVERIFY(!views.at(1).toObject().contains("booru"));
        QVERIFY(!views.at(2).toObject().contains("booru"));
        QCOMPARE(json.value("closed").toArray().at(0).toObject().value("view").toObject()
                     .value("booru").toString(),
                 QString("rule34.xxx"));

        const auto read = readCheckpoint(json);
        QVERIFY(read);
        const QList<ExplorationView> restored = explorationViews(read->views);
        QCOMPARE(restored.at(0).booru, QString("rule34.xxx"));
        QVERIFY(restored.at(1).booru.isEmpty());
        QCOMPARE(read->closed.at(0).view.booru, QString("rule34.xxx"));
        QCOMPARE(viewFromJson(viewToJson(other)).booru, QString("rule34.xxx"));

        // An unreadable booru is dropped: the view is Gelbooru's.
        const auto odd = sanitizeCheckpoint(
            {{"views", QJsonArray{QJsonObject{{"id", "x"}, {"query", "a"}, {"booru", 5}}}}});
        QVERIFY(odd.views.at(0).booru.isEmpty());

        // A new view of a navigation state is on the booru it is given.
        const NavigationState next = newView(createNavigation(), "a", false, "rule34.xxx");
        QCOMPARE(activeView(next).booru, QString("rule34.xxx"));
        QCOMPARE(activeView(appendTag(next, "b")).booru, QString("rule34.xxx"));
    }

    // Native-only fields: Multi-Booru state survives a save and restore, closed views too, and is
    // written only when set, so older checkpoints stay as they were.
    void multiStateSurvivesTheCheckpoint()
    {
        ExplorationView multi;
        multi.id = "m";
        multi.query = "cat";
        multi.multi = true;
        multi.leftOut = {"rule34.xxx"};
        ExplorationView plain;
        plain.id = "p";
        plain.query = "dog";

        WorkspaceCheckpoint saved = sanitizeCheckpoint(checkpointFromViews({multi, plain}, "m"));
        QVERIFY(saved.views.at(0).multi);
        QCOMPARE(saved.views.at(0).leftOut, QStringList{"rule34.xxx"});
        QVERIFY(!saved.views.at(1).multi);
        QVERIFY(saved.views.at(1).leftOut.isEmpty());
        ClosedCheckpoint closed;
        closed.view = toCheckpointView(multi);
        saved.closed.append(closed);

        const QJsonObject json = jsonOf(saved);
        const QJsonArray views = json.value("views").toArray();
        QCOMPARE(views.at(0).toObject().value("multi"), QJsonValue(true));
        QCOMPARE(views.at(0).toObject().value("leftOut").toArray(), (QJsonArray{"rule34.xxx"}));
        QVERIFY(!views.at(1).toObject().contains("multi"));
        QVERIFY(!views.at(1).toObject().contains("leftOut"));

        const auto read = readCheckpoint(json);
        QVERIFY(read);
        const QList<ExplorationView> restored = explorationViews(read->views);
        QVERIFY(restored.at(0).multi);
        QCOMPARE(restored.at(0).leftOut, QStringList{"rule34.xxx"});
        QVERIFY(!restored.at(1).multi);
        QVERIFY(read->closed.at(0).view.multi);
        QCOMPARE(read->closed.at(0).view.leftOut, QStringList{"rule34.xxx"});

        // A checkpoint from before Multi-Booru loads with it off.
        const auto old = sanitizeCheckpoint(
            {{"views", QJsonArray{QJsonObject{{"id", "x"}, {"query", "a"}}}}});
        QVERIFY(!old.views.at(0).multi);
        QVERIFY(old.views.at(0).leftOut.isEmpty());
    }

    void checkpointKeepsNoNavigationHistoryOrViewerState()
    {
        const auto saved = sanitizeCheckpoint(
            {{"views", QJsonArray{QJsonObject{
                           {"id", "f"}, {"query", "q"}, {"zoom", 2}, {"past", QJsonArray{1}}}}},
             {"activeId", "f"}});
        const QString text = QString::fromUtf8(QJsonDocument(jsonOf(saved)).toJson());
        for (const char *key : {"zoom", "pan", "videoPosition", "currentTime", "past", "future"})
            QVERIFY2(!text.contains(QString("\"%1\"").arg(key)), key);
    }

    void names()
    {
        QCOMPARE(defaultWorkspaceName({}), QString("Workspace"));
        QCOMPARE(defaultWorkspaceName({"workspace"}), QString("Workspace 2"));
        QCOMPARE(defaultWorkspaceName({"Workspace", "WORKSPACE 2", "x"}), QString("Workspace 3"));
        QCOMPARE(defaultWorkspaceName({"Workspace", "Workspace 3"}), QString("Workspace 2"));

        auto checkpoint = sanitizeCheckpoint(
            {{"views", QJsonArray{QJsonObject{{"id", "a"}, {"query", "  raw  "}}}},
             {"activeId", "a"}});
        QCOMPARE(workspaceNameFor(checkpoint), QString("raw"));
        AppliedView applied;
        applied.query = QString(200, 'x');
        applied.sort = "Newest";
        checkpoint.views[0].applied = applied;
        QCOMPARE(workspaceNameFor(checkpoint).size(), 80);
        QCOMPARE(workspaceNameFor(emptyCheckpoint()), QString("Workspace"));
    }
};

QTEST_APPLESS_MAIN(TstWorkspace)
#include "tst_workspace.moc"
