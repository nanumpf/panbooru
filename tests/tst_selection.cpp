#include <QtTest>

#include "core/selection.h"
#include "selectioncontroller.h"
#include "vectorutil.h"

using namespace panbooru::core;

namespace
{

SelectionQuery queryFrom(const QJsonObject &object)
{
    SelectionQuery query;
    query.source = selectionSourceFromName(object.value("source").toString());
    query.sourceAlbumId = object.value("sourceAlbumId").toString();
    query.query = object.value("query").toString();
    query.rating = vectors::strings(object.value("rating"));
    query.media = vectors::strings(object.value("media"));
    query.sort = object.value("sort").toString();
    query.seed = object.value("seed").toDouble();
    query.postedFrom = object.value("postedFrom").toString();
    query.postedTo = object.value("postedTo").toString();
    return query;
}

QJsonValue queryJson(const std::optional<SelectionQuery> &query)
{
    if (!query)
        return QJsonValue();
    QJsonObject object{{"source", selectionSourceName(query->source)},
                       {"sourceAlbumId", query->sourceAlbumId.isEmpty()
                                             ? QJsonValue()
                                             : QJsonValue(query->sourceAlbumId)},
                       {"query", query->query},
                       {"rating", QJsonArray::fromStringList(query->rating)},
                       {"media", QJsonArray::fromStringList(query->media)},
                       {"sort", query->sort},
                       {"seed", query->seed}};
    if (!query->postedFrom.isEmpty())
        object.insert("postedFrom", query->postedFrom);
    if (!query->postedTo.isEmpty())
        object.insert("postedTo", query->postedTo);
    return object;
}

QJsonValue optional(const std::optional<QJsonObject> &value)
{
    return value ? QJsonValue(*value) : QJsonValue();
}

QJsonObject observe(const SelectionStore &store, const QString &key, const QStringList &universe)
{
    const SelectionSnapshot snap = store.snapshot(key);
    QJsonArray probes;
    for (const QString &id : universe)
        probes.append(store.isSelected(key, id));
    const QString label = store.label(key);
    return {{"snapshot", QJsonObject{{"active", snap.active},
                                     {"allQuery", snap.allQuery},
                                     {"excluded", snap.excluded},
                                     {"count", snap.count}}},
            {"label", label.isNull() ? QJsonValue() : QJsonValue(label)},
            {"selected", QJsonArray::fromStringList(store.selectedIds(key, universe))},
            {"probes", probes},
            {"excluded", QJsonArray::fromStringList(store.excludedIds(key))},
            {"query", queryJson(store.selectionQuery(key))}};
}

ClickEvent eventFrom(const QJsonValue &value)
{
    const QJsonObject object = value.toObject();
    return {object.value("shiftKey").toBool(), object.value("metaKey").toBool(),
            object.value("ctrlKey").toBool()};
}

} // namespace

class TstSelection : public QObject
{
    Q_OBJECT

private slots:
    void matchesTypeScript_data()
    {
        QTest::addColumn<QJsonObject>("testCase");
        const QJsonArray cases = vectors::load("selection").value("cases").toArray();
        QVERIFY(!cases.isEmpty());
        for (const QJsonValue &item : cases)
            QTest::newRow(qPrintable(item.toObject().value("name").toString())) << item.toObject();
    }

    void matchesTypeScript()
    {
        QFETCH(QJsonObject, testCase);
        const QString timeZone = vectors::load("selection").value("timeZone").toString();
        const QStringList universe = vectors::strings(testCase.value("universe"));
        const QStringList defaultOrdered{"a", "b", "c", "d", "e", "f"};
        SelectionStore store;
        const QString key = "k";
        int index = 0;
        for (const QJsonValue &item : testCase.value("steps").toArray()) {
            const QJsonObject step = item.toObject();
            const QString op = step.value("op").toString();
            const QStringList ordered =
                step.contains("ordered") ? vectors::strings(step.value("ordered")) : defaultOrdered;
            QJsonValue result;
            if (op == "exit") {
                store.exit(key);
            } else if (op == "deselectAll") {
                store.deselectAll(key);
            } else if (op == "selectLoaded") {
                std::optional<SelectionQuery> query;
                if (step.value("query").isObject())
                    query = queryFrom(step.value("query").toObject());
                store.selectLoaded(key, ordered, query);
            } else if (op == "adoptLoaded") {
                store.adoptLoaded(key, ordered);
            } else if (op == "forgetIds") {
                store.forgetIds(key, vectors::strings(step.value("ids")));
            } else if (op == "click") {
                const ClickResult click = store.galleryClick(
                    key, step.value("id").toString(), ordered, eventFrom(step.value("event")));
                result = click == ClickResult::Open ? "open" : "select";
            } else if (op == "carryDrag") {
                result = QJsonArray::fromStringList(
                    store.carryDrag(key, step.value("id").toString(), ordered));
            } else if (op == "importRequest") {
                const QJsonObject action = step.value("action").toObject();
                result = optional(store.importRequest(key,
                                                      {action.value("operation").toString(),
                                                       action.value("destination").toString(),
                                                       action.value("albumId").toString()},
                                                      timeZone));
            } else if (op == "exportRequest") {
                result = optional(
                    store.exportRequest(key, vectors::strings(step.value("explicit")), timeZone));
            } else {
                QFAIL(qPrintable("unknown op " + op));
            }
            const QString where = QStringLiteral("step %1 (%2)").arg(index).arg(op);
            QVERIFY2(
                vectors::same(result.isUndefined() ? QJsonValue() : result, step.value("result")),
                qPrintable(where + " result"));
            QVERIFY2(vectors::same(observe(store, key, universe), step.value("state")),
                     qPrintable(where + " state"));
            ++index;
        }
    }

    void keysAreIndependent()
    {
        SelectionStore store;
        store.selectLoaded("one", {"a"});
        QVERIFY(store.isSelected("one", "a"));
        QVERIFY(!store.isSelected("two", "a"));
        QVERIFY(store.label("two").isNull());
        QCOMPARE(store.label("one"), QString("All"));
    }

    // Native: a whole query names its booru when it isn't Gelbooru, so the backend can refuse
    // what it can't run there; a Gelbooru body is what it was.
    void wholeQueryNamesItsBooru()
    {
        SelectionController selection;
        const QVariantMap scope{{"source", "gelbooru"}, {"query", "cat"}, {"rating", QStringList{}},
                                {"media", QStringList{}}, {"sort", "Newest"}, {"booru", "rule34.xxx"}};
        selection.selectLoaded("k", {"a"}, scope);
        QCOMPARE(selection.selectionQuery("k").toMap().value("booru").toString(),
                 QString("rule34.xxx"));
        const QVariantMap body =
            selection.importRequest("k", {{"operation", "add"}, {"destination", "favorite"}}).toMap();
        QCOMPARE(body.value("booru").toString(), QString("rule34.xxx"));
        QCOMPARE(selection.exportRequest("k", {}).toMap().value("booru").toString(),
                 QString("rule34.xxx"));

        QVariantMap gelbooru = scope;
        gelbooru.insert("booru", "gelbooru");
        selection.selectLoaded("g", {"a"}, gelbooru);
        QVERIFY(!selection.exportRequest("g", {}).toMap().contains("booru"));
        gelbooru.remove("booru");
        selection.selectLoaded("h", {"a"}, gelbooru);
        QVERIFY(!selection.exportRequest("h", {}).toMap().contains("booru"));
        QCOMPARE(selection.selectionQuery("h").toMap().value("booru").toString(), QString("gelbooru"));
    }

    // A Multi-Booru search has no whole-search actions: "select all" takes the loaded posts, like
    // clicks would, and nothing can make a whole query of them.
    void multiBooruSelectsTheLoadedPostsOnly()
    {
        SelectionController selection;
        const QVariantMap scope{{"source", "gelbooru"}, {"query", "cat"}, {"rating", QStringList{}},
                                {"media", QStringList{}}, {"sort", "Newest"}, {"booru", "gelbooru"},
                                {"multi", true}};
        selection.selectLoaded("k", {"a", "b"}, scope);
        QVariantMap shown = selection.snapshot("k");
        QCOMPARE(shown.value("active").toBool(), true);
        QCOMPARE(shown.value("allQuery").toBool(), false);
        QCOMPARE(selection.label("k"), QString("2"));
        selection.adoptLoaded("k", {"a", "b", "c"});
        QCOMPARE(selection.selectedIds("k", {"a", "b", "c"}), (QStringList{"a", "b"}));
        QVERIFY(selection.selectionQuery("k").isNull());
        QVERIFY(selection.importRequest("k", {{"operation", "add"}, {"destination", "favorite"}})
                    .isNull());
        QCOMPARE(selection.exportRequest("k", {"a", "b"}).toMap(),
                 (QVariantMap{{"itemIds", QVariantList{"a", "b"}}}));
        // A whole-query selection made before gives way.
        QVariantMap single = scope;
        single.remove("multi");
        selection.selectLoaded("k", {"a"}, single);
        QVERIFY(!selection.selectionQuery("k").isNull());
        selection.selectLoaded("k", {"a"}, scope);
        QVERIFY(selection.selectionQuery("k").isNull());
    }

    void queryIsCopied()
    {
        SelectionStore store;
        SelectionQuery query;
        query.source = SelectionSource::Favorites;
        query.rating = {"General"};
        store.selectLoaded("k", {"a"}, query);
        query.rating.append("Explicit");
        QCOMPARE(store.selectionQuery("k")->rating, QStringList{"General"});
    }

    // Phone layout: a tap opens or toggles, a long-press starts a selection or extends it.
    void touchTapOpens()
    {
        SelectionController selection;
        QCOMPARE(selection.galleryTouch("k", "b", {"a", "b", "c"}, false), QString("open"));
        QVERIFY(selection.selectedIds("k", {"a", "b", "c"}).isEmpty());
    }

    void touchLongPressSelects()
    {
        SelectionController selection;
        QCOMPARE(selection.galleryTouch("k", "b", {"a", "b", "c"}, true), QString("select"));
        QCOMPARE(selection.selectedIds("k", {"a", "b", "c"}), QStringList{"b"});
    }

    void touchTapTogglesWhileSelecting()
    {
        SelectionController selection;
        const QStringList ordered{"a", "b", "c"};
        selection.galleryTouch("k", "b", ordered, true);
        QCOMPARE(selection.galleryTouch("k", "c", ordered, false), QString("select"));
        QCOMPARE(selection.selectedIds("k", ordered), (QStringList{"b", "c"}));
        QCOMPARE(selection.galleryTouch("k", "b", ordered, false), QString("select"));
        QCOMPARE(selection.selectedIds("k", ordered), QStringList{"c"});
    }

    void touchLongPressRanges()
    {
        SelectionController selection;
        const QStringList ordered{"a", "b", "c"};
        selection.galleryTouch("k", "a", ordered, true);
        QCOMPARE(selection.galleryTouch("k", "c", ordered, true), QString("select"));
        QCOMPARE(selection.selectedIds("k", ordered), (QStringList{"a", "b", "c"}));
    }

    void touchLongPressRangesAfterTap()
    {
        SelectionController selection;
        const QStringList ordered{"a", "b", "c", "d", "e"};
        selection.galleryTouch("k", "a", ordered, true);
        selection.galleryTouch("k", "b", ordered, false);
        selection.galleryTouch("k", "e", ordered, true);
        QCOMPARE(selection.selectedIds("k", ordered), (QStringList{"a", "b", "c", "d", "e"}));
    }
};

QTEST_APPLESS_MAIN(TstSelection)
#include "tst_selection.moc"
